import 'dart:math' as math;

import 'package:flutter_svg/flutter_svg.dart' show SvgPicture;
import 'package:material_ui/material_ui.dart';

import '../../core/os_icons.dart';
import '../../core/workspace_icons.dart';
import 'tokens.dart';

/// 已知平台使用对应系统标记，只有未知系统才回退到设备类型图标。
class OsDeviceIcon extends StatelessWidget {
  const OsDeviceIcon(
    this.System, {
    super.key,
    this.SizeValue = 18,
    this.ColorOverride,
  });
  final String System;
  final double SizeValue;
  final Color? ColorOverride;

  @override
  Widget build(BuildContext Context) {
    final Type = System.trim().toLowerCase();
    final T = FluentTokens.FromContext(Context);
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Brand = switch (Type) {
      _ when Type.contains('android') => OsBrandIcons.Android,
      _
          when Type.contains('mac') ||
              Type.contains('darwin') ||
              Type.contains('ios') ||
              Type.contains('iphone') ||
              Type.contains('ipad') ||
              Type.contains('apple') =>
        OsBrandIcons.Apple,
      _ when Type.startsWith('win') || Type.contains('windows') =>
        OsBrandIcons.Windows,
      _ when Type.contains('ubuntu') => OsBrandIcons.Ubuntu,
      _ when Type.contains('debian') => OsBrandIcons.Debian,
      _ when Type.contains('fedora') => OsBrandIcons.Fedora,
      _ when Type.contains('arch linux') || Type.contains('archlinux') =>
        OsBrandIcons.ArchLinux,
      _ when Type.contains('linux') => OsBrandIcons.Linux,
      _ => null,
    };
    final Ink = switch (Brand) {
      OsBrandIcons.Windows =>
        Dark ? const Color(0xff58baff) : const Color(0xff0876da),
      OsBrandIcons.Android =>
        Dark ? const Color(0xff63d6a2) : const Color(0xff128358),
      OsBrandIcons.Ubuntu => const Color(0xffe95420),
      OsBrandIcons.Debian => const Color(0xffd5275e),
      OsBrandIcons.Fedora || OsBrandIcons.ArchLinux => T.Accent,
      _ => ColorOverride ?? T.Ink,
    };
    final Mark = Brand == null
        ? FluentLineIcon(
            Type.contains('tablet')
                ? WorkspaceSymbols.Tablet
                : Type.contains('mobile') ||
                      Type.contains('phone') ||
                      Type.contains('harmony')
                ? WorkspaceSymbols.Smartphone
                : WorkspaceSymbols.Laptop,
            ColorValue: Ink,
            SizeValue: SizeValue,
          )
        : OsSvgIcon(Data: Brand, ColorValue: Ink, SizeValue: SizeValue);
    return Type.isEmpty ? Mark : Tooltip(message: System, child: Mark);
  }
}

class PaperKiteBrandMark extends StatelessWidget {
  const PaperKiteBrandMark({super.key, this.SizeValue = 20});
  final double SizeValue;

  @override
  Widget build(BuildContext Context) => SvgPicture.asset(
    'assets/icons/paperkite.svg',
    width: SizeValue,
    height: SizeValue,
    excludeFromSemantics: true,
  );
}

class AccountAvatar extends StatelessWidget {
  const AccountAvatar({super.key, required this.User, required this.Ink});
  final String User;
  final Color Ink;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Stack(
      children: [
        FluentLineIcon(WorkspaceSymbols.User, SizeValue: 16, ColorValue: Ink),
        if (User.trim().isNotEmpty)
          Positioned(
            right: 0,
            bottom: 0,
            child: DecoratedBox(
              decoration: BoxDecoration(
                shape: BoxShape.circle,
                color: MediaQuery.highContrastOf(Context) ? Ink : T.IconAccent,
                border: Border.all(color: T.MicaBase),
              ),
              child: const SizedBox.square(dimension: 5),
            ),
          ),
      ],
    );
  }
}

