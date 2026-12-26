import 'package:flutter/foundation.dart' show ValueListenable;
import 'package:flutter/physics.dart';
import 'package:material_ui/material_ui.dart';

import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import '../core/native_bridges.dart';

/// ColorOS 17 全局浮岛式导航（参考陈希官方展示与少数派实机截图）：
/// - 手机 / 竖屏平板：悬浮透光海石胶囊 + 右侧独立凝光主操作圆钮（`12_chenxi_island_2.jpg`）。
/// - 横屏平板：无硬边悬浮竖向海石浮岛 + 顶部独立圆形徽标 + 底部独立主操作圆钮（`07_blur_more_2.jpg`）。
class LiquidGlassTabBar extends StatefulWidget {
  const LiquidGlassTabBar({
    super.key,
    required this.Items,
    required this.SelectedIndex,
    required this.OnSelected,
    this.PageProgress,
    this.Compact = false,
    this.Direction = Axis.horizontal,
    this.TrailingAction,
  });

  final List<({ColorOsGlyph Glyph, String Label})> Items;
  final int SelectedIndex;
  final ValueChanged<int> OnSelected;
  final ValueListenable<double>? PageProgress;
  final bool Compact;
  final Axis Direction;
  final Widget? TrailingAction;

  @override
  State<LiquidGlassTabBar> createState() => _LiquidGlassTabBarState();
}

