import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'coloros_icons.dart';
import 'coloros_luminous.dart';
import '../motion/coloros_motion.dart';
import '../core/device_identity.dart';

export 'coloros_luminous.dart';
export '../motion/coloros_motion.dart';

/// 移动端全局外观模式真源（支持「跟随系统 / 浅色 / 深色」实时切换与持久化）。
final ValueNotifier<ThemeMode> MobileThemeMode = ValueNotifier<ThemeMode>(
  ThemeMode.system,
);
int _ThemeRevision = 0;
ThemeMode _StoredTheme = ThemeMode.system;

Future<void> LoadMobileThemeMode() async {
  final Revision = _ThemeRevision;
  try {
    final Stored = await MobileStore().ReadAfterWrites('appearance');
    if (Revision != _ThemeRevision) return;
    _StoredTheme = switch (Stored) {
      'light' => ThemeMode.light,
      'dark' => ThemeMode.dark,
      _ => ThemeMode.system,
    };
    MobileThemeMode.value = _StoredTheme;
  } catch (_) {}
}

Future<void> SetMobileThemeMode(
  ThemeMode Mode, {
  VoidCallback? OnFailure,
}) async {
  final Revision = ++_ThemeRevision;
  MobileThemeMode.value = Mode;
  final Name = switch (Mode) {
    ThemeMode.light => 'light',
    ThemeMode.dark => 'dark',
    ThemeMode.system => 'system',
  };
  try {
    await MobileStore().Write('appearance', Name);
    _StoredTheme = Mode;
  } catch (_) {
    // 存储按键串行写入。较早操作失败时，不能覆盖用户刚刚选择的新主题。
    if (Revision != _ThemeRevision) return;
    MobileThemeMode.value = _StoredTheme;
    OnFailure?.call();
  }
}

/// ColorOS 17（COUI 17）官方实机标定语义色阶。
abstract final class ColorOsPalette {
  static Color Accent(bool Dark) =>
      Dark ? const Color(0xFF1A8CFF) : const Color(0xFF0080FF);
  static Color AccentText(bool Dark) =>
      Dark ? const Color(0xFF5C9DFF) : const Color(0xFF0080FF);
  static Color OnAccent(bool Dark) => const Color(0xFFFFFFFF);
  static Color AccentSubtle(bool Dark) =>
      Dark ? const Color(0x331A8CFF) : const Color(0x1F0080FF);
  static Color AccentBorder(bool Dark) =>
      Dark ? const Color(0x665C9DFF) : const Color(0x520080FF);
  static Color AccentMint(bool Dark) =>
      Dark ? const Color(0xFF1AB883) : const Color(0xFF00CC88);
  static Color AccentGreen(bool Dark) =>
      Dark ? const Color(0xFF24B232) : const Color(0xFF00BD13);
  static Color AccentViolet(bool Dark) =>
      Dark ? const Color(0xFF7161FF) : const Color(0xFF5A47FF);
  static Color AccentAmber(bool Dark) =>
      Dark ? const Color(0xFFF08222) : const Color(0xFFFF7700);
  static Color AccentRed(bool Dark) =>
      Dark ? const Color(0xFFFF6C61) : const Color(0xFFDB382C);
  static Color AccentGray(bool Dark) =>
      Dark ? const Color(0xFF8E939D) : const Color(0xFF6B7280);

  static Color Canvas(bool Dark) =>
      Dark ? const Color(0xFF000000) : const Color(0xFFF0F1F2);
  static Color Layer(bool Dark) =>
      Dark ? const Color(0xFF000000) : const Color(0xFFF0F1F2);
  static Color Surface(bool Dark) =>
      Dark ? const Color(0xFF1C1C1E) : const Color(0xFFFFFFFF);
  static Color SurfaceElevated(bool Dark) =>
      Dark ? const Color(0xFF242426) : const Color(0xFFFFFFFF);
  static Color SurfaceSubtle(bool Dark) =>
      Dark ? const Color(0xFF2C2C2E) : const Color(0xFFF0F1F2);
  static Color ControlBg(bool Dark) =>
      Dark ? const Color(0xFF2C2C2E) : const Color(0xFFF0F1F2);
  static Color Hairline(bool Dark) =>
      Dark ? const Color(0x1FFFFFFF) : const Color(0x14000000);
  static Color ControlStroke(bool Dark) =>
      Dark ? const Color(0x1FFFFFFF) : const Color(0x14000000);

