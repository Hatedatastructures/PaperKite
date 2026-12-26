import 'dart:math' as math;
import 'dart:ui';

import 'package:material_ui/material_ui.dart';

/// ColorOS 17 / Oplus G2 连续曲率超椭圆路径生成器（Lamé 超椭圆 `|x|^n + |y|^n = r^n`）。
///
/// 当半径达到短边一半时平滑形成软胶囊轮廓，任意长宽比下均无尖点或 NaN。
Path BuildSquirclePath(
  Rect Bounds,
  double RadiusValue, {
  double Weight = 2.5,
  bool TopOnly = false,
}) {
  final PathResult = Path();
  final W = Bounds.width;
  final H = Bounds.height;
  if (W <= 0 || H <= 0) return PathResult;

  final MaxR = math.min(W, H) * 0.5;
  final R = RadiusValue.isFinite ? RadiusValue.clamp(0.0, MaxR) : MaxR;
  if (R <= 0.01) {
    PathResult.addRect(Bounds);
    return PathResult;
  }

  final IsCapsule = R >= MaxR - 0.5 && !TopOnly;
  final Exponent = IsCapsule
      ? 2.0
      : (Weight.isFinite ? Weight.clamp(1.6, 5.0) : 2.5);
  final P = 2.0 / Exponent;
  final Left = Bounds.left;
  final Top = Bounds.top;
  final Right = Bounds.right;
  final Bottom = Bounds.bottom;
  const Segments = 8;

  Offset CornerPoint(
    double Cx,
    double Cy,
    double Angle,
    double SignX,
    double SignY,
  ) {
    final C = math.cos(Angle).abs();
    final S = math.sin(Angle).abs();
    final Dx = math.pow(C, P).toDouble() * R * SignX;
    final Dy = math.pow(S, P).toDouble() * R * SignY;
    return Offset(Cx + Dx, Cy + Dy);
  }

  void AppendArc(
    double Cx,
    double Cy,
    double StartAngle,
    double EndAngle,
    double SignX,
    double SignY,
  ) {
    for (var I = 1; I <= Segments; ++I) {
      final T = I / Segments;
      final Angle = StartAngle + (EndAngle - StartAngle) * T;
      final Pt = CornerPoint(Cx, Cy, Angle, SignX, SignY);
      PathResult.lineTo(Pt.dx, Pt.dy);
    }
  }

  // 从左上圆角结束点（顶边起点）顺时针描绘。
  PathResult.moveTo(Left + R, Top);
  PathResult.lineTo(Right - R, Top);

  // 右上角：角度从 pi/2 -> 0
  AppendArc(Right - R, Top + R, math.pi * 0.5, 0.0, 1.0, -1.0);

  if (TopOnly) {
    PathResult.lineTo(Right, Bottom);
    PathResult.lineTo(Left, Bottom);
  } else {
    PathResult.lineTo(Right, Bottom - R);
    // 右下角：角度从 0 -> pi/2
    AppendArc(Right - R, Bottom - R, 0.0, math.pi * 0.5, 1.0, 1.0);
    PathResult.lineTo(Left + R, Bottom);
    // 左下角：角度从 pi/2 -> 0
    AppendArc(Left + R, Bottom - R, math.pi * 0.5, 0.0, -1.0, 1.0);
  }

  PathResult.lineTo(Left, Top + R);
  // 左上角：角度从 0 -> pi/2
  AppendArc(Left + R, Top + R, 0.0, math.pi * 0.5, -1.0, -1.0);
  PathResult.close();
  return PathResult;
}

/// ColorOS 17 G2 连续曲率超椭圆边框形状，可直接用于 Card / Dialog / BottomSheet / ClipPath。
class ColorOsSquircleShape extends OutlinedBorder {
  const ColorOsSquircleShape({
    required this.RadiusValue,
    this.Weight = 2.5,
    this.TopOnly = false,
    super.side,
  });

  final double RadiusValue;
  final double Weight;
  final bool TopOnly;

  @override
  EdgeInsetsGeometry get dimensions => EdgeInsets.all(side.width);

