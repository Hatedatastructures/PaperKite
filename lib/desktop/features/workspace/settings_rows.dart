import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';
import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../core/workspace_icons.dart';
import '../../widgets/workspace/workspace_widgets.dart';
import '../devices/connection_records.dart';
import 'gamepad_panel.dart';
import 'tailnet_settings.dart';
import 'windows_settings_panel.dart';

enum _Category { Network, Device, Account }

/// 默认画质仅在设置中修改，不影响正在进行的会话。
class DesktopQualityPreference extends StatelessWidget {
  const DesktopQualityPreference(this.Model, {super.key});
  final WorkspaceController Model;

  @override
  Widget build(BuildContext Context) {
    final View = Model.View!;
    final Mode = View.Quality.Mode;
    if (Mode == null) return const SizedBox.shrink();
    final Description = switch (Mode) {
      'performance' => '自动选择编码器，跟随远端分辨率',
      'compatibility' => '使用 H.264，优先保留原分辨率',
      _ => '自定义 · ${View.Quality.Summary}',
    };
    return Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Image,
          Title: '默认画质',
          Description: Description,
          Trailing: WinUiSegmentedControl<String?>(
            Selected: Mode,
            OnChanged: Model.Busy('quality') || Model.Busy('saver')
                ? null
                : (Next) {
                    if (Next != null && Next != Mode) {
                      Model.Run('quality', 'quality', {'mode': Next});
                    }
                  },
            Segments: const [
              (Value: 'performance', Label: '高性能', Icon: null),
              (Value: 'compatibility', Label: '兼容模式', Icon: null),
            ],
          ),
        ),
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 18),
          child: CommandIssue(Model, 'quality'),
        ),
      ],
    );
  }
}

/// 省流只调整重复画面和局部更新的发送方式。
class _DataSaverRow extends StatelessWidget {
  const _DataSaverRow(this.Model, this.Enabled);
  final WorkspaceController Model;
  final bool Enabled;

  @override
  Widget build(BuildContext Context) {
    final View = Model.View!;
    final Viewing = View.Active && !View.Hosting && !View.FilesOnly;
    final Transferring = Viewing && !View.File.CanSend;
    final Changing =
        Viewing && (!View.Ready || View.VideoTransition.isNotEmpty);
    final Pending =
        Viewing && !Changing && View.SessionQuality.DataSaver != Enabled;
    final Busy =
        Model.Busy('quality') ||
        Model.Busy('saver') ||
        Changing ||
        Transferring;
    return Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Gauge,
          Title: '省流模式',
          Description: Transferring
              ? '文件传输结束后可切换'
              : Changing
              ? '正在连接或切换画面，请稍候'
              : Viewing && Enabled && View.DamageSupported == false
              ? '已保存。请更新被控端以启用动态省流'
              : Viewing && Enabled && View.Recording
              ? '录屏期间暂停，录制结束后自动恢复'
              : Pending
              ? '已保存，当前会话尚未切换。重新连接后生效。'
              : '静止时减少传输，优先局部刷新，保留所选画质和帧率',
          Trailing: fluent.ToggleSwitch(
            key: const ValueKey('desktop-data-saver'),
            checked: Enabled,
            semanticLabel: '省流模式',
            onChanged: Busy
                ? null
                : (Value) =>
                      Model.Run('saver', 'quality', {'dataSaver': Value}),
          ),
        ),
        if (Model.Issue('saver') != null)
          Padding(
            padding: const EdgeInsets.symmetric(horizontal: 18),
            child: CommandIssue(Model, 'saver'),
          ),
      ],
    );
  }
}

/// 外观偏好走独立通道，设备快照读取失败时也可切换。
class AppearanceRow extends StatelessWidget {
  const AppearanceRow({
    super.key,
    required this.Appearance,
    this.ChangeAppearance,
    this.AppearanceIssue,
  });
  final ThemeMode Appearance;
  final ValueChanged<ThemeMode>? ChangeAppearance;
  final String? AppearanceIssue;

