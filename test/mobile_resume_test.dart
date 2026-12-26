import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:local_auth_platform_interface/local_auth_platform_interface.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/mobile/core/device_directory.dart';
import 'package:paperkite_workspace/mobile/core/live_island.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/core/native_bridges.dart';
import 'package:paperkite_workspace/mobile/core/recent_connections.dart';
import 'package:paperkite_workspace/mobile/core/task_center.dart';
import 'package:paperkite_workspace/mobile/device/device_detail_page.dart';
import 'package:paperkite_workspace/mobile/home/mobile_home.dart';
import 'package:paperkite_workspace/mobile/pairing/nearby_devices.dart';
import 'package:paperkite_workspace/mobile/pairing/qr_scanner_page.dart';
import 'package:paperkite_workspace/mobile/phone_host/phone_host_page.dart';
import 'package:paperkite_workspace/mobile/settings/account_page.dart';
import 'package:paperkite_workspace/mobile/settings/relay_page.dart';
import 'package:paperkite_workspace/mobile/settings/settings_page.dart';
import 'package:paperkite_workspace/mobile/terminal/terminals_page.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';

const _Export = bool.fromEnvironment('PAPERKITE_RESUME_PREVIEWS');
const _Output = String.fromEnvironment(
  'PAPERKITE_PREVIEW_DIR',
  defaultValue: 'dist/mobile/resume',
);
const _Tablet = Size(1152, 720);
const _Phone = Size(390, 844);
const _Portrait = Size(720, 1152);
const _Font = 'ResumeTestSans';

class _SettingsAuth extends LocalAuthPlatform {
  bool Available = true;
  @override
  Future<bool> isDeviceSupported() async => Available;
}

final _Peers = [
  for (final (Index, Name) in const [
    '书房工作站',
    '公司电脑',
    '客厅主机',
    '旅途笔记本',
    '剪辑室',
  ].indexed)
    PairedDevice(Name, '192.0.2.${11 + Index}', 45861, '${Index + 1}' * 64),
];

Future<void> _LoadFonts() async {
  final Fonts = '${Platform.environment['SystemRoot']}/Fonts';
  final Cjk = File('$Fonts/NotoSansSC-VF.ttf');
  final Loader = FontLoader(_Font);
  for (final FileValue
      in Cjk.existsSync()
          ? [Cjk]
          : [File('$Fonts/msyh.ttc'), File('$Fonts/msyhbd.ttc')]) {
    Loader.addFont(FileValue.readAsBytes().then(ByteData.sublistView));
  }
  await Loader.load();
  for (final (Family, Asset) in const [
    ('Cascadia Code', 'assets/fonts/cascadia/CascadiaCode.ttf'),
    ('WorkspaceLucide', 'assets/icons/Workspace.ttf'),
    ('MaterialIcons', 'fonts/MaterialIcons-Regular.otf'),
  ]) {
    await (FontLoader(Family)..addFont(rootBundle.load(Asset))).load();
  }
}

