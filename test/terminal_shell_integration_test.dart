import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_history.dart';

void main() {
  test('TerminalHistoryStore stores only trusted commands, deduplicates, and caps length', () {
    final Store = TerminalHistoryStore(MaxItems: 3);
    Store.RecordCommand(
      CommandLine: 'rm -rf /tmp/evil',
      Cwd: '/tmp',
      ExitCode: 0,
      Trusted: false,
    );
    expect(Store.Commands, isEmpty);

    Store.RecordCommand(CommandLine: 'git status', Cwd: '/repo', ExitCode: 0, Trusted: true);
    Store.RecordCommand(CommandLine: 'ls -la', Cwd: '/repo', ExitCode: 0, Trusted: true);
    Store.RecordCommand(CommandLine: 'git status', Cwd: '/repo2', ExitCode: 0, Trusted: true);
    Store.RecordCommand(CommandLine: 'cargo test', Cwd: '/repo2', ExitCode: 1, Trusted: true);
    Store.RecordCommand(CommandLine: 'flutter test', Cwd: '/repo2', ExitCode: 0, Trusted: true);

    expect(Store.Commands.length, 3);
    expect(Store.Commands.first.CommandLine, 'flutter test');
    expect(Store.Commands.map((C) => C.CommandLine), isNot(contains('ls -la')));
  });

  test('SuggestQuickFixes proposes recent directory for failed cd and Get-Command for failures', () {
    final CdFixes = TerminalHistoryStore.SuggestQuickFixes(
      CommandLine: 'cd missing_dir',
      ExitCode: 1,
      RecentCwds: [r'H:\RemoteControl', r'C:\Temp'],
      IsWindows: true,
    );
    expect(CdFixes.length, 2);
    expect(CdFixes.first.Command, contains('Set-Location -LiteralPath'));

    final OtherFixes = TerminalHistoryStore.SuggestQuickFixes(
      CommandLine: 'nosuchcmd --help',
      ExitCode: 1,
      RecentCwds: const [],
      IsWindows: false,
    );
    expect(OtherFixes.length, 1);
    expect(OtherFixes.first.Command, contains('command -v'));

    expect(
      TerminalHistoryStore.SuggestQuickFixes(
        CommandLine: 'echo ok',
        ExitCode: 0,
        RecentCwds: const [],
        IsWindows: true,
      ),
      isEmpty,
    );
  });
}
