import 'dart:async';

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';

/// 工作区顶栏快捷操作。仅主窗口提供，接收窗口沿用自己的入口。
typedef WorkspaceActions = ({
  String User,
  VoidCallback? Account,
  ValueChanged<BuildContext>? ExtendedDisplay,
  bool DisplayOpen,
});

/// 顶部保留原生拖动区，右侧工具区与窗口按钮分别命中。
class WindowsWorkspace extends StatefulWidget {
  const WindowsWorkspace({
    super.key,
    required this.Destinations,
    required this.Selected,
    required this.OnSelect,
    required this.Content,
    this.DeviceEntries,
    this.HasSelectedDeviceEntry = false,
    this.OnlineCount = 0,
    this.ActiveSessionLabel,
    this.Actions,
  });

  final List<({int Id, IconData Icon, String Title})> Destinations;
  final int Selected;
  final ValueChanged<int> OnSelect;
  final Widget Function(bool DeviceRail) Content;
  final Widget? DeviceEntries;
  final bool HasSelectedDeviceEntry;
  final int OnlineCount;
  final String? ActiveSessionLabel;
  final WorkspaceActions? Actions;

  @override
  State<WindowsWorkspace> createState() => _WindowsWorkspaceState();
}

class _WindowsWorkspaceState extends State<WindowsWorkspace> {
  @override
  Widget build(BuildContext Context) => LayoutBuilder(
    builder: (Context, Bounds) {
      final Scale = MediaQuery.textScalerOf(Context).scale(1);
      final Compact =
          Bounds.maxWidth < 720 * Scale || Bounds.maxHeight < 410 * Scale;
      final DeviceRail = !Compact && widget.DeviceEntries != null;
      // 四个逻辑像素一档，在 125%、150% 和 175% 下保证分界线贴齐物理像素。
      final RailWidth = Compact
          ? 56.0
          : (Bounds.maxWidth * .26 / 4).round().clamp(44, 62) * 4.0;
      final T = FluentTokens.FromContext(Context);

      Widget Destination(({int Id, IconData Icon, String Title}) Page) {
        final Selected =
            Page.Id == widget.Selected &&
            (Page.Id != 0 || !DeviceRail || !widget.HasSelectedDeviceEntry);
        return _WinUiPaneItem(
          key: ValueKey(Page.Id),
          Title: Page.Title,
          Glyph: Page.Icon,
          Selected: Selected,
          Compact: Compact,
          OnlineCount: Page.Id == 0 ? widget.OnlineCount : 0,
          OnPressed: () => widget.OnSelect(Page.Id),
        );
      }

      final Navigation = Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          for (final Page in widget.Destinations)
            if (Page.Id != 2) ...[
              Destination(Page),
              if (Page.Id == 0 && DeviceRail)
                Flexible(child: widget.DeviceEntries!),
              const SizedBox(height: 4),
            ],
        ],
      );
      return Column(
        children: [
          _WinUiTitleBar(
            RailWidth: RailWidth,
            ActiveSessionLabel: widget.ActiveSessionLabel,
            Actions: widget.Actions,
          ),
          Expanded(
            child: Row(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                SizedBox(
                  width: RailWidth,
                  child: Padding(
                    padding: EdgeInsets.fromLTRB(6, 8, 6, 8),
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.stretch,
                      children: [
                        Expanded(
                          child: Compact
                              ? SingleChildScrollView(
                                  primary: false,
                                  child: Navigation,
                                )
                              : Navigation,
                        ),
                        for (final Page in widget.Destinations)
                          if (Page.Id == 2) ...[
                            Divider(
                              height: 16,
                              thickness:
                                  1 / MediaQuery.devicePixelRatioOf(Context),
                              color: T.WorkspaceEdge,
                            ),
                            Destination(Page),
                          ],
                      ],
                    ),
                  ),
                ),
                Expanded(
                  key: const ValueKey('workspace-content'),
                  child: _WorkspacePane(Child: widget.Content(DeviceRail)),
                ),
              ],
            ),
          ),
        ],
      );
    },
  );
}