  static Color Ink(bool Dark) =>
      Dark ? const Color(0xE6FFFFFF) : const Color(0xE6000000);
  static Color Muted(bool Dark) =>
      Dark ? const Color(0x8AFFFFFF) : const Color(0x8A000000);
  static Color SecondaryVariant(bool Dark) =>
      Dark ? const Color(0x66FFFFFF) : const Color(0x66000000);
  static Color Tertiary(bool Dark) =>
      Dark ? const Color(0x42FFFFFF) : const Color(0x42000000);
  static Color PressTint(bool Dark) =>
      Dark ? const Color(0x1FFFFFFF) : const Color(0x14000000);
  static Color Mask(bool Dark) =>
      Dark ? const Color(0x99000000) : const Color(0x33000000);
}

/// 专用于移动端与平板端的 ColorOS 17（流体设计 / 凝光视效）ThemeData。
ThemeData BuildColorOsTheme(Brightness BrightnessValue) {
  final Dark = BrightnessValue == Brightness.dark;
  final Accent = ColorOsPalette.Accent(Dark);
  final AccentText = ColorOsPalette.AccentText(Dark);
  final OnAccent = ColorOsPalette.OnAccent(Dark);
  final AccentSubtle = ColorOsPalette.AccentSubtle(Dark);
  final Canvas = ColorOsPalette.Canvas(Dark);
  final CardColor = ColorOsPalette.Surface(Dark);
  final ElevatedColor = ColorOsPalette.SurfaceElevated(Dark);
  final Subtle = ColorOsPalette.SurfaceSubtle(Dark);
  final ControlBg = ColorOsPalette.ControlBg(Dark);
  final Ink = ColorOsPalette.Ink(Dark);
  final Muted = ColorOsPalette.Muted(Dark);
  final Hairline = ColorOsPalette.Hairline(Dark);
  final FieldFill = Dark ? const Color(0xFF1F2024) : const Color(0xFFFFFFFF);

  final Scheme =
      ColorScheme.fromSeed(
        seedColor: Accent,
        brightness: BrightnessValue,
      ).copyWith(
        primary: Accent,
        onPrimary: OnAccent,
        primaryContainer: AccentSubtle,
        onPrimaryContainer: AccentText,
        secondary: ColorOsPalette.AccentMint(Dark),
        secondaryContainer: Subtle,
        onSecondaryContainer: AccentText,
        surface: Canvas,
        onSurface: Ink,
        onSurfaceVariant: Muted,
        outlineVariant: Hairline,
        outline: ColorOsPalette.ControlStroke(Dark),
        surfaceTint: Colors.transparent,
        surfaceContainerLowest: CardColor,
        surfaceContainerLow: Canvas,
        surfaceContainer: CardColor,
        surfaceContainerHigh: ElevatedColor,
        surfaceContainerHighest: Subtle,
        error: ColorOsPalette.AccentRed(Dark),
      );

  final CapsuleShape = const StadiumBorder();
  final FieldBorder = OutlineInputBorder(
    borderRadius: BorderRadius.circular(20),
    borderSide: BorderSide.none,
  );

  return ThemeData(
    useMaterial3: true,
    colorScheme: Scheme,
    scaffoldBackgroundColor: Canvas,
    dividerColor: Hairline,
    fontFamilyFallback: const [
      'OPPO Sans',
      'OPlusSans 3.0',
      'MiSans',
      'HarmonyOS Sans SC',
      'PingFang SC',
      'Noto Sans CJK SC',
      'sans-serif',
    ],
    appBarTheme: AppBarTheme(
      backgroundColor: Colors.transparent,
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      scrolledUnderElevation: 0,
      foregroundColor: Ink,
      titleTextStyle: TextStyle(
        color: Ink,
        fontSize: 18,
        fontWeight: FontWeight.w600,
        letterSpacing: -0.2,
      ),
    ),
    textTheme: TextTheme(
      headlineLarge: TextStyle(
        color: Ink,
        fontSize: 32,
        fontWeight: FontWeight.w600,
        letterSpacing: -0.5,
        height: 1.23,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      headlineSmall: TextStyle(
        color: Ink,
        fontSize: 24,
        fontWeight: FontWeight.w600,
        letterSpacing: -0.35,
        height: 1.22,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      titleLarge: TextStyle(
        color: Ink,
        fontSize: 20,
        fontWeight: FontWeight.w500,
        letterSpacing: -0.25,
        height: 1.24,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      titleMedium: TextStyle(
        color: Ink,
        fontSize: 16,
        fontWeight: FontWeight.w500,
        height: 1.28,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      titleSmall: TextStyle(
        color: Muted,
        fontSize: 13,
        fontWeight: FontWeight.w600,
        letterSpacing: 0.1,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      bodyLarge: TextStyle(
        color: Ink,
        fontSize: 15,
        height: 1.38,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      bodyMedium: TextStyle(
        color: Ink,
        fontSize: 14,
        height: 1.4,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      bodySmall: TextStyle(
        color: Muted,
        fontSize: 13,
        height: 1.36,
        fontFeatures: const [FontFeature.tabularFigures()],
      ),
      labelSmall: TextStyle(
        color: Muted,
        fontSize: 10.5,
        fontWeight: FontWeight.w500,
        height: 1.2,
      ),
    ),
    iconButtonTheme: IconButtonThemeData(
      style: IconButton.styleFrom(minimumSize: const Size(44, 44)),
    ),
    cardTheme: CardThemeData(
      color: CardColor,
      surfaceTintColor: Colors.transparent,
      elevation: 0,
      margin: const EdgeInsets.only(bottom: 12),
      shape: const ColorOsSquircleShape(RadiusValue: 24, Weight: 2.5),
    ),
    inputDecorationTheme: InputDecorationTheme(
      filled: true,
      fillColor: FieldFill,
      isDense: true,
      contentPadding: const EdgeInsets.symmetric(horizontal: 16, vertical: 13),
      border: FieldBorder,
      enabledBorder: FieldBorder,
      focusedBorder: OutlineInputBorder(
        borderRadius: BorderRadius.circular(20),
        borderSide: BorderSide(color: Accent, width: 1.5),
      ),
    ),
    filledButtonTheme: FilledButtonThemeData(
      style: FilledButton.styleFrom(
        elevation: 0,
        backgroundColor: Accent,
        foregroundColor: OnAccent,
        minimumSize: const Size(64, 44),
        padding: const EdgeInsets.symmetric(horizontal: 22, vertical: 10),
        shape: CapsuleShape,
        textStyle: const TextStyle(fontSize: 15, fontWeight: FontWeight.w600),
      ),
    ),
    outlinedButtonTheme: OutlinedButtonThemeData(
      style: OutlinedButton.styleFrom(
        elevation: 0,
        minimumSize: const Size(56, 44),
        padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 10),
        side: BorderSide.none,
        backgroundColor: ControlBg,
        foregroundColor: Ink,
        shape: CapsuleShape,
        textStyle: const TextStyle(fontSize: 14, fontWeight: FontWeight.w500),
      ),
    ),
    textButtonTheme: TextButtonThemeData(
      style: TextButton.styleFrom(
        foregroundColor: AccentText,
        shape: CapsuleShape,
        textStyle: const TextStyle(fontSize: 14, fontWeight: FontWeight.w600),
      ),
    ),
    dialogTheme: DialogThemeData(
      backgroundColor: ElevatedColor,
      surfaceTintColor: Colors.transparent,
      shape: const ColorOsSquircleShape(RadiusValue: 34, Weight: 3.0),
    ),
    bottomSheetTheme: BottomSheetThemeData(
      backgroundColor: ElevatedColor,
      surfaceTintColor: Colors.transparent,
      shape: const ColorOsSquircleShape(
        RadiusValue: 34,
        Weight: 3.0,
        TopOnly: true,
      ),
    ),
    chipTheme: ChipThemeData(
      shape: CapsuleShape,
      side: BorderSide.none,
      backgroundColor: ControlBg,
      selectedColor: Accent,
      labelStyle: TextStyle(
        fontSize: 13.5,
        fontWeight: FontWeight.w500,
        color: Ink,
      ),
      secondaryLabelStyle: const TextStyle(
        fontSize: 13.5,
        fontWeight: FontWeight.w600,
        color: Colors.white,
      ),
    ),
    progressIndicatorTheme: ProgressIndicatorThemeData(
      color: Accent,
      linearTrackColor: Subtle,
    ),
  );
}

/// ColorOS 17 凝光天光画布（浅色 `#F0F1F2` / 深色 OLED `#000000`，顶部极轻柔天光雾面）。
class ColorOsBackdrop extends StatelessWidget {
  const ColorOsBackdrop({super.key, required this.Child});
  final Widget Child;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Overlay = SystemUiOverlayStyle(
      statusBarColor: Colors.transparent,
      statusBarIconBrightness: Dark ? Brightness.light : Brightness.dark,
      statusBarBrightness: Dark ? Brightness.dark : Brightness.light,
      systemNavigationBarColor: Colors.transparent,
      systemNavigationBarDividerColor: Colors.transparent,
      systemNavigationBarIconBrightness: Dark
          ? Brightness.light
          : Brightness.dark,
      systemNavigationBarContrastEnforced: false,
      systemStatusBarContrastEnforced: false,
    );
    return AnnotatedRegion<SystemUiOverlayStyle>(
      value: Overlay,
      child: ColoredBox(
        color: ColorOsPalette.Canvas(Dark),
        child: Stack(
          fit: StackFit.expand,
          children: [
            IgnorePointer(
              child: Align(
                alignment: Alignment.topCenter,
                child: SizedBox(
                  height: 260,
                  width: double.infinity,
                  child: DecoratedBox(
                    decoration: BoxDecoration(
                      gradient: RadialGradient(
                        center: const Alignment(0.0, -0.9),
                        radius: 1.35,
                        colors: Dark
                            ? const [
                                Color(0x161468E0),
                                Color(0x060D2856),
                                Color(0x00000000),
                              ]
                            : const [
                                Color(0x0D1E88FF),
                                Color(0x0564B5F6),
                                Color(0x00F0F1F2),
                              ],
                        stops: const [0.0, 0.52, 1.0],
                      ),
                    ),
                  ),
                ),
              ),
            ),
            Child,
          ],
        ),
      ),
    );
  }
}

class DeviceWallpaper extends StatelessWidget {
  const DeviceWallpaper({
    super.key,
    required this.Bytes,
    required this.Online,
    this.UseAmbientFallback = false,
  });
  final Uint8List? Bytes;
  final bool Online;
  final bool UseAmbientFallback;

  Widget _AmbientCover(bool Dark) => Stack(
    fit: StackFit.expand,
    children: [
      DecoratedBox(
        decoration: BoxDecoration(
          gradient: LinearGradient(
            begin: Alignment.topLeft,
            end: Alignment.bottomRight,
            colors: Dark
                ? const [
                    Color(0xFF061124),
                    Color(0xFF0B2E6E),
                    Color(0xFF040B18),
                  ]
                : const [
                    Color(0xFFB6DCF7),
                    Color(0xFF2874C8),
                    Color(0xFF0D356B),
                  ],
          ),
        ),
      ),
      Image.asset(
        Dark
            ? 'assets/mobile/windows_dark.jpg'
            : 'assets/mobile/windows_light.jpg',
        fit: BoxFit.cover,
        width: double.infinity,
        height: double.infinity,
        excludeFromSemantics: true,
        errorBuilder: (_, _, _) => const SizedBox.shrink(),
      ),
      if (Dark || !Online)
        DecoratedBox(
          decoration: BoxDecoration(
            color: !Online ? const Color(0x660B1220) : const Color(0x3D061020),
          ),
        ),
    ],
  );

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Placeholder = UseAmbientFallback
        ? _AmbientCover(Dark)
        : ColoredBox(
            color: ColorOsPalette.SurfaceSubtle(Dark),
            child: Center(
              child: Icon(
                PaperKiteSymbols.Monitor,
                size: 36,
                color: ColorOsPalette.Muted(Dark),
              ),
            ),
          );
    if (Bytes == null || Bytes!.isEmpty) return Placeholder;
    final ImageView = Image.memory(
      Bytes!,
      fit: BoxFit.cover,
      width: double.infinity,
      height: double.infinity,
      excludeFromSemantics: true,
      frameBuilder: (_, Child, Frame, _) => Frame == null ? Placeholder : Child,
      errorBuilder: (_, _, _) => Placeholder,
    );
    if (Online) return ImageView;
    return ColorFiltered(
      colorFilter: const ColorFilter.matrix([
        .50,
        .28,
        .04,
        0,
        -6,
        .10,
        .68,
        .04,
        0,
        -6,
        .10,
        .28,
        .44,
        0,
        -6,
        0,
        0,
        0,
        1,
        0,
      ]),
      child: ImageView,
    );
  }
}

/// Keep forms readable on tablets while full-screen media use the entire viewport.
class MobileContent extends StatelessWidget {
  const MobileContent({super.key, required this.child, this.MaxWidth = 720});
  final Widget child;
  final double MaxWidth;

  @override
  Widget build(BuildContext Context) => SafeArea(
    child: Align(
      alignment: Alignment.topCenter,
      child: ConstrainedBox(
        constraints: BoxConstraints(maxWidth: MaxWidth),
        child: child,
      ),
    ),
  );
}

/// ColorOS 17 悬浮流体云提示胶囊，浮于浮岛底栏之上，不挤压内容。
void ShowMobileNotice(BuildContext Context, String Message, int DurationMs) {
  final Messenger = ScaffoldMessenger.maybeOf(Context);
  if (Messenger == null) return;
  final Dark = Theme.of(Context).brightness == Brightness.dark;
  Messenger.clearSnackBars();
  Messenger.showSnackBar(
    SnackBar(
      content: Text(
        Message,
        textAlign: TextAlign.center,
        style: TextStyle(
          color: ColorOsPalette.Ink(Dark),
          fontSize: 13.5,
          fontWeight: FontWeight.w500,
        ),
      ),
      backgroundColor: ColorOsPalette.SurfaceElevated(Dark),
      behavior: SnackBarBehavior.floating,
      elevation: 8,
      duration: Duration(milliseconds: DurationMs),
      margin: const EdgeInsets.fromLTRB(24, 0, 24, 92),
      shape: StadiumBorder(
        side: BorderSide(color: ColorOsPalette.Hairline(Dark), width: 0.6),
      ),
    ),
  );
}

/// 移动端二级页面共用的左对齐标题与正圆玻璃返回按钮（匹配 ColorOS 17 官方 `设备互联` / `设置` 顶栏）。
AppBar MobilePageBar(
  BuildContext Context,
  Widget Title, {
  List<Widget>? Actions,
  VoidCallback? OnBack,
}) => AppBar(
  backgroundColor: Colors.transparent,
  leadingWidth: 64,
  titleSpacing: 4,
  leading: Padding(
    padding: const EdgeInsets.only(left: 12),
    child: Center(
      child: GlassCircleAction(
        Symbol: PaperKiteSymbols.ArrowLeft,
        TooltipText: '返回',
        OnPressed: OnBack ?? () => Navigator.maybePop(Context),
      ),
    ),
  ),
  centerTitle: false,
  title: DefaultTextStyle.merge(
    style: TextStyle(
      fontSize: 20,
      fontWeight: FontWeight.w600,
      color: ColorOsPalette.Ink(
        Theme.of(Context).brightness == Brightness.dark,
      ),
      letterSpacing: -0.25,
    ),
    child: Title,
  ),
  actions: Actions,
);

/// 设置、账号、中继与指纹页。平板嵌入时标题随列表滚动，外层负责导航。
Widget MobileSettingsList(
  BuildContext Context, {
  required bool Embedded,
  required String Title,
  required List<Widget> Children,
  String? EmbeddedTitle,
  double Top = 12,
  bool CompactHeader = false,
  List<Widget>? Actions,
}) {
  final Dark = Theme.of(Context).brightness == Brightness.dark;
  final Content = ListView(
    padding: Embedded
        ? EdgeInsets.fromLTRB(
            0,
            CompactHeader ? 12 : 18,
            0,
            CompactHeader ? 16 : 36,
          )
        : EdgeInsets.fromLTRB(16, Top, 16, 36),
    children: Embedded
        ? [
            Padding(
              padding: EdgeInsets.fromLTRB(4, 0, 4, CompactHeader ? 0 : 16),
              child: Text(
                EmbeddedTitle ?? Title,
                style: TextStyle(
                  fontSize: 28,
                  fontWeight: FontWeight.w600,
                  color: ColorOsPalette.Ink(Dark),
                  letterSpacing: -0.4,
                ),
              ),
            ),
            ...Children,
          ]
        : Children,
  );
  if (Embedded) {
    return Align(
      alignment: Alignment.topCenter,
      child: ConstrainedBox(
        constraints: BoxConstraints(maxWidth: CompactHeader ? 640 : 540),
        child: Content,
      ),
    );
  }

  return ColorOsBackdrop(
    Child: Scaffold(
      backgroundColor: Colors.transparent,
      appBar: MobilePageBar(Context, Text(Title), Actions: Actions),
      body: MobileContent(
        child: Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 640),
            child: Content,
          ),
        ),
      ),
    ),
  );
}

/// ColorOS 17 官方 `R=22dp` 海石质感卡片（浅色柔影纯白 / 深色 `#1A1B1F` 配微弱顶部凝光边）。
class LuminousGlassCard extends StatelessWidget {
  const LuminousGlassCard({
    super.key,
    required this.Child,
    this.Padding = const EdgeInsets.all(16),
    this.Margin = const EdgeInsets.only(bottom: 12),
    this.OnTap,
    this.HeroGradient = false,
    this.Radius = 22,
  });

  final Widget Child;
  final EdgeInsetsGeometry Padding;
  final EdgeInsetsGeometry Margin;
  final VoidCallback? OnTap;
  final bool HeroGradient;
  final double Radius;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Shape = ColorOsSquircleShape(RadiusValue: Radius, Weight: 2.5);

    final Body = Container(
      padding: Padding,
      decoration: HeroGradient
          ? const BoxDecoration(
              gradient: LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: [Color(0xFF141A26), Color(0xFF0E131D)],
              ),
            )
          : null,
      child: Child,
    );

    final Inner = ClipPath(
      clipper: ShapeBorderClipper(shape: Shape),
      child: Material(
        color: HeroGradient
            ? Colors.transparent
            : (Dark ? const Color(0xFF1A1B1F) : ColorOsPalette.Surface(false)),
        child: Body,
      ),
    );

    final Content = Container(
      margin: Margin,
      decoration: Dark
          ? null
          : BoxDecoration(
              borderRadius: BorderRadius.circular(Radius),
              boxShadow: const [
                BoxShadow(
                  color: Color(0x0A000000),
                  blurRadius: 18,
                  spreadRadius: -2,
                  offset: Offset(0, 5),
                ),
                BoxShadow(
                  color: Color(0x05000000),
                  blurRadius: 3,
                  offset: Offset(0, 1),
                ),
              ],
            ),
      child: Dark
          ? CustomPaint(
              foregroundPainter: LuminousEdgePainter(
                RadiusValue: Radius,
                Weight: 2.5,
                Dark: true,
                Subtle: true,
              ),
              child: Inner,
            )
          : Inner,
    );
    if (OnTap == null) return Content;
    return SpringPressable(
      OnTap: OnTap,
      BorderRadiusValue: Radius,
      Child: Content,
    );
  }
}

