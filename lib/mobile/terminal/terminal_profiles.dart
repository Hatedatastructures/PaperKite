import 'dart:io';

/// 检测到的本地终端 Profile 描述（对应 VS Code `terminalPlatformConfiguration.ts`）。
class TerminalProfile {
  const TerminalProfile({
    required this.Name,
    required this.Path,
    this.Args = const [],
    this.Icon = 'terminal',
    this.Available = false,
  });

  final String Name;
  final String Path;
  final List<String> Args;
  final String Icon;
  final bool Available;
}

/// 终端 Profile 检测服务。
/// 注：远端宿主 `OpenTerminal` 协议目前自动选择 pwsh / Windows PowerShell 或 bash / zsh，
/// 不改协议的前提下仅在设置页展示检测结果与默认值，不伪造未接入的指定 shell 启动。
class TerminalProfileService {
  static List<TerminalProfile> DetectLocalProfiles() {
    if (Platform.isWindows) {
      final ProgramFiles = Platform.environment['ProgramFiles'] ?? r'C:\Program Files';
      final SystemRoot = Platform.environment['SystemRoot'] ?? r'C:\Windows';
      final Candidates = [
        TerminalProfile(
          Name: 'PowerShell 7',
          Path: '$ProgramFiles\\PowerShell\\7\\pwsh.exe',
          Args: const ['-NoLogo', '-NoProfile'],
          Icon: 'powershell',
        ),
        TerminalProfile(
          Name: 'Windows PowerShell',
          Path: '$SystemRoot\\System32\\WindowsPowerShell\\v1.0\\powershell.exe',
          Args: const ['-NoLogo', '-NoProfile'],
          Icon: 'powershell',
        ),
        TerminalProfile(
          Name: '命令提示符 (cmd)',
          Path: '$SystemRoot\\System32\\cmd.exe',
          Icon: 'cmd',
        ),
        TerminalProfile(
          Name: 'Git Bash',
          Path: '$ProgramFiles\\Git\\bin\\bash.exe',
          Args: const ['--login', '-i'],
          Icon: 'bash',
        ),
        TerminalProfile(
          Name: 'WSL',
          Path: '$SystemRoot\\System32\\wsl.exe',
          Icon: 'linux',
        ),
      ];
      return [
        for (final P in Candidates)
          TerminalProfile(
            Name: P.Name,
            Path: P.Path,
            Args: P.Args,
            Icon: P.Icon,
            Available: File(P.Path).existsSync(),
          ),
      ];
    }
    const UnixCandidates = [
      ('/bin/bash', 'Bash', 'bash'),
      ('/bin/zsh', 'Zsh', 'zsh'),
      ('/usr/bin/zsh', 'Zsh', 'zsh'),
      ('/usr/bin/fish', 'Fish', 'fish'),
      ('/bin/sh', 'POSIX sh', 'terminal'),
    ];
    return [
      for (final (Path, Name, Icon) in UnixCandidates)
        if (File(Path).existsSync())
          TerminalProfile(Name: Name, Path: Path, Icon: Icon, Available: true),
    ];
  }
}
