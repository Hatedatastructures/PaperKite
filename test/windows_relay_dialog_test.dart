import 'dart:async';

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/features/workspace/relay_connection_fields.dart';
import 'package:paperkite_workspace/desktop/widgets/winui3/winui3_controls.dart'
    show WinUiFlyout;
import 'package:paperkite_workspace/main.dart';

import 'workspace_fixture.dart';

typedef Snapshot = Map<String, Object?>;

final _Digest = List.filled(32, 'ab').join();
final _OldCode = 'LRH1:192.0.2.44:443:$_Digest';
final _NewCode = 'LRH2:192.0.2.44:443:$_Digest:${List.filled(32, 'cd').join()}';
const _EmptyClipboard = '剪贴板没有文本，请复制服务提供者发来的连接码。';

/// 隔离的宿主替身：只记录命令，不读取用户配置、系统剪贴板或真实服务。
class RelayHost {
  RelayHost(this.StateValue);
  Snapshot StateValue;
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
    await Tap(Tester, find.byKey(const ValueKey(1)).hitTestable());
    await Tap(Tester, find.text('中继设置'));
    expect(find.text('连接中转服务'), findsOneWidget);
  }

  List<Object?> Args(String Name) => Calls.where(
    (Call) => Call.method == Name,
  ).map((Call) => Call.arguments).toList();

  Future<void> Stop(WidgetTester Tester) async {
    await Tester.pumpWidget(const SizedBox.shrink());
    await Tester.pump();
  }
}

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

Finder get CodeField => find.byKey(const ValueKey('relay-code-field'));

Finder get PasteButton => find.bySemanticsLabel('粘贴服务连接码');

Finder Button(String Label) => find.bySemanticsLabel(Label);