/// ColorOS 17 `CardListGroup` 分组容器（`R=22dp` 海石卡片，行间 0.5dp 8% 细分割线）。
class ColorOsCardGroup extends StatelessWidget {
  const ColorOsCardGroup({
    super.key,
    required this.Children,
    this.DividerIndent = 16,
    this.Margin = const EdgeInsets.only(bottom: 12),
    this.Radius = 22,
  });

  final List<Widget> Children;
  final double DividerIndent;
  final EdgeInsetsGeometry Margin;
  final double Radius;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Hairline = ColorOsPalette.Hairline(Dark);
    return LuminousGlassCard(
      Radius: Radius,
      Padding: const EdgeInsets.symmetric(vertical: 2),
      Margin: Margin,
      Child: Column(
        children: [
          for (var I = 0; I < Children.length; ++I) ...[
            if (I > 0)
              Divider(
                height: 0.5,
                thickness: 0.5,
                indent: DividerIndent,
                endIndent: 16,
                color: Hairline,
              ),
            Children[I],
          ],
        ],
      ),
    );
  }
}

/// ColorOS 17 正圆凝光顶栏按钮（40dp `coui_color_bar` 视觉圆面 + 44dp 触控热区）。
class GlassCircleAction extends StatelessWidget {
  const GlassCircleAction({
    super.key,
    this.Glyph,
    this.Symbol,
    this.EnableBlur = true,
    required this.TooltipText,
    required this.OnPressed,
  });

