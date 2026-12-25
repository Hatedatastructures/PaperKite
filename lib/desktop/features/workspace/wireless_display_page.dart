import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/winui3/winui3_controls.dart';
import '../../widgets/workspace/workspace_widgets.dart';
import 'pairing_code_card.dart';

enum _FlyoutPage { Root, Quality }

/// 无线副屏快捷控制面板，沿用远控会话窗口控制中心的紧凑菜单层级与交互。
class WirelessDisplayFlyout extends StatefulWidget {
  const WirelessDisplayFlyout({
    super.key,
    required this.Model,
    required this.Anchor,
    required this.Receive,
  });
  final WorkspaceController Model;
  final BuildContext Anchor;
  final VoidCallback Receive;

  @override
  State<WirelessDisplayFlyout> createState() => _WirelessDisplayFlyoutState();
}

class _WirelessDisplayFlyoutState extends State<WirelessDisplayFlyout> {
  _FlyoutPage _Page = _FlyoutPage.Root;
  bool _MyDevicesOpen = true;
  bool _NearbyOpen = true;
  String? _Selected;
  String _QualityPreset = '清晰';
  String _TargetPreset = '1920×1080';
  String _TargetOrientation = '横屏';
  int _TargetRefresh = 60;

  WorkspaceController get _Model => widget.Model;

  static bool _IsPhoneOrTablet(RemoteDevice Device) =>
      Device.IsMobile || Device.PhoneHost;

  String get _ResolutionShort => switch (_TargetPreset) {
    '1920×1080' => '1080p',
    '2560×1600' => '1600p',
    '3840×2160' => '4K',
    _ => _TargetPreset,
  };

