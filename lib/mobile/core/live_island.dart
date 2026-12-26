import 'dart:async';

import 'package:material_ui/material_ui.dart';

import 'native_bridges.dart';

/// 系统实况通知任务类型（严格通过系统官方 Live Updates 接口呈现，不自绘悬浮窗）。
enum LiveIslandKind { Reconnecting, Session, Transfer, Terminal }

/// 单条系统实况活动快照。
class LiveIslandItem {
  const LiveIslandItem({
    required this.Id,
    required this.Kind,
    required this.Title,
    required this.Body,
    required this.ShortText,
    this.Progress = -1,
    this.Max = 100,
    required this.StartedAtMs,
    this.ShowChronometer = false,
    this.PrimaryLabel = '回到画面',
    this.SecondaryLabel = '断开连接',
    this.DeepLink = 'lanremote://live',
    this.OnPrimary,
    this.OnSecondary,
  });

  final String Id;
  final LiveIslandKind Kind;
  final String Title;
  final String Body;
  final String ShortText;
  final int Progress;
  final int Max;
  final int StartedAtMs;
  final bool ShowChronometer;
  final String PrimaryLabel;
  final String SecondaryLabel;
  final String DeepLink;
  final VoidCallback? OnPrimary;
  final VoidCallback? OnSecondary;

  int get Priority => switch (Kind) {
    LiveIslandKind.Reconnecting => 4,
    LiveIslandKind.Session => 3,
    LiveIslandKind.Transfer => 2,
    LiveIslandKind.Terminal => 1,
  };

  String get WireKindName => switch (Kind) {
    LiveIslandKind.Reconnecting => 'reconnecting',
    LiveIslandKind.Session => 'session',
    LiveIslandKind.Transfer => 'transfer',
    LiveIslandKind.Terminal => 'terminal',
  };
}

/// 全局系统实况通知状态机：
/// 自动按优先级挑选主实况任务（重连 > 远控会话 > 文件传输 > 终端任务），
/// 直接调用 Android 16 官方 Live Updates 接口（Android 14/15 优雅降级为系统常驻实况卡片与前台保活）。
class LiveIslandController extends ChangeNotifier {
  LiveIslandController._() {
    TaskNotificationBridge.RegisterLiveActionHandler(_HandleNativeAction);
  }

  static final LiveIslandController Instance = LiveIslandController._();

  final _Items = <String, LiveIslandItem>{};
  Timer? _DemoTimer;
  String? _LastSyncedSignature;
  bool _NotificationsEnabled = true;

  bool get NotificationsEnabled => _NotificationsEnabled;
  bool get Testing => _Items.containsKey('live_test');

  /// 暂停系统提醒时仍跟踪任务，重新开启后可以恢复最新进度。
  void SetNotificationsEnabled(bool Enabled) {
    if (Enabled == _NotificationsEnabled) return;
    _NotificationsEnabled = Enabled;
    if (!Enabled) StopSystemNotificationTest();
    _SyncNative();
    notifyListeners();
  }

  bool get HasActive => _Items.isNotEmpty;
  int get ActiveCount => _Items.length;

  LiveIslandItem? get Active {
    if (_Items.isEmpty) return null;
    LiveIslandItem? Best;
    for (final Item in _Items.values) {
      if (Best == null || Item.Priority > Best.Priority) {
        Best = Item;
      }
    }
    return Best;
  }

  void Upsert(LiveIslandItem Item, {bool SyncNative = true}) {
    if (Item.Id != 'live_test' && Testing) {
      _DemoTimer?.cancel();
      _DemoTimer = null;
      _Items.remove('live_test');
    }
    _Items[Item.Id] = Item;
    notifyListeners();
    if (SyncNative) _SyncNative();
  }

  void Remove(String Id, {bool SyncNative = true}) {
    final Removed = _Items.remove(Id);
    if (Removed == null) return;
    notifyListeners();
    if (SyncNative) _SyncNative();
  }