class _LiquidGlassTabBarState extends State<LiquidGlassTabBar>
    with SingleTickerProviderStateMixin {
  late final AnimationController _Pos = AnimationController.unbounded(
    vsync: this,
    value: widget.SelectedIndex.toDouble(),
  );
  bool get _Vertical => widget.Direction == Axis.vertical;
  bool _Dragging = false;
  int? _PressedIndex;
  int _LastHoverSlot = -1;
  Offset? _TouchPoint;
  double? _SpringTarget;

  @override
  void didUpdateWidget(LiquidGlassTabBar Old) {
    super.didUpdateWidget(Old);
    if (!_Dragging && Old.SelectedIndex != widget.SelectedIndex) {
      _SpringTo(widget.SelectedIndex.toDouble(), _Vertical ? 0 : _Pos.velocity);
    }
  }

  void _SpringTo(double Target, [double Velocity = 0.0]) {
    if (MediaQuery.disableAnimationsOf(context)) {
      _Pos.value = Target;
      return;
    }
    // 同一次点击和父页面更新都会传来选中项。保留原来的速度，避免首帧再次起步。
    if (_Pos.isAnimating && _SpringTarget == Target) return;
    if (!_Pos.isAnimating && _Pos.value == Target) return;
    _SpringTarget = Target;
    final Sim = SpringSimulation(
      FluidSprings.LiquidPill,
      _Pos.value,
      Target,
      Velocity,
      tolerance: const Tolerance(distance: .001, velocity: .025),
      snapToEnd: true,
    );
    _Pos.animateWith(Sim);
  }

  @override
  void dispose() {
    _Pos.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final Insets = MediaQuery.paddingOf(Context);
    if (_Vertical) {
      final TouchActive = _Dragging || _PressedIndex != null;
      return SizedBox(
        width: 104 + Insets.left,
        child: Padding(
          padding: EdgeInsets.fromLTRB(
            Insets.left + 14,
            Insets.top + 18,
            12,
            Insets.bottom + 18,
          ),
          child: LayoutBuilder(
            builder: (Context, Bounds) {
              final ShowMark = Bounds.maxHeight >= 460;
              final ShowTrailing =
                  widget.TrailingAction != null && Bounds.maxHeight >= 520;
              final MarkSpace = ShowMark ? 66.0 : 0.0;
              final TrailingSpace = ShowTrailing ? 70.0 : 0.0;
              final DesiredTrack = (Bounds.maxHeight * 0.46).clamp(
                306.0,
                348.0,
              );
              const MinTrack = 160.0;
              final Available = Bounds.maxHeight - MarkSpace - TrailingSpace;
              final TrackHeight = Available >= DesiredTrack
                  ? DesiredTrack
                  : Available.clamp(MinTrack, DesiredTrack);
              final Island = AnimatedScale(
                scale: _Dragging
                    ? 1.015
                    : (_PressedIndex != null ? 0.985 : 1.0),
                duration: MediaQuery.disableAnimationsOf(Context)
                    ? Duration.zero
                    : const Duration(milliseconds: 160),
                curve: Curves.easeOutCubic,
                child: LuminousSurface(
                  MaterialKind: LuminousMaterial.VerticalIsland,
                  Width: 76,
                  Height: TrackHeight,
                  RadiusValue: 38,
                  Weight: 2.4,
                  TouchPoint: _TouchPoint,
                  TouchIntensity: TouchActive ? 1.0 : 0.0,
                  Padding: const EdgeInsets.symmetric(
                    vertical: 6,
                    horizontal: 4,
                  ),
                  Child: LayoutBuilder(
                    builder: (Context, TrackBounds) =>
                        _Track(Context, TrackBounds),
                  ),
                ),
              );
              final Content = Column(
                mainAxisAlignment: MainAxisAlignment.center,
                mainAxisSize: MainAxisSize.min,
                children: [
                  if (ShowMark) ...[
                    const LuminousSurface(
                      MaterialKind: LuminousMaterial.TopBarButton,
                      Width: 48,
                      Height: 48,
                      RadiusValue: 999,
                      Weight: 2.0,
                      Child: Center(child: PaperKiteBrandMark(SizeValue: 26)),
                    ),
                    const SizedBox(height: 18),
                  ],
                  Island,
                  if (ShowTrailing) ...[
                    const SizedBox(height: 18),
                    widget.TrailingAction!,
                  ],
                ],
              );
              if (Available < MinTrack) {
                return SingleChildScrollView(child: Content);
              }
              return Center(child: Content);
            },
          ),
        ),
      );
    }
    final Screen = MediaQuery.sizeOf(Context);
    final Bar = RepaintBoundary(child: _TrackHost(Context, 58));
    final PillMaxWidth = Screen.width >= 600 && Screen.height >= 460
        ? 416.0
        : 300.0;
    return Padding(
      padding: EdgeInsets.fromLTRB(
        16,
        0,
        16,
        Insets.bottom > 0 ? Insets.bottom + 8 : 14,
      ),
      child: Align(
        alignment: Alignment.bottomCenter,
        heightFactor: 1,
        child: Row(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.center,
          children: [
            Flexible(
              child: ConstrainedBox(
                constraints: BoxConstraints(maxWidth: PillMaxWidth),
                child: Bar,
              ),
            ),
            if (widget.TrailingAction != null) ...[
              const SizedBox(width: 12),
              widget.TrailingAction!,
            ],
          ],
        ),
      ),
    );
  }

  Widget _TrackHost(BuildContext Context, double Height) {
    final TouchActive = _Dragging || _PressedIndex != null;
    return AnimatedScale(
      scale: _Dragging ? 1.015 : (_PressedIndex != null ? 0.985 : 1.0),
      duration: MediaQuery.disableAnimationsOf(Context)
          ? Duration.zero
          : const Duration(milliseconds: 160),
      curve: Curves.easeOutCubic,
      child: LuminousSurface(
        MaterialKind: LuminousMaterial.BottomBar,
        // 导航高亮逐帧移动时避免反复采样整张壁纸。
        EnableBlur: false,
        Height: Height,
        RadiusValue: 999,
        Weight: 2.0,
        TouchPoint: _TouchPoint,
        TouchIntensity: TouchActive ? 1.0 : 0.0,
        Padding: const EdgeInsets.all(5),
        Child: LayoutBuilder(
          builder: (Context, Bounds) => _Track(Context, Bounds),
        ),
      ),
    );
  }

  Widget _Track(BuildContext Context, BoxConstraints Bounds) {
    final ThemeValue = Theme.of(Context);
    final Dark = ThemeValue.brightness == Brightness.dark;
    // 官方 OS17 浮岛导航规范：选中态实心高对比主色图标（黑/白），配柔和径向海石辉光。
    final ActiveInk = Dark ? Colors.white : Colors.black;
    final Muted = ColorOsPalette.Muted(Dark);
    final Count = widget.Items.length;
    final Slot = (_Vertical ? Bounds.maxHeight : Bounds.maxWidth) / Count;
    double Position(Offset Point) => (_Vertical ? Point.dy : Point.dx) / Slot;

    void Start(DragStartDetails Details) {
      _Pos.stop();
      setState(() {
        _Dragging = true;
        _TouchPoint = Details.localPosition + const Offset(5, 5);
        _LastHoverSlot = Position(
          Details.localPosition,
        ).floor().clamp(0, Count - 1);
        _PressedIndex = _LastHoverSlot;
      });
    }

    void Update(DragUpdateDetails Details) {
      if (!_Dragging) return;
      final Next = (Position(Details.localPosition) - 0.5).clamp(
        0.0,
        (Count - 1).toDouble(),
      );
      _Pos.value = Next;
      final Hover = Next.round();
      setState(() {
        _TouchPoint = Details.localPosition + const Offset(5, 5);
        if (Hover != _LastHoverSlot) {
          _LastHoverSlot = Hover;
          HapticCue.ModifierLock();
          _PressedIndex = Hover;
        }
      });
    }

    void Finish([DragEndDetails? Details]) {
      if (!_Dragging) return;
      final Speed = Details == null
          ? 0.0
          : Position(Details.velocity.pixelsPerSecond);
      final Target = Details == null
          ? widget.SelectedIndex
          : (_Pos.value + Speed * 0.08).round().clamp(0, Count - 1);
      setState(() {
        _Dragging = false;
        _PressedIndex = null;
        _TouchPoint = null;
      });
      _SpringTo(Target.toDouble(), Speed.clamp(-14.0, 14.0));
      if (Target != widget.SelectedIndex) widget.OnSelected(Target);
    }

    Widget Item(int I, double Active) {
      final Tab = LiquidGlassTabSlot(
        Item: widget.Items[I],
        ActiveFraction: Active,
        Pressed: _PressedIndex == I,
        Accent: ActiveInk,
        Muted: Muted,
        OnTapDown: () => setState(() => _PressedIndex = I),
        OnTapCancel: () => setState(() => _PressedIndex = null),
        OnTap: () {
          setState(() {
            _PressedIndex = null;
            _TouchPoint = null;
          });
          if (I != widget.SelectedIndex) HapticCue.Detent();
          _SpringTo(I.toDouble());
          widget.OnSelected(I);
        },
      );
      return Expanded(
        child: _Vertical ? SizedBox(width: double.infinity, child: Tab) : Tab,
      );
    }

    final Inactive = List.generate(Count, (I) => Item(I, 0), growable: false);
    final Selected = List.generate(Count, (I) => Item(I, 1), growable: false);
    Widget AnimatedSlot(int Index, double Position) {
      final Distance = (Position - Index).abs();
      if (Distance >= 1) return Inactive[Index];
      if (Distance == 0) return Selected[Index];
      return Item(Index, 1 - Distance);
    }

    final PillDecoration = _Vertical
        ? BoxDecoration(
            borderRadius: BorderRadius.circular(28),
            color: Dark
                ? null
                : Colors.black.withValues(alpha: _Dragging ? 0.09 : 0.058),
            gradient: Dark
                ? RadialGradient(
                    radius: 0.95,
                    colors: [
                      Colors.white.withValues(alpha: _Dragging ? 0.22 : 0.16),
                      Colors.white.withValues(alpha: _Dragging ? 0.10 : 0.06),
                      Colors.transparent,
                    ],
                  )
                : null,
            border: Border.all(
              color: Dark
                  ? Colors.white.withValues(alpha: _Dragging ? 0.18 : 0.10)
                  : Colors.black.withValues(alpha: _Dragging ? 0.06 : 0.035),
              width: Dark ? 0.6 : 0.5,
            ),
          )
        : BoxDecoration(
            borderRadius: BorderRadius.circular(999),
            color: Dark
                ? null
                : Colors.black.withValues(alpha: _Dragging ? 0.09 : 0.058),
            gradient: Dark
                ? RadialGradient(
                    radius: 1.05,
                    colors: [
                      Colors.white.withValues(alpha: _Dragging ? 0.24 : 0.17),
                      Colors.white.withValues(alpha: _Dragging ? 0.11 : 0.06),
                      Colors.transparent,
                    ],
                  )
                : null,
            border: Border.all(
              color: Dark
                  ? Colors.white.withValues(alpha: _Dragging ? 0.20 : 0.10)
                  : Colors.black.withValues(alpha: _Dragging ? 0.06 : 0.035),
              width: Dark ? 0.6 : 0.5,
            ),
          );

    return Listener(
      onPointerDown: (E) {
        if (mounted) {
          setState(() => _TouchPoint = E.localPosition + const Offset(5, 5));
        }
      },
      onPointerUp: (_) {
        if (mounted && !_Dragging) {
          setState(() => _TouchPoint = null);
        }
      },
      onPointerCancel: (_) => Finish(),
      child: GestureDetector(
        behavior: HitTestBehavior.translucent,
        onHorizontalDragStart: _Vertical ? null : Start,
        onHorizontalDragUpdate: _Vertical ? null : Update,
        onHorizontalDragEnd: _Vertical ? null : Finish,
        onHorizontalDragCancel: _Vertical ? null : Finish,
        onVerticalDragStart: _Vertical ? Start : null,
        onVerticalDragUpdate: _Vertical ? Update : null,
        onVerticalDragEnd: _Vertical ? Finish : null,
        onVerticalDragCancel: _Vertical ? Finish : null,
        child: AnimatedBuilder(
          animation: _Pos,
          child: _Vertical
              ? Padding(
                  padding: const EdgeInsets.symmetric(vertical: 8),
                  child: DecoratedBox(decoration: PillDecoration),
                )
              : DecoratedBox(decoration: PillDecoration),
          builder: (_, Indicator) {
            final P = _Pos.value.clamp(0.0, (Count - 1).toDouble());
            return Stack(
              clipBehavior: Clip.none,
              children: [
                Positioned(
                  left: 0,
                  top: 0,
                  right: _Vertical ? 0 : null,
                  bottom: _Vertical ? null : 0,
                  height: _Vertical ? Slot : null,
                  width: _Vertical ? null : Slot,
                  child: Transform.translate(
                    offset: _Vertical
                        ? Offset(0, P * Slot)
                        : Offset(P * Slot, 0),
                    child: Indicator!,
                  ),
                ),
                Flex(
                  direction: widget.Direction,
                  children: [
                    for (var I = 0; I < Count; ++I) AnimatedSlot(I, P),
                  ],
                ),
              ],
            );
          },
        ),
      ),
    );
  }
}

