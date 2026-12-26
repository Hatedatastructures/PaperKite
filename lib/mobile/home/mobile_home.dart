import 'dart:async';
import 'dart:convert';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../desktop/core/os_icons.dart';
import '../settings/account_page.dart';
import '../pairing/add_device.dart';
import '../tools/clipboard_page.dart';
import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import '../motion/detail_drawer.dart';
import '../motion/pane_transition.dart';
import '../desktop/desktop_page.dart';
import '../tools/dev_preview_page.dart';
import '../device/device_detail_page.dart';
import '../core/device_directory.dart';
import '../core/device_identity.dart';
import '../core/device_index.dart';
import '../tools/files_page.dart';
import '../core/lan_link.dart';
import '../core/live_island.dart';
import '../core/mobile_pairing.dart';
import '../core/native_bridges.dart';
import '../core/recent_connections.dart';
import '../phone_host/phone_host_bridge.dart';
import '../phone_host/phone_host_page.dart';
import '../pairing/nearby_devices.dart';
import '../pairing/qr_scanner_page.dart';
import '../core/relay.dart';
import '../settings/relay_page.dart';
import '../settings/settings_page.dart';
import '../core/task_center.dart';
import '../terminal/terminals_page.dart';
import '../core/transfer_queue.dart';
import '../core/udp_lan_discovery.dart';

part 'home_assistance_tab.dart';
part 'home_device_cards.dart';
part 'home_device_sync.dart';
part 'home_devices_tab.dart';
part 'home_dialogs.dart';
part 'home_profile_tab.dart';
part 'home_resume.dart';
part 'home_workbench.dart';
part 'home_workbench_panel.dart';

/// 设备首页、远程协助与个人设置共用的移动端入口。
class MobileHome extends StatefulWidget {
  const MobileHome({
    super.key,
    required this.LockedOnLeave,
    required this.ToggleLock,
    this.CreateDirectory = DeviceDirectory.new,
    this.Store,
    this.DiscoverNearby = true,
  });

  final bool LockedOnLeave;
  final Future<String?> Function() ToggleLock;

  /// 首页拥有并释放该目录，状态与壁纸都按设备指纹读取。
  final DeviceDirectory Function() CreateDirectory;
  final MobileStore? Store;
  final bool DiscoverNearby;

  @override
  State<MobileHome> createState() => _MobileHomeState();
}

class _MobileHomeState extends State<MobileHome> with WidgetsBindingObserver {
  late final _Store = widget.Store ?? MobileStore();
  late final _Directory = widget.CreateDirectory();
  final _NearbyKey = GlobalKey();
  final _Recent = RecentConnections();
  String? _SelectedPeer;
  bool _BrowsingDevices = false;
  final _SearchFocus = FocusNode();
  final _ResumeScroll = ScrollController(keepScrollOffset: false);
  late final TaskCenterController _Tasks = TaskCenterController(_Store);
  late final TransferQueueController _Transfers = TransferQueueController(
    Store: _Store,
    Tasks: _Tasks,
  );
  final _Navigator = GlobalKey<NavigatorState>();

  // 远程协助页表单状态
  final _AssistCode = TextEditingController();
  bool _AssistBusy = false;
  MobilePairing? _AssistAttempt;

  bool _SettingsOpen = false;
  bool _TabletMode = false;
  bool _SavingLayout = false;
  Widget? _DetailPage;
  int _DetailId = 0;
  int _TabIndex = 0; // 0: 我的设备, 1: 远程协助, 2: 我的
  bool _AssistHelpOther = true; // true: 协助别人, false: 请别人协助
  String? _InspectedPeerFingerprint; // 详情抽屉与主页当前目标分别保存。
  _ProfileSection _ProfileSubPane = _ProfileSection.Settings;
  final _ProfilePaneKey = GlobalKey();
  bool _KeepProfilePane = false;
  final _SearchText = TextEditingController();
  String _Query = '';
  String _DeviceFilter = 'all'; // 'all' | 'online' | 'offline'
  bool _Confirming = false;
  bool _TasksReady = false;
  String? _PendingLink;
  final _OpenTaskLinks = <String>{};
  bool _DesktopOpen = false;
  int _LoadVersion = 0;
  int _WriteVersion = 0;
  bool _SweepingStatus = false;
  bool _AppForeground = true;
  Timer? _StatusHeartbeatTimer;
  Set<String> _LastLanFingerprints = const {};
  final Map<String, DiscoveredLanHost> _LatestLanHosts = {};
  bool _InitialLoaded = false;
  String _AccountName = '';
  String _AccountSecretHex = '';
  List<int>? _AccountSecret;
  String _AccountTag = '';
  DeviceIdentity? _Identity;
  RelayProfile? _Relay;
  List<PairedDevice> _Devices = [];
  String? _Issue;
  bool _Busy = false;
  bool _HapticsEnabled = true;
  bool _AllowNotifications = true;
  bool _SavingHaptics = false;

