import 'dart:math' as math;
import 'dart:ui' show Brightness;
import 'package:flutter/painting.dart';

/// 终端主题变体（对应 VS Code Dark+/Light+/高对比与兼容旧版 Primer）。
enum TerminalThemeVariant {
  System,
  VscodeDark,
  VscodeLight,
  VscodeHighContrastDark,
  VscodeHighContrastLight,
  PrimerDark,
  PrimerLight,
}

/// ANSI 16 色调色板（严格对应 VS Code `terminalColorRegistry.ts`）。
class TerminalAnsiPalette {
  const TerminalAnsiPalette({
    required this.Black,
    required this.Red,
    required this.Green,
    required this.Yellow,
    required this.Blue,
    required this.Magenta,
    required this.Cyan,
    required this.White,
    required this.BrightBlack,
    required this.BrightRed,
    required this.BrightGreen,
    required this.BrightYellow,
    required this.BrightBlue,
    required this.BrightMagenta,
    required this.BrightCyan,
    required this.BrightWhite,
  });

  final Color Black, Red, Green, Yellow, Blue, Magenta, Cyan, White;
  final Color BrightBlack,
      BrightRed,
      BrightGreen,
      BrightYellow,
      BrightBlue,
      BrightMagenta,
      BrightCyan,
      BrightWhite;

  Map<String, String> ToXtermMap() => {
    'black': _Hex(Black),
    'red': _Hex(Red),
    'green': _Hex(Green),
    'yellow': _Hex(Yellow),
    'blue': _Hex(Blue),
    'magenta': _Hex(Magenta),
    'cyan': _Hex(Cyan),
    'white': _Hex(White),
    'brightBlack': _Hex(BrightBlack),
    'brightRed': _Hex(BrightRed),
    'brightGreen': _Hex(BrightGreen),
    'brightYellow': _Hex(BrightYellow),
    'brightBlue': _Hex(BrightBlue),
    'brightMagenta': _Hex(BrightMagenta),
    'brightCyan': _Hex(BrightCyan),
    'brightWhite': _Hex(BrightWhite),
  };

  List<Color> get All => [
    Black,
    Red,
    Green,
    Yellow,
    Blue,
    Magenta,
    Cyan,
    White,
    BrightBlack,
    BrightRed,
    BrightGreen,
    BrightYellow,
    BrightBlue,
    BrightMagenta,
    BrightCyan,
    BrightWhite,
  ];
}

/// 终端双端统一语义 Token（同时驱动 Flutter Chrome 与 xterm `ITheme`）。
class TerminalThemeTokens {
  const TerminalThemeTokens({
    required this.Id,
    required this.IsDark,
    required this.IsHighContrast,
    required this.Surface,
    required this.SurfaceRaised,
    required this.Canvas,
    required this.Fg,
    required this.FgMuted,
    required this.Accent,
    required this.Border,
    required this.Cursor,
    required this.CursorAccent,
    required this.Selection,
    required this.SelectionInactive,
    required this.FindMatch,
    required this.FindMatchActive,
    required this.DrawBoldInBrightColors,
    required this.MinimumContrastRatio,
    required this.Ansi,
  });

  final String Id;
  final bool IsDark;
  final bool IsHighContrast;
  final Color Surface;
  final Color SurfaceRaised;
  final Color Canvas;
  final Color Fg;
  final Color FgMuted;
  final Color Accent;
  final Color Border;
  final Color Cursor;
  final Color CursorAccent;
  final Color Selection;
  final Color SelectionInactive;
  final Color FindMatch;
  final Color FindMatchActive;
  final bool DrawBoldInBrightColors;
  final double MinimumContrastRatio;
  final TerminalAnsiPalette Ansi;

  /// 输出给 xterm.js `options.theme` 的 JSON Map。
  Map<String, dynamic> ToXtermJson() => {
    'id': Id,
    'isDark': IsDark,
    'background': _Hex(Canvas),
    'foreground': _Hex(Fg),
    'cursor': _Hex(Cursor),
    'cursorAccent': _Hex(CursorAccent),
    'selectionBackground': _Rgba(Selection),
    'selectionInactiveBackground': _Rgba(SelectionInactive),
    ...Ansi.ToXtermMap(),
  };

  /// 输出给 `SearchAddon` 装饰的 `#RRGGBB` 颜色。
  Map<String, String> ToSearchDecorations() => {
    'matchBackground': _Hex(FindMatch),
    'activeMatchBackground': _Hex(FindMatchActive),
    'matchOverviewRuler': _Hex(FindMatch),
    'activeMatchColorOverviewRuler': _Hex(FindMatchActive),
    'matchBorder': _Hex(Border),
    'activeMatchBorder': _Hex(Accent),
  };

