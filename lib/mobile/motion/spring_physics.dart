import 'dart:math' as math;

import 'package:flutter/gestures.dart' show kPrimaryButton;
import 'package:flutter/physics.dart';
import 'package:material_ui/material_ui.dart';

import '../core/native_bridges.dart';
import '../theme/coloros_style.dart';

/// ColorOS 17（COUI 17）实机标定物理弹簧参数（支持中途打断与速度继承）。
abstract final class FluidSprings {
  /// 宽控件按压弹簧（Candy Press: k=438.65, ζ=1.0）。
  static const CandyPress = SpringDescription(
    mass: 1.0,
    stiffness: 438.65,
    damping: 41.89,
  );

  /// 宽控件回弹弹簧（Candy Release: k=157.91, ζ=0.5）。
  static const CandyRelease = SpringDescription(
    mass: 1.0,
    stiffness: 157.91,
    damping: 12.57,
  );

  /// 紧凑/圆形控件按压弹簧（Jelly Press: k=631.65, ζ=1.0）。
  static const JellyPress = SpringDescription(
    mass: 1.0,
    stiffness: 631.65,
    damping: 50.27,
  );

  /// 紧凑/圆形控件回弹弹簧（Jelly Release: k=157.91, ζ=0.4）。
  static const JellyRelease = SpringDescription(
    mass: 1.0,
    stiffness: 157.91,
    damping: 10.05,
  );

  /// 浮岛胶囊与开关滑动弹簧（response 0.4, bounce 0.3）。
  static const LiquidPill = SpringDescription(
    mass: 1.0,
    stiffness: 246.7,
    damping: 22.0,
  );

  /// 分段控制器滑块弹簧（response 0.4, bounce 0.1）。
  static const SegmentPos = SpringDescription(
    mass: 1.0,
    stiffness: 246.7,
    damping: 28.3,
  );

  /// 触控按压默认回弹。
  static const Tactile = JellyRelease;

  /// 页面/抽屉/弹层展开弹簧（response 0.35, 临界阻尼）。
  static const Sheet = SpringDescription(
    mass: 1.0,
    stiffness: 322.0,
    damping: 35.9,
  );
}

/// ColorOS 17 阻尼橡皮筋弹性滚动行为。
class ColorOsScrollBehavior extends MaterialScrollBehavior {
  const ColorOsScrollBehavior();

  @override
  ScrollPhysics getScrollPhysics(BuildContext Context) =>
      const BouncingScrollPhysics(
        decelerationRate: ScrollDecelerationRate.normal,
        parent: AlwaysScrollableScrollPhysics(),
      );

  @override
  Widget buildOverscrollIndicator(
    BuildContext Context,
    Widget Child,
    ScrollableDetails Details,
  ) => Child;
}

/// 控件和设备卡共用按压动画。触点按下立即给出柔性压缩与凝光高光，确认点击仍由手势识别器决定。
abstract class _PressSurface extends StatefulWidget {
  const _PressSurface({
    super.key,
    required this.Child,
    required this.PressedScale,
    this.BorderRadiusValue = 24,
  });

  final Widget Child;
  final double PressedScale;
  final double BorderRadiusValue;

  @override
  State<_PressSurface> createState() => _PressSurfaceState();
}

class SpringPressable extends _PressSurface {
  const SpringPressable({
    super.key,
    required super.Child,
    required this.OnTap,
    super.PressedScale = 0.955,
    super.BorderRadiusValue,
    this.EnableHaptic = false,
  });

  final VoidCallback? OnTap;
  final bool EnableHaptic;
}

/// 只观察指针，不参与内部按钮、菜单和滚动区的手势竞争。
class TactilePressFrame extends _PressSurface {
  const TactilePressFrame({
    super.key,
    required super.Child,
    super.PressedScale = 0.975,
    super.BorderRadiusValue,
  });
}

void _SpringTo(
  BuildContext Context,
  AnimationController Controller,
  double Target, [
  SpringDescription Spring = FluidSprings.LiquidPill,
]) {
  if (MediaQuery.disableAnimationsOf(Context)) {
    Controller.value = Target;
    return;
  }
  Controller.animateWith(
    SpringSimulation(
      Spring,
      Controller.value,
      Target,
      Controller.velocity,
      snapToEnd: true,
    ),
  );
}

