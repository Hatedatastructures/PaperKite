import 'dart:async';

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/main.dart';

import 'workspace_fixture.dart';

typedef _Snapshot = Map<String, Object?>;

final _Id = '0a' * 32;
final _Peer = (SnapshotValue()['devices'] as List<_Snapshot>).single;
final _Office = <String, Object?>{
  ..._Peer,
  'id': _Id,
  'name': '办公室电脑',
  'address': '100.70.0.7',
  'nearby': true,
  'tailnet': true,
};

_Snapshot _View(
  String State, {
  _Snapshot Changes = const {},
  bool Listening = false,
}) => {
  ...SnapshotValue(Accepting: Listening),
  'generation': 0,
  'phase': 'disconnected',
  'network': {'routeMode': 'auto'},
  'tailnet': {
    'enabled': State != 'off',
    'state': State,
    'count': State == 'connected' ? 1 : 0,
    'listening': Listening,
  },
  ...Changes,
};

/// 只使用测试通道回放宿主事件，不调用本机 Tailscale 或浏览器。
class _Host {
  _Host(this.Data);
  _Snapshot Data;
  final Calls = <MethodCall>[];
  late MockStreamHandlerEventSink _Sink;
  Future<void> Function(MethodCall)? OnCall;

  Future<void> Start(WidgetTester Tester) async {
    final Messenger = Tester.binding.defaultBinaryMessenger;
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
      Messenger.setMockMethodCallHandler(Workspace.Channel, null);
      Messenger.setMockStreamHandler(Workspace.Events, null);
    });
    await Tester.pumpWidget(PaperKiteApp());
    await Tester.pumpAndSettle();
  }

  Future<void> Push(WidgetTester Tester, _Snapshot Next) async {
    Data = Next;
    _Sink.success(Next);
    await Tester.pumpAndSettle();
  }

  List<Object?> Args(String Method) => Calls.where(
    (Call) => Call.method == Method,
  ).map((Call) => Call.arguments).toList();
}

Future<void> _Tap(WidgetTester Tester, Finder Target) async {
  await Tester.ensureVisible(Target);
  await Tester.pumpAndSettle();
  await Tester.tap(Target);
  await Tester.pumpAndSettle();
}

Future<void> _Network(WidgetTester Tester) async {
  await _Tap(Tester, find.byKey(const ValueKey(2)));
  await _Tap(Tester, find.text('网络与服务'));
}

Finder get _Toggle => find.byKey(const ValueKey('tailnet-toggle'));