void main() {
  testWidgets(
    'Windows relay dialog stays solid, explains LAN, and never reads the clipboard before an explicit paste',
    (Tester) async {
      final Host = RelayHost({...SnapshotValue(), 'devices': []});
      Host.ClipboardText = ' $_NewCode ';
      await Host.Start(Tester);

      expect(find.textContaining('同网直连无需中转'), findsOneWidget);
      expect(find.text('粘贴'), findsOneWidget);
      expect(Host.ClipboardReads, 0);
      expect(find.byType(BackdropFilter), findsNothing);
      final Dialog = Tester.widget<WinUiFlyout>(find.byType(WinUiFlyout).first);
      expect(Dialog.Opaque, isTrue);
      final Code = Tester.widget<TextField>(CodeField);
      expect(Code.obscureText, isTrue);
      expect(Code.decoration?.labelText, isNull);
      expect(Code.decoration?.hintText, '输入或粘贴服务连接码');
      expect(Code.decoration?.fillColor, isNotNull);
      expect(Code.decoration?.fillColor!.a, 1);
      expect(Code.style?.fontFamily, 'Cascadia Code');
      expect(Code.decoration?.errorText, isNull);

      // One compact row: paste sits beside the field at the same vertical center.
      final FieldRect = Tester.getRect(CodeField);
      final PasteRect = Tester.getRect(PasteButton);
      expect(PasteRect.left, greaterThan(FieldRect.right));
      expect(PasteRect.center.dy, closeTo(FieldRect.center.dy, 1));
      expect(PasteRect.height, closeTo(FieldRect.height, 2));

      await Tap(Tester, PasteButton);
      expect(Host.ClipboardReads, 1);
      expect(Tester.widget<TextField>(CodeField).controller!.text, _NewCode);
      expect(find.text(RelayConnectionFields.Invalid), findsNothing);
      expect(Host.Args('joinRelay'), isEmpty);

      await Tap(Tester, Button('验证并连接'));
      expect(Host.Args('joinRelay'), [
        {'connectionCode': _NewCode},
      ]);
      expect(find.text('连接中转服务'), findsNothing);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows relay validation rejects incomplete codes, keeps the draft, and recovers after provider errors',
    (Tester) async {
      final Host = RelayHost({...SnapshotValue(), 'devices': []});
      await Host.Start(Tester);

      await Tester.enterText(CodeField, 'LRH2:192.0.2.44:443:incomplete');
      await Tester.pump();
      expect(find.text(RelayConnectionFields.Invalid), findsOneWidget);
      await Tap(Tester, Button('验证并连接'));
      expect(Host.Args('joinRelay'), isEmpty);
      expect(find.text('请重新粘贴完整的连接码。'), findsNothing);

      final Pending = Completer<void>();
      Host.Command = (Call) async {
        if (Call.method == 'joinRelay') await Pending.future;
      };
      await Tester.enterText(CodeField, _NewCode);
      await Tester.pump();
      expect(find.text(RelayConnectionFields.Invalid), findsNothing);
      await Tester.tap(Button('验证并连接'));
      await Tester.pump();
      expect(find.text('正在验证连接…'), findsOneWidget);
      expect(Tester.widget<TextField>(CodeField).enabled, isFalse);
      await Tester.tap(Button('正在验证连接…'));
      await Tester.tap(Button('取消'));
      await Tester.pump();
      expect(Host.Args('joinRelay'), [
        {'connectionCode': _NewCode},
      ]);

      Pending.completeError(
        PlatformException(
          code: 'relayEnrollment',
          message: '连接码已过期，请向服务提供者索取新连接码。',
        ),
      );
      await Tester.pumpAndSettle();
      expect(find.text('连接中转服务'), findsOneWidget);
      expect(find.text('连接码已过期，请向服务提供者索取新连接码。'), findsOneWidget);
      expect(Tester.widget<TextField>(CodeField).controller!.text, _NewCode);
      expect(Tester.widget<TextField>(CodeField).enabled, isTrue);
      await Tester.enterText(CodeField, '$_NewCode ');
      await Tester.pump();
      expect(find.text('连接码已过期，请向服务提供者索取新连接码。'), findsNothing);
      await Tap(Tester, InDialog('验证并连接'));
      expect(Host.Args('joinRelay'), [
        {'connectionCode': _NewCode},
        {'connectionCode': _NewCode},
      ]);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows relay paste reports an empty clipboard, clears the notice when typing, and still allows a retry',
    (Tester) async {
      final Host = RelayHost({...SnapshotValue(), 'devices': []});
      Host.ClipboardText = '   ';
      await Host.Start(Tester);

      await Tap(Tester, PasteButton);
      expect(Host.ClipboardReads, 1);
      expect(find.text(_EmptyClipboard), findsOneWidget);
      expect(Tester.widget<TextField>(CodeField).controller!.text, isEmpty);
      await Tester.enterText(CodeField, 'x');
      await Tester.pump();
      expect(find.text(_EmptyClipboard), findsNothing);

      Host.ClipboardFailure = PlatformException(code: 'unavailable');
      await Tap(Tester, PasteButton);
      expect(find.text(_EmptyClipboard), findsOneWidget);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows saved relay shows the host address, toggles enablement, and replacement requires a fresh validated code',
    (Tester) async {
      final Saved = {
        ...SnapshotValue(),
        'devices': [],
        'hub': {
          ...SnapshotValue()['hub'] as Snapshot,
          'enabled': true,
          'online': true,
          'address': '192.0.2.44',
          'port': 443,
          'pin': _Digest,
        },
      };
      final Host = RelayHost(Saved);
      await Host.Start(Tester);
      expect(find.text('192.0.2.44:443'), findsOneWidget);
      expect(find.text('启用中转服务'), findsWidgets);

      await Tester.tap(
        find.descendant(
          of: find.byType(RelayConnectionFields),
          matching: find.byType(fluent.ToggleSwitch),
        ),
      );
      await Tester.pumpAndSettle();
      await Tap(Tester, InDialog('保存'));
      expect(Host.Args('hub'), [
        {
          'enabled': false,
          'address': '192.0.2.44',
          'port': 443,
          'pin': _Digest,
        },
      ]);
      expect(find.text('连接中转服务'), findsNothing);

      await Tap(Tester, find.text('中继设置'));
      expect(find.text('启用中转服务'), findsWidgets);
      await Tap(Tester, InDialog('更换中转服务'));
      expect(
        Tester.widget<TextField>(CodeField).decoration?.hintText,
        '输入或粘贴服务连接码',
      );
      expect(find.text('192.0.2.44:443'), findsNothing);
      await Tester.enterText(CodeField, _OldCode);
      await Tester.pump();
      await Tap(Tester, InDialog('验证并连接'));
      expect(Host.Args('joinRelay'), [
        {'connectionCode': _OldCode},
      ]);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );

  testWidgets(
    'Windows relay remains operable with narrow space and enlarged text; dialog actions stay reachable',
    (Tester) async {
      final Host = RelayHost({...SnapshotValue(), 'devices': []});
      await Host.Start(Tester, SizeValue: const Size(500, 410), Scale: 1.5);
      expect(Tester.takeException(), isNull);
      expect(find.text('连接中转服务'), findsOneWidget);
      expect(find.bySemanticsLabel('粘贴服务连接码').hitTestable(), findsOneWidget);
      expect(find.text('验证并连接').hitTestable(), findsOneWidget);
      expect(find.text('取消').hitTestable(), findsOneWidget);
      final FieldRect = Tester.getRect(CodeField);
      expect(FieldRect.width, greaterThan(150));
      expect(Tester.takeException(), isNull);
      await Host.Stop(Tester);
    },
    variant: TargetPlatformVariant.only(TargetPlatform.windows),
  );
}
