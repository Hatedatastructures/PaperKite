import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/core/device_identity.dart';
import 'package:paperkite_workspace/mobile/core/lan_link.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_client.dart';

void main() {
  final Fixture = Platform.environment['LR_MOBILE_FILE_FIXTURE'];
  test(
    'ConPTY emits OSC 633/133 markers, blocks spectator input, and rejects invalid tokens',
    () async {
      final Root = await Directory.systemTemp.createTemp('lanremote-si-');
      final Host = await Process.start(Fixture!, [Root.path, '--terminal']);
      final ErrorText = Host.stderr.transform(utf8.decoder).join();
      try {
        final Code = LanPairCode.Parse(
          await Host.stdout
              .transform(utf8.decoder)
              .transform(const LineSplitter())
              .first
              .timeout(const Duration(seconds: 12)),
        );
        final Identity = DeviceIdentity.Generate();
        final Peer = await MobilePairing().Pair(Code, Identity, (_) {});

        // 1. Real ConPTY session verifying OSC 633/133 injection & exit codes & CWD
        final Writer = TerminalClient(Peer, Identity);
        TerminalBookmark? Bookmark;
        var Log = '';
        var Stage = 0;
        final WriterDone = Completer<void>();

        void Drive() {
          if (!Writer.Ready || Bookmark == null) return;
          if (Stage == 0) {
            Stage = 1;
            Writer.Input('Write-Output "PK-OK"\r');
          } else if (Stage == 1 && Log.contains('PK-OK')) {
            Stage = 2;
            Writer.Input('cmd /c exit 7\r');
          } else if (Stage == 2 && Log.contains('\x1b]633;D;7\x07')) {
            Stage = 3;
            Writer.Input(
              'Get-Item "C:\\__pk_nonexistent_path__" -ErrorAction SilentlyContinue\r',
            );
          } else if (Stage == 3 && Log.contains('\x1b]633;D;1\x07')) {
            Stage = 4;
            Writer.Input('Set-Location \$env:TEMP; Write-Output "PK-CWD-DONE"\r');
          } else if (Stage == 4 && Log.contains('PK-CWD-DONE')) {
            Stage = 5;
            if (!WriterDone.isCompleted) WriterDone.complete();
          }
        }

        final RunFuture = Writer.Run(
          Directory: Root.path,
          Opened: (Value) async {
            Bookmark = Value;
          },
          Status: (_) => Drive(),
          Output: (Bytes, Gap) async {
            Log += utf8.decode(Bytes, allowMalformed: true);
            if (Log.contains('\x1b[6n')) {
              Writer.Input('\x1b[1;1R');
              Log = Log.replaceAll('\x1b[6n', '');
            }
            Drive();
          },
        );

        await WriterDone.future.timeout(
          const Duration(seconds: 25),
          onTimeout: () {
            final Vis = Log.replaceAll('\x1b', '^').replaceAll('\x07', r'$');
            throw StateError(
              'Stage=$Stage timed out; tail=${Vis.length > 600 ? Vis.substring(Vis.length - 600) : Vis}',
            );
          },
        );

        expect(Log, contains('\x1b]633;A\x07'));
        expect(Log, contains('\x1b]633;B\x07'));
        expect(Log, contains('\x1b]633;P;Cwd='));
        expect(Log, contains('\x1b]633;D;0\x07'));
        expect(Log, contains('\x1b]133;D;0\x07'));
        expect(Log, contains('\x1b]633;D;7\x07'));
        expect(Log, contains('\x1b]133;D;7\x07'));
        expect(Log, contains('\x1b]633;D;1\x07'));
        expect(Log, contains('\x1b]133;D;1\x07'));
        expect(Log, contains('Temp'));

        // 2. Read-only spectator must not be able to execute commands
        final Spectator = TerminalClient(Peer, Identity);
        var SpectatorSaw = '';
        final SpecRun = Spectator.Run(
          Resume: Bookmark,
          ReadOnlySpectator: true,
          Opened: (_) async {},
          Status: (_) {
            if (Spectator.Ready) {
              Spectator.Input('Write-Output "SPECTATOR-BREACH"\r');
            }
          },
          Output: (Bytes, _) async {
            SpectatorSaw += utf8.decode(Bytes, allowMalformed: true);
          },
        );
        await Future<void>.delayed(const Duration(seconds: 2));
        Spectator.Detach();
        try {
          await SpecRun.timeout(const Duration(seconds: 3));
        } catch (_) {}
        expect(SpectatorSaw, isNot(contains('SPECTATOR-BREACH')));
        expect(Log, isNot(contains('SPECTATOR-BREACH')));

        // 3. Invalid 32-byte token must be rejected cleanly
        final Bogus = TerminalBookmark(
          Bookmark!.Pid,
          base64.encode(Uint8List.fromList(List.filled(32, 0x5a))),
          'bogus',
        );
        final Attacker = TerminalClient(Peer, Identity);
        await expectLater(
          Attacker.Run(
            Resume: Bogus,
            Opened: (_) async {},
            Status: (_) {},
            Output: (_, __) async {},
          ),
          throwsA(isA<MobileIssue>()),
        );

        Writer.End();
        await RunFuture.timeout(const Duration(seconds: 8));
        expect(
          await Host.exitCode.timeout(const Duration(seconds: 8)),
          0,
          reason: await ErrorText,
        );
      } finally {
        Host.kill();
        await Host.exitCode;
        await Root.delete(recursive: true);
      }
    },
    skip: Fixture == null
        ? 'Requires the isolated Windows fixture and a normal interactive login.'
        : false,
    timeout: const Timeout(Duration(minutes: 2)),
  );
}