  @override
  Widget build(BuildContext Context) => Column(
    mainAxisSize: MainAxisSize.min,
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      WinUiSettingsRow(
        IconValue: WorkspaceSymbols.Palette,
        Title: '界面主题',
        Description: '应用于主窗口和远控会话',
        Trailing: WinUiThemePicker(
          Selected: Appearance,
          OnChanged: ChangeAppearance,
        ),
      ),
      if (AppearanceIssue case final Issue?)
        Padding(
          padding: const EdgeInsets.fromLTRB(18, 0, 18, 12),
          child: InlineNotice(Issue, Error: true),
        ),
    ],
  );
}

/// 单台设备一步打开；多台时先在同一套磨砂菜单里选机，再打开有独立焦点的地址弹窗。
class _ManualConnection extends StatelessWidget {
  const _ManualConnection(this.Devices, this.Open, this.RelayOnly);

  final List<RemoteDevice> Devices;
  final ValueChanged<RemoteDevice>? Open;
  final bool RelayOnly;

  @override
  Widget build(BuildContext Context) {
    final Single = Devices.length == 1;
    final RowValue = WinUiSettingsRow(
      Title: '手动 IPv4',
      Description: RelayOnly
          ? '当前连接方式不允许直连'
          : Single
          ? '指定 ${Devices.single.Name} 的本次连接地址'
          : '指定已配对电脑的本次连接地址',
      IconValue: WorkspaceSymbols.Monitor,
      Trailing: Open == null
          ? null
          : SettingsNavTrailing(Label: Single ? '输入地址' : '选择电脑'),
      OnTap: Open != null && Single ? () => Open!(Devices.single) : null,
    );
    if (Single || Open == null) return RowValue;
    return PopupMenuButton<RemoteDevice>(
      key: const ValueKey('manual-device-picker'),
      tooltip: '选择已配对电脑',
      position: PopupMenuPosition.under,
      constraints: const BoxConstraints(minWidth: 194, maxWidth: 300),
      color: Colors.transparent,
      menuPadding: EdgeInsets.zero,
      clipBehavior: Clip.antiAlias,
      borderRadius: BorderRadius.circular(5),
      onSelected: Open,
      itemBuilder: (_) => [
        WinUiMenuGroup<RemoteDevice>(
          Items: [
            for (final D in Devices)
              PopupMenuItem<RemoteDevice>(
                value: D,
                height: 34,
                child: Text(
                  Devices.any(
                        (Other) => Other.Id != D.Id && Other.Name == D.Name,
                      )
                      ? '${D.Name} · ${D.Id.substring(0, D.Id.length.clamp(0, 8))}'
                      : D.Name,
                  style: TextStyle(
                    fontSize: 14,
                    color: FluentTokens.FromContext(Context).Ink,
                  ),
                  overflow: TextOverflow.ellipsis,
                ),
              ),
          ],
        ),
      ],
      child: RowValue,
    );
  }
}

class SettingsRows extends StatelessWidget {
  const SettingsRows(
    this.Model, {
    super.key,
    required this.Hub,
    required this.Technical,
    required this.Certificate,
    this.Windowed = false,
    this.Appearance = ThemeMode.system,
    this.ChangeAppearance,
    this.AppearanceIssue,
    this.NetworkPreferencesValue,
    this.NetworkRequest = 0,
    this.OpenManual,
    this.OpenReceive,
    this.OpenDevice,
    this.OpenDirectory,
    this.Account,
  });
  final WorkspaceController Model;
  final VoidCallback Hub, Technical, Certificate;
  final bool Windowed;
  final ThemeMode Appearance;
  final ValueChanged<ThemeMode>? ChangeAppearance;
  final String? AppearanceIssue;
  final NetworkPreferences? NetworkPreferencesValue;
  final int NetworkRequest;
  final ValueChanged<RemoteDevice>? OpenManual;
  final VoidCallback? OpenReceive, OpenDirectory;
  final ValueChanged<RemoteDevice>? OpenDevice;
  final Widget? Account;

  Widget _Row(
    IconData IconValue,
    String Title,
    String? Detail,
    VoidCallback? Open,
  ) => Windowed
      ? WinUiSettingsCard(
          IconWidget: WorkspaceGlyph(IconValue),
          Title: Title,
          Description: Detail,
          OnTap: Open,
        )
      : ListTile(
          contentPadding: EdgeInsets.zero,
          leading: WorkspaceIcon(IconValue),
          title: Text(Title),
          subtitle: Detail == null ? null : Text(Detail),
          trailing: Open == null
              ? null
              : const WorkspaceIcon(
                  WorkspaceSymbols.ChevronRight,
                  SizeValue: 18,
                ),
          onTap: Open,
        );