/// 浮岛底栏与平板左侧栏共享的单个页签槽位。
class LiquidGlassTabSlot extends StatelessWidget {
  const LiquidGlassTabSlot({
    super.key,
    required this.Item,
    required this.ActiveFraction,
    required this.Pressed,
    required this.Accent,
    required this.Muted,
    required this.OnTapDown,
    required this.OnTapCancel,
    required this.OnTap,
  });

  final ({ColorOsGlyph Glyph, String Label}) Item;
  final double ActiveFraction;
  final bool Pressed;
  final Color Accent;
  final Color Muted;
  final VoidCallback OnTapDown;
  final VoidCallback OnTapCancel;
  final VoidCallback OnTap;

  @override
  Widget build(BuildContext Context) {
    final Active = ActiveFraction > 0.5;
    final Tint = Color.lerp(Muted, Accent, ActiveFraction)!;
    return Semantics(
      selected: Active,
      button: true,
      label: Item.Label,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTapDown: (_) => OnTapDown(),
        onTapCancel: OnTapCancel,
        onTap: OnTap,
        child: AnimatedScale(
          scale: Pressed ? 0.90 : 1.0,
          duration: MediaQuery.disableAnimationsOf(Context)
              ? Duration.zero
              : const Duration(milliseconds: 120),
          curve: Curves.easeOutCubic,
          child: MediaQuery.withNoTextScaling(
            child: Column(
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                ColorOsIcon(
                  Item.Glyph,
                  ColorValue: Tint,
                  Size: 22,
                  Filled: Active,
                ),
                const SizedBox(height: 2.5),
                Text(
                  Item.Label,
                  maxLines: 1,
                  style: TextStyle(
                    fontSize: 10.5,
                    fontWeight: Active ? FontWeight.w700 : FontWeight.w500,
                    color: Tint,
                    height: 1.1,
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}
