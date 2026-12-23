import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:material_ui/material_ui.dart';

// 客户端内置的可变字体，中文使用系统界面字形。图标拥有各自的字体。
const WindowsTextFamily = 'Cascadia Code';
const WindowsTextFallback = [
  'Microsoft YaHei UI',
  'Microsoft YaHei',
  'Segoe UI',
];

/// Windows 工作区共享的主题色。
class FluentTokens {
  const FluentTokens({
    this.Night = false,
    required this.MicaBase,
    required this.LayerStroke,
    required this.CardBg,
    required this.CardSecondary,
    required this.SubCard,
    required this.SubCardHover,
    required this.ControlBg,
    required this.ControlHover,
    required this.ControlPressed,
    required this.SubtleHover,
    required this.SubtlePressed,
    required this.CardStroke,
    required this.ControlStroke,
    required this.ControlBottomStroke,
    required this.DividerStroke,
    required this.Ink,
    required this.InkSecondary,
    required this.InkTertiary,
    required this.Accent,
    required this.AccentHover,
    required this.AccentPressed,
    required this.AccentSubtle,
    required this.AccentBorder,
    required this.OnAccent,
    required this.Success,
    required this.SuccessBg,
    required this.SuccessStroke,
    required this.Warning,
    required this.WarningBg,
    required this.WarningStroke,
    required this.Danger,
    required this.DangerBg,
    required this.DangerStroke,
    required this.ShadowColor,
  });

  const FluentTokens._(
    this.Night, {
    required this.Accent,
    required this.AccentHover,
    required this.AccentPressed,
    required this.AccentSubtle,
    required this.AccentBorder,
    required this.OnAccent,
  }) : MicaBase = Night ? const Color(0xFF202020) : const Color(0xFFF3F3F3),
       LayerStroke = Night ? const Color(0x17FFFFFF) : const Color(0x14000000),
       CardBg = Night ? const Color(0xFF2B2B2B) : const Color(0xFFFFFFFF),
       CardSecondary = Night
           ? const Color(0xFF323232)
           : const Color(0xFFF6F6F6),
       SubCard = Night ? const Color(0xFF383838) : const Color(0xFFEDEDED),
       SubCardHover = Night ? const Color(0xFF414141) : const Color(0xFFE5E5E5),
       ControlBg = Night ? const Color(0xFF373737) : const Color(0xFFFEFEFE),
       ControlHover = Night ? const Color(0xFF3C3C3C) : const Color(0xFFF9F9F9),
       ControlPressed = Night
           ? const Color(0xFF303030)
           : const Color(0xFFF3F3F3),
       SubtleHover = Night ? const Color(0x0FFFFFFF) : const Color(0x09000000),
       SubtlePressed = Night
           ? const Color(0x0AFFFFFF)
           : const Color(0x06000000),
       CardStroke = Night ? const Color(0x19000000) : const Color(0x0F000000),
       ControlStroke = Night
           ? const Color(0xFF494949)
           : const Color(0xFFDDDDDD),
       ControlBottomStroke = Night
           ? const Color(0xFF535353)
           : const Color(0xFFC5C5C5),
       DividerStroke = Night
           ? const Color(0x15FFFFFF)
           : const Color(0x14000000),
       Ink = Night ? const Color(0xFFFFFFFF) : const Color(0xFF1A1A1A),
       InkSecondary = Night ? const Color(0xFFCFCFCF) : const Color(0xFF5D5D5D),
       InkTertiary = Night ? const Color(0xFF9F9F9F) : const Color(0xFF707070),
       Success = Night ? const Color(0xFF6CCB5F) : const Color(0xFF087B58),
       SuccessBg = Night ? const Color(0xFF1E3524) : const Color(0xFFDFF6DD),
       SuccessStroke = Night
           ? const Color(0xFF335C3E)
           : const Color(0xFFA7DFA5),
       Warning = Night ? const Color(0xFFFCE100) : const Color(0xFF9D5D00),
       WarningBg = Night ? const Color(0xFF3D3418) : const Color(0xFFFFF4CE),
       WarningStroke = Night
           ? const Color(0xFF665726)
           : const Color(0xFFE7CE82),
       Danger = Night ? const Color(0xFFFF99A4) : const Color(0xFFC42B1C),
       DangerBg = Night ? const Color(0xFF442726) : const Color(0xFFFDE7E9),
       DangerStroke = Night ? const Color(0xFF733F3E) : const Color(0xFFF0B4BA),
       ShadowColor = Night ? const Color(0x66000000) : const Color(0x29000000);