/// 仅正文左上角圆角，右侧与底部延伸至窗口边缘，避免画出第二圈窗框。
class _WorkspacePane extends StatelessWidget {
  const _WorkspacePane({required this.Child});
  final Widget Child;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Contrast = MediaQuery.highContrastOf(Context);
    return CustomPaint(
      foregroundPainter: _WorkspaceEdge(
        Contrast ? T.Ink : T.WorkspaceEdge,
        (Contrast ? 2.0 : 1.0) / MediaQuery.devicePixelRatioOf(Context),
      ),
      child: ClipRRect(
        borderRadius: const BorderRadius.only(topLeft: Radius.circular(9)),
        child: ColoredBox(color: T.WorkspaceFill(Context), child: Child),
      ),
    );
  }
}

class _WorkspaceEdge extends CustomPainter {
  const _WorkspaceEdge(this.Ink, this.Width);
  final Color Ink;
  final double Width;

  @override
  void paint(Canvas Surface, Size Bounds) {
    if (Bounds.isEmpty) return;
    final Half = Width / 2;
    final Corner = 9.0.clamp(Half, Bounds.shortestSide + Half);
    final Edge = Path()
      ..moveTo(Half, Bounds.height)
      ..lineTo(Half, Corner)
      ..arcToPoint(Offset(Corner, Half), radius: Radius.circular(Corner - Half))
      ..lineTo(Bounds.width, Half);
    Surface.drawPath(
      Edge,
      Paint()
        ..style = PaintingStyle.stroke
        ..strokeWidth = Width
        ..color = Ink,
    );
  }

  @override
  bool shouldRepaint(_WorkspaceEdge Old) =>
      Old.Ink != Ink || Old.Width != Width;
}

class _WinUiPaneItem extends StatelessWidget {
  const _WinUiPaneItem({
    super.key,
    required this.Title,
    required this.Glyph,
    required this.Selected,
    required this.Compact,
    required this.OnPressed,
    this.OnlineCount = 0,
  });

  final String Title;
  final IconData Glyph;
  final bool Selected, Compact;
  final int OnlineCount;
  final VoidCallback OnPressed;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Semantics(
      selected: Selected,
      button: true,
      label: Title,
      onTap: OnPressed,
      excludeSemantics: true,
      child: Tooltip(
        message: Title,
        excludeFromSemantics: true,
        child: fluent.HoverButton(
          semanticLabel: Title,
          onPressed: OnPressed,
          builder: (Context, States) {
            final Bg = T.NavigationFill(
              Selected: Selected,
              Hovered: States.isHovered,
              Pressed: States.isPressed,
            );
            return AnimatedContainer(
              duration: const Duration(milliseconds: 90),
              curve: Curves.easeOutCubic,
              height: 40,
              margin: const EdgeInsets.symmetric(vertical: 1),
              decoration: BoxDecoration(
                color: Bg,
                borderRadius: BorderRadius.circular(5),
              ),
              child: Stack(
                alignment: Alignment.centerLeft,
                children: [
                  Positioned(
                    left: 0,
                    top: 12,
                    bottom: 12,
                    child: AnimatedOpacity(
                      duration: const Duration(milliseconds: 110),
                      curve: Curves.easeOutCubic,
                      opacity: Selected ? 1 : 0,
                      child: AnimatedScale(
                        duration: const Duration(milliseconds: 140),
                        curve: Curves.easeOutCubic,
                        scale: Selected ? 1.0 : 0.25,
                        alignment: Alignment.center,
                        child: Container(
                          width: 3,
                          decoration: BoxDecoration(
                            color: T.Accent,
                            borderRadius: BorderRadius.circular(2),
                          ),
                        ),
                      ),
                    ),
                  ),
                  if (Compact)
                    Center(
                      child: FluentLineIcon(
                        Glyph,
                        SizeValue: 16,
                        Active: Selected,
                      ),
                    )
                  else
                    Padding(
                      padding: const EdgeInsets.symmetric(horizontal: 14),
                      child: Row(
                        children: [
                          FluentLineIcon(
                            Glyph,
                            SizeValue: 18,
                            Active: Selected,
                          ),
                          const SizedBox(width: 12),
                          Expanded(
                            child: Text(
                              Title,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                fontSize: 14,
                                fontWeight: FontWeight.w400,
                                color: T.Ink,
                              ),
                            ),
                          ),
                          if (OnlineCount > 0 &&
                              MediaQuery.textScalerOf(Context).scale(1) <= 1.1)
                            Text(
                              '$OnlineCount 在线',
                              style: TextStyle(
                                fontSize: 11,
                                color: T.InkSecondary,
                              ),
                            ),
                        ],
                      ),
                    ),
                ],
              ),
            );
          },
        ),
      ),
    );
  }
}