  String get _QualitySummary =>
      '$_ResolutionShort · ${_TargetRefresh}Hz · $_QualityPreset';

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Animations = !MediaQuery.disableAnimationsOf(Context);
    return LayoutBuilder(
      builder: (Context, Bounds) {
        final Anchor = widget.Anchor.mounted
            ? widget.Anchor.findRenderObject() as RenderBox?
            : null;
        final Origin = Anchor != null && Anchor.attached && Anchor.hasSize
            ? Anchor.localToGlobal(Anchor.size.bottomRight(Offset.zero))
            : Offset(Bounds.maxWidth, 44);
        final Point = Origin.isFinite ? Origin : Offset(Bounds.maxWidth, 44);
        final Width = math.min(316.0, math.max(0.0, Bounds.maxWidth - 16));
        final Left = (Point.dx + 4 - Width).clamp(
          8.0,
          math.max(8.0, Bounds.maxWidth - Width - 8),
        );
        return Padding(
          padding: EdgeInsets.fromLTRB(
            Left.toDouble(),
            (Point.dy + 5).clamp(0.0, math.max(0.0, Bounds.maxHeight - 88)),
            8,
            10,
          ),
          child: Align(
            alignment: Alignment.topLeft,
            child: SizedBox(
              key: const ValueKey('wireless-display-flyout'),
              width: Width,
              child: Material(
                color: Colors.transparent,
                surfaceTintColor: Colors.transparent,
                elevation: PopupMenuTheme.of(Context).elevation ?? 8,
                shadowColor: T.ShadowColor,
                shape: PopupMenuTheme.of(Context).shape,
                clipBehavior: Clip.antiAlias,
                child: WinUiFlyout(
                  Radius: 8,
                  Child: AnimatedSize(
                    duration: Animations
                        ? const Duration(milliseconds: 140)
                        : Duration.zero,
                    alignment: Alignment.topCenter,
                    curve: Curves.easeOutCubic,
                    child: SingleChildScrollView(
                      primary: false,
                      padding: const EdgeInsets.all(6),
                      child: ListenableBuilder(
                        listenable: _Model,
                        builder: (Context, _) => _Page == _FlyoutPage.Quality
                            ? _QualityView(Context, T)
                            : _RootView(Context, T),
                      ),
                    ),
                  ),
                ),
              ),
            ),
          ),
        );
      },
    );
  }

  Widget _QualityView(BuildContext Context, FluentTokens T) {
    final Active = _Model.View?.Active == true;
    final Muted = TextStyle(fontSize: 12, color: T.InkSecondary);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      mainAxisSize: MainAxisSize.min,
      children: [
        _MenuRow(
          T: T,
          IconValue: WorkspaceSymbols.ArrowLeft,
          Label: '返回',
          Detail: '画质',
          OnTap: () => setState(() => _Page = _FlyoutPage.Root),
        ),
        _GroupDivider(T),
        Padding(
          padding: const EdgeInsets.fromLTRB(10, 4, 10, 2),
          child: Text('画质档位', style: Muted),
        ),
        for (final Preset in const ['清晰', '高码率', '流畅'])
          _CheckRow(
            T: T,
            Label: Preset,
            Checked: _QualityPreset == Preset,
            Detail: switch (Preset) {
              '清晰' => '平衡清晰度',
              '高码率' => '文本更锐利',
              _ => '低带宽优先',
            },
            OnTap: () {
              setState(() => _QualityPreset = Preset);
              if (!Active) {
                return;
              }
              final BitrateKbps = switch (Preset) {
                '高码率' => 24000,
                '流畅' => 8000,
                _ => 14000,
              };
              final Parts = _TargetPreset.split('×');
              final BaseW = int.tryParse(Parts.first) ?? 1920;
              final BaseH = int.tryParse(Parts.last) ?? 1080;
              final Portrait = _TargetOrientation == '竖屏';
              _Model.Run('quality', 'setQuality', {
                'width': Portrait ? BaseH : BaseW,
                'height': Portrait ? BaseW : BaseH,
                'fps': _TargetRefresh,
                'bitrateKbps': BitrateKbps,
              });
            },
          ),
        _GroupDivider(T),
        Padding(
          padding: const EdgeInsets.fromLTRB(10, 4, 10, 2),
          child: Text('分辨率', style: Muted),
        ),
        for (final Preset in const ['1920×1080', '2560×1600', '3840×2160'])
          _CheckRow(
            T: T,
            Label: Preset,
            Checked: _TargetPreset == Preset,
            OnTap: () => setState(() => _TargetPreset = Preset),
          ),
        _GroupDivider(T),
        Padding(
          padding: const EdgeInsets.fromLTRB(10, 4, 10, 2),
          child: Text('方向', style: Muted),
        ),
        for (final Orientation in const ['横屏', '竖屏'])
          _CheckRow(
            T: T,
            Label: Orientation,
            Checked: _TargetOrientation == Orientation,
            OnTap: () => setState(() => _TargetOrientation = Orientation),
          ),
        _GroupDivider(T),
        Padding(
          padding: const EdgeInsets.fromLTRB(10, 4, 10, 2),
          child: Text('刷新率', style: Muted),
        ),
        for (final Hz in const [60, 90, 120])
          _CheckRow(
            T: T,
            Label: '$Hz 帧/秒',
            Checked: _TargetRefresh == Hz,
            OnTap: () => setState(() => _TargetRefresh = Hz),
          ),
      ],
    );
  }

  Widget _RootView(BuildContext Context, FluentTokens T) {
    final View = _Model.View;
    if (View == null || View.Approval != null) {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted && ModalRoute.of(context)?.isCurrent == true) {
          Navigator.pop(context);
        }
      });
      return const SizedBox.shrink();
    }
    final Connected = View.Hosting && View.Ready && View.WirelessDisplay;
    final Peer = View.Session.split(' · ').skip(1).join(' · ').trim();
    final MyDevices = View.Devices.where(
      (D) => _IsPhoneOrTablet(D) && (D.Account || D.Trusted),
    ).toList();
    final NearbyMobile = View.Devices.where(
      (D) => _IsPhoneOrTablet(D) && D.Nearby,
    ).toList();
    final Ready =
        View.Accepting && !View.InstalledReception && View.VirtualAvailable;
    final Route = View.Network?.RouteMode;
    final Lan =
        Route == 'lan' ||
        (!View.LanPairingRestricted &&
            !(View.Hub['enabled'] == true &&
                const {'relay', 'proxy'}.contains(Route)));
    final Relay =
        Route != 'lan' &&
        View.Hub['enabled'] == true &&
        View.Hub['online'] == true;
    final Pairing = View.PairingCodePending || View.PairingCode.isNotEmpty;
    final Description = Connected
        ? '将窗口拖出主屏边缘，即可移至副屏。'
        : View.Active
        ? '请先结束当前会话，再连接手机或平板。'
        : View.InstalledReception
        ? '请在被控端管理中检查本机接收和虚拟显示器。'
        : !View.Accepting
        ? '开启本机接收，用手机或平板扩展桌面。'
        : !View.VirtualAvailable
        ? '请先检查本机虚拟显示驱动。'
        : '在手机或平板选择「${View.Machine}」扩展桌面。';
    final Muted = TextStyle(
      fontSize: 12,
      height: 1.4,
      color: T.InkSecondary,
    );
    final MyOnlineCount = MyDevices.where(
      (D) => D.AccountOnline || D.Nearby,
    ).length;

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      mainAxisSize: MainAxisSize.min,
      children: [
        Padding(
          padding: const EdgeInsets.fromLTRB(10, 6, 4, 6),
          child: Row(
            children: [
              const FluentLineIcon(
                WorkspaceSymbols.MonitorSmartphone,
                SizeValue: 16,
              ),
              const SizedBox(width: 8),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      '无线副屏',
                      style: TextStyle(
                        fontSize: 14.5,
                        color: T.Ink,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                    Text(
                      Description,
                      maxLines: 2,
                      overflow: TextOverflow.ellipsis,
                      style: Muted,
                    ),
                  ],
                ),
              ),
              WinUiIconButton(
                Label: '刷新移动设备',
                IconValue: WorkspaceSymbols.RefreshCw,
                IconSize: 15,
                SizeValue: 28,
                OnPressed: _Model.Busy('devices')
                    ? null
                    : () => _Model.Run('devices', 'discover'),
              ),
            ],
          ),
        ),
        CommandIssue(_Model, 'devices'),
        CommandIssue(_Model, 'code'),
        CommandIssue(_Model, 'displayLayout'),
        _GroupDivider(T),
        _MenuRow(
          T: T,
          IconValue: WorkspaceSymbols.SlidersHorizontal,
          Label: '画质',
          Detail: _QualitySummary,
          OpensMenu: true,
          OnTap: () => setState(() => _Page = _FlyoutPage.Quality),
        ),
        if (Connected) ...[
          _GroupDivider(T),
          Padding(
            padding: const EdgeInsets.fromLTRB(10, 8, 6, 8),
            child: Row(
              children: [
                const FluentLineIcon(WorkspaceSymbols.Tablet, SizeValue: 16),
                const SizedBox(width: 10),
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        Peer.isEmpty ? '移动设备' : Peer,
                        overflow: TextOverflow.ellipsis,
                        maxLines: 1,
                        style: TextStyle(fontSize: 13.5, color: T.Ink),
                      ),
                      Text(
                        '已扩展到移动设备',
                        style: Muted.copyWith(color: T.Success),
                      ),
                    ],
                  ),
                ),
                WinUiButton(
                  Label: '断开副屏',
                  Compact: true,
                  OnPressed: _Model.Busy('session')
                      ? null
                      : () => _Model.Run('session', 'disconnect'),
                ),
              ],
            ),
          ),
          CommandIssue(_Model, 'session'),
        ] else if (Pairing && !View.Active) ...[
          _GroupDivider(T),
          Padding(
            padding: const EdgeInsets.all(6),
            child: View.PairingCode.isNotEmpty
                ? PairingCodeCard(
                    key: ValueKey(View.PairingCode),
                    Value: View.PairingCode,
                    Seconds: View.PairingSeconds,
                    Permanent: View.PairingPermanent,
                    Reusable: View.PairingReusable,
                    AutoApprovesPairing: View.AutoApprovesPairing,
                    Windowed: true,
                    Cancel: _Model.Busy('code')
                        ? null
                        : () => _Model.Run('code', 'cancelCode'),
                  )
                : InlineNotice(
                    '正在申请添加码…',
                    ActionLabel: '取消',
                    Action: () => _Model.Run('code', 'cancelCode'),
                  ),
          ),
        ] else ...[
          _GroupDivider(T),
          _SectionHeader(
            T: T,
            IconValue: WorkspaceSymbols.Tablet,
            Label: '我的设备',
            Detail: MyDevices.isEmpty
                ? '0 台'
                : (MyOnlineCount > 0
                      ? '$MyOnlineCount 台在线'
                      : '${MyDevices.length} 台'),
            Open: _MyDevicesOpen,
            OnTap: () => setState(() => _MyDevicesOpen = !_MyDevicesOpen),
          ),
          if (_MyDevicesOpen)
            if (MyDevices.isEmpty)
              Padding(
                padding: const EdgeInsets.fromLTRB(34, 2, 10, 8),
                child: Text(
                  '配对或登录同一账号后即可看到我的移动设备。',
                  style: Muted,
                ),
              )
            else
              for (final Device in MyDevices)
                _DeviceRow(Device, T, View, Device.AccountOnline || Device.Nearby),
          _GroupDivider(T),
          _SectionHeader(
            T: T,
            IconValue: WorkspaceSymbols.Smartphone,
            Label: '附近设备',
            Detail: NearbyMobile.isEmpty
                ? '暂未发现'
                : '${NearbyMobile.length} 台手机/平板',
            Open: _NearbyOpen,
            OnTap: () => setState(() => _NearbyOpen = !_NearbyOpen),
          ),
          if (_NearbyOpen)
            if (NearbyMobile.isEmpty)
              Padding(
                padding: const EdgeInsets.fromLTRB(34, 2, 10, 8),
                child: Text(
                  '暂未发现附近的手机或平板。',
                  style: Muted,
                ),
              )
            else
              for (final Device in NearbyMobile)
                _DeviceRow(Device, T, View, true, NearbySection: true),
        ],
        _GroupDivider(T),
        if (!View.Active && !Pairing && View.SupportsHosting)
          if (!Ready || !(Lan || Relay))
            _MenuRow(
              T: T,
              IconValue: WorkspaceSymbols.Inbox,
              Label: View.InstalledReception ? '打开被控端管理' : '前往本机接收',
              OpensMenu: true,
              OnTap: widget.Receive,
            )
          else
            _MenuRow(
              T: T,
              IconValue: WorkspaceSymbols.QrCode,
              Label: '配对手机或平板',
              OpensMenu: true,
              OnTap: View.CanConnect && !_Model.Busy('code')
                  ? () => _Model.Run('code', 'makeCode', {
                      'public': !Lan,
                      'durationSeconds': 120,
                      'reusable': false,
                    })
                  : null,
            ),
        _MenuRow(
          T: T,
          IconValue: WorkspaceSymbols.MonitorCog,
          Label: '布局方向',
          OpensMenu: true,
          OnTap: _Model.Busy('displayLayout')
              ? null
              : () async {
                  await _Model.Run('displayLayout', 'displayLayout');
                  if (mounted &&
                      _Model.Issue('displayLayout') == null &&
                      ModalRoute.of(context)?.isCurrent == true) {
                    Navigator.pop(context);
                  }
                },
        ),
      ],
    );
  }

  Widget _DeviceRow(
    RemoteDevice Device,
    FluentTokens T,
    WorkspaceSnapshot View,
    bool Online, {
    bool NearbySection = false,
  }) {
    final ExpandedRow = _Selected == '${NearbySection ? 'n' : 'm'}:${Device.Id}';
    final Hint = View.Active
        ? '请先结束当前会话。'
        : !View.Accepting
        ? '请先在电脑上开启本机接收。'
        : !View.VirtualAvailable
        ? '请先在本机接收中检查虚拟显示驱动。'
        : (Device.Trusted || Device.Account)
        ? '在「${Device.Name}」打开 PaperKite，进入「我的设备」发起扩展。'
        : '点击下方「配对手机或平板」与「${Device.Name}」完成局域网配对。';
    return Material(
      color: ExpandedRow ? T.AccentSubtle : Colors.transparent,
      borderRadius: BorderRadius.circular(5),
      child: InkWell(
        borderRadius: BorderRadius.circular(5),
        onTap: () => setState(
          () => _Selected = ExpandedRow
              ? null
              : '${NearbySection ? 'n' : 'm'}:${Device.Id}',
        ),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 7),
          child: Column(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Row(
                children: [
                  OsDeviceIcon(Device.System, SizeValue: 15),
                  const SizedBox(width: 9),
                  Expanded(
                    child: Text(
                      Device.Name,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(fontSize: 13.5, color: T.Ink),
                    ),
                  ),
                  const SizedBox(width: 6),
                  if (Online)
                    Container(
                      width: 6,
                      height: 6,
                      decoration: BoxDecoration(
                        shape: BoxShape.circle,
                        color: T.Success,
                      ),
                    )
                  else
                    Text(
                      Device.Account ? '同账号' : '已配对',
                      style: TextStyle(fontSize: 11.5, color: T.InkSecondary),
                    ),
                ],
              ),
              if (ExpandedRow)
                Padding(
                  padding: const EdgeInsets.only(left: 24, top: 4, bottom: 2),
                  child: Text(
                    Hint,
                    style: TextStyle(
                      color: T.InkSecondary,
                      fontSize: 11.5,
                      height: 1.4,
                    ),
                  ),
                ),
            ],
          ),
        ),
      ),
    );
  }
}

