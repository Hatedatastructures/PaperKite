import 'dart:convert';
import '../core/device_identity.dart';

/// 终端命令记录（用于 History / Quick Fix / Shell Integration 单测）。
class TerminalCommandEntry {
  const TerminalCommandEntry({
    required this.CommandLine,
    required this.Cwd,
    required this.TimestampMs,
    this.ExitCode,
    this.Trusted = false,
  });

  final String CommandLine;
  final String Cwd;
  final int TimestampMs;
  final int? ExitCode;
  final bool Trusted;

  Map<String, dynamic> ToJson() => {
    'cmd': CommandLine,
    'cwd': Cwd,
    'ts': TimestampMs,
    if (ExitCode != null) 'exitCode': ExitCode,
    'trusted': Trusted,
  };

  static TerminalCommandEntry? FromJson(dynamic Raw) {
    if (Raw is! Map) return null;
    final Cmd = Raw['cmd'];
    if (Cmd is! String || Cmd.trim().isEmpty) return null;
    return TerminalCommandEntry(
      CommandLine: Cmd,
      Cwd: Raw['cwd'] as String? ?? '',
      TimestampMs: Raw['ts'] as int? ?? 0,
      ExitCode: Raw['exitCode'] as int?,
      Trusted: Raw['trusted'] as bool? ?? false,
    );
  }
}

/// 失败命令最小快速修复建议（需用户明确确认后才填入/发送）。
class TerminalQuickFix {
  const TerminalQuickFix({
    required this.Label,
    required this.Command,
    this.Description = '',
  });

  final String Label;
  final String Command;
  final String Description;
}

/// 管理每设备可信命令历史与最近目录（安全引号转义，绝不存储未认证命令）。
class TerminalHistoryStore {
  TerminalHistoryStore({MobileStore? Store, this.MaxItems = 100})
    : _Store = Store ?? MobileStore();

  static const String StorageKey = 'terminalCommandHistory';
  final MobileStore _Store;
  final int MaxItems;

  final List<TerminalCommandEntry> _Commands = [];
  final List<String> _Cwds = [];

  List<TerminalCommandEntry> get Commands => List.unmodifiable(_Commands);
  List<String> get Cwds => List.unmodifiable(_Cwds);

  /// 仅当命令来自匹配 nonce 的 OSC 633;E (`trusted=true`) 时才记录到历史。
  void RecordCommand({
    required String CommandLine,
    required String Cwd,
    int? ExitCode,
    required bool Trusted,
    int? TimestampMs,
  }) {
    final Trimmed = CommandLine.trim();
    if (!Trusted || Trimmed.isEmpty || Trimmed.length > 2048) return;
    _Commands.removeWhere((E) => E.CommandLine == Trimmed);
    _Commands.insert(
      0,
      TerminalCommandEntry(
        CommandLine: Trimmed,
        Cwd: Cwd,
        TimestampMs: TimestampMs ?? DateTime.now().millisecondsSinceEpoch,
        ExitCode: ExitCode,
        Trusted: true,
      ),
    );
    while (_Commands.length > MaxItems) {
      _Commands.removeLast();
    }
  }

  void RecordCwd(String Cwd) {
    final Trimmed = Cwd.trim();
    if (Trimmed.isEmpty || Trimmed.length > 1024) return;
    _Cwds.removeWhere((D) => D == Trimmed);
    _Cwds.insert(0, Trimmed);
    while (_Cwds.length > 50) {
      _Cwds.removeLast();
    }
  }

  /// 生成安全切换目录命令（PowerShell 使用 `-LiteralPath` 与单引号双写转义）。
  static String FormatCdCommand(String Directory, {required bool IsWindows}) {
    if (IsWindows) {
      final Escaped = Directory.replaceAll("'", "''");
      return "Set-Location -LiteralPath '$Escaped'\r";
    }
    final Escaped = Directory.replaceAll("'", r"'\''");
    return "cd -- '$Escaped'\r";
  }

  /// 为常见失败命令提供最小快速修复建议（绝不自动执行）。
  static List<TerminalQuickFix> SuggestQuickFixes({
    required String CommandLine,
    required int? ExitCode,
    required List<String> RecentCwds,
    required bool IsWindows,
  }) {
    if (ExitCode == null || ExitCode == 0) return const [];
    final Fixes = <TerminalQuickFix>[];
    final Lower = CommandLine.trim().toLowerCase();
    if (Lower.startsWith('cd ') || Lower.startsWith('set-location ')) {
      for (final Dir in RecentCwds.take(3)) {
        Fixes.add(
          TerminalQuickFix(
            Label: '切换到最近目录：$Dir',
            Command: FormatCdCommand(Dir, IsWindows: IsWindows).trimRight(),
            Description: '使用安全转义路径切换目录',
          ),
        );
      }
    } else if (Lower.isNotEmpty) {
      Fixes.add(
        TerminalQuickFix(
          Label: IsWindows ? '检查命令路径：Get-Command' : '检查命令路径：command -v',
          Command: IsWindows
              ? "Get-Command '${Lower.split(' ').first.replaceAll("'", "''")}'"
              : "command -v -- '${Lower.split(' ').first.replaceAll("'", r"'\''")}'",
          Description: '确认可执行文件是否在 PATH 中',
        ),
      );
    }
    return Fixes;
  }

  Future<void> LoadForDevice(String Fingerprint) async {
    try {
      final Raw = await _Store.Read(StorageKey);
      if (Raw == null || Raw.isEmpty) return;
      final All = jsonDecode(Raw);
      if (All is! Map) return;
      final Device = All[Fingerprint];
      if (Device is! Map) return;
      _Commands.clear();
      _Cwds.clear();
      if (Device['commands'] is List) {
        for (final Row in Device['commands'] as List) {
          final Entry = TerminalCommandEntry.FromJson(Row);
          if (Entry != null && Entry.Trusted) _Commands.add(Entry);
        }
      }
      if (Device['cwds'] is List) {
        _Cwds.addAll((Device['cwds'] as List).whereType<String>());
      }
    } catch (_) {}
  }

  Future<void> SaveForDevice(String Fingerprint) async {
    try {
      await _Store.UpdateMap(StorageKey, (All) {
        All[Fingerprint] = {
          'schemaVersion': 2,
          'commands': _Commands.map((C) => C.ToJson()).toList(),
          'cwds': _Cwds,
        };
      });
    } catch (_) {}
  }

  void Clear() {
    _Commands.clear();
    _Cwds.clear();
  }
}