  @override
  ShapeBorder scale(double t) => ColorOsSquircleShape(
    RadiusValue: RadiusValue * t,
    Weight: Weight,
    TopOnly: TopOnly,
    side: side.scale(t),
  );

  @override
  OutlinedBorder copyWith({
    BorderSide? side,
    double? RadiusValue,
    double? Weight,
    bool? TopOnly,
  }) => ColorOsSquircleShape(
    RadiusValue: RadiusValue ?? this.RadiusValue,
    Weight: Weight ?? this.Weight,
    TopOnly: TopOnly ?? this.TopOnly,
    side: side ?? this.side,
  );

  @override
  Path getInnerPath(Rect rect, {TextDirection? textDirection}) {
    final Inset = side.width;
    return BuildSquirclePath(
      rect.deflate(Inset),
      math.max(0.0, RadiusValue - Inset),
      Weight: Weight,
      TopOnly: TopOnly,
    );
  }

  @override
  Path getOuterPath(Rect rect, {TextDirection? textDirection}) =>
      BuildSquirclePath(rect, RadiusValue, Weight: Weight, TopOnly: TopOnly);

  @override
  void paint(Canvas canvas, Rect rect, {TextDirection? textDirection}) {
    if (rect.isEmpty || side.style == BorderStyle.none || side.width <= 0) {
      return;
    }
    final PathOutline = BuildSquirclePath(
      rect.deflate(side.width * 0.5),
      math.max(0.0, RadiusValue - side.width * 0.5),
      Weight: Weight,
      TopOnly: TopOnly,
    );
    canvas.drawPath(PathOutline, side.toPaint());
  }

  @override
  bool operator ==(Object other) {
    if (identical(this, other)) return true;
    return other is ColorOsSquircleShape &&
        other.RadiusValue == RadiusValue &&
        other.Weight == Weight &&
        other.TopOnly == TopOnly &&
        other.side == side;
  }

  @override
  int get hashCode => Object.hash(RadiusValue, Weight, TopOnly, side);
}

/// ColorOS 17 `BloomStroke` 双半球凝光轮廓描边与跟手聚光灯绘制器。
///
/// 上半球模拟自然天光入射的高光带，下半球呈现“海石”柔和底部弧光，
/// 触控按下时跟随指尖点亮柔和径向聚光灯。
class LuminousEdgePainter extends CustomPainter {
  const LuminousEdgePainter({
    required this.RadiusValue,
    this.Weight = 2.5,
    required this.Dark,
    this.AccentTint,
    this.TouchPoint,
    this.TouchIntensity = 0.0,
    this.StrokeWidth = 1.0,
    this.Subtle = false,
  });

  final double RadiusValue;
  final double Weight;
  final bool Dark;
  final Color? AccentTint;
  final Offset? TouchPoint;
  final double TouchIntensity;
  final double StrokeWidth;
  final bool Subtle;