  void ClearAll({bool SyncNative = true}) {
    _DemoTimer?.cancel();
    _DemoTimer = null;
    if (_Items.isEmpty) return;
    _Items.clear();
    notifyListeners();
    if (SyncNative) _SyncNative();
  }

  void _HandleNativeAction(String Action, String Id) {
    // 已结束的预览和旧通知不能对当前会话执行「断开」。
    if (!_NotificationsEnabled) return;
    final Target = Id.isEmpty ? Active : _Items[Id];
    if (Target == null) return;
    if (Action == 'disconnect' || Action == 'cancel') {
      Target.OnSecondary?.call();
      Remove(Target.Id, SyncNative: true);
    } else if (Action == 'open') {
      Target.OnPrimary?.call();
    }
  }

  void _SyncNative() {
    final Current = _NotificationsEnabled ? Active : null;
    if (Current == null) {
      if (_LastSyncedSignature != null) {
        _LastSyncedSignature = null;
        unawaited(TaskNotificationBridge.StopLiveActivity());
      }
      return;
    }
    unawaited(_Publish(Current));
  }

  Future<bool> _Publish(LiveIslandItem Current) async {
    final Sig =
        '${Current.Id}|${Current.WireKindName}|${Current.Title}|${Current.Body}|${Current.ShortText}|${Current.Progress}/${Current.Max}';
    if (Sig == _LastSyncedSignature) return true;
    _LastSyncedSignature = Sig;
    final Accepted = await TaskNotificationBridge.UpdateLiveActivity(
      Id: Current.Id,
      Kind: Current.WireKindName,
      Title: Current.Title,
      Body: Current.Body,
      ShortText: Current.ShortText,
      Progress: Current.Progress,
      Max: Current.Max,
      StartedAtMs: Current.StartedAtMs,
      ShowChronometer: Current.ShowChronometer,
      PrimaryLabel: Current.PrimaryLabel,
      SecondaryLabel: Current.SecondaryLabel,
      DeepLink: Current.DeepLink,
    );
    if (!Accepted && _LastSyncedSignature == Sig) _LastSyncedSignature = null;
    return Accepted;
  }

  /// 测试只在没有真实任务时运行，首条消息被系统拒绝时立即结束。
  Future<bool> StartSystemNotificationTest() async {
    if (!_NotificationsEnabled || HasActive) return false;
    _DemoTimer?.cancel();
    final Started = DateTime.now().millisecondsSinceEpoch;
    final Demo = LiveIslandItem(
      Id: 'live_test',
      Kind: LiveIslandKind.Session,
      Title: '纸鸢 · 通知测试',
      Body: '远控计时预览',
      ShortText: '测试',
      StartedAtMs: Started,
      ShowChronometer: true,
      PrimaryLabel: '返回纸鸢',
      SecondaryLabel: '结束测试',
      OnSecondary: StopSystemNotificationTest,
    );
    Upsert(Demo, SyncNative: false);
    final Accepted = await _Publish(Demo);
    if (!identical(_Items[Demo.Id], Demo)) return false;
    if (!Accepted) {
      StopSystemNotificationTest();
      return false;
    }
    _DemoTimer = Timer.periodic(const Duration(milliseconds: 1500), (
      TimerValue,
    ) {
      if (TimerValue.tick >= 4) {
        StopSystemNotificationTest();
        return;
      }
      final Percent = TimerValue.tick * 30;
      Upsert(
        LiveIslandItem(
          Id: Demo.Id,
          Kind: LiveIslandKind.Transfer,
          Title: Demo.Title,
          Body: '传输进度预览 · $Percent%',
          ShortText: '$Percent%',
          Progress: Percent,
          StartedAtMs: Started,
          PrimaryLabel: Demo.PrimaryLabel,
          SecondaryLabel: Demo.SecondaryLabel,
          OnSecondary: StopSystemNotificationTest,
        ),
      );
    });
    return true;
  }

  void StopSystemNotificationTest() {
    _DemoTimer?.cancel();
    _DemoTimer = null;
    Remove('live_test');
  }
}
