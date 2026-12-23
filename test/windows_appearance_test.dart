import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart'
    show RenderRepaintBoundary, debugDisableShadows;
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/widgets/winui3/winui3_controls.dart';
import 'package:paperkite_workspace/main.dart';

import 'workspace_fixture.dart';

// 显式请求时导出组件实绘图。使用样例设备，不连接后台服务或读取用户配置。
const _Preview = bool.fromEnvironment('PAPERKITE_PREVIEWS');
const _Appearance = MethodChannel('lanremote/appearance');
const _PreviewDirectory = String.fromEnvironment(
  'PAPERKITE_PREVIEW_DIR',
  defaultValue: 'dist/windows/PaperKite-System/preview',
);
const _SettingsAccents = {'accentLight': 0xff0067c0, 'accentDark': 0xff4cc2ff};

Future<void> _Material(
  WidgetTester Tester,
  bool Enabled, {
  Map<String, int> Palette = _SettingsAccents,
}) async {
  await Tester.binding.defaultBinaryMessenger.handlePlatformMessage(
    _Appearance.name,
    _Appearance.codec.encodeMethodCall(
      MethodCall('systemChanged', {'transparency': Enabled, ...Palette}),
    ),
    null,
  );
  await Tester.pumpAndSettle();
}

/// 对 Flutter 输出直接取样：Mica 生效时验证 alpha，关闭或失焦时验证不透底的中性色。
Future<void> _CheckSurface(
  WidgetTester Tester,
  GlobalKey Key,
  ThemeMode Mode,
  bool Glass,
) async {
  final Card = Tester.getRect(
    find.ancestor(of: find.text('界面主题'), matching: find.byType(WinUiSurface)),
  );
  final Active = Tester.getRect(find.byKey(const ValueKey(2)).hitTestable());
  final Dark = Mode == ThemeMode.dark;
  final Image = await Tester.runAsync(
    () => (Key.currentContext!.findRenderObject()! as RenderRepaintBoundary)
        .toImage(),
  );
  try {
    final Data = await Tester.runAsync(
      () => Image!.toByteData(format: ui.ImageByteFormat.rawRgba),
    );
    int Pixel(Offset P) =>
        Data!.getUint32(4 * (P.dy.floor() * Image!.width + P.dx.floor()));
    final Base = Glass ? 0 : (Dark ? 0x202020ff : 0xf3f3f3ff);
    for (final Point in const [Offset(340, 15), Offset(8, 400)]) {
      expect(
        Pixel(Point),
        Base,
        reason: 'window base $Point, $Mode, glass=$Glass',
      );
    }
    final Pane = Tester.getRect(
      find.byKey(const ValueKey('workspace-content')),
    );
    final Content = Pixel(Pane.bottomRight - const Offset(43, 34));
    final LeftEdge = Pixel(Pane.centerLeft);
    final TopEdge = Pixel(Pane.topCenter);
    expect(LeftEdge, isNot(Content));
    expect(TopEdge, isNot(Content));
    final Fill = Pixel(Card.topLeft + const Offset(9, 22));
    if (Glass) {
      expect(Content & 255, Dark ? 5 : 128, reason: 'neutral pane alpha');
      expect(Fill & 255, closeTo(Dark ? 14 : 230, 1), reason: 'card over pane');
    } else {
      expect(Content, Dark ? 0x242424ff : 0xfafafaff);
      expect(Fill, Dark ? 0x2b2b2bff : 0xffffffff, reason: 'solid card');
      final Selection = Pixel(Active.centerRight - const Offset(10, 0));
      expect(Selection >> 24, closeTo(Dark ? 45 : 234, 1));
      expect(Selection & 0xffffff, ((Selection >> 24) * 0x10100) | 255);
    }
  } finally {
    Image?.dispose();
  }
}

