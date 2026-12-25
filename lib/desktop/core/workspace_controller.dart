import 'dart:async';

import 'package:crypto/crypto.dart' show sha256;
import 'package:flutter/foundation.dart';
import 'package:flutter/painting.dart' show MemoryImage;
import 'package:flutter/services.dart';

import 'device_hardware.dart';
import 'workspace.dart';

String CommandMessage(Object Error) {
  if (Error is FormatException || Error is TypeError || Error is RangeError) {
    return '设备状态不完整，请重试。若仍无法读取，请确认界面和接收服务版本一致。';
  }
  if (Error is TimeoutException) return '读取设备状态超时，请重试。';
  if (Error is MissingPluginException) return '此版本尚未提供这项功能。';
  if (Error is PlatformException && Error.message?.trim().isNotEmpty == true) {
    return Error.message!.trim();
  }
  return '操作未完成，请重试。';
}

class WorkspaceController extends ChangeNotifier {
  WorkspaceController(this.Bridge);

  final Workspace Bridge;
  WorkspaceSnapshot? View;
  String? ConnectionIssue;
  bool InstalledReceiverAvailableOnError = false;
  bool CanUsePersonalWorkspace = false;
  Timer? _RetryReceiver;
  Timer? _FirstUpdate, _RetryUpdates;
  int _StreamFailures = 0;
  int _ServiceFailures = 0;
  DateTime? _WaitingSince;
  String? SelectedInterface;
  StreamSubscription<dynamic>? _Events;
  int _EventCount = 0;
  int _ReadTicket = 0;
  bool _Disposed = false;
  final _Busy = <String>{};
  final _Issues = <String, String>{};
  final _Hardware = <String, DeviceHardware>{};
  final _Wallpapers = <String, ({Uint8List Data, String Tag})>{};
  int WallpaperRevision = 0;

  Uint8List? WallpaperFor(String Id) => _Wallpapers[Id]?.Data;
  String? WallpaperTag(String Id) => _Wallpapers[Id]?.Tag;

  /// 显示的数值来自已验证的图片，避免把封面控件大小误当作远端原始尺寸。
  String? WallpaperSize(String Id) {
    final Data = WallpaperFor(Id);
    if (Data == null || Data.length < 24) return null;
    final Header = ByteData.sublistView(Data);
    String Label(int W, int H) {
      if (W == 16 && H == 16) return '纯色背景';
      if (W < 900 || H < 500) return '$W × $H 像素 · 请检查原图或被控端版本';
      return '$W × $H 像素';
    }

    if (Header.getUint32(0) == 0x89504e47) {
      return Label(Header.getUint32(16), Header.getUint32(20));
    }
    if (Header.getUint16(0) != 0xffd8) return null;
    var Offset = 2;
    while (Offset + 9 <= Data.length && Data[Offset] == 0xff) {
      final Marker = Data[Offset + 1];
      if (Marker == 0xc0 || Marker == 0xc1 || Marker == 0xc2) {
        return Label(
          Header.getUint16(Offset + 7),
          Header.getUint16(Offset + 5),
        );
      }
      if (Marker == 0xda || Marker == 0xd9) break;
      final Length = Header.getUint16(Offset + 2);
      if (Length < 2) break;
      Offset += 2 + Length;
    }
    return null;
  }

  void _ForgetWallpaper(String Id) {
    final Old = _Wallpapers.remove(Id);
    if (Old != null) unawaited(MemoryImage(Old.Data).evict());
  }

  /// 仅在当前工作区的内存里保留至多 12 张已验证壁纸。空响应撤掉已失效的预览。
  void RememberWallpaper(String Id, Uint8List Data) {
    if (_Disposed ||
        View?.SupportsDeviceWallpaper != true ||
        View?.Devices.any((D) => D.Id == Id && D.SupportsWallpaper) != true)
      return;
    if (listEquals(WallpaperFor(Id), Data)) return;
    _ForgetWallpaper(Id);
    if (Data.isEmpty || Data.length > 8 * 1024 * 1024) return;
    var Total = _Wallpapers.values.fold<int>(
      Data.length,
      (Sum, Image) => Sum + Image.Data.length,
    );
    while (_Wallpapers.length >= 12 || Total > 24 * 1024 * 1024) {
      Total -= _Wallpapers.values.first.Data.length;
      _ForgetWallpaper(_Wallpapers.keys.first);
    }
    _Wallpapers[Id] = (Data: Data, Tag: sha256.convert(Data).toString());
  }

  DeviceHardware? HardwareFor(String Id) => _Hardware[Id];

