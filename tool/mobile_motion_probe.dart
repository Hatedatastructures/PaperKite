// 独立的 Android Release 实机探针。只使用内存设备，不启动局域网发现。
import 'dart:async';
import 'dart:convert';
import 'dart:developer' show Timeline;
import 'dart:ui' as ui;

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/mobile/core/device_directory.dart';
import 'package:paperkite_workspace/mobile/core/device_identity.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/device/device_detail_page.dart';
import 'package:paperkite_workspace/mobile/home/mobile_home.dart';
import 'package:paperkite_workspace/mobile/motion/tab_bar.dart';
import 'package:paperkite_workspace/mobile/settings/account_page.dart';
import 'package:paperkite_workspace/mobile/settings/relay_page.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';

final _Peers = [
  for (var I = 1; I <= 16; ++I)
    PairedDevice(
      '测试电脑 $I',
      '192.0.2.$I',
      45861,
      I.toRadixString(16).padLeft(64, '0'),
    ),
];

class _ProbeStore extends MobileStore {
  final _Data = <String, String>{
    'identity': jsonEncode({'certificate': 'fixture', 'key': 'fixture'}),
    'devices': jsonEncode([for (final Peer in _Peers) Peer.ToJson()]),
    'preferences': jsonEncode({'haptics': false}),
  };
  @override
  Future<String?> Read(String Key) async => _Data[Key];
  @override
  Future<void> Write(String Key, String Value) async {
    _Data[Key] = Value;
  }

  @override
  Future<void> UpdateMap(
    String Key,
    void Function(Map<String, dynamic>) Apply,
  ) async {
    final Data = jsonDecode(_Data[Key] ?? '{}') as Map<String, dynamic>;
    Apply(Data);
    _Data[Key] = jsonEncode(Data);
  }
}

void main() async {
  WidgetsFlutterBinding.ensureInitialized();
  await SystemChrome.setEnabledSystemUIMode(SystemUiMode.edgeToEdge);
  final Directory = DeviceDirectory();
  for (final (Index, Peer) in _Peers.indexed) {
    Directory.SetOnline(Peer.Fingerprint, Index < 9);
    Directory.HostSpecs[Peer.Fingerprint] = const HostHardwareInfo(
      Os: 'Windows 11',
    );
  }
  final Probe = _Probe();
  WidgetsBinding.instance.addTimingsCallback(Probe.Frames.addAll);
  runApp(
    MaterialApp(
      debugShowCheckedModeBanner: false,
      scrollBehavior: const ColorOsScrollBehavior(),
      theme: BuildColorOsTheme(Brightness.light),
      home: MobileHome(
        LockedOnLeave: false,
        ToggleLock: () async => '测量期间不更改安全设置',
        CreateDirectory: () => Directory,
        Store: _ProbeStore(),
        DiscoverNearby: false,
      ),
    ),
  );
  try {
    await Probe.Run();
  } catch (Error, Stack) {
    print(
      'PKMOTION error $Error ${Stack.toString().split('\n').take(3).join(' ')}',
    );
  } finally {
    WidgetsBinding.instance.removeTimingsCallback(Probe.Frames.addAll);
  }
}

class _Probe {
  final Frames = <ui.FrameTiming>[];
  final _Samples = <String, List<int>>{};
  final _Binding = WidgetsBinding.instance;
  int _Pointer = 100;
  ui.FlutterView get _View => _Binding.platformDispatcher.views.first;

  Element? _Find(bool Function(Widget) Match) {
    Element? Result;
    void Visit(Element Node) {
      if (Result != null) return;
      if (Match(Node.widget)) {
        Result = Node;
        return;
      }
      Node.visitChildElements(Visit);
    }

    Visit(_Binding.rootElement!);
    return Result;
  }

  Future<void> _Tap(String Target, {String? Group}) async {
    if (_Binding.lifecycleState != AppLifecycleState.resumed)
      throw StateError('not in foreground');
    final ElementValue = _Find(
      (W) =>
          W.key == ValueKey(Target) ||
          W is LiquidGlassTabSlot && W.Item.Label == Target ||
          W is IconButton && Target == '更多设备信息' && W.tooltip == Target ||
          W is Text &&
              (Target == '自建中继服务' || Target == '本机证书指纹' || Target == '关闭') &&
              W.data == Target,
    );
    final Box = ElementValue?.findRenderObject();
    if (Box is! RenderBox || !Box.hasSize) throw StateError('missing $Target');
    final Point = Box.localToGlobal(Box.size.center(Offset.zero));
    final Pointer = _Pointer++;
    _Binding.handlePointerEvent(
      PointerDownEvent(
        pointer: Pointer,
        position: Point,
        timeStamp: Duration(microseconds: Timeline.now),
      ),
    );
    await Future<void>.delayed(const Duration(milliseconds: 42));
    final Start = Timeline.now;
    _Binding.handlePointerEvent(
      PointerUpEvent(
        pointer: Pointer,
        position: Point,
        timeStamp: Duration(microseconds: Start),
      ),
    );
    if (Group != null) (_Samples[Group] ??= []).add(Start);
    await Future<void>.delayed(const Duration(milliseconds: 430));
  }