  @override
  Widget build(BuildContext Context) {
    final View = Model.View!;
    final Pin = View.Hub['localPin'] is String
        ? View.Hub['localPin'] as String
        : null;
    final Network = View.Network;
    final NetworkEditor =
        NetworkPreferencesValue ??
        (Network != null && Network.HasOptions
            ? NetworkPreferences(
                key: ValueKey((View.NetworkUnavailable, View.NetworkReadOnly)),
                Value: Network,
                HubEnabled: View.Hub['enabled'] == true,
                NeedsConfirmation: View.NetworkUnavailable,
                OnSave: (Changes) => Model.Submit('network', Changes),
              )
            : null);

    if (Windowed) {
      final T = FluentTokens.FromContext(Context);
      final HubOnline = View.Hub['online'] == true;
      final HubStatus = HubOnline
          ? '已注册'
          : View.Hub['enabled'] == true
          ? (View.Accepting ? '等待服务注册' : '可发起中转连接')
          : '尚未启用';
      final GeneralRows = <Widget>[
        AppearanceRow(
          Appearance: Appearance,
          ChangeAppearance: ChangeAppearance,
          AppearanceIssue: AppearanceIssue,
        ),
        if (View.Quality.Mode != null) DesktopQualityPreference(Model),
        if (View.Quality.DataSaver case final bool Enabled)
          _DataSaverRow(Model, Enabled),
        if (View.FileReceiving case final bool Enabled) ...[
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.FileDown,
            Title: '接收文件',
            Description: Enabled ? '收到文件时询问保存位置，每次都需要本机确认' : '拒绝新文件，不影响从本机发送',
            Trailing: fluent.ToggleSwitch(
              key: const ValueKey('desktop-file-receiving'),
              semanticLabel: '接收文件',
              checked: Enabled,
              onChanged: Model.Busy('fileReceiving')
                  ? null
                  : (Next) => Model.Run('fileReceiving', 'setFileReceiving', {
                      'enabled': Next,
                    }),
            ),
          ),
          if (Model.Issue('fileReceiving') != null)
            CommandIssue(Model, 'fileReceiving'),
        ],
        if (View.CanTogglePortableAutoStart) ...[
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.LaptopMinimal,
            Title: '便携版开机自启',
            Description: '写入当前用户 HKCU 启动项，不修改安装式服务配置',
            Trailing: fluent.ToggleSwitch(
              key: const ValueKey('desktop-portable-autostart'),
              semanticLabel: '便携版开机自启',
              checked: View.PortableAutoStart,
              onChanged: Model.Busy('portableAutoStart')
                  ? null
                  : (Next) => Model.Run(
                      'portableAutoStart',
                      'setPortableAutoStart',
                      {'enabled': Next},
                    ),
            ),
          ),
          if (Model.Issue('portableAutoStart') != null)
            CommandIssue(Model, 'portableAutoStart'),
        ],
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Gauge,
          Title: '被控端静音可听',
          Description: View.HostAudioIsolation == 'active_virtual_endpoint'
              ? '已检测到虚拟音频输出，会话期间自动隔离本机外放'
              : '未检测到虚拟音频设备时保持原声，避免回环采集静音',
          Trailing: fluent.ToggleSwitch(
            key: const ValueKey('desktop-mute-host-audio'),
            semanticLabel: '被控端静音可听',
            checked: View.MuteHostAudio,
            onChanged: Model.Busy('muteHostAudio')
                ? null
                : (Next) => Model.Run('muteHostAudio', 'setMuteHostAudio', {
                    'enabled': Next,
                  }),
          ),
        ),
        if (Model.Issue('muteHostAudio') != null)
          CommandIssue(Model, 'muteHostAudio'),
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Monitor,
          Title: '文档模式 1:1 原始像素',
          Description: '按原始像素呈现远端画面，配合光标平移便于查阅代码和表格',
          Trailing: fluent.ToggleSwitch(
            key: const ValueKey('desktop-zoom-one-to-one'),
            semanticLabel: '文档模式 1:1 原始像素',
            checked: View.SessionPreferences?['zoomOneToOne'] == true,
            onChanged: Model.Busy('sessionPreferences')
                ? null
                : (Next) => Model.Run(
                    'sessionPreferences',
                    'sessionPreferences',
                    {'zoomOneToOne': Next},
                  ),
          ),
        ),
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.SlidersHorizontal,
          Title: '1:1 光标跟随平移',
          Description: '1:1 画面大于会话窗口时随远端光标自动平移视野',
          Trailing: fluent.ToggleSwitch(
            key: const ValueKey('desktop-follow-cursor-pan'),
            semanticLabel: '1:1 光标跟随平移',
            checked: View.SessionPreferences?['followCursorPan'] != false,
            onChanged: Model.Busy('sessionPreferences')
                ? null
                : (Next) => Model.Run(
                    'sessionPreferences',
                    'sessionPreferences',
                    {'followCursorPan': Next},
                  ),
          ),
        ),
      ];

      final Retry = Model.Busy('reloadPreferences')
          ? null
          : () => Model.Run('reloadPreferences', 'reloadPreferences');
      final ManualDevices = View.DesktopDevices.where(
        (D) => D.Trusted && !D.Hub && !D.PhoneHost,
      ).toList(growable: false);
      final CanSpecify =
          !View.RelayOnly && View.CanConnect && !View.NetworkUnavailable;
      final Advanced = <Widget>[
        if (View.SupportsHosting && View.Interfaces.isNotEmpty)
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.Network,
            Title: '局域网接口',
            Description: View.Accepting
                ? '关闭本机接收后可更换接口'
                : View.Tailnet != null
                ? '选择局域网接收接口，Tailscale 由纸鸢自动识别'
                : '选择接收网卡。使用 Tailscale 时请选择组网地址',
            Trailing: ConstrainedBox(
              constraints: const BoxConstraints(maxWidth: 224),
              child: fluent.ComboBox<String>(
                value: View.Interfaces.contains(Model.SelectedInterface)
                    ? Model.SelectedInterface
                    : null,
                placeholder: Align(
                  alignment: Alignment.centerLeft,
                  child: Text(
                    '选择接口',
                    style: TextStyle(fontSize: 13, color: T.InkSecondary),
                  ),
                ),
                icon: SizedBox(
                  width: 10,
                  height: 10,
                  child: CustomPaint(
                    painter: ChevronDownPainter(T.InkSecondary),
                  ),
                ),
                isExpanded: true,
                items: [
                  for (final Address in View.Interfaces)
                    fluent.ComboBoxItem<String>(
                      value: Address,
                      child: Text(
                        View.MeshInterfaces.contains(Address)
                            ? '$Address · 组网'
                            : Address,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(fontSize: 13, color: T.Ink),
                      ),
                    ),
                ],
                onChanged: View.Accepting || View.InterfaceReadOnly
                    ? null
                    : Model.ChooseInterface,
              ),
            ),
          ),
        if (View.Tailnet != null &&
            OpenManual != null &&
            ManualDevices.isNotEmpty)
          _ManualConnection(
            ManualDevices,
            CanSpecify ? OpenManual : null,
            View.RelayOnly,
          ),
        if (View.SupportsHub && !View.NetworkReadOnly)
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.Globe,
            Title: '自建服务',
            Description: '配置公网中继与跨网设备发现',
            Trailing: SettingsNavTrailing(
              Label: HubStatus,
              DotColor: HubOnline ? T.Success : null,
            ),
            OnTap: Hub,
          ),
        if (NetworkEditor != null && !View.NetworkReadOnly) NetworkEditor,
      ];
      final NetworkRows = <Widget>[
        if (View.NetworkReadOnly || View.InterfaceReadOnly)
          InlineNotice(
            '网络或网卡设置暂时只读，原文件已保留。关闭占用文件的程序后可重试。',
            ActionLabel: '重新读取',
            Action: Retry,
          )
        else if (View.NetworkUnavailable)
          const InlineNotice('原网络设置无法读取，自动接收已暂停。请打开下方「网络偏好」，确认连接方式并保存。'),
        if (View.InterfaceNeedsSetup && !View.InterfaceReadOnly)
          const InlineNotice('原网卡设置不可用。请选择网卡，再到「本机接收」开启远控。'),
        if (Model.Issue('reloadPreferences') != null)
          CommandIssue(Model, 'reloadPreferences'),
        if (View.Tailnet != null) ...[
          TailnetSettings(
            Model,
            OpenReceive: OpenReceive,
            OpenDevice: OpenDevice,
            OpenDirectory: OpenDirectory,
          ),
          if (Advanced.isNotEmpty)
            AdvancedNetworkSettings(
              key: const ValueKey('advanced-network'),
              Rows: Advanced,
              Recovering: View.NetworkUnavailable || View.InterfaceNeedsSetup,
            ),
        ] else
          ...Advanced,
      ];

      final DeviceRows = <Widget>[
        if (View.PreferencesLocked) ...[
          InlineNotice('部分设置暂时只读，已保留原件。', ActionLabel: '重新读取', Action: Retry),
          CommandIssue(Model, 'reloadPreferences'),
        ],
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Monitor,
          Title: '设备名称',
          Description: View.Accepting ? '本机接收已开启' : '当前设备在局域网中的标识',
          Trailing: Text(
            View.Machine,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              fontSize: 13.5,
              fontWeight: FontWeight.w500,
              color: T.InkSecondary,
            ),
          ),
        ),
        if (Pin != null && Pin.isNotEmpty)
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.ShieldCheck,
            Title: '本机证书',
            Description: View.SupportsHub ? '自建服务管理员登记时使用' : '查看此设备的证书指纹',
            Trailing: const SettingsNavTrailing(Label: '查看指纹'),
            OnTap: Certificate,
          ),
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.Activity,
          Title: '连接诊断',
          Description: View.RecoveredPreferences.isEmpty
              ? '查看会话阶段和服务消息'
              : '部分本地偏好使用了恢复设置，查看详情',
          Trailing: const SettingsNavTrailing(Label: '查看状态'),
          OnTap: Technical,
        ),
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.MonitorCog,
          Title: '驱动健康与硬件诊断',
          Description: '查看 SudoVDA、ViGEmBus、显示拓扑、能力缓存与崩溃记录',
          Trailing: const SettingsNavTrailing(Label: '诊断面板'),
          OnTap: () => showDialog<void>(
            context: Context,
            builder: (Panel) => FutureBuilder<Fields?>(
              future: Model.QueryMap('driverHealth'),
              builder: (_, Snap) {
                final Data = Snap.data;
                final Crashes = (Data?['recentCrashes'] as List<Object?>? ?? const [])
                    .whereType<String>()
                    .toList();
                final Quirks = (Data?['quirkReasons'] as List<Object?>? ?? const [])
                    .whereType<String>()
                    .toList();
                final Topo = (Data?['displayTopology'] as List<Object?>? ?? const [])
                    .whereType<Fields>()
                    .toList();
                return AlertDialog(
                  title: const Text('驱动健康与硬件诊断'),
                  content: SizedBox(
                    width: 560,
                    child: SingleChildScrollView(
                      child: Snap.connectionState != ConnectionState.done
                          ? const Padding(
                              padding: EdgeInsets.all(24),
                              child: Center(child: CircularProgressIndicator()),
                            )
                          : Snap.hasError || Data == null
                          ? Text('读取诊断信息失败：${Snap.error ?? '无响应'}')
                          : Column(
                              crossAxisAlignment: CrossAxisAlignment.stretch,
                              mainAxisSize: MainAxisSize.min,
                              children: [
                                Text(
                                  '虚拟显示驱动：${Data['virtualState']} · ${Data['virtualName'] ?? ''} ${Data['virtualVersion'] ?? ''}',
                                ),
                                Text(
                                  '${Data['virtualNextStep'] ?? ''}',
                                  style: TextStyle(fontSize: 12, color: T.InkSecondary),
                                ),
                                const SizedBox(height: 8),
                                Text(
                                  '手柄驱动 (ViGEmBus)：bus=${Data['gamepadBusPresent']} · dll=${Data['gamepadClientDll']}',
                                ),
                                Text(
                                  '${Data['gamepadNextStep'] ?? ''}',
                                  style: TextStyle(fontSize: 12, color: T.InkSecondary),
                                ),
                                const SizedBox(height: 8),
                                Text(
                                  'GPU：${Data['gpuName'] ?? '未知'} · GStreamer ${Data['gstreamerVersion'] ?? ''}',
                                ),
                                Text(
                                  '指纹：${Data['gpuFingerprint'] ?? ''}',
                                  style: TextStyle(fontSize: 11, color: T.InkTertiary),
                                ),
                                if (Topo.isNotEmpty) ...[
                                  const SizedBox(height: 8),
                                  const Text('显示拓扑 (QueryDisplayConfig)：'),
                                  for (final D in Topo)
                                    Text(
                                      '· ${D['source']} ${D['width']}×${D['height']}@${D['refreshHz']}Hz rot=${D['rotation']}${D['primary'] == true ? ' [主屏]' : ''}${D['virtual'] == true ? ' [虚拟]' : ''}',
                                      style: TextStyle(fontSize: 12, color: T.InkSecondary),
                                    ),
                                ],
                                if (Quirks.isNotEmpty) ...[
                                  const SizedBox(height: 8),
                                  const Text('命中兼容性降级规则：'),
                                  for (final Q in Quirks)
                                    Text('· $Q', style: TextStyle(fontSize: 12, color: T.InkSecondary)),
                                ],
                                const SizedBox(height: 8),
                                Text(
                                  '近期崩溃记录：${Crashes.isEmpty ? '无' : Crashes.join(', ')}',
                                  style: TextStyle(fontSize: 12, color: T.InkSecondary),
                                ),
                                const SizedBox(height: 12),
                                GamepadDiagnosticsCard(
                                  DriverPresent:
                                      Data['gamepadBusPresent'] == true &&
                                      Data['gamepadClientDll'] == true,
                                  ConnectedMask: 0,
                                  InitialDeadzonePercent:
                                      (View.GamepadDeadzone * 100.0) / 32767.0,
                                  OnDeadzoneChanged: (Pct) => Model.Run(
                                    'gamepadDeadzone',
                                    'setGamepadDeadzone',
                                    {
                                      'deadzone': ((Pct * 32767.0) / 100.0)
                                          .round()
                                          .clamp(0, 16000),
                                    },
                                  ),
                                  OnInstallDriver: () => Model.Run(
                                    'installGamepadDriver',
                                    'installGamepadDriver',
                                  ),
                                ),
                              ],
                            ),
                    ),
                  ),
                  actions: [
                    WinUiButton(
                      Label: '打开崩溃目录',
                      OnPressed: () => Model.Run('openCrashDir', 'openCrashDir'),
                    ),
                    if (View.VirtualInstallerAvailable)
                      WinUiButton(
                        Label: '安装虚拟显示驱动',
                        OnPressed: () => Model.Run(
                          'installVirtualDisplay',
                          'installVirtualDisplay',
                        ),
                      ),
                    WinUiButton(
                      Label: '关闭',
                      OnPressed: () => Navigator.pop(Panel),
                    ),
                  ],
                );
              },
            ),
          ),
        ),
        WinUiSettingsRow(
          IconValue: WorkspaceSymbols.RefreshCw,
          Title: '检查更新',
          Description: '当前版本 0.6.65 · 仅通过 HTTPS 校验证书与 SHA-256 清单',
          Trailing: const SettingsNavTrailing(Label: '手动检查'),
          OnTap: () => showDialog<void>(
            context: Context,
            builder: (Panel) => FutureBuilder<Fields?>(
              future: Model.QueryMap('checkForUpdate'),
              builder: (_, Snap) {
                final Data = Snap.data;
                return AlertDialog(
                  title: const Text('检查更新'),
                  content: Snap.connectionState != ConnectionState.done
                      ? const Padding(
                          padding: EdgeInsets.all(20),
                          child: Row(
                            mainAxisSize: MainAxisSize.min,
                            children: [
                              CircularProgressIndicator(),
                              SizedBox(width: 12),
                              Text('正在检查 HTTPS 更新清单…'),
                            ],
                          ),
                        )
                      : Text(
                          Snap.hasError || Data == null
                              ? '检查失败：${Snap.error ?? '网络不可用'}'
                              : Data['ok'] != true
                              ? '当前版本：${Data['currentVersion']}\n${Data['error'] ?? '暂时无法获取更新清单。'}'
                              : Data['updateAvailable'] == true
                              ? '发现新版本 ${Data['latestVersion']}（当前 ${Data['currentVersion']}）\nSHA-256：${Data['sha256']}\n${Data['notes'] ?? ''}'
                              : '已是最新版本（${Data['currentVersion']}）。',
                        ),
                  actions: [
                    WinUiButton(
                      Label: '关闭',
                      OnPressed: () => Navigator.pop(Panel),
                    ),
                  ],
                );
              },
            ),
          ),
        ),
        if (View.SupportsConnectionHistory) ...[
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.CircleAlert,
            Title: '本地与卡顿日志',
            Description: '查看异常连接与卡顿时间，日志轮换保存，不超过 10 MB',
            Trailing: const SettingsNavTrailing(Label: '查看记录'),
            OnTap: () => showDialog<void>(
              context: Context,
              builder: (Panel) => AlertDialog(
                title: const Text('本地与卡顿日志'),
                content: SizedBox(
                  width: 560,
                  child: SingleChildScrollView(child: ConnectionRecords(Model)),
                ),
                actions: [
                  WinUiButton(
                    Label: '关闭',
                    OnPressed: () => Navigator.pop(Panel),
                  ),
                ],
              ),
            ),
          ),
          WinUiSettingsRow(
            IconValue: WorkspaceSymbols.ShieldCheck,
            Title: '允许上传错误摘要',
            Description: '在日志中预览并手动提交到自建服务，不上传设备名、文件、屏幕或原始日志',
            Trailing: fluent.ToggleSwitch(
              key: const ValueKey('desktop-allow-report'),
              semanticLabel: '允许上传错误摘要',
              checked: View.ReportAllowed,
              onChanged: Model.Busy('report') || View.Hosting
                  ? null
                  : (Next) => Model.Run('report', 'setReportAllowed', {
                      'enabled': Next,
                    }),
            ),
          ),
          if (Model.Issue('report') != null) CommandIssue(Model, 'report'),
        ],
      ];

      return WindowsSettingsPanel(
        NetworkRequest: NetworkRequest,
        General: GeneralRows,
        Network: NetworkRows,
        Device: DeviceRows,
      );
    }

    final Categories =
        <_Category, ({String Label, IconData Icon, List<Widget> Rows})>{
          _Category.Network: (
            Label: '网络',
            Icon: WorkspaceSymbols.Network,
            Rows: [
              if (View.SupportsHosting && View.Interfaces.isNotEmpty)
                Padding(
                  padding: const EdgeInsets.symmetric(vertical: 10),
                  child: WorkspaceSelect<String>(
                    Label: '局域网接口',
                    Value: View.Interfaces.contains(Model.SelectedInterface)
                        ? Model.SelectedInterface
                        : null,
                    Hint: '选择接收使用的接口',
                    Items: [
                      for (final Address in View.Interfaces)
                        DropdownMenuItem(value: Address, child: Text(Address)),
                    ],
                    OnChanged: View.Accepting ? null : Model.ChooseInterface,
                  ),
                ),
              if (View.Accepting && View.Interfaces.isNotEmpty)
                const Text('关闭本机接收后可更换接口。'),
              if (View.SupportsHub)
                _Row(
                  WorkspaceSymbols.Globe,
                  '自建服务',
                  View.Hub['online'] == true
                      ? '已注册'
                      : View.Hub['enabled'] == true
                      ? (View.Accepting ? '等待服务注册' : '可发起中转连接')
                      : '尚未启用',
                  Hub,
                ),
              if (NetworkEditor != null) NetworkEditor,
              _Row(WorkspaceSymbols.Activity, '连接诊断', '查看会话阶段和服务消息', Technical),
            ],
          ),
          _Category.Device: (
            Label: '本机设备',
            Icon: WorkspaceSymbols.MonitorSmartphone,
            Rows: [
              _Row(WorkspaceSymbols.LaptopMinimal, '设备名称', View.Machine, null),
              if (Pin != null && Pin.isNotEmpty)
                _Row(
                  WorkspaceSymbols.ShieldCheck,
                  '本机证书',
                  View.SupportsHub ? '自建服务管理员登记时使用' : '查看此设备的证书指纹',
                  Certificate,
                ),
            ],
          ),
          if (Account case final Content?)
            _Category.Account: (
              Label: '账号',
              Icon: WorkspaceSymbols.User,
              Rows: [Content],
            ),
        };
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        for (final Group in Categories.values) ...[
          SectionLabel(Group.Label),
          const Divider(height: 1),
          ...Group.Rows,
        ],
      ],
    );
  }
}
