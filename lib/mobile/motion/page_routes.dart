import 'package:material_ui/material_ui.dart';

/// ColorOS 17 官方 `Animation.COUI.Activity` 页面推进转场（350ms, cubic-bezier(0.3, 0.1, 0.3, 1.0), 底层 -30% 视差）。
Route<T> ColorOsPageRoute<T>(WidgetBuilder Builder) => PageRouteBuilder<T>(
  transitionDuration: const Duration(milliseconds: 350),
  reverseTransitionDuration: const Duration(milliseconds: 320),
  maintainState: true,
  pageBuilder: (Context, _, __) => Builder(Context),
  transitionsBuilder: _BuildSlideTransition,
);

/// 全屏沉浸式远控桌面专用转场（COUI 17 阻尼缩放淡入淡出）。
Route<T> ColorOsDesktopPageRoute<T>(WidgetBuilder Builder) =>
    PageRouteBuilder<T>(
      transitionDuration: const Duration(milliseconds: 300),
      reverseTransitionDuration: const Duration(milliseconds: 250),
      maintainState: true,
      opaque: false,
      pageBuilder: (Context, _, __) => Builder(Context),
      transitionsBuilder: (Context, Primary, _, Child) {
        if (MediaQuery.disableAnimationsOf(Context)) return Child;
        const Forward = Cubic(0.3, 0.1, 0.3, 1.0);
        final CurveValue = Primary.status == AnimationStatus.reverse
            ? Forward.flipped
            : Forward;
        final Curved = Primary.drive(CurveTween(curve: CurveValue));
        final ScaleAnim = Curved.drive(Tween<double>(begin: 0.93, end: 1.0));
        return FadeTransition(
          opacity: Curved,
          child: ScaleTransition(scale: ScaleAnim, child: Child),
        );
      },
    );

/// 用于 Navigator.pages 的 ColorOS 17 横向推进 Page。
class ColorOsTransitionPage<T> extends Page<T> {
  const ColorOsTransitionPage({required this.Child, super.key, super.name});

  final Widget Child;

  @override
  Route<T> createRoute(BuildContext Context) => _ColorOsPageRoute<T>(this);
}

class _ColorOsPageRoute<T> extends PageRoute<T> {
  _ColorOsPageRoute(ColorOsTransitionPage<T> PageValue)
    : super(settings: PageValue);

  ColorOsTransitionPage<T> get _Page => settings as ColorOsTransitionPage<T>;

  @override
  bool get maintainState => true;

  @override
  Color? get barrierColor => null;

  @override
  String? get barrierLabel => null;

  @override
  Duration get transitionDuration => const Duration(milliseconds: 350);

  @override
  Duration get reverseTransitionDuration => const Duration(milliseconds: 320);

  @override
  Widget buildPage(
    BuildContext Context,
    Animation<double> Primary,
    Animation<double> Secondary,
  ) => _Page.Child;

  @override
  Widget buildTransitions(
    BuildContext Context,
    Animation<double> Primary,
    Animation<double> Secondary,
    Widget Child,
  ) => _BuildSlideTransition(Context, Primary, Secondary, Child);
}

Widget _BuildSlideTransition(
  BuildContext Context,
  Animation<double> Primary,
  Animation<double> Secondary,
  Widget Child,
) {
  final Reduced = MediaQuery.disableAnimationsOf(Context);
  const CouiCurve = Cubic(0.3, 0.1, 0.3, 1.0);
  final InCurve = Primary.status == AnimationStatus.reverse
      ? CouiCurve.flipped
      : CouiCurve;
  final OutCurve = Secondary.status == AnimationStatus.reverse
      ? CouiCurve.flipped
      : CouiCurve;

  final SlideIn = Primary.drive(
    Tween<Offset>(
      begin: const Offset(1.0, 0.0),
      end: Offset.zero,
    ).chain(CurveTween(curve: InCurve)),
  );
  final SlideOut = Secondary.drive(
    Tween<Offset>(
      begin: Offset.zero,
      end: const Offset(-0.30, 0.0),
    ).chain(CurveTween(curve: OutCurve)),
  );
  final DimOut = Secondary.drive(
    Tween<double>(begin: 0.0, end: 0.12).chain(CurveTween(curve: OutCurve)),
  );

  return SlideTransition(
    position: Reduced ? const AlwaysStoppedAnimation(Offset.zero) : SlideOut,
    child: SlideTransition(
      position: Reduced ? const AlwaysStoppedAnimation(Offset.zero) : SlideIn,
      // 遮罩单独刷新，进出转场的边界不改变原页面在组件树中的位置。
      child: Stack(
        fit: StackFit.passthrough,
        children: [
          Child,
          Positioned.fill(
            child: IgnorePointer(
              child: AnimatedBuilder(
                animation: Reduced ? kAlwaysDismissedAnimation : DimOut,
                builder: (_, _) => Reduced || DimOut.value == 0
                    ? const SizedBox.shrink()
                    : ColoredBox(
                        color: Colors.black.withValues(alpha: DimOut.value),
                      ),
              ),
            ),
          ),
        ],
      ),
    ),
  );
}