  static const _NavItems = [
    (Glyph: ColorOsGlyph.Devices, Label: '我的设备'),
    (Glyph: ColorOsGlyph.Assist, Label: '远程协助'),
    (Glyph: ColorOsGlyph.Account, Label: '我的'),
  ];

  void _SetState(VoidCallback Fn) {
    if (mounted) setState(Fn);
  }

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _Directory.StatusRevision.addListener(_StatusChanged);
    TaskNotificationBridge.RegisterDeepLinkHandler(_HandleDeepLink);
    _StartStatusHeartbeat();
    unawaited(_Load());
  }

  @override
  void didChangeDependencies() {
    super.didChangeDependencies();
    // 展开宽屏时直接接管窄屏设置页。声明式移除页面不会触发用户返回回调。
    final Wide = _UsesProfileColumns(MediaQuery.sizeOf(context));
    if (Wide && _TabIndex == 2) {
      _SettingsOpen = false;
      _KeepProfilePane = true;
    }
  }

  void _StartStatusHeartbeat() {
    _StatusHeartbeatTimer?.cancel();
    _StatusHeartbeatTimer = Timer.periodic(const Duration(seconds: 3), (_) {
      if (_AppForeground && mounted) {
        unawaited(_QuickStatusSweep());
      }
    });
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState State) {
    if (State == AppLifecycleState.resumed) {
      _AppForeground = true;
      unawaited(_Tasks.RefreshPermission());
      _StartStatusHeartbeat();
      unawaited(_QuickStatusSweep());
      unawaited(_ProbeDevicesSilently());
    } else if (State == AppLifecycleState.paused ||
        State == AppLifecycleState.inactive) {
      _AppForeground = false;
      _StatusHeartbeatTimer?.cancel();
      _StatusHeartbeatTimer = null;
    }
  }

  @override
  void dispose() {
    _StatusHeartbeatTimer?.cancel();
    _AssistAttempt?.Cancel();
    _AssistAttempt = null;
    TaskNotificationBridge.UnregisterDeepLinkHandler(_HandleDeepLink);
    WidgetsBinding.instance.removeObserver(this);
    _Directory.StatusRevision.removeListener(_StatusChanged);
    _Directory.Dispose();
    _ResumeScroll.dispose();
    _SearchFocus.dispose();
    _SearchText.dispose();
    _AssistCode.dispose();
    _Transfers.dispose();
    _Tasks.dispose();
    super.dispose();
  }

  void _StatusChanged() {
    if (!mounted) return;
    setState(() {
      final SelectedStatus = _Directory.Status[_SelectedPeer];
      if (!_TabletMode && SelectedStatus != null && SelectedStatus != '在线')
        _SelectedPeer = null;
    });
  }

  Future<void> _SetTabletMode(bool Next) async {
    if (_SavingLayout || Next == _TabletMode) return;
    HapticCue.Toggle(Next);
    setState(() {
      _SavingLayout = true;
      _TabletMode = Next;
      _EndBrowse();
    });
    try {
      await _Store.UpdateMap(
        'preferences',
        (Fields) => Fields['tabletMode'] = Next,
      );
    } catch (_) {
      if (!mounted) return;
      _TabletMode = !Next;
      ShowMobileNotice(context, '未能保存首页模式，已恢复原来的布局。', 2400);
    } finally {
      _SetState(() => _SavingLayout = false);
    }
  }

  Future<void> _SetHaptics(bool Next) async {
    if (_SavingHaptics || Next == _HapticsEnabled) return;
    _SavingHaptics = true;
    setState(() => _HapticsEnabled = HapticCue.Enabled = Next);
    if (Next) HapticCue.Toggle(true);
    try {
      await _Store.UpdateMap(
        'preferences',
        (Fields) => Fields['haptics'] = Next,
      );
    } catch (_) {
      if (!mounted) return;
      setState(() => _HapticsEnabled = HapticCue.Enabled = !Next);
      ShowMobileNotice(context, '未能保存触感设置，已恢复。', 2200);
    } finally {
      _SetState(() => _SavingHaptics = false);
    }
  }

  Future<void> _SetNotifications(bool Next) async {
    await _Store.UpdateMap(
      'preferences',
      (Fields) => Fields['activityNotifications'] = Next,
    );
    LiveIslandController.Instance.SetNotificationsEnabled(Next);
    if (!Next) {
      for (final Task in _Tasks.AllTasks.where((Item) => Item.Active)) {
        unawaited(TaskNotificationBridge.Cancel(Task.Id));
      }
    }
    _SetState(() => _AllowNotifications = Next);
  }

  bool _UsesProfileColumns(Size Window) =>
      Window.width >= 840 &&
      Window.height >= 460 &&
      Window.width > Window.height;

  void _BackFromProfile() {
    FocusManager.instance.primaryFocus?.unfocus();
    final Wide = _UsesProfileColumns(MediaQuery.sizeOf(context));
    setState(() {
      _ProfileSubPane = _ProfileSection.Settings;
      _KeepProfilePane = Wide;
    });
  }

  void _SelectTab(int Next) {
    if (Next == _TabIndex && _DetailPage == null && !_SettingsOpen) {
      if (Next == 0 && _BrowsingDevices) setState(_EndBrowse);
      if (Next == 2) _BackFromProfile();
      return;
    }
    FocusManager.instance.primaryFocus?.unfocus();
    setState(() {
      _DetailPage = null;
      _SettingsOpen = false;
      _ProfileSubPane = _ProfileSection.Settings;
      _KeepProfilePane =
          Next == 2 && _UsesProfileColumns(MediaQuery.sizeOf(context));
      _TabIndex = Next;
      _InspectedPeerFingerprint = null;
      _Issue = null;
    });
  }

  void _HandleDeepLink(String Link) {
    if (!mounted) return;
    final Target = Uri.tryParse(Link);
    if (Target == null ||
        Target.scheme != 'lanremote' ||
        !const {'tasks', 'transfer'}.contains(Target.host) ||
        Target.pathSegments.length != 1 ||
        Target.pathSegments.single.isEmpty)
      return;
    if (!_TasksReady) {
      _PendingLink = Link;
      return;
    }
    unawaited(_ShowTaskDetail(Target.pathSegments.single));
  }

  Future<void> _ShowTaskDetail(String Id) async {
    if (!mounted || !_OpenTaskLinks.add(Id)) return;
    try {
      await Navigator.of(context).push<void>(
        ColorOsPageRoute(
          (Page) => ColorOsBackdrop(
            Child: Scaffold(
              backgroundColor: Colors.transparent,
              appBar: MobilePageBar(Page, const Text('任务详情')),
              body: MobileContent(
                child: ListenableBuilder(
                  listenable: Listenable.merge([_Tasks, _Transfers]),
                  builder: (Context, _) {
                    final Task = _Tasks.Find(Id);
                    final Transfer = Task == null ? _Transfers.Find(Id) : null;
                    if (Task == null && Transfer == null) {
                      return Center(
                        child: Text(
                          '任务已移除或已过期',
                          style: Theme.of(Context).textTheme.bodySmall,
                        ),
                      );
                    }
                    final Dark =
                        Theme.of(Context).brightness == Brightness.dark;
                    final Accent = ColorOsPalette.Accent(Dark);
                    final Name = Task?.DeviceName ?? Transfer!.DeviceName;
                    final Detail = Task?.Detail ?? Transfer!.Message;
                    final Progress = Task?.Progress ?? Transfer!.Progress;
                    return ListView(
                      padding: const EdgeInsets.all(16),
                      children: [
                        LuminousGlassCard(
                          Radius: 24,
                          Padding: EdgeInsets.zero,
                          Child: Column(
                            children: [
                              ColorOsSettingRow(
                                Glyph: switch (Task?.Kind) {
                                  TaskKind.Terminal => ColorOsGlyph.Terminal,
                                  TaskKind.Session => ColorOsGlyph.Desktop,
                                  TaskKind.Batch => ColorOsGlyph.Tasks,
                                  TaskKind.Transfer ||
                                  null => ColorOsGlyph.Files,
                                },
                                Tone: Accent,
                                Title: Task?.Title ?? Transfer!.FileName,
                                Subtitle: [
                                  Name,
                                  Detail,
                                ].where((Part) => Part.isNotEmpty).join(' · '),
                                Trailing: const SizedBox.shrink(),
                              ),
                              if (Progress > 0 && Progress < 1)
                                Padding(
                                  padding: const EdgeInsets.fromLTRB(
                                    16,
                                    0,
                                    16,
                                    14,
                                  ),
                                  child: ClipRRect(
                                    borderRadius: BorderRadius.circular(999),
                                    child: LinearProgressIndicator(
                                      value: Progress,
                                      minHeight: 5,
                                    ),
                                  ),
                                ),
                            ],
                          ),
                        ),
                      ],
                    );
                  },
                ),
              ),
            ),
          ),
        ),
      );
    } finally {
      _OpenTaskLinks.remove(Id);
    }
  }

  Future<void> _Load() async {
    final Version = ++_LoadVersion;
    _Busy = true;
    _Issue = null;
    try {
      final Loaded = await Future.wait<Object?>([
        _Store.Read('devices'),
        _Directory.Load(),
        DeviceIdentity.Load(_Store),
        _Store.Read('relay'),
        _Store.ReadAfterWrites('recent'),
        _Store.Read('account'),
        _Store.ReadAfterWrites('preferences'),
      ]);
      if (!mounted || Version != _LoadVersion) return;
      final Saved = Loaded[0] as String?;
      final Identity = Loaded[2] as DeviceIdentity;
      final Profile = Loaded[3] as String?;
      final Recent = Loaded[4] as String?;
      final AccountRaw = Loaded[5] as String?;
      final PrefRaw = Loaded[6] as String?;

      final RawDevices = Saved == null
          ? <PairedDevice>[]
          : (jsonDecode(Saved) as List)
                .cast<Map<String, dynamic>>()
                .map(PairedDevice.FromJson)
                .toList();
      final Devices = PairedDevice.Deduplicate(RawDevices);
      if (Devices.length != RawDevices.length) {
        unawaited(
          _Store.Write(
            'devices',
            jsonEncode(Devices.map((Device) => Device.ToJson()).toList()),
          ).catchError((Object _) {}),
        );
      }
      final Relay = Profile == null || Profile.isEmpty
          ? null
          : RelayProfile.FromJson(jsonDecode(Profile));
      _Recent.Restore(Recent);
      if (AccountRaw != null && AccountRaw.isNotEmpty) {
        try {
          final AccountData = jsonDecode(AccountRaw) as Map<String, dynamic>;
          _AccountName = (AccountData['name'] as String? ?? '')
              .trim()
              .toLowerCase();
          _AccountSecretHex = (AccountData['secretHex'] as String? ?? '')
              .trim()
              .toLowerCase();
          _AccountSecret = HexToSecretBytes(_AccountSecretHex);
          _AccountTag = _AccountSecret == null
              ? ''
              : DeriveAccountLanTag(_AccountSecret!);
          unawaited(
            PhoneHostChannel.SyncAccountCredentials(
              _AccountTag,
              _AccountSecretHex,
            ),
          );
        } catch (_) {}
      }
      if (!_InitialLoaded && PrefRaw != null && PrefRaw.isNotEmpty) {
        try {
          final Pref = jsonDecode(PrefRaw) as Map<String, dynamic>;
          _TabletMode = Pref['tabletMode'] == true;
          _AllowNotifications = Pref['activityNotifications'] != false;
          _HapticsEnabled = Pref['haptics'] != false;
        } catch (_) {}
      }
      if (!_InitialLoaded) {
        HapticCue.Enabled = _HapticsEnabled;
        LiveIslandController.Instance.SetNotificationsEnabled(
          _AllowNotifications,
        );
      }

      // Only the authenticated probe can turn an unverified cold-start device online.
      _RetainHistory(Devices);
      if (mounted) {
        setState(() {
          _Identity = Identity;
          _Devices = Devices;
          _Relay = Relay;
          _InitialLoaded = true;
          _Busy = false;
        });
      }
      unawaited(_LoadExtendedPreferences());
      unawaited(_ProbeDevicesSilently());
    } catch (_) {
      if (mounted && Version == _LoadVersion) {
        setState(() {
          _Issue = '无法读取安全存储，请解锁设备并重试。';
          _InitialLoaded = true;
          _Busy = false;
        });
      }
    } finally {
      if (Version == _LoadVersion) _Busy = false;
    }
  }

  Future<void> _LoadExtendedPreferences() async {
    try {
      if (!_TasksReady) {
        await _Tasks.Load();
        if (!mounted) return;
        await _Transfers.Load();
      }
      final Cold = await TaskNotificationBridge.ConsumePendingLink();
      if (!mounted) return;
      _TasksReady = true;
      final Link = _PendingLink ?? Cold;
      _PendingLink = null;
      if (Link != null) _HandleDeepLink(Link);
    } catch (_) {}
  }

  Future<void> _Save(List<PairedDevice> Devices) async {
    final Version = ++_WriteVersion;
    final Cleaned = PairedDevice.Deduplicate(Devices);
    await _Store.Write(
      'devices',
      jsonEncode(Cleaned.map((Device) => Device.ToJson()).toList()),
    );
    if (mounted && Version == _WriteVersion) {
      setState(() {
        _Devices = Cleaned;
        _RetainHistory(Cleaned);
        if (Cleaned.isEmpty) _EndBrowse();
        _Issue = null;
      });
    }
  }

  void _RetainHistory(List<PairedDevice> Devices) {
    final Known = {for (final Device in Devices) Device.Fingerprint};
    if (!Known.contains(_SelectedPeer)) _SelectedPeer = null;
    if (!Known.contains(_InspectedPeerFingerprint))
      _InspectedPeerFingerprint = null;
    if (_Recent.Retain(Known)) _SaveRecent();
  }

  void _SaveRecent() => unawaited(
    _Store.WriteCurrent('recent', _Recent.Encode).catchError((Object _) {}),
  );

  // 探测时可能已经预取壁纸。首次桌面成功前和身份异常时均不显示该缓存。
  Uint8List? _Wallpaper(PairedDevice Peer) {
    final Id = Peer.Fingerprint;
    if (!_Recent.HasDesktop(Id) || _Directory.HasVerifiedError(Id)) return null;
    return _Directory.Thumbnails[Id];
  }

  PairedDevice _WithAccountSecret(PairedDevice Peer) {
    final Secret = _AccountSecret;
    if (Secret == null || Secret.length != 32) return Peer;
    if (Peer.AccountLanSecret != null && Peer.AccountLanSecret!.length == 32) {
      return Peer;
    }
    return PairedDevice(
      Peer.Name,
      Peer.Address,
      Peer.Port,
      Peer.Fingerprint,
      Relay: Peer.Relay,
      HasLan: Peer.HasLan,
      AccountLanSecret: Secret,
    );
  }

  void _Open(PairedDevice Peer, String Mode) {
    if (!mounted || _Identity == null || _DesktopOpen || _DetailPage != null)
      return;
    var Recorded = false;
    void Connected() {
      if (Recorded ||
          !mounted ||
          !_Devices.any((D) => D.Fingerprint == Peer.Fingerprint))
        return;
      Recorded = true;
      setState(() {
        _SelectedPeer = Peer.Fingerprint;
        _Recent.Connected(Peer.Fingerprint, Mode, DateTime.now());
        if (_BrowsingDevices) _EndBrowse();
      });
      _SaveRecent();
    }

    final Flag = switch (Mode) {
      '文件' => 1,
      '剪贴板' => 16,
      '终端' => 2,
      _ => 4,
    };
    final Supported = _Directory.Capabilities[Peer.Fingerprint];
    if (Supported != null && Supported & Flag == 0) {
      setState(() => _Issue = '当前主机未提供$Mode，请在电脑端核对版本与权限。');
      HapticCue.ErrorReject();
      return;
    }
    final Status = _Directory.DisplayStatus(Peer.Fingerprint);
    if (Status == '身份核验未通过' || Status == '未授权') {
      unawaited(
        showDialog<bool>(
          context: context,
          builder: (Dialog) => AlertDialog(
            title: Text(Status),
            content: Text(
              '请在电脑端核对设备身份和授权后重新配对。\n${Peer.Name} · ${Peer.Address}',
            ),
            actions: [
              TextButton(
                onPressed: () => Navigator.pop(Dialog, false),
                child: const Text('取消'),
              ),
              FilledButton(
                onPressed: () => Navigator.pop(Dialog, true),
                child: const Text('重新配对'),
              ),
            ],
          ),
        ).then((Confirm) async {
          if (mounted && Confirm == true) await _Add(Peer.Fingerprint);
        }),
      );
      return;
    }
    final ActivePeer = _WithAccountSecret(Peer);
    if (Mode == '桌面' || Mode == '只看' || Mode == '副屏') {
      final DesktopPage = MobileDesktopPage(
        ActivePeer,
        _Identity!,
        OnConnected: Connected,
        Tasks: _Tasks,
        Transfers: _Transfers,
        Capabilities: Supported,
        ViewOnly: Mode == '只看',
        ExtendSecondScreen: Mode == '副屏',
        FirstDesktop: !_Recent.HasDesktop(ActivePeer.Fingerprint),
        BackdropBytes: _Wallpaper(ActivePeer),
        InitialVirtualDisplayReady:
            _Directory.HostSpecs[ActivePeer.Fingerprint]?.VirtualDisplayReady ??
            false,
      );
      setState(() {
        _InspectedPeerFingerprint = null;
        _DesktopOpen = true;
        _Issue = null;
      });
      // 远控桌面直接压入外层持久 Navigator（底层主页全程常驻不销毁，彻底消除连接/返回黑闪与抽搐）。
      unawaited(
        Navigator.of(context)
            .push<void>(ColorOsDesktopPageRoute((_) => DesktopPage))
            .whenComplete(() => _DesktopOpen = false),
      );
      return;
    }
    final Page = switch (Mode) {
      '终端' => TerminalsPage(
        ActivePeer,
        _Identity!,
        OnConnected: Connected,
        Tasks: _Tasks,
      ),
      '文件' => MobileFilesPage(
        ActivePeer,
        _Identity!,
        OnConnected: Connected,
        Tasks: _Tasks,
        Queue: _Transfers,
      ),
      '剪贴板' => MobileClipboardPage(
        ActivePeer,
        _Identity!,
        OnConnected: Connected,
      ),
      '开发预览' => DevPreviewPage(ActivePeer, _Identity!, OnConnected: Connected),
      _ => null,
    };
    if (Page != null) _ShowDetail(Page);
  }

  void _ShowDetail(Widget Page) {
    if (!mounted || _DetailPage != null) return;
    setState(() {
      _DetailPage = Page;
      _DetailId++;
      _Issue = null;
    });
  }

  Future<void> _ApplyAccountResult(AccountLanResult Saved) async {
    await _Store.Write(
      'account',
      jsonEncode({
        'name': Saved.Name,
        'secretHex': Saved.SecretHex,
        'tag': Saved.Tag,
      }),
    );
    if (!mounted) return;
    setState(() {
      _AccountName = Saved.Name;
      _AccountSecretHex = Saved.SecretHex;
      _AccountSecret = HexToSecretBytes(Saved.SecretHex);
      _AccountTag = Saved.Tag;
    });
    unawaited(
      PhoneHostChannel.SyncAccountCredentials(Saved.Tag, Saved.SecretHex),
    );
  }

  Future<void> _SaveAccountName() async {
    final Saved = await Navigator.push<AccountLanResult>(
      context,
      ColorOsPageRoute(
        (_) => AccountPage(
          InitialName: _AccountName,
          InitialSecretHex: _AccountSecretHex,
          PairedCount: _Devices.length,
          Identity: _Identity,
        ),
      ),
    );
    if (Saved == null || !mounted) return;
    await _ApplyAccountResult(Saved);
  }

  DeviceDetailPage _BuildDeviceDetailWidget(
    PairedDevice Peer, {
    bool Embedded = false,
    VoidCallback? OnClose,
  }) {
    final Identity = _Identity;
    return DeviceDetailPage(
      key: ValueKey('detail_${Peer.Fingerprint}'),
      Peer: Peer,
      Labels: _Directory.For(Peer),
      Online: _Directory.Status[Peer.Fingerprint] == '在线',
      StatusRevision: _Directory.StatusRevision,
      ReadStatus: () => _Directory.DisplayStatus(Peer.Fingerprint),
      ReadThumbnail: () => _Wallpaper(Peer),
      ReadOnline: () => _Directory.Status[Peer.Fingerprint] == '在线',
      Thumbnail: _Wallpaper(Peer),
      Specs: _Directory.HostSpecs[Peer.Fingerprint],
      OnRefreshSpecs: Identity == null || Identity.Certificate == 'fixture'
          ? null
          : () async {
              final Info = await _Directory.FetchHostSpecs(
                _WithAccountSecret(Peer),
                Identity,
              );
              if (Info != null &&
                  mounted &&
                  !_Directory.HasVerifiedError(Peer.Fingerprint)) {
                _Directory.SetOnline(Peer.Fingerprint, true);
                if (mounted) setState(() {});
              }
              return Info;
            },
      OnOpenMode: (Mode) => _Open(Peer, Mode),
      OnWake: () => _WakeHost(Peer),
      OnEditLabels: () => _Labels(Peer),
      OnRemove: () async {
        final Removed = await _Forget(Peer);
        if (Removed &&
            mounted &&
            _InspectedPeerFingerprint == Peer.Fingerprint) {
          setState(() => _InspectedPeerFingerprint = null);
        }
        return Removed;
      },
      Embedded: Embedded,
      OnClose: OnClose,
    );
  }

  Future<void> _OpenDeviceDetail(
    PairedDevice Peer, {
    bool TabletDrawer = false,
  }) async {
    if (TabletDrawer) {
      HapticCue.Detent();
      setState(() => _InspectedPeerFingerprint = Peer.Fingerprint);
      return;
    }
    await Navigator.push<void>(
      context,
      ColorOsPageRoute((_) => _BuildDeviceDetailWidget(Peer)),
    );
  }

  @override
  Widget build(BuildContext Context) => LayoutBuilder(
    builder: (Context, Bounds) {
      final IsLandscapeTablet = _UsesProfileColumns(Bounds.biggest);
      final IsTabletGrid = Bounds.maxWidth >= 600 && Bounds.maxHeight >= 460;
      final CompactLandscape = Bounds.maxWidth >= 540 && Bounds.maxHeight < 460;
      final SafeWidth =
          Bounds.maxWidth - MediaQuery.viewPaddingOf(Context).horizontal;
      final Split =
          _TabletMode &&
          IsLandscapeTablet &&
          SafeWidth >= 840 &&
          MediaQuery.textScalerOf(Context).scale(16) <= 21.6;
      final Side = Split && _TabIndex == 2
          ? (SafeWidth * .29).clamp(292.0, 344.0)
          : (SafeWidth * .265).clamp(260.0, 344.0);
      final PanelWidth = Split ? SafeWidth - Side - 14 : null;
      final WideAssist =
          IsLandscapeTablet && (PanelWidth == null || PanelWidth >= 760);
      final ShowBottomBar =
          (IsLandscapeTablet && !Split) ||
          !IsTabletGrid ||
          (!Split && _DetailPage == null) ||
          _DetailPage is PhoneHostPage;
      final Inspected = _InspectedPeerFingerprint == null
          ? null
          : _Devices.where(
              (D) => D.Fingerprint == _InspectedPeerFingerprint,
            ).firstOrNull;

      // 同一个导航器跨方向保留文件、终端与设置子页。只有首页让壁纸延伸到浮岛下方。
      Widget Tabs(Widget Devices) => PaneTransition(
        key: const ValueKey('home-tab-motion'),
        Selection: _TabIndex,
        Travel: const Offset(0, 10),
        Child: IndexedStack(
          index: _TabIndex,
          children: [
            TickerMode(enabled: _TabIndex == 0, child: Devices),
            TickerMode(
              enabled: _TabIndex == 1,
              child: _AssistTab(
                Context,
                IsWide: WideAssist,
                IsMedium: IsTabletGrid && !WideAssist,
              ),
            ),
            if (_TabIndex == 2)
              _ProfileTab(Context, IsWide: IsLandscapeTablet, Workbench: Split)
            else
              const SizedBox.shrink(),
          ],
        ),
      );
      final Main = _TabletMode
          ? _Workbench(
              Context,
              Tabs,
              Side: Split ? Side : null,
              Tablet: IsTabletGrid,
            )
          : Tabs(
              _DevicesTab(
                Context,
                IsGrid: IsTabletGrid,
                IsWide: IsLandscapeTablet,
                CompactLandscape: CompactLandscape,
              ),
            );
      final HomeScaffold = ColorOsBackdrop(
        Child: Stack(
          fit: StackFit.expand,
          children: [
            Scaffold(
              backgroundColor: Colors.transparent,
              extendBody: _TabIndex == 0 && _DetailPage == null,
              body: IsTabletGrid
                  ? _DetailNavigator(
                      BaseChild: Main,
                      Split: Split,
                      ProfileWide: IsLandscapeTablet,
                    )
                  : Main,
              bottomNavigationBar:
                  ShowBottomBar && MediaQuery.viewInsetsOf(Context).bottom == 0
                  ? LiquidGlassTabBar(
                      Items: _NavItems,
                      SelectedIndex: _TabIndex,
                      OnSelected: _SelectTab,
                    )
                  : null,
            ),
            if (IsTabletGrid || Inspected != null)
              _TabletDetailOverlay(
                Peer: Inspected,
                DrawerWidth: IsLandscapeTablet ? 412 : 388,
              ),
          ],
        ),
      );
      return IsTabletGrid
          ? HomeScaffold
          : _DetailNavigator(BaseChild: HomeScaffold);
    },
  );

  Widget _DetailNavigator({
    required Widget BaseChild,
    bool Split = false,
    bool ProfileWide = false,
  }) {
    final BackToProfile =
        _TabIndex == 2 &&
        (_ProfileSubPane != _ProfileSection.Settings ||
            (!ProfileWide && _KeepProfilePane));
    final SearchOpen =
        (_BrowsingDevices && _TabIndex == 0) ||
        (_TabletMode &&
            _Query.isNotEmpty &&
            (_TabIndex == 0 || (Split && _TabIndex == 1)));
    // 目录和抽屉只是首页的局部状态，即使内部导航器只有一页也要截获返回手势。
    return PopScope<Object?>(
      canPop:
          !_SettingsOpen &&
          _DetailPage == null &&
          _InspectedPeerFingerprint == null &&
          !SearchOpen &&
          !(Split && _TabIndex != 0) &&
          _TabIndex != 2,
      onPopInvokedWithResult: (DidPop, Result) {
        if (DidPop || !mounted) return;
        if (_DetailPage != null || _SettingsOpen) {
          _Navigator.currentState?.maybePop(Result);
        } else if (_InspectedPeerFingerprint != null && mounted) {
          setState(() => _InspectedPeerFingerprint = null);
        } else if (BackToProfile) {
          _BackFromProfile();
        } else if (SearchOpen) {
          setState(_EndBrowse);
        } else if (_TabIndex == 2 || Split && _TabIndex != 0) {
          _SelectTab(0);
        }
      },
      child: Navigator(
        key: _Navigator,
        pages: [
          // 横竖屏只更新布局，不让旧主页脱离 Scaffold 后继续执行退场动画。
          ColorOsTransitionPage<void>(
            key: const ValueKey('home'),
            Child: BaseChild,
          ),
          if (_SettingsOpen)
            ColorOsTransitionPage<void>(
              key: const ValueKey('settings'),
              Child: _BuildSettingsPage(Embedded: false),
            ),
          if (_DetailPage != null)
            ColorOsTransitionPage<void>(
              key: ValueKey(_DetailId),
              Child: _DetailPage!,
            ),
        ],
        onDidRemovePage: (Page) {
          if (!mounted) return;
          if (Page.key == const ValueKey('settings') && _SettingsOpen) {
            setState(() {
              _SettingsOpen = false;
              _KeepProfilePane = false;
            });
          } else if (Page.key == ValueKey(_DetailId) && _DetailPage != null) {
            setState(() => _DetailPage = null);
          }
        },
      ),
    );
  }

  Widget _NoticeBanner(BuildContext Context, Color Accent) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    return LuminousGlassCard(
      Radius: 24,
      Padding: const EdgeInsets.fromLTRB(14, 12, 12, 12),
      Margin: EdgeInsets.zero,
      Child: Row(
        children: [
          Container(
            width: 30,
            height: 30,
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              color: ColorOsPalette.AccentSubtle(Dark),
            ),
            child: Icon(
              Icons.info_outline_rounded,
              color: ColorOsPalette.AccentText(Dark),
              size: 17,
            ),
          ),
          const SizedBox(width: 10),
          Expanded(
            child: Text(
              _Issue!,
              style: Theme.of(
                Context,
              ).textTheme.bodySmall?.copyWith(color: ColorOsPalette.Ink(Dark)),
            ),
          ),
          const SizedBox(width: 8),
          FilledButton(
            style: FilledButton.styleFrom(
              minimumSize: const Size(52, 30),
              padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 4),
              textStyle: const TextStyle(
                fontSize: 12.5,
                fontWeight: FontWeight.w600,
              ),
            ),
            onPressed: () => setState(() => _Issue = null),
            child: const Text('知道了'),
          ),
        ],
      ),
    );
  }
}