  final ColorOsGlyph? Glyph;
  final IconData? Symbol;
  final bool EnableBlur;
  final String TooltipText;
  final VoidCallback? OnPressed;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final IconColor = OnPressed == null
        ? ColorOsPalette.Tertiary(Dark)
        : ColorOsPalette.Ink(Dark);
    return Tooltip(
      message: TooltipText,
      child: SpringPressable(
        OnTap: OnPressed,
        PressedScale: 0.89,
        BorderRadiusValue: 999,
        Child: SizedBox(
          width: 44,
          height: 44,
          child: Center(
            child: LuminousSurface(
              MaterialKind: LuminousMaterial.TopBarButton,
              EnableBlur: EnableBlur,
              Width: 40,
              Height: 40,
              RadiusValue: 999,
              Weight: 2.0,
              Child: Center(
                child: Symbol != null
                    ? Icon(Symbol, color: IconColor, size: 19)
                    : ColorOsIcon(
                        Glyph ?? ColorOsGlyph.Back,
                        ColorValue: IconColor,
                        Size: 19,
                        Filled: false,
                      ),
              ),
            ),
          ),
        ),
      ),
    );
  }
}

/// ColorOS 17 通透彩色语义图标底座（连续圆角或正圆，柔和彩色渐变）。
class LuminousIconBadge extends StatelessWidget {
  const LuminousIconBadge({
    super.key,
    required this.Glyph,
    required this.Tone,
    this.Size = 36,
    this.Solid = false,
    this.Circle = false,
  });