Future<void> _Render(WidgetTester Tester, GlobalKey Key, String Label) async {
  if (!_Export) return;
  for (final Asset in Tester.widgetList<Image>(
    find.byType(Image),
  ).map((ImageValue) => ImageValue.image).toSet()) {
    await Tester.runAsync(() => precacheImage(Asset, Key.currentContext!));
  }
  await Tester.pumpAndSettle();
  await Tester.runAsync(() async {
    final Layer =
        Key.currentContext!.findRenderObject()! as RenderRepaintBoundary;
    final ImageValue = await Layer.toImage(
      pixelRatio: Layer.size.width < 500 ? 2 : 1.5,
    );
    try {
      final Data = await ImageValue.toByteData(format: ui.ImageByteFormat.png);
      final Output = File('$_Output/$Label.png');
      await Output.parent.create(recursive: true);
      await Output.writeAsBytes(Data!.buffer.asUint8List());
    } finally {
      ImageValue.dispose();
    }
  });
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  final Store = <String, String>{};
  const Channel = MethodChannel('lanremote/mobile_store');
  final Messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  final First = _Peers[0].Fingerprint, Second = _Peers[1].Fingerprint;
  var FailSave = false;
  const Notifications = MethodChannel('lanremote/notifications');
  final Calls = <MethodCall>[];
  final Live = LiveIslandController.Instance;
  final OriginalAuth = LocalAuthPlatform.instance;
  final Auth = _SettingsAuth();
  var Granted = true, AcceptRequest = true, AcceptPreview = true;
  var RequestCount = 0;
  var Api = 36;
  String? LockError;
  if (_Export) setUpAll(_LoadFonts);

  setUp(() {
    FailSave = false;
    Granted = AcceptRequest = AcceptPreview = Auth.Available = true;
    LocalAuthPlatform.instance = Auth;
    LockError = null;
    Api = 36;
    RequestCount = 0;
    Calls.clear();
    Messenger.setMockMethodCallHandler(Notifications, (Call) async {
      Calls.add(Call);
      return switch (Call.method) {
        'hasPermission' => Granted,
        'requestPermission' => Granted = AcceptRequest,
        'liveCapabilities' => {
          'sdkInt': Api,
          'promotedSupported': Api >= 36,
          'canPostPromoted': Granted && Api >= 36,
          'hasNotificationPermission': Granted,
        },
        'updateLiveActivity' => AcceptPreview && Granted,
        'openNotificationSettings' || 'notify' => true,
        _ => null,
      };
    });
    Store.clear();
    Store['identity'] = jsonEncode({
      'certificate': 'fixture',
      'key': 'fixture',
    });
    Store['preferences'] = jsonEncode({'haptics': false});
    Messenger.setMockMethodCallHandler(Channel, (Call) async {
      final Key = Call.arguments['key'] as String;
      if (FailSave &&
          Call.method == 'write' &&
          (Key == 'preferences' || Key == 'appearance')) {
        throw PlatformException(code: 'save_failed');
      }
      if (Call.method == 'write') Store[Key] = Call.arguments['value'];
      return Call.method == 'read' ? Store[Key] : null;
    });
  });
  tearDown(() {
    Messenger.setMockMethodCallHandler(Channel, null);
    Messenger.setMockMethodCallHandler(Notifications, null);
    LocalAuthPlatform.instance = OriginalAuth;
    Live.ClearAll(SyncNative: false);
    Live.SetNotificationsEnabled(true);
    HapticCue.Enabled = true;
  });

  Future<({GlobalKey Key, DeviceDirectory Directory})> Pump(
    WidgetTester Tester, {
    Size Window = _Tablet,
    int Count = 5,
    int Online = 3,
    bool Dark = false,
    bool Prefetched = false,
    List<PairedDevice>? Devices,
  }) async {
    Tester.view.devicePixelRatio = 1;
    Tester.view.physicalSize = Window;
    addTearDown(Tester.view.reset);
    final Peers = Devices ?? _Peers.take(Count);
    final Directory = DeviceDirectory();
    Store['devices'] = jsonEncode(Peers.map((Peer) => Peer.ToJson()).toList());
    Store['directory'] = jsonEncode({
      for (final Peer in Peers.skip(Online))
        Peer.Fingerprint: DeviceLabels(
          LastSeen: DateTime.now()
              .subtract(const Duration(days: 1))
              .millisecondsSinceEpoch,
        ).ToJson(),
    });
    for (final (Index, Peer) in Peers.indexed) {
      Directory.SetOnline(Peer.Fingerprint, Index < Online);
      Directory.HostSpecs[Peer.Fingerprint] = HostHardwareInfo(
        Os: Index == 3
            ? 'Ubuntu'
            : Index == 2
            ? 'Windows 10'
            : 'Windows 11',
      );
    }
    if (Prefetched) {
      final Bytes = await Tester.runAsync(
        () => rootBundle.load('assets/desktop/workspace-cover.webp'),
      );
      for (final Peer in Peers.take(2)) {
        Directory.Thumbnails[Peer.Fingerprint] = Bytes!.buffer.asUint8List();
      }
    }
    final Key = GlobalKey();
    final ThemeValue = BuildColorOsTheme(
      Dark ? Brightness.dark : Brightness.light,
    );
    // 按钮样式覆盖全局字号和字体，桌面测试引擎缺少 Android 的中文回退字体。
    ButtonStyle? PreviewStyle(ButtonStyle? Style) => Style?.copyWith(
      textStyle: WidgetStatePropertyAll(
        Style.textStyle?.resolve({})?.copyWith(fontFamily: _Font),
      ),
    );
    await Tester.pumpWidget(
      RepaintBoundary(
        key: Key,
        child: MaterialApp(
          debugShowCheckedModeBanner: false,
          theme: _Export
              ? ThemeValue.copyWith(
                  appBarTheme: ThemeValue.appBarTheme.copyWith(
                    titleTextStyle: ThemeValue.appBarTheme.titleTextStyle
                        ?.copyWith(fontFamily: _Font),
                  ),
                  textTheme: ThemeValue.textTheme.apply(fontFamily: _Font),
                  filledButtonTheme: FilledButtonThemeData(
                    style: PreviewStyle(ThemeValue.filledButtonTheme.style),
                  ),
                  textButtonTheme: TextButtonThemeData(
                    style: PreviewStyle(ThemeValue.textButtonTheme.style),
                  ),
                  outlinedButtonTheme: OutlinedButtonThemeData(
                    style: PreviewStyle(ThemeValue.outlinedButtonTheme.style),
                  ),
                )
              : ThemeValue,
          home: StatefulBuilder(
            builder: (Context, Update) => MobileHome(
              LockedOnLeave: Store['lock'] == 'on',
              ToggleLock: () async {
                RequestCount++;
                if (LockError == null)
                  Update(
                    () => Store['lock'] = Store['lock'] == 'on' ? 'off' : 'on',
                  );
                return LockError;
              },
              CreateDirectory: () => Directory,
            ),
          ),
        ),
      ),
    );
    await Tester.pumpAndSettle();
    return (Key: Key, Directory: Directory);
  }

  group('平板模式', () {
    final Switch = find.byKey(const ValueKey('tablet-mode-switch'));
    final Split = find.byKey(const ValueKey('workbench-split'));
    Finder PeerRow(String Id) => find.byKey(ValueKey('workbench-peer-$Id'));
    Finder Panel(String Id) => find.byKey(ValueKey('workbench-panel-$Id'));
    Finder Cover(String Id) => find.byKey(ValueKey('workbench-cover-$Id'));
    Finder SideTab(int Index) => find.byKey(ValueKey('workbench-nav-$Index'));
    Finder BottomTab(String Name) => find.descendant(
      of: find.byType(LiquidGlassTabBar),
      matching: find.text(Name),
    );
    Future<void> Tap(WidgetTester Tester, Finder Find) async {
      await Tester.ensureVisible(Find);
      await Tester.pumpAndSettle();
      await Tester.tap(Find);
      await Tester.pumpAndSettle();
      expect(Tester.takeException(), isNull);
    }

    void Enable() => Store['preferences'] = jsonEncode({
      'haptics': false,
      'tabletMode': true,
    });

    Future<void> Back(WidgetTester Tester) async {
      await Tester.binding.handlePopRoute();
      await Tester.pumpAndSettle();
      expect(Tester.takeException(), isNull);
    }

    bool IsOn(WidgetTester Tester, String Id) =>
        Tester.widget<ColorOsSwitch>(find.byKey(ValueKey(Id))).Value;

    Future<void> CheckPairingEntry(WidgetTester Tester) async {
      expect(find.text('任务中心', skipOffstage: false), findsNothing);
      final Scan = find.text('扫码配对');
      expect(Scan.hitTestable(), findsOneWidget);
      expect(
        Tester.getTopLeft(Scan).dy,
        lessThan(Tester.getTopLeft(find.text('自建中继服务')).dy),
      );
      await Tester.tap(Scan);
      await Tester.pump();
      // 扫码页有持续扫描动画，等路由展开即可。
      await Tester.pump(const Duration(milliseconds: 450));
      expect(find.byType(QrScannerPage), findsOneWidget);
      await Back(Tester);
      expect(Scan.hitTestable(), findsOneWidget);
      expect(Store['recent'], isNull);
    }

    testWidgets('个人页手机连接管理、账号、触感回滚与本机验证', (Tester) async {
      final State = await Pump(Tester, Window: _Phone);
      await Tap(Tester, BottomTab('我的'));
      await _Render(Tester, State.Key, 'profile-phone');
      await CheckPairingEntry(Tester);
      expect(find.text('本机证书指纹'), findsOneWidget);
      await Tap(Tester, find.byKey(const ValueKey('profile-account')));
      expect(find.byType(AccountPage), findsOneWidget);
      await Back(Tester);
      await Tap(Tester, find.byKey(const ValueKey('profile-settings')));
      expect(find.byType(MobileSettingsPage), findsOneWidget);
      expect(IsOn(Tester, 'haptics-switch'), isFalse);
      FailSave = true;
      await Tap(Tester, find.byKey(const ValueKey('haptics-switch')));
      expect(HapticCue.Enabled, isFalse);
      expect(IsOn(Tester, 'haptics-switch'), isFalse);
      expect(find.textContaining('未能保存触感'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      FailSave = false;
      await Tap(Tester, find.text('触感反馈'));
      expect(HapticCue.Enabled, isTrue);
      expect(jsonDecode(Store['preferences']!)['haptics'], isTrue);
      LockError = '取消验证';
      await Tap(Tester, find.text('离开后验证身份'));
      expect(IsOn(Tester, 'verify-on-return'), isFalse);
      expect(find.text('取消验证'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      LockError = null;
      await Tap(Tester, find.byKey(const ValueKey('verify-on-return')));
      expect(RequestCount, 2);
      expect(IsOn(Tester, 'verify-on-return'), isTrue);
      await Tap(Tester, find.text('电脑远控本机'));
      expect(find.byType(PhoneHostPage), findsOneWidget);
      await Back(Tester);
      expect(IsOn(Tester, 'verify-on-return'), isTrue);
      await Back(Tester);
      await Tap(Tester, find.byKey(const ValueKey('profile-device-summary')));
      expect(find.text('切换设备'), findsOneWidget);
    });

    testWidgets('个人页平板只用两栏，子项逐级返回且不改变设备和搜索', (Tester) async {
      Enable();
      final State = await Pump(Tester, Dark: true);
      await Tester.enterText(find.byType(TextField).first, '公司');
      await Tester.pumpAndSettle();
      await Tap(Tester, PeerRow(Second));
      final Discovery = Tester.state(
        find.byType(NearbyDevices, skipOffstage: false),
      );
      await Tap(Tester, SideTab(2));
      expect(PeerRow(Second), findsNothing);
      expect(find.text('搜索设备或地址'), findsNothing);
      expect(
        Tester.state(find.byType(NearbyDevices, skipOffstage: false)),
        same(Discovery),
      );
      await _Render(Tester, State.Key, 'settings-tablet-dark');
      await CheckPairingEntry(Tester);
      expect(Switch, findsOneWidget);
      await Tap(Tester, find.text('自建中继服务'));
      expect(find.byType(RelayPage), findsOneWidget);
      await Back(Tester);
      expect(Switch, findsOneWidget);
      await Tap(Tester, find.text('本机证书指纹'));
      expect(find.byType(FingerprintPage), findsOneWidget);
      await Tap(Tester, find.byKey(const ValueKey('profile-account')));
      expect(find.byType(AccountPage), findsOneWidget);
      await Back(Tester);
      expect(Switch, findsOneWidget);
      await Back(Tester);
      expect(Cover(Second), findsOneWidget);
      expect(find.text('公司'), findsOneWidget);
      await Back(Tester);
      expect(PeerRow(First), findsOneWidget);
      await Tap(Tester, SideTab(2));
      await Tap(Tester, SideTab(1));
      expect(find.text('开始远控'), findsOneWidget);
    });

    testWidgets('个人页拒绝授权和系统设置返回不误报，恢复权限后可启动或停止预览', (Tester) async {
      Granted = AcceptRequest = false;
      final State = await Pump(Tester, Window: _Phone, Dark: true);
      await Tap(Tester, BottomTab('我的'));
      await _Render(Tester, State.Key, 'profile-phone-dark');
      await Tap(Tester, find.text('设置'));
      expect(find.text('测试通知'), findsNothing);
      expect(IsOn(Tester, 'activity-notifications'), isFalse);
      await _Render(Tester, State.Key, 'settings-permission');
      await Tap(Tester, find.text('会话与任务通知'));
      expect(IsOn(Tester, 'activity-notifications'), isFalse);
      expect(Calls.where((C) => C.method == 'requestPermission'), hasLength(1));
      expect(find.textContaining('未获得通知权限'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      await Tap(Tester, find.text('系统通知设置'));
      expect(
        Calls.where((C) => C.method == 'openNotificationSettings'),
        hasLength(1),
      );
      Granted = true;
      Tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.inactive);
      Tester.binding.handleAppLifecycleStateChanged(AppLifecycleState.resumed);
      await Tester.pumpAndSettle();
      expect(IsOn(Tester, 'activity-notifications'), isTrue);
      await _Render(Tester, State.Key, 'settings-phone-dark');
      AcceptPreview = false;
      await Tap(Tester, find.text('测试通知'));
      expect(Live.Testing, isFalse);
      expect(find.textContaining('系统未接受测试通知'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      AcceptPreview = true;
      await Tap(Tester, find.text('测试通知'));
      expect(Live.Testing, isTrue);
      await Tap(Tester, find.text('结束测试'));
      expect(Live.Testing, isFalse);
      expect(Calls.where((C) => C.method == 'stopLiveActivity'), isNotEmpty);
      await Tap(Tester, find.text('测试通知'));
      for (var I = 0; I < 4; I++) {
        await Tester.pump(const Duration(milliseconds: 1500));
      }
      await Tester.pumpAndSettle();
      expect(Live.HasActive, isFalse);
      expect(Calls.where((C) => C.method == 'requestPermission'), hasLength(1));
    });

    testWidgets('个人页关闭提醒保留任务，重启后不自动恢复且测试让位给真实任务', (Tester) async {
      Enable();
      await Pump(Tester);
      await Tap(Tester, SideTab(2));
      await Tap(Tester, find.text('测试通知'));
      final Tasks = TaskCenterController();
      addTearDown(Tasks.dispose);
      await Tasks.Load();
      Future<void> Run(int Version) => Tasks.Upsert(
        TaskItem(
          Id: 'job',
          Kind: TaskKind.Terminal,
          DeviceFingerprint: First,
          DeviceName: '设备',
          Title: '任务 $Version',
          Detail: '',
          Status: TaskStatus.Running,
          UpdatedAtMs: 1,
          Version: Version,
        ),
        SendNotification: true,
      );
      await Run(1);
      await Tester.pumpAndSettle();
      expect(Live.Testing, isFalse);
      expect(Live.Active?.Id, 'term_job');
      expect(find.text('测试通知'), findsNothing);
      FailSave = true;
      await Tap(Tester, find.text('会话与任务通知'));
      expect(Live.NotificationsEnabled, isTrue);
      expect(IsOn(Tester, 'activity-notifications'), isTrue);
      await Tester.pump(const Duration(seconds: 3));
      FailSave = false;
      await Tap(Tester, find.byKey(const ValueKey('activity-notifications')));
      expect(Calls.where((C) => C.method == 'stopLiveActivity'), isNotEmpty);
      expect(
        jsonDecode(Store['preferences']!)['activityNotifications'],
        isFalse,
      );
      Calls.clear();
      await Run(2);
      expect(Live.Active?.Title, '任务 2');
      expect(Tasks.AllTasks, hasLength(1));
      await Pump(Tester);
      await Tap(Tester, SideTab(2));
      expect(IsOn(Tester, 'activity-notifications'), isFalse);
      await Run(3);
      expect(
        Calls.where((C) => ['updateLiveActivity', 'notify'].contains(C.method)),
        isEmpty,
      );
      await Tap(Tester, find.text('会话与任务通知'));
      expect(Calls.where((C) => C.method == 'requestPermission'), isEmpty);
      expect(
        Calls.lastWhere(
          (C) => C.method == 'updateLiveActivity',
        ).arguments['title'],
        '任务 3',
      );
      await Run(4);
      expect(Calls.where((C) => C.method == 'notify'), hasLength(1));
      await Tasks.Remove('job');
      await Tester.pumpAndSettle();
    });

    testWidgets('个人页主题保存失败恢复上次外观，大字可见完整选项，拖动开关只提交一次', (Tester) async {
      addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
      final State = await Pump(Tester, Window: _Phone);
      await Tap(Tester, BottomTab('我的'));
      await Tap(Tester, find.text('设置'));
      await _Render(Tester, State.Key, 'settings-phone-normal');
      await Tap(Tester, find.text('浅色'));
      expect(Store['appearance'], 'light');
      FailSave = true;
      await Tap(Tester, find.text('深色'));
      expect(MobileThemeMode.value, ThemeMode.light);
      expect(find.textContaining('未能保存主题'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      FailSave = false;
      await Tester.drag(Switch, const Offset(60, 0));
      await Tester.pumpAndSettle();
      expect(IsOn(Tester, 'tablet-mode-switch'), isTrue);
      expect(jsonDecode(Store['preferences']!)['tabletMode'], true);
      Tester.platformDispatcher.textScaleFactorTestValue = 1.8;
      await Tester.pumpAndSettle();
      expect(find.byType(ColorOsSegmentedPill), findsNothing);
      await Tap(Tester, find.text('跟随系统'));
      expect(Store['appearance'], 'system');
      expect(MobileThemeMode.value, ThemeMode.system);
    });

    testWidgets('个人页横竖屏保持账号草稿、当前面板和返回层级', (Tester) async {
      Enable();
      final State = await Pump(Tester);
      await Tap(Tester, SideTab(2));
      await Tap(Tester, find.byKey(const ValueKey('profile-account')));
      final User = find
          .descendant(
            of: find.byType(AccountPage),
            matching: find.byType(TextField),
          )
          .first;
      await Tester.enterText(User, 'draft');
      for (final Window in [_Portrait, _Tablet, _Portrait]) {
        Tester.view.physicalSize = Window;
        await Tester.pumpAndSettle();
        expect(Tester.takeException(), isNull);
        expect(Tester.widget<TextField>(User).controller!.text, 'draft');
      }
      await Back(Tester);
      expect(find.byKey(const ValueKey('profile-settings')), findsOneWidget);
      expect(Store.containsKey('account'), isFalse);
      await Tap(Tester, find.text('设置'));
      Tester.view.physicalSize = _Tablet;
      await Tester.pumpAndSettle();
      expect(find.byType(MobileSettingsPage), findsOneWidget);
      expect(find.byType(LiquidGlassTabBar), findsNothing);
      Tester.view.physicalSize = _Portrait;
      await Tester.pumpAndSettle();
      expect(Switch, findsOneWidget);
      await _Render(Tester, State.Key, 'settings-portrait');
      await Tap(Tester, find.text('返回我的'));
      expect(Switch, findsNothing);
      await Back(Tester);
      expect(
        find.byKey(const PageStorageKey('workbench-directory')),
        findsOneWidget,
      );
    });

    testWidgets('个人页早期 Android 已禁用通知，锁屏不可用和小窗大字仍可操作', (Tester) async {
      addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
      Auth.Available = Granted = false;
      Api = 31;
      for (final Window in const [
        Size(320, 640),
        Size(840, 460),
        Size(1152, 720),
      ]) {
        Tester.platformDispatcher.textScaleFactorTestValue = 1;
        Enable();
        await Pump(Tester, Window: Window);
        if (Window.width < 600) {
          await Tap(Tester, BottomTab('我的'));
          await Tap(Tester, find.text('设置'));
        } else {
          await Tap(Tester, SideTab(2));
        }
        for (final Scale in [1.0, 1.3, 1.6]) {
          Tester.platformDispatcher.textScaleFactorTestValue = Scale;
          await Tester.pumpAndSettle();
          expect(Tester.takeException(), isNull, reason: '$Window $Scale');
          await Tap(Tester, find.text('离开后验证身份'));
          expect(RequestCount, 0);
          expect(find.textContaining('请先在系统中设置'), findsOneWidget);
          await Tap(Tester, find.text('会话与任务通知'));
          expect(Calls.last.method, 'openNotificationSettings');
          expect(Calls.where((C) => C.method == 'requestPermission'), isEmpty);
          expect(IsOn(Tester, 'activity-notifications'), isFalse);
        }
      }
    });

    testWidgets('默认正常，设置开关立即切换、保留选中和其他偏好，重启可还原及关闭', (Tester) async {
      Store['preferences'] = jsonEncode({
        'haptics': false,
        'terminal': {'fontSize': 17},
      });
      final State = await Pump(Tester);
      final Listener = Tester.state(
        find.byType(NearbyDevices, skipOffstage: false),
      );
      expect(Split, findsNothing);
      await Tap(Tester, find.byKey(ValueKey('switch-$Second')));
      await Tap(Tester, BottomTab('我的'));
      expect(Tester.widget<ColorOsSwitch>(Switch).Value, isFalse);
      expect(find.text('任务中心', skipOffstage: false), findsNothing);
      expect(find.text('扫码配对').hitTestable(), findsOneWidget);
      await _Render(Tester, State.Key, 'settings-normal');
      await Tap(Tester, Switch);
      expect(Tester.widget<ColorOsSwitch>(Switch).Value, isTrue);
      expect(Split, findsOneWidget);
      expect(find.byType(LiquidGlassTabBar), findsNothing);
      expect(jsonDecode(Store['preferences']!), {
        'haptics': false,
        'tabletMode': true,
        'terminal': {'fontSize': 17},
      });
      expect(
        Tester.state(find.byType(NearbyDevices, skipOffstage: false)),
        same(Listener),
      );
      await _Render(Tester, State.Key, 'settings-tablet');
      await Tap(Tester, find.text('我的设备'));
      expect(Cover(Second), findsOneWidget);
      expect(Store['recent'], isNull);
      await Pump(Tester);
      expect(Split, findsOneWidget);
      await Tap(Tester, SideTab(2));
      await Tap(Tester, find.text('平板模式'));
      expect(Tester.widget<ColorOsSwitch>(Switch).Value, isFalse);
      await Tap(Tester, BottomTab('我的设备'));
      expect(find.text('切换设备'), findsOneWidget);
      await Pump(Tester);
      expect(Split, findsNothing);
      expect(jsonDecode(Store['preferences']!)['tabletMode'], isFalse);
    });

    testWidgets('手机设置独立路由、写入失败回滚与重新开启', (Tester) async {
      final State = await Pump(Tester, Window: _Phone);
      await Tap(Tester, BottomTab('我的'));
      await Tap(Tester, find.text('设置'));
      FailSave = true;
      await Tap(Tester, Switch);
      expect(Tester.widget<ColorOsSwitch>(Switch).Value, isFalse);
      expect(
        jsonDecode(Store['preferences']!).containsKey('tabletMode'),
        isFalse,
      );
      expect(find.textContaining('未能保存首页模式'), findsOneWidget);
      await Tester.pump(const Duration(seconds: 3));
      await Tester.pumpAndSettle();
      FailSave = false;
      await Tap(Tester, Switch);
      await _Render(Tester, State.Key, 'settings-phone');
      await Tester.binding.handlePopRoute();
      await Tester.pumpAndSettle();
      await Tap(Tester, BottomTab('我的设备'));
      expect(
        find.byKey(const PageStorageKey('workbench-directory')),
        findsOneWidget,
      );
      expect(find.text('切换设备'), findsNothing);
      expect(find.byTooltip('进入公司电脑桌面'), findsOneWidget);
      State.Directory.Capabilities[Second] = 0;
      await Tap(Tester, find.byTooltip('进入公司电脑桌面'));
      expect(find.textContaining('当前主机未提供桌面'), findsOneWidget);
      await Tap(Tester, find.text('公司电脑'));
      expect(
        Tester.widget<DeviceDetailPage>(
          find.byType(DeviceDetailPage),
        ).Peer.Fingerprint,
        Second,
      );
      expect(Store['recent'], isNull);
    });

    for (final Dark in [false, true]) {
      testWidgets('横竖屏、窄屏与明暗壁纸，旋转后仍是同一台电脑 $Dark', (Tester) async {
        Enable();
        final Recent = RecentConnections()
          ..Connected(Second, '桌面', DateTime.now());
        Store['recent'] = Recent.Encode();
        final State = await Pump(Tester, Prefetched: true, Dark: Dark);
        final ThemeName = Dark ? 'dark' : 'light';
        expect(Cover(Second), findsOneWidget);
        expect(
          Tester.widget<DeviceWallpaper>(
            find.descendant(
              of: Cover(Second),
              matching: find.byType(DeviceWallpaper),
            ),
          ).Bytes,
          same(State.Directory.Thumbnails[Second]),
        );
        await _Render(Tester, State.Key, 'workbench-connected-$ThemeName');
        final Discovery = Tester.state(
          find.byType(NearbyDevices, skipOffstage: false),
        );
        await Tap(Tester, PeerRow(First));
        expect(
          Tester.widget<DeviceWallpaper>(
            find.descendant(
              of: Cover(First),
              matching: find.byType(DeviceWallpaper),
            ),
          ).Bytes,
          isNull,
        );
        expect(find.text('首次连接'), findsOneWidget);
        expect(find.text('文件').hitTestable(), findsOneWidget);
        expect(find.text('局域网直连').hitTestable(), findsOneWidget);
        await _Render(Tester, State.Key, 'workbench-$ThemeName');
        for (final (Window, Label) in [
          (_Portrait, 'portrait'),
          (_Phone, 'phone'),
          (_Tablet, 'landscape'),
        ]) {
          Tester.view.physicalSize = Window;
          await Tester.pumpAndSettle();
          expect(
            Tester.state(find.byType(NearbyDevices, skipOffstage: false)),
            same(Discovery),
          );
          expect(
            Cover(First),
            Window == _Phone ? findsNothing : findsOneWidget,
          );
          expect(
            find.byType(LiquidGlassTabBar),
            Window == _Tablet ? findsNothing : findsOneWidget,
          );
          if (Window != _Tablet)
            await _Render(Tester, State.Key, 'workbench-$Label-$ThemeName');
          if (Window == _Portrait) {
            await Tap(Tester, find.byTooltip('更多设备信息'));
            expect(
              Tester.widget<DeviceDetailPage>(
                find.byType(DeviceDetailPage),
              ).Peer.Fingerprint,
              First,
            );
            await Tester.binding.handlePopRoute();
            await Tester.pumpAndSettle();
          }
        }
        expect(Store['recent'], Recent.Encode());
        expect(jsonDecode(Store['preferences']!)['tabletMode'], isTrue);
      });
    }

    testWidgets('侧栏搜索、离线与授权异常、我的和协助页返回设备及工具目标', (Tester) async {
      Enable();
      final State = await Pump(Tester);
      final Directory = State.Directory;
      await Tap(Tester, SideTab(1));
      expect(find.text('开始远控'), findsOneWidget);
      await Tap(Tester, PeerRow(Second));
      expect(Cover(Second), findsOneWidget);
      Directory.SetOnline(Second, false);
      await Tester.pumpAndSettle();
      expect(Panel(Second), findsOneWidget);
      expect(find.text('设备暂时离线'), findsOneWidget);
      await _Render(Tester, State.Key, 'workbench-offline');
      expect(find.text('进入桌面'), findsNothing);
      Directory.Status[Second] = '未授权';
      Directory.StatusRevision.value++;
      await Tester.pumpAndSettle();
      expect(find.text('重新配对'), findsOneWidget);
      expect(find.text('文件'), findsNothing);
      await Tap(Tester, find.byTooltip('更多设备信息'));
      expect(
        Tester.widget<DeviceDetailPage>(
          find.byType(DeviceDetailPage),
        ).Peer.Fingerprint,
        Second,
      );
      await Tester.binding.handlePopRoute();
      await Tester.pumpAndSettle();
      await Tester.enterText(find.byType(TextField).first, '192.0.2.13');
      await Tester.pumpAndSettle();
      expect(PeerRow(First), findsNothing);
      final Third = _Peers[2].Fingerprint;
      await Tap(Tester, PeerRow(Third));
      await Tap(Tester, find.byTooltip('清空搜索'));
      expect(Cover(Third), findsOneWidget);
      await Tap(Tester, find.text('终端'));
      expect(
        Tester.widget<TerminalsPage>(
          find.byType(TerminalsPage),
        ).Peer.Fingerprint,
        Third,
      );
      await Tester.binding.handlePopRoute();
      await Tester.pumpAndSettle();
      expect(Cover(Third), findsOneWidget);
      expect(Store['recent'], isNull);
    });

    testWidgets('长侧栏滚动选机、按住时断线及清空筛选', (Tester) async {
      Enable();
      final Devices = [
        for (var I = 1; I <= 60; I++)
          PairedDevice(
            '电脑 $I',
            '192.0.2.$I',
            45861,
            I.toRadixString(16).padLeft(64, '0'),
          ),
      ];
      final State = await Pump(Tester, Devices: Devices, Online: 60);
      final List = find.byKey(const PageStorageKey('workbench-devices'));
      final Scroll = Tester.state<ScrollableState>(
        find.descendant(of: List, matching: find.byType(Scrollable)).first,
      ).position;
      final Last = Devices.last.Fingerprint;
      expect(PeerRow(Last), findsNothing);
      for (var I = 0; I < 3; I++) {
        Scroll.jumpTo(Scroll.maxScrollExtent);
        await Tester.pumpAndSettle();
      }
      await Tap(Tester, PeerRow(Last));
      expect(Cover(Last), findsOneWidget);
      expect(Scroll.pixels, greaterThan(0));
      State.Directory.Capabilities[Last] = 0;
      final TapDown = await Tester.startGesture(Tester.getCenter(Cover(Last)));
      State.Directory.SetOnline(Last, false);
      await Tester.pump();
      await TapDown.up();
      await Tester.pumpAndSettle();
      expect(find.text('设备暂时离线'), findsOneWidget);
      expect(find.textContaining('当前主机未提供'), findsNothing);
      await Tester.enterText(find.byType(TextField).first, '无此主机');
      await Tester.pumpAndSettle();
      expect(find.text('没有匹配的设备'), findsOneWidget);
      await Tester.binding.handlePopRoute();
      await Tester.pumpAndSettle();
      expect(Panel(Last), findsOneWidget);
      expect(Store['recent'], isNull);
    });

    testWidgets('空目录、分屏、大字和键盘下可以使用设置与搜索', (Tester) async {
      Enable();
      addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
      final Welcome = await Pump(Tester, Count: 0);
      expect(find.text('扫码配对'), findsOneWidget);
      expect(find.text('添加电脑'), findsOneWidget);
      await _Render(Tester, Welcome.Key, 'workbench-welcome');
      for (final Count in [0, 5]) {
        await Pump(Tester, Count: Count);
        for (final Window in const [
          Size(320, 640),
          Size(844, 390),
          Size(600, 800),
          Size(840, 460),
          Size(1024, 600),
        ]) {
          Tester.view.physicalSize = Window;
          for (final Scale in [1.0, 1.3, 1.5]) {
            Tester.platformDispatcher.textScaleFactorTestValue = Scale;
            await Tester.pumpAndSettle();
            if (Count > 0) {
              Tester.view.viewInsets = FakeViewPadding(
                bottom: Window.height * .45,
              );
              await Tester.pumpAndSettle();
              Tester.view.resetViewInsets();
              await Tester.pumpAndSettle();
            }
            expect(
              Tester.takeException(),
              isNull,
              reason: '$Count $Window $Scale',
            );
          }
        }
        Tester.platformDispatcher.textScaleFactorTestValue = 1;
      }
    });
  });

  test('成功历史按指纹保留，支持旧版、损坏记录、移除及非桌面工具', () {
    final History = RecentConnections()..Restore('{');
    expect(History.Peer, isNull);
    History.Restore(jsonEncode({'peer': First, 'task': '桌面'}));
    expect(History.HasDesktop(First), isTrue);
    expect(History.LastUse(First), 0);
    History.Connected(Second, '终端', DateTime(2026));
    expect(History.HasDesktop(Second), isFalse);
    for (final Mode in ['桌面', '只看', '副屏']) {
      final New = RecentConnections()..Connected(Second, Mode, DateTime(2026));
      expect(New.HasDesktop(Second), isTrue);
    }
    final Restored = RecentConnections()..Restore(History.Encode());
    expect(Restored.LastUse(Second), DateTime(2026).millisecondsSinceEpoch);
    expect(Restored.HasDesktop(First), isTrue);
    expect(Restored.Retain({Second}), isTrue);
    expect(Restored.HasDesktop(First), isFalse);
    expect(Restored.Peer, Second);
    Restored.Retain({});
    expect(Restored.Encode(), '{}');
  });

  for (final Dark in [false, true]) {
    testWidgets('首次启动和首次桌面使用 Windows 默认壁纸，预取不会提前替换，深色 $Dark', (Tester) async {
      final Name = Dark ? 'dark' : 'light';
      final Asset = 'assets/mobile/windows_$Name.jpg';
      final Empty = await Pump(Tester, Count: 0, Dark: Dark);
      expect(find.text('扫码配对'), findsOneWidget);
      expect(find.text('添加电脑'), findsOneWidget);
      expect(find.image(AssetImage(Asset)), findsOneWidget);
      await _Render(Tester, Empty.Key, 'welcome-$Name');
      final State = await Pump(Tester, Dark: Dark, Prefetched: true);
      expect(find.text('首次连接'), findsOneWidget);
      expect(find.image(AssetImage(Asset)), findsWidgets);
      expect(
        Tester.widgetList<DeviceWallpaper>(
          find.byType(DeviceWallpaper),
        ).every((W) => W.Bytes == null),
        isTrue,
      );
      expect(find.byType(NearbyDevices), findsOneWidget);
      await _Render(Tester, State.Key, 'tablet-$Name');
      for (final (SizeValue, Suffix) in [
        (_Portrait, 'portrait'),
        (_Phone, 'phone'),
      ]) {
        Tester.view.physicalSize = SizeValue;
        await Tester.pumpAndSettle();
        expect(find.text('进入桌面'), findsOneWidget);
        await _Render(Tester, State.Key, '$Suffix-$Name');
      }
      await Tester.tap(find.byTooltip('设备详情'));
      await Tester.pumpAndSettle();
      expect(find.byType(DeviceDetailPage), findsOneWidget);
      expect(find.text('默认壁纸'), findsOneWidget);
      expect(Store['recent'], isNull);
    });
  }

  testWidgets('恢复最近成功设备，手动选择与旋转不写历史，断线时回退，拒绝时不显示缓存', (Tester) async {
    final Recent = RecentConnections()
      ..Connected(
        Second,
        '桌面',
        DateTime.now().subtract(const Duration(minutes: 8)),
      );
    Store['recent'] = Recent.Encode();
    final State = await Pump(Tester, Prefetched: true);
    final Directory = State.Directory;
    expect(find.textContaining('上次连接'), findsOneWidget);
    expect(
      Tester.widgetList<DeviceWallpaper>(
        find.byType(DeviceWallpaper),
      ).first.Bytes,
      same(Directory.Thumbnails[Second]),
    );
    await _Render(Tester, State.Key, 'connected');
    await Tester.tap(find.byKey(ValueKey('switch-$First')));
    await Tester.pumpAndSettle();
    expect(find.text('首次连接'), findsOneWidget);
    expect(find.byKey(ValueKey('switch-$Second')), findsOneWidget);
    Tester.view.physicalSize = _Portrait;
    await Tester.pumpAndSettle();
    expect(find.byKey(ValueKey('switch-$Second')), findsOneWidget);
    expect(Store['recent'], Recent.Encode());
    Directory.SetOnline(First, false);
    await Tester.pumpAndSettle();
    expect(find.textContaining('上次连接'), findsOneWidget);
    Directory.Status[Second] = '未授权';
    Directory.StatusRevision.value++;
    await Tester.pumpAndSettle();
    expect(
      Tester.widgetList<DeviceWallpaper>(
        find.byType(DeviceWallpaper),
      ).every((W) => W.Bytes == null),
      isTrue,
    );
    Directory.SetOnline(_Peers[2].Fingerprint, false);
    await Tester.pumpAndSettle();
    expect(find.text('进入桌面'), findsNothing);
    expect(find.text('未授权'), findsOneWidget);
    expect(find.text('全部设备 5'), findsOneWidget);
    Directory.SetOnline(First, true);
    await Tester.pumpAndSettle();
    expect(find.text('进入桌面'), findsOneWidget);
    expect(Store['recent'], Recent.Encode());
  });

  testWidgets('工具走正式能力检查和终端列表，搜索可切换或返回', (Tester) async {
    final State = await Pump(Tester);
    final Discovery = Tester.state(find.byType(NearbyDevices));
    await Tester.tap(find.byTooltip('搜索设备'));
    await Tester.pumpAndSettle();
    await Tester.enterText(find.byType(TextField).first, '192.0.2.12');
    await Tester.pumpAndSettle();
    expect(find.text('匹配设备 1'), findsOneWidget);
    await Tester.tap(find.text('公司电脑'));
    await Tester.pumpAndSettle();
    expect(find.byKey(ValueKey('switch-$First')), findsOneWidget);
    expect(Tester.state(find.byType(NearbyDevices)), same(Discovery));
    State.Directory.Capabilities[Second] = 2;
    for (final (Key, Mode) in [
      ('进入桌面', '桌面'),
      ('仅观看', '只看'),
      ('无线副屏', '副屏'),
      ('文件', '文件'),
    ]) {
      await Tester.tap(find.text(Key));
      await Tester.pumpAndSettle();
      expect(find.textContaining('当前主机未提供$Mode'), findsOneWidget);
      await Tester.tap(find.text('知道了'));
      await Tester.pumpAndSettle();
    }
    await Tester.tap(find.text('全部设备'));
    await Tester.pumpAndSettle();
    await Tester.binding.handlePopRoute();
    await Tester.pumpAndSettle();
    expect(find.text('切换设备'), findsOneWidget);
    await Tester.tap(find.text('终端'));
    await Tester.pumpAndSettle();
    expect(
      Tester.widget<TerminalsPage>(find.byType(TerminalsPage)).Peer.Fingerprint,
      Second,
    );
    expect(Store['recent'], isNull);
  });

  testWidgets('平板离线详情可返回，移除当前电脑只清理其历史及封面', (Tester) async {
    final History = RecentConnections()
      ..Connected(First, '桌面', DateTime(2025))
      ..Connected(Second, '只看', DateTime(2026));
    Store['recent'] = History.Encode();
    final State = await Pump(Tester, Prefetched: true);
    await Tester.tap(find.text('剪辑室'));
    await Tester.pumpAndSettle();
    expect(
      Tester.widget<DeviceDetailPage>(find.byType(DeviceDetailPage)).Online,
      isFalse,
    );
    await Tester.binding.handlePopRoute();
    await Tester.pumpAndSettle();
    expect(find.byType(DeviceDetailPage), findsNothing);
    expect(Store['recent'], History.Encode());
    await Tester.tap(find.text('公司电脑'));
    await Tester.pumpAndSettle();
    await Tester.tap(find.byTooltip('更多操作'));
    await Tester.pumpAndSettle();
    expect(find.text('局域网唤醒 (WoL)'), findsOneWidget);
    await Tester.tap(find.text('移除此设备'));
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('移除'));
    await Tester.pumpAndSettle();
    expect(find.byType(DeviceDetailPage), findsNothing);
    expect(find.text('公司电脑'), findsNothing);
    expect(Store['recent'], isNot(contains(Second)));
    expect(Store['recent'], contains(First));
    expect(State.Directory.Thumbnails.containsKey(Second), isFalse);
    expect(State.Directory.Thumbnails.containsKey(First), isTrue);
    expect(find.textContaining('上次连接'), findsOneWidget);
  });

  testWidgets('长列表可滚至末尾，选择后回到新目标，同名机器可区分且保留发现监听', (Tester) async {
    final Devices = [
      for (var I = 0; I < 60; I++)
        PairedDevice(
          I == 0 || I == 59 ? '同名设备' : '设备 $I',
          '192.0.2.${I + 1}',
          45861,
          I.toRadixString(16).padLeft(64, '0'),
        ),
    ];
    final State = await Pump(
      Tester,
      Window: _Phone,
      Devices: Devices,
      Online: 60,
    );
    // 监听可以移出可见范围，但不能因滚动、旋转或目标切换而重启。
    final Listener = find.byType(NearbyDevices, skipOffstage: false);
    final Discovery = Tester.state(Listener);
    expect(find.textContaining('192.0.2.1'), findsOneWidget);
    final Last = find.byKey(ValueKey('switch-${Devices.last.Fingerprint}'));
    expect(Last, findsNothing);
    final Scroll = Tester.widget<CustomScrollView>(
      find.byKey(const PageStorageKey('resume-narrow')),
    ).controller!;
    for (var I = 0; I < 4; I++) {
      Scroll.jumpTo(Scroll.position.maxScrollExtent);
      await Tester.pumpAndSettle();
    }
    expect(Last.hitTestable(), findsOneWidget);
    expect(Tester.state(Listener), same(Discovery));
    await Tester.tap(Last);
    await Tester.pumpAndSettle();
    expect(Scroll.offset, 0);
    expect(find.textContaining('192.0.2.60'), findsOneWidget);
    expect(find.text('进入桌面').hitTestable(), findsOneWidget);
    expect(Tester.state(Listener), same(Discovery));
    Tester.view.physicalSize = _Tablet;
    await Tester.pumpAndSettle();
    expect(Tester.state(Listener), same(Discovery));
    expect(find.textContaining('192.0.2.60'), findsOneWidget);
    expect(
      find.byKey(ValueKey('switch-${Devices[51].Fingerprint}')),
      findsNothing,
    );
    State.Directory.SetOnline(Devices.last.Fingerprint, false);
    await Tester.pumpAndSettle();
    expect(find.textContaining('192.0.2.1'), findsOneWidget);
    expect(Store['recent'], isNull);
  });

  testWidgets('按下连接后目标突然离线不会误连下一台', (Tester) async {
    final State = await Pump(Tester);
    State.Directory.Capabilities[Second] = 0;
    for (final Name in ['进入桌面', '终端', '文件', '仅观看', '无线副屏']) {
      final Pointer = await Tester.startGesture(
        Tester.getCenter(find.text(Name)),
      );
      State.Directory.SetOnline(First, false);
      await Tester.pump();
      await Pointer.up();
      await Tester.pumpAndSettle();
      expect(find.textContaining('当前主机未提供'), findsNothing, reason: Name);
      State.Directory.SetOnline(First, true);
      await Tester.pumpAndSettle();
    }
    expect(Store['recent'], isNull);
  });

  testWidgets('小屏长名和验证错误在大字与软键盘下仍可搜索', (Tester) async {
    addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
    Tester.platformDispatcher.textScaleFactorTestValue = 1.5;
    final State = await Pump(
      Tester,
      Window: const Size(320, 640),
      Devices: [
        PairedDevice('测试设备' * 8, '192.0.2.11', 45861, First),
        _Peers[1],
      ],
    );
    State.Directory.Status[Second] = '未确认能力，请核对接收端版本';
    State.Directory.StatusRevision.value++;
    await Tester.pumpAndSettle();
    await Tester.tap(find.byTooltip('搜索设备'));
    await Tester.pumpAndSettle();
    Tester.view.viewInsets = const FakeViewPadding(bottom: 260);
    await Tester.enterText(find.byType(TextField).first, '公司电脑');
    await Tester.pumpAndSettle();
    expect(find.text('匹配设备 1'), findsOneWidget);
    expect(Tester.takeException(), isNull);
    Tester.view.resetViewInsets();
    await Tester.pumpAndSettle();
    await Tester.tap(find.byTooltip('返回最近连接'));
    await Tester.pumpAndSettle();
    expect(find.text('进入桌面'), findsOneWidget);
  });

  testWidgets('单机、小窗、横屏、分屏及放大文字可滚动', (Tester) async {
    addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
    for (final Count in [0, 1, 5]) {
      final State = await Pump(Tester, Count: Count);
      if (Count == 1) await _Render(Tester, State.Key, 'single');
      for (final SizeValue in const [
        Size(320, 640),
        Size(844, 390),
        Size(840, 460),
        Size(600, 800),
        Size(1024, 1366),
      ]) {
        for (final Scale in [1.0, 1.5]) {
          Tester.view.physicalSize = SizeValue;
          Tester.platformDispatcher.textScaleFactorTestValue = Scale;
          await Tester.pumpAndSettle();
          expect(
            Tester.takeException(),
            isNull,
            reason: '$SizeValue $Scale $Count',
          );
        }
      }
      Tester.platformDispatcher.textScaleFactorTestValue = 1;
    }
  });
}
