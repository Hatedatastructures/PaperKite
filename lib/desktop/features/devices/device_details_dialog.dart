import 'dart:async';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../core/device_hardware.dart';
import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/winui3/winui3_controls.dart';
import 'connection_records.dart';
import 'windows_rdp.dart';

/// 打开详情才查询。关闭、撤销信任或收到新授权请求时，不再接收该次结果。
class DeviceDetailsDialog extends StatefulWidget {
  const DeviceDetailsDialog({
    super.key,
    required this.Model,
    required this.Device,
  });

  final WorkspaceController Model;
  final RemoteDevice Device;

  @override
  State<DeviceDetailsDialog> createState() => _DeviceDetailsDialogState();
}

class _DeviceDetailsDialogState extends State<DeviceDetailsDialog> {
  final _Scroll = ScrollController();
  bool _Reading = false;
  bool _Closed = false;
  bool _ShowFingerprint = false;
  bool _Connections = false;
  Object? _AccountAtOpen;
  String? _Issue;
  String? _WindowsRdpIssue;
  bool _WindowsRdpStarting = false;
  String get _Id => widget.Device.Id;
  RemoteDevice? get _Device =>
      widget.Model.View?.Devices.where((Item) => Item.Id == _Id).firstOrNull;

  @override
  void initState() {
    super.initState();
    _AccountAtOpen = widget.Model.View?.Account?['user'];
    widget.Model.addListener(_Changed);
    final Current = _Device;
    if (Current == null ||
        widget.Model.View?.Approval != null ||
        (widget.Device.Trusted && !Current.Trusted)) {
      _Changed();
    } else if (Current.SupportsHardware) {
      // 已配对的本地设备可能仅剩历史地址，不自动拨号；保留手动尝试入口。
      if (!Current.Nearby && !Current.Hub && !Current.AccountOnline) {
        _Issue = '未在附近发现这台电脑。确认对方在线后可重试。';
      } else {
        unawaited(_Read());
      }
    }
  }