  final ColorOsGlyph Glyph;
  final Color Tone;
  final double Size;
  final bool Solid;
  final bool Circle;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Radius = Circle ? Size * 0.5 : Size * 0.34;
    final LightTint = Color.lerp(Tone, Colors.white, Dark ? 0.14 : 0.22)!;
    return Container(
      width: Size,
      height: Size,
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(Radius),
        gradient: Solid
            ? LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: [LightTint, Tone],
              )
            : LinearGradient(
                begin: Alignment.topLeft,
                end: Alignment.bottomRight,
                colors: [
                  Tone.withValues(alpha: Dark ? 0.26 : 0.16),
                  Tone.withValues(alpha: Dark ? 0.16 : 0.10),
                ],
              ),
        boxShadow: Solid
            ? [
                BoxShadow(
                  color: Tone.withValues(alpha: Dark ? 0.32 : 0.24),
                  blurRadius: 10,
                  offset: const Offset(0, 3),
                ),
              ]
            : null,
        border: Solid
            ? null
            : Border.all(
                color: Tone.withValues(alpha: Dark ? 0.30 : 0.20),
                width: 0.75,
              ),
      ),
      child: Center(
        child: ColorOsIcon(
          Glyph,
          ColorValue: Solid ? Colors.white : Tone,
          Size: Size * 0.54,
        ),
      ),
    );
  }
}