/// 按实际像素密度绘制小尺寸轮廓。未覆盖的符号沿用随包字体。
class FluentLineIcon extends StatelessWidget {
  const FluentLineIcon(
    this.Glyph, {
    super.key,
    this.SizeValue = 17,
    this.ColorValue,
    this.Active = false,
    this.Disabled = false,
  });

  final IconData Glyph;
  final double SizeValue;
  final Color? ColorValue;
  final bool Active;
  final bool Disabled;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Stroke = ColorValue ?? (Active ? T.Ink : T.IconInk);
    final Drawing = _Shapes[Glyph];
    if (Drawing == null) {
      return Icon(
        Glyph,
        size: SizeValue,
        color: ColorValue ?? (Active ? T.Accent : T.IconInk),
      );
    }
    final Single = Disabled || MediaQuery.highContrastOf(Context);
    return CustomPaint(
      size: Size.square(SizeValue),
      painter: _LineArtPainter(
        Drawing,
        Stroke,
        Single ? Stroke : T.IconAccent,
        MediaQuery.devicePixelRatioOf(Context),
      ),
    );
  }
}

typedef _LineArt = void Function(_IconGrid Grid);

class _LineArtPainter extends CustomPainter {
  const _LineArtPainter(this.Art, this.Ink, this.Accent, this.Dpr);
  final _LineArt Art;
  final Color Ink;
  final Color Accent;
  final double Dpr;

  @override
  void paint(Canvas Target, Size Bounds) {
    if (Bounds.isEmpty) return;
    final UnitPx = Bounds.shortestSide * Dpr / 16;
    final WidthPx = math.max(1.0, UnitPx.roundToDouble());
    // 居中布局可能带来半个 DIP 的平移。奇数像素线宽落在半像素中心，偶数落在整数中心。
    final Matrix = Target.getTransform();
    final Origin = Offset(Matrix[12], Matrix[13]);
    final CenterPx = Bounds.center(Origin) * Dpr;
    final Half = WidthPx / 2;
    double Snap(double Value) => (Value - Half).roundToDouble() + Half;
    final AnchorPx = Offset(Snap(CenterPx.dx), Snap(CenterPx.dy));
    final Anchor = AnchorPx / Dpr - Origin;
    Target.save();
    Target.translate(Anchor.dx, Anchor.dy);
    Art(
      _IconGrid(Target, Ink, Accent, Dpr, UnitPx, WidthPx, CenterPx - AnchorPx),
    );
    Target.restore();
  }

  @override
  bool shouldRepaint(_LineArtPainter Old) =>
      Old.Art != Art ||
      Old.Ink != Ink ||
      Old.Accent != Accent ||
      Old.Dpr != Dpr;
}

/// 16 格图纸以中心为原点。直线按对称距离取整，曲线控制点保留连续坐标。
class _IconGrid {
  _IconGrid(
    this._Target,
    this._Ink,
    this._Accent,
    this._Dpr,
    this._UnitPx,
    this._WidthPx,
    this._CenterErrorPx,
  ) {
    _Pen.strokeWidth = _WidthPx / _Dpr;
  }

  final Canvas _Target;
  final Color _Ink;
  final Color _Accent;
  final double _Dpr;
  final double _UnitPx;
  final double _WidthPx;
  final Offset _CenterErrorPx;
  final _Pen = Paint()
    ..strokeCap = StrokeCap.round
    ..strokeJoin = StrokeJoin.round;

  // P 用于像素对齐的锚点，C 用于不取整的曲线和圆角。
  double P(double Value) => (Value * _UnitPx).roundToDouble() / _Dpr;
  double C(double Value) => Value * _UnitPx / _Dpr;

  Paint _Stroke(bool Accent) => _Pen
    ..color = Accent ? _Accent : _Ink
    ..style = PaintingStyle.stroke;

  void Stroke(Path Shape, {bool Accent = false}) =>
      _Target.drawPath(Shape, _Stroke(Accent));