class _WinUiTitleBar extends StatefulWidget {
  const _WinUiTitleBar({
    required this.RailWidth,
    this.ActiveSessionLabel,
    this.Actions,
  });

  final WorkspaceActions? Actions;

  final double RailWidth;
  final String? ActiveSessionLabel;

  @override
  State<_WinUiTitleBar> createState() => _WinUiTitleBarState();
}

typedef _WindowState = ({bool Enabled, int Hovered, int Pressed});

class _WinUiTitleBarState extends State<_WinUiTitleBar> {
  static const _Channel = MethodChannel('lanremote/window_chrome');
  static const _Height = 44;
  static const _CaptionWidth = 46;
  static const _ToolWidth = 40;
  static const _DividerWidth = 16;
  int get _ToolsWidth =>
      widget.Actions == null ? 0 : 2 * _ToolWidth + _DividerWidth;
  final _ChromeState = ValueNotifier<_WindowState>((
    Enabled: true,
    Hovered: 0,
    Pressed: 0,
  ));
  int _LayoutRequest = 0;

  @override
  void initState() {
    super.initState();
    _Channel.setMethodCallHandler((Message) async {
      if (Message.method == 'state') _ReadState(Message.arguments);
    });
    unawaited(_SyncLayout());
  }

  @override
  void didUpdateWidget(_WinUiTitleBar Old) {
    super.didUpdateWidget(Old);
    if ((Old.Actions == null) != (widget.Actions == null))
      unawaited(_SyncLayout());
  }

  @override
  void dispose() {
    _Channel.setMethodCallHandler(null);
    _ChromeState.dispose();
    super.dispose();
  }

  void _ReadState(Object? StateValue) {
    if (!mounted ||
        StateValue is! List<Object?> ||
        StateValue.length != 4 ||
        StateValue[0] is! bool ||
        StateValue[1] is! bool ||
        StateValue[2] is! int ||
        StateValue[3] is! int) {
      return;
    }
    final Next = (
      Enabled: StateValue[0] as bool,
      Hovered: StateValue[2] as int,
      Pressed: StateValue[3] as int,
    );
    if (_ChromeState.value != Next) _ChromeState.value = Next;
  }

  Future<void> _SyncLayout() async {
    final Request = ++_LayoutRequest;
    try {
      final StateValue = await _Channel.invokeListMethod<Object?>('layout', [
        _Height,
        _CaptionWidth,
        0,
        _ToolsWidth,
      ]);
      if (Request == _LayoutRequest) _ReadState(StateValue);
    } on MissingPluginException {
      if (mounted && Request == _LayoutRequest) {
        _ChromeState.value = (Enabled: false, Hovered: 0, Pressed: 0);
      }
    }
  }