  final Color MicaBase;
  final Color LayerStroke;
  final Color CardBg;
  final Color CardSecondary;
  final Color SubCard;
  final Color SubCardHover;
  final Color ControlBg;
  final Color ControlHover;
  final Color ControlPressed;
  final Color SubtleHover;
  final Color SubtlePressed;
  final Color CardStroke;
  final Color ControlStroke;
  final Color ControlBottomStroke;
  final Color DividerStroke;
  final Color Ink;
  final Color InkSecondary;
  final Color InkTertiary;
  final Color Accent;
  final Color AccentHover;
  final Color AccentPressed;
  final Color AccentSubtle;
  final Color AccentBorder;
  final Color OnAccent;
  final Color Success;
  final Color SuccessBg;
  final Color SuccessStroke;
  final Color Warning;
  final Color WarningBg;
  final Color WarningStroke;
  final Color Danger;
  final Color DangerBg;
  final Color DangerStroke;
  final Color ShadowColor;

  final bool Night;
  Color get IconInk =>
      Night ? const Color(0xFFE6E6E6) : const Color(0xFF565656);
  Color get IconAccent => Accent;
  // 标题栏和导航栏保留 Mica 的原色。正文只叠中性的薄层，透明模式下仍可透出壁纸色。
  Color WorkspaceFill(BuildContext Context) {
    if (!FluentTokensScope.UseGlass(Context)) {
      return Night ? const Color(0xFF242424) : const Color(0xFFFAFAFA);
    }
    return Night ? const Color(0x05FFFFFF) : const Color(0x80FFFFFF);
  }

  Color get WorkspaceEdge =>
      Night ? const Color(0x24FFFFFF) : const Color(0x18000000);

  // WinUI 卡片叠在 Mica 上，壁纸颜色只来自宿主。无合成时直接使用对应的实色。
  Color CardFill(BuildContext Context) => !FluentTokensScope.UseGlass(Context)
      ? CardBg
      : Night
      ? const Color(0x09FFFFFF)
      : const Color(0xCCFFFFFF);

  Color get Flyout => Night ? const Color(0xFF2C2C2C) : const Color(0xFFFCFCFC);
  Color get FlyoutStroke =>
      Night ? const Color(0x26FFFFFF) : const Color(0x20000000);
  Color FlyoutFill(bool Glass) =>
      Glass ? Flyout.withValues(alpha: Night ? .79 : .84) : Flyout;

  Color NavigationFill({
    required bool Selected,
    required bool Hovered,
    required bool Pressed,
  }) {
    if (Pressed) return SubtlePressed;
    if (Selected && Hovered) {
      return Night ? const Color(0x16FFFFFF) : const Color(0x0F000000);
    }
    return Selected || Hovered ? SubtleHover : Colors.transparent;
  }

  static const Light = FluentTokens._(
    false,
    Accent: Color(0xFF0067C0),
    AccentHover: Color(0xFF1975C5),
    AccentPressed: Color(0xFF0055A0),
    AccentSubtle: Color(0xFFEBF3FC),
    AccentBorder: Color(0xFF9AC5EB),
    OnAccent: Color(0xFFFFFFFF),
  );

  static const Dark = FluentTokens._(
    true,
    Accent: Color(0xFF4CC2FF),
    AccentHover: Color(0xFF77D5FF),
    AccentPressed: Color(0xFF4CC2F0),
    AccentSubtle: Color(0xFF1E3346),
    AccentBorder: Color(0xFF3A6A91),
    OnAccent: Color(0xFF000000),
  );

  // 两种亮度各保留最近一次系统强调色，主题与弹窗复用同一份不可变颜色。
  static (Color, FluentTokens)? _LightAccent;
  static (Color, FluentTokens)? _DarkAccent;

