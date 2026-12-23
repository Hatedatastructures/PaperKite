import 'package:flutter/foundation.dart'
    show TargetPlatform, defaultTargetPlatform;
import 'package:material_ui/material_ui.dart';

import '../../core/workspace.dart';
import '../../widgets/winui3/winui3_controls.dart';

/// 设备详情中可选入口的文案。入口不替代纸鸢连接，只打开系统远程桌面客户端。
const String WindowsRdpLabel = '用 Windows 远程桌面连接';

/// 判断快照里的设备是否满足本地展示条件：已配对的 Windows 电脑，且当前在
/// 局域网发现或已验证的组网应答中可见。真正的信任、地址、会话和路由仍由原生端复核。
String? WindowsRdpHost(RemoteDevice Device) {
  if (!Device.SupportsHardware || !Device.Nearby) return null;
  return IsWindowsRdpHost(Device.Address) ? Device.Address : null;
}

/// 只在 Windows 主控工作区（而非本机接收或其它平台）提供这条可选入口。
bool WindowsRdpAvailable(WorkspaceSnapshot? View, RemoteDevice Device) =>
    View?.SupportsConnectionHistory == true &&
    defaultTargetPlatform == TargetPlatform.windows &&
    WindowsRdpHost(Device) != null;

/// 与 `IPv4::Parse` / `IPv4::IsLocalRange()` 对齐的纯数字点分 IPv4 检查。
bool IsWindowsRdpHost(String Text) {
  final Match = RegExp(
    r'^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$',
  ).firstMatch(Text);
  if (Match == null) return false;
  final Parts = List<int>.generate(
    4,
    (Index) => int.parse(Match.group(Index + 1)!),
  );
  if (Parts.any((Part) => Part > 255) || Parts.join('.') != Text) return false;
  final First = Parts[0], Second = Parts[1];
  if (First == 0 || First == 127 || First >= 224) return false;
  return First == 10 ||
      (First == 172 && Second >= 16 && Second <= 31) ||
      (First == 192 && Second == 168) ||
      (First == 169 && Second == 254) ||
      (First == 100 && Second >= 64 && Second <= 127);
}

/// 单击入口后的明确确认。返回真才允许发出一条 `windowsRdp` 命令。
Future<bool> ConfirmWindowsRdp(
  BuildContext Context,
  RemoteDevice Device,
  String Host,
) async {
  final Confirmed = await showDialog<bool>(
    context: Context,
    barrierDismissible: false,
    builder: (Panel) => _WindowsRdpConfirmation(Device: Device, Host: Host),
  );
  return Confirmed == true;
}

class _WindowsRdpConfirmation extends StatelessWidget {
  const _WindowsRdpConfirmation({required this.Device, required this.Host});

  final RemoteDevice Device;
  final String Host;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Note = TextStyle(fontSize: 13, height: 1.55, color: T.InkSecondary);
    return AlertDialog(
      key: const ValueKey('windows-rdp-confirm'),
      semanticLabel: '确认用 Windows 远程桌面连接',
      backgroundColor: T.Night ? T.MicaBase : const Color(0xfff9f9f9),
      surfaceTintColor: Colors.transparent,
      shape: RoundedRectangleBorder(
        borderRadius: BorderRadius.circular(9),
        side: BorderSide(color: T.FlyoutStroke),
      ),
      titlePadding: const EdgeInsets.fromLTRB(24, 16, 24, 8),
      contentPadding: const EdgeInsets.fromLTRB(24, 0, 24, 4),
      actionsPadding: const EdgeInsets.fromLTRB(16, 4, 20, 12),
      title: Text(
        '确认用 Windows 远程桌面连接',
        style: TextStyle(
          fontSize: 18,
          color: T.Ink,
          fontWeight: FontWeight.w600,
        ),
      ),
      content: SizedBox(
        width: 440,
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          mainAxisSize: MainAxisSize.min,
          children: [
            Text(
              '${Device.Name} · 主机 IPv4：$Host',
              key: const ValueKey('windows-rdp-host'),
              style: TextStyle(fontSize: 14, color: T.Ink),
            ),
            const SizedBox(height: 10),
            Text('将打开 Windows 自带的远程桌面客户端。', style: Note),
            const SizedBox(height: 8),
            Text('• 连接后，对方电脑的屏幕可能会锁定。', style: Note),
            Text(
              '• 对方需有可登录的 Windows 系统账户，并已开启“远程桌面”。Windows 家庭版不能接收远程桌面连接。',
              style: Note,
            ),
            Text('• 不经过纸鸢，没有纸鸢流量统计。', style: Note),
            const SizedBox(height: 8),
            Text('凭据由 Windows 远程桌面客户端处理。纸鸢不保存凭据，也不会修改系统设置。', style: Note),
          ],
        ),
      ),
      actions: [
        WinUiButton(
          Label: '取消',
          OnPressed: () => Navigator.pop(Context, false),
        ),
        WinUiButton(
          key: const ValueKey('windows-rdp-confirm-action'),
          Label: '继续连接',
          OnPressed: () => Navigator.pop(Context, true),
        ),
      ],
    );
  }
}
