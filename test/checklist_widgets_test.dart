import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/features/workspace/gamepad_panel.dart';

void main() {
  testWidgets('GamepadDiagnosticsCard shows driver status and deadzone slider', (
    Tester,
  ) async {
    double? Changed;
    await Tester.pumpWidget(
      MaterialApp(
        home: Scaffold(
          body: GamepadDiagnosticsCard(
            DriverPresent: true,
            ConnectedMask: 0x05,
            InitialDeadzonePercent: 5.0,
            OnDeadzoneChanged: (V) => Changed = V,
          ),
        ),
      ),
    );
    expect(find.text('虚拟 Xbox 手柄 (ViGEmBus)'), findsOneWidget);
    expect(find.text('已就绪'), findsOneWidget);
    expect(find.text('槽位 1 · 已连接'), findsOneWidget);
    expect(find.text('槽位 2 · 空闲'), findsOneWidget);
    expect(find.text('槽位 3 · 已连接'), findsOneWidget);
    expect(find.byType(Slider), findsOneWidget);
    await Tester.drag(find.byType(Slider), const Offset(80, 0));
    await Tester.pump();
    expect(Changed, isNotNull);
  });

  test('WorkspaceSnapshot parses checklist runtime fields with safe defaults', () {
    final Snap = WorkspaceSnapshot({
      'machine': 'TEST-PC',
      'devices': <Object?>[],
      'interfaces': <Object?>[],
      'interface': '',
      'accepting': false,
      'pairingCode': '',
      'pairingSeconds': 0,
      'active': false,
      'hosting': false,
      'session': '',
      'status': '',
      'hub': <Object?, Object?>{},
      'muteHostAudio': true,
      'hostAudioIsolation': 'active_virtual_endpoint',
      'gamepadDeadzone': 2400,
      'portableAutoStart': true,
      'canTogglePortableAutoStart': true,
      'file': {'queuedCount': 4, 'stage': 'sending'},
    });
    expect(Snap.MuteHostAudio, isTrue);
    expect(Snap.HostAudioIsolation, 'active_virtual_endpoint');
    expect(Snap.GamepadDeadzone, 2400);
    expect(Snap.PortableAutoStart, isTrue);
    expect(Snap.CanTogglePortableAutoStart, isTrue);
    expect(Snap.File.QueuedCount, 4);
  });
}
