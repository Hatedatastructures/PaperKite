import 'dart:async';

import 'package:material_ui/material_ui.dart';

import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/winui3/winui3_controls.dart';

/// 只有可见的设备详情会发起读取。原图、文件名和窗口内容均不进入工作区快照。
class RemoteWallpaper extends StatefulWidget {
  const RemoteWallpaper({
    super.key,
    required this.Model,
    required this.Device,
    required this.View,
    required this.Visible,
    required this.Revision,
  });

  final WorkspaceController Model;
  final RemoteDevice Device;
  final WorkspaceSnapshot View;
  final bool Visible;
  final int Revision;

  bool get Allowed => View.SupportsDeviceWallpaper && Device.SupportsWallpaper;

  // 排除频繁变化的倒计时和会话指标。重新上线、切换路径或主动刷新时重查。
  Object get Source => (
    Model,
    Device.Id,
    Device.Trusted,
    Allowed,
    Visible,
    Revision,
    View.Quality.DataSaver,
    View.Machine,
    View.PersonalControl,
    View.Account?['user'],
    Device.Nearby,
    Device.Address,
    Device.AccountOnline,
    Device.Tailnet,
    View.Network?.RouteMode,
    View.NetworkUnavailable,
    View.Tailnet?.Enabled,
    View.Hub['online'],
    View.Viewing(Device),
  );

  @override
  State<RemoteWallpaper> createState() => _RemoteWallpaperState();
}

class _RemoteWallpaperState extends State<RemoteWallpaper>
    with WidgetsBindingObserver {
  Timer? _Timer;
  int _Ticket = 0;
  bool _Pending = false;

  bool get _Visible =>
      widget.Visible &&
      widget.Allowed &&
      !widget.View.NetworkUnavailable &&
      !const {
        AppLifecycleState.hidden,
        AppLifecycleState.paused,
        AppLifecycleState.detached,
      }.contains(WidgetsBinding.instance.lifecycleState);

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _Schedule();
  }

  @override
  void didUpdateWidget(RemoteWallpaper Old) {
    super.didUpdateWidget(Old);
    if (widget.Source != Old.Source) {
      _Stop(Old);
      _Schedule();
    }
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState StateValue) {
    if (!_Visible) {
      _Stop(widget);
    } else if (_Timer == null && !_Pending) {
      _Schedule();
    }
  }

  void _Stop(RemoteWallpaper Previous) {
    _Timer?.cancel();
    _Timer = null;
    _Ticket++;
    if (_Pending) {
      _Pending = false;
      unawaited(
        Previous.Model.Bridge
            .Command('cancelDeviceWallpaper', {'id': Previous.Device.Id})
            .catchError((Object _) {}),
      );
    }
  }

  void _Schedule([Duration Delay = const Duration(milliseconds: 120)]) {
    if (_Visible) _Timer = Timer(Delay, _Fetch);
  }

  Future<void> _Fetch() async {
    _Timer = null;
    if (!_Visible || _Pending) return;
    _Pending = true;
    final Ticket = ++_Ticket;
    final Id = widget.Device.Id;
    final Model = widget.Model;
    final View = widget.View;
    bool Current() => mounted && Ticket == _Ticket && _Visible;
    bool Received = false;
    try {
      final Data = await Model.Bridge.ReadDeviceWallpaper(
        Id,
        Model.WallpaperTag(Id),
      ).timeout(const Duration(seconds: 85));
      if (!Current() || Data == null) return;
      final Now = Model.View;
      if (Now == null ||
          Now.Account?['user'] != View.Account?['user'] ||
          Now.PersonalControl != View.PersonalControl ||
          Now.Machine != View.Machine)
        return;
      final Previous = Model.WallpaperFor(Id);
      if (Data.length == 1 && Data.first == 1) {
        Received = Previous != null;
        return;
      }
      Model.RememberWallpaper(Id, Data);
      Received = Data.isNotEmpty;
      if (!identical(Previous, Model.WallpaperFor(Id))) setState(() {});
    } on Exception {
      // 暂时离线时保留本设备最后成功的图片，绝不打断连接或弹出权限对话框。
    } finally {
      if (Current()) {
        _Pending = false;
        _Schedule(
          Duration(
            seconds: View.Quality.DataSaver == true
                ? 180
                : Received
                ? 30
                : 90,
          ),
        );
      }
    }
  }

  @override
  void dispose() {
    WidgetsBinding.instance.removeObserver(this);
    _Stop(widget);
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final Data = widget.Allowed
        ? widget.Model.WallpaperFor(widget.Device.Id)
        : null;
    if (Data == null) return const _Placeholder();
    return Image.memory(
      Data,
      key: ValueKey('remote-wallpaper-${widget.Device.Id}'),
      fit: BoxFit.cover,
      filterQuality: FilterQuality.medium,
      gaplessPlayback: true,
      excludeFromSemantics: true,
      errorBuilder: (_, _, _) => const _Placeholder(),
    );
  }
}

class _Placeholder extends StatelessWidget {
  const _Placeholder();
  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    return DecoratedBox(
      key: const ValueKey('wallpaper-placeholder'),
      decoration: BoxDecoration(
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: Dark
              ? const [Color(0xFF233648), Color(0xFF111A22)]
              : const [Color(0xFFBCD2E4), Color(0xFF758FA9)],
        ),
      ),
      child: const Center(
        child: FluentLineIcon(
          WorkspaceSymbols.Monitor,
          SizeValue: 52,
          ColorValue: Colors.white60,
          Disabled: true,
        ),
      ),
    );
  }
}
