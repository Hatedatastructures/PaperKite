import 'dart:math' as math;

import 'package:material_ui/material_ui.dart';

import '../theme/coloros_icons.dart';

enum DeskArt { Sunset, Kite, Lake, Neutral }

/// 演示用壁纸。远端没有壁纸时由调用方显示中性的设备图标。
class DemoWallpaper extends StatelessWidget {
  const DemoWallpaper(this.Scene, {super.key, this.Focus = false});
  final DeskArt Scene;
  final bool Focus;

  @override
  Widget build(BuildContext Context) => RepaintBoundary(
    child: switch (Scene) {
      DeskArt.Neutral => const DecoratedBox(
        decoration: BoxDecoration(
          gradient: LinearGradient(
            begin: Alignment.topLeft,
            end: Alignment.bottomRight,
            colors: [Color(0xffaec5dc), Color(0xff536e8c)],
          ),
        ),
        child: Center(
          child: FractionallySizedBox(
            heightFactor: .22,
            child: FittedBox(
              child: Icon(PaperKiteSymbols.Monitor, color: Color(0xb3ffffff)),
            ),
          ),
        ),
      ),
      DeskArt.Kite => Image.asset(
        'assets/desktop/workspace-cover.webp',
        fit: BoxFit.cover,
        excludeFromSemantics: true,
      ),
      _ => CustomPaint(
        painter: _Ridges(Scene, Focus),
        isComplex: true,
        child: const SizedBox.expand(),
      ),
    },
  );
}

/// 与 Windows 预览中的落日构图呼应。按逻辑尺寸重绘，旋转时太阳仍为正圆。
class _Ridges extends CustomPainter {
  const _Ridges(this.Scene, this.Focus);
  final DeskArt Scene;
  final bool Focus;

