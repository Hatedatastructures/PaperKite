import 'dart:async';

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/foundation.dart'
    show TargetPlatform, debugDefaultTargetPlatformOverride;
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/core/workspace_controller.dart';
import 'package:paperkite_workspace/desktop/features/devices/device_details_dialog.dart';
import 'package:paperkite_workspace/desktop/features/devices/windows_rdp.dart';
import 'package:paperkite_workspace/desktop/widgets/winui3/winui3_controls.dart'
    show BuildFluentTheme;

import 'workspace_fixture.dart';

final String DeviceId = 'a' * 64;

Map<String, Object?> DeviceData({
  bool Trusted = true,
  bool Nearby = true,
  bool Tailnet = false,
  bool PhoneHost = false,
  String System = 'Windows 11',
  String Address = '192.168.1.42',
}) => {
  'id': DeviceId,
  'name': '书房工作站',
  'system': System,
  'address': Address,
  'trusted': Trusted,
  'nearby': Nearby,
  'tailnet': Tailnet,
  'hub': false,
  'account': false,
  'accountOnline': false,
  'trustedLanDirect': false,
  'phoneHost': PhoneHost,
  'lanShare': false,
  'phoneReady': false,
  'pinned': false,
  'direct': false,
  'lastConnected': 0,
};

Map<String, Object?> Live(List<Map<String, Object?>> Devices) => {
  ...SnapshotValue(),
  'devices': Devices,
  'generation': 0,
  'phase': 'disconnected',
  'errorCode': 'ok',
  'virtualAvailable': true,
  'supportsConnectionHistory': true,
};

Future<WorkspaceController> PumpDetails(
  WidgetTester Tester,
  Map<String, Object?> StateValue,
) async {
  final Model = WorkspaceController(const Workspace())
    ..View = WorkspaceSnapshot(StateValue);
  final Device = Model.View!.Devices.first;
  await Tester.pumpWidget(
    fluent.FluentTheme(
      data: BuildFluentTheme(Brightness.light),
      child: MaterialApp(
        home: Scaffold(
          body: DeviceDetailsDialog(Model: Model, Device: Device),
        ),
      ),
    ),
  );
  await Tester.pumpAndSettle();
  return Model;
}

