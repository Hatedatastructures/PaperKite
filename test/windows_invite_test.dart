import 'dart:async';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/main.dart';

import 'workspace_fixture.dart';

typedef _Snapshot = Map<String, Object?>;

_Snapshot _View({bool Listening = false, _Snapshot Changes = const {}}) => {
  ...SnapshotValue(Accepting: Listening),
  'generation': 0,
  'phase': 'disconnected',
  'lanListening': Listening,
  'devices': [],
  'autoApprovesPairing': true,
  'network': {'routeMode': 'auto'},
  ...Changes,
};

/// 运行真正的主窗页面，只模拟宿主事件与剪贴板，绝不写入本机设置。
class _Host {
  _Host(this.Data);
  _Snapshot Data;
  Future<void> Function(MethodCall Call)? OnCall;
  final Calls = <MethodCall>[];
  late MockStreamHandlerEventSink _Sink;

  Future<void> Start(WidgetTester Tester) async {
    final Messenger = Tester.binding.defaultBinaryMessenger;
    Messenger.setMockMethodCallHandler(SystemChannels.platform, (Call) async {
      if (Call.method == 'Clipboard.setData') Calls.add(Call);
      return null;
    });
    Messenger.setMockMethodCallHandler(Workspace.Channel, (Call) async {
      if (Call.method == 'snapshot') return Data;
      Calls.add(Call);
      await OnCall?.call(Call);
      return null;
    });
    Messenger.setMockStreamHandler(
      Workspace.Events,
      MockStreamHandler.inline(
        onListen: (_, Sink) {
          _Sink = Sink;
          Sink.success(Data);
        },
      ),
    );
    Tester.view.devicePixelRatio = 1;
    Tester.view.physicalSize = const Size(920, 680);
    addTearDown(() {
      Tester.view.resetDevicePixelRatio();
      Tester.view.resetPhysicalSize();
      Tester.binding.platformDispatcher.clearTextScaleFactorTestValue();
      Messenger.setMockMethodCallHandler(SystemChannels.platform, null);
      Messenger.setMockMethodCallHandler(Workspace.Channel, null);
      Messenger.setMockStreamHandler(Workspace.Events, null);
    });
    await Tester.pumpWidget(PaperKiteApp());
    await Tester.pumpAndSettle();
    await _Tap(Tester, find.byKey(const ValueKey(1)));
  }

  Future<void> Push(WidgetTester Tester, _Snapshot Next) async {
    Data = Next;
    _Sink.success(Next);
    await Tester.pumpAndSettle();
  }

  List<String> get Methods => Calls.map((Call) => Call.method).toList();
}

Future<void> _Tap(WidgetTester Tester, Finder Target) async {
  await Tester.ensureVisible(Target);
  await Tester.pumpAndSettle();
  await Tester.tap(Target);
  await Tester.pumpAndSettle();
}

Finder get _Quick => find.byKey(const ValueKey('windows-invite'));
const _Once = {'public': false, 'durationSeconds': 120, 'reusable': false};