/// COUI 17 `PreferenceCategory` 统一分组标题（匹配真机 `13sp / 54%` 克制层级）。
class ColorOsSectionTitle extends StatelessWidget {
  const ColorOsSectionTitle(this.Title, {super.key, this.Trailing});

  final String Title;
  final Widget? Trailing;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 16, 16, 8),
      child: Row(
        children: [
          Expanded(
            child: Text(
              Title,
              style: TextStyle(
                fontSize: 13,
                fontWeight: FontWeight.w500,
                color: ColorOsPalette.Muted(Dark),
              ),
            ),
          ),
          if (Trailing != null) Trailing!,
        ],
      ),
    );
  }
}

/// COUI 17 标准设置/列表行：纯文字（官方设置页风格）或裸线性图标（零方框套娃）。
class ColorOsSettingRow extends StatelessWidget {
  const ColorOsSettingRow({
    super.key,
    this.Glyph,
    required this.Tone,
    required this.Title,
    this.Symbol,
    this.Subtitle,
    this.Trailing,
    this.OnTap,
    this.ShowIcon = true,
  });

  final ColorOsGlyph? Glyph;
  final IconData? Symbol;
  final Color Tone;
  final String Title;
  final String? Subtitle;
  final Widget? Trailing;
  final VoidCallback? OnTap;
  final bool ShowIcon;