  /// 计算相对亮度对比度（WCAG 2.1，返回 1.0–21.0）。
  static double ContrastRatio(Color A, Color B) {
    final La = _RelativeLuminance(A);
    final Lb = _RelativeLuminance(B);
    final Lighter = math.max(La, Lb);
    final Darker = math.min(La, Lb);
    return (Lighter + 0.05) / (Darker + 0.05);
  }

  static double _RelativeLuminance(Color C) {
    double Chan(double V) =>
        V <= 0.03928 ? V / 12.92 : math.pow((V + 0.055) / 1.055, 2.4).toDouble();
    return 0.2126 * Chan(C.r) + 0.7152 * Chan(C.g) + 0.0722 * Chan(C.b);
  }

  /// VS Code Dark+（`terminalColorRegistry.ts` 原始 ANSI 16 色）。
  static const TerminalThemeTokens VscodeDark = TerminalThemeTokens(
    Id: 'vscode-dark',
    IsDark: true,
    IsHighContrast: false,
    Surface: Color(0xFF181818),
    SurfaceRaised: Color(0xFF252526),
    Canvas: Color(0xFF1E1E1E),
    Fg: Color(0xFFCCCCCC),
    FgMuted: Color(0xFF9D9D9D),
    Accent: Color(0xFF3794FF),
    Border: Color(0xFF3C3C3C),
    Cursor: Color(0xFFAEAFAD),
    CursorAccent: Color(0xFF1E1E1E),
    Selection: Color(0x55264F78),
    SelectionInactive: Color(0x333A3D41),
    FindMatch: Color(0xFF515C6A),
    FindMatchActive: Color(0xFF9E6A03),
    DrawBoldInBrightColors: true,
    MinimumContrastRatio: 4.5,
    Ansi: TerminalAnsiPalette(
      Black: Color(0xFF000000),
      Red: Color(0xFFCD3131),
      Green: Color(0xFF0DBC79),
      Yellow: Color(0xFFE5E510),
      Blue: Color(0xFF2472C8),
      Magenta: Color(0xFFBC3FBC),
      Cyan: Color(0xFF11A8CD),
      White: Color(0xFFE5E5E5),
      BrightBlack: Color(0xFF666666),
      BrightRed: Color(0xFFF14C4C),
      BrightGreen: Color(0xFF23D18B),
      BrightYellow: Color(0xFFF5F543),
      BrightBlue: Color(0xFF3B8EEA),
      BrightMagenta: Color(0xFFD670D6),
      BrightCyan: Color(0xFF29B8DB),
      BrightWhite: Color(0xFFE5E5E5),
    ),
  );

  /// VS Code Light+（`terminalColorRegistry.ts` 原始 ANSI 16 色）。
  static const TerminalThemeTokens VscodeLight = TerminalThemeTokens(
    Id: 'vscode-light',
    IsDark: false,
    IsHighContrast: false,
    Surface: Color(0xFFF3F3F3),
    SurfaceRaised: Color(0xFFE8E8E8),
    Canvas: Color(0xFFFFFFFF),
    Fg: Color(0xFF333333),
    FgMuted: Color(0xFF616161),
    Accent: Color(0xFF005FB8),
    Border: Color(0xFFD4D4D4),
    Cursor: Color(0xFF333333),
    CursorAccent: Color(0xFFFFFFFF),
    Selection: Color(0x44ADD6FF),
    SelectionInactive: Color(0x33E5EBF1),
    FindMatch: Color(0xFFE8E6C5),
    FindMatchActive: Color(0xFFF6B77D),
    DrawBoldInBrightColors: false,
    MinimumContrastRatio: 4.5,
    Ansi: TerminalAnsiPalette(
      Black: Color(0xFF000000),
      Red: Color(0xFFCD3131),
      Green: Color(0xFF107C10),
      Yellow: Color(0xFF949800),
      Blue: Color(0xFF0451A5),
      Magenta: Color(0xFFBC05BC),
      Cyan: Color(0xFF0598BC),
      White: Color(0xFF555555),
      BrightBlack: Color(0xFF666666),
      BrightRed: Color(0xFFF14C4C),
      BrightGreen: Color(0xFF14CE14),
      BrightYellow: Color(0xFFB5BA00),
      BrightBlue: Color(0xFF3B8EEA),
      BrightMagenta: Color(0xFFD670D6),
      BrightCyan: Color(0xFF29B8DB),
      BrightWhite: Color(0xFFA5A5A5),
    ),
  );

