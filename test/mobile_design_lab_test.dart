import 'dart:convert';
import 'dart:io';
import 'dart:ui' as ui;

import 'package:flutter/rendering.dart';
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/design_lab/main.dart';
import 'package:paperkite_workspace/mobile/home/mobile_home.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';

const _Export = bool.fromEnvironment('PAPERKITE_DESIGN_PREVIEWS');
const _Output = String.fromEnvironment(
  'PAPERKITE_PREVIEW_DIR',
  defaultValue: 'dist/mobile/design-review',
);
const _Family = 'Preview Sans';
const _Sizes = {
  'tablet': Size(1152, 720),
  'portrait': Size(720, 1152),
  'phone': Size(390, 844),
};

Future<void> _LoadFonts() async {
  final Fonts = '${Platform.environment['SystemRoot']}/Fonts';
  final Cjk = File('$Fonts/NotoSansSC-VF.ttf');
  final Text = FontLoader(_Family);
  for (final Source
      in Cjk.existsSync()
          ? [Cjk]
          : [File('$Fonts/msyh.ttc'), File('$Fonts/msyhbd.ttc')]) {
    Text.addFont(Source.readAsBytes().then(ByteData.sublistView));
  }
  await Text.load();
  for (final (Family, Asset) in const [
    ('Cascadia Code', 'assets/fonts/cascadia/CascadiaCode.ttf'),
    ('WorkspaceLucide', 'assets/icons/Workspace.ttf'),
    ('MaterialIcons', 'fonts/MaterialIcons-Regular.otf'),
  ]) {
    await (FontLoader(Family)..addFont(rootBundle.load(Asset))).load();
  }
}

Future<void> _Save(WidgetTester Tester, GlobalKey Key, String Name) async {
  await Tester.runAsync(
    () => precacheImage(
      const AssetImage('assets/desktop/workspace-cover.webp'),
      Key.currentContext!,
    ),
  );
  await Tester.pumpAndSettle();
  await Tester.runAsync(() async {
    final Boundary =
        Key.currentContext!.findRenderObject()! as RenderRepaintBoundary;
    final Image = await Boundary.toImage(
      pixelRatio: Boundary.size.width < 600 ? 2.5 : 1.5,
    );
    try {
      final Data = await Image.toByteData(format: ui.ImageByteFormat.png);
      final Destination = File('$_Output/$Name.png');
      await Destination.parent.create(recursive: true);
      await Destination.writeAsBytes(Data!.buffer.asUint8List());
    } finally {
      Image.dispose();
    }
  });
}

Future<void> _Pump(
  WidgetTester Tester,
  Concept Value,
  Size Bounds, {
  Scenario Data = Scenario.Mixed,
  bool Night = false,
  bool Controls = false,
  String? SaveAs,
}) async {
  final Key = GlobalKey();
  Tester.view.physicalSize = Bounds;
  await Tester.pumpWidget(
    RepaintBoundary(
      key: Key,
      child: DesignLab(
        Initial: Value,
        Data: Data,
        Night: Night,
        ShowControls: Controls,
        PreviewFont: _Export ? _Family : null,
      ),
    ),
  );
  await Tester.pumpAndSettle();
  if (SaveAs != null && _Export) await _Save(Tester, Key, SaveAs);
  expect(
    Tester.takeException(),
    isNull,
    reason: '${Value.Title} $Bounds ${Data.Title}',
  );
}