  static FluentTokens Of(Brightness Value, {Color? SystemAccent}) {
    final DarkMode = Value == Brightness.dark;
    if (SystemAccent == null) return DarkMode ? Dark : Light;
    final Cached = DarkMode ? _DarkAccent : _LightAccent;
    if (Cached != null && Cached.$1 == SystemAccent) return Cached.$2;
    // 保留 Windows 的实际色阶。仅当旧宿主或自定义色在卡片、窗口上难以辨认时校正。
    final Background = (DarkMode ? Dark.CardBg : Light.MicaBase)
        .computeLuminance();
    bool Readable(Color Candidate) {
      final Luminance = Candidate.computeLuminance();
      return DarkMode
          ? (Luminance + .05) / (Background + .05) >= 4.5
          : (Background + .05) / (Luminance + .05) >= 4.5;
    }

    var Adjusted = SystemAccent;
    if (!Readable(Adjusted)) {
      final Edge = DarkMode ? Colors.white : Colors.black;
      var Low = 0.0, High = 1.0;
      for (var Step = 0; Step < 10; Step++) {
        final Mid = (Low + High) / 2;
        if (Readable(Color.lerp(SystemAccent, Edge, Mid)!)) {
          High = Mid;
        } else {
          Low = Mid;
        }
      }
      Adjusted = Color.lerp(SystemAccent, Edge, High)!;
    }
    final OnColor = DarkMode ? Colors.black : Colors.white;
    final Tokens = FluentTokens._(
      DarkMode,
      Accent: Adjusted,
      AccentHover: Adjusted.withValues(alpha: 0.90),
      AccentPressed: Adjusted.withValues(alpha: 0.80),
      AccentSubtle: Adjusted.withValues(alpha: DarkMode ? 0.18 : 0.10),
      AccentBorder: Adjusted.withValues(alpha: DarkMode ? 0.36 : 0.24),
      OnAccent: OnColor,
    );
    if (DarkMode) {
      _DarkAccent = (SystemAccent, Tokens);
    } else {
      _LightAccent = (SystemAccent, Tokens);
    }
    return Tokens;
  }

  static FluentTokens FromContext(BuildContext Context) {
    final Scope =
        Context.dependOnInheritedWidgetOfExactType<FluentTokensScope>();
    if (Scope != null) return Scope.Tokens;
    final ThemeData = Theme.of(Context);
    final BrightnessValue = ThemeData.brightness;
    final Primary = ThemeData.colorScheme.primary;
    final DefaultAccent = BrightnessValue == Brightness.dark
        ? Dark.Accent
        : Light.Accent;
    return Of(
      BrightnessValue,
      SystemAccent: Primary == DefaultAccent ? null : Primary,
    );
  }
}

/// 顶层缓存并向整棵 Windows 树 O(1) 透传 FluentTokens，消除每帧数十次 HSL/luminance 重复计算与分配。
class FluentTokensScope extends InheritedWidget {
  const FluentTokensScope({
    super.key,
    required this.Tokens,
    required this.TransparentBackdrop,
    required super.child,
  });

  final FluentTokens Tokens;
  final bool TransparentBackdrop;

  static bool UseGlass(BuildContext Context) =>
      Context.dependOnInheritedWidgetOfExactType<FluentTokensScope>()
              ?.TransparentBackdrop ==
          true &&
      !MediaQuery.highContrastOf(Context);

  @override
  bool updateShouldNotify(FluentTokensScope Old) =>
      Old.Tokens != Tokens || Old.TransparentBackdrop != TransparentBackdrop;
}

/// 构造 Windows 11 WinUI 3 FluentTheme。
fluent.FluentThemeData BuildFluentTheme(
  Brightness BrightnessValue, {
  Color? SystemAccent,
  bool TransparentBackdrop = false,
}) {
  final T = FluentTokens.Of(BrightnessValue, SystemAccent: SystemAccent);
  final Accent = T.Accent.toAccentColor();
  TextStyle Style(double Size, double Height, FontWeight Weight, Color Ink) =>
      TextStyle(
        fontFamily: WindowsTextFamily,
        fontFamilyFallback: WindowsTextFallback,
        fontSize: Size,
        height: Height,
        fontWeight: Weight,
        color: Ink,
        fontFeatures: const [FontFeature.tabularFigures()],
      );

  return fluent.FluentThemeData(
    brightness: BrightnessValue,
    accentColor: Accent,
    micaBackgroundColor: TransparentBackdrop ? Colors.transparent : T.MicaBase,
    scaffoldBackgroundColor: TransparentBackdrop
        ? Colors.transparent
        : T.MicaBase,
    cardColor: T.CardBg,
    fontFamily: WindowsTextFamily,
    fasterAnimationDuration: const Duration(milliseconds: 83),
    fastAnimationDuration: const Duration(milliseconds: 140),
    mediumAnimationDuration: const Duration(milliseconds: 187),
    slowAnimationDuration: const Duration(milliseconds: 250),
    visualDensity: VisualDensity.standard,
    typography: fluent.Typography.raw(
      caption: Style(12, 1.35, FontWeight.w400, T.InkSecondary),
      body: Style(14, 1.4, FontWeight.w400, T.Ink),
      bodyStrong: Style(14, 1.4, FontWeight.w700, T.Ink),
      bodyLarge: Style(16, 1.4, FontWeight.w400, T.Ink),
      subtitle: Style(18, 1.35, FontWeight.w700, T.Ink),
      title: Style(22, 1.28, FontWeight.w700, T.Ink),
      titleLarge: Style(28, 1.22, FontWeight.w700, T.Ink),
      display: Style(36, 1.18, FontWeight.w700, T.Ink),
    ),
  );
}
