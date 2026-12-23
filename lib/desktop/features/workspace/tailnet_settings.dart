import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:material_ui/material_ui.dart';

import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/winui3/winui3_controls.dart';
import '../../widgets/workspace/workspace_widgets.dart';

/// 开关控制异地发现和组网接入。是否允许本机被控制仍取决于本机接收和逐台授权。
class TailnetSettings extends StatelessWidget {
  const TailnetSettings(
    this.Model, {
    super.key,
    this.OpenReceive,
    this.OpenDevice,
    this.OpenDirectory,
  });

  final WorkspaceController Model;
  final VoidCallback? OpenReceive, OpenDirectory;
  final ValueChanged<RemoteDevice>? OpenDevice;

  Future<void> _Change(bool Enabled) async {
    if (Model.Busy('tailnet')) return;
    await Model.Run('tailnet', 'network', {'tailnetEnabled': Enabled});
    // 服务确认写入后，快照事件可能还在途中。只刷新一次，不重复提交开关。
    if (Model.Issue('tailnet') == null &&
        Model.View?.Tailnet?.Enabled != Enabled) {
      await Model.Refresh();
    }
  }

  (String, String, WinUiBadgeTone) _Status(
    WorkspaceSnapshot View,
    WorkspaceTailnet Net,
  ) {
    const Warning = WinUiBadgeTone.Warning;
    const Checking = WinUiBadgeTone.Accent;
    if (View.RelayOnly) {
      return ('受限', '当前路径仅允许中继。请在「高级设置 → 网络偏好」改用自动选路。', Warning);
    }
    if (Net.Connected) {
      final Devices = Net.Count == 0
          ? '请在另一台电脑上开启异地访问和本机接收'
          : '已发现 ${Net.Count} 台电脑';
      final Local = View.ReceivingTailnet
          ? '本机可接收异地请求'
          : !View.SupportsHosting
          ? '本机仅用于发起连接'
          : !View.ReceiverStateAvailable
          ? '暂时无法确认接收状态'
          : !View.CanManageReceiver
          ? '当前账户无法管理接收'
          : !View.Accepting
          ? '如需别人连接本机，请开启「本机接收」'
          : '本机异地接收尚未就绪';
      return ('已连接', '$Devices。$Local。', WinUiBadgeTone.Success);
    }
    return switch (Net.State) {
      'checking' || 'off' => ('检查中', '正在检查本机的 Tailscale 状态…', Checking),
      'missing' => ('未安装', '本机未安装 Tailscale。请在两台电脑上安装并登录。', Warning),
      'signedOut' => (
        '待登录',
        '请从 Windows 托盘打开 Tailscale，登录并加入对方所在的网络。',
        Warning,
      ),
      'stopped' => ('已断开', '请从 Windows 托盘打开 Tailscale 并重新连接。', Warning),
      'starting' => ('连接中', '正在连接 Tailscale，连接后将自动查找电脑。', Checking),
      'routeConflict' => (
        '路由冲突',
        '请检查 Clash 等代理的 TUN 设置，避免接管 Tailscale 组网地址。',
        Warning,
      ),
      'blocked' => ('受限', '请检查 Tailscale 访问权限和防火墙是否允许两台电脑互通。', Warning),
      _ => ('暂不可用', '暂时无法读取 Tailscale 状态。请确认服务正在运行且当前账户有权限。', Warning),
    };
  }