  @override
  void paint(Canvas CanvasValue, Size SizeValue) {
    if (SizeValue.isEmpty) return;
    final Bounds = Offset.zero & SizeValue;
    final InsetRect = Bounds.deflate(StrokeWidth * 0.5);
    final Outline = BuildSquirclePath(
      InsetRect,
      math.max(0.0, RadiusValue - StrokeWidth * 0.5),
      Weight: Weight,
    );

    // 1. 触控跟手聚光灯（裁剪在超椭圆内部）
    if (TouchPoint != null && TouchIntensity > 0.01) {
      CanvasValue.save();
      CanvasValue.clipPath(
        BuildSquirclePath(Bounds, RadiusValue, Weight: Weight),
      );
      final Radius = math.min(SizeValue.width, SizeValue.height) * 0.9;
      final SpotAlpha = (Dark ? 0.16 : 0.34) * TouchIntensity.clamp(0.0, 1.0);
      final SpotPaint = Paint()
        ..shader = RadialGradient(
          colors: [
            Colors.white.withValues(alpha: SpotAlpha),
            Colors.white.withValues(alpha: SpotAlpha * 0.35),
            Colors.white.withValues(alpha: 0.0),
          ],
          stops: const [0.0, 0.45, 1.0],
        ).createShader(Rect.fromCircle(center: TouchPoint!, radius: Radius));
      CanvasValue.drawRect(Bounds, SpotPaint);
      CanvasValue.restore();
    }

    // 2. 底部弧光漫射（海石底部凝光 / 流体云莫奈弧光）
    if (AccentTint != null || !Subtle) {
      CanvasValue.save();
      CanvasValue.clipPath(
        BuildSquirclePath(Bounds, RadiusValue, Weight: Weight),
      );
      final GlowHeight = SizeValue.height * (AccentTint != null ? 0.85 : 0.52);
      final GlowColor = AccentTint ?? Colors.white;
      final GlowAlpha = AccentTint != null
          ? (Dark ? 0.30 : 0.24)
          : (Dark ? 0.11 : 0.44);
      final GlowPaint = Paint()
        ..shader =
            LinearGradient(
              begin: Alignment.bottomCenter,
              end: Alignment.topCenter,
              colors: [
                GlowColor.withValues(alpha: GlowAlpha),
                GlowColor.withValues(alpha: 0.0),
              ],
            ).createShader(
              Rect.fromLTWH(
                0,
                SizeValue.height - GlowHeight,
                SizeValue.width,
                GlowHeight,
              ),
            );
      CanvasValue.drawRect(Bounds, GlowPaint);
      CanvasValue.restore();
    }

    // 3. 上半球主光源高光描边
    final TopPeak = Subtle ? (Dark ? 0.16 : 0.50) : (Dark ? 0.34 : 0.96);
    final TopMid = Subtle ? (Dark ? 0.06 : 0.16) : (Dark ? 0.12 : 0.32);
    final TopStroke = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = StrokeWidth
      ..shader = LinearGradient(
        begin: Alignment.topCenter,
        end: Alignment.bottomCenter,
        stops: const [0.0, 0.42, 0.72],
        colors: [
          Colors.white.withValues(alpha: TopPeak),
          Colors.white.withValues(alpha: TopMid),
          Colors.white.withValues(alpha: 0.0),
        ],
      ).createShader(Bounds);
    CanvasValue.drawPath(Outline, TopStroke);

    // 4. 下半球次级弧光描边（海石底部凝光）
    final BottomColor = AccentTint ?? Colors.white;
    final BottomAlpha = Subtle
        ? (Dark ? 0.06 : 0.20)
        : (AccentTint != null ? (Dark ? 0.48 : 0.54) : (Dark ? 0.20 : 0.50));
    final BottomStroke = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = StrokeWidth
      ..shader = LinearGradient(
        begin: Alignment.bottomCenter,
        end: Alignment.topCenter,
        stops: const [0.0, 0.36, 0.65],
        colors: [
          BottomColor.withValues(alpha: BottomAlpha),
          BottomColor.withValues(alpha: BottomAlpha * 0.30),
          BottomColor.withValues(alpha: 0.0),
        ],
      ).createShader(Bounds);
    CanvasValue.drawPath(Outline, BottomStroke);

    // 5. 极淡环境轮廓收边（避免浅色白底上透明边缘丢失边界感）
    final HairStroke = Paint()
      ..style = PaintingStyle.stroke
      ..strokeWidth = 0.6
      ..color = Subtle
          ? (Dark
                ? Colors.white.withValues(alpha: 0.05)
                : Colors.black.withValues(alpha: 0.04))
          : (Dark
                ? Colors.white.withValues(alpha: 0.08)
                : Colors.black.withValues(alpha: 0.06));
    CanvasValue.drawPath(Outline, HairStroke);
  }

  @override
  bool shouldRepaint(covariant LuminousEdgePainter Old) =>
      Old.RadiusValue != RadiusValue ||
      Old.Weight != Weight ||
      Old.Dark != Dark ||
      Old.AccentTint != AccentTint ||
      Old.TouchPoint != TouchPoint ||
      Old.TouchIntensity != TouchIntensity ||
      Old.StrokeWidth != StrokeWidth ||
      Old.Subtle != Subtle;
}