  Future<void> Run() async {
    await Future<void>.delayed(const Duration(milliseconds: 2200));
    final Window = _View.physicalSize / _View.devicePixelRatio;
    print(
      'PKMOTION start ${_View.display.refreshRate}Hz ${Window.width}x${Window.height} ${_View.physicalSize.width}x${_View.physicalSize.height}',
    );
    if (Window.width < 840 || Window.width <= Window.height)
      throw StateError('use a landscape tablet');
    for (var I = 0; I < 5; I++) {
      for (final Name in ['远程协助', '我的', '我的设备']) {
        await _Tap(Name, Group: I == 0 ? null : 'tabs');
        if (_Find(
              (W) =>
                  W is LiquidGlassTabBar &&
                  W.Items[W.SelectedIndex].Label == Name,
            ) ==
            null)
          throw StateError('tab $Name');
      }
    }
    await _Tap('我的');
    await _Tap('tablet-mode-switch');
    await _Tap('profile-devices');
    for (var I = 0; I < 14; I++) {
      final Id = _Peers[1 - I % 2].Fingerprint;
      await _Tap('workbench-peer-$Id', Group: I < 2 ? null : 'peers');
      if (_Find((W) => W.key == ValueKey('workbench-panel-$Id')) == null)
        throw StateError('wrong peer');
    }
    for (var I = 0; I < 7; ++I) {
      await _Tap('更多设备信息', Group: I == 0 ? null : 'drawerOpen');
      if (_Find((W) => W is DeviceDetailPage) == null)
        throw StateError('drawer did not open');
      await _Tap('关闭', Group: I == 0 ? null : 'drawerClose');
      if (_Find((W) => W is DeviceDetailPage) != null)
        throw StateError('drawer did not close');
    }
    await _Tap('workbench-nav-2');
    for (var I = 0; I < 14; I++) {
      final Relay = I.isEven;
      await _Tap(Relay ? '自建中继服务' : '本机证书指纹', Group: I < 2 ? null : 'settings');
      if (_Find((W) => Relay ? W is RelayPage : W is FingerprintPage) == null)
        throw StateError('wrong section');
    }
    // Release 帧计时按批次回传。显式提交一个尾帧以等候最后一个批次。
    await Future<void>.delayed(const Duration(milliseconds: 1200));
    _Binding.scheduleFrame();
    await Future<void>.delayed(const Duration(milliseconds: 1150));
    for (final Group in _Samples.entries) {
      _Report(Group.key, Group.value);
    }
    print('PKMOTION done ${Frames.length}');
  }

  void _Report(String Group, List<int> Starts) {
    final Hz = _View.display.refreshRate;
    final Budget = 1000000 / Hz;
    final Build = <int>[], Raster = <int>[], Intervals = <int>[];
    var Over = 0, Active = 0;
    for (final Start in Starts) {
      int? Last;
      for (final Frame in Frames) {
        final Time = Frame.timestampInMicroseconds(ui.FramePhase.buildStart);
        if (Time < Start || Time >= Start + 180000) continue;
        final Vsync = Frame.timestampInMicroseconds(ui.FramePhase.vsyncStart);
        if (Last != null) {
          Intervals.add(Vsync - Last);
        } else {
          Active++;
        }
        Last = Vsync;
        Build.add(Frame.buildDuration.inMicroseconds);
        Raster.add(Frame.rasterDuration.inMicroseconds);
        if (Build.last > Budget || Raster.last > Budget) Over++;
      }
    }
    double P95(List<int> Values) {
      if (Values.isEmpty) return 0;
      Values.sort();
      return Values[(Values.length * .95).ceil() - 1] / 1000;
    }

    final Span = Intervals.fold(0, (A, B) => A + B);
    final Result = {
      'scene': Group,
      'hz': Hz,
      'actions': Starts.length,
      'active': Active,
      'startsUs': Starts,
      'frames': Build.length,
      'intervals': Intervals.length,
      'spanUs': Span,
      'fps': Span > 0 ? Intervals.length * 1000000 / Span : 0,
      'buildP95ms': P95(Build),
      'rasterP95ms': P95(Raster),
      'overBudget': Over,
      'gapP95ms': P95(Intervals),
      'longGaps': Intervals.where((T) => T > Budget * 1.5).length,
    };
    print('PKMOTION ${jsonEncode(Result)}');
  }
}
