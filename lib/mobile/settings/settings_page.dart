import 'dart:async';

import 'package:local_auth_platform_interface/local_auth_platform_interface.dart';
import 'package:material_ui/material_ui.dart';

import '../core/live_island.dart';
import '../core/native_bridges.dart';
import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';

part 'settings_layout_preview.dart';

/// 手机独立页和平板右侧面板共用一套设置及状态来源。
class MobileSettingsPage extends StatefulWidget {
  const MobileSettingsPage({
    super.key,
    required this.OnOpenPhoneHost,
    required this.LockedOnLeave,
    required this.OnToggleLock,
    required this.HapticsEnabled,
    required this.OnToggleHaptics,
    required this.NotificationsEnabled,
    required this.OnToggleNotifications,
    this.SaveNotifications,
    this.HapticsBusy = false,
    this.TabletMode = false,
    this.OnTabletModeChanged,
    this.Embedded = false,
  });

  final VoidCallback OnOpenPhoneHost;
  final bool LockedOnLeave;
  final Future<String?> Function() OnToggleLock;
  final bool HapticsEnabled;
  final bool HapticsBusy;
  final ValueChanged<bool> OnToggleHaptics;
  final bool NotificationsEnabled;
  final Future<void> Function() OnToggleNotifications;
  final Future<void> Function(bool)? SaveNotifications;
  final bool TabletMode;
  final ValueChanged<bool>? OnTabletModeChanged;
  final bool Embedded;

  @override
  State<MobileSettingsPage> createState() => _MobileSettingsPageState();
}