  void Line(
    double X1,
    double Y1,
    double X2,
    double Y2, {
    bool Accent = false,
  }) => _Target.drawLine(
    Offset(P(X1), P(Y1)),
    Offset(P(X2), P(Y2)),
    _Stroke(Accent),
  );

  void Box(
    double L,
    double T,
    double R,
    double B, {
    double Corner = 1.5,
    bool Accent = false,
  }) => _Target.drawRRect(
    RRect.fromLTRBR(P(L), P(T), P(R), P(B), Radius.circular(C(Corner))),
    _Stroke(Accent),
  );

  void Ring(double X, double Y, double Radius, {bool Accent = false}) =>
      _Target.drawCircle(Offset(P(X), P(Y)), P(Radius), _Stroke(Accent));

  void Dot(double X, double Y, {double Diameter = 2, bool Accent = false}) {
    final RadiusPx = math.max(1.0, (Diameter * _UnitPx).roundToDouble()) / 2;
    // 实心圆点和轮廓的奇偶性可能不同，单独对齐外沿。
    final Phase = RadiusPx - _WidthPx / 2;
    double Shift(double Error) =>
        ((Error - Phase).roundToDouble() + Phase) / _Dpr;
    final Center = Offset(
      P(X) + Shift(_CenterErrorPx.dx),
      P(Y) + Shift(_CenterErrorPx.dy),
    );
    _Target.drawCircle(
      Center,
      RadiusPx / _Dpr,
      _Stroke(Accent)..style = PaintingStyle.fill,
    );
  }
}

// 显示器给右下角的设备留出空白，避免重叠描边。
void _MonitorFrame(_IconGrid G) {
  final P = G.P;
  final Left = P(-6.25), Right = P(4.5), Top = P(-5.5), Bottom = P(2.5);
  final R = G.C(1.7);
  G.Stroke(
    Path()
      ..moveTo(P(-1.25), Bottom)
      ..lineTo(Left + R, Bottom)
      ..quadraticBezierTo(Left, Bottom, Left, Bottom - R)
      ..lineTo(Left, Top + R)
      ..quadraticBezierTo(Left, Top, Left + R, Top)
      ..lineTo(Right - R, Top)
      ..quadraticBezierTo(Right, Top, Right, Top + R)
      ..lineTo(Right, P(-3.25)),
  );
  G.Line(-3, 2.5, -3, 5.5);
  G.Line(-5, 5.5, -1.25, 5.5);
}

void _Assistance(_IconGrid G) {
  final C = G.C;
  G.Stroke(
    Path()
      ..moveTo(C(-6), C(2.1))
      ..lineTo(C(-3.5), C(1.1))
      ..quadraticBezierTo(C(-2.7), C(.8), C(-1.8), C(1.1))
      ..lineTo(C(.5), C(1.9))
      ..cubicTo(C(1.7), C(2.3), C(1.3), C(3.8), C(.1), C(3.6))
      ..lineTo(C(-1.7), C(3.3))
      ..moveTo(C(.8), C(3.5))
      ..lineTo(C(4.7), C(1.5))
      ..cubicTo(C(6.1), C(.8), C(7), C(2.5), C(5.7), C(3.3))
      ..lineTo(C(1.1), C(6))
      ..quadraticBezierTo(C(.2), C(6.5), C(-.9), C(6.2))
      ..lineTo(C(-6), C(4.8)),
  );
  G.Stroke(
    Path()
      ..moveTo(C(.5), C(-.8))
      ..cubicTo(C(-.7), C(-1.6), C(-3), C(-3.1), C(-3), C(-4.6))
      ..cubicTo(C(-3), C(-6.7), C(-.8), C(-7.1), C(.5), C(-5.6))
      ..cubicTo(C(1.8), C(-7.1), C(4), C(-6.7), C(4), C(-4.6))
      ..cubicTo(C(4), C(-3.1), C(1.7), C(-1.6), C(.5), C(-.8))
      ..close(),
    Accent: true,
  );
}