  /// VS Code High Contrast Dark（minimumContrastRatio = 7.0）。
  static const TerminalThemeTokens VscodeHighContrastDark = TerminalThemeTokens(
    Id: 'vscode-high-contrast-dark',
    IsDark: true,
    IsHighContrast: true,
    Surface: Color(0xFF000000),
    SurfaceRaised: Color(0xFF141414),
    Canvas: Color(0xFF000000),
    Fg: Color(0xFFFFFFFF),
    FgMuted: Color(0xFFD4D4D4),
    Accent: Color(0xFF6FC3DF),
    Border: Color(0xFF6FC3DF),
    Cursor: Color(0xFFFFFFFF),
    CursorAccent: Color(0xFF000000),
    Selection: Color(0x77FFFFFF),
    SelectionInactive: Color(0x44FFFFFF),
    FindMatch: Color(0xFFF38518),
    FindMatchActive: Color(0xFFFFD602),
    DrawBoldInBrightColors: true,
    MinimumContrastRatio: 7.0,
    Ansi: TerminalAnsiPalette(
      Black: Color(0xFF000000),
      Red: Color(0xFFFF5F5F),
      Green: Color(0xFF5FFF87),
      Yellow: Color(0xFFFFFF5F),
      Blue: Color(0xFF5FAFFF),
      Magenta: Color(0xFFFF5FFF),
      Cyan: Color(0xFF5FFFFF),
      White: Color(0xFFFFFFFF),
      BrightBlack: Color(0xFF999999),
      BrightRed: Color(0xFFFF8787),
      BrightGreen: Color(0xFF87FFA5),
      BrightYellow: Color(0xFFFFFF87),
      BrightBlue: Color(0xFF87CFFF),
      BrightMagenta: Color(0xFFFF87FF),
      BrightCyan: Color(0xFF87FFFF),
      BrightWhite: Color(0xFFFFFFFF),
    ),
  );

  /// VS Code High Contrast Light（minimumContrastRatio = 7.0）。
  static const TerminalThemeTokens VscodeHighContrastLight =
      TerminalThemeTokens(
        Id: 'vscode-high-contrast-light',
        IsDark: false,
        IsHighContrast: true,
        Surface: Color(0xFFFFFFFF),
        SurfaceRaised: Color(0xFFF0F0F0),
        Canvas: Color(0xFFFFFFFF),
        Fg: Color(0xFF000000),
        FgMuted: Color(0xFF292929),
        Accent: Color(0xFF0F4A85),
        Border: Color(0xFF0F4A85),
        Cursor: Color(0xFF000000),
        CursorAccent: Color(0xFFFFFFFF),
        Selection: Color(0x440F4A85),
        SelectionInactive: Color(0x280F4A85),
        FindMatch: Color(0xFF0F4A85),
        FindMatchActive: Color(0xFFB5200D),
        DrawBoldInBrightColors: false,
        MinimumContrastRatio: 7.0,
        Ansi: TerminalAnsiPalette(
          Black: Color(0xFF000000),
          Red: Color(0xFFB5200D),
          Green: Color(0xFF005A00),
          Yellow: Color(0xFF5D4600),
          Blue: Color(0xFF0451A5),
          Magenta: Color(0xFF7B007B),
          Cyan: Color(0xFF005E73),
          White: Color(0xFF333333),
          BrightBlack: Color(0xFF4A4A4A),
          BrightRed: Color(0xFF9C1A0B),
          BrightGreen: Color(0xFF004700),
          BrightYellow: Color(0xFF4A3700),
          BrightBlue: Color(0xFF003B8E),
          BrightMagenta: Color(0xFF630063),
          BrightCyan: Color(0xFF004A5B),
          BrightWhite: Color(0xFF595959),
        ),
      );

  /// 保留旧版 GitHub Primer 深色调色板（向后兼容备选）。
  static const TerminalThemeTokens PrimerDark = TerminalThemeTokens(
    Id: 'primer-dark',
    IsDark: true,
    IsHighContrast: false,
    Surface: Color(0xFF111622),
    SurfaceRaised: Color(0xFF1A2233),
    Canvas: Color(0xFF0B0F17),
    Fg: Color(0xFFE6EDF3),
    FgMuted: Color(0xFF8B949E),
    Accent: Color(0xFF38BDF8),
    Border: Color(0xFF2B3445),
    Cursor: Color(0xFF38BDF8),
    CursorAccent: Color(0xFF0B0F17),
    Selection: Color(0x4738BDF8),
    SelectionInactive: Color(0x3394A3B8),
    FindMatch: Color(0xFF3D4F69),
    FindMatchActive: Color(0xFF9E6A03),
    DrawBoldInBrightColors: true,
    MinimumContrastRatio: 4.5,
    Ansi: TerminalAnsiPalette(
      Black: Color(0xFF484F58),
      Red: Color(0xFFFF7B72),
      Green: Color(0xFF3FB950),
      Yellow: Color(0xFFD29922),
      Blue: Color(0xFF58A6FF),
      Magenta: Color(0xFFBC8CFF),
      Cyan: Color(0xFF39C5CF),
      White: Color(0xFFB1BAC4),
      BrightBlack: Color(0xFF6E7681),
      BrightRed: Color(0xFFFFA198),
      BrightGreen: Color(0xFF56D364),
      BrightYellow: Color(0xFFE3B341),
      BrightBlue: Color(0xFF79C0FF),
      BrightMagenta: Color(0xFFD2A8FF),
      BrightCyan: Color(0xFF56D4DD),
      BrightWhite: Color(0xFFF0F6FC),
    ),
  );