/// ColorOS 17 凝光材质层级预设。
enum LuminousMaterial {
  BottomBar,
  VerticalIsland,
  TopBarButton,
  SearchCapsule,
  FloatingChip,
  FloatingChipActive,
  Panel,
  FluidCloud,
  HeroGlassDock,
  PrimaryCapsule,
  SecondaryCapsule,
}

/// ColorOS 17 凝光玻璃容器：焦散柔影 + 超椭圆裁剪 + 实时高斯模糊 + 双半球光感描边。
///
/// 性能约束：仅用于浮岛导航、顶栏按钮、搜索栏、浮窗抽屉、远控控制面板、
/// 流体云胶囊和悬浮球等固定浮层，不用于滚动列表的每一张普通卡片。
class LuminousSurface extends StatelessWidget {
  const LuminousSurface({
    super.key,
    required this.MaterialKind,
    required this.Child,
    this.RadiusValue = 72,
    this.Weight = 2.5,
    this.AccentTint,
    this.TouchPoint,
    this.TouchIntensity = 0.0,
    this.Padding,
    this.Width,
    this.Height,
    this.EnableBlur = true,
  });

  final LuminousMaterial MaterialKind;
  final Widget Child;
  final double RadiusValue;
  final double Weight;
  final Color? AccentTint;
  final Offset? TouchPoint;
  final double TouchIntensity;
  final EdgeInsetsGeometry? Padding;
  final double? Width;
  final double? Height;
  final bool EnableBlur;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Shape = ColorOsSquircleShape(
      RadiusValue: RadiusValue,
      Weight: Weight,
    );

