import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/features/workspace/workspace_shell.dart';
import 'package:paperkite_workspace/desktop/widgets/winui3/winui3_controls.dart'
    show WinUiFlyout;
import 'package:paperkite_workspace/main.dart';

import 'workspace_fixture.dart';

typedef _Snapshot = Map<String, Object?>;

/// 隔离的宿主替身：只记录命令，不读取用户配置、系统剪贴板或真实服务。
class ManualAddressHost {
  ManualAddressHost([_Snapshot? StateValue])
    : StateValue = {..._Live(), ...?StateValue};
  _Snapshot StateValue;
  final Calls = <MethodCall>[];
  int ClipboardReads = 0;
  String? ClipboardText;
  Object? ClipboardFailure;
  Future<void> Function(MethodCall)? Command;

  Future<void> Start(
    WidgetTester Tester, {
    Size SizeValue = const Size(920, 680),
    double Scale = 1,
  }) async {
    final Messenger = Tester.binding.defaultBinaryMessenger;
    Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
      if (Call.method == 'snapshot') return StateValue;
      Calls.add(Call);
      await Command?.call(Call);
      return null;
    });
    Messenger.setMockMethodCallHandler(SystemChannels.platform, (Call) async {
      if (Call.method == 'Clipboard.getData') {
        ++ClipboardReads;
        if (ClipboardFailure case final Failure?) throw Failure;
        return {'text': ClipboardText};
      }
      return null;
    });
    Tester.view.devicePixelRatio = 1;
    Tester.view.physicalSize = SizeValue;
    Tester.binding.platformDispatcher.textScaleFactorTestValue = Scale;
    addTearDown(() {
      Tester.view.resetPhysicalSize();
      Tester.view.resetDevicePixelRatio();
      Tester.binding.platformDispatcher.clearTextScaleFactorTestValue();
      Messenger.setMockMethodCallHandler(Workspace.Channel, null);
      Messenger.setMockMethodCallHandler(SystemChannels.platform, null);
    });
    await Tester.pumpWidget(PaperKiteApp(ThemeModeValue: ThemeMode.light));
    await Tester.pumpAndSettle();
  }

  Future<void> OpenManual(WidgetTester Tester) async {
    await Tap(Tester, find.byTooltip('管理 书房工作站'));
    await Tap(Tester, find.text('手动 IPv4'));
    expect(Field, findsOneWidget);
  }

  List<Object?> Args(String Name) => Calls.where(
    (Call) => Call.method == Name,
  ).map((Call) => Call.arguments).toList();

  Future<void> Stop(WidgetTester Tester) async {
    await Tester.pumpWidget(const SizedBox.shrink());
    await Tester.pump();
  }
}

_Snapshot _Live([_Snapshot Changes = const {}]) => {
  ...SnapshotValue(),
  'generation': 0,
  'phase': 'disconnected',
  'errorCode': 'ok',
  'virtualAvailable': true,
  ...Changes,
};

Future<void> Tap(WidgetTester Tester, Finder FinderValue) async {
  await Tester.ensureVisible(FinderValue);
  await Tester.pump();
  await Tester.tap(FinderValue);
  await Tester.pumpAndSettle();
}

Finder InDialog(String TextValue) => find.descendant(
  of: find.byType(AlertDialog),
  matching: find.text(TextValue),
);

Finder get Field => find.byKey(const ValueKey('manual-address-field'));
Finder get Paste => find.byKey(const ValueKey('manual-address-paste'));