  void RememberHardware(String Id, DeviceHardware Info) {
    if (!_Disposed &&
        View?.Devices.any((D) => D.Id == Id && D.SupportsHardware) == true) {
      _Hardware[Id] = Info;
    }
  }

  bool Busy(String Area) => _Busy.contains(Area);
  String? Issue(String Area) => _Issues[Area];

  Future<Fields?> QueryMap(String Method, [Fields? Arguments]) =>
      Bridge.QueryMap(Method, Arguments);

  bool get HasDeviceIssues => _Issues.keys.any(
    (Area) => Area.startsWith('device-') || Area.startsWith('phoneActivate-'),
  );

  bool CanStartConnection(WorkspaceSnapshot Snapshot, RemoteDevice Device) =>
      Snapshot.CanConnect &&
      !Busy('device-${Device.Id}') &&
      (!Device.Account || Device.CanOpen);

  void Report(String Area, String? Issue) {
    if (_Disposed) return;
    if (Issue == null) {
      _Issues.remove(Area);
    } else {
      _Issues[Area] = Issue;
    }
    notifyListeners();
  }

  Future<void> Refresh() async {
    if (_Disposed) return;
    _RetryReceiver?.cancel();
    final Ticket = ++_ReadTicket;
    final Before = _EventCount;
    bool Current() =>
        !_Disposed && Ticket == _ReadTicket && Before == _EventCount;
    try {
      final Next = await Bridge.SnapshotValue().timeout(
        const Duration(seconds: 12),
      );
      if (!Current()) return;
      // A legacy MethodChannel-only bridge has no stream to activate.
      if (Next.SupportsEvents && _Events == null) _Subscribe();
      _Accept(Next);
    } catch (Error) {
      if (Error is! Exception && Error is! TypeError && Error is! RangeError)
        rethrow;
      if (Current()) {
        if (View == null &&
            Error is PlatformException &&
            (Error.code == 'receiverPending' ||
                Error.code == 'receiverUnavailable')) {
          final Pending = Error.code == 'receiverPending';
          _WaitingSince ??= DateTime.now();
          if (!Pending) _ServiceFailures++;
          if (_ServiceFailures >= 3 ||
              DateTime.now().difference(_WaitingSince!).inSeconds >= 4) {
            CanUsePersonalWorkspace = CanUsePersonalWorkspace || !Pending;
            ConnectionIssue = CanUsePersonalWorkspace
                ? '正在重连本机接收服务。可先使用个人设备列表，原配对和接收设置会保留。'
                : '本机接收服务启动较慢，正在重新连接。';
            notifyListeners();
          }
          // 管道查询在宿主后台进行。首帧不阻塞，服务迟到时无需退出托盘。
          final Delay = Pending
              ? 120
              : _ServiceFailures < 4
              ? 650
              : _ServiceFailures < 10
              ? 2000
              : 10000;
          _RetryReceiver = Timer(Duration(milliseconds: Delay), () {
            if (Current() && !Busy('personal')) unawaited(Refresh());
          });
          return;
        }
        CanUsePersonalWorkspace = false;
        final Details = Error is PlatformException ? Error.details : null;
        InstalledReceiverAvailableOnError =
            Details is Map && Details['installedReceiverAvailable'] == true;
        ConnectionIssue = Error is MissingPluginException
            ? '此系统的远控服务尚未接入。'
            : CommandMessage(Error);
        notifyListeners();
      }
    }
  }

  Future<void> UsePersonalWorkspace() async {
    if (!CanUsePersonalWorkspace || View != null || !_Busy.add('personal'))
      return;
    _RetryReceiver?.cancel();
    ++_ReadTicket;
    notifyListeners();
    try {
      await Bridge.Command(
        'usePersonalWorkspace',
      ).timeout(const Duration(seconds: 12));
    } on Exception catch (Error) {
      if (!_Disposed) ConnectionIssue = CommandMessage(Error);
    } finally {
      _Busy.remove('personal');
      if (!_Disposed) await Refresh();
    }
  }

  void _Subscribe() {
    _RetryUpdates?.cancel();
    // 宿主订阅成功会立即推送一份快照。静默激活失败并不会触发流的 onError。
    _FirstUpdate = Timer(const Duration(seconds: 5), _UpdatesInterrupted);
    _Events = Workspace.Events.receiveBroadcastStream()
        .map((Data) => WorkspaceSnapshot(Data as Fields))
        .listen(
          (Next) {
            if (_Disposed) return;
            _FirstUpdate?.cancel();
            _RetryUpdates?.cancel();
            _StreamFailures = 0;
            ++_EventCount;
            _Accept(Next);
          },
          onError: (Object Error) {
            if (_Disposed) return;
            ConnectionIssue = CommandMessage(Error);
            notifyListeners();
            _RetryUpdates?.cancel();
            _RetryUpdates = Timer(
              const Duration(seconds: 2),
              _UpdatesInterrupted,
            );
          },
          onDone: _UpdatesInterrupted,
        );
  }

