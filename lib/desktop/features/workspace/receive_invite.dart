import 'dart:async';

import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';

/// 只处理本次用户手势。命令成功和本地监听已就绪可能以任意顺序到达。
/// 页面切换、关闭接收、权限变化会取消后半步，绝不重发开启或制码命令。
class ReceiveInvite {
  ReceiveInvite(this.Model);

  final WorkspaceController Model;
  final _Listening = Completer<void>();
  bool _Cancelled = false;

  static bool Available(WorkspaceSnapshot View) =>
      View.LanListening != null &&
      View.SupportsHosting &&
      View.ReceiverStateAvailable &&
      View.CanManageReceiver &&
      !View.InstalledReception &&
      !View.PersonalControl &&
      !View.NetworkReadOnly &&
      !View.NetworkUnavailable &&
      !View.InterfaceReadOnly &&
      !View.InterfaceNeedsSetup &&
      !View.RelayOnly &&
      !View.LanPairingRestricted &&
      (View.Hub['enabled'] != true || View.Network?.RouteMode == 'lan') &&
      View.CanConnect &&
      View.PairingCode.isEmpty &&
      !View.PairingCodePending;

  void Cancel() {
    _Cancelled = true;
    if (!_Listening.isCompleted) _Listening.complete();
  }

  Future<void> Start() async {
    final Initial = Model.View;
    if (Initial == null ||
        !Available(Initial) ||
        Initial.Accepting ||
        Model.Busy('accept') ||
        Model.Busy('code'))
      return;
    final Address = Model.SelectedInterface;
    void Observe() {
      final Current = Model.View;
      if (_Cancelled ||
          Current == null ||
          Model.ConnectionIssue != null ||
          !Available(Current) ||
          Model.Busy('code') ||
          Current.ReceiverManaged != Initial.ReceiverManaged ||
          Current.Machine != Initial.Machine ||
          Current.Network?.RouteMode != Initial.Network?.RouteMode ||
          Current.Tailnet?.Enabled != Initial.Tailnet?.Enabled) {
        Cancel();
        return;
      }
      final Ready = Current.Accepting && Current.LanListening == true;
      if (_Listening.isCompleted && !Ready) {
        Cancel();
      } else if (Ready && !_Listening.isCompleted) {
        _Listening.complete();
      }
    }

    Model.addListener(Observe);
    try {
      await Model.Run('accept', 'accept', {
        'enabled': true,
        'interface': Address,
      });
      if (_Cancelled || Model.Issue('accept') != null) return;
      Observe();
      await _Listening.future.timeout(const Duration(seconds: 5));
      Observe();
    } on TimeoutException {
      Cancel();
      Model.Report('code', '尚未确认本机接收已就绪。请检查接收开关，开启后可手动生成添加码。');
    } finally {
      Model.removeListener(Observe);
    }
    if (_Cancelled) return;
    await Model.Run('code', 'makeCode', {
      'public': false,
      'durationSeconds': 120,
      'reusable': false,
    });
  }
}