void main() {
  final Windows = TargetPlatformVariant.only(TargetPlatform.windows);
  for (final First in ['status', 'command']) {
    testWidgets(
      'One user click requires both real listening and successful command, $First first',
      (Tester) async {
        final Host = _Host(_View());
        final Reply = Completer<void>();
        Host.OnCall = (Call) async {
          if (Call.method == 'accept') await Reply.future;
        };
        await Host.Start(Tester);
        expect(Host.Methods, isEmpty);
        expect(_Quick.hitTestable(), findsOneWidget);
        await _Tap(Tester, _Quick);
        expect(Host.Methods, ['accept']);
        expect(Host.Calls.single.arguments, {
          'enabled': true,
          'interface': '192.0.2.10',
        });
        expect(_Quick, findsNothing);
        if (First == 'status') {
          await Host.Push(Tester, _View(Listening: true));
          expect(Host.Methods, ['accept']);
        }
        Reply.complete();
        await Tester.pumpAndSettle();
        if (First == 'command') {
          await Host.Push(Tester, _View(Changes: {'accepting': true}));
          expect(Host.Methods, ['accept']);
        }
        await Host.Push(Tester, _View(Listening: true));
        await Host.Push(Tester, _View(Listening: true));
        expect(Host.Methods, ['accept', 'makeCode']);
        expect(Host.Calls.last.arguments, _Once);
        const Code = 'LR1:synthetic-code';
        await Host.Push(
          Tester,
          _View(
            Listening: true,
            Changes: {'pairingCode': Code, 'pairingSeconds': 118},
          ),
        );
        expect(find.textContaining('只将添加码发给可信的人'), findsOneWidget);
        expect(find.textContaining('Tailscale 首次配对'), findsNothing);
        await _Tap(Tester, find.text('复制添加码'));
        expect(Host.Calls.last.method, 'Clipboard.setData');
        expect(Host.Calls.last.arguments, {'text': Code});
        expect(find.text('已复制'), findsOneWidget);
        await Tester.pump(const Duration(seconds: 4));
        expect(find.text('复制添加码'), findsOneWidget);
        await Tester.pumpWidget(const SizedBox.shrink());
      },
      variant: Windows,
    );
  }

  for (final Stop in [
    'deny',
    'cancel',
    'switchPage',
    'timeout',
    'accessLost',
    'forced',
    'pending',
    'hostError',
  ]) {
    testWidgets('No new invitation on $Stop or a late receiver event', (
      Tester,
    ) async {
      final Host = _Host(_View());
      Host.OnCall = (Call) async {
        if (Call.method == 'accept' && Stop == 'deny')
          throw PlatformException(code: 'workspace', message: '无权开启接收');
        if (Call.method == 'makeCode' && Stop == 'hostError')
          throw PlatformException(code: 'workspace', message: '发码失败');
      };
      await Host.Start(Tester);
      await _Tap(Tester, _Quick);
      switch (Stop) {
        case 'deny':
          expect(find.textContaining('无权开启接收'), findsOneWidget);
        case 'cancel':
          await _Tap(Tester, find.text('取消发码'));
        case 'switchPage':
          await _Tap(Tester, find.byKey(const ValueKey(0)));
        case 'timeout':
          await Tester.pump(const Duration(seconds: 6));
          await Tester.pumpAndSettle();
          expect(find.textContaining('尚未确认本机接收'), findsOneWidget);
        case 'accessLost':
          await Host.Push(Tester, _View(Changes: {'canManageReceiver': false}));
        case 'forced':
          await Host.Push(
            Tester,
            _View(
              Changes: {
                'network': {'routeMode': 'proxy'},
              },
            ),
          );
        case 'pending':
          await Host.Push(Tester, _View(Changes: {'pairingCodePending': true}));
      }
      await Host.Push(Tester, _View(Listening: true));
      await Host.Push(Tester, _View(Listening: true));
      expect(Host.Methods, ['accept', if (Stop == 'hostError') 'makeCode']);
      if (Stop == 'hostError')
        expect(find.textContaining('发码失败'), findsOneWidget);
      await Tester.pumpWidget(const SizedBox.shrink());
    }, variant: Windows);
  }

  testWidgets('Restricted and legacy hosts cannot use the local shortcut', (
    Tester,
  ) async {
    final Host = _Host(_View());
    await Host.Start(Tester);
    for (final Changes in <_Snapshot>[
      {'lanListening': null},
      {'receiverStateAvailable': false},
      {'canManageReceiver': false},
      {'lanPairingRestricted': true},
      {'networkReadOnly': true},
      {'interfaceNeedsSetup': true},
      {'interfaceReadOnly': true},
      {'networkUnavailable': true},
      {'installedReception': true},
      {
        'network': {'routeMode': 'relay'},
      },
      {
        'network': {'routeMode': 'proxy'},
      },
      {
        'hub': {'enabled': true, 'online': true},
      },
      {'pairingCodePending': true},
    ]) {
      await Host.Push(Tester, _View(Changes: Changes));
      expect(_Quick, findsNothing, reason: Changes.toString());
    }
    expect(Host.Methods, isEmpty);
    await Tester.pumpWidget(const SizedBox.shrink());
  }, variant: Windows);

  testWidgets(
    'Portable defaults to one short code and exposes reusable codes only on demand',
    (Tester) async {
      final Host = _Host(_View(Listening: true));
      await Host.Start(Tester);
      expect(find.text('永久有效'), findsNothing);
      await _Tap(Tester, find.text('生成添加码'));
      expect(Host.Calls.single.arguments, _Once);
      Tester.view.physicalSize = const Size(500, 410);
      Tester.binding.platformDispatcher.textScaleFactorTestValue = 1.5;
      await Tester.pumpAndSettle();
      await _Tap(Tester, find.text('更改有效期'));
      await _Tap(Tester, find.text('10 分钟'));
      await _Tap(Tester, find.text('生成添加码'));
      expect(Host.Calls.last.arguments, {
        'public': false,
        'durationSeconds': 600,
        'reusable': true,
      });
      await _Tap(Tester, find.text('一次性'));
      await _Tap(Tester, find.text('生成添加码'));
      expect(Host.Calls.last.arguments, _Once);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );
}