void main() {
  final Windows = TargetPlatformVariant.only(TargetPlatform.windows);

  testWidgets(
    'First-run shortcuts navigate without enabling access or contacting a peer',
    (Tester) async {
      final Empty = _View('off', Changes: {'devices': [], 'pairRequestId': 0});
      final Host = _Host(Empty);
      await Host.Start(Tester);
      for (final Label in ['添加设备', '让别人连接这台电脑', '连接异地电脑']) {
        expect(find.text(Label).hitTestable(), findsOneWidget);
      }
      await _Tap(Tester, find.byKey(const ValueKey('start-receive')));
      expect(find.text('允许远控'), findsOneWidget);
      await _Tap(Tester, find.byKey(const ValueKey(0)));
      await _Tap(Tester, find.byKey(const ValueKey('start-network')));
      expect(_Toggle, findsOneWidget);
      await Host.Push(
        Tester,
        _View(
          'connected',
          Changes: {
            'devices': [_Office],
          },
        ),
      );
      await _Tap(Tester, find.text('查看 办公室电脑'));
      expect(find.bySemanticsLabel('进入桌面，办公室电脑'), findsOneWidget);
      for (final Action in [
        'accept',
        'makeCode',
        'pair',
        'connect',
        'network',
        'openTailscale',
      ]) {
        expect(Host.Args(Action), isEmpty, reason: Action);
      }
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  for (final Outcome in [
    'connect',
    'pairOnly',
    'unexpectedId',
    'cancel',
    'denied',
    'leave',
    'revoked',
    'older',
    'instant',
  ]) {
    testWidgets(
      'Verified pairing continues exactly once or stops on $Outcome',
      (Tester) async {
        final Other = {..._Office, 'id': 'fe' * 32, 'tailnet': false};
        final Office = {..._Office, 'trusted': false};
        final Host = _Host(
          _View(
            'connected',
            Changes: {
              'devices': [Office],
              'pairRequestId': 0,
            },
          ),
        );
        await Host.Start(Tester);
        final Cover = find.byKey(const ValueKey('device-cover-action'));
        final Hint = find.descendant(
          of: Cover,
          matching: find.byType(AnimatedOpacity),
        );
        expect(Tester.widget<AnimatedOpacity>(Hint).opacity, 1);
        await _Tap(Tester, Cover);
        final Code = 'LR1:192.168.1.55:45862:$_Id:${'99' * 32}';
        final Input = find.byKey(const ValueKey('pair-code'));
        await Tester.enterText(Input, Code.replaceFirst(_Id, '00' * 32));
        await _Tap(Tester, find.text('配对并连接'));
        expect(Host.Args('pair'), isEmpty);
        expect(find.textContaining('添加码与所选电脑不符'), findsOneWidget);
        await Tester.enterText(Input, Code);
        await Tester.pumpAndSettle();
        expect(find.textContaining('添加码与所选电脑不符'), findsNothing);
        _Snapshot Result(int RequestId) => _View(
          'connected',
          Changes: {
            'devices': [Other, Outcome == 'revoked' ? Office : _Office],
            'pairRequestId': RequestId,
            'pairedId': Outcome == 'unexpectedId' ? Other['id'] : _Id,
            'pairedDevice': Office['name'],
            'errorCode': 'paired',
          },
        );
        if (Outcome == 'instant') {
          Host.OnCall = (Call) async {
            if (Call.method == 'pair') {
              Host._Sink.success(
                Result((Call.arguments as Map)['pairRequestId'] as int),
              );
            }
          };
        }
        await _Tap(Tester, find.text(Outcome == 'pairOnly' ? '仅配对' : '配对并连接'));
        final Pair = Host.Args('pair').single as Map;
        expect(Pair['code'], Code);
        expect(Pair['tailnetPeer'], _Id);
        final RequestId = Pair['pairRequestId'] as int;
        expect(RequestId, greaterThan(0));
        if (Outcome != 'instant') {
          await Host.Push(
            Tester,
            _View(
              'connected',
              Changes: {
                'devices': [Office],
                'adding': true,
                'pairRequestId': RequestId,
                'errorCode': 'pairing-confirmation',
              },
            ),
          );
          expect(Host.Args('connect'), isEmpty);
          if (Outcome == 'cancel') await _Tap(Tester, find.text('取消配对'));
          if (Outcome == 'leave')
            await _Tap(Tester, find.byKey(const ValueKey(2)));
          if (Outcome == 'denied') {
            await Host.Push(
              Tester,
              _View(
                'connected',
                Changes: {
                  'pairRequestId': RequestId,
                  'errorCode': 'authorization',
                  'devices': [Office],
                },
              ),
            );
          }
        }
        final Completed = Result(
          Outcome == 'older' ? RequestId - 1 : RequestId,
        );
        await Host.Push(Tester, Completed);
        await Host.Push(Tester, Completed);
        if (Outcome == 'connect' || Outcome == 'instant') {
          expect(Host.Args('connect'), [
            {'id': _Id},
          ]);
        } else {
          expect(Host.Args('connect'), isEmpty);
        }
        if (Outcome == 'pairOnly') {
          await _Tap(Tester, find.text('连接'));
          expect(Host.Args('connect'), [
            {'id': _Id},
          ]);
        }
        await Tester.pumpWidget(const SizedBox.shrink());
      },
      variant: Windows,
    );
  }

  testWidgets(
    'User-initiated paste accepts a spaced relay code and never submits on paste',
    (Tester) async {
      final Host = _Host(
        _View(
          'off',
          Changes: {
            'pairRequestId': 0,
            'devices': [],
            'hub': {'enabled': true, 'online': true},
          },
        ),
      );
      int Reads = 0;
      final Messenger = Tester.binding.defaultBinaryMessenger;
      Messenger.setMockMethodCallHandler(SystemChannels.platform, (Call) async {
        if (Call.method == 'Clipboard.getData') {
          ++Reads;
          return {'text': Reads == 1 ? '' : ' 0427 1836\r\n'};
        }
        return null;
      });
      addTearDown(
        () => Messenger.setMockMethodCallHandler(SystemChannels.platform, null),
      );
      await Host.Start(Tester);
      await _Tap(Tester, find.text('添加设备'));
      expect(Reads, 0);
      await _Tap(Tester, find.text('取消'));
      await _Tap(Tester, find.text('粘贴添加码'));
      expect(Reads, 1);
      expect(find.text('剪贴板没有可粘贴的文本。'), findsOneWidget);
      await _Tap(Tester, find.text('取消'));
      await Tester.sendKeyDownEvent(LogicalKeyboardKey.controlLeft);
      await Tester.sendKeyEvent(LogicalKeyboardKey.keyV);
      await Tester.sendKeyUpEvent(LogicalKeyboardKey.controlLeft);
      await Tester.pumpAndSettle();
      expect(Reads, 2);
      expect(find.text('04271836'), findsOneWidget);
      expect(Host.Args('pair'), isEmpty);
      await Tester.testTextInput.receiveAction(TextInputAction.done);
      await Tester.pumpAndSettle();
      expect((Host.Args('pair').single as Map)['code'], '04271836');
      expect(Host.Args('connect'), isEmpty);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Manual IP remains scoped to a paired computer in advanced network settings',
    (Tester) async {
      final Host = _Host(
        _View(
          'connected',
          Changes: {
            'devices': [
              {..._Office, 'trusted': true, 'hub': false},
            ],
          },
        ),
      );
      await Host.Start(Tester);
      await _Network(Tester);
      expect(find.text('手动 IPv4'), findsNothing);
      await _Tap(Tester, find.text('高级设置'));
      await _Tap(Tester, find.text('手动 IPv4'));
      expect(
        find.byKey(const ValueKey('manual-address-device')),
        findsOneWidget,
      );
      expect(Host.Args('connect'), isEmpty);
    },
    variant: Windows,
  );

  testWidgets(
    'Tailnet toggle waits for the host, never changes reception and recovers from errors',
    (Tester) async {
      final Host = _Host(_View('off'));
      await Host.Start(Tester);
      await _Network(Tester);
      expect(find.text('启用异地访问'), findsOneWidget);
      for (final Name in ['局域网接口', '自建服务', '网络偏好', '打开下载页']) {
        expect(find.text(Name), findsNothing);
      }
      final Pending = Completer<void>();
      Host.OnCall = (Call) async {
        if (Call.method == 'network') await Pending.future;
      };
      await _Tap(Tester, _Toggle);
      expect(find.text('保存中'), findsOneWidget);
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).checked, isFalse);
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).onChanged, isNull);
      expect(Host.Args('network'), [
        {'tailnetEnabled': true},
      ]);
      await Host.Push(Tester, _View('checking'));
      Pending.complete();
      await Tester.pumpAndSettle();
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).checked, isTrue);
      expect(find.text('检查中'), findsOneWidget);
      await Host.Push(Tester, _View('connected'));
      expect(find.textContaining('已发现 1 台电脑'), findsOneWidget);
      expect(find.textContaining('开启「本机接收」'), findsOneWidget);
      expect(find.textContaining('本机可接收异地请求'), findsNothing);
      await Host.Push(Tester, _View('connected', Listening: true));
      expect(find.textContaining('本机可接收异地请求'), findsOneWidget);
      Host.OnCall = (Call) async {
        if (Call.method == 'network')
          throw PlatformException(code: 'workspace', message: '本机网络设置暂时只读。');
      };
      await _Tap(Tester, _Toggle);
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).checked, isTrue);
      expect(find.text('本机网络设置暂时只读。'), findsOneWidget);
      expect(Host.Args('accept'), isEmpty);
      Host.OnCall = null;
      await _Tap(Tester, _Toggle);
      await Host.Push(Tester, _View('off'));
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).checked, isFalse);
      expect(Host.Args('network').last, {'tailnetEnabled': false});
      expect(find.text('本机网络设置暂时只读。'), findsNothing);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Tailnet states show actionable help and need a user click to open the download page',
    (Tester) async {
      final Host = _Host(_View('missing'));
      await Host.Start(Tester);
      await _Network(Tester);
      Tester.view.physicalSize = const Size(500, 410);
      Tester.binding.platformDispatcher.textScaleFactorTestValue = 1.5;
      await Tester.pumpAndSettle();
      expect(Host.Args('openTailscale'), isEmpty);
      await _Tap(Tester, find.text('打开下载页'));
      expect(Host.Args('openTailscale'), [null]);
      for (final (State, Hint) in [
        ('signedOut', '登录并加入'),
        ('stopped', '重新连接'),
        ('starting', '正在连接 Tailscale'),
        ('unavailable', '暂时无法读取 Tailscale'),
        ('blocked', '访问权限'),
        ('routeConflict', 'Clash'),
        ('unknown-future-state', '暂时无法读取 Tailscale'),
      ]) {
        await Host.Push(Tester, _View(State));
        expect(find.textContaining(Hint), findsOneWidget, reason: State);
        expect(find.text('打开下载页'), findsNothing);
        expect(Tester.takeException(), isNull, reason: State);
      }
      expect(Host.Args('openTailscale'), hasLength(1));
      expect(Host.Args('network'), isEmpty);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Advanced network keeps the draft and exposes recovery without changing forced routes',
    (Tester) async {
      final Host = _Host(_View('off'));
      await Host.Start(Tester);
      await _Network(Tester);
      for (final Route in ['relay', 'proxy']) {
        await Host.Push(
          Tester,
          _View(
            'off',
            Changes: {
              'network': {'routeMode': Route},
            },
          ),
        );
        expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).onChanged, isNull);
        expect(find.textContaining('高级设置 → 网络偏好'), findsOneWidget);
        await Host.Push(
          Tester,
          _View(
            'blocked',
            Changes: {
              'network': {'routeMode': Route},
            },
          ),
        );
        expect(
          Tester.widget<fluent.ToggleSwitch>(_Toggle).onChanged,
          isNotNull,
        );
        expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).checked, isTrue);
      }
      await Host.Push(Tester, _View('off'));
      expect(Host.Args('network'), isEmpty);
      await _Tap(Tester, find.text('高级设置'));
      expect(find.text('自建服务'), findsOneWidget);
      expect(find.text('局域网接口'), findsOneWidget);
      await _Tap(Tester, find.text('网络偏好'));
      await _Tap(Tester, find.text('仅中继'));
      await _Tap(Tester, find.text('高级设置'));
      expect(find.text('保存网络偏好'), findsNothing);
      await _Tap(Tester, find.text('高级设置'));
      await _Tap(Tester, find.text('保存网络偏好'));
      expect(Host.Args('network'), [
        {'routeMode': 'relay'},
      ]);
      await _Tap(Tester, find.text('高级设置'));
      await Host.Push(
        Tester,
        _View('off', Changes: {'networkUnavailable': true}),
      );
      expect(find.text('网络偏好'), findsOneWidget);
      expect(Tester.widget<fluent.ToggleSwitch>(_Toggle).onChanged, isNull);
      await Host.Push(Tester, _View('off', Changes: {'networkReadOnly': true}));
      expect(find.text('网络偏好'), findsNothing);
      expect(find.text('重新读取'), findsWidgets);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Tailnet pairing keeps LR1 unchanged, binds the chosen identity and does not grant LAN privileges',
    (Tester) async {
      final Office = {
        ..._Office,
        'trusted': false,
        'trustedLanDirect': true,
        'account': true,
      };
      final Host = _Host(
        _View(
          'connected',
          Changes: {
            'devices': [Office],
          },
        ),
      );
      await Host.Start(Tester);
      expect(find.text('Tailscale 组网'), findsOneWidget);
      expect(find.textContaining('需配对并由对方确认'), findsOneWidget);
      await _Tap(Tester, find.byKey(const ValueKey('device-cover-action')));
      expect(find.text('配对 办公室电脑'), findsOneWidget);
      expect(Host.Args('connect'), isEmpty);
      final Input = find.byKey(const ValueKey('pair-code'));
      await Tester.enterText(Input, '12345678');
      await _Tap(Tester, find.text('核对设备'));
      expect(find.textContaining('请使用 办公室电脑'), findsOneWidget);
      expect(Host.Args('pair'), isEmpty);
      final Code = 'LR1:192.168.1.55:45862:$_Id:${'99' * 32}';
      await Tester.enterText(Input, Code);
      await _Tap(Tester, find.text('核对设备'));
      expect(Host.Args('pair'), [
        {'code': Code, 'tailnetPeer': _Id},
      ]);
      expect(Host.Args('connect'), isEmpty);
      await Host.Push(
        Tester,
        _View(
          'connected',
          Changes: {
            'devices': [_Office],
          },
        ),
      );
      await _Tap(Tester, find.byKey(const ValueKey('device-cover-action')));
      expect(Host.Args('connect'), [
        {'id': _Id},
      ]);
      for (final Route in ['Tailscale 直连', 'Tailscale 中继']) {
        await Host.Push(
          Tester,
          _View(
            'connected',
            Changes: {
              'devices': [_Office],
              'active': true,
              'generation': 9,
              'phase': 'streaming',
              'viewerLink': {'id': _Id, 'route': Route},
            },
          ),
        );
        expect(find.text(Route), findsOneWidget);
        expect(find.text('Tailscale 组网'), findsNothing);
        expect(find.text('尚未连接'), findsNothing);
      }
      await Host.Push(
        Tester,
        _View(
          'connected',
          Changes: {
            'devices': [
              {..._Office, 'tailnet': false, 'address': '192.168.1.55'},
            ],
          },
        ),
      );
      expect(find.text('局域网优先'), findsOneWidget);
      expect(find.text('Tailscale 组网'), findsNothing);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Tailnet discovery counts real responses without adding them to the LAN filter',
    (Tester) async {
      final Host = _Host(
        _View(
          'connected',
          Changes: {
            'devices': [
              _Office,
              {..._Peer, 'nearby': true},
            ],
          },
        ),
      );
      await Host.Start(Tester);
      await _Tap(Tester, find.byKey(const ValueKey('all-devices')));
      expect(find.textContaining('Tailscale 组网'), findsOneWidget);
      expect(find.text('在线 2'), findsOneWidget);
      await _Tap(Tester, find.text('局域网'));
      expect(find.textContaining('Tailscale 组网'), findsNothing);
      expect(find.textContaining('192.0.2.11'), findsOneWidget);
      final Stale = WorkspaceSnapshot(
        _View(
          'connected',
          Changes: {
            'devices': [
              {..._Office, 'nearby': false},
            ],
          },
        ),
      );
      expect(Stale.OnlineDesktops, 0);
      expect(Stale.DesktopDevices.single.Tailnet, isFalse);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );

  testWidgets(
    'Tailnet receiver offers a LAN code only while listening and keeps local approval separate',
    (Tester) async {
      final Host = _Host(
        _View(
          'connected',
          Listening: true,
          Changes: {'canChooseLanCodeDuration': false},
        ),
      );
      await Host.Start(Tester);
      await _Tap(Tester, find.byKey(const ValueKey(1)));
      expect(find.text('自建中继'), findsNothing);
      expect(find.textContaining('Tailscale 首次配对也使用此码'), findsOneWidget);
      expect(find.textContaining('连接仍需授权'), findsOneWidget);
      await _Tap(Tester, find.text('生成局域网添加码'));
      expect(Host.Args('makeCode'), [
        {'public': false},
      ]);
      await Host.Push(Tester, _View('connected', Changes: {'accepting': true}));
      expect(find.textContaining('本机异地接收尚未就绪'), findsOneWidget);
      expect(find.textContaining('Tailscale 首次配对也使用此码'), findsNothing);
      await _Tap(Tester, find.text('网络设置'));
      expect(find.text('启用异地访问'), findsOneWidget);
      expect(Host.Args('accept'), isEmpty);
      await Tester.pumpWidget(const SizedBox.shrink());
    },
    variant: Windows,
  );
}
