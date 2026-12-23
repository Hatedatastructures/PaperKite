import 'dart:async';

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/foundation.dart'
    show TargetPlatform, defaultTargetPlatform;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'tokens.dart';

typedef WinUiAccents = ({Color Light, Color Dark});

/// 每个 Flutter 窗口单独订阅宿主实际启用的材质。透明部分由 DWM 合成。
class WinUiWindowMaterial extends StatefulWidget {
  const WinUiWindowMaterial({
    super.key,
    required this.Tokens,
    required this.Child,
    this.SystemAccent,
    this.OnAccent,
    this.OnDark,
    this.OnReload,
    this.Flyout = false,
  });

  final FluentTokens Tokens;
  final Widget Child;
  final Color? SystemAccent;
  final ValueChanged<WinUiAccents>? OnAccent;
  final ValueChanged<bool>? OnDark;
  final ValueChanged<String>? OnReload;
  final bool Flyout;

  @override
  State<WinUiWindowMaterial> createState() => _WinUiWindowMaterialState();
}

class _WinUiWindowMaterialState extends State<WinUiWindowMaterial> {
  static const _Channel = MethodChannel('lanremote/appearance');
  final _Windows = defaultTargetPlatform == TargetPlatform.windows;
  bool _Glass = false;
  bool _ReceivedUpdate = false;
  bool _ReceivedColors = false;

  @override
  void initState() {
    super.initState();
    if (!_Windows) return;
    _Channel.setMethodCallHandler(_Changed);
    unawaited(_Read());
    unawaited(_ReadPalette());
  }

  Future<void> _Read() async {
    try {
      final Enabled = await _Channel.invokeMethod<bool>('transparency');
      // 启动期间可能先收到失焦、系统开关等新消息，初始结果不能覆盖它。
      if (mounted && !_ReceivedUpdate && Enabled == true) {
        setState(() => _Glass = true);
      }
    } on Exception {
      // 不支持此通道的宿主沿用不透明底色。
    }
  }

  void _Palette(Map Data) {
    if (Data['dark'] case final bool Dark) widget.OnDark?.call(Dark);
    final Light = Data['accentLight'] ?? Data['accent'];
    final Night = Data['accentDark'] ?? Data['accent'];
    if (Light is int && Night is int) {
      _ReceivedColors = true;
      widget.OnAccent?.call((Light: Color(Light), Dark: Color(Night)));
    }
  }

  Future<void> _ReadPalette() async {
    try {
      final Data = await _Channel.invokeMethod<Object>('palette');
      if (mounted && !_ReceivedColors && Data is Map) _Palette(Data);
    } on Exception {
      // 旧版宿主只返回单个强调色。
    }
    if (!mounted || _ReceivedColors) return;
    try {
      final Accent = await _Channel.invokeMethod<int>('accent');
      if (mounted && !_ReceivedColors && Accent != null)
        _Palette({'accent': Accent});
    } on Exception {
      // 旧版工具浮窗没有外观通道，沿用默认色阶。
    }
  }

  Future<void> _Changed(MethodCall Call) async {
    final Data = Call.arguments;
    if (mounted && Call.method == 'preferenceReloaded' && Data is String) {
      widget.OnReload?.call(Data);
      return;
    }
    if (!mounted || Call.method != 'systemChanged' || Data is! Map) return;
    if (Data['transparency'] case final bool Enabled) {
      _ReceivedUpdate = true;
      if (_Glass != Enabled) setState(() => _Glass = Enabled);
    }
    _Palette(Data);
  }

  @override
  void dispose() {
    if (_Windows) _Channel.setMethodCallHandler(null);
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final T = widget.Tokens;
    final Glass = _Glass && !MediaQuery.highContrastOf(Context);
    return FluentTokensScope(
      Tokens: T,
      TransparentBackdrop: Glass,
      child: fluent.FluentTheme(
        data: BuildFluentTheme(
          Theme.of(Context).brightness,
          SystemAccent: widget.SystemAccent,
          TransparentBackdrop: Glass,
        ),
        child: widget.Flyout
            ? ColoredBox(color: T.FlyoutFill(Glass), child: widget.Child)
            : widget.Child,
      ),
    );
  }
}