    final (
      double BlurSigma,
      List<Color> FillColors,
      List<BoxShadow> Shadows,
      Color? EdgeTint,
    ) = switch (MaterialKind) {
      LuminousMaterial.BottomBar || LuminousMaterial.VerticalIsland => (
        26.0,
        Dark
            ? const [Color(0xCC2C2F36), Color(0xBA1E2026), Color(0xCF282B33)]
            : const [Color(0xDCFFFFFF), Color(0xC6F5F7FA), Color(0xE6FFFFFF)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x80000000),
                  blurRadius: 28,
                  spreadRadius: -4,
                  offset: Offset(0, 10),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x18000000),
                  blurRadius: 28,
                  spreadRadius: -4,
                  offset: Offset(0, 10),
                ),
                BoxShadow(
                  color: Color(0x0B000000),
                  blurRadius: 8,
                  offset: Offset(0, 2),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.TopBarButton => (
        20.0,
        Dark
            ? const [Color(0xD82B2E36), Color(0xC61D1F25)]
            : const [Color(0xF2FFFFFF), Color(0xE2F7F8FA)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x52000000),
                  blurRadius: 14,
                  offset: Offset(0, 4),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x14000000),
                  blurRadius: 14,
                  offset: Offset(0, 4),
                ),
                BoxShadow(
                  color: Color(0x08000000),
                  blurRadius: 4,
                  offset: Offset(0, 1),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.SearchCapsule => (
        16.0,
        Dark
            ? const [Color(0xCC202228), Color(0xBA181A20)]
            : const [Color(0xEBFFFFFF), Color(0xDCF7F8FA)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x3D000000),
                  blurRadius: 14,
                  offset: Offset(0, 4),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x0E000000),
                  blurRadius: 14,
                  offset: Offset(0, 4),
                ),
              ],
        null,
      ),
      LuminousMaterial.FloatingChip => (
        12.0,
        Dark
            ? const [Color(0xA6202229), Color(0x94181A20)]
            : const [Color(0xC4FFFFFF), Color(0xB0F4F6F9)],
        Dark
            ? const []
            : const [
                BoxShadow(
                  color: Color(0x09000000),
                  blurRadius: 8,
                  offset: Offset(0, 2),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.FloatingChipActive => (
        16.0,
        Dark
            ? const [Color(0xE8323640), Color(0xDA272A33)]
            : const [Color(0xFFFFFFFF), Color(0xF5F8FAFC)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x44000000),
                  blurRadius: 12,
                  offset: Offset(0, 4),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x14000000),
                  blurRadius: 12,
                  offset: Offset(0, 4),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.Panel => (
        28.0,
        !EnableBlur
            ? (Dark
                  ? const [Color(0xff202229), Color(0xff15161c)]
                  : const [Color(0xfffafbfe), Color(0xffeef1f6)])
            : Dark
            ? const [Color(0xE01F2128), Color(0xEB15161B)]
            : const [Color(0xEBFFFFFF), Color(0xDCF2F4F8)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x99000000),
                  blurRadius: 36,
                  spreadRadius: -4,
                  offset: Offset(0, 14),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x240F1C30),
                  blurRadius: 36,
                  spreadRadius: -6,
                  offset: Offset(0, 14),
                ),
                BoxShadow(
                  color: Color(0x0E000000),
                  blurRadius: 10,
                  offset: Offset(0, 2),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.FluidCloud => (
        16.0,
        const [Color(0xCC151922), Color(0xB81E2430)],
        const [
          BoxShadow(
            color: Color(0x42000000),
            blurRadius: 16,
            offset: Offset(0, 4),
          ),
        ],
        AccentTint,
      ),
      LuminousMaterial.HeroGlassDock => (
        20.0,
        const [Color(0xB810141C), Color(0xD40A0D14)],
        const [
          BoxShadow(
            color: Color(0x52000000),
            blurRadius: 18,
            offset: Offset(0, 6),
          ),
        ],
        AccentTint,
      ),
      LuminousMaterial.PrimaryCapsule => (
        10.0,
        Dark
            ? const [Color(0xF02596FF), Color(0xE6147CE6)]
            : const [Color(0xF01A8FFF), Color(0xE60072E8)],
        Dark
            ? const [
                BoxShadow(
                  color: Color(0x4D1A8CFF),
                  blurRadius: 18,
                  offset: Offset(0, 6),
                ),
              ]
            : const [
                BoxShadow(
                  color: Color(0x3D0080FF),
                  blurRadius: 18,
                  offset: Offset(0, 6),
                ),
              ],
        AccentTint,
      ),
      LuminousMaterial.SecondaryCapsule => (
        0.0,
        Dark
            ? const [Color(0xCC2E313A), Color(0xBA24262E)]
            : const [Color(0xFFF3F4F6), Color(0xFFEBEDF1)],
        Dark
            ? const []
            : const [
                BoxShadow(
                  color: Color(0x0A000000),
                  blurRadius: 6,
                  offset: Offset(0, 1.5),
                ),
              ],
        AccentTint,
      ),
    };

    final GradientStops = FillColors.length == 3 ? const [0.0, 0.5, 1.0] : null;
    Widget Inner = Container(
      padding: Padding,
      decoration: BoxDecoration(
        gradient: LinearGradient(
          begin: Alignment.topCenter,
          end: Alignment.bottomCenter,
          stops: GradientStops,
          colors: FillColors,
        ),
      ),
      child: Child,
    );

    if (EnableBlur && BlurSigma > 0) {
      Inner = BackdropFilter(
        filter: ImageFilter.blur(sigmaX: BlurSigma, sigmaY: BlurSigma),
        child: Inner,
      );
    }

    final IsFluidDark =
        MaterialKind == LuminousMaterial.FluidCloud ||
        MaterialKind == LuminousMaterial.HeroGlassDock;
    final IsSubtleRim =
        MaterialKind == LuminousMaterial.SearchCapsule ||
        MaterialKind == LuminousMaterial.FloatingChip ||
        MaterialKind == LuminousMaterial.SecondaryCapsule;
    return Container(
      width: Width,
      height: Height,
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(RadiusValue),
        boxShadow: Shadows,
      ),
      child: ClipPath(
        clipper: ShapeBorderClipper(shape: Shape),
        child: CustomPaint(
          foregroundPainter: LuminousEdgePainter(
            RadiusValue: RadiusValue,
            Weight: Weight,
            Dark: IsFluidDark ? true : Dark,
            AccentTint: EdgeTint,
            TouchPoint: TouchPoint,
            TouchIntensity: TouchIntensity,
            Subtle: IsSubtleRim,
          ),
          child: Inner,
        ),
      ),
    );
  }
}