  @override
  Widget build(BuildContext Context) {
    final ThemeValue = Theme.of(Context);
    final Dark = ThemeValue.brightness == Brightness.dark;
    final HasIcon = ShowIcon && (Symbol != null || Glyph != null);
    final RowBody = Padding(
      padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 14),
      child: Row(
        children: [
          if (HasIcon) ...[
            if (Symbol != null)
              Icon(Symbol, size: 22, color: Tone)
            else
              ColorOsIcon(Glyph!, ColorValue: Tone, Size: 22, Filled: false),
            const SizedBox(width: 14),
          ],
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  Title,
                  maxLines: 3,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 16,
                    fontWeight: FontWeight.w500,
                    color: ColorOsPalette.Ink(Dark),
                    height: 1.28,
                  ),
                ),
                if (Subtitle != null && Subtitle!.isNotEmpty) ...[
                  const SizedBox(height: 3),
                  Text(
                    Subtitle!,
                    maxLines: 3,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                      fontSize: 13,
                      color: ColorOsPalette.Muted(Dark),
                      height: 1.38,
                    ),
                  ),
                ],
              ],
            ),
          ),
          const SizedBox(width: 12),
          Trailing ??
              Icon(
                PaperKiteSymbols.ChevronRight,
                color: ColorOsPalette.Tertiary(Dark),
                size: 17,
              ),
        ],
      ),
    );
    if (OnTap == null) return RowBody;
    return Material(
      color: Colors.transparent,
      child: InkWell(
        onTap: OnTap,
        splashColor: ColorOsPalette.PressTint(Dark),
        highlightColor: ColorOsPalette.PressTint(Dark).withValues(alpha: 0.55),
        child: RowBody,
      ),
    );
  }
}