class _PressSurfaceState extends State<_PressSurface>
    with SingleTickerProviderStateMixin {
  late final _Scale = AnimationController.unbounded(vsync: this, value: 1);
  int? _Pointer;
  Offset _Start = Offset.zero;
  Offset? _TouchLocal;

  bool get _IsWide => widget.PressedScale >= 0.95;

  void _Release(PointerEvent Event) {
    if (Event.pointer != _Pointer) return;
    _Pointer = null;
    _SpringTo(
      context,
      _Scale,
      1,
      _IsWide ? FluidSprings.CandyRelease : FluidSprings.JellyRelease,
    );
  }

  @override
  void didUpdateWidget(_PressSurface Old) {
    super.didUpdateWidget(Old);
    if (widget case SpringPressable(OnTap: null)) {
      _Pointer = null;
      _TouchLocal = null;
      _Scale.value = 1;
    }
  }

  @override
  void dispose() {
    // 触点松开仍会沿按下时的命中路径分发，此时旧设备的按钮可能已被移除。
    _Pointer = null;
    _Scale.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final Surface = widget;
    final Button = Surface is SpringPressable ? Surface : null;
    if (Button != null && Button.OnTap == null) return Surface.Child;
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Range = (1.0 - Surface.PressedScale).abs().clamp(0.01, 0.2);
    final TintColor = ColorOsPalette.PressTint(Dark);
    final Shape = ColorOsSquircleShape(
      RadiusValue: Surface.BorderRadiusValue,
      Weight: 2.5,
    );

    // 保留单一 Transform.scale 节点并仅更新变换与前景，绝不重挂子树。
    final Visual = AnimatedBuilder(
      animation: _Scale,
      child: Surface.Child,
      builder: (_, Child) {
        final Scale = Button == null
            ? _Scale.value.clamp(0.92, 1.02)
            : _Scale.value.clamp(0.86, 1.04);
        final Depth = ((1 - Scale) / Range).clamp(0.0, 1.0);
        return Transform.scale(
          scale: Scale,
          child: CustomPaint(
            foregroundPainter: Depth <= 0.008
                ? null
                : _PressSpotlightPainter(
                    Shape: Shape,
                    Tint: TintColor.withValues(
                      alpha: TintColor.a * Depth * 0.45,
                    ),
                    TouchPoint: _TouchLocal,
                    Intensity: Depth,
                    Dark: Dark,
                  ),
            child: Child,
          ),
        );
      },
    );

    return Listener(
      behavior: HitTestBehavior.translucent,
      onPointerDown: (Event) {
        if (_Pointer != null ||
            (Button != null && Event.buttons != kPrimaryButton)) {
          return;
        }
        _Pointer = Event.pointer;
        _Start = Event.position;
        _TouchLocal = Event.localPosition;
        _SpringTo(
          context,
          _Scale,
          Surface.PressedScale,
          _IsWide ? FluidSprings.CandyPress : FluidSprings.JellyPress,
        );
      },
      onPointerMove: (Event) {
        if (Event.pointer != _Pointer) return;
        _TouchLocal = Event.localPosition;
        if ((Event.position - _Start).distanceSquared > 196) {
          _Release(Event);
        }
      },
      onPointerUp: _Release,
      onPointerCancel: _Release,
      child: Button == null
          ? Visual
          : GestureDetector(
              behavior: HitTestBehavior.opaque,
              onTap: () {
                if (Button.EnableHaptic) HapticCue.Detent();
                Button.OnTap?.call();
              },
              child: Visual,
            ),
    );
  }
}

class _PressSpotlightPainter extends CustomPainter {
  const _PressSpotlightPainter({
    required this.Shape,
    required this.Tint,
    required this.TouchPoint,
    required this.Intensity,
    required this.Dark,
  });

  final OutlinedBorder Shape;
  final Color Tint;
  final Offset? TouchPoint;
  final double Intensity;
  final bool Dark;