/// ColorOS 17 流体云状态胶囊：深色半透玻璃纵向渐变 + 底部状态色莫奈弧光 + 发光圆点。
class ColorOsFluidBadge extends StatelessWidget {
  const ColorOsFluidBadge({
    super.key,
    required this.Label,
    required this.DotColor,
    this.Compact = false,
  });

  final String Label;
  final Color DotColor;
  final bool Compact;

  @override
  Widget build(BuildContext Context) {
    final Horizontal = Compact ? 8.0 : 10.0;
    final Vertical = Compact ? 3.5 : 4.5;
    final DotSize = Compact ? 6.0 : 7.0;
    return LuminousSurface(
      MaterialKind: LuminousMaterial.FluidCloud,
      RadiusValue: 999,
      Weight: 2.0,
      AccentTint: DotColor,
      EnableBlur: false,
      Padding: EdgeInsets.symmetric(horizontal: Horizontal, vertical: Vertical),
      Child: Row(
        mainAxisSize: MainAxisSize.min,
        children: [
          Container(
            width: DotSize,
            height: DotSize,
            decoration: BoxDecoration(
              shape: BoxShape.circle,
              color: DotColor,
              boxShadow: [
                BoxShadow(
                  color: DotColor.withValues(alpha: 0.72),
                  blurRadius: 6,
                ),
              ],
            ),
          ),
          const SizedBox(width: 6),
          Text(
            Label,
            style: TextStyle(
              fontSize: Compact ? 11 : 11.5,
              fontWeight: FontWeight.w600,
              color: Colors.white,
              height: 1.1,
            ),
          ),
        ],
      ),
    );
  }
}

/// ColorOS 17 渐进式柔和遮罩条（支持顶栏向下或底栏向上），消除滚动内容与浮岛导航之间的硬切边。
class ColorOsProgressiveBar extends StatelessWidget {
  const ColorOsProgressiveBar({
    super.key,
    required this.ColorValue,
    this.Height = 20,
    this.Flip = false,
  });

  final Color ColorValue;
  final double Height;
  final bool Flip;

  @override
  Widget build(BuildContext Context) => IgnorePointer(
    child: Container(
      height: Height,
      decoration: BoxDecoration(
        gradient: LinearGradient(
          begin: Flip ? Alignment.bottomCenter : Alignment.topCenter,
          end: Flip ? Alignment.topCenter : Alignment.bottomCenter,
          stops: const [0.0, 0.45, 1.0],
          colors: [
            ColorValue.withValues(alpha: 0.94),
            ColorValue.withValues(alpha: 0.56),
            ColorValue.withValues(alpha: 0.0),
          ],
        ),
      ),
    ),
  );
}

/// ColorOS 17 独立凝光主操作圆钮（匹配文件管理/时钟/便签的浮岛右侧高亮圆球 `+`）。
class LuminousActionOrb extends StatelessWidget {
  const LuminousActionOrb({
    super.key,
    required this.Symbol,
    required this.TooltipText,
    required this.OnPressed,
    required this.Tone,
    this.SizeValue = 56,
    this.IconSize = 24,
  });

  final IconData Symbol;
  final String TooltipText;
  final VoidCallback? OnPressed;
  final Color Tone;
  final double SizeValue;
  final double IconSize;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Enabled = OnPressed != null;
    final TopColor = Color.lerp(Tone, Colors.white, Dark ? 0.20 : 0.24)!;
    final BottomColor = Color.lerp(Tone, Colors.black, Dark ? 0.14 : 0.12)!;
    final Core = Container(
      width: SizeValue,
      height: SizeValue,
      decoration: BoxDecoration(
        shape: BoxShape.circle,
        gradient: LinearGradient(
          begin: Alignment.topCenter,
          end: Alignment.bottomCenter,
          stops: const [0.0, 0.52, 1.0],
          colors: Enabled
              ? [TopColor, Tone, BottomColor]
              : [
                  Tone.withValues(alpha: 0.36),
                  Tone.withValues(alpha: 0.32),
                  Tone.withValues(alpha: 0.28),
                ],
        ),
        boxShadow: Enabled
            ? [
                BoxShadow(
                  color: Tone.withValues(alpha: Dark ? 0.44 : 0.36),
                  blurRadius: 20,
                  spreadRadius: -2,
                  offset: const Offset(0, 7),
                ),
                BoxShadow(
                  color: Colors.black.withValues(alpha: Dark ? 0.32 : 0.10),
                  blurRadius: 8,
                  offset: const Offset(0, 2),
                ),
              ]
            : const [],
      ),
      child: ClipOval(
        child: CustomPaint(
          foregroundPainter: LuminousEdgePainter(
            RadiusValue: SizeValue * 0.5,
            Weight: 2.0,
            Dark: true,
            AccentTint: Enabled ? Tone : null,
            StrokeWidth: 1.1,
          ),
          child: Center(
            child: Icon(
              Symbol,
              size: IconSize,
              color: Colors.white.withValues(alpha: Enabled ? 1.0 : 0.65),
            ),
          ),
        ),
      ),
    );
    return Tooltip(
      message: TooltipText,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTap: OnPressed,
        child: AnimatedScale(
          scale: Enabled ? 1.0 : 0.96,
          duration: const Duration(milliseconds: 140),
          child: Core,
        ),
      ),
    );
  }
}