Future<void> _LoadFonts() async {
  final Fonts = '${Platform.environment['SystemRoot']}/Fonts';
  final Text = FontLoader('Microsoft YaHei UI');
  for (final Name in ['msyh.ttc', 'msyhbd.ttc']) {
    Text.addFont(File('$Fonts/$Name').readAsBytes().then(ByteData.sublistView));
  }
  await Text.load();
  await (FontLoader(
    WindowsTextFamily,
  )..addFont(rootBundle.load('assets/fonts/cascadia/CascadiaCode.ttf'))).load();
  await (FontLoader(
    'WorkspaceLucide',
  )..addFont(rootBundle.load('assets/icons/Workspace.ttf'))).load();
}

Future<void> _Save(WidgetTester Tester, GlobalKey Key, String Name) async {
  if (!_Preview) return;
  await Tester.pumpAndSettle();
  await Tester.runAsync(() async {
    final Boundary =
        Key.currentContext!.findRenderObject()! as RenderRepaintBoundary;
    final Image = await Boundary.toImage(pixelRatio: 1.5);
    try {
      final Data = await Image.toByteData(format: ui.ImageByteFormat.png);
      final FileValue = File('$_PreviewDirectory/$Name.png');
      await FileValue.parent.create(recursive: true);
      await FileValue.writeAsBytes(Data!.buffer.asUint8List());
    } finally {
      Image.dispose();
    }
  });
}

