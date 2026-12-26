import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/motion/detail_drawer.dart';
import 'package:paperkite_workspace/mobile/motion/pane_transition.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_icons.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';
import 'package:paperkite_workspace/mobile/motion/tab_bar.dart'
    show LiquidGlassTabSlot;
import 'package:material_ui/material_ui.dart';

class _LifecycleProbe extends StatefulWidget {
  const _LifecycleProbe({
    required this.OnInit,
    required this.OnDispose,
    required this.Child,
  });

  final VoidCallback OnInit;
  final VoidCallback OnDispose;
  final Widget Child;

  @override
  State<_LifecycleProbe> createState() => _LifecycleProbeState();
}

class _LifecycleProbeState extends State<_LifecycleProbe> {
  @override
  void initState() {
    super.initState();
    widget.OnInit();
  }

  @override
  void dispose() {
    widget.OnDispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) => widget.Child;
}

void main() {
  testWidgets('文字草稿在二级路由的遮罩开始、返回和关闭动画时只挂载一次', (Tester) async {
    final NavigatorKey = GlobalKey<NavigatorState>();
    var Starts = 0, Stops = 0;
    await Tester.pumpWidget(
      MaterialApp(navigatorKey: NavigatorKey, home: const SizedBox.shrink()),
    );
    final Stack = NavigatorKey.currentState!;
    Stack.push(
      ColorOsPageRoute<void>(
        (_) => _LifecycleProbe(
          OnInit: () => Starts++,
          OnDispose: () => Stops++,
          Child: const Scaffold(body: TextField()),
        ),
      ),
    );
    await Tester.pumpAndSettle();
    await Tester.enterText(find.byType(TextField), '待保存的地址');
    Stack.push(ColorOsPageRoute<void>((_) => const Scaffold(body: Text('详情'))));
    await Tester.pump();
    await Tester.pump(const Duration(milliseconds: 160));
    expect(Starts, 1);
    expect(Stops, 0);
    await Tester.pumpAndSettle();
    Stack.pop();
    await Tester.pumpAndSettle();
    expect(find.text('待保存的地址'), findsOneWidget);
    expect(Starts, 1);
    expect(Stops, 0);
    Stack.pop();
    await Tester.pumpAndSettle();
    expect(Stops, 1);
  });

  testWidgets('内容切换按时间推进，中途反选不保留旧点击区域，系统减少动画时立即完成', (Tester) async {
    const Marker = ValueKey('active-panel');
    final Hits = <int>[];
    var Builds = 0;
    Widget Surface(int Index, {bool Reduce = false, bool Active = true}) =>
        MaterialApp(
          home: MediaQuery(
            data: MediaQueryData(disableAnimations: Reduce),
            child: TickerMode(
              enabled: Active,
              child: Center(
                child: PaneTransition(
                  Selection: Index,
                  Travel: const Offset(0, 12),
                  Child: Builder(
                    builder: (_) {
                      Builds++;
                      return GestureDetector(
                        key: Marker,
                        onTap: () => Hits.add(Index),
                        child: SizedBox(
                          width: 200,
                          height: 64,
                          child: Text('项目 $Index'),
                        ),
                      );
                    },
                  ),
                ),
              ),
            ),
          ),
        );
    double Y() => Tester.getCenter(find.byKey(Marker)).dy;
    await Tester.pumpWidget(Surface(0));
    final Rest = Y();
    for (final Hz in [60, 90, 120, 144]) {
      await Tester.pumpWidget(Surface(1));
      final Count = Builds;
      final Start = Y();
      expect(Start, closeTo(Rest + 12, .1));
      for (var I = 0; I < 5; I++) {
        await Tester.pump(Duration(microseconds: (1000000 / Hz).round()));
      }
      expect(Y(), inExclusiveRange(Rest, Start));
      expect(Builds, Count);
      await Tester.pumpWidget(Surface(0));
      expect(find.text('项目 1', skipOffstage: false), findsNothing);
      await Tester.tap(find.byKey(Marker));
      await Tester.pump(const Duration(milliseconds: 215));
      expect(Y(), Rest);
    }
    expect(Hits, [0, 0, 0, 0]);
    await Tester.pumpWidget(Surface(2, Reduce: true));
    expect(Y(), Rest);
    await Tester.pumpWidget(Surface(3, Active: false));
    await Tester.pumpWidget(Surface(3));
    expect(Y(), Rest);
    expect(Tester.takeException(), isNull);
  });

  testWidgets('抽屉首开渐进、轻拖回弹和取消，关闭时不点穿也不重建主页', (Tester) async {
    const Detail = ValueKey('moving-detail');
    var Open = false, Builds = 0, Presses = 0;
    late StateSetter Update;
    await Tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: StatefulBuilder(
            builder: (_, Change) {
              Update = Change;
              Builds++;
              return Stack(
                fit: StackFit.expand,
                children: [
                  GestureDetector(
                    behavior: HitTestBehavior.opaque,
                    onTap: () => Presses++,
                  ),
                  TabletDetailDrawer(
                    Width: 300,
                    OnClose: () => Change(() => Open = false),
                    Content: Open
                        ? const SizedBox.expand(
                            key: Detail,
                            child: ColoredBox(color: Colors.blue),
                          )
                        : null,
                  ),
                ],
              );
            },
          ),
        ),
      ),
    );
    final Target = find.byKey(Detail);
    double Left() => Tester.getTopLeft(Target).dx;
    Update(() => Open = true);
    await Tester.pump();
    final First = Left();
    await Tester.pump(const Duration(milliseconds: 65));
    final Middle = Left();
    await Tester.pumpAndSettle();
    final Rest = Left();
    expect(Middle, inExclusiveRange(Rest, First));
    final Count = Builds;
    for (final Cancel in [true, false]) {
      final Drag = await Tester.startGesture(Tester.getCenter(Target));
      await Drag.moveBy(const Offset(25, 0));
      await Tester.pump(const Duration(milliseconds: 24));
      await Drag.moveBy(const Offset(38, 0));
      await Tester.pump(const Duration(milliseconds: 20));
      expect(Left(), greaterThan(Rest + 25));
      await Tester.pump(const Duration(milliseconds: 200));
      if (Cancel) {
        await Drag.cancel();
      } else {
        await Drag.up();
      }
      await Tester.pumpAndSettle();
      expect(Left(), Rest);
      expect(Builds, Count);
    }
    await Tester.drag(Target, const Offset(155, 0));
    await Tester.pump();
    expect(Open, isFalse);
    expect(Target, findsOneWidget);
    await Tester.tapAt(const Offset(35, 35));
    await Tester.pumpAndSettle();
    expect(Presses, 0);
    expect(Target, findsNothing);
    await Tester.tapAt(const Offset(35, 35));
    expect(Presses, 1);
  });

  testWidgets('手机与平板的导航拖动被取消时保留原页，选中项精确停在目标槽', (Tester) async {
    const Items = [
      (Glyph: ColorOsGlyph.Devices, Label: '设备'),
      (Glyph: ColorOsGlyph.Assist, Label: '协助'),
      (Glyph: ColorOsGlyph.Settings, Label: '设置'),
    ];
    for (final Vertical in [false, true]) {
      for (final Reduced in [false, true]) {
        var Page = 0;
        final Calls = <int>[];
        await Tester.pumpWidget(
          MaterialApp(
            home: MediaQuery(
              data: MediaQueryData(
                size: const Size(800, 600),
                disableAnimations: Reduced,
              ),
              child: StatefulBuilder(
                builder: (_, Update) {
                  void Select(int I) => Update(() {
                    Page = I;
                    Calls.add(I);
                  });
                  return Center(
                    child: Vertical
                        ? ColorOsTabletRail(
                            Items: Items,
                            SelectedIndex: Page,
                            OnSelected: Select,
                          )
                        : LiquidGlassTabBar(
                            Items: Items,
                            SelectedIndex: Page,
                            OnSelected: Select,
                          ),
                  );
                },
              ),
            ),
          ),
        );
        final Slots = find.byType(LiquidGlassTabSlot);
        for (final Target in [2, 1, 0]) {
          await Tester.tap(Slots.at(Target));
          await Tester.pumpAndSettle();
          final A = Tester.getCenter(Slots.at(Target));
          final B = Tester.getCenter(Slots.at(Target == 0 ? 2 : 0));
          final Drag = await Tester.startGesture(A);
          await Drag.moveTo(Offset.lerp(A, B, 0.6)!);
          await Drag.moveTo(B);
          await Tester.pump(const Duration(milliseconds: 16));
          await Drag.cancel();
          await Tester.pumpAndSettle();
          expect(Page, Target);
          expect(
            Tester.widget<LiquidGlassTabSlot>(Slots.at(Target)).ActiveFraction,
            1,
          );
        }
        expect(Calls, [2, 1, 0]);
        await Tester.pumpWidget(const SizedBox.shrink());
      }
    }
  });

  testWidgets('press feedback starts before the scroll arena resolves', (
    Tester,
  ) async {
    const Surface = ValueKey('press');
    const Child = SizedBox(width: 140, height: 90);
    double Scale() => Tester.widget<Transform>(
      find.descendant(
        of: find.byKey(Surface),
        matching: find.byType(Transform),
      ),
    ).transform.storage.first;
    for (final Reduce in [false, true]) {
      for (final Frame in [false, true]) {
        for (final End in ['tap', 'cancel', 'scroll']) {
          var Calls = 0;
          await Tester.pumpWidget(
            MaterialApp(
              home: MediaQuery(
                data: MediaQueryData(disableAnimations: Reduce),
                child: ListView(
                  children: [
                    Frame
                        ? TactilePressFrame(
                            key: Surface,
                            Child: GestureDetector(
                              behavior: HitTestBehavior.opaque,
                              onTap: () => Calls++,
                              child: Child,
                            ),
                          )
                        : SpringPressable(
                            key: Surface,
                            OnTap: () => Calls++,
                            Child: Child,
                          ),
                    const SizedBox(height: 1600),
                  ],
                ),
              ),
            ),
          );
          final Pointer = await Tester.startGesture(
            Tester.getCenter(find.byKey(Surface)),
          );
          await Tester.pump();
          await Tester.pump(const Duration(milliseconds: 16));
          expect(Scale(), lessThan(1));
          expect(Calls, 0);
          if (End == 'scroll') await Pointer.moveBy(const Offset(64, 0));
          if (End == 'cancel') {
            await Pointer.cancel();
          } else {
            await Pointer.up();
          }
          await Tester.pumpAndSettle();
          expect(Scale(), 1);
          expect(Calls, End == 'tap' ? 1 : 0);
          await Tester.pumpWidget(const SizedBox.shrink());
        }
      }
    }
  });

  testWidgets(
    'TactilePressFrame preserves inner GestureDetector and InkWell across real-duration touch',
    (Tester) async {
      var TopTapped = 0;
      var BottomTapped = 0;
      var InitCount = 0;
      var DisposeCount = 0;

      await Tester.pumpWidget(
        MaterialApp(
          home: Scaffold(
            body: Center(
              child: SizedBox(
                width: 300,
                child: TactilePressFrame(
                  Child: _LifecycleProbe(
                    OnInit: () => InitCount++,
                    OnDispose: () => DisposeCount++,
                    Child: Material(
                      child: Column(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          GestureDetector(
                            behavior: HitTestBehavior.opaque,
                            onTap: () => TopTapped++,
                            child: const SizedBox(
                              height: 120,
                              child: Center(child: Text('壁纸区')),
                            ),
                          ),
                          InkWell(
                            onTap: () => BottomTapped++,
                            child: const SizedBox(
                              height: 64,
                              child: Center(child: Text('详情区')),
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                ),
              ),
            ),
          ),
        ),
      );

      // 模拟真实手指按住 100ms（跨 6 帧动画）再松手
      final TopGesture = await Tester.startGesture(
        Tester.getCenter(find.text('壁纸区')),
      );
      for (var I = 0; I < 6; ++I) {
        await Tester.pump(const Duration(milliseconds: 16));
      }
      await TopGesture.up();
      await Tester.pumpAndSettle();

      final BottomGesture = await Tester.startGesture(
        Tester.getCenter(find.text('详情区')),
      );
      for (var I = 0; I < 6; ++I) {
        await Tester.pump(const Duration(milliseconds: 16));
      }
      await BottomGesture.up();
      await Tester.pumpAndSettle();

      expect(TopTapped, 1);
      expect(BottomTapped, 1);
      expect(InitCount, 1);
      expect(DisposeCount, 0);
    },
  );

  testWidgets(
    'SpringPressable never remounts child during press and fires OnTap after 100ms hold',
    (Tester) async {
      var Tapped = 0;
      var InitCount = 0;
      var DisposeCount = 0;

      await Tester.pumpWidget(
        MaterialApp(
          home: Scaffold(
            body: Center(
              child: SpringPressable(
                OnTap: () => Tapped++,
                Child: _LifecycleProbe(
                  OnInit: () => InitCount++,
                  OnDispose: () => DisposeCount++,
                  Child: const Padding(
                    padding: EdgeInsets.all(16),
                    child: Text('添加设备'),
                  ),
                ),
              ),
            ),
          ),
        ),
      );

      final Gesture = await Tester.startGesture(
        Tester.getCenter(find.text('添加设备')),
      );
      for (var I = 0; I < 6; ++I) {
        await Tester.pump(const Duration(milliseconds: 16));
      }
      await Gesture.up();
      await Tester.pumpAndSettle();

      expect(Tapped, 1);
      expect(InitCount, 1);
      expect(DisposeCount, 0);
    },
  );

  test('ColorOsSquircleShape builds valid continuous paths without NaN', () {
    for (final SizeValue in const [
      Size.zero,
      Size(20, 20),
      Size(44, 24),
      Size(320, 180),
      Size(100, 300),
    ]) {
      for (final RadiusValue in const [0.0, 12.0, 24.0, 72.0, 999.0]) {
        for (final TopOnly in const [false, true]) {
          final PathValue = BuildSquirclePath(
            Offset.zero & SizeValue,
            RadiusValue,
            Weight: 2.5,
            TopOnly: TopOnly,
          );
          final Bounds = PathValue.getBounds();
          expect(Bounds.left.isFinite, isTrue);
          expect(Bounds.top.isFinite, isTrue);
          expect(Bounds.right.isFinite, isTrue);
          expect(Bounds.bottom.isFinite, isTrue);
          if (!SizeValue.isEmpty) {
            expect(Bounds.width, closeTo(SizeValue.width, 0.5));
            expect(Bounds.height, closeTo(SizeValue.height, 0.5));
          }
        }
      }
    }
  });

  test(
    'BuildColorOsTheme matches COUI 17 palette and removes Cascadia Code',
    () {
      final Light = BuildColorOsTheme(Brightness.light);
      final Dark = BuildColorOsTheme(Brightness.dark);
      expect(Light.colorScheme.primary, const Color(0xFF0080FF));
      expect(Dark.colorScheme.primary, const Color(0xFF1A8CFF));
      expect(Light.scaffoldBackgroundColor, const Color(0xFFF0F1F2));
      expect(Dark.scaffoldBackgroundColor, const Color(0xFF000000));
      expect(Light.colorScheme.onPrimary, Colors.white);
      expect(Dark.colorScheme.onPrimary, Colors.white);
      expect(Light.textTheme.bodyMedium?.fontFamily, isNot('Cascadia Code'));
      expect(Dark.textTheme.bodyMedium?.fontFamily, isNot('Cascadia Code'));
    },
  );

  testWidgets('ColorOsSwitch toggles by tap and horizontal drag', (
    Tester,
  ) async {
    var State = false;
    final Changes = <bool>[];
    await Tester.pumpWidget(
      MaterialApp(
        theme: BuildColorOsTheme(Brightness.light),
        home: Scaffold(
          body: Center(
            child: StatefulBuilder(
              builder: (_, Update) => ColorOsSwitch(
                Value: State,
                AutoHaptic: false,
                OnChanged: (Next) {
                  Changes.add(Next);
                  Update(() => State = Next);
                },
              ),
            ),
          ),
        ),
      ),
    );
    await Tester.tap(find.byType(ColorOsSwitch));
    await Tester.pumpAndSettle();
    expect(State, isTrue);
    expect(Changes, [true]);

    await Tester.drag(find.byType(ColorOsSwitch), const Offset(-28, 0));
    await Tester.pumpAndSettle();
    expect(State, isFalse);
    expect(Changes, [true, false]);
  });

  testWidgets('ColorOsSegmentedPill switches by tap and drag', (Tester) async {
    var Selected = 0;
    await Tester.pumpWidget(
      MaterialApp(
        theme: BuildColorOsTheme(Brightness.dark),
        home: Scaffold(
          body: Center(
            child: SizedBox(
              width: 300,
              child: StatefulBuilder(
                builder: (_, Update) => ColorOsSegmentedPill(
                  Labels: const ['跟随系统', '浅色', '深色'],
                  SelectedIndex: Selected,
                  OnChanged: (Index) => Update(() => Selected = Index),
                ),
              ),
            ),
          ),
        ),
      ),
    );
    await Tester.tap(find.text('深色'));
    await Tester.pumpAndSettle();
    expect(Selected, 2);

    await Tester.drag(find.byType(ColorOsSegmentedPill), const Offset(-100, 0));
    await Tester.pumpAndSettle();
    expect(Selected, lessThan(2));
  });
}