void _Inbox(_IconGrid G) {
  final P = G.P;
  final Edge = P(6.1), Lip = P(1), Base = P(5.5), R = G.C(1.6);
  G.Stroke(
    Path()
      ..moveTo(P(-4.7), P(-2.8))
      ..lineTo(-Edge, Lip)
      ..lineTo(-Edge, Base - R)
      ..quadraticBezierTo(-Edge, Base, -Edge + R, Base)
      ..lineTo(Edge - R, Base)
      ..quadraticBezierTo(Edge, Base, Edge, Base - R)
      ..lineTo(Edge, Lip)
      ..lineTo(P(4.7), P(-2.8))
      ..moveTo(-Edge, Lip)
      ..lineTo(P(-3), Lip)
      ..lineTo(P(-1.5), P(2.7))
      ..lineTo(P(1.5), P(2.7))
      ..lineTo(P(3), Lip)
      ..lineTo(Edge, Lip),
  );
  final Arm = P(2.4);
  G.Stroke(
    Path()
      ..moveTo(0, P(-6))
      ..lineTo(0, 0)
      ..moveTo(-Arm, -Arm)
      ..lineTo(0, 0)
      ..lineTo(Arm, -Arm),
    Accent: true,
  );
}

void _Settings(_IconGrid G) {
  // 四个相同的象限，每段两齿。齿肩用短曲线过渡，齿顶与中心环同心。
  final Unit = G.P(6.2) / 6;
  final Gear = Path()..moveTo(-.7 * Unit, -6 * Unit);
  for (final (Cos, Sin) in const [(1, 0), (0, 1), (-1, 0), (0, -1)]) {
    double X(double A, double B) => (Cos * A - Sin * B) * Unit;
    double Y(double A, double B) => (Sin * A + Cos * B) * Unit;
    void Line(double A, double B) => Gear.lineTo(X(A, B), Y(A, B));
    void Corner(double A, double B, double C, double D) =>
        Gear.quadraticBezierTo(X(A, B), Y(A, B), X(C, D), Y(C, D));

    Line(.7, -6);
    Corner(1.1, -6, 1.25, -5.5);
    Line(1.5, -4.75);
    Corner(2, -4.6, 2.35, -4.38);
    Line(3.12, -4.76);
    Corner(3.55, -4.97, 3.85, -4.65);
    Line(4.65, -3.85);
    Corner(4.97, -3.55, 4.76, -3.12);
    Line(4.38, -2.35);
    Corner(4.6, -2, 4.75, -1.5);
    Line(5.5, -1.25);
    Corner(6, -1.1, 6, -.7);
  }
  G.Stroke(Gear..close());
  G.Ring(0, 0, 2.2, Accent: true);
}

void _Cast(_IconGrid G) {
  final P = G.P;
  final Edge = P(6), Height = P(5), R = G.C(1.6);
  G.Stroke(
    Path()
      ..moveTo(-Edge, P(-2.2))
      ..lineTo(-Edge, -Height + R)
      ..quadraticBezierTo(-Edge, -Height, -Edge + R, -Height)
      ..lineTo(Edge - R, -Height)
      ..quadraticBezierTo(Edge, -Height, Edge, -Height + R)
      ..lineTo(Edge, Height - R)
      ..quadraticBezierTo(Edge, Height, Edge - R, Height)
      ..lineTo(P(1.2), Height),
  );
  final Waves = Path();
  for (final Radius in [P(2.7), P(5)]) {
    Waves.addArc(
      Rect.fromCircle(center: Offset(-Edge, Height), radius: Radius),
      -math.pi / 2,
      math.pi / 2,
    );
  }
  G.Stroke(Waves, Accent: true);
  G.Dot(-6, 5, Diameter: 1.6, Accent: true);
}