/// 只在导出预览时回放 runtime_pairing 从回环接收端取回的 JPEG。
Future<void> _WaitForImage(WidgetTester Tester, String Id) async {
  await Tester.pump(const Duration(milliseconds: 200));
  await Tester.pumpAndSettle();
  final Target = find.byKey(ValueKey('remote-wallpaper-$Id'));
  final ImageValue = Tester.widget<Image>(Target);
  final Context = Tester.element(Target);
  await Tester.runAsync(() => precacheImage(ImageValue.image, Context));
  await Tester.pumpAndSettle();
  expect(
    find.descendant(of: Target, matching: find.byType(RawImage)),
    findsOneWidget,
  );
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  if (_Preview) setUpAll(_LoadFonts);
  for (final Mode in [ThemeMode.light, ThemeMode.dark]) {
    testWidgets(
      'PaperKite ${Mode.name} menus follow system transparency and stay operable',
      (Tester) async {
        final Snapshot = SnapshotValue();
        final Peer = (Snapshot['devices'] as List<Map<String, Object?>>).single;
        final Pictures = <String, Uint8List>{};
        if (_Preview) {
          for (final Name in ['a', 'b', 'light']) {
            final FileValue = File('$_PreviewDirectory/fixture-$Name.jpg');
            if (FileValue.existsSync())
              Pictures[Name] = FileValue.readAsBytesSync();
          }
        }
        String Selected = 'a';
        Snapshot['supportsDeviceWallpaper'] = Pictures.length == 3;
        Snapshot['devices'] = [
          {...Peer, 'nearby': true, 'lastConnected': 1797479100},
          {
            ...Peer,
            'name': '公司电脑',
            'id': 'office',
            'address': '100.70.0.12',
            'tailnet': true,
            'nearby': true,
          },
          {
            ...Peer,
            'name': '旅途笔记本',
            'id': 'travel',
            'address': '192.0.2.13',
            'system': 'Linux',
          },
        ];
        Snapshot['account'] = <String, Object?>{};
        Snapshot['assistance'] = <String, Object?>{};
        final Quality = <String, Object?>{
          'mode': 'performance',
          'dataSaver': false,
        };
        Snapshot['quality'] = Quality;
        Snapshot['pairRequestId'] = 0;
        Snapshot['lanListening'] = true;
        Snapshot['supportsFileSessions'] = true;
        Snapshot['supportsConnectionHistory'] = true;
        Snapshot['fileReceiving'] = true;
        Snapshot['reportAllowed'] = false;
        Snapshot['tailnet'] = <String, Object?>{
          'enabled': true,
          'state': 'connected',
          'count': 1,
          'listening': true,
        };
        Snapshot['accepting'] = true;
        Snapshot['canChooseLanCodeDuration'] = false;
        Snapshot['supportsUnattendedAccess'] = true;
        Snapshot['network'] = <String, Object?>{
          'routeMode': 'auto',
          'proxyKind': 'none',
          'proxyHost': '',
          'proxyPort': 0,
          'proxyUser': '',
          'proxyHasPassword': false,
          'portMapping': 'off',
          'mappedAddress': '',
        };
        final Messenger = Tester.binding.defaultBinaryMessenger;
        const Chrome = MethodChannel('lanremote/window_chrome');
        Messenger.setMockMethodCallHandler(
          Workspace.Channel,
          (Call) async => switch (Call.method) {
            'snapshot' => Snapshot,
            'connections' => {
              'rows': [
                {
                  'started': 1798064400,
                  'network': 1,
                  'connected': true,
                  'lan': 128623255,
                  'lanMs': 437000,
                  'rtt': 4,
                  'jitter': 1,
                },
                {
                  'started': 1798040920,
                  'network': 8,
                  'connected': true,
                  'other': 31841143,
                  'otherMs': 1432000,
                  'rtt': 214,
                  'jitter': 42,
                  'stalls': 1,
                  'lost': 4,
                  'recoveries': 1,
                  'events': [
                    {'kind': 1, 'second': 23, 'value': 812},
                  ],
                },
              ],
            },
            'quality' => Quality.addAll(
              (Call.arguments as Map).cast<String, Object?>(),
            ),
            'deviceWallpaper' =>
              Pictures[(Call.arguments as Map)['id'] == 'office'
                  ? 'b'
                  : Selected],
            'deviceHardware' => jsonEncode({
              'os': 'Windows 11 专业版 · 64 位',
              'cpu': 'Intel Core i7-14700 · 20 核 28 线程',
              'gpu': 'NVIDIA GeForce RTX 4070 / Intel UHD Graphics 770',
              'ram': '32 GB',
              'board': 'ASUS PRIME B760M-A',
              'nic': 'Intel Ethernet Controller · 2.5 Gbps',
              'uptime': '2 天 3 小时',
            }),
            _ => null,
          },
        );
        Messenger.setMockMethodCallHandler(
          _Appearance,
          (Call) async => switch (Call.method) {
            'transparency' => true,
            'palette' => _SettingsAccents,
            _ => null,
          },
        );
        Messenger.setMockMethodCallHandler(
          Chrome,
          (Call) async => [true, false, 0, 0],
        );
        Tester.view.devicePixelRatio = _Preview ? 1.5 : 1;
        Tester.view.physicalSize =
            const Size(920, 680) * Tester.view.devicePixelRatio;
        addTearDown(() {
          Tester.view.resetPhysicalSize();
          Tester.view.resetDevicePixelRatio();
          for (final Channel in [Workspace.Channel, _Appearance, Chrome]) {
            Messenger.setMockMethodCallHandler(Channel, null);
          }
        });
        final Key = GlobalKey();
        final Layer = GlobalKey();
        if (_Preview) {
          final PreviousShadows = debugDisableShadows;
          debugDisableShadows = false;
          addTearDown(() => debugDisableShadows = PreviousShadows);
          // 系统默认壁纸只供空白设备首页使用。
          final Wallpaper = Mode == ThemeMode.dark ? 'img19.jpg' : 'img0.jpg';
          final FileValue = File(
            '${Platform.environment['SystemRoot']}\\Web\\Wallpaper\\Windows\\$Wallpaper',
          );
          if (FileValue.existsSync()) {
            await Tester.pumpWidget(const SizedBox.shrink());
            final Root = Tester.element(find.byType(SizedBox));
            await Tester.runAsync(
              () => precacheImage(
                ResizeImage.resizeIfNeeded(
                  (800 * Tester.view.devicePixelRatio).round(),
                  null,
                  FileImage(FileValue),
                ),
                Root,
              ),
            );
          }
        }
        await Tester.pumpWidget(
          RepaintBoundary(
            key: Key,
            child: ColoredBox(
              // 外层仅为无 DWM 的测试环境模拟中性桌面，像素断言只检查内层应用本身。
              color: Mode == ThemeMode.dark
                  ? const Color(0xff202020)
                  : const Color(0xfff3f3f3),
              child: RepaintBoundary(
                key: Layer,
                child: PaperKiteApp(ThemeModeValue: Mode),
              ),
            ),
          ),
        );
        await Tester.pumpAndSettle();
        expect(find.text('PaperKite'), findsOneWidget);
        expect(find.byType(PaperKiteBrandMark), findsOneWidget);
        expect(find.byType(BackdropFilter), findsNothing);
        final Title = Tester.element(find.text('PaperKite'));
        final T = FluentTokens.FromContext(Title);
        final Family = Theme.of(Title).textTheme.bodyMedium!;
        expect(Family.fontFamily, 'Cascadia Code');
        expect(Family.fontFamilyFallback, contains('Microsoft YaHei UI'));
        expect(T.Night, Mode == ThemeMode.dark);
        expect(
          T.Accent,
          Color(Mode == ThemeMode.dark ? 0xff4cc2ff : 0xff0067c0),
        );
        expect(T.IconAccent, T.Accent);
        expect(T.FlyoutFill(false).a, 1);
        expect(T.FlyoutFill(true).a, lessThan(1));
        expect(T.IconAccent, isNot(T.IconInk));
        if (Pictures.length == 3)
          await _WaitForImage(Tester, Peer['id'] as String);
        await _Save(Tester, Key, 'workspace-${Mode.name}');
        if (_Preview) {
          final Devices = Snapshot['devices'];
          final Network = Snapshot['tailnet'];
          Snapshot['devices'] = <Map<String, Object?>>[];
          Snapshot['tailnet'] = <String, Object?>{
            'state': 'off',
            'enabled': false,
            'count': 0,
          };
          Snapshot['accepting'] = false;
          Snapshot['lanListening'] = false;
          await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
          await _Save(Tester, Key, 'start-${Mode.name}');
          await Tester.tap(find.text('添加设备'));
          await _Save(Tester, Key, 'add-${Mode.name}');
          await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
          await Tester.pumpAndSettle();
          await Tester.tap(find.byKey(const ValueKey('start-receive')));
          await _Save(Tester, Key, 'invite-${Mode.name}');
          Snapshot['devices'] = Devices;
          Snapshot['tailnet'] = Network;
          Snapshot['accepting'] = true;
          Snapshot['lanListening'] = true;
          await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
          await Tester.pumpAndSettle();
          await Tester.tap(find.byKey(ValueKey('device-row-${Peer['id']}')));
          await Tester.pumpAndSettle();
        }
        if (_Preview) {
          if (Pictures.length == 3)
            await _WaitForImage(Tester, Peer['id'] as String);
          final Mouse = await Tester.createGesture(
            kind: ui.PointerDeviceKind.mouse,
          );
          final Surface = find.byKey(const ValueKey('device-cover-action'));
          await Mouse.addPointer(location: const Offset(15, 15));
          await Tester.pump();
          await Mouse.moveTo(Tester.getCenter(Surface));
          await Tester.pumpAndSettle();
          expect(
            Tester.widget<AnimatedOpacity>(
              find.descendant(
                of: Surface,
                matching: find.byType(AnimatedOpacity),
              ),
            ).opacity,
            1,
          );
          await _Save(Tester, Key, 'hover-${Mode.name}');
          if (Pictures.length == 3) {
            for (final Name in ['b', 'light', 'a']) {
              Selected = Name;
              await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
              await Tester.pumpAndSettle();
              await _WaitForImage(Tester, Peer['id'] as String);
              final Cover = find.byKey(
                ValueKey('remote-wallpaper-${Peer['id']}'),
              );
              expect(
                (Tester.widget<Image>(Cover).image as MemoryImage).bytes,
                Pictures[Name],
              );
              if (Name != 'a')
                await _Save(Tester, Key, 'changed-$Name-${Mode.name}');
            }
          }
          await Mouse.removePointer();
          await Tester.pumpAndSettle();
        }
        await Tester.tap(find.bySemanticsLabel('无线副屏'));
        await Tester.pumpAndSettle();
        await _Save(Tester, Key, 'wireless-${Mode.name}');
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        await Tester.tap(find.bySemanticsLabel('账号'));
        await Tester.pumpAndSettle();
        expect(find.byType(BackdropFilter), findsNothing);
        for (final Id in ['account-user', 'account-password']) {
          final Field = Tester.widget<TextField>(find.byKey(ValueKey(Id)));
          expect(Field.decoration?.fillColor?.a, 1);
        }
        await _Save(Tester, Key, 'account-${Mode.name}');
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        await Tester.tap(find.byTooltip('管理 书房工作站'));
        await Tester.pumpAndSettle();
        await Tester.tap(find.text('设备详情'));
        await Tester.pumpAndSettle();
        expect(find.text('32 GB'), findsOneWidget);
        expect(find.text('设备详情'), findsOneWidget);
        expect(find.text('主板'), findsOneWidget);
        await _Save(Tester, Key, 'details-${Mode.name}');
        await Tester.tap(find.text('连接信息').hitTestable().last);
        await Tester.pumpAndSettle();
        expect(find.text('128.6 MB'), findsOneWidget);
        expect(find.text('31.8 MB'), findsOneWidget);
        expect(find.textContaining('1 次卡顿'), findsOneWidget);
        await _Save(Tester, Key, 'connections-${Mode.name}');
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        await Tester.tap(find.byTooltip('管理 书房工作站'));
        await Tester.pumpAndSettle();
        final Menu = find.byType(WinUiFlyout);
        expect(
          find.descendant(of: Menu, matching: find.byType(BackdropFilter)),
          findsOneWidget,
        );
        expect(
          find.descendant(of: Menu, matching: find.byType(FluentLineIcon)),
          findsNWidgets(5),
        );
        expect(find.text('手动 IPv4'), findsNothing);
        if (_Preview) {
          final Mouse = await Tester.createGesture(
            kind: ui.PointerDeviceKind.mouse,
          );
          await Mouse.addPointer(location: Tester.getCenter(find.text('编辑备注')));
          await _Save(Tester, Key, 'menu-${Mode.name}');
          await Mouse.removePointer();
        }
        final Command = Tester.element(find.text('编辑备注'));
        await _Material(Tester, false);
        expect(
          Tester.widget<BackdropFilter>(find.byType(BackdropFilter)).enabled,
          isFalse,
        );
        expect(Tester.element(find.text('编辑备注')), same(Command));
        expect(find.text('编辑备注'), findsOneWidget);
        await Tester.tap(find.text('编辑备注'));
        await Tester.pumpAndSettle();
        expect(find.text('设备备注'), findsOneWidget);
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        await Tester.tap(find.byKey(const ValueKey(2)).hitTestable());
        await Tester.pumpAndSettle();
        expect(find.text('跟随系统'), findsOneWidget);
        await _CheckSurface(Tester, Layer, Mode, false);
        await _Save(Tester, Key, 'settings-${Mode.name}');
        final Saver = find.byKey(const ValueKey('desktop-data-saver'));
        expect(Saver.hitTestable(), findsOneWidget);
        await Tester.tap(Saver);
        await Tester.pumpAndSettle();
        expect(Quality['dataSaver'], isTrue);
        expect(Quality['mode'], 'performance');
        await _Save(Tester, Key, 'saver-${Mode.name}');
        await Tester.tap(Saver);
        await Tester.pumpAndSettle();
        expect(Quality['dataSaver'], isFalse);
        await _Material(Tester, true);
        await _CheckSurface(Tester, Layer, Mode, true);
        await Tester.tap(find.bySemanticsLabel('无线副屏'));
        await Tester.pumpAndSettle();
        expect(find.byType(WinUiFlyout), findsOneWidget);
        await _Save(Tester, Key, 'wireless-settings-${Mode.name}');
        final Dispatcher = Tester.binding.platformDispatcher;
        addTearDown(Dispatcher.clearAccessibilityFeaturesTestValue);
        Dispatcher.accessibilityFeaturesTestValue =
            const FakeAccessibilityFeatures(highContrast: true);
        await Tester.pumpAndSettle();
        expect(
          Tester.widget<BackdropFilter>(find.byType(BackdropFilter)).enabled,
          isFalse,
        );
        Dispatcher.clearAccessibilityFeaturesTestValue();
        await Tester.pumpAndSettle();
        expect(
          Tester.widget<BackdropFilter>(find.byType(BackdropFilter)).enabled,
          isTrue,
        );
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        expect(find.byType(WinUiFlyout), findsNothing);
        await Tester.tap(find.text('网络与服务'));
        await Tester.pumpAndSettle();
        expect(find.text('启用异地访问'), findsOneWidget);
        expect(find.text('自建服务'), findsNothing);
        await _Save(Tester, Key, 'tailnet-settings-${Mode.name}');
        if (_Preview) {
          final Connected = Snapshot['tailnet'];
          final Devices = Snapshot['devices'] as List<Map<String, Object?>>;
          final Office = Devices[1];
          Devices[1] = {...Office, 'nearby': false, 'tailnet': false};
          for (final State in ['missing', 'routeConflict']) {
            Snapshot['tailnet'] = <String, Object?>{
              'enabled': true,
              'state': State,
              'count': 0,
              'listening': false,
            };
            await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
            await _Save(Tester, Key, 'tailnet-$State-${Mode.name}');
          }
          Devices[1] = Office;
          Snapshot['tailnet'] = Connected;
          await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
          await Tester.pumpAndSettle();
        }
        await Tester.tap(find.text('高级设置'));
        await Tester.pumpAndSettle();
        expect(find.text('手动 IPv4'), findsOneWidget);
        final Targets = find.byKey(const ValueKey('manual-device-picker'));
        await Tester.ensureVisible(Targets);
        await Tester.pumpAndSettle();
        await _Save(Tester, Key, 'advanced-${Mode.name}');
        await Tester.tap(Targets);
        await Tester.pumpAndSettle();
        await Tester.tap(find.text('书房工作站').hitTestable().last);
        await Tester.pumpAndSettle();
        expect(
          find.byKey(const ValueKey('manual-address-device')),
          findsOneWidget,
        );
        await _Save(Tester, Key, 'ipv4-${Mode.name}');
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        expect(
          find.byKey(const ValueKey('manual-address-device')),
          findsNothing,
        );
        await Tester.ensureVisible(find.text('自建服务'));
        await Tester.tap(find.text('自建服务'));
        await Tester.pumpAndSettle();
        expect(find.text('连接中转服务'), findsOneWidget);
        expect(find.byType(BackdropFilter), findsNothing);
        await _Save(Tester, Key, 'relay-${Mode.name}');
        await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
        await Tester.pumpAndSettle();
        if (_Preview) {
          await Tester.ensureVisible(find.text('网络偏好'));
          await Tester.tap(find.text('网络偏好'));
          await Tester.pumpAndSettle();
          final LocalProxy = find.text('填入本机 Clash / Mihomo');
          await Tester.ensureVisible(LocalProxy);
          await Tester.pumpAndSettle();
          await Tester.tap(LocalProxy);
          await Tester.pumpAndSettle();
          await Tester.ensureVisible(find.text('代理端口'));
          await Tester.pumpAndSettle();
          await _Save(Tester, Key, 'clash-${Mode.name}');
        }
        await Tester.tap(find.byKey(const ValueKey(1)).hitTestable());
        await Tester.pumpAndSettle();
        await _Save(Tester, Key, 'tailnet-receive-${Mode.name}');
        await Tester.tap(find.byKey(const ValueKey('device-row-office')));
        await Tester.pumpAndSettle();
        expect(find.text('Tailscale 组网'), findsOneWidget);
        if (Pictures.length == 3) await _WaitForImage(Tester, 'office');
        await _Save(Tester, Key, 'tailnet-device-${Mode.name}');
        if (_Preview) {
          final Devices = Snapshot['devices'] as List<Map<String, Object?>>;
          final Office = Devices[1];
          Devices[1] = {...Office, 'trusted': false};
          await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
          await Tester.pumpAndSettle();
          await _Save(Tester, Key, 'first-connect-${Mode.name}');
          await Tester.tap(find.byKey(const ValueKey('device-cover-action')));
          await Tester.pumpAndSettle();
          expect(find.text('配对 公司电脑'), findsOneWidget);
          await _Save(Tester, Key, 'tailnet-pair-${Mode.name}');
          await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
          await Tester.pumpAndSettle();
          Devices[1] = Office;
          Snapshot.addAll({
            'active': true,
            'session': '正在远控 · 公司电脑',
            'generation': 1,
            'fileEnabled': true,
            'viewerLink': {
              'id': Office['id'],
              'route': 'Tailscale 直连',
              'fastInput': true,
              'mediaRttMs': 26.1,
              'inputRttMs': 22.4,
              'width': 1920,
              'height': 1080,
              'fps': 60,
            },
          });
          await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
          await Tester.pumpAndSettle();
          expect(find.text('Tailscale 直连'), findsOneWidget);
          await _Save(Tester, Key, 'tailnet-streaming-${Mode.name}');
        }
        await Tester.tap(find.byKey(ValueKey('device-row-${Peer['id']}')));
        await Tester.pumpAndSettle();
        Snapshot.addAll({
          'active': true,
          'session': '正在远控 · 书房工作站',
          'generation': 2,
          'fileEnabled': true,
          'viewerLink': {
            'id': Peer['id'],
            'route': '局域网直连',
            'fastInput': true,
            'mediaRttMs': 1.82,
            'inputRttMs': 0.76,
            'width': 2560,
            'height': 1440,
            'fps': 120,
          },
        });
        await Tester.sendKeyEvent(LogicalKeyboardKey.f5);
        await Tester.pumpAndSettle();
        expect(find.text('快速输入 · UDP'), findsOneWidget);
        expect(find.text('媒体往返 1.82 ms'), findsOneWidget);
        await _Save(Tester, Key, 'streaming-${Mode.name}');
        await Tester.pumpWidget(const SizedBox.shrink());
      },
      variant: TargetPlatformVariant.only(TargetPlatform.windows),
    );
  }

  testWidgets(
    'Windows updates both accent shades in the open device menu without retinting the workspace',
    (Tester) async {
      final Messenger = Tester.binding.defaultBinaryMessenger;
      final Dispatcher = Tester.binding.platformDispatcher;
      final StartPalette = Completer<Map<String, int>>();
      Dispatcher.platformBrightnessTestValue = Brightness.light;
      Messenger.setMockMethodCallHandler(
        Workspace.Channel,
        (Call) async => Call.method == 'snapshot' ? SnapshotValue() : null,
      );
      Messenger.setMockMethodCallHandler(_Appearance, (Call) async {
        if (Call.method == 'palette') return StartPalette.future;
        if (Call.method == 'read') return 'system';
        return null;
      });
      addTearDown(() {
        Dispatcher.clearPlatformBrightnessTestValue();
        Messenger.setMockMethodCallHandler(Workspace.Channel, null);
        Messenger.setMockMethodCallHandler(_Appearance, null);
      });
      await Tester.pumpWidget(const PaperKiteApp());
      await Tester.pumpAndSettle();
      await Tester.tap(find.byTooltip('管理 书房工作站'));
      await Tester.pumpAndSettle();
      await _Material(
        Tester,
        true,
        Palette: {'accentLight': 0xff12643c, 'accentDark': 0xff6be9a2},
      );
      StartPalette.complete(_SettingsAccents);
      await Tester.pumpAndSettle();
      final Entry = find.text('编辑备注');
      FluentTokens Tokens() => FluentTokens.FromContext(Tester.element(Entry));
      expect(Tokens().Accent, const Color(0xff12643c));
      expect(Tokens().MicaBase, const Color(0xfff3f3f3));
      expect(Tester.widget<Text>(Entry).style!.color, Tokens().Ink);
      Dispatcher.platformBrightnessTestValue = Brightness.dark;
      await Tester.pumpAndSettle();
      expect(Tokens().Accent, const Color(0xff6be9a2));
      expect(Tokens().IconAccent, Tokens().Accent);
      expect(Tokens().MicaBase, const Color(0xff202020));
      expect(Tester.widget<Text>(Entry).style!.color, Tokens().Ink);
      await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
      await Tester.pumpAndSettle();
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows keeps recoverable preferences in diagnostics and honours managed access settings',
    (Tester) async {
      final Messenger = Tester.binding.defaultBinaryMessenger;
      var Granted = false;
      final Snapshot = SnapshotValue()
        ..['recoveredPreferences'] = [
          '设备备注和置顶（Windows 错误 13）',
          '会话界面（Windows 错误 13）',
        ]
        ..['supportsUnattendedAccess'] = true
        ..['supportsSecureDesktop'] = true;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        if (Call.method == 'snapshot')
          return {...Snapshot, 'unattendedAccessEnabled': Granted};
        if (Call.method == 'unattendedAccess')
          Granted = Call.arguments['enabled'] == true;
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
      );
      await Tester.pumpWidget(const PaperKiteApp());
      await Tester.pumpAndSettle();
      expect(find.byTooltip('管理 书房工作站'), findsOneWidget);
      await Tester.tap(find.byKey(const ValueKey(2)).hitTestable());
      await Tester.pumpAndSettle();
      await Tester.tap(find.text('本机与诊断').hitTestable());
      await Tester.pumpAndSettle();
      await Tester.tap(find.text('连接诊断').hitTestable());
      await Tester.pumpAndSettle();
      expect(find.textContaining('设备备注和置顶（Windows 错误 13）'), findsOneWidget);
      await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
      await Tester.pumpAndSettle();
      await Tester.tap(find.byKey(const ValueKey(1)).hitTestable());
      await Tester.pumpAndSettle();
      WinUiToggleCard Toggle(String Title) => Tester.widget<WinUiToggleCard>(
        find.widgetWithText(WinUiToggleCard, Title),
      );
      expect(Toggle('允许控制 Windows 安全桌面').OnChanged, isNull);
      Toggle('免确认连接').OnChanged!(true);
      await Tester.pumpAndSettle();
      expect(Granted, isTrue);
      expect(Toggle('允许控制 Windows 安全桌面').OnChanged, isNotNull);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows keeps system appearance available when the device profile fails',
    (Tester) async {
      final Messenger = Tester.binding.defaultBinaryMessenger;
      final Dispatcher = Tester.binding.platformDispatcher;
      final Initial = Completer<bool>();
      final Saved = <String>[];
      const Issue = 'Windows 无法解密当前账户的 PaperKite 本地数据。';
      Dispatcher.platformBrightnessTestValue = Brightness.dark;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        if (Call.method == 'snapshot')
          throw PlatformException(code: 'invalidOperation', message: Issue);
        return null;
      });
      Messenger.setMockMethodCallHandler(_Appearance, (Call) async {
        if (Call.method == 'transparency') return Initial.future;
        if (Call.method == 'write') Saved.add(Call.arguments as String);
        return null;
      });
      addTearDown(() {
        Dispatcher.clearPlatformBrightnessTestValue();
        Messenger.setMockMethodCallHandler(Workspace.Channel, null);
        Messenger.setMockMethodCallHandler(_Appearance, null);
      });
      await Tester.pumpWidget(const PaperKiteApp());
      await Tester.pumpAndSettle();
      await _Material(Tester, false);
      Initial.complete(true);
      await Tester.pumpAndSettle();
      await Tester.tap(find.byKey(const ValueKey(2)).hitTestable());
      await Tester.pumpAndSettle();
      expect(find.text(Issue), findsOneWidget);
      expect(find.text('重试'), findsOneWidget);
      expect(find.text('默认画质'), findsNothing);
      Color? Background() =>
          Tester.widget<Scaffold>(find.byType(Scaffold)).backgroundColor;
      expect(Background(), const Color(0xff202020));
      Dispatcher.platformBrightnessTestValue = Brightness.light;
      await Tester.pumpAndSettle();
      expect(Background(), const Color(0xfff3f3f3));
      await Tester.tap(find.text('深色'));
      await Tester.pumpAndSettle();
      expect(Background(), const Color(0xff202020));
      expect(Saved, ['dark']);
      expect(find.text(Issue), findsOneWidget);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );
}
