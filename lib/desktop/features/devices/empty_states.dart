import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';
import '../../core/workspace.dart';
import 'device_cards.dart';
import 'device_detail_pane.dart';

class FirstRunEmptyState extends StatelessWidget {
  const FirstRunEmptyState({
    super.key,
    required this.View,
    required this.PageHeight,
    required this.Add,
    required this.Paste,
    required this.Receive,
    required this.OpenNetwork,
  });

  final WorkspaceSnapshot View;
  final double PageHeight;
  final VoidCallback Add, Paste, Receive, OpenNetwork;

  String get _ReceiveHint {
    if (!View.ReceiverStateAvailable) return '正在确认本机接收状态';
    if (!View.CanManageReceiver) return '查看本机接收状态和管理权限';
    if (View.PairingCode.isNotEmpty) return '添加码已生成，打开后复制或扫码';
    return View.Accepting ? '已允许远控，生成添加码交给对方' : '在本机开启接收，生成添加码';
  }

  String get _NetworkHint {
    final Net = View.Tailnet!;
    if (View.RelayOnly) return '查看当前连接方式和限制';
    if (!Net.Enabled) return '两台电脑不在同一网络时，设置异地访问';
    if (Net.Connected) return '异地访问已开启，请在对方电脑上开启接收';
    return switch (Net.State) {
      'missing' => '还需安装 Tailscale，查看下载方式',
      'signedOut' => '在 Tailscale 登录后即可查找电脑',
      'checking' || 'starting' => '正在检查异地访问状态…',
      _ => '异地访问暂不可用，查看解决方法',
    };
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Start = Dark ? const Color(0xFF152942) : const Color(0xFFECF4FF);
    final End = Dark ? const Color(0xFF11233E) : const Color(0xFFD5E9FF);
    final Height = (PageHeight - 286).clamp(190.0, 276.0);
    final Hero = WinUiSurface(
      Radius: 12,
      BorderColor: T.LayerStroke,
      Background: Start,
      Child: LayoutBuilder(
        builder: (Context, Bounds) {
          final Compact =
              Bounds.maxWidth < 540 * MediaQuery.textScalerOf(Context).scale(1);
          final Inset = Compact ? 18.0 : 30.0;
          return Stack(
            alignment: Alignment.centerLeft,
            children: [
              const Positioned.fill(
                child: FractionallySizedBox(
                  widthFactor: 0.78,
                  alignment: Alignment.centerRight,
                  child: WelcomeWallpaper(),
                ),
              ),
              Positioned.fill(
                child: DecoratedBox(
                  decoration: BoxDecoration(
                    gradient: LinearGradient(
                      colors: [
                        Start,
                        Start,
                        End.withValues(alpha: Compact ? 0.90 : 0.70),
                        End.withValues(alpha: 0),
                      ],
                      stops: Compact
                          ? const [0, 0.55, 0.83, 1]
                          : const [0, 0.38, 0.56, 0.81],
                    ),
                  ),
                ),
              ),
              ConstrainedBox(
                constraints: BoxConstraints(minHeight: Height),
                child: Padding(
                  padding: EdgeInsets.all(Inset),
                  child: SizedBox(
                    width: Compact ? Bounds.maxWidth * 0.81 : 274,
                    child: Column(
                      mainAxisSize: MainAxisSize.min,
                      mainAxisAlignment: MainAxisAlignment.center,
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        Text(
                          '连接另一台电脑',
                          style: TextStyle(
                            fontSize: Compact ? 20 : 26,
                            fontWeight: FontWeight.w700,
                            color: T.Ink,
                            height: 1.3,
                          ),
                        ),
                        const SizedBox(height: 12),
                        Text(
                          View.RelayOnly
                              ? '请对方在「本机接收」生成中继添加码，\n然后在这里添加设备。'
                              : '请在另一台电脑上打开「本机接收」。\n同一网络下的电脑会自动出现在这里。',
                          style: TextStyle(
                            fontSize: 13,
                            height: 1.65,
                            color: T.InkSecondary,
                          ),
                        ),
                        SizedBox(height: Compact ? 16 : 22),
                        Wrap(
                          spacing: 8,
                          runSpacing: 6,
                          children: [
                            WorkbenchAddDeviceButton(View: View, Add: Add),
                            Tooltip(
                              message: '粘贴添加码 (Ctrl+V)',
                              child: WinUiButton(
                                Label: '粘贴添加码',
                                OnPressed: View.CanConnect ? Paste : null,
                              ),
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                ),
              ),
            ],
          );
        },
      ),
    );
    if (!View.SupportsHosting && View.Tailnet == null) return Hero;
    final Arrow = FluentLineIcon(
      WorkspaceSymbols.ChevronRight,
      SizeValue: 13,
      ColorValue: T.InkSecondary,
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Hero,
        const SizedBox(height: 12),
        WinUiSurface(
          Child: Column(
            children: [
              if (View.SupportsHosting)
                WinUiSettingsRow(
                  key: const ValueKey('start-receive'),
                  Title: '让别人连接这台电脑',
                  Description: _ReceiveHint,
                  IconValue: WorkspaceSymbols.Inbox,
                  Trailing: Arrow,
                  OnTap: Receive,
                ),
              if (View.SupportsHosting && View.Tailnet != null)
                Divider(
                  height: 1,
                  indent: 53,
                  endIndent: 18,
                  color: T.DividerStroke,
                ),
              if (View.Tailnet != null)
                WinUiSettingsRow(
                  key: const ValueKey('start-network'),
                  Title: '连接异地电脑',
                  Description: _NetworkHint,
                  IconValue: WorkspaceSymbols.Globe,
                  Trailing: Arrow,
                  OnTap: OpenNetwork,
                ),
            ],
          ),
        ),
      ],
    );
  }
}
