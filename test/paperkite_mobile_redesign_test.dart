import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/home/mobile_home.dart';
import 'package:paperkite_workspace/mobile/settings/settings_page.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_icons.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();

  final MemoryStore = <String, String>{};
  const StoreChannel = MethodChannel('lanremote/mobile_store');
  const NotifChannel = MethodChannel('lanremote/notifications');

  setUp(() {
    MemoryStore.clear();
    MemoryStore['identity'] = jsonEncode({
      'certificate': 'fixture',
      'key': 'fixture',
    });
    MemoryStore['devices'] = jsonEncode([
      PairedDevice('StudioPC', '192.168.3.10', 45861, 'a' * 64).ToJson(),
      PairedDevice('BuildBox', '192.168.3.11', 45861, 'b' * 64).ToJson(),
      PairedDevice('MediaBox', '192.168.3.12', 45861, 'c' * 64).ToJson(),
    ]);
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(StoreChannel, (Call) async {
          final Key = (Call.arguments as Map?)?['key'] as String?;
          if (Call.method == 'read') return Key == null ? null : MemoryStore[Key];
          if (Call.method == 'write' && Key != null) {
            MemoryStore[Key] = (Call.arguments as Map)['value'] as String;
            return null;
          }
          return null;
        });
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(NotifChannel, (Call) async {
          if (Call.method == 'hasPermission') return true;
          if (Call.method == 'readCapabilities') return <String, Object?>{};
          return null;
        });
    MobileThemeMode.value = ThemeMode.system;
  });

  tearDown(() {
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(StoreChannel, null);
    TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger
        .setMockMethodCallHandler(NotifChannel, null);
    MobileThemeMode.value = ThemeMode.system;
  });

  testWidgets('PaperKiteBrandMark and ColorOS 17 sea-stone card defaults', (
    Tester,
  ) async {
    await Tester.pumpWidget(
      MaterialApp(
        theme: BuildColorOsTheme(Brightness.light),
        home: const Scaffold(
          body: Row(
            children: [
              PaperKiteBrandMark(SizeValue: 26),
              PaperKiteEnterArrow(),
              LuminousGlassCard(Child: Text('SeaStone22')),
            ],
          ),
        ),
      ),
    );
    await Tester.pumpAndSettle();
    expect(find.byType(PaperKiteBrandMark), findsOneWidget);
    expect(find.byType(PaperKiteEnterArrow), findsOneWidget);
    expect(Tester.widget<LuminousGlassCard>(find.byType(LuminousGlassCard)).Radius, 22);
    expect(Tester.takeException(), isNull);
  });

  testWidgets(
    'Devices directory avoids duplicating devices and hides offline hero bloat',
    (Tester) async {
      Tester.view.devicePixelRatio = 1;
      addTearDown(Tester.view.reset);

      for (final SizeValue in const [Size(720, 1152), Size(1152, 720)]) {
        Tester.view.physicalSize = SizeValue;
        await Tester.pumpWidget(
          MaterialApp(
            theme: BuildColorOsTheme(Brightness.light),
            home: MobileHome(
              LockedOnLeave: false,
              ToggleLock: () async => null,
            ),
          ),
        );
        await Tester.pumpAndSettle();
        expect(find.byType(PaperKiteBrandMark), findsWidgets);
        expect(find.byType(LuminousActionOrb), findsOneWidget);
        // All 3 devices appear once inside the compact directory without an offline hero card.
        expect(find.text('StudioPC'), findsOneWidget);
        expect(find.text('BuildBox'), findsOneWidget);
        expect(find.text('MediaBox'), findsOneWidget);
        expect(find.text('全部设备 3'), findsOneWidget);
        expect(find.text('终端'), findsNothing);
        // Filter chips switch cleanly between 在线 / 离线 / 全部.
        await Tester.tap(find.text('在线 0'));
        await Tester.pumpAndSettle();
        expect(find.text('当前没有在线设备'), findsOneWidget);
        await Tester.tap(find.text('全部'));
        await Tester.pumpAndSettle();
        expect(find.text('全部设备 3'), findsOneWidget);
        expect(Tester.takeException(), isNull);
        await Tester.pumpWidget(const SizedBox.shrink());
        await Tester.pump();
      }
    },
  );

  testWidgets('Assistance tab switches cleanly between help directions', (
    Tester,
  ) async {
    Tester.view.devicePixelRatio = 1;
    Tester.view.physicalSize = const Size(720, 1152);
    addTearDown(Tester.view.reset);

    await Tester.pumpWidget(
      MaterialApp(
        theme: BuildColorOsTheme(Brightness.dark),
        home: MobileHome(LockedOnLeave: false, ToggleLock: () async => null),
      ),
    );
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('远程协助').last);
    await Tester.pumpAndSettle();
    expect(find.text('连接伙伴电脑'), findsOneWidget);
    expect(find.text('扫码配对'), findsOneWidget);

    await Tester.tap(find.text('请别人协助'));
    await Tester.pumpAndSettle();
    expect(find.text('邀请对方协助本机'), findsOneWidget);
    expect(find.text('配置自建中继'), findsOneWidget);

    await Tester.tap(find.text('协助别人'));
    await Tester.pumpAndSettle();
    expect(find.text('连接伙伴电脑'), findsOneWidget);
    expect(Tester.takeException(), isNull);
  });

  testWidgets('Settings segmented control updates MobileThemeMode with pure text rows', (
    Tester,
  ) async {
    await Tester.pumpWidget(
      MaterialApp(
        theme: BuildColorOsTheme(Brightness.light),
        home: MobileSettingsPage(
          OnOpenPhoneHost: () {},
          LockedOnLeave: false,
          OnToggleLock: () async => null,
          HapticsEnabled: true,
          OnToggleHaptics: (_) {},
          NotificationsEnabled: false,
          OnToggleNotifications: () async {},
        ),
      ),
    );
    await Tester.pumpAndSettle();
    final PageBar = Tester.widget<AppBar>(find.byType(AppBar));
    expect(PageBar.centerTitle, isFalse);

    await Tester.tap(find.text('深色'));
    await Tester.pumpAndSettle();
    expect(MobileThemeMode.value, ThemeMode.dark);

    await Tester.tap(find.text('浅色'));
    await Tester.pumpAndSettle();
    expect(MobileThemeMode.value, ThemeMode.light);

    await Tester.tap(find.text('跟随系统'));
    await Tester.pumpAndSettle();
    expect(MobileThemeMode.value, ThemeMode.system);
    expect(Tester.takeException(), isNull);
  });
}