/// ColorOS 17 凝光胶囊主按钮（顶部高光 + 蓝色柔光晕，匹配 Enco Free4「立即连接」与安心防护 CTA）。
class LuminousPrimaryButton extends StatelessWidget {
  const LuminousPrimaryButton({
    super.key,
    required this.Label,
    required this.OnPressed,
    this.Tone,
    this.Height = 44,
    this.Trailing,
    this.FontSize = 14.5,
  });

  final String Label;
  final VoidCallback? OnPressed;
  final Color? Tone;
  final double Height;
  final Widget? Trailing;
  final double FontSize;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent =
        Tone ?? (Dark ? const Color(0xFF1A8CFF) : const Color(0xFF0080FF));
    final Enabled = OnPressed != null;
    final TopColor = Color.lerp(Accent, Colors.white, Dark ? 0.16 : 0.22)!;
    final BottomColor = Color.lerp(Accent, Colors.black, Dark ? 0.12 : 0.10)!;
    final DisabledBg = Dark ? const Color(0xFF2C2C2E) : const Color(0xFFE9EBEE);
    final DisabledFg = Dark ? const Color(0x66FFFFFF) : const Color(0x66000000);

    final ButtonBody = Container(
      height: Height,
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(999),
        gradient: Enabled
            ? LinearGradient(
                begin: Alignment.topCenter,
                end: Alignment.bottomCenter,
                stops: const [0.0, 0.52, 1.0],
                colors: [TopColor, Accent, BottomColor],
              )
            : null,
        color: Enabled ? null : DisabledBg,
        boxShadow: Enabled
            ? [
                BoxShadow(
                  color: Accent.withValues(alpha: Dark ? 0.40 : 0.30),
                  blurRadius: 16,
                  spreadRadius: -3,
                  offset: const Offset(0, 6),
                ),
              ]
            : const [],
      ),
      child: ClipRRect(
        borderRadius: BorderRadius.circular(999),
        child: CustomPaint(
          foregroundPainter: Enabled
              ? LuminousEdgePainter(
                  RadiusValue: Height * 0.5,
                  Weight: 2.0,
                  Dark: true,
                  AccentTint: Accent,
                  StrokeWidth: 0.9,
                  Subtle: true,
                )
              : null,
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 16),
            child: Row(
              mainAxisSize: MainAxisSize.min,
              mainAxisAlignment: MainAxisAlignment.center,
              children: [
                Flexible(
                  child: Text(
                    Label,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                      fontSize: FontSize,
                      fontWeight: FontWeight.w600,
                      color: Enabled ? Colors.white : DisabledFg,
                    ),
                  ),
                ),
                if (Trailing != null) ...[const SizedBox(width: 6), Trailing!],
              ],
            ),
          ),
        ),
      ),
    );
    return Semantics(
      button: true,
      enabled: Enabled,
      label: Label,
      child: GestureDetector(
        behavior: HitTestBehavior.opaque,
        onTap: OnPressed,
        child: ButtonBody,
      ),
    );
  }
}