void main() {
  testWidgets(
    'Windows manual IPv4 dialog is solid, labels the device, prefills edits, and only reads the clipboard on explicit paste',
    (Tester) async {
      final Host = ManualAddressHost();
      await Host.Start(Tester);
      await Host.OpenManual(Tester);

      expect(find.text('通过 IPv4 连接'), findsWidgets);
      expect(
        Tester.widget<Text>(
          find.byKey(const ValueKey('manual-address-device')),
        ).data,
        '书房工作站',
      );
      expect(find.text('已配对'), findsOneWidget);
      expect(find.textContaining('Tailscale'), findsOneWidget);
      expect(Host.ClipboardReads, 0);
      expect(find.byType(BackdropFilter), findsNothing);
      final Dialog = Tester.widget<WinUiFlyout>(find.byType(WinUiFlyout).first);
      expect(Dialog.Opaque, isTrue);
      final Input = Tester.widget<TextField>(Field);
      expect(Input.decoration?.labelText, isNull);
      expect(Input.decoration?.hintText, '例如 192.168.1.20');
      expect(Input.decoration?.fillColor, isNotNull);
      expect(Input.decoration?.fillColor!.a, 1);
      expect(Input.style?.fontFamily, 'Cascadia Code');
      expect(Input.decoration?.errorText, isNull);

      // editing is accepted; there should be no preemptive validation on first open
      await Tester.enterText(Field, 'not an address');
      await Tester.pump();
      expect(
        find.byKey(const ValueKey('manual-address-error')),
        findsOneWidget,
      );
      expect(find.textContaining('地址格式不完整'), findsOneWidget);
      expect(Host.Args('connect'), isEmpty);

      await Tester.enterText(Field, '');
      await Tester.pump();
      expect(find.textContaining('地址格式不完整'), findsNothing);
      await Tap(Tester, InDialog('连接'));
      expect(find.text('请输入已配对电脑的 IPv4 地址。'), findsOneWidget);
      expect(Host.Args('connect'), isEmpty);

      Host.ClipboardText = ' 10.0.0.7 ';
      await Tester.tap(Paste);
      await Tester.pumpAndSettle();
      expect(Host.ClipboardReads, 1);
      expect(Tester.widget<TextField>(Field).controller!.text, '10.0.0.7');
      expect(find.byKey(const ValueKey('manual-address-error')), findsNothing);
      expect(Host.Args('connect'), isEmpty);

      await Tester.enterText(Field, '192.168.3.21');
      await Tester.pump();
      expect(find.byKey(const ValueKey('manual-address-error')), findsNothing);
      await Tester.testTextInput.receiveAction(TextInputAction.done);
      await Tester.pumpAndSettle();
      expect(Host.Args('connect'), [
        {'id': 'trusted-peer', 'address': '192.168.3.21'},
      ]);
      expect(Field, findsNothing);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'manual IPv4 accepts LAN and 100.64/10 Tailscale addresses but rejects loopback, public and protocols before command',
    (Tester) async {
      final Check = CheckManualAddress;
      const Empty = ManualAddressIssue.Empty;
      const Format = ManualAddressIssue.Format;
      const Loopback = ManualAddressIssue.Loopback;
      const NonLocal = ManualAddressIssue.NonLocal;
      const Protocol = ManualAddressIssue.Protocol;
      for (final Address in [
        '10.0.0.7',
        '172.16.0.1',
        '172.31.255.254',
        '192.168.1.20',
        '169.254.3.4',
        '100.64.0.1',
        '100.127.255.254',
      ]) {
        expect(Check(Address), isNull, reason: Address);
      }
      expect(Check(''), Empty);
      expect(Check('   '), Empty);
      expect(Check('192.168.1'), Format);
      expect(Check('192.168.1.256'), Format);
      expect(Check('192.168.1.1.1'), Format);
      expect(Check('127.0.0.1'), Loopback);
      expect(Check('100.63.255.255'), NonLocal);
      expect(Check('100.128.0.1'), NonLocal);
      expect(Check('172.15.255.255'), NonLocal);
      expect(Check('172.32.0.1'), NonLocal);
      expect(Check('8.8.8.8'), NonLocal);
      expect(Check('0.0.0.0'), NonLocal);
      expect(Check('224.0.0.1'), NonLocal);
      expect(Check('240.0.0.1'), NonLocal);
      expect(Check('http://192.168.1.20'), Protocol);
      expect(Check('192.168.1.20:5900'), Format);

      final Host = ManualAddressHost();
      await Host.Start(Tester);
      await Host.OpenManual(Tester);

      await Tap(Tester, InDialog('连接'));
      expect(
        find.byKey(const ValueKey('manual-address-error')),
        findsOneWidget,
      );
      expect(find.textContaining('请输入已配对电脑的 IPv4 地址'), findsOneWidget);
      expect(Host.Args('connect'), isEmpty);

      for (final Address in [
        '127.0.0.1',
        '8.8.8.8',
        '100.128.0.1',
        'http://192.168.1.20',
      ]) {
        await Tester.enterText(Field, Address);
        await Tester.pump();
        expect(
          find.byKey(const ValueKey('manual-address-error')),
          findsOneWidget,
        );
        await Tap(Tester, InDialog('连接'));
        expect(Host.Args('connect'), isEmpty, reason: Address);
      }
      await Tester.enterText(Field, '100.64.0.9');
      await Tester.pump();
      expect(find.byKey(const ValueKey('manual-address-error')), findsNothing);
      await Tap(Tester, InDialog('连接'));
      expect(Host.Args('connect'), [
        {'id': 'trusted-peer', 'address': '100.64.0.9'},
      ]);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'manual IPv4 paste reports an empty clipboard, clears on edit, and lets keyboard submit and escape cancel',
    (Tester) async {
      final Host = ManualAddressHost();
      Host.ClipboardText = '  ';
      await Host.Start(Tester);
      await Host.OpenManual(Tester);
      await Tap(Tester, Paste);
      expect(Host.ClipboardReads, 1);
      expect(find.text('剪贴板没有文本，请先复制对方的 IPv4 地址。'), findsOneWidget);
      expect(Tester.widget<TextField>(Field).controller!.text, isEmpty);

      Host.ClipboardText = '192.168.0.5';
      await Tap(Tester, Paste);
      expect(Host.ClipboardReads, 2);
      expect(Tester.widget<TextField>(Field).controller!.text, '192.168.0.5');
      expect(find.text('剪贴板没有文本，请先复制对方的 IPv4 地址。'), findsNothing);

      Host.ClipboardFailure = PlatformException(code: 'unavailable');
      await Tap(Tester, Paste);
      expect(find.text('无法读取剪贴板，请手动输入地址。'), findsOneWidget);

      await Tester.sendKeyEvent(LogicalKeyboardKey.escape);
      await Tester.pumpAndSettle();
      expect(Field, findsNothing);
      expect(Host.Args('connect'), isEmpty);

      await Host.OpenManual(Tester);
      expect(Tester.widget<TextField>(Field).controller!.text, isEmpty);
      await Tester.enterText(Field, '192.168.0.6');
      await Tester.pump();
      await Tester.testTextInput.receiveAction(TextInputAction.done);
      await Tester.pumpAndSettle();
      expect(Host.Args('connect'), [
        {'id': 'trusted-peer', 'address': '192.168.0.6'},
      ]);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows manual IPv4 stays usable in narrow space with enlarged text; actions and field are reachable',
    (Tester) async {
      final Host = ManualAddressHost();
      await Host.Start(Tester, SizeValue: const Size(440, 340), Scale: 1.5);
      await Host.OpenManual(Tester);
      expect(Tester.takeException(), isNull);
      expect(
        find.byKey(const ValueKey('manual-address-field')).hitTestable(),
        findsOneWidget,
      );
      expect(
        find.byKey(const ValueKey('manual-address-paste')).hitTestable(),
        findsOneWidget,
      );
      expect(InDialog('连接').hitTestable(), findsOneWidget);
      expect(InDialog('取消').hitTestable(), findsOneWidget);
      await Tester.enterText(Field, '192.168.1.42');
      await Tester.pump();
      await Tap(Tester, InDialog('连接'));
      expect(Host.Args('connect'), [
        {'id': 'trusted-peer', 'address': '192.168.1.42'},
      ]);
      expect(Tester.takeException(), isNull);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'manual IPv4 keeps the draft and explains service failure; retry after editing keeps _LastConnect',
    (Tester) async {
      final Host = ManualAddressHost();
      await Host.Start(Tester);
      await Host.OpenManual(Tester);

      final Pending = Completer<void>();
      Host.Command = (Call) async {
        if (Call.method == 'connect') await Pending.future;
      };
      await Tester.enterText(Field, '192.168.2.2');
      await Tester.pump();
      await Tester.tap(InDialog('连接'));
      await Tester.pump();
      expect(find.text('正在连接…'), findsOneWidget);
      await Tester.testTextInput.receiveAction(TextInputAction.done);
      await Tester.tap(InDialog('正在连接…'));
      expect(Host.Args('connect').length, 1);
      Pending.completeError(
        PlatformException(code: 'workspace', message: '网络不可用，请检查对端接收。'),
      );
      await Tester.pumpAndSettle();
      expect(Field, findsOneWidget);
      expect(find.text('网络不可用，请检查对端接收。'), findsOneWidget);
      expect(Tester.widget<TextField>(Field).controller!.text, '192.168.2.2');
      await Tester.enterText(Field, '192.168.2.3');
      await Tester.pump();
      expect(find.text('网络不可用，请检查对端接收。'), findsNothing);
      expect(Host.Args('connect'), hasLength(1));
      await Tap(Tester, InDialog('连接'));
      expect(Host.Args('connect'), [
        {'id': 'trusted-peer', 'address': '192.168.2.2'},
        {'id': 'trusted-peer', 'address': '192.168.2.3'},
      ]);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );
}