void _Prepare(WidgetTester Tester) {
  Tester.view.devicePixelRatio = 1;
  addTearDown(Tester.view.reset);
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  if (_Export) setUpAll(_LoadFonts);

  for (final Value in Concept.values) {
    testWidgets('${Value.Code} · 手机和平板横竖屏、明暗外观', (Tester) async {
      _Prepare(Tester);
      for (final Night in [false, true]) {
        for (final Entry in _Sizes.entries) {
          await _Pump(
            Tester,
            Value,
            Entry.value,
            Night: Night,
            SaveAs: '${Value.Code}-${Entry.key}-${Night ? 'dark' : 'light'}',
          );
          expect(find.text('书房工作站'), findsWidgets);
        }
      }
    });

    testWidgets('${Value.Code} · 分屏、横屏手机、放大文字与样例状态', (Tester) async {
      _Prepare(Tester);
      addTearDown(Tester.platformDispatcher.clearTextScaleFactorTestValue);
      for (final SizeValue in const [
        Size(320, 640),
        Size(844, 390),
        Size(600, 800),
        Size(840, 460),
        Size(1366, 1024),
      ]) {
        for (final Scale in [1.0, 1.5]) {
          Tester.platformDispatcher.textScaleFactorTestValue = Scale;
          await _Pump(Tester, Value, SizeValue, Controls: true);
        }
      }
      Tester.platformDispatcher.textScaleFactorTestValue = 1;
      for (final Data in Scenario.values.skip(1)) {
        await _Pump(
          Tester,
          Value,
          _Sizes['tablet']!,
          Data: Data,
          SaveAs: '${Value.Code}-${Data.name}',
        );
        if (Data == Scenario.Offline ||
            Data == Scenario.Empty ||
            Data == Scenario.Checking) {
          expect(find.text('进入桌面'), findsNothing);
          expect(find.byKey(const ValueKey('cover-书房工作站')), findsNothing);
        }
        if (Data == Scenario.Checking) {
          expect(find.text('离线'), findsNothing);
          expect(find.textContaining('检测中'), findsWidgets);
        }
        if (Data == Scenario.Plain) expect(find.text('书房工作站'), findsWidgets);
      }
    });
  }

  testWidgets('在三个方案间切换，同一设备可选择、进入、退出并按网络筛选', (Tester) async {
    _Prepare(Tester);
    await _Pump(Tester, Concept.Workbench, _Sizes['tablet']!, Controls: true);
    Future<void> Tap(String KeyValue) async {
      await Tester.tap(find.byKey(ValueKey(KeyValue)));
      await Tester.pumpAndSettle();
    }

    await Tap('row-公司电脑');
    await Tap('cover-公司电脑');
    expect(find.text('公司电脑 · 桌面预览'), findsOneWidget);
    await Tester.tap(find.byTooltip('退出预览'));
    await Tester.pumpAndSettle();
    await Tap('version-B');
    await Tap('filter-异地');
    expect(find.text('书房工作站'), findsNothing);
    await Tap('row-公司电脑');
    expect(find.text('无线副屏'), findsOneWidget);
    await Tester.binding.handlePopRoute();
    await Tester.pumpAndSettle();
    await Tap('version-C');
    expect(find.text('上次连接  ·  今天 09:24'), findsOneWidget);
    await Tap('row-书房工作站');
    expect(find.text('上次连接  ·  8 分钟前'), findsOneWidget);
    Tester.view.physicalSize = _Sizes['portrait']!;
    await Tester.pumpAndSettle();
    expect(find.text('上次连接  ·  8 分钟前'), findsOneWidget);
  });

  testWidgets('平板切到远程协助后仍可从目录选机，搜索支持地址和无结果状态', (Tester) async {
    _Prepare(Tester);
    await _Pump(Tester, Concept.Workbench, _Sizes['tablet']!);
    await Tester.tap(find.text('远程协助'));
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('请别人协助'));
    await Tester.pumpAndSettle();
    expect(find.text('邀请对方协助本机'), findsOneWidget);
    await Tester.tap(find.byKey(const ValueKey('row-公司电脑')));
    await Tester.pumpAndSettle();
    expect(find.byKey(const ValueKey('cover-公司电脑')), findsOneWidget);
    await Tester.tap(find.byTooltip('搜索设备'));
    await Tester.pumpAndSettle();
    await Tester.enterText(find.byType(TextField), 'example.invalid');
    await Tester.pumpAndSettle();
    expect(find.text('没有匹配的设备'), findsOneWidget);
    await Tester.enterText(find.byType(TextField), '192.0.2.13');
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('客厅主机').hitTestable());
    await Tester.pumpAndSettle();
    expect(find.byKey(const ValueKey('cover-客厅主机')), findsOneWidget);
  });

  testWidgets('手机从空态载入示例，进入工具面板并切换主题', (Tester) async {
    _Prepare(Tester);
    await _Pump(
      Tester,
      Concept.Workbench,
      _Sizes['phone']!,
      Data: Scenario.Empty,
      Controls: true,
    );
    await Tester.tap(find.text('添加设备'));
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('载入示例设备'));
    await Tester.pumpAndSettle();
    await Tester.tap(find.byKey(const ValueKey('row-书房工作站')));
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('文件'));
    await Tester.pumpAndSettle();
    expect(find.text('书房工作站 · 文件'), findsOneWidget);
    await Tester.tap(find.text('知道了'));
    await Tester.pumpAndSettle();
    await Tester.binding.handlePopRoute();
    await Tester.pumpAndSettle();
    await Tester.tap(find.byTooltip('切换明暗'));
    await Tester.pumpAndSettle();
    expect(
      Theme.of(Tester.element(find.text('书房工作站'))).brightness,
      Brightness.dark,
    );
  });

  if (_Export)
    testWidgets('用隔离存储记录当前移动端布局', (Tester) async {
      _Prepare(Tester);
      final Messenger =
          TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
      const Store = MethodChannel('lanremote/mobile_store');
      final Memory = {
        'identity': jsonEncode({'certificate': 'fixture', 'key': 'fixture'}),
        'devices': jsonEncode([
          for (final (I, Name) in [
            '书房工作站',
            '公司电脑',
            '客厅主机',
            '旅途笔记本',
            '剪辑室',
          ].indexed)
            PairedDevice(
              Name,
              '192.0.2.${11 + I}',
              45861,
              '${I + 1}' * 64,
            ).ToJson(),
        ]),
      };
      Messenger.setMockMethodCallHandler(
        Store,
        (Call) async => Call.method == 'read'
            ? Memory[(Call.arguments as Map)['key']]
            : null,
      );
      addTearDown(() => Messenger.setMockMethodCallHandler(Store, null));
      final ThemeValue = BuildColorOsTheme(Brightness.light);
      for (final Entry in _Sizes.entries) {
        final Key = GlobalKey();
        Tester.view.physicalSize = Entry.value;
        await Tester.pumpWidget(
          RepaintBoundary(
            key: Key,
            child: MaterialApp(
              debugShowCheckedModeBanner: false,
              theme: ThemeValue.copyWith(
                textTheme: ThemeValue.textTheme.apply(fontFamily: _Family),
              ),
              home: MobileHome(
                LockedOnLeave: false,
                ToggleLock: () async => null,
              ),
            ),
          ),
        );
        await Tester.pumpAndSettle();
        await _Save(Tester, Key, 'current-${Entry.key}');
        if (Entry.key == 'tablet') {
          await Tester.tap(find.text('书房工作站'));
          await Tester.pumpAndSettle();
          await _Save(Tester, Key, 'current-drawer');
        }
        await Tester.pumpWidget(const SizedBox.shrink());
      }
    });
}