void main() {
  test(
    'Windows RDP entry requires a paired, currently visible Windows device',
    () {
      expect(WindowsRdpHost(RemoteDevice(DeviceData())), '192.168.1.42');
      expect(
        WindowsRdpHost(RemoteDevice(DeviceData(Tailnet: true))),
        '192.168.1.42',
      );
      expect(
        WindowsRdpHost(RemoteDevice(DeviceData(Address: '100.64.0.8'))),
        '100.64.0.8',
      );
      expect(WindowsRdpHost(RemoteDevice(DeviceData(Trusted: false))), isNull);
      expect(WindowsRdpHost(RemoteDevice(DeviceData(Nearby: false))), isNull);
      expect(WindowsRdpHost(RemoteDevice(DeviceData(PhoneHost: true))), isNull);
      expect(
        WindowsRdpHost(RemoteDevice(DeviceData(System: 'Android'))),
        isNull,
      );
      for (final Address in [
        '',
        '8.8.8.8',
        '127.0.0.1',
        '192.168.1.042',
        '192.168.1.256',
        '192.168.1.42:3389',
        'http://192.168.1.42',
      ]) {
        expect(
          WindowsRdpHost(RemoteDevice(DeviceData(Address: Address))),
          isNull,
          reason: Address,
        );
      }
    },
  );

  test(
    'Windows RDP entry is only offered by the Windows main controller view',
    () {
      final View = WorkspaceSnapshot(Live([DeviceData()]));
      debugDefaultTargetPlatformOverride = TargetPlatform.windows;
      try {
        expect(WindowsRdpAvailable(View, RemoteDevice(DeviceData())), isTrue);
        expect(
          WindowsRdpAvailable(
            WorkspaceSnapshot({
              ...Live([DeviceData()]),
              'supportsConnectionHistory': false,
            }),
            RemoteDevice(DeviceData()),
          ),
          isFalse,
        );
        debugDefaultTargetPlatformOverride = TargetPlatform.android;
        expect(WindowsRdpAvailable(View, RemoteDevice(DeviceData())), isFalse);
      } finally {
        debugDefaultTargetPlatformOverride = null;
      }
    },
  );

  testWidgets(
    'device details offers Windows RDP only after explicit confirmation',
    (Tester) async {
      final Calls = <MethodCall>[];
      final Messenger = Tester.binding.defaultBinaryMessenger;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        if (Call.method == 'snapshot') return Live([DeviceData()]);
        Calls.add(Call);
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
      );

      final Model = await PumpDetails(Tester, Live([DeviceData()]));
      expect(find.text('用 Windows 远程桌面连接'), findsOneWidget);
      expect(find.byKey(const ValueKey('windows-rdp-entry')), findsOneWidget);

      await Tester.tap(find.byKey(const ValueKey('windows-rdp-entry')));
      await Tester.pumpAndSettle();
      expect(find.byKey(const ValueKey('windows-rdp-confirm')), findsOneWidget);
      expect(
        Tester.widget<Text>(
          find.byKey(const ValueKey('windows-rdp-host')),
        ).data,
        contains('192.168.1.42'),
      );
      expect(find.textContaining('连接后，对方电脑的屏幕可能会锁定。'), findsOneWidget);
      expect(find.textContaining('系统账户'), findsOneWidget);
      expect(find.textContaining('已开启'), findsOneWidget);
      expect(find.textContaining('远程桌面'), findsWidgets);
      expect(find.textContaining('家庭版不能接收'), findsOneWidget);
      expect(find.textContaining('纸鸢流量统计'), findsOneWidget);
      expect(find.textContaining('纸鸢不保存凭据'), findsOneWidget);
      expect(
        Calls.where((Call) => Call.method == 'windowsRdp'),
        isEmpty,
        reason: '只打开确认框时不能发出启动命令',
      );

      await Tester.tap(find.text('取消'));
      await Tester.pumpAndSettle();
      expect(find.byKey(const ValueKey('windows-rdp-confirm')), findsNothing);
      expect(Calls.where((Call) => Call.method == 'windowsRdp'), isEmpty);

      await Tester.tap(find.byKey(const ValueKey('windows-rdp-entry')));
      await Tester.pumpAndSettle();
      await Tester.tap(find.text('继续连接'));
      await Tester.pumpAndSettle();
      expect(
        Calls.where(
          (Call) => Call.method == 'windowsRdp',
        ).map((Call) => Call.arguments).toList(),
        [
          {'id': DeviceId, 'address': '192.168.1.42', 'confirmed': true},
        ],
      );
      expect(Calls.where((Call) => Call.method == 'connect'), isEmpty);

      await Tester.pumpWidget(const SizedBox.shrink());
      await Tester.pump();
      Model.dispose();
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'address change and closing details cancel the pending RDP action',
    (Tester) async {
      final Calls = <String>[];
      final Pending = Completer<void>();
      final Messenger = Tester.binding.defaultBinaryMessenger;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        Calls.add(Call.method);
        if (Call.method == 'windowsRdp') await Pending.future;
        if (Call.method == 'cancelDeviceHardware') Pending.complete();
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
      );
      final Model = await PumpDetails(Tester, Live([DeviceData()]));
      final Entry = find.byKey(const ValueKey('windows-rdp-entry'));
      await Tester.tap(Entry);
      await Tester.pumpAndSettle();
      Model.View = WorkspaceSnapshot(
        Live([DeviceData(Address: '192.168.1.99')]),
      );
      Model.notifyListeners();
      await Tester.tap(find.text('继续连接'));
      await Tester.pumpAndSettle();
      expect(Calls, isNot(contains('windowsRdp')));
      expect(find.textContaining('设备地址已变化'), findsOneWidget);
      await Tester.tap(Entry);
      await Tester.pumpAndSettle();
      await Tester.tap(find.text('继续连接'));
      await Tester.pumpAndSettle();
      expect(find.text('正在核实设备地址…'), findsOneWidget);
      await Tester.pumpWidget(const SizedBox.shrink());
      await Tester.pump();
      expect(Calls, containsAllInOrder(['windowsRdp', 'cancelDeviceHardware']));
      expect(Pending.isCompleted, isTrue);
      Model.dispose();
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets('Windows RDP entry stays hidden for an ineligible device', (
    Tester,
  ) async {
    final Messenger = Tester.binding.defaultBinaryMessenger;
    Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
      if (Call.method == 'snapshot') return Live([DeviceData(Trusted: false)]);
      return null;
    });
    addTearDown(
      () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
    );

    final Model = await PumpDetails(Tester, Live([DeviceData(Trusted: false)]));
    expect(find.text('用 Windows 远程桌面连接'), findsNothing);
    expect(find.byKey(const ValueKey('windows-rdp-entry')), findsNothing);

    await Tester.pumpWidget(const SizedBox.shrink());
    await Tester.pump();
    Model.dispose();
  }, variant: TargetPlatformVariant.only(TargetPlatform.windows));

  testWidgets(
    'Windows RDP entry stays hidden outside the Windows main controller view',
    (Tester) async {
      final StateValue = {
        ...Live([DeviceData()]),
        'supportsConnectionHistory': false,
      };
      final Messenger = Tester.binding.defaultBinaryMessenger;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        if (Call.method == 'snapshot') return StateValue;
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
      );

      final Model = await PumpDetails(Tester, StateValue);
      expect(find.text('用 Windows 远程桌面连接'), findsNothing);
      expect(find.byKey(const ValueKey('windows-rdp-entry')), findsNothing);

      await Tester.pumpWidget(const SizedBox.shrink());
      await Tester.pump();
      Model.dispose();
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'native rejection is shown in the details dialog and does not retry',
    (Tester) async {
      final Calls = <MethodCall>[];
      final Messenger = Tester.binding.defaultBinaryMessenger;
      Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
        if (Call.method == 'snapshot') return Live([DeviceData()]);
        Calls.add(Call);
        if (Call.method == 'windowsRdp') {
          throw PlatformException(
            code: 'invalidOperation',
            message: '当前网络路由不允许连接这台电脑的远程桌面。',
          );
        }
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(Workspace.Channel, null),
      );

      final Model = await PumpDetails(Tester, Live([DeviceData()]));
      await Tester.tap(find.byKey(const ValueKey('windows-rdp-entry')));
      await Tester.pumpAndSettle();
      await Tester.tap(find.text('继续连接'));
      await Tester.pumpAndSettle();
      expect(find.text('当前网络路由不允许连接这台电脑的远程桌面。'), findsOneWidget);
      expect(Calls.where((Call) => Call.method == 'windowsRdp'), hasLength(1));

      await Tester.pumpWidget(const SizedBox.shrink());
      await Tester.pump();
      Model.dispose();
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );
}
