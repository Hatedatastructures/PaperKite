import 'package:material_ui/material_ui.dart';

import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/winui3/winui3_controls.dart';
import '../session/workspace_session.dart';

/// 连接前展示当前偏好和发现来源，连接后只展示该观看目标的实际测量。
class DesktopConnection extends StatelessWidget {
  const DesktopConnection({
    super.key,
    required this.Model,
    required this.View,
    required this.Device,
    required this.OpenDetails,
    required this.OpenNetwork,
    required this.RequestFiles,
    this.OpenSessionFiles,
  });

  final WorkspaceController Model;
  final WorkspaceSnapshot View;
  final RemoteDevice Device;
  final VoidCallback OpenDetails, OpenNetwork, RequestFiles;
  final VoidCallback? OpenSessionFiles;

  (String, String) _Plan() {
    if (View.NetworkUnavailable) return ('网络暂不可用', '请确认连接方式');
    final Mode = View.Network?.RouteMode;
    if (Mode == 'relay') return ('仅中继', '通过自建服务连接');
    if (Mode == 'proxy') return ('经代理', '通过代理访问自建服务');
    if (Device.Tailnet) {
      return ('Tailscale 组网', Device.Trusted ? '已自动发现这台电脑' : '首次连接需配对并由对方确认');
    }
    final Address = Device.Address;
    if (Device.Nearby) {
      final Policy = switch (Mode) {
        'lan' => '仅局域网',
        'direct' => '仅直连',
        'splitProxy' => '同网直连 · 跨网代理',
        _ => '局域网优先',
      };
      return (Policy, Address.isEmpty ? '同网发现' : Address);
    }
    final Title = switch (Mode) {
      'lan' => '仅局域网',
      'direct' => '仅直连',
      'splitProxy' => '同网直连 · 跨网代理',
      _ => '自动选路',
    };
    // 中继配对记录中的地址可能是服务器地址，不能当成对方的局域网地址。
    if (Mode == 'lan' && Device.Hub) return (Title, '等待同网发现');
    if (Device.AccountOnline) return (Title, '通过账号查找设备');
    if (Device.Hub) return (Title, '通过自建服务查找设备');
    if (Device.Trusted && Address.isNotEmpty) return (Title, '上次地址  $Address');
    return (Title, '请确认对方已开启接收');
  }

  String _Previous() {
    if (View.Viewing(Device) && Device.LastConnected <= 0) return '本次已连接';
    if (Device.NeedsPairing) return '连接前需要配对';
    if (Device.LastConnected <= 0) return '尚未连接';
    if (Device.LastConnected > 253402300799) return '上次连接时间未知';
    final Time = DateTime.fromMillisecondsSinceEpoch(
      Device.LastConnected * 1000,
    );
    String Two(int N) => N.toString().padLeft(2, '0');
    return '上次连接  ${Time.year}/${Two(Time.month)}/${Two(Time.day)} ${Two(Time.hour)}:${Two(Time.minute)}';
  }

  String _Latency(String Label, double Ms) =>
      '$Label ${Ms < 0.01 ? '<0.01' : Ms.toStringAsFixed(Ms < 10 ? 2 : 1)} ms';