class _MobileSettingsPageState extends State<MobileSettingsPage>
    with WidgetsBindingObserver {
  LiveActivityCapabilities _Caps = const LiveActivityCapabilities();
  bool? _AuthSupported;
  bool _CheckingLock = false;
  bool _ChangingNotifications = false;
  int _ReadVersion = 0;

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    unawaited(_LoadSystemState());
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    super.dispose();
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState State) {
    if (State == AppLifecycleState.resumed) unawaited(_LoadSystemState());
  }

  Future<void> _LoadSystemState() async {
    final Version = ++_ReadVersion;
    final Caps = await TaskNotificationBridge.ReadLiveCapabilities();
    if (!mounted || Version != _ReadVersion) return;
    setState(() => _Caps = Caps);
    var Supported = false;
    try {
      Supported = await LocalAuthPlatform.instance.isDeviceSupported();
    } catch (_) {}
    if (mounted && Version == _ReadVersion)
      setState(() => _AuthSupported = Supported);
  }

  void _Notice(String Message) {
    if (mounted) ShowMobileNotice(context, Message, 2300);
  }

  Future<void> _ToggleLock(bool Next) async {
    if (_CheckingLock || _AuthSupported != true) return;
    setState(() => _CheckingLock = true);
    try {
      final Issue = await widget.OnToggleLock();
      if (!mounted) return;
      if (Issue != null) {
        HapticCue.ErrorReject();
        _Notice(Issue);
      } else {
        HapticCue.Toggle(Next);
      }
    } catch (_) {
      _Notice('无法验证身份，原设置已保留。');
    } finally {
      if (mounted) setState(() => _CheckingLock = false);
    }
  }

  // 系统授权和用户在应用内的选择分别记录。仅显式开启时请求授权。
  Future<void> _ToggleNotifications(bool Next) async {
    if (_ChangingNotifications) return;
    setState(() => _ChangingNotifications = true);
    try {
      if (Next && !_Caps.HasNotificationPermission) {
        if (_Caps.SdkInt > 0 && _Caps.SdkInt < 33) {
          await _GoToPermissions();
          return;
        }
        await widget.OnToggleNotifications();
        if (!mounted) return;
        await _LoadSystemState();
        if (!mounted) return;
        if (!_Caps.HasNotificationPermission) {
          _Notice('未获得通知权限，请在系统设置中允许纸鸢发送通知。');
          return;
        }
      }
      await widget.SaveNotifications?.call(Next);
      if (mounted) HapticCue.Toggle(Next);
    } catch (_) {
      _Notice('未能保存通知设置，请重试。');
    } finally {
      if (mounted) setState(() => _ChangingNotifications = false);
    }
  }

  Future<void> _GoToPermissions() async {
    if (!await TaskNotificationBridge.OpenNotificationSettings()) {
      _Notice('请在系统设置中打开纸鸢的通知权限。');
    }
  }

  Future<void> _TestNotification() async {
    final Live = LiveIslandController.Instance;
    if (Live.Testing) {
      Live.StopSystemNotificationTest();
      return;
    }
    if (!_Caps.HasNotificationPermission ||
        !widget.NotificationsEnabled ||
        Live.HasActive)
      return;
    HapticCue.Confirm();
    if (!await Live.StartSystemNotificationTest() && !Live.HasActive) {
      _Notice('系统未接受测试通知，请检查通知权限。');
    }
  }

  Widget _Switch({
    required String Id,
    required String Title,
    String? Note,
    required bool Value,
    required ValueChanged<bool>? Change,
    bool Pending = false,
    Widget? Leading,
  }) {
    final Dark = Theme.of(context).brightness == Brightness.dark;
    final Action = Pending ? null : Change;
    return MergeSemantics(
      child: InkWell(
        key: ValueKey('row-$Id'),
        onTap: Action == null ? null : () => Action(!Value),
        child: Padding(
          padding: EdgeInsets.symmetric(
            horizontal: 16,
            vertical: widget.Embedded ? 11 : 14,
          ),
          child: Row(
            children: [
              if (Leading != null) ...[Leading, const SizedBox(width: 14)],
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      Title,
                      style: TextStyle(
                        fontSize: 16,
                        fontWeight: FontWeight.w500,
                        color: ColorOsPalette.Ink(Dark),
                      ),
                    ),
                    if (Note != null) ...[
                      const SizedBox(height: 4),
                      Text(
                        Note,
                        style: TextStyle(
                          fontSize: 13,
                          height: 1.4,
                          color: Dark
                              ? const Color(0xffaeb7c5)
                              : const Color(0xff606b7c),
                        ),
                      ),
                    ],
                  ],
                ),
              ),
              const SizedBox(width: 12),
              if (Pending)
                const SizedBox(
                  width: 44,
                  height: 24,
                  child: Center(
                    child: SizedBox.square(
                      dimension: 18,
                      child: CircularProgressIndicator(strokeWidth: 2),
                    ),
                  ),
                )
              else
                ColorOsSwitch(
                  key: ValueKey(Id),
                  Value: Value,
                  AutoHaptic: false,
                  OnChanged: Action,
                ),
            ],
          ),
        ),
      ),
    );
  }

  Widget _ThemeChoice(
    BuildContext Context,
  ) => ValueListenableBuilder<ThemeMode>(
    valueListenable: MobileThemeMode,
    builder: (Context, Mode, _) {
      const Modes = [ThemeMode.system, ThemeMode.light, ThemeMode.dark];
      const Labels = ['跟随系统', '浅色', '深色'];
      void Select(int Index) {
        if (Modes[Index] == Mode) return;
        HapticCue.Detent();
        unawaited(
          SetMobileThemeMode(
            Modes[Index],
            OnFailure: () => _Notice('未能保存主题，已恢复原来的外观。'),
          ),
        );
      }

      final Picker = ColorOsSegmentedPill(
        Labels: Labels,
        SelectedIndex: Modes.indexOf(Mode),
        OnChanged: Select,
      );
      return Padding(
        padding: EdgeInsets.symmetric(
          horizontal: 16,
          vertical: widget.Embedded ? 9 : 12,
        ),
        child: LayoutBuilder(
          builder: (Context, Bounds) {
            const Title = Text(
              '主题',
              style: TextStyle(fontSize: 16, fontWeight: FontWeight.w500),
            );
            final Scale = MediaQuery.textScalerOf(Context);
            if (Bounds.maxWidth < Scale.scale(210) || Scale.scale(14) > 22) {
              return Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  for (final (Index, Label) in Labels.indexed)
                    Semantics(
                      selected: Modes[Index] == Mode,
                      button: true,
                      child: InkWell(
                        onTap: () => Select(Index),
                        child: Padding(
                          padding: const EdgeInsets.symmetric(vertical: 12),
                          child: Row(
                            children: [
                              Expanded(child: Text(Label)),
                              if (Modes[Index] == Mode)
                                const Icon(PaperKiteSymbols.Check, size: 19),
                            ],
                          ),
                        ),
                      ),
                    ),
                ],
              );
            }
            if (Bounds.maxWidth < Scale.scale(370)) return Picker;
            return Row(
              children: [
                const Expanded(child: Title),
                SizedBox(width: Bounds.maxWidth * .70, child: Picker),
              ],
            );
          },
        ),
      );
    },
  );

  Widget _Notifications(BuildContext Context) {
    final Enabled =
        widget.NotificationsEnabled && _Caps.HasNotificationPermission;
    final Note = switch (_Caps.HasNotificationPermission) {
      false when _Caps.SdkInt < 33 => '通知已被系统关闭，点此前往设置',
      false => '开启时将请求系统通知权限',
      true when !Enabled => '开启后显示会话和任务进度',
      true when _Caps.PromotedSupported && _Caps.CanPostPromoted =>
        '在状态栏和通知栏显示会话与任务进度',
      true => '在通知栏显示会话与任务进度',
    };
    return ColorOsCardGroup(
      Margin: EdgeInsets.zero,
      Children: [
        _Switch(
          Id: 'activity-notifications',
          Title: '会话与任务通知',
          Note: Note,
          Value: Enabled,
          Change: _ToggleNotifications,
          Pending: _ChangingNotifications,
        ),
        ListenableBuilder(
          listenable: LiveIslandController.Instance,
          builder: (Context, _) {
            final Live = LiveIslandController.Instance;
            final Busy = Live.HasActive && !Live.Testing;
            return Padding(
              padding: EdgeInsets.symmetric(
                horizontal: 12,
                vertical: widget.Embedded ? 4 : 8,
              ),
              child: Align(
                alignment: Alignment.centerLeft,
                child: Wrap(
                  spacing: 10,
                  runSpacing: 6,
                  children: [
                    TextButton.icon(
                      onPressed: _GoToPermissions,
                      icon: const Icon(Icons.open_in_new_rounded, size: 17),
                      label: const Text('系统通知设置'),
                    ),
                    if (Enabled)
                      OutlinedButton.icon(
                        onPressed: Busy || _ChangingNotifications
                            ? null
                            : _TestNotification,
                        icon: Icon(
                          Live.Testing
                              ? PaperKiteSymbols.X
                              : PaperKiteSymbols.Bell,
                          size: 17,
                        ),
                        label: Text(
                          Live.Testing
                              ? '结束测试'
                              : Busy
                              ? '任务进行中'
                              : '测试通知',
                        ),
                      ),
                  ],
                ),
              ),
            );
          },
        ),
      ],
    );
  }

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final BigType = MediaQuery.textScalerOf(Context).scale(16) > 21;
    Widget Section(String Label) => Padding(
      padding: widget.Embedded
          ? const EdgeInsets.fromLTRB(5, 12, 5, 6)
          : const EdgeInsets.fromLTRB(5, 18, 5, 9),
      child: Text(
        Label,
        style: TextStyle(
          fontSize: 14,
          fontWeight: FontWeight.w500,
          color: Dark ? const Color(0xffb4becd) : const Color(0xff586478),
        ),
      ),
    );
    return MobileSettingsList(
      Context,
      Title: '设置',
      Embedded: widget.Embedded,
      CompactHeader: true,
      Top: 0,
      Children: [
        Section('外观与交互'),
        ColorOsCardGroup(
          Margin: EdgeInsets.zero,
          Children: [
            _Switch(
              Id: 'tablet-mode-switch',
              Title: '平板模式',
              Note: widget.TabletMode ? '宽屏双栏，窄屏按状态分组' : '正常模式，优先显示最近连接',
              Value: widget.TabletMode,
              Change: widget.OnTabletModeChanged,
              Leading: BigType
                  ? null
                  : _LayoutPreview(Tablet: widget.TabletMode),
            ),
            _ThemeChoice(Context),
            _Switch(
              Id: 'haptics-switch',
              Title: '触感反馈',
              Value: widget.HapticsEnabled,
              Change: widget.HapticsBusy ? null : widget.OnToggleHaptics,
            ),
          ],
        ),
        Section('安全与设备'),
        ColorOsCardGroup(
          Margin: EdgeInsets.zero,
          Children: [
            _Switch(
              Id: 'verify-on-return',
              Title: '离开后验证身份',
              Note: switch (_AuthSupported) {
                null => '正在检查本机验证方式',
                false => '请先在系统中设置锁屏密码或指纹',
                true => '从后台返回时使用本机身份验证',
              },
              Value: widget.LockedOnLeave,
              Change: _AuthSupported == true ? _ToggleLock : null,
              Pending: _CheckingLock,
            ),
            if (Theme.of(Context).platform == TargetPlatform.android)
              ColorOsSettingRow(
                ShowIcon: false,
                Tone: ColorOsPalette.Accent(Dark),
                Title: '电脑远控本机',
                Subtitle: '管理接收、授权和局域网共享',
                OnTap: widget.OnOpenPhoneHost,
              ),
          ],
        ),
        if (_Caps.SdkInt > 0) ...[Section('通知'), _Notifications(Context)],
      ],
    );
  }
}