class _GroupDivider extends StatelessWidget {
  const _GroupDivider(this.T);
  final FluentTokens T;

  @override
  Widget build(BuildContext Context) => Padding(
    padding: const EdgeInsets.symmetric(vertical: 4, horizontal: 4),
    child: Divider(height: 1, thickness: 1, color: T.DividerStroke),
  );
}

class _SectionHeader extends StatelessWidget {
  const _SectionHeader({
    required this.T,
    required this.IconValue,
    required this.Label,
    required this.Detail,
    required this.Open,
    required this.OnTap,
  });

  final FluentTokens T;
  final IconData IconValue;
  final String Label;
  final String Detail;
  final bool Open;
  final VoidCallback OnTap;

  @override
  Widget build(BuildContext Context) => Material(
    color: Colors.transparent,
    borderRadius: BorderRadius.circular(5),
    child: InkWell(
      borderRadius: BorderRadius.circular(5),
      onTap: OnTap,
      child: ConstrainedBox(
        constraints: const BoxConstraints(minHeight: 34),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
          child: Row(
            children: [
              FluentLineIcon(IconValue, SizeValue: 16),
              const SizedBox(width: 10),
              Expanded(
                child: Text(
                  Label,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 13.5,
                    fontWeight: FontWeight.w500,
                    color: T.Ink,
                  ),
                ),
              ),
              const SizedBox(width: 8),
              Flexible(
                child: Text(
                  Detail,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(fontSize: 11.5, color: T.InkSecondary),
                ),
              ),
              const SizedBox(width: 4),
              AnimatedRotation(
                turns: Open ? 0.25 : 0,
                duration: MediaQuery.disableAnimationsOf(Context)
                    ? Duration.zero
                    : const Duration(milliseconds: 140),
                child: Icon(
                  WorkspaceSymbols.ChevronRight,
                  color: T.InkSecondary,
                  size: 14,
                ),
              ),
            ],
          ),
        ),
      ),
    ),
  );
}