  @override
  void paint(Canvas CanvasValue, Size SizeValue) {
    if (SizeValue.isEmpty || Intensity <= 0.008) return;
    final Bounds = Offset.zero & SizeValue;
    final ClipPath = Shape.getOuterPath(Bounds);
    CanvasValue.save();
    CanvasValue.clipPath(ClipPath);
    CanvasValue.drawRect(Bounds, Paint()..color = Tint);
    if (TouchPoint != null) {
      final Radius = math.max(SizeValue.width, SizeValue.height) * 0.65;
      final GlowAlpha = (Dark ? 0.14 : 0.24) * Intensity;
      CanvasValue.drawRect(
        Bounds,
        Paint()
          ..shader = RadialGradient(
            colors: [
              Colors.white.withValues(alpha: GlowAlpha),
              Colors.white.withValues(alpha: 0.0),
            ],
          ).createShader(Rect.fromCircle(center: TouchPoint!, radius: Radius)),
      );
    }
    CanvasValue.restore();
  }

  @override
  bool shouldRepaint(covariant _PressSpotlightPainter Old) =>
      Old.Tint != Tint ||
      Old.TouchPoint != TouchPoint ||
      Old.Intensity != Intensity ||
      Old.Dark != Dark ||
      Old.Shape != Shape;
}

/// ColorOS 17 `COUISwitch`：44×24dp 软胶囊无边框轨道 + 18dp 弹性拉伸圆形滑块 + 支持点击与 1:1 拖动。
class ColorOsSwitch extends StatefulWidget {
  const ColorOsSwitch({
    super.key,
    required this.Value,
    required this.OnChanged,
    this.AutoHaptic = true,
  });

  final bool Value;
  final ValueChanged<bool>? OnChanged;
  final bool AutoHaptic;

  @override
  State<ColorOsSwitch> createState() => _ColorOsSwitchState();
}