final _Shapes = <IconData, _LineArt>{
  WorkspaceSymbols.MonitorSmartphone: (G) {
    _MonitorFrame(G);
    G.Box(1.25, -1, 6.25, 6, Corner: 1.15, Accent: true);
    G.Line(3.2, 4, 4.3, 4, Accent: true);
  },
  WorkspaceSymbols.LayoutGrid: (G) {
    G.Box(-5.7, -5.7, -1.5, -1.5, Corner: 1);
    G.Box(1.5, -5.7, 5.7, -1.5, Corner: 1);
    G.Box(-5.7, 1.5, -1.5, 5.7, Corner: 1);
    G.Box(1.5, 1.5, 5.7, 5.7, Corner: 1, Accent: true);
  },
  WorkspaceSymbols.HandHeart: _Assistance,
  WorkspaceSymbols.Inbox: _Inbox,
  WorkspaceSymbols.Settings: _Settings,
  WorkspaceSymbols.ScreenShare: _Cast,
  WorkspaceSymbols.User: (G) {
    final Shoulder = G.P(5), Base = G.P(5.75), Rise = G.C(.4);
    G.Ring(0, -3.4, 2.6);
    G.Stroke(
      Path()
        ..moveTo(-Shoulder, Base)
        ..cubicTo(-Shoulder, Rise, Shoulder, Rise, Shoulder, Base),
    );
  },
  WorkspaceSymbols.Ellipsis: (G) {
    G.Dot(-4.5, 0);
    G.Dot(0, 0);
    G.Dot(4.5, 0);
  },
  WorkspaceSymbols.SlidersHorizontal: (G) {
    G.Line(-6, -3, -4, -3);
    G.Line(0, -3, 6, -3);
    G.Line(-6, 3, 0, 3);
    G.Line(4, 3, 6, 3);
    G.Ring(-2, -3, 2, Accent: true);
    G.Ring(2, 3, 2, Accent: true);
  },
  WorkspaceSymbols.Monitor: (G) {
    G.Box(-6.2, -5.5, 6.2, 2.5);
    G.Line(0, 2.5, 0, 5.5);
    G.Line(-3, 5.5, 3, 5.5, Accent: true);
  },
  WorkspaceSymbols.MonitorCog: (G) {
    _MonitorFrame(G);
    G.Ring(3.5, 2.8, 2, Accent: true);
    G.Line(3.5, -.2, 3.5, .8, Accent: true);
    G.Line(3.5, 4.8, 3.5, 5.8, Accent: true);
    G.Line(.5, 2.8, 1.5, 2.8, Accent: true);
    G.Line(5.5, 2.8, 6.5, 2.8, Accent: true);
  },
  WorkspaceSymbols.Laptop: (G) {
    G.Box(-5.2, -4.7, 5.2, 2.3, Corner: 1.2);
    G.Line(-6.4, 4.7, 6.4, 4.7, Accent: true);
  },
  WorkspaceSymbols.Tablet: (G) {
    G.Box(-5, -6.2, 5, 6.2);
    G.Line(-1.5, 4, 1.5, 4, Accent: true);
  },
  WorkspaceSymbols.Smartphone: (G) {
    G.Box(-3.7, -6.3, 3.7, 6.3);
    G.Line(-1, 4, 1, 4, Accent: true);
  },
  WorkspaceSymbols.PictureInPicture2: (G) {
    G.Box(-6.2, -5, 6.2, 5);
    G.Box(-.5, -.4, 3.8, 2.8, Corner: .65, Accent: true);
  },
  WorkspaceSymbols.Info: (G) {
    G.Ring(0, 0, 6.2);
    G.Line(0, 0, 0, 3, Accent: true);
    G.Dot(0, -3, Diameter: 1.4, Accent: true);
  },
  WorkspaceSymbols.Pencil: (G) {
    final C = G.C;
    G.Stroke(
      Path()
        ..moveTo(C(-5.2), C(2.1))
        ..lineTo(C(2.4), C(-5.5))
        ..quadraticBezierTo(C(3.7), C(-6.8), C(5.2), C(-5.2))
        ..quadraticBezierTo(C(6.8), C(-3.7), C(5.5), C(-2.4))
        ..lineTo(C(-2.1), C(5.2))
        ..lineTo(C(-6), C(6))
        ..close(),
    );
    G.Line(1, -4, 4, -1, Accent: true);
  },
  WorkspaceSymbols.Pin: (G) {
    final C = G.C;
    G.Line(0, -6, 6, 0);
    G.Stroke(
      Path()
        ..moveTo(C(.9), C(-5.1))
        ..lineTo(C(-2.6), C(-2.3))
        ..quadraticBezierTo(C(-4.5), C(-2.6), C(-5.5), C(-1.5))
        ..lineTo(C(1.5), C(5.5))
        ..quadraticBezierTo(C(2.6), C(4.5), C(2.3), C(2.6))
        ..lineTo(C(5.1), C(-.9)),
    );
    G.Line(-2, 2, -6, 6, Accent: true);
  },
  WorkspaceSymbols.ShieldCheck: (G) {
    final P = G.P, C = G.C;
    final Edge = P(5.4), Top = P(-4);
    G.Stroke(
      Path()
        ..moveTo(0, P(-6.4))
        ..quadraticBezierTo(C(2.6), C(-4.4), Edge, Top)
        ..lineTo(Edge, 0)
        ..quadraticBezierTo(Edge, C(3.6), 0, P(6.4))
        ..quadraticBezierTo(-Edge, C(3.6), -Edge, 0)
        ..lineTo(-Edge, Top)
        ..quadraticBezierTo(C(-2.6), C(-4.4), 0, P(-6.4))
        ..close(),
    );
    G.Stroke(
      Path()
        ..moveTo(C(-2.2), 0)
        ..lineTo(C(-.65), C(1.55))
        ..lineTo(C(2.45), C(-1.55)),
      Accent: true,
    );
  },
  WorkspaceSymbols.Globe: (G) {
    G.Ring(0, 0, 6.2);
    G.Stroke(
      Path()..addOval(
        Rect.fromCenter(
          center: Offset.zero,
          width: G.P(2.5) * 2,
          height: G.P(6.2) * 2,
        ),
      ),
    );
    G.Line(-6.2, 0, 6.2, 0, Accent: true);
  },
  WorkspaceSymbols.LockKeyhole: (G) {
    final Arm = G.P(3), Base = G.P(-1);
    G.Stroke(
      Path()
        ..moveTo(-Arm, Base)
        ..lineTo(-Arm, -Arm)
        ..arcToPoint(Offset(Arm, -Arm), radius: Radius.circular(Arm))
        ..lineTo(Arm, Base),
    );
    G.Box(-5, -1, 5, 6);
    G.Line(0, 1.75, 0, 3.3, Accent: true);
  },
  WorkspaceSymbols.Network: (G) {
    G.Line(0, -2, 0, 0);
    G.Line(-4, 0, 4, 0);
    G.Line(-4, 0, -4, 2);
    G.Line(4, 0, 4, 2);
    G.Box(-6, 2, -2, 6, Corner: .9);
    G.Box(2, 2, 6, 6, Corner: .9);
    G.Box(-2, -6, 2, -2, Corner: .9, Accent: true);
  },
  WorkspaceSymbols.Palette: (G) {
    final C = G.C;
    G.Stroke(
      Path()
        ..moveTo(C(-4.8), C(2))
        ..lineTo(C(3.2), C(-5.6))
        ..cubicTo(C(5), C(-7.2), C(7.2), C(-5), C(5.6), C(-3.2))
        ..lineTo(C(-2), C(4.8))
        ..close(),
    );
    G.Stroke(
      Path()
        ..moveTo(C(-4.8), C(2))
        ..quadraticBezierTo(C(-6.4), C(2.8), C(-6), C(6))
        ..quadraticBezierTo(C(-2.8), C(6.4), C(-2), C(4.8)),
      Accent: true,
    );
  },
  WorkspaceSymbols.Image: (G) {
    final P = G.P;
    G.Box(-6, -5, 6, 5);
    G.Stroke(
      Path()
        ..moveTo(P(-6), P(3))
        ..lineTo(P(-2.5), P(-.5))
        ..lineTo(P(.7), P(2.7))
        ..lineTo(P(3.3), 0)
        ..lineTo(P(6), P(2.7)),
    );
    G.Dot(2.5, -2.5, Accent: true);
  },
  WorkspaceSymbols.Activity: (G) {
    final P = G.P;
    G.Stroke(
      Path()
        ..moveTo(P(-6), P(-5))
        ..lineTo(P(-6), P(5))
        ..lineTo(P(6), P(5)),
    );
    G.Stroke(
      Path()
        ..moveTo(P(-4), 0)
        ..lineTo(P(-2), 0)
        ..lineTo(P(-1), P(-4))
        ..lineTo(P(2), P(2))
        ..lineTo(P(3), P(-1))
        ..lineTo(P(6), P(-1)),
      Accent: true,
    );
  },
  WorkspaceSymbols.Gauge: (G) {
    final R = G.P(6);
    G.Stroke(
      Path()
        ..addArc(
          Rect.fromCircle(center: Offset(0, G.P(1)), radius: R),
          math.pi * 5 / 6,
          math.pi * 4 / 3,
        )
        ..close(),
    );
    G.Line(0, -5, 0, -3.5);
    G.Line(0, 1, 3, -2, Accent: true);
  },
  WorkspaceSymbols.Plus: (G) {
    G.Ring(0, 0, 6.2);
    G.Line(-3, 0, 3, 0, Accent: true);
    G.Line(0, -3, 0, 3, Accent: true);
  },
  WorkspaceSymbols.RefreshCw: (G) {
    final Edge = G.P(5.7), Tip = G.P(-2);
    G.Stroke(
      Path()
        ..addArc(
          Rect.fromCircle(center: Offset.zero, radius: Edge),
          0,
          math.pi * 1.75,
        )
        ..lineTo(Edge, Tip)
        ..moveTo(Edge, -Edge)
        ..lineTo(Edge, Tip)
        ..lineTo(-Tip, Tip),
    );
  },
  WorkspaceSymbols.SquareTerminal: (G) {
    final P = G.P;
    G.Box(-6.2, -5, 6.2, 5);
    G.Stroke(
      Path()
        ..moveTo(P(-3.5), P(-2))
        ..lineTo(P(-1.5), 0)
        ..lineTo(P(-3.5), P(2)),
      Accent: true,
    );
    G.Line(0, 2, 3.5, 2, Accent: true);
  },
  WorkspaceSymbols.Copy: (G) {
    final P = G.P;
    G.Stroke(
      Path()
        ..moveTo(P(2), P(-4))
        ..lineTo(P(2), P(-5))
        ..quadraticBezierTo(P(2), P(-6), P(1), P(-6))
        ..lineTo(P(-5), P(-6))
        ..quadraticBezierTo(P(-6), P(-6), P(-6), P(-5))
        ..lineTo(P(-6), P(1))
        ..quadraticBezierTo(P(-6), P(2), P(-5), P(2))
        ..lineTo(P(-4), P(2)),
    );
    G.Box(-2.5, -2.5, 6, 6, Accent: true);
  },
  WorkspaceSymbols.QrCode: (G) {
    G.Box(-6, -6, -1.5, -1.5, Corner: .4);
    G.Box(1.5, -6, 6, -1.5, Corner: .4);
    G.Box(-6, 1.5, -1.5, 6, Corner: .4);
    G.Dot(-3.75, -3.75, Diameter: 1);
    G.Dot(3.75, -3.75, Diameter: 1);
    G.Dot(-3.75, 3.75, Diameter: 1);
    G.Line(1.5, 1.5, 3.75, 1.5, Accent: true);
    G.Line(1.5, 3.75, 1.5, 6, Accent: true);
    G.Line(3.75, 6, 6, 6, Accent: true);
    G.Line(6, 6, 6, 3.75, Accent: true);
  },
};