/// PaperKite 移动端统一顶栏：纸鸢徽标 + 大字标题 + 可选副标题计数 + 右侧凝光玻璃操作区。
class PaperKitePageHeader extends StatelessWidget {
  const PaperKitePageHeader({
    super.key,
    required this.Title,
    this.Subtitle,
    this.StatusLabel,
    this.StatusColor,
    this.ShowBrandMark = true,
    this.Compact = false,
    this.IsWide = false,
    this.Trailing = const [],
    this.PaddingValue = const EdgeInsets.fromLTRB(16, 14, 16, 10),
  });

  final String Title;
  final String? Subtitle;
  final String? StatusLabel;
  final Color? StatusColor;
  final bool ShowBrandMark;
  final bool Compact;
  final bool IsWide;
  final List<Widget> Trailing;
  final EdgeInsetsGeometry PaddingValue;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Scale = MediaQuery.textScalerOf(Context).scale(1);
    final ShowStatus =
        StatusLabel != null && StatusLabel!.isNotEmpty && Scale <= 1.25;
    final ShowSubtitle = !Compact && Subtitle != null && Subtitle!.isNotEmpty;
    return Padding(
      padding: PaddingValue,
      child: LayoutBuilder(
        builder: (Context, Bounds) {
          final CanFitStatus = ShowStatus && Bounds.maxWidth >= 360 * Scale;
          return Row(
            crossAxisAlignment: ShowSubtitle
                ? CrossAxisAlignment.start
                : CrossAxisAlignment.center,
            children: [
              if (ShowBrandMark) ...[
                Padding(
                  padding: EdgeInsets.only(top: ShowSubtitle ? 6 : 0),
                  child: PaperKiteBrandMark(
                    SizeValue: Compact ? 22 : (IsWide ? 26 : 24),
                  ),
                ),
                SizedBox(width: Compact ? 8 : 10),
              ],
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  mainAxisSize: MainAxisSize.min,
                  children: [
                    Row(
                      children: [
                        Flexible(
                          child: FittedBox(
                            fit: BoxFit.scaleDown,
                            alignment: Alignment.centerLeft,
                            child: Text(
                              Title,
                              maxLines: 1,
                              style: TextStyle(
                                fontSize: Compact ? 21 : (IsWide ? 30 : 28),
                                fontWeight: FontWeight.w700,
                                color: Ink,
                                letterSpacing: -0.5,
                                height: 1.15,
                              ),
                            ),
                          ),
                        ),
                        if (CanFitStatus) ...[
                          const SizedBox(width: 10),
                          Container(
                            padding: const EdgeInsets.symmetric(
                              horizontal: 9,
                              vertical: 4,
                            ),
                            decoration: BoxDecoration(
                              color:
                                  (StatusColor ?? ColorOsPalette.Accent(Dark))
                                      .withValues(alpha: Dark ? 0.20 : 0.12),
                              borderRadius: BorderRadius.circular(999),
                              border: Border.all(
                                color:
                                    (StatusColor ?? ColorOsPalette.Accent(Dark))
                                        .withValues(alpha: Dark ? 0.36 : 0.24),
                                width: 0.6,
                              ),
                            ),
                            child: Row(
                              mainAxisSize: MainAxisSize.min,
                              children: [
                                Container(
                                  width: 5.5,
                                  height: 5.5,
                                  decoration: BoxDecoration(
                                    shape: BoxShape.circle,
                                    color:
                                        StatusColor ??
                                        ColorOsPalette.Accent(Dark),
                                  ),
                                ),
                                const SizedBox(width: 5),
                                Text(
                                  StatusLabel!,
                                  maxLines: 1,
                                  style: TextStyle(
                                    fontSize: 11.5,
                                    fontWeight: FontWeight.w600,
                                    color: Dark
                                        ? Color.lerp(
                                            StatusColor ??
                                                ColorOsPalette.Accent(Dark),
                                            Colors.white,
                                            0.30,
                                          )
                                        : (StatusColor ??
                                              ColorOsPalette.AccentText(Dark)),
                                    fontFeatures: const [
                                      FontFeature.tabularFigures(),
                                    ],
                                  ),
                                ),
                              ],
                            ),
                          ),
                        ],
                      ],
                    ),
                    if (ShowSubtitle) ...[
                      const SizedBox(height: 3),
                      Text(
                        Subtitle!,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 13,
                          color: Muted,
                          height: 1.25,
                          fontFeatures: const [FontFeature.tabularFigures()],
                        ),
                      ),
                    ],
                  ],
                ),
              ),
              if (Trailing.isNotEmpty) ...[
                const SizedBox(width: 8),
                Row(mainAxisSize: MainAxisSize.min, children: Trailing),
              ],
            ],
          );
        },
      ),
    );
  }
}