class _MenuRow extends StatelessWidget {
  const _MenuRow({
    required this.T,
    required this.IconValue,
    required this.Label,
    this.Detail = '',
    this.OpensMenu = false,
    this.OnTap,
  });

  final FluentTokens T;
  final IconData IconValue;
  final String Label;
  final String Detail;
  final bool OpensMenu;
  final VoidCallback? OnTap;

  @override
  Widget build(BuildContext Context) {
    final Enabled = OnTap != null;
    final Ink = Enabled ? T.Ink : T.InkTertiary;
    return Material(
      color: Colors.transparent,
      borderRadius: BorderRadius.circular(5),
      child: InkWell(
        borderRadius: BorderRadius.circular(5),
        onTap: OnTap,
        child: ConstrainedBox(
          constraints: const BoxConstraints(minHeight: 34),
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
            child: Row(
              children: [
                FluentLineIcon(
                  IconValue,
                  SizeValue: 16,
                  Disabled: !Enabled,
                  ColorValue: Enabled ? null : T.InkTertiary,
                ),
                const SizedBox(width: 10),
                Expanded(
                  child: Text(
                    Label,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(fontSize: 13.5, color: Ink),
                  ),
                ),
                if (Detail.isNotEmpty) ...[
                  const SizedBox(width: 8),
                  Flexible(
                    child: Text(
                      Detail,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(fontSize: 11.5, color: T.InkSecondary),
                    ),
                  ),
                ],
                if (OpensMenu) ...[
                  const SizedBox(width: 4),
                  Icon(
                    WorkspaceSymbols.ChevronRight,
                    size: 14,
                    color: T.InkTertiary,
                  ),
                ],
              ],
            ),
          ),
        ),
      ),
    );
  }
}