  Widget _Caption(
    FluentTokens T,
    _WindowState Chrome,
    String Label,
    IconData IconValue,
    String Action,
    int Index,
  ) {
    final Hover = Chrome.Hovered == Index;
    final Close = Index == 3;
    return SizedBox(
      width: _CaptionWidth.toDouble(),
      height: _Height.toDouble(),
      child: Tooltip(
        message: Label,
        child: GestureDetector(
          behavior: HitTestBehavior.opaque,
          onTap: () => unawaited(_Channel.invokeMethod<void>(Action)),
          child: ColoredBox(
            color: Hover
                ? Close
                      ? const Color(0xFFC42B1C)
                      : Chrome.Pressed == Index
                      ? T.SubtlePressed
                      : T.SubtleHover
                : Colors.transparent,
            child: Center(
              child: Icon(
                IconValue,
                size: 16,
                color: Close && Hover ? Colors.white : T.Ink,
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _Tools(WorkspaceActions Actions, FluentTokens T) {
    final Width = _ToolWidth.toDouble();
    return Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Builder(
          builder: (Anchor) => DecoratedBox(
            decoration: BoxDecoration(
              color: Actions.DisplayOpen ? T.SubtleHover : Colors.transparent,
              borderRadius: BorderRadius.circular(7),
            ),
            child: WinUiIconButton(
              Label: '无线副屏',
              IconBuilder: (Ink) => FluentLineIcon(
                WorkspaceSymbols.ScreenShare,
                SizeValue: 17,
                ColorValue: Actions.DisplayOpen ? T.Accent : Ink,
                Disabled: Actions.ExtendedDisplay == null,
              ),
              OnPressed: Actions.ExtendedDisplay == null
                  ? null
                  : () => Actions.ExtendedDisplay!(Anchor),
              SizeValue: Width,
            ),
          ),
        ),
        WinUiIconButton(
          Label: '账号',
          IconBuilder: (Ink) => AccountAvatar(User: Actions.User, Ink: Ink),
          OnPressed: Actions.Account,
          SizeValue: Width,
        ),
        SizedBox(
          width: _DividerWidth.toDouble(),
          child: Center(
            child: Container(height: 19, width: 1, color: T.ControlStroke),
          ),
        ),
      ],
    );
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return SizedBox(
      height: _Height.toDouble(),
      child: Row(
        children: [
          SizedBox(width: widget.RailWidth > 100 ? 18 : 15),
          const PaperKiteBrandMark(SizeValue: 20),
          const SizedBox(width: 8),
          Expanded(
            child: Row(
              children: [
                if (widget.RailWidth > 100)
                  Flexible(
                    child: Text(
                      'PaperKite',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontSize: 13,
                        fontWeight: FontWeight.w500,
                        color: T.Ink,
                      ),
                    ),
                  ),
                if (widget.ActiveSessionLabel case final LiveLabel?) ...[
                  const SizedBox(width: 12),
                  Flexible(
                    child: FittedBox(
                      fit: BoxFit.scaleDown,
                      child: WinUiStatusBadge(
                        Label: LiveLabel,
                        Tone: WinUiBadgeTone.Accent,
                      ),
                    ),
                  ),
                ],
              ],
            ),
          ),
          if (widget.Actions case final Actions?) _Tools(Actions, T),
          RepaintBoundary(
            child: ValueListenableBuilder<_WindowState>(
              valueListenable: _ChromeState,
              builder: (Context, Chrome, _) => Chrome.Enabled
                  ? Row(
                      mainAxisSize: MainAxisSize.min,
                      children: [
                        _Caption(
                          T,
                          Chrome,
                          '最小化',
                          WorkspaceSymbols.Minus,
                          'minimize',
                          1,
                        ),
                        _Caption(
                          T,
                          Chrome,
                          '关闭窗口',
                          WorkspaceSymbols.X,
                          'close',
                          3,
                        ),
                      ],
                    )
                  : const SizedBox.shrink(),
            ),
          ),
        ],
      ),
    );
  }
}