class _ColorOsSwitchState extends State<ColorOsSwitch>
    with SingleTickerProviderStateMixin {
  late final AnimationController _Thumb = AnimationController.unbounded(
    vsync: this,
    value: widget.Value ? 1.0 : 0.0,
  );
  bool _Down = false;
  bool _Dragging = false;
  static const double _TrackW = 44.0;
  static const double _TrackH = 24.0;
  static const double _ThumbRest = 18.0;
  static const double _ThumbStretch = 22.5;
  static const double _Pad = 3.0;
  static const double _Travel = _TrackW - _Pad * 2 - _ThumbRest; // 20.0

  @override
  void didUpdateWidget(ColorOsSwitch Old) {
    super.didUpdateWidget(Old);
    if (!_Dragging && Old.Value != widget.Value) {
      _SpringTo(context, _Thumb, widget.Value ? 1.0 : 0.0);
    }
  }

  @override
  void dispose() {
    _Thumb.dispose();
    super.dispose();
  }

  void _Commit(bool Next) {
    // 拖动结束先回到已确认的值，父组件接受后由 didUpdateWidget 启动切换。
    // 验证取消或保存失败时，滑块也要与语义状态一致。
    _SpringTo(context, _Thumb, widget.Value ? 1.0 : 0.0);
    if (Next != widget.Value) {
      if (widget.AutoHaptic) HapticCue.Toggle(Next);
      widget.OnChanged?.call(Next);
    }
  }

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final OffTrack = Dark ? const Color(0x40FFFFFF) : const Color(0x29000000);
    final Disabled = widget.OnChanged == null;

    return Semantics(
      toggled: widget.Value,
      enabled: !Disabled,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTapDown: Disabled ? null : (_) => setState(() => _Down = true),
        onTapCancel: () => setState(() => _Down = false),
        onTapUp: Disabled
            ? null
            : (_) {
                setState(() => _Down = false);
                _Commit(!widget.Value);
              },
        onHorizontalDragStart: Disabled
            ? null
            : (_) {
                _Thumb.stop();
                setState(() {
                  _Down = true;
                  _Dragging = true;
                });
              },
        onHorizontalDragUpdate: Disabled
            ? null
            : (Details) {
                final Next = (_Thumb.value + Details.delta.dx / _Travel).clamp(
                  0.0,
                  1.0,
                );
                _Thumb.value = Next;
              },
        onHorizontalDragEnd: Disabled
            ? null
            : (Details) {
                final Vx = Details.velocity.pixelsPerSecond.dx;
                final Target = Vx.abs() > 140
                    ? Vx > 0
                    : (widget.Value
                          ? _Thumb.value > 0.65
                          : _Thumb.value >= 0.35);
                setState(() {
                  _Down = false;
                  _Dragging = false;
                });
                _Commit(Target);
              },
        onHorizontalDragCancel: () {
          setState(() {
            _Down = false;
            _Dragging = false;
          });
          _SpringTo(context, _Thumb, widget.Value ? 1.0 : 0.0);
        },
        child: AnimatedBuilder(
          animation: _Thumb,
          builder: (_, __) {
            final T = _Thumb.value.clamp(0.0, 1.0);
            // 中段运动时自然弹性拉宽，模拟流体张力。
            final MidStretch = math.sin(T * math.pi) * 3.6;
            final TargetW = _Down
                ? _ThumbStretch
                : (_ThumbRest + MidStretch).clamp(_ThumbRest, _ThumbStretch);
            final TrackColor = Color.lerp(OffTrack, Accent, T)!.withValues(
              alpha: Disabled
                  ? Color.lerp(OffTrack, Accent, T)!.a * 0.45
                  : Color.lerp(OffTrack, Accent, T)!.a,
            );
            final Available = _TrackW - _Pad * 2 - TargetW;
            final Left = _Pad + T * Available;
            return Container(
              width: _TrackW,
              height: _TrackH,
              decoration: BoxDecoration(
                color: TrackColor,
                borderRadius: BorderRadius.circular(999),
                boxShadow: !Disabled && T > 0.5
                    ? [
                        BoxShadow(
                          color: Accent.withValues(alpha: 0.28 * T),
                          blurRadius: 8,
                          offset: const Offset(0, 2),
                        ),
                      ]
                    : null,
              ),
              child: Stack(
                alignment: Alignment.centerLeft,
                children: [
                  Positioned(
                    left: Left,
                    child: Container(
                      width: TargetW,
                      height: _ThumbRest,
                      decoration: BoxDecoration(
                        color: Disabled
                            ? Colors.white.withValues(alpha: 0.6)
                            : Colors.white,
                        borderRadius: BorderRadius.circular(999),
                        boxShadow: Disabled
                            ? null
                            : const [
                                BoxShadow(
                                  color: Color(0x28000000),
                                  blurRadius: 4,
                                  offset: Offset(0, 1.5),
                                ),
                              ],
                      ),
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

/// ColorOS 17 `COUISegmentButtonLayout`：40dp 软胶囊底槽 + 弹性滑动指示胶囊（支持点击与横向拖动）。
class ColorOsSegmentedPill extends StatefulWidget {
  const ColorOsSegmentedPill({
    super.key,
    required this.Labels,
    required this.SelectedIndex,
    required this.OnChanged,
  });

  final List<String> Labels;
  final int SelectedIndex;
  final ValueChanged<int> OnChanged;

  @override
  State<ColorOsSegmentedPill> createState() => _ColorOsSegmentedPillState();
}

class _ColorOsSegmentedPillState extends State<ColorOsSegmentedPill>
    with SingleTickerProviderStateMixin {
  late final AnimationController _Pos = AnimationController.unbounded(
    vsync: this,
    value: widget.SelectedIndex.toDouble(),
  );
  bool _Dragging = false;
  bool _Pressed = false;

  @override
  void didUpdateWidget(ColorOsSegmentedPill Old) {
    super.didUpdateWidget(Old);
    if (!_Dragging && Old.SelectedIndex != widget.SelectedIndex) {
      _SpringTo(
        context,
        _Pos,
        widget.SelectedIndex.toDouble(),
        FluidSprings.SegmentPos,
      );
    }
  }

  @override
  void dispose() {
    _Pos.dispose();
    super.dispose();
  }

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Count = widget.Labels.length;

    return Container(
      height: 40,
      padding: const EdgeInsets.all(4),
      decoration: BoxDecoration(
        color: Dark ? const Color(0x1AFFFFFF) : const Color(0x14000000),
        borderRadius: BorderRadius.circular(999),
      ),
      child: LayoutBuilder(
        builder: (Context, Bounds) {
          final SegW = Bounds.maxWidth / Count;
          return GestureDetector(
            behavior: HitTestBehavior.translucent,
            onHorizontalDragStart: (_) {
              _Pos.stop();
              setState(() {
                _Dragging = true;
                _Pressed = true;
              });
            },
            onHorizontalDragUpdate: (Details) {
              final Next = (Details.localPosition.dx / SegW - 0.5).clamp(
                0.0,
                (Count - 1).toDouble(),
              );
              _Pos.value = Next;
            },
            onHorizontalDragEnd: (Details) {
              final Speed = Details.velocity.pixelsPerSecond.dx / SegW;
              final Target = (_Pos.value + Speed * 0.08).round().clamp(
                0,
                Count - 1,
              );
              setState(() {
                _Dragging = false;
                _Pressed = false;
              });
              _SpringTo(
                context,
                _Pos,
                Target.toDouble(),
                FluidSprings.SegmentPos,
              );
              if (Target != widget.SelectedIndex) widget.OnChanged(Target);
            },
            onHorizontalDragCancel: () {
              setState(() {
                _Dragging = false;
                _Pressed = false;
              });
              _SpringTo(
                context,
                _Pos,
                widget.SelectedIndex.toDouble(),
                FluidSprings.SegmentPos,
              );
            },
            child: AnimatedBuilder(
              animation: _Pos,
              builder: (_, __) {
                final P = _Pos.value.clamp(0.0, (Count - 1).toDouble());
                return Stack(
                  children: [
                    Positioned(
                      left: P * SegW,
                      top: 0,
                      bottom: 0,
                      width: SegW,
                      child: AnimatedScale(
                        scale: _Pressed ? 0.94 : 1.0,
                        duration: const Duration(milliseconds: 120),
                        curve: Curves.easeOutCubic,
                        child: Container(
                          decoration: BoxDecoration(
                            color: Dark
                                ? const Color(0xFF34363D)
                                : Colors.white,
                            borderRadius: BorderRadius.circular(999),
                            border: Dark
                                ? Border.all(
                                    color: const Color(0x22FFFFFF),
                                    width: 0.6,
                                  )
                                : null,
                            boxShadow: Dark
                                ? const [
                                    BoxShadow(
                                      color: Color(0x33000000),
                                      blurRadius: 6,
                                      offset: Offset(0, 2),
                                    ),
                                  ]
                                : const [
                                    BoxShadow(
                                      color: Color(0x16000000),
                                      blurRadius: 8,
                                      offset: Offset(0, 2),
                                    ),
                                  ],
                          ),
                        ),
                      ),
                    ),
                    Row(
                      children: [
                        for (var I = 0; I < Count; ++I)
                          Expanded(
                            child: GestureDetector(
                              behavior: HitTestBehavior.opaque,
                              onTapDown: (_) => setState(() => _Pressed = true),
                              onTapCancel: () =>
                                  setState(() => _Pressed = false),
                              onTap: () {
                                setState(() => _Pressed = false);
                                widget.OnChanged(I);
                              },
                              child: Center(
                                child: Text(
                                  widget.Labels[I],
                                  maxLines: 1,
                                  overflow: TextOverflow.ellipsis,
                                  style: TextStyle(
                                    fontSize: 13.5,
                                    fontWeight: (P - I).abs() < 0.5
                                        ? FontWeight.w600
                                        : FontWeight.w500,
                                    color: Color.lerp(
                                      Muted,
                                      Ink,
                                      (1.0 - (P - I).abs()).clamp(0.0, 1.0),
                                    ),
                                  ),
                                ),
                              ),
                            ),
                          ),
                      ],
                    ),
                  ],
                );
              },
            ),
          );
        },
      ),
    );
  }
}