  @override
  Widget build(BuildContext Context) {
    final View = Model.View!;
    final Net = View.Tailnet!;
    final Saving = Model.Busy('tailnet');
    final Disabled =
        Saving ||
        Model.Busy('reloadPreferences') ||
        View.NetworkReadOnly ||
        View.NetworkUnavailable ||
        (!Net.Enabled && View.RelayOnly);
    final (Label, Detail, Tone) = _Status(View, Net);
    final Missing = Net.Enabled && !View.RelayOnly && Net.State == 'missing';
    final Ready = Net.Connected && !View.RelayOnly && !Saving;
    final Peers = Ready && Net.Count > 0
        ? View.DesktopDevices.where((D) => D.Tailnet && D.Nearby).toList()
        : const <RemoteDevice>[];
    final CanReceive =
        Ready &&
        !View.Accepting &&
        View.SupportsHosting &&
        View.ReceiverStateAvailable &&
        View.CanManageReceiver &&
        !View.PersonalControl &&
        OpenReceive != null;
    final T = FluentTokens.FromContext(Context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        WinUiSettingsRow(
          Title: '启用异地访问',
          IconValue: WorkspaceSymbols.Globe,
          Description: '两台电脑分别安装并登录 Tailscale，加入同一网络。仅在局域网内使用时可跳过。',
          Trailing: Semantics(
            label: '启用异地访问',
            enabled: !Disabled,
            toggled: Net.Enabled,
            onTap: Disabled ? null : () => _Change(!Net.Enabled),
            excludeSemantics: true,
            child: fluent.ToggleSwitch(
              key: const ValueKey('tailnet-toggle'),
              checked: Net.Enabled,
              onChanged: Disabled ? null : _Change,
              semanticLabel: '启用异地访问',
            ),
          ),
        ),
        if (Net.Enabled || View.RelayOnly || Saving) ...[
          _Divider(T),
          Semantics(
            liveRegion: true,
            child: WinUiSettingsRow(
              IconValue: WorkspaceSymbols.Network,
              Title: 'Tailscale',
              Description: Saving ? '正在保存异地访问设置…' : Detail,
              Trailing: Missing && !Saving
                  ? WinUiButton(
                      Label: '打开下载页',
                      Compact: true,
                      OnPressed: Model.Busy('openTailscale')
                          ? null
                          : () => Model.Run('openTailscale', 'openTailscale'),
                    )
                  : WinUiStatusBadge(
                      Label: Saving ? '保存中' : Label,
                      Tone: Saving ? WinUiBadgeTone.Accent : Tone,
                    ),
            ),
          ),
        ],
        if ((Peers.isNotEmpty && OpenDevice != null && OpenDirectory != null) ||
            CanReceive)
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 0, 18, 12),
            child: Wrap(
              alignment: WrapAlignment.end,
              spacing: 8,
              runSpacing: 6,
              children: [
                if (CanReceive)
                  WinUiButton(
                    Label: '前往本机接收',
                    Compact: true,
                    OnPressed: OpenReceive,
                  ),
                if (Peers.isNotEmpty &&
                    OpenDevice != null &&
                    OpenDirectory != null)
                  WinUiButton(
                    Label: Peers.length == 1
                        ? '查看 ${Peers.single.Name}'
                        : '查看设备列表',
                    Accent: true,
                    Compact: true,
                    OnPressed: Peers.length == 1
                        ? () => OpenDevice!(Peers.single)
                        : OpenDirectory,
                  ),
              ],
            ),
          ),
        if (Model.Issue('tailnet') != null ||
            (Missing && Model.Issue('openTailscale') != null))
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 0, 16, 8),
            child: CommandIssue(
              Model,
              Model.Issue('tailnet') != null ? 'tailnet' : 'openTailscale',
            ),
          ),
      ],
    );
  }
}

Widget _Divider(FluentTokens T) =>
    Divider(height: 1, indent: 53, endIndent: 18, color: T.DividerStroke);

/// 折叠时保留用户尚未保存的网络草稿。恢复原设置时直接露出需要修复的选项。
class AdvancedNetworkSettings extends StatefulWidget {
  const AdvancedNetworkSettings({
    super.key,
    required this.Rows,
    required this.Recovering,
  });

  final List<Widget> Rows;
  final bool Recovering;

  @override
  State<AdvancedNetworkSettings> createState() =>
      _AdvancedNetworkSettingsState();
}

class _AdvancedNetworkSettingsState extends State<AdvancedNetworkSettings> {
  late bool _Expanded = widget.Recovering;

  @override
  void didUpdateWidget(AdvancedNetworkSettings Old) {
    super.didUpdateWidget(Old);
    if (!Old.Recovering && widget.Recovering) _Expanded = true;
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Semantics(
          expanded: _Expanded,
          child: WinUiSettingsRow(
            Title: '高级设置',
            Description: '接收网卡、手动连接、自建服务与代理',
            IconValue: WorkspaceSymbols.SlidersHorizontal,
            OnTap: () => setState(() => _Expanded = !_Expanded),
            Trailing: RotatedBox(
              quarterTurns: _Expanded ? 3 : 1,
              child: FluentLineIcon(
                WorkspaceSymbols.ChevronRight,
                SizeValue: 12,
                ColorValue: T.InkSecondary,
              ),
            ),
          ),
        ),
        Visibility(
          visible: _Expanded,
          maintainState: true,
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              for (final RowValue in widget.Rows) ...[_Divider(T), RowValue],
            ],
          ),
        ),
      ],
    );
  }
}