  /// 保留旧版 GitHub Primer 浅色调色板（向后兼容备选）。
  static const TerminalThemeTokens PrimerLight = TerminalThemeTokens(
    Id: 'primer-light',
    IsDark: false,
    IsHighContrast: false,
    Surface: Color(0xFFF5F7FA),
    SurfaceRaised: Color(0xFFEEF2F7),
    Canvas: Color(0xFFFFFFFF),
    Fg: Color(0xFF1F2328),
    FgMuted: Color(0xFF6B7280),
    Accent: Color(0xFF0969DA),
    Border: Color(0xFFD0D7DE),
    Cursor: Color(0xFF0969DA),
    CursorAccent: Color(0xFFFFFFFF),
    Selection: Color(0x380969DA),
    SelectionInactive: Color(0x338C959F),
    FindMatch: Color(0xFFFFF8C5),
    FindMatchActive: Color(0xFFF2CC60),
    DrawBoldInBrightColors: false,
    MinimumContrastRatio: 4.5,
    Ansi: TerminalAnsiPalette(
      Black: Color(0xFF24292F),
      Red: Color(0xFFCF222E),
      Green: Color(0xFF116329),
      Yellow: Color(0xFF4D2D00),
      Blue: Color(0xFF0969DA),
      Magenta: Color(0xFF8250DF),
      Cyan: Color(0xFF1B7C83),
      White: Color(0xFF6E7781),
      BrightBlack: Color(0xFF57606A),
      BrightRed: Color(0xFFA40E26),
      BrightGreen: Color(0xFF1A7F37),
      BrightYellow: Color(0xFF633C01),
      BrightBlue: Color(0xFF218BFF),
      BrightMagenta: Color(0xFFA475F9),
      BrightCyan: Color(0xFF3192AA),
      BrightWhite: Color(0xFF8C959F),
    ),
  );

  /// 按变体与宿主亮度解析唯一语义 Token（Flutter 为唯一真源）。
  static TerminalThemeTokens Resolve(
    TerminalThemeVariant Variant, {
    required Brightness HostBrightness,
    bool HighContrast = false,
  }) => switch (Variant) {
    TerminalThemeVariant.VscodeDark =>
      HighContrast ? VscodeHighContrastDark : VscodeDark,
    TerminalThemeVariant.VscodeLight =>
      HighContrast ? VscodeHighContrastLight : VscodeLight,
    TerminalThemeVariant.VscodeHighContrastDark => VscodeHighContrastDark,
    TerminalThemeVariant.VscodeHighContrastLight => VscodeHighContrastLight,
    TerminalThemeVariant.PrimerDark => PrimerDark,
    TerminalThemeVariant.PrimerLight => PrimerLight,
    TerminalThemeVariant.System =>
      HostBrightness == Brightness.dark
          ? (HighContrast ? VscodeHighContrastDark : VscodeDark)
          : (HighContrast ? VscodeHighContrastLight : VscodeLight),
  };

  static TerminalThemeVariant VariantFromName(String? Name) {
    final Key = (Name ?? '').toLowerCase().replaceAll('-', '').replaceAll('_', '');
    return switch (Key) {
      'vscodedark' => TerminalThemeVariant.VscodeDark,
      'vscodelight' => TerminalThemeVariant.VscodeLight,
      'vscodehighcontrastdark' => TerminalThemeVariant.VscodeHighContrastDark,
      'vscodehighcontrastlight' => TerminalThemeVariant.VscodeHighContrastLight,
      'primerdark' => TerminalThemeVariant.PrimerDark,
      'primerlight' => TerminalThemeVariant.PrimerLight,
      'system' || _ => TerminalThemeVariant.System,
    };
  }
}

String _Hex(Color C) {
  final R = (C.r * 255.0).round().clamp(0, 255).toRadixString(16).padLeft(2, '0');
  final G = (C.g * 255.0).round().clamp(0, 255).toRadixString(16).padLeft(2, '0');
  final B = (C.b * 255.0).round().clamp(0, 255).toRadixString(16).padLeft(2, '0');
  return '#$R$G$B';
}

String _Rgba(Color C) {
  final R = (C.r * 255.0).round().clamp(0, 255);
  final G = (C.g * 255.0).round().clamp(0, 255);
  final B = (C.b * 255.0).round().clamp(0, 255);
  final A = C.a.toStringAsFixed(2);
  return 'rgba($R, $G, $B, $A)';
}
