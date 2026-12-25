import 'dart:typed_data';
import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/core/device_identity.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_client.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_history.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_settings.dart';

void main() {
  test('ParseOsc133ExitCode parses BEL/ST and negative exit codes accurately', () {
    expect(ParseOsc133ExitCode(Uint8List.fromList('\x1b]133;D;0\x07'.codeUnits)), 0);
    expect(ParseOsc133ExitCode(Uint8List.fromList('\x1b]133;D;7\x1b\\'.codeUnits)), 7);
    expect(ParseOsc133ExitCode(Uint8List.fromList('\x1b]133;D\x07'.codeUnits)), 0);
    expect(ParseOsc133ExitCode(Uint8List.fromList('\x1b]133;D;-1\x07'.codeUnits)), -1);
    expect(ParseOsc133ExitCode(Uint8List.fromList('plain stdout D;9'.codeUnits)), isNull);
  });

  test('TerminalClient byte credit AcknowledgeOutput and Resize clamp cleanly', () {
    expect(TerminalClient.HighWatermarkBytes, 512 * 1024);
    expect(TerminalClient.LowWatermarkBytes, 64 * 1024);
    final Id = DeviceIdentity.Generate();
    final Peer = const PairedDevice('test-host', '127.0.0.1', 1, 'fp-test');
    final Client = TerminalClient(Peer, Id);
    Client.AcknowledgeOutput(-50);
    Client.AcknowledgeOutput(999999);
    expect(Client.UnackedOutputBytes, 0);
    Client.Resize(0, 999);
    expect(Client.Columns, 1);
    expect(Client.Rows, 300);
    // 未就绪时输入应静默忽略，不抛异常
    Client.Input('ignored');
    Client.InputBytes(const [0x03]);
    Client.Detach();
  });

  test('TerminalSettingsStore export/import/reset tolerate malformed JSON safely', () async {
    final Store = TerminalSettingsStore();
    await Store.Update(Store.Current.CopyWith(FontSize: 18, Scrollback: 2500));
    final Exported = Store.ExportJson();
    await Store.Reset();
    expect(Store.Current.FontSize, 13.5);
    await Store.ImportJson(Exported);
    expect(Store.Current.FontSize, 18.0);
    expect(Store.Current.Scrollback, 2500);
    await expectLater(Store.ImportJson('[1,2,3]'), throwsA(isA<FormatException>()));
    await expectLater(Store.ImportJson('{broken'), throwsA(isA<FormatException>()));
  });

  test('FormatCdCommand quotes Windows and POSIX paths safely', () {
    expect(
      TerminalHistoryStore.FormatCdCommand(r"C:\My 'Dir'\a", IsWindows: true),
      "Set-Location -LiteralPath 'C:\\My ''Dir''\\a'\r",
    );
    expect(
      TerminalHistoryStore.FormatCdCommand("/tmp/my 'dir'/a", IsWindows: false),
      "cd -- '/tmp/my '\\''dir'\\''/a'\r",
    );
  });
}