  void _UpdatesInterrupted() {
    if (_Disposed || _Events == null) return;
    _FirstUpdate?.cancel();
    _RetryUpdates?.cancel();
    unawaited(_Events?.cancel());
    _Events = null;
    ConnectionIssue = '设备状态更新已中断，正在重新连接。';
    notifyListeners();
    _RetryUpdates = Timer(Duration(seconds: ++_StreamFailures < 4 ? 1 : 8), () {
      if (!_Disposed && _Events == null) unawaited(Refresh());
    });
  }

  void _Accept(WorkspaceSnapshot Next) {
    _RetryReceiver?.cancel();
    _WaitingSince = null;
    _ServiceFailures = 0;
    CanUsePersonalWorkspace = false;
    final Previous = View;
    final ChangedUser =
        Previous?.Account?['user'] != Next.Account?['user'] ||
        Previous?.PersonalControl != Next.PersonalControl ||
        Previous?.Machine != Next.Machine;
    if (ChangedUser || !Next.SupportsDeviceWallpaper) {
      for (final Id in _Wallpapers.keys.toList()) {
        _ForgetWallpaper(Id);
      }
    } else if (_Wallpapers.isNotEmpty) {
      final Trusted = Next.Devices.where(
        (D) => D.SupportsWallpaper,
      ).map((D) => D.Id).toSet();
      for (final Id
          in _Wallpapers.keys.where((Id) => !Trusted.contains(Id)).toList()) {
        _ForgetWallpaper(Id);
      }
    }
    if (ChangedUser) {
      _Hardware.clear();
    } else if (_Hardware.isNotEmpty) {
      final Trusted = Next.Devices.where(
        (D) => D.SupportsHardware,
      ).map((D) => D.Id).toSet();
      _Hardware.removeWhere((Id, _) => !Trusted.contains(Id));
    }
    if (Previous?.Generation != Next.Generation ||
        Previous?.Active != Next.Active) {
      _Issues.remove('session');
      _Issues.remove('file');
      _Issues.remove('clipboard');
      _Issues.remove('audio');
    }
    if (Previous?.File.Id != Next.File.Id) _Issues.remove('file');
    if (Previous?.Approval?['id'] != Next.Approval?['id'])
      _Issues.remove('approval');
    if (Next.Accepting || !Next.Interfaces.contains(SelectedInterface)) {
      SelectedInterface = Next.Interface;
    }
    View = Next;
    ConnectionIssue = null;
    InstalledReceiverAvailableOnError = false;
    notifyListeners();
  }

  void ChooseInterface(String? Address) {
    SelectedInterface = Address;
    notifyListeners();
  }

  // Dialogs keep their draft and display the returned error next to its fields.
  Future<String?> Submit(String Name, [Fields? Data]) async {
    try {
      final Operation = Bridge.Command(Name, Data);
      // 需要用户选择文件、确认驱动安装的命令不能给交互窗口强加倒计时。
      if (const {
        'installVirtualDisplay',
        'sendFile',
        'receiveFile',
      }.contains(Name)) {
        await Operation;
      } else {
        await Operation.timeout(
          Duration(seconds: Name == 'joinRelay' ? 60 : 20),
        );
      }
      if (!_Disposed && (_Events == null || Name == 'reloadPreferences'))
        await Refresh();
      return null;
    } on TimeoutException {
      if (!_Disposed) unawaited(Refresh());
      return '操作结果尚未确认。请先核对当前状态，再决定是否重试。';
    } on TypeError catch (Error) {
      return CommandMessage(Error);
    } on Exception catch (Error) {
      return CommandMessage(Error);
    }
  }

  Future<void> Run(String Area, String Name, [Fields? Data]) async {
    if (_Disposed || !_Busy.add(Area)) return;
    if (Name == 'discover') WallpaperRevision++;
    _Issues.remove(Area);
    notifyListeners();
    try {
      final Error = await Submit(Name, Data);
      if (Error != null && !_Disposed) _Issues[Area] = Error;
    } finally {
      _Busy.remove(Area);
      if (!_Disposed) notifyListeners();
    }
  }

  @override
  void dispose() {
    _Disposed = true;
    _FirstUpdate?.cancel();
    _RetryUpdates?.cancel();
    _RetryReceiver?.cancel();
    _Hardware.clear();
    for (final Id in _Wallpapers.keys.toList()) {
      _ForgetWallpaper(Id);
    }
    unawaited(_Events?.cancel());
    super.dispose();
  }
}