  void _Changed() {
    if (!mounted || _Closed) return;
    final Current = _Device;
    if (Current == null ||
        (widget.Device.Trusted && !Current.Trusted) ||
        widget.Model.View?.Account?['user'] != _AccountAtOpen ||
        widget.Model.View?.Approval != null) {
      _CloseRequest();
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted && ModalRoute.of(context)?.isCurrent == true)
          Navigator.pop(context);
      });
    }
    setState(() {});
  }

  Future<void> _Cancel() async {
    try {
      await widget.Model.Bridge.Command('cancelDeviceHardware', {'id': _Id});
    } on Exception {
      // 已关闭的面板不显示旧版宿主缺少取消入口的错误。
    }
  }

  void _CloseRequest() {
    if (_Closed) return;
    _Closed = true;
    if (_Reading || _WindowsRdpStarting) unawaited(_Cancel());
  }

  @override
  void dispose() {
    widget.Model.removeListener(_Changed);
    _CloseRequest();
    _Scroll.dispose();
    super.dispose();
  }

  Future<void> _Read() async {
    if (_Closed ||
        _Reading ||
        _WindowsRdpStarting ||
        _Device?.SupportsHardware != true)
      return;
    if (widget.Model.View?.NetworkUnavailable == true) {
      setState(() => _Issue = '请先在设置中确认网络偏好。');
      return;
    }
    setState(() {
      _Reading = true;
      _Issue = null;
    });
    String? Problem;
    try {
      final Data = await widget.Model.Bridge
          .ReadDeviceHardware(_Id)
          .timeout(const Duration(seconds: 12));
      if (!mounted || _Closed || _Device?.SupportsHardware != true) return;
      final Info = DeviceHardware.Parse(Data);
      if (Info == null) {
        Problem = '对方未提供硬件信息，请确认两端都已更新。';
      } else {
        widget.Model.RememberHardware(_Id, Info);
      }
    } on TimeoutException {
      if (mounted && !_Closed) unawaited(_Cancel());
      Problem = '设备未响应，请确认对方已开启接收后重试。';
    } on MissingPluginException {
      Problem = '当前版本暂不支持读取硬件信息。';
    } on PlatformException catch (Error) {
      Problem = CommandMessage(Error);
    } on TypeError {
      Problem = '无法识别对方返回的硬件信息。';
    } on Exception {
      Problem = '暂时无法读取硬件信息，请稍后重试。';
    } finally {
      if (mounted && !_Closed) {
        setState(() {
          _Reading = false;
          _Issue = Problem;
        });
      }
    }
  }

  Future<void> _OpenWindowsRdp() async {
    if (_WindowsRdpStarting || _Reading) return;
    final Device = _Device;
    final Host = Device == null ? null : WindowsRdpHost(Device);
    if (Device == null || Host == null) return;
    final Confirmed = await ConfirmWindowsRdp(context, Device, Host);
    if (!mounted || _Closed || Confirmed != true) return;
    final Latest = _Device;
    if (Latest == null || WindowsRdpHost(Latest) != Host) {
      setState(() => _WindowsRdpIssue = '设备地址已变化，请重新确认。');
      return;
    }
    setState(() {
      _WindowsRdpStarting = true;
      _WindowsRdpIssue = null;
    });
    try {
      await widget.Model.Bridge.Command('windowsRdp', {
        'id': Device.Id,
        'address': Host,
        'confirmed': true,
      });
    } on Exception catch (Error) {
      if (mounted && !_Closed) {
        setState(() => _WindowsRdpIssue = CommandMessage(Error));
      }
    } finally {
      if (mounted && !_Closed) {
        setState(() => _WindowsRdpStarting = false);
      }
    }
  }

  @override
  Widget build(BuildContext Context) {
    final Device = _Device;
    if (_Closed || Device == null) return const SizedBox.shrink();
    final T = FluentTokens.FromContext(Context);
    final Info = Device.SupportsHardware ? widget.Model.HardwareFor(_Id) : null;
    final Compact =
        MediaQuery.sizeOf(Context).width < 520 ||
        MediaQuery.textScalerOf(Context).scale(1) > 1.3;
    final Time = Info?.Updated;
    String Two(int Value) => Value.toString().padLeft(2, '0');
    final Status = _Reading
        ? '正在读取设备信息…'
        : _Issue ??
              (Time == null ? '' : '更新于 ${Two(Time.hour)}:${Two(Time.minute)}');
    final Rows = <String, String>{
      '设备名称': Device.Name,
      '系统版本': Device.System,
      if (widget.Model.WallpaperSize(_Id) case final String Size) '收到的壁纸': Size,
      ...?Info?.Rows,
    };
    final Connection = <String, String>{
      if (Device.Address.isNotEmpty) '连接地址': Device.Address,
      if (Device.Account) '账号状态': Device.Availability,
      if (Device.Trusted && widget.Model.View?.SupportsHosting == true)
        '访问本机': Device.Direct ? '已单独授权' : '每次确认',
      if (Device.Trusted || Device.Account) '上次连接': Device.LastConnectionDate,
    };
    return PopScope<bool>(
      onPopInvokedWithResult: (Popped, _) {
        if (Popped) _CloseRequest();
      },
      child: AlertDialog(
        key: const ValueKey('windows-device-details'),
        semanticLabel: '设备详情',
        backgroundColor: T.Night ? T.MicaBase : const Color(0xfff9f9f9),
        surfaceTintColor: Colors.transparent,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(9),
          side: BorderSide(color: T.FlyoutStroke),
        ),
        insetPadding: const EdgeInsets.symmetric(horizontal: 20, vertical: 18),
        constraints: const BoxConstraints(maxWidth: 640, maxHeight: 512),
        titlePadding: const EdgeInsets.fromLTRB(24, 14, 12, 12),
        title: Row(
          children: [
            Expanded(child: WinUiPage.Title(Context, '设备详情')),
            WinUiIconButton(
              key: const ValueKey('device-details-close'),
              Label: '关闭设备详情',
              IconValue: WorkspaceSymbols.X,
              IconSize: 16,
              OnPressed: () => Navigator.pop(Context),
            ),
          ],
        ),
        contentPadding: EdgeInsets.zero,
        content: SizedBox(
          width: 640,
          child: Scrollbar(
            controller: _Scroll,
            thumbVisibility: true,
            thickness: 3,
            child: SingleChildScrollView(
              controller: _Scroll,
              padding: EdgeInsets.fromLTRB(
                Compact ? 14 : 24,
                0,
                Compact ? 14 : 24,
                12,
              ),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                mainAxisSize: MainAxisSize.min,
                children: [
                  if (widget.Model.View?.SupportsConnectionHistory == true &&
                      !Device.IsMobile) ...[
                    WinUiSelectorBar<bool>(
                      Selected: _Connections,
                      Segments: const [
                        (
                          Value: false,
                          Label: '设备信息',
                          Icon: WorkspaceSymbols.Monitor,
                        ),
                        (
                          Value: true,
                          Label: '连接信息',
                          Icon: WorkspaceSymbols.Activity,
                        ),
                      ],
                      OnChanged: (Next) {
                        if (_Scroll.hasClients) _Scroll.jumpTo(0);
                        setState(() => _Connections = Next);
                      },
                    ),
                    const SizedBox(height: 8),
                  ],
                  if (_Connections)
                    ConnectionRecords(
                      widget.Model,
                      DeviceId: _Id,
                      key: ValueKey(_Id),
                    )
                  else ...[
                    if (_Issue != null || (Info == null && _Reading))
                      Padding(
                        padding: const EdgeInsets.only(bottom: 10),
                        child: Text(
                          Info == null ? Status : '$Status 以下为上次读取的信息。',
                          style: TextStyle(color: T.InkSecondary, fontSize: 13),
                        ),
                      ),
                    _Facts(Rows, T, Compact),
                    if (Connection.isNotEmpty) ...[
                      const SizedBox(height: 12),
                      _Facts(Connection, T, Compact),
                    ],
                    if (Device.Trusted || Device.Account) ...[
                      Align(
                        alignment: Alignment.centerLeft,
                        child: WinUiButton(
                          Label: _ShowFingerprint ? '收起设备证书指纹' : '查看设备证书指纹',
                          Compact: true,
                          Hyperlink: true,
                          OnPressed: () => setState(
                            () => _ShowFingerprint = !_ShowFingerprint,
                          ),
                        ),
                      ),
                      if (_ShowFingerprint)
                        SelectableText(
                          _Id,
                          style: TextStyle(fontSize: 12, color: T.InkSecondary),
                        ),
                    ],
                    if (WindowsRdpAvailable(widget.Model.View, Device)) ...[
                      const SizedBox(height: 10),
                      Align(
                        alignment: Alignment.centerLeft,
                        child: WinUiButton(
                          key: const ValueKey('windows-rdp-entry'),
                          Label: _WindowsRdpStarting
                              ? '正在核实设备地址…'
                              : WindowsRdpLabel,
                          Compact: true,
                          Hyperlink: true,
                          OnPressed: _WindowsRdpStarting || _Reading
                              ? null
                              : _OpenWindowsRdp,
                        ),
                      ),
                      if (_WindowsRdpIssue != null)
                        Padding(
                          padding: const EdgeInsets.only(top: 6),
                          child: Text(
                            _WindowsRdpIssue!,
                            key: const ValueKey('windows-rdp-issue'),
                            style: TextStyle(color: T.Danger, fontSize: 12),
                          ),
                        ),
                    ],
                  ],
                ],
              ),
            ),
          ),
        ),
        actionsPadding: const EdgeInsets.fromLTRB(20, 8, 24, 16),
        actions: [
          if (!_Connections && Info != null && !Compact)
            Text(
              _Issue == null
                  ? Status
                  : '上次读取于 ${Two(Time!.hour)}:${Two(Time.minute)}',
              style: TextStyle(color: T.InkSecondary, fontSize: 12),
            ),
          if (!_Connections && Device.SupportsHardware)
            WinUiButton(
              Label: _Reading
                  ? '读取中…'
                  : _Issue == null
                  ? '刷新'
                  : '重试',
              OnPressed: _Reading || _WindowsRdpStarting ? null : _Read,
            ),
          WinUiButton(
            Label: '关闭',
            OnPressed: () {
              _CloseRequest();
              Navigator.pop(Context);
            },
          ),
        ],
      ),
    );
  }

  Widget _Facts(Map<String, String> Rows, FluentTokens T, bool Compact) {
    return WinUiSurface(
      Radius: 6,
      Background: T.CardBg,
      Child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (final Item in Rows.entries) ...[
            if (Item.key != Rows.keys.first)
              Divider(
                height: 1,
                indent: 16,
                endIndent: 16,
                color: T.CardStroke,
              ),
            Padding(
              padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 11),
              child: Flex(
                direction: Compact ? Axis.vertical : Axis.horizontal,
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: Compact
                    ? CrossAxisAlignment.stretch
                    : CrossAxisAlignment.start,
                children: [
                  SizedBox(
                    width: Compact ? null : 104,
                    child: Text(
                      Item.key,
                      style: TextStyle(
                        fontSize: 14,
                        height: 1.45,
                        color: T.Ink,
                      ),
                    ),
                  ),
                  if (Compact) const SizedBox(height: 4),
                  Flexible(
                    flex: Compact ? 0 : 1,
                    fit: FlexFit.tight,
                    child: Text(
                      Item.value,
                      textAlign: Compact ? TextAlign.left : TextAlign.right,
                      style: TextStyle(
                        fontSize: 14,
                        height: 1.45,
                        color: T.InkSecondary,
                      ),
                    ),
                  ),
                ],
              ),
            ),
          ],
        ],
      ),
    );
  }
}