  @override
  void paint(Canvas CanvasValue, Size Bounds) {
    if (Bounds.isEmpty) return;
    final Warm = Scene == DeskArt.Sunset;
    final Random = math.Random(Warm ? 31 : 56);
    final W = Bounds.width, H = Bounds.height, Unit = Bounds.shortestSide;
    final Frame = Offset.zero & Bounds;
    CanvasValue.save();
    CanvasValue.clipRect(Frame);
    final Sun = Offset(
      W *
          (Focus
              ? .52
              : Warm
              ? .68
              : .48),
      H * (Warm ? .32 : .29),
    );
    final Fills = Warm
        ? const [
            0xff9d69a1,
            0xfff38c93,
            0xffffc08d,
            0xffffdfaa,
            0xfffba283,
            0xff6b4974,
          ]
        : const [
            0xff388c9b,
            0xff87cecb,
            0xffdbefce,
            0xfffff2c0,
            0xff8fcfc4,
            0xff175664,
          ];
    final Tones = Warm
        ? const [
            0xffeb977e,
            0xffd57270,
            0xffac5667,
            0xff79435e,
            0xff4f3353,
            0xff261f40,
          ]
        : const [
            0xff9bc8af,
            0xff70b8ab,
            0xff429891,
            0xff24797b,
            0xff145661,
            0xff0b3443,
          ];
    CanvasValue.drawRect(
      Frame,
      Paint()
        ..shader = LinearGradient(
          begin: Alignment.topCenter,
          end: Alignment.bottomCenter,
          colors: Fills.map(Color.new).toList(),
          stops: const [0, .24, .43, .60, .72, 1],
        ).createShader(Frame),
    );
    final Halo = Rect.fromCircle(center: Sun, radius: Unit * .76);
    CanvasValue.drawRect(
      Frame,
      Paint()
        ..shader = const RadialGradient(
          colors: [Color(0xfffff7d6), Color(0x88ffe09d), Color(0x00ffdaaa)],
          stops: [0, .33, 1],
        ).createShader(Halo),
    );
    CanvasValue.drawCircle(
      Sun,
      Unit * (Warm ? .089 : .065),
      Paint()..color = const Color(0xfffffbe1),
    );

    // 折线逐层细分，构造山脊。远处压低对比度，近景保留林线轮廓。
    void Ridge(int Index, List<double> Heights, {double Base = 1.02}) {
      var Points = Heights;
      var Shift = .062;
      while (Points.length < math.min(1250, W * 1.3)) {
        final Refined = <double>[Points.first];
        for (var I = 1; I < Points.length; I++) {
          Refined.add(
            (Points[I - 1] + Points[I]) * .5 +
                Shift * (Random.nextDouble() - .5),
          );
          Refined.add(Points[I]);
        }
        Shift *= .59;
        Points = Refined;
      }
      final PathValue = Path()..moveTo(0, H * Base);
      for (var I = 0; I < Points.length; ++I) {
        final X = W * I / (Points.length - 1);
        final Y = H * math.min(Points[I], Base);
        if (Index > 3 && Points[I] < Base && Unit > 90) {
          PathValue.lineTo(
            X,
            Y - Random.nextDouble() * Unit * (Index == 5 ? .019 : .007),
          );
        }
        PathValue.lineTo(X, Y);
      }
      PathValue.lineTo(W, H * Base);
      PathValue.close();
      final ColorValue = Color(Tones[Index]);
      CanvasValue.drawPath(
        PathValue,
        Paint()
          ..shader = LinearGradient(
            begin: Alignment.topCenter,
            end: Alignment.bottomCenter,
            colors: [
              ColorValue,
              Color.lerp(ColorValue, Color(Fills[3]), Index < 4 ? .44 : .06)!,
            ],
          ).createShader(PathValue.getBounds()),
      );
    }

    CanvasValue.save();
    if (!Warm) {
      CanvasValue.translate(W, 0);
      CanvasValue.scale(-1, 1);
    }
    Ridge(0, [
      .38,
      .44,
      .39,
      .46,
      .38,
      .44,
      .49,
      .44,
      .47,
      .40,
      .46,
    ], Base: .60);
    Ridge(1, [
      .28,
      .40,
      .46,
      .52,
      .47,
      .49,
      .54,
      .53,
      .55,
      .49,
      .44,
    ], Base: .60);
    Ridge(2, [
      .56,
      .52,
      .55,
      .52,
      .55,
      .56,
      .58,
      .54,
      .49,
      .42,
      .35,
    ], Base: .601);
    Ridge(3, [
      .34,
      .44,
      .48,
      .56,
      .57,
      .61,
      .62,
      .62,
      .62,
      .62,
      .62,
    ], Base: .614);
    CanvasValue.restore();

    final Glint = Paint()..strokeCap = StrokeCap.round;
    for (var I = 0; I < (Unit < 120 ? 85 : 800); ++I) {
      final Distance = Random.nextDouble();
      final X =
          Sun.dx +
          (Random.nextDouble() + Random.nextDouble() - 1) *
              W *
              (.04 + Distance * .3);
      final Y = H * (.62 + Distance * .38);
      Glint.color = const Color(
        0xfffff7c6,
      ).withValues(alpha: (1 - Distance) * Random.nextDouble() * .8);
      Glint.strokeWidth = Unit * (.0008 + Random.nextDouble() * .003);
      CanvasValue.drawLine(
        Offset(X, Y),
        Offset(X + W * .032 * Random.nextDouble(), Y),
        Glint,
      );
    }
    CanvasValue.save();
    if (!Warm) {
      CanvasValue.translate(W, 0);
      CanvasValue.scale(-1, 1);
    }
    Ridge(4, [
      .55,
      .58,
      .65,
      .68,
      .75,
      .75,
      .80,
      .70,
      .61,
      .55,
      .46,
    ], Base: .69);
    Ridge(5, [.49, .57, .63, .72, .81, .84, .9, .83, .77, .69, .61]);
    CanvasValue.restore();

    final BirdInk = Paint()..color = Color(Tones.last).withValues(alpha: .8);
    for (final (X, Y, Scale) in const [
      (.34, .24, .020),
      (.39, .215, .013),
      (.415, .255, .009),
      (.305, .29, .010),
    ]) {
      final R = Unit * Scale;
      CanvasValue.save();
      CanvasValue.translate(W * (Warm ? X : 1 - X), H * Y);
      CanvasValue.rotate(Random.nextDouble() * .45 - .22);
      CanvasValue.drawPath(
        Path()
          ..moveTo(-R, -R * .4)
          ..quadraticBezierTo(-R * .36, -R * .45, 0, 0)
          ..quadraticBezierTo(R * .35, -R * .48, R, -R * .41)
          ..quadraticBezierTo(R * .35, -R * .29, 0, R * .21)
          ..quadraticBezierTo(-R * .4, -R * .29, -R, -R * .4),
        BirdInk,
      );
      CanvasValue.restore();
    }
    CanvasValue.restore();
  }

  @override
  bool shouldRepaint(_Ridges Old) => Scene != Old.Scene || Focus != Old.Focus;
}
