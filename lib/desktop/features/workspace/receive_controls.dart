import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';
import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/workspace/workspace_widgets.dart';
import 'devices_sliver.dart';
import 'pairing_code_card.dart';
import 'receive_invite.dart';

class ReceiveControls extends StatefulWidget {
  const ReceiveControls(
    this.Model, {
    super.key,
    required this.ConfigureHub,
    this.Windowed = false,
    this.Visible = true,
    this.RevokeMobile,
    this.OpenNetwork,
  });
  final WorkspaceController Model;
  final VoidCallback ConfigureHub;
  final bool Windowed, Visible;
  final DeviceAction? RevokeMobile;
  final VoidCallback? OpenNetwork;

  @override
  State<ReceiveControls> createState() => _ReceiveControlsState();
}

class _ReceiveControlsState extends State<ReceiveControls>
    with WidgetsBindingObserver {
  // Hub 数字码和 Windows 安装版代理只提供 2 分钟的短期码。
  static const _ShortCodeSeconds = 120;
  // 新宿主默认短期一次性，-2 与用户自定义的可重复两分钟码区分。
  static const _Once = -2;
  bool _ChangeDuration = false;
  late int _TtlPreset =
      widget.Windowed && widget.Model.View?.LanListening != null ? _Once : 0;
  ReceiveInvite? _Invite;
  final _CustomValue = TextEditingController(text: '24');
  String _CustomUnit = 'hours'; // minutes | hours | days

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
  }

  @override
  void didUpdateWidget(ReceiveControls Old) {
    super.didUpdateWidget(Old);
    if (!widget.Visible || Old.Model != widget.Model) _Invite?.Cancel();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState StateValue) {
    if (StateValue != AppLifecycleState.resumed) _Invite?.Cancel();
  }

  @override
  void dispose() {
    _Invite?.Cancel();
    WidgetsBinding.instance.removeObserver(this);
    _CustomValue.dispose();
    super.dispose();
  }

  Future<void> _MakeInviteCode() async {
    if (_Invite != null || !widget.Visible) return;
    final Invite = ReceiveInvite(widget.Model);
    setState(() => _Invite = Invite);
    try {
      await Invite.Start();
    } finally {
      if (mounted) setState(() => _Invite = null);
    }
  }

  int? _ResolveDurationSeconds() {
    if (_TtlPreset == _Once) return _ShortCodeSeconds;
    if (_TtlPreset >= 0) return _TtlPreset;
    final Raw = int.tryParse(_CustomValue.text.trim()) ?? 0;
    if (Raw <= 0) return null;
    final Factor = switch (_CustomUnit) {
      'minutes' => 60,
      'days' => 86400,
      _ => 3600,
    };
    // 原生运行时达到 50 年会转为永久码，不把用户指定的期限静默改成永久。
    const PermanentThreshold = 50 * 365 * 86400;
    return Raw < PermanentThreshold ~/ Factor ? Raw * Factor : null;
  }

  Widget _PairingOptions({
    required bool Enabled,
    required bool Relay,
    required bool Lan,
  }) {
    final Model = widget.Model;
    final View = Model.View!;
    final Duration = View.CanChooseLanCodeDuration
        ? _ResolveDurationSeconds()
        : _ShortCodeSeconds;
    final Tailnet = View.ReceivingTailnet;
    final Short = View.CanChooseLanCodeDuration && _TtlPreset == _Once;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (Relay || !Lan)
          WinUiSettingsCard(
            IconWidget: const FluentLineIcon(
              WorkspaceSymbols.Globe,
              SizeValue: 18,
            ),
            Title: '中继添加码',
            Description: !View.Accepting
                ? '开启接收后可生成 2 分钟有效的添加码。'
                : View.AutoApprovesPairing
                ? '2 分钟内有效，持码者可自动配对并远控'
                : '通过中继接收连接，2 分钟内有效',
            Trailing: WinUiButton(
              Label: '生成添加码',
              Accent: true,
              OnPressed: Enabled && Relay
                  ? () => Model.Run('code', 'makeCode', {
                      'public': true,
                      'durationSeconds': _ShortCodeSeconds,
                      'reusable': false,
                    })
                  : null,
            ),
          ),
        if (Lan)
          WinUiSettingsCard(
            IconWidget: const FluentLineIcon(
              WorkspaceSymbols.QrCode,
              SizeValue: 18,
            ),
            Title: Relay || Tailnet || Short || !View.CanChooseLanCodeDuration
                ? '局域网添加码'
                : '添加码有效期',
            Description: !View.Accepting
                ? '开启接收后可生成添加码。'
                : Tailnet
                ? 'Tailscale 首次配对也使用此码，需在本机确认。'
                      '${View.CanChooseLanCodeDuration && !Short ? '' : '2 分钟内有效。'}'
                      '${View.AutoApprovesPairing ? '局域网内持码者可自动配对，请妥善保管。' : ''}'
                : Short
                ? '一次性使用，2 分钟内有效。${View.AutoApprovesPairing ? '请只发给可信的人，持码者可直接远控。' : ''}'
                : View.AutoApprovesPairing
                ? '同一局域网内，持码者可自动配对并远控'
                : View.CanChooseLanCodeDuration
                ? '接收同一局域网的连接'
                : '仅限同一局域网，2 分钟内有效',
            Footer: !View.CanChooseLanCodeDuration
                ? null
                : Short && !_ChangeDuration
                ? WinUiButton(
                    Label: '更改有效期',
                    Hyperlink: true,
                    Compact: true,
                    OnPressed: () => setState(() => _ChangeDuration = true),
                  )
                : _BuildTtlSelector(context),
            Trailing: WinUiButton(
              Label: Relay || Tailnet ? '生成局域网添加码' : '生成添加码',
              Accent: !Relay,
              OnPressed: Enabled && Duration != null
                  ? () => Model.Run('code', 'makeCode', {
                      'public': false,
                      if (Duration > 0 && View.CanChooseLanCodeDuration) ...{
                        'durationSeconds': Duration,
                        'reusable': _TtlPreset != _Once,
                      },
                    })
                  : null,
            ),
          ),
      ],
    );
  }

  Widget _BuildTtlSelector(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        WinUiSegmentedControl<int>(
          Segments: [
            if (widget.Model.View?.LanListening != null)
              (Value: _Once, Label: '一次性', Icon: null),
            (Value: 600, Label: '10 分钟', Icon: null),
            (Value: 3600, Label: '1 小时', Icon: null),
            (Value: 86400, Label: '24 小时', Icon: null),
            (Value: 604800, Label: '7 天', Icon: null),
            (Value: 0, Label: '永久有效', Icon: null),
            (Value: -1, Label: '自定义', Icon: null),
          ],
          Selected: _TtlPreset,
          OnChanged: (Value) => setState(() => _TtlPreset = Value),
        ),
        if (_TtlPreset == -1) ...[
          const SizedBox(height: 10),
          Wrap(
            spacing: 10,
            runSpacing: 8,
            crossAxisAlignment: WrapCrossAlignment.center,
            children: [
              SizedBox(
                width: 104,
                child: fluent.TextBox(
                  controller: _CustomValue,
                  keyboardType: TextInputType.number,
                  inputFormatters: [FilteringTextInputFormatter.digitsOnly],
                  placeholder: '正整数',
                  onChanged: (_) => setState(() {}),
                ),
              ),
              WinUiSegmentedControl<String>(
                Selected: _CustomUnit,
                Segments: const [
                  (Value: 'minutes', Label: '分钟', Icon: null),
                  (Value: 'hours', Label: '小时', Icon: null),
                  (Value: 'days', Label: '天', Icon: null),
                ],
                OnChanged: (Value) => setState(() => _CustomUnit = Value),
              ),
              if (_ResolveDurationSeconds() == null)
                Text(
                  '请输入正整数，有效期须短于 50 年',
                  style: TextStyle(fontSize: 12, color: T.Danger),
                ),
            ],
          ),
        ],
      ],
    );
  }

  @override
  Widget build(BuildContext Context) {
    final Model = widget.Model;
    final ConfigureHub = widget.ConfigureHub;
    final Windowed = widget.Windowed;
    final RevokeMobile = widget.RevokeMobile;
    final View = Model.View!;
    if (View.PersonalControl) {
      return InlineNotice(
        View.ReceiverStateAvailable
            ? '当前使用个人设备列表。接收服务已就绪，请在托盘退出界面后重新打开纸鸢以管理本机接收。'
            : '正在使用个人设备列表，接收服务尚未就绪。',
      );
    }
    if (View.InstalledReception) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          if (Windowed)
            WinUiSettingsCard(
              IconWidget: const FluentLineIcon(
                WorkspaceSymbols.Inbox,
                SizeValue: 18,
              ),
              Title: '由 Windows 服务管理',
              Description: '在被控电脑上确认新的连接请求。',
              Trailing: WinUiButton(
                Label: '打开被控端管理',
                Accent: true,
                OnPressed: Model.Busy('accept')
                    ? null
                    : () => Model.Run('accept', 'openInstalledReceiver'),
              ),
            )
          else ...[
            const Text('本机接收由 Windows 服务管理。新会话在被控机上确认。'),
            const SizedBox(height: 10),
            FilledButton(
              onPressed: Model.Busy('accept')
                  ? null
                  : () => Model.Run('accept', 'openInstalledReceiver'),
              child: const Text('打开被控端管理'),
            ),
          ],
          CommandIssue(Model, 'accept'),
        ],
      );
    }
    if (!View.ReceiverStateAvailable || !View.CanManageReceiver) {
      return WinUiSettingsCard(
        IconWidget: const FluentLineIcon(WorkspaceSymbols.Inbox, SizeValue: 18),
        Title: '允许远控',
        Description: !View.ReceiverStateAvailable
            ? '暂时无法确认接收状态，正在重新连接本机服务。'
            : '${View.Accepting ? '已开启' : '已关闭'} · 当前 Windows 账户没有接收管理权限。',
      );
    }
    final CanMakeCode =
        View.Accepting &&
        !View.PairingCodePending &&
        View.PairingCode.isEmpty &&
        View.Approval == null &&
        !Model.Busy('code');
    final RouteMode = View.Network?.RouteMode;
    final LanOnly = RouteMode == 'lan';
    final HubEnabled = View.Hub['enabled'] == true;
    final UseRelay = !LanOnly && HubEnabled && View.Hub['online'] == true;
    final RelayOnly = HubEnabled && View.RelayOnly;
    final LanRestricted = View.LanPairingRestricted && !LanOnly;
    final CanUseLan = !RelayOnly && !LanRestricted;
    final HasPairingRoute = UseRelay || CanUseLan;
    final Paths = [
      if (CanUseLan) '局域网直连',
      if (View.ReceivingTailnet) 'Tailscale 组网',
      if (UseRelay) CanUseLan ? '中继在线' : '仅中继在线',
    ];
    final Net = View.Tailnet;
    final OfferInvite =
        Windowed && !View.Accepting && ReceiveInvite.Available(View);
    final Content = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (!Windowed) const Divider(height: 1),
        if (View.InstalledReceiverAvailable)
          InlineNotice(
            '操作管理员窗口时，请使用安装版接收端。',
            ActionLabel: '打开安装版接收管理',
            Action: Model.Busy('accept')
                ? null
                : () => Model.Run('accept', 'openInstalledReceiver'),
          ),
        if (Windowed) ...[
          Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              WinUiToggleCard(
                IconWidget: const FluentLineIcon(
                  WorkspaceSymbols.Inbox,
                  SizeValue: 18,
                ),
                Title: '允许远控',
                Description: Net != null && !View.Accepting
                    ? '${View.Machine} · 本机接收已关闭'
                    : '${View.Machine} · ${Paths.isEmpty ? '等待可用路由' : Paths.join(' · ')}',
                Value: View.Accepting,
                OnChanged:
                    Model.Busy('accept') ||
                        (!View.Accepting &&
                            (View.NetworkUnavailable || View.InterfaceReadOnly))
                    ? null
                    : (Enabled) {
                        _Invite?.Cancel();
                        Model.Run('accept', 'accept', {
                          'enabled': Enabled,
                          'interface': Model.SelectedInterface,
                        });
                      },
              ),
              CommandIssue(Model, 'accept'),
              if (View.InterfaceReadOnly || View.NetworkReadOnly) ...[
                InlineNotice(
                  '本机接收设置暂时只读，已暂停自动接收。',
                  ActionLabel: '重新读取',
                  Action: Model.Busy('reloadPreferences')
                      ? null
                      : () =>
                            Model.Run('reloadPreferences', 'reloadPreferences'),
                ),
                CommandIssue(Model, 'reloadPreferences'),
              ] else if (View.NetworkUnavailable || View.InterfaceNeedsSetup)
                InlineNotice(
                  View.NetworkUnavailable
                      ? '原网络设置无法读取，请先确认连接方式。'
                      : '请选择接收网卡，再开启接收。',
                  ActionLabel: '检查网络设置',
                  Action: widget.OpenNetwork,
                ),
              CommandIssue(Model, 'code'),
              if (View.PairingCodePending)
                InlineNotice(
                  '正在申请数字添加码…',
                  ActionLabel: '取消',
                  Action: Model.Busy('code')
                      ? null
                      : () => Model.Run('code', 'cancelCode'),
                )
              else if (View.PairingCode.isNotEmpty)
                Padding(
                  padding: const EdgeInsets.only(bottom: 10),
                  child: WinUiSurface(
                    Elevated: false,
                    PaddingValue: const EdgeInsets.fromLTRB(16, 14, 16, 14),
                    Child: PairingCodeCard(
                      key: ValueKey(View.PairingCode),
                      Value: View.PairingCode,
                      Seconds: View.PairingSeconds,
                      Permanent: View.PairingPermanent,
                      Reusable: View.PairingReusable,
                      AutoApprovesPairing: View.AutoApprovesPairing,
                      AcceptingTailnet: View.ReceivingTailnet,
                      Windowed: true,
                      Cancel: Model.Busy('code')
                          ? null
                          : () => Model.Run('code', 'cancelCode'),
                    ),
                  ),
                )
              else if (_Invite != null)
                InlineNotice(
                  View.Accepting ? '正在生成一次性添加码…' : '正在开启本机接收…',
                  ActionLabel: '取消发码',
                  Action: _Invite!.Cancel,
                )
              else if (View.Accepting && !HasPairingRoute)
                InlineNotice(
                  LanRestricted ? '当前网络的防火墙阻止所有入站连接，请通过中继配对。' : '中继尚未就绪。',
                  ActionLabel:
                      View.SupportsHub && !View.SupportsUnattendedAccess
                      ? '设置中继'
                      : null,
                  Action: View.SupportsHub && !View.SupportsUnattendedAccess
                      ? ConfigureHub
                      : null,
                )
              else if (OfferInvite)
                WinUiSettingsCard(
                  IconWidget: const FluentLineIcon(
                    WorkspaceSymbols.QrCode,
                    SizeValue: 18,
                  ),
                  Title: '邀请对方连接',
                  Description: View.AutoApprovesPairing
                      ? '添加码一次有效，2 分钟后过期。局域网内持码者可直接远控。'
                      : '添加码一次有效，2 分钟后过期。请在本机核对请求。',
                  Trailing: WinUiButton(
                    key: const ValueKey('windows-invite'),
                    Label: '开启接收并生成添加码',
                    Accent: true,
                    OnPressed: Model.Busy('accept') || Model.Busy('code')
                        ? null
                        : _MakeInviteCode,
                  ),
                )
              else
                _PairingOptions(
                  Enabled: CanMakeCode,
                  Relay: UseRelay,
                  Lan: CanUseLan,
                ),
              if (View.FileReceiving case final bool Enabled) ...[
                WinUiToggleCard(
                  IconWidget: const FluentLineIcon(WorkspaceSymbols.FileDown),
                  Title: '接收文件',
                  Description: '每次接收都要在本机确认保存位置。关闭后仍可发送文件。',
                  Value: Enabled,
                  OnChanged: Model.Busy('fileReceiving')
                      ? null
                      : (Value) => Model.Run(
                          'fileReceiving',
                          'setFileReceiving',
                          {'enabled': Value},
                        ),
                ),
                CommandIssue(Model, 'fileReceiving'),
              ],
              if (View.SupportsUnattendedAccess) ...[
                WinUiToggleCard(
                  IconWidget: const FluentLineIcon(
                    WorkspaceSymbols.ShieldCheck,
                  ),
                  Title: '免确认连接',
                  Description: '仅允许已单独授权的配对设备跳过连接确认',
                  Value: View.UnattendedAccessEnabled,
                  OnChanged: View.Active || Model.Busy('unattendedAccess')
                      ? null
                      : (Value) => Model.Run(
                          'unattendedAccess',
                          'unattendedAccess',
                          {'enabled': Value},
                        ),
                ),
                CommandIssue(Model, 'unattendedAccess'),
                if (View.SupportsSecureDesktop) ...[
                  WinUiToggleCard(
                    IconWidget: const FluentLineIcon(
                      WorkspaceSymbols.LockKeyhole,
                    ),
                    Title: '允许控制 Windows 安全桌面',
                    Description: '需先开启免确认连接，允许已授权的会话操作锁屏和 UAC 提示',
                    Value: View.SecureDesktopEnabled,
                    OnChanged:
                        !View.UnattendedAccessEnabled ||
                            View.Active ||
                            Model.Busy('secureDesktop')
                        ? null
                        : (Value) => Model.Run(
                            'secureDesktop',
                            'secureDesktop',
                            {'enabled': Value},
                          ),
                  ),
                  CommandIssue(Model, 'secureDesktop'),
                ],
              ],
              if (View.VirtualAvailable || View.VirtualStatus != null) ...[
                WinUiSettingsCard(
                  IconWidget: const FluentLineIcon(
                    WorkspaceSymbols.PictureInPicture2,
                    SizeValue: 18,
                  ),
                  Title: '独立虚拟屏幕',
                  Description: View.VirtualAvailable
                      ? '按手机屏幕比例显示，支持独立桌面'
                      : View.VirtualStatus ==
                            WorkspaceDisplayStatus.DriverMissing
                      ? '使用独立屏幕需要安装 SudoVDA 驱动'
                      : (VirtualDriverNotice(View.VirtualStatus) ??
                            '正在检测虚拟屏驱动状态'),
                  Trailing: View.VirtualAvailable
                      ? const WinUiStatusBadge(Label: '已就绪', Active: true)
                      : View.VirtualStatus ==
                                WorkspaceDisplayStatus.DriverMissing &&
                            View.VirtualInstallerAvailable
                      ? WinUiButton(
                          Label: Model.Busy('virtualInstall')
                              ? '正在安装…'
                              : '一键安装驱动',
                          Accent: true,
                          Compact: true,
                          OnPressed: Model.Busy('virtualInstall')
                              ? null
                              : () => Model.Run(
                                  'virtualInstall',
                                  'installVirtualDisplay',
                                ),
                        )
                      : WinUiButton(
                          Label: '重新检测',
                          Compact: true,
                          OnPressed: Model.Busy('virtualInstall')
                              ? null
                              : () => Model.Run(
                                  'virtualInstall',
                                  'refreshVirtualDisplay',
                                ),
                        ),
                ),
                CommandIssue(Model, 'virtualInstall'),
              ],
              if (Net != null && widget.OpenNetwork != null)
                WinUiSettingsCard(
                  IconWidget: const FluentLineIcon(
                    WorkspaceSymbols.Globe,
                    SizeValue: 18,
                  ),
                  Title: '异地访问',
                  Description: !Net.Enabled
                      ? '通过 Tailscale 自动发现其他电脑'
                      : View.ReceivingTailnet
                      ? '本机可接收异地请求，连接仍需授权'
                      : Net.Connected && !View.Accepting
                      ? '已连接 Tailscale，请开启上方的「允许远控」'
                      : '本机异地接收尚未就绪，请检查网络设置',
                  Trailing: WinUiButton(
                    Label: '网络设置',
                    OnPressed: widget.OpenNetwork,
                  ),
                )
              else if (View.SupportsHub) ...[
                const SectionLabel('连接选项'),
                WinUiSettingsCard(
                  IconWidget: const FluentLineIcon(
                    WorkspaceSymbols.Globe,
                    SizeValue: 18,
                  ),
                  Title: '自建中继',
                  Description: HubEnabled
                      ? (View.Hub['online'] == true ? '已上线' : '等待上线')
                      : '未启用',
                  Trailing: WinUiButton(Label: '中继设置', OnPressed: ConfigureHub),
                ),
              ],
              if (View.Terminals.isNotEmpty) ...[
                const SectionLabel('活跃终端'),
                for (final Terminal in View.Terminals)
                  WinUiSettingsCard(
                    IconWidget: const FluentLineIcon(
                      WorkspaceSymbols.SquareTerminal,
                      SizeValue: 18,
                    ),
                    Title:
                        '${Terminal['peer']} · PowerShell ${Terminal['pid']}',
                    Description: Terminal['attached'] == true
                        ? '已连接'
                        : '已分离，最多保留 10 分钟',
                    Trailing: WinUiButton(
                      Label: '结束终端',
                      Danger: true,
                      OnPressed: Model.Busy('terminal')
                          ? null
                          : () => Model.Run('terminal', 'endTerminal', {
                              'id': Terminal['id'],
                            }),
                    ),
                  ),
                CommandIssue(Model, 'terminal'),
              ],
              if (RevokeMobile != null &&
                  View.MobileControllers.isNotEmpty) ...[
                const SectionLabel('已授权移动主控'),
                for (final Mobile in View.MobileControllers) ...[
                  WinUiSettingsCard(
                    IconWidget: OsDeviceIcon(Mobile.System, SizeValue: 18),
                    Title: Mobile.Name,
                    Description: Mobile.Trusted ? '已配对，可连接此电脑' : '同账号移动设备',
                    Trailing: Mobile.Trusted
                        ? WinUiButton(
                            Label: '撤销配对',
                            Danger: true,
                            Subtle: true,
                            Compact: true,
                            OnPressed: () => RevokeMobile(Mobile, 'revoke'),
                          )
                        : null,
                  ),
                  CommandIssue(Model, 'device-${Mobile.Id}'),
                ],
              ],
            ],
          ),
        ] else ...[
          SwitchListTile(
            contentPadding: EdgeInsets.zero,
            title: const Text('允许远控'),
            subtitle: Text(View.Machine),
            value: View.Accepting,
            onChanged: Model.Busy('accept')
                ? null
                : (Enabled) => Model.Run('accept', 'accept', {
                    'enabled': Enabled,
                    'interface': Model.SelectedInterface,
                  }),
          ),
          CommandIssue(Model, 'accept'),
          if (View.SupportsHub)
            ListTile(
              contentPadding: EdgeInsets.zero,
              title: const Text('自建中继'),
              subtitle: Text(
                HubEnabled
                    ? (View.Hub['online'] == true ? '已上线' : '等待上线')
                    : '未启用',
              ),
              trailing: TextButton(
                onPressed: ConfigureHub,
                child: const Text('中继设置'),
              ),
            ),
          const Divider(height: 1),
          const SizedBox(height: 14),
          CommandIssue(Model, 'code'),
          for (final Terminal in View.Terminals)
            ListTile(
              title: Text(
                '${Terminal['peer']} · PowerShell ${Terminal['pid']}',
              ),
              subtitle: Text(
                Terminal['attached'] == true ? '已连接' : '已分离，最多保留 10 分钟',
              ),
              trailing: TextButton(
                onPressed: () => Model.Run('terminal', 'endTerminal', {
                  'id': Terminal['id'],
                }),
                child: const Text('结束终端'),
              ),
            ),
          if (View.PairingCodePending)
            InlineNotice(
              '正在申请数字添加码…',
              ActionLabel: '取消',
              Action: Model.Busy('code')
                  ? null
                  : () => Model.Run('code', 'cancelCode'),
            )
          else if (View.PairingCode.isNotEmpty)
            PairingCodeCard(
              key: ValueKey(View.PairingCode),
              Value: View.PairingCode,
              Seconds: View.PairingSeconds,
              Permanent: View.PairingPermanent,
              Reusable: View.PairingReusable,
              Cancel: Model.Busy('code')
                  ? null
                  : () => Model.Run('code', 'cancelCode'),
            )
          else if (View.Accepting && !HasPairingRoute)
            InlineNotice(
              LanRestricted ? '当前网络的防火墙阻止所有入站连接，请通过中继配对。' : '中继尚未就绪。',
              ActionLabel: View.SupportsHub && !View.SupportsUnattendedAccess
                  ? '设置中继'
                  : null,
              Action: View.SupportsHub && !View.SupportsUnattendedAccess
                  ? ConfigureHub
                  : null,
            )
          else ...[
            Wrap(
              spacing: 8,
              runSpacing: 6,
              children: [
                FilledButton(
                  onPressed: CanMakeCode
                      ? () =>
                            Model.Run('code', 'makeCode', {'public': UseRelay})
                      : null,
                  child: const Text('生成添加码'),
                ),
                if (UseRelay && CanUseLan)
                  OutlinedButton(
                    onPressed: CanMakeCode
                        ? () => Model.Run('code', 'makeCode', {'public': false})
                        : null,
                    child: const Text('生成局域网添加码'),
                  ),
              ],
            ),
            Padding(
              padding: const EdgeInsets.only(top: 8),
              child: Text(
                !View.Accepting
                    ? '开启接收后可生成添加码。'
                    : UseRelay
                    ? '通过中继接收连接'
                    : '接收同一局域网的连接',
                style: TextStyle(
                  color: Theme.of(Context).colorScheme.onSurfaceVariant,
                ),
              ),
            ),
          ],
          const SizedBox(height: 14),
        ],
      ],
    );
    return Content;
  }
}