class _CheckRow extends StatelessWidget {
  const _CheckRow({
    required this.T,
    required this.Label,
    required this.Checked,
    this.Detail = '',
    required this.OnTap,
  });

  final FluentTokens T;
  final String Label;
  final bool Checked;
  final String Detail;
  final VoidCallback OnTap;

  @override
  Widget build(BuildContext Context) => Material(
    color: Checked ? T.AccentSubtle : Colors.transparent,
    borderRadius: BorderRadius.circular(5),
    child: InkWell(
      borderRadius: BorderRadius.circular(5),
      onTap: OnTap,
      child: ConstrainedBox(
        constraints: const BoxConstraints(minHeight: 34),
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 6),
          child: Row(
            children: [
              SizedBox(
                width: 16,
                child: Center(
                  child: Checked
                      ? Container(
                          width: 5,
                          height: 5,
                          decoration: BoxDecoration(
                            shape: BoxShape.circle,
                            color: T.Accent,
                          ),
                        )
                      : null,
                ),
              ),
              const SizedBox(width: 10),
              Expanded(
                child: Text(
                  Label,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 13.5,
                    fontWeight: Checked ? FontWeight.w500 : FontWeight.w400,
                    color: T.Ink,
                  ),
                ),
              ),
              if (Detail.isNotEmpty) ...[
                const SizedBox(width: 8),
                Flexible(
                  child: Text(
                    Detail,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(fontSize: 11.5, color: T.InkSecondary),
                  ),
                ),
              ],
            ],
          ),
        ),
      ),
    ),
  );
}