  Widget? _Files() {
    final Attached = OpenSessionFiles != null && View.Viewing(Device);
    final Independent =
        View.SupportsFileSessions &&
        View.CanConnect &&
        Device.Trusted &&
        !Device.IsMobile &&
        !View.NetworkUnavailable;
    if (!Attached && !Independent) return null;
    final File = View.File;
    if (Attached && File.Stage != 'idle' && !File.CanSend) {
      return WinUiSurface(
        Radius: 8,
        PaddingValue: const EdgeInsets.symmetric(horizontal: 16, vertical: 12),
        Child: FileControls(Model, View.Generation, InlineTransfer: true),
      );
    }
    final Area = 'device-${Device.Id}';
    final Available = Attached ? View.FileEnabled : !Model.Busy(Area);
    void Open() {
      final Current = Model.View;
      if (Current == null || !Available) return;
      if (Attached) {
        if (Current.Generation == View.Generation &&
            Current.Viewing(Device) &&
            Current.FileEnabled &&
            Current.File.CanSend)
          OpenSessionFiles!();
      } else if (Current.CanConnect &&
          Current.SupportsFileSessions &&
          !Current.NetworkUnavailable &&
          !Model.Busy(Area) &&
          Current.DesktopDevices.any(
            (D) => D.Id == Device.Id && D.Trusted && !D.PhoneHost,
          )) {
        RequestFiles();
      }
    }

    return WinUiSurface(
      Radius: 8,
      Child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          WinUiSettingsRow(
            key: const ValueKey('desktop-files'),
            IconValue: WorkspaceSymbols.FolderOpen,
            Title: '文件传输',
            Description: !Attached
                ? '单独收发文件，无需进入桌面'
                : !Available
                ? '当前会话未开放文件传输'
                : '收发文件时由接收方确认保存位置',
            OnTap: Available ? Open : null,
            Trailing: Available
                ? const FluentLineIcon(
                    WorkspaceSymbols.ChevronRight,
                    SizeValue: 13,
                  )
                : null,
          ),
          if (Attached && File.Stage != 'idle')
            Padding(
              padding: const EdgeInsets.fromLTRB(18, 0, 18, 12),
              child: FileControls(Model, View.Generation, InlineTransfer: true),
            ),
        ],
      ),
    );
  }

  @override
  Widget build(BuildContext Context) {
    final Link = View.Viewing(Device) ? View.Link : null;
    final (Plan, Address) = _Plan();
    final Profile = Device.Trusted
        ? '已配对'
        : Device.NeedsPairing
        ? '待配对'
        : Device.Account
        ? '同账号'
        : '同网设备';
    final Path = _Shortcut(
      key: const ValueKey('desktop-network'),
      IconValue: Device.Tailnet || Link?.Route.startsWith('Tailscale') == true
          ? WorkspaceSymbols.Globe
          : WorkspaceSymbols.Network,
      Title: Link?.Route ?? Plan,
      Subtitle: Link == null
          ? Address
          : View.FilesOnly
          ? '仅收发文件'
          : Link.MediaRtt != null
          ? _Latency('媒体往返', Link.MediaRtt!)
          : '媒体连接已建立',
      Hint: '网络与服务',
      OnTap: OpenNetwork,
    );
    final Details = _Shortcut(
      key: const ValueKey('desktop-about'),
      IconValue: WorkspaceSymbols.Monitor,
      Title: '${Device.System.isEmpty ? '电脑' : Device.System} · $Profile',
      Subtitle: _Previous(),
      Hint: '查看设备详情',
      OnTap: OpenDetails,
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        const SizedBox(height: 14),
        LayoutBuilder(
          builder: (Context, Bounds) {
            final Stack =
                Bounds.maxWidth <
                536 * MediaQuery.textScalerOf(Context).scale(1);
            if (Stack)
              return Column(
                children: [Path, const SizedBox(height: 8), Details],
              );
            return Row(
              children: [
                Expanded(child: Path),
                const SizedBox(width: 10),
                Expanded(child: Details),
              ],
            );
          },
        ),
        if (_Files() case final Panel?) ...[const SizedBox(height: 10), Panel],
        if (Link != null && !View.FilesOnly) ...[
          const SizedBox(height: 10),
          WinUiSurface(
            Radius: 8,
            Child: WinUiSettingsRow(
              IconValue: WorkspaceSymbols.Activity,
              Title: Link.FastInput ? '快速输入 · UDP' : '标准输入',
              Description: Link.InputRtt == null
                  ? null
                  : _Latency('输入往返', Link.InputRtt!),
              Trailing: Text(
                [
                  if (View.SessionQuality.DataSaver == true &&
                      View.DamageSupported == true &&
                      !View.Recording)
                    '动态省流',
                  if (Link.Width > 0 && Link.Height > 0)
                    '${Link.Width} × ${Link.Height}',
                  if (Link.Fps > 0) '${Link.Fps} FPS',
                ].join(' · '),
              ),
            ),
          ),
        ],
      ],
    );
  }
}

class _Shortcut extends StatelessWidget {
  const _Shortcut({
    super.key,
    required this.IconValue,
    required this.Title,
    required this.Subtitle,
    required this.Hint,
    required this.OnTap,
  });

  final IconData IconValue;
  final String Title, Subtitle, Hint;
  final VoidCallback OnTap;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Semantics(
      button: true,
      label: '$Hint，$Title，$Subtitle',
      excludeSemantics: true,
      onTap: OnTap,
      child: Tooltip(
        message: Hint,
        child: WinUiSurface(
          Radius: 8,
          Child: InkWell(
            onTap: OnTap,
            hoverColor: T.SubtleHover,
            focusColor: T.AccentSubtle,
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 17, vertical: 14),
              child: Row(
                children: [
                  FluentLineIcon(IconValue, SizeValue: 20),
                  const SizedBox(width: 14),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text(
                          Title,
                          style: TextStyle(
                            fontSize: 14,
                            height: 1.35,
                            color: T.Ink,
                          ),
                          maxLines: 1,
                          overflow: TextOverflow.ellipsis,
                        ),
                        const SizedBox(height: 3),
                        Text(
                          Subtitle,
                          style: TextStyle(
                            fontSize: 12,
                            height: 1.35,
                            color: T.InkSecondary,
                          ),
                          maxLines: 2,
                          overflow: TextOverflow.ellipsis,
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(width: 7),
                  FluentLineIcon(
                    WorkspaceSymbols.ChevronRight,
                    SizeValue: 13,
                    ColorValue: T.IconInk,
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }
}
