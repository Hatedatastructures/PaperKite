import 'dart:convert';
import 'package:flutter/foundation.dart';

import '../core/device_identity.dart';
import 'terminal_theme.dart';

/// 单条终端自动回复规则（对应 VS Code `terminal.integrated.autoReplies`）。
class TerminalAutoReplyRule {
  const TerminalAutoReplyRule({required this.Matcher, required this.Reply});
  final String Matcher;
  final String Reply;

  Map<String, dynamic> ToJson() => {'matcher': Matcher, 'reply': Reply};

  static TerminalAutoReplyRule? FromJson(dynamic Raw) {
    if (Raw is! Map) return null;
    final Matcher = Raw['matcher'];
    final Reply = Raw['reply'];
    if (Matcher is! String || Matcher.isEmpty || Reply is! String) return null;
    try {
      RegExp(Matcher);
    } catch (_) {
      return null;
    }
    return TerminalAutoReplyRule(Matcher: Matcher, Reply: Reply);
  }
}

/// 匹配终端输出尾部文本并返回第一条命中的自动回复内容（纯函数，便于单测）。
String? MatchTerminalAutoReply(
  List<TerminalAutoReplyRule> Rules,
  String TailText,
) {
  if (Rules.isEmpty || TailText.isEmpty) return null;
  for (final Rule in Rules) {
    try {
      if (RegExp(Rule.Matcher, multiLine: true).hasMatch(TailText)) {
        return Rule.Reply;
      }
    } catch (_) {}
  }
  return null;
}

/// 终端设置（覆盖阶段 1–5 全部可落地的 VS Code `terminal.integrated.*` 语义）。
class TerminalSettings {
  const TerminalSettings({
    // 字体
    this.FollowAppFont = true,
    this.FontFamily = DefaultFontFamily,
    this.FontSize = 13.5,
    this.LineHeight = 1.32,
    this.LetterSpacing = 0.0,
    this.FontWeight = '400',
    this.FontWeightBold = 'bold',
    this.FontLigaturesEnabled = true,
    this.FontLigaturesFeatureSettings = '"calt" 1, "liga" 1',
    this.FontLigaturesFallbackLigatures = false,
    this.FontRendering = 'auto',
    // 光标
    this.CursorStyle = 'bar',
    this.CursorWidth = 2,
    this.CursorBlink = false,
    this.CursorStyleInactive = 'outline',
    // 滚动与绘制
    this.Scrollback = 5000,
    this.ScrollSensitivity = 1.4,
    this.FastScrollSensitivity = 5.0,
    this.MouseWheelScrollSensitivity = 1.0,
    this.SmoothScrollDuration = 150,
    this.MouseWheelZoom = false,
    this.MinimumContrastRatio = 4.5,
    this.DrawBoldTextInBrightColors,
    this.CustomGlyphs = true,
    this.RescaleOverlappingGlyphs = true,
    this.ThemeVariant = TerminalThemeVariant.VscodeDark,
    this.GpuAcceleration = 'auto',
    this.UnicodeVersion = '11',
    this.TabStopWidth = 8,
    // 鼠标、剪贴板与输入
    this.CopyOnSelection = false,
    this.RightClickBehavior = 'copyPaste',
    this.MiddleClickBehavior = 'paste',
    this.AltClickMovesCursor = true,
    this.EnableMultiLinePasteWarning = true,
    this.IgnoreBracketedPasteMode = false,
    this.WordSeparators = r' ()[]{}",`' "'" r'─‘’“”',
    this.Osc52ClipboardMode = 'prompt',
    this.ImeCompositionBridge = true,
    this.SendKeybindingsToShell = false,
    this.AllowChords = true,
    this.CommandsToSkipShell = const ['find', 'copy', 'paste', 'zoomIn', 'zoomOut'],
    this.ShowKeyBarFKeys = false,
    // 行为与链接/图像
    this.EnableBell = true,
    this.EnableVisualBell = true,
    this.BellDuration = 600,
    this.ConfirmOnExit = false,
    this.ConfirmOnKill = true,
    this.ShowExitAlert = true,
    this.EnableImages = false,
    this.EnableFileLinks = true,
    this.AllowedLinkSchemes = const ['http', 'https'],
    this.ShowLinkHover = true,
    this.EnableNotifications = true,
    this.ResizeDimensionsOverlayEnabled = true,
    this.FixedDimensionsCols = 0,
    this.FixedDimensionsRows = 0,
    this.EnableWin32InputMode = false,
    this.EnableKittyKeyboardProtocol = false,
    this.InheritEnv = true,
    this.DetectLocale = 'auto',
    this.DefaultCwd = '',
    this.DefaultProfileWindows = 'PowerShell',
    this.DefaultProfileLinux = 'bash',
    this.PersistentSessionScrollback = 100,
    this.IgnoreProcessNames = const [],
    // Tabs
    this.TabsEnabled = true,
    this.TabsHideCondition = 'never',
    this.TabsShowActiveTerminal = 'singleTerminalOrNarrow',
    this.TabsShowActions = 'always',
    this.TabsLocation = 'top',
    this.TabsEnableAnimation = true,
    this.TabsFocusMode = false,
    this.TabsTitle = r'${process}',
    this.TabsDescription = r'${task}${separator}${cwdFolder}',
    this.TabsSeparator = ' - ',
    // Shell Integration & Sticky Scroll & Suggest
    this.ShellIntegrationEnabled = true,
    this.ShellIntegrationDecorationsEnabled = 'both',
    this.ShellIntegrationTimeout = 1000,
    this.ShellIntegrationEnvironmentReporting = false,
    this.ShellIntegrationQuickFixEnabled = true,
    this.ShellIntegrationHistory = 100,
    this.ShowCommandGuide = true,
    this.StickyScrollEnabled = true,
    this.StickyScrollMaxLineCount = 5,
    this.StickyScrollIgnoredCommands = const ['clear', 'cls', 'Clear-Host'],
    this.SuggestEnabled = true,
    this.SuggestQuickSuggestions = false,
    this.SuggestRunOnEnter = 'never',
    this.SuggestShowStatusBar = false,
    // 无障碍
    this.ScreenReaderMode = false,
    this.ReducedMotion = false,
    // 高级
    this.AutoReplies = const [],
    this.SchemaVersion = 2,
  });

  /// 主界面统一字体（桌面端 Cascadia Code，移动端叠加 ColorOS/系统无衬线中文回退）。
  static const String AppPrimaryFontFamily = 'Cascadia Code';
  static const List<String> AppFontFallback = [
    'Microsoft YaHei UI',
    'OPPO Sans',
    'PingFang SC',
    'Noto Sans CJK SC',
    'Microsoft YaHei',
    'Segoe UI',
    'sans-serif',
  ];

  static const String DefaultFontFamily =
      "'Cascadia Code','Microsoft YaHei UI','OPPO Sans','PingFang SC','Noto Sans CJK SC','Segoe UI',monospace";

  /// 生成跟随主界面字体或自定义字体的 CSS `font-family` 栈（去重，中文无衬线兜底）。
  static String BuildCssFontFamily({
    String? AppFontFamily,
    List<String>? AppFontFallback,
    String? CustomFontFamily,
    bool FollowAppFont = true,
  }) {
    final Names = <String>[];
    final Seen = <String>{};
    void AddName(String Raw) {
      final Cleaned = Raw.trim().replaceAll('"', '').replaceAll("'", '');
      if (Cleaned.isEmpty) return;
      final Key = Cleaned.toLowerCase();
      if (!Seen.add(Key)) return;
      const Generic = {
        'monospace',
        'sans-serif',
        'serif',
        'system-ui',
        'ui-monospace',
      };
      Names.add(Generic.contains(Key) ? Cleaned : "'$Cleaned'");
    }

    if (FollowAppFont) {
      if (AppFontFamily != null && AppFontFamily.isNotEmpty) {
        AddName(AppFontFamily);
      }
      AddName(AppPrimaryFontFamily);
      if (AppFontFallback != null) {
        for (final F in AppFontFallback) {
          AddName(F);
        }
      }
    } else if (CustomFontFamily != null && CustomFontFamily.trim().isNotEmpty) {
      for (final Part in CustomFontFamily.split(',')) {
        AddName(Part);
      }
    } else {
      AddName(AppPrimaryFontFamily);
    }

    for (final F in TerminalSettings.AppFontFallback) {
      if (F.toLowerCase() != 'sans-serif') AddName(F);
    }
    AddName('monospace');
    return Names.join(',');
  }

  final bool FollowAppFont;
  final String FontFamily;
  final double FontSize;
  final double LineHeight;
  final double LetterSpacing;
  final String FontWeight;
  final String FontWeightBold;
  final bool FontLigaturesEnabled;
  final String FontLigaturesFeatureSettings;
  final bool FontLigaturesFallbackLigatures;
  final String FontRendering;

  final String CursorStyle;
  final int CursorWidth;
  final bool CursorBlink;
  final String CursorStyleInactive;

  final int Scrollback;
  final double ScrollSensitivity;
  final double FastScrollSensitivity;
  final double MouseWheelScrollSensitivity;
  final int SmoothScrollDuration;
  final bool MouseWheelZoom;
  final double MinimumContrastRatio;
  final bool? DrawBoldTextInBrightColors;
  final bool CustomGlyphs;
  final bool RescaleOverlappingGlyphs;
  final TerminalThemeVariant ThemeVariant;
  final String GpuAcceleration;
  final String UnicodeVersion;
  final int TabStopWidth;

  final bool CopyOnSelection;
  final String RightClickBehavior;
  final String MiddleClickBehavior;
  final bool AltClickMovesCursor;
  final bool EnableMultiLinePasteWarning;
  final bool IgnoreBracketedPasteMode;
  final String WordSeparators;
  final String Osc52ClipboardMode;
  final bool ImeCompositionBridge;
  final bool SendKeybindingsToShell;
  final bool AllowChords;
  final List<String> CommandsToSkipShell;
  final bool ShowKeyBarFKeys;

  final bool EnableBell;
  final bool EnableVisualBell;
  final int BellDuration;
  final bool ConfirmOnExit;
  final bool ConfirmOnKill;
  final bool ShowExitAlert;
  final bool EnableImages;
  final bool EnableFileLinks;
  final List<String> AllowedLinkSchemes;
  final bool ShowLinkHover;
  final bool EnableNotifications;
  final bool ResizeDimensionsOverlayEnabled;
  final int FixedDimensionsCols;
  final int FixedDimensionsRows;
  final bool EnableWin32InputMode;
  final bool EnableKittyKeyboardProtocol;
  final bool InheritEnv;
  final String DetectLocale;
  final String DefaultCwd;
  final String DefaultProfileWindows;
  final String DefaultProfileLinux;
  final int PersistentSessionScrollback;
  final List<String> IgnoreProcessNames;

  final bool TabsEnabled;
  final String TabsHideCondition;
  final String TabsShowActiveTerminal;
  final String TabsShowActions;
  final String TabsLocation;
  final bool TabsEnableAnimation;
  final bool TabsFocusMode;
  final String TabsTitle;
  final String TabsDescription;
  final String TabsSeparator;

  final bool ShellIntegrationEnabled;
  final String ShellIntegrationDecorationsEnabled;
  final int ShellIntegrationTimeout;
  final bool ShellIntegrationEnvironmentReporting;
  final bool ShellIntegrationQuickFixEnabled;
  final int ShellIntegrationHistory;
  final bool ShowCommandGuide;
  final bool StickyScrollEnabled;
  final int StickyScrollMaxLineCount;
  final List<String> StickyScrollIgnoredCommands;
  final bool SuggestEnabled;
  final bool SuggestQuickSuggestions;
  final String SuggestRunOnEnter;
  final bool SuggestShowStatusBar;

  final bool ScreenReaderMode;
  final bool ReducedMotion;
  final List<TerminalAutoReplyRule> AutoReplies;
  final int SchemaVersion;

  TerminalThemeTokens ResolveTheme(Brightness HostBrightness) =>
      TerminalThemeTokens.Resolve(ThemeVariant, HostBrightness: HostBrightness);

  TerminalSettings CopyWith({
    bool? FollowAppFont,
    String? FontFamily,
    double? FontSize,
    double? LineHeight,
    double? LetterSpacing,
    String? FontWeight,
    String? FontWeightBold,
    bool? FontLigaturesEnabled,
    String? FontLigaturesFeatureSettings,
    bool? FontLigaturesFallbackLigatures,
    String? FontRendering,
    String? CursorStyle,
    int? CursorWidth,
    bool? CursorBlink,
    String? CursorStyleInactive,
    int? Scrollback,
    double? ScrollSensitivity,
    double? FastScrollSensitivity,
    double? MouseWheelScrollSensitivity,
    int? SmoothScrollDuration,
    bool? MouseWheelZoom,
    double? MinimumContrastRatio,
    bool? DrawBoldTextInBrightColors,
    bool? CustomGlyphs,
    bool? RescaleOverlappingGlyphs,
    TerminalThemeVariant? ThemeVariant,
    String? GpuAcceleration,
    String? UnicodeVersion,
    int? TabStopWidth,
    bool? CopyOnSelection,
    String? RightClickBehavior,
    String? MiddleClickBehavior,
    bool? AltClickMovesCursor,
    bool? EnableMultiLinePasteWarning,
    bool? IgnoreBracketedPasteMode,
    String? WordSeparators,
    String? Osc52ClipboardMode,
    bool? ImeCompositionBridge,
    bool? SendKeybindingsToShell,
    bool? AllowChords,
    List<String>? CommandsToSkipShell,
    bool? ShowKeyBarFKeys,
    bool? EnableBell,
    bool? EnableVisualBell,
    int? BellDuration,
    bool? ConfirmOnExit,
    bool? ConfirmOnKill,
    bool? ShowExitAlert,
    bool? EnableImages,
    bool? EnableFileLinks,
    List<String>? AllowedLinkSchemes,
    bool? ShowLinkHover,
    bool? EnableNotifications,
    bool? ResizeDimensionsOverlayEnabled,
    int? FixedDimensionsCols,
    int? FixedDimensionsRows,
    bool? EnableWin32InputMode,
    bool? EnableKittyKeyboardProtocol,
    bool? InheritEnv,
    String? DetectLocale,
    String? DefaultCwd,
    String? DefaultProfileWindows,
    String? DefaultProfileLinux,
    int? PersistentSessionScrollback,
    List<String>? IgnoreProcessNames,
    bool? TabsEnabled,
    String? TabsHideCondition,
    String? TabsShowActiveTerminal,
    String? TabsShowActions,
    String? TabsLocation,
    bool? TabsEnableAnimation,
    bool? TabsFocusMode,
    String? TabsTitle,
    String? TabsDescription,
    String? TabsSeparator,
    bool? ShellIntegrationEnabled,
    String? ShellIntegrationDecorationsEnabled,
    int? ShellIntegrationTimeout,
    bool? ShellIntegrationEnvironmentReporting,
    bool? ShellIntegrationQuickFixEnabled,
    int? ShellIntegrationHistory,
    bool? ShowCommandGuide,
    bool? StickyScrollEnabled,
    int? StickyScrollMaxLineCount,
    List<String>? StickyScrollIgnoredCommands,
    bool? SuggestEnabled,
    bool? SuggestQuickSuggestions,
    String? SuggestRunOnEnter,
    bool? SuggestShowStatusBar,
    bool? ScreenReaderMode,
    bool? ReducedMotion,
    List<TerminalAutoReplyRule>? AutoReplies,
  }) => TerminalSettings(
    FollowAppFont: FollowAppFont ?? this.FollowAppFont,
    FontFamily: FontFamily ?? this.FontFamily,
    FontSize: (FontSize ?? this.FontSize).clamp(10.0, 32.0),
    LineHeight: (LineHeight ?? this.LineHeight).clamp(0.8, 2.5),
    LetterSpacing: (LetterSpacing ?? this.LetterSpacing).clamp(-2.0, 8.0),
    FontWeight: FontWeight ?? this.FontWeight,
    FontWeightBold: FontWeightBold ?? this.FontWeightBold,
    FontLigaturesEnabled: FontLigaturesEnabled ?? this.FontLigaturesEnabled,
    FontLigaturesFeatureSettings:
        FontLigaturesFeatureSettings ?? this.FontLigaturesFeatureSettings,
    FontLigaturesFallbackLigatures:
        FontLigaturesFallbackLigatures ?? this.FontLigaturesFallbackLigatures,
    FontRendering: FontRendering ?? this.FontRendering,
    CursorStyle: _OneOf(CursorStyle ?? this.CursorStyle, const [
      'block',
      'bar',
      'underline',
    ], 'bar'),
    CursorWidth: (CursorWidth ?? this.CursorWidth).clamp(1, 8),
    CursorBlink: CursorBlink ?? this.CursorBlink,
    CursorStyleInactive: _OneOf(
      CursorStyleInactive ?? this.CursorStyleInactive,
      const ['outline', 'block', 'bar', 'underline', 'none'],
      'outline',
    ),
    Scrollback: (Scrollback ?? this.Scrollback).clamp(100, 10000),
    ScrollSensitivity: (ScrollSensitivity ?? this.ScrollSensitivity).clamp(
      0.2,
      8.0,
    ),
    FastScrollSensitivity:
        (FastScrollSensitivity ?? this.FastScrollSensitivity).clamp(1.0, 20.0),
    MouseWheelScrollSensitivity:
        (MouseWheelScrollSensitivity ?? this.MouseWheelScrollSensitivity).clamp(
          0.2,
          8.0,
        ),
    SmoothScrollDuration: (SmoothScrollDuration ?? this.SmoothScrollDuration)
        .clamp(0, 400),
    MouseWheelZoom: MouseWheelZoom ?? this.MouseWheelZoom,
    MinimumContrastRatio: (MinimumContrastRatio ?? this.MinimumContrastRatio)
        .clamp(1.0, 21.0),
    DrawBoldTextInBrightColors:
        DrawBoldTextInBrightColors ?? this.DrawBoldTextInBrightColors,
    CustomGlyphs: CustomGlyphs ?? this.CustomGlyphs,
    RescaleOverlappingGlyphs:
        RescaleOverlappingGlyphs ?? this.RescaleOverlappingGlyphs,
    ThemeVariant: ThemeVariant ?? this.ThemeVariant,
    GpuAcceleration: _OneOf(GpuAcceleration ?? this.GpuAcceleration, const [
      'auto',
      'on',
      'off',
    ], 'auto'),
    UnicodeVersion: _OneOf(UnicodeVersion ?? this.UnicodeVersion, const [
      '11',
      '6',
    ], '11'),
    TabStopWidth: (TabStopWidth ?? this.TabStopWidth).clamp(1, 16),
    CopyOnSelection: CopyOnSelection ?? this.CopyOnSelection,
    RightClickBehavior: _OneOf(
      RightClickBehavior ?? this.RightClickBehavior,
      const ['default', 'copyPaste', 'paste', 'selectWord', 'nothing'],
      'copyPaste',
    ),
    MiddleClickBehavior: _OneOf(
      MiddleClickBehavior ?? this.MiddleClickBehavior,
      const ['paste', 'none'],
      'paste',
    ),
    AltClickMovesCursor: AltClickMovesCursor ?? this.AltClickMovesCursor,
    EnableMultiLinePasteWarning:
        EnableMultiLinePasteWarning ?? this.EnableMultiLinePasteWarning,
    IgnoreBracketedPasteMode:
        IgnoreBracketedPasteMode ?? this.IgnoreBracketedPasteMode,
    WordSeparators: WordSeparators ?? this.WordSeparators,
    Osc52ClipboardMode: _OneOf(
      Osc52ClipboardMode ?? this.Osc52ClipboardMode,
      const ['off', 'prompt', 'allow'],
      'prompt',
    ),
    ImeCompositionBridge: ImeCompositionBridge ?? this.ImeCompositionBridge,
    SendKeybindingsToShell:
        SendKeybindingsToShell ?? this.SendKeybindingsToShell,
    AllowChords: AllowChords ?? this.AllowChords,
    CommandsToSkipShell: CommandsToSkipShell ?? this.CommandsToSkipShell,
    ShowKeyBarFKeys: ShowKeyBarFKeys ?? this.ShowKeyBarFKeys,
    EnableBell: EnableBell ?? this.EnableBell,
    EnableVisualBell: EnableVisualBell ?? this.EnableVisualBell,
    BellDuration: (BellDuration ?? this.BellDuration).clamp(100, 3000),
    ConfirmOnExit: ConfirmOnExit ?? this.ConfirmOnExit,
    ConfirmOnKill: ConfirmOnKill ?? this.ConfirmOnKill,
    ShowExitAlert: ShowExitAlert ?? this.ShowExitAlert,
    EnableImages: EnableImages ?? this.EnableImages,
    EnableFileLinks: EnableFileLinks ?? this.EnableFileLinks,
    AllowedLinkSchemes: AllowedLinkSchemes ?? this.AllowedLinkSchemes,
    ShowLinkHover: ShowLinkHover ?? this.ShowLinkHover,
    EnableNotifications: EnableNotifications ?? this.EnableNotifications,
    ResizeDimensionsOverlayEnabled:
        ResizeDimensionsOverlayEnabled ?? this.ResizeDimensionsOverlayEnabled,
    FixedDimensionsCols: (FixedDimensionsCols ?? this.FixedDimensionsCols)
        .clamp(0, 600),
    FixedDimensionsRows: (FixedDimensionsRows ?? this.FixedDimensionsRows)
        .clamp(0, 300),
    EnableWin32InputMode: EnableWin32InputMode ?? this.EnableWin32InputMode,
    EnableKittyKeyboardProtocol:
        EnableKittyKeyboardProtocol ?? this.EnableKittyKeyboardProtocol,
    InheritEnv: InheritEnv ?? this.InheritEnv,
    DetectLocale: DetectLocale ?? this.DetectLocale,
    DefaultCwd: DefaultCwd ?? this.DefaultCwd,
    DefaultProfileWindows:
        DefaultProfileWindows ?? this.DefaultProfileWindows,
    DefaultProfileLinux: DefaultProfileLinux ?? this.DefaultProfileLinux,
    PersistentSessionScrollback:
        (PersistentSessionScrollback ?? this.PersistentSessionScrollback).clamp(
          0,
          10000,
        ),
    IgnoreProcessNames: IgnoreProcessNames ?? this.IgnoreProcessNames,
    TabsEnabled: TabsEnabled ?? this.TabsEnabled,
    TabsHideCondition: TabsHideCondition ?? this.TabsHideCondition,
    TabsShowActiveTerminal:
        TabsShowActiveTerminal ?? this.TabsShowActiveTerminal,
    TabsShowActions: TabsShowActions ?? this.TabsShowActions,
    TabsLocation: TabsLocation ?? this.TabsLocation,
    TabsEnableAnimation: TabsEnableAnimation ?? this.TabsEnableAnimation,
    TabsFocusMode: TabsFocusMode ?? this.TabsFocusMode,
    TabsTitle: TabsTitle ?? this.TabsTitle,
    TabsDescription: TabsDescription ?? this.TabsDescription,
    TabsSeparator: TabsSeparator ?? this.TabsSeparator,
    ShellIntegrationEnabled:
        ShellIntegrationEnabled ?? this.ShellIntegrationEnabled,
    ShellIntegrationDecorationsEnabled: _OneOf(
      ShellIntegrationDecorationsEnabled ??
          this.ShellIntegrationDecorationsEnabled,
      const ['both', 'gutter', 'overviewRuler', 'never'],
      'both',
    ),
    ShellIntegrationTimeout:
        (ShellIntegrationTimeout ?? this.ShellIntegrationTimeout).clamp(
          100,
          10000,
        ),
    ShellIntegrationEnvironmentReporting:
        ShellIntegrationEnvironmentReporting ??
        this.ShellIntegrationEnvironmentReporting,
    ShellIntegrationQuickFixEnabled:
        ShellIntegrationQuickFixEnabled ?? this.ShellIntegrationQuickFixEnabled,
    ShellIntegrationHistory:
        (ShellIntegrationHistory ?? this.ShellIntegrationHistory).clamp(0, 500),
    ShowCommandGuide: ShowCommandGuide ?? this.ShowCommandGuide,
    StickyScrollEnabled: StickyScrollEnabled ?? this.StickyScrollEnabled,
    StickyScrollMaxLineCount:
        (StickyScrollMaxLineCount ?? this.StickyScrollMaxLineCount).clamp(1, 10),
    StickyScrollIgnoredCommands:
        StickyScrollIgnoredCommands ?? this.StickyScrollIgnoredCommands,
    SuggestEnabled: SuggestEnabled ?? this.SuggestEnabled,
    SuggestQuickSuggestions:
        SuggestQuickSuggestions ?? this.SuggestQuickSuggestions,
    SuggestRunOnEnter: SuggestRunOnEnter ?? this.SuggestRunOnEnter,
    SuggestShowStatusBar: SuggestShowStatusBar ?? this.SuggestShowStatusBar,
    ScreenReaderMode: ScreenReaderMode ?? this.ScreenReaderMode,
    ReducedMotion: ReducedMotion ?? this.ReducedMotion,
    AutoReplies: AutoReplies ?? this.AutoReplies,
    SchemaVersion: SchemaVersion,
  );

  Map<String, dynamic> ToJson() => {
    'schemaVersion': SchemaVersion,
    'followAppFont': FollowAppFont,
    'fontFamily': FontFamily,
    'fontSize': FontSize,
    'lineHeight': LineHeight,
    'letterSpacing': LetterSpacing,
    'fontWeight': FontWeight,
    'fontWeightBold': FontWeightBold,
    'fontLigatures': {
      'enabled': FontLigaturesEnabled,
      'featureSettings': FontLigaturesFeatureSettings,
      'fallbackLigatures': FontLigaturesFallbackLigatures,
    },
    'fontRendering': FontRendering,
    'cursorStyle': CursorStyle,
    'cursorWidth': CursorWidth,
    'cursorBlink': CursorBlink,
    'cursorStyleInactive': CursorStyleInactive,
    'scrollback': Scrollback,
    'scrollSensitivity': ScrollSensitivity,
    'fastScrollSensitivity': FastScrollSensitivity,
    'mouseWheelScrollSensitivity': MouseWheelScrollSensitivity,
    'smoothScrollDuration': SmoothScrollDuration,
    'mouseWheelZoom': MouseWheelZoom,
    'minimumContrastRatio': MinimumContrastRatio,
    if (DrawBoldTextInBrightColors != null)
      'drawBoldTextInBrightColors': DrawBoldTextInBrightColors,
    'customGlyphs': CustomGlyphs,
    'rescaleOverlappingGlyphs': RescaleOverlappingGlyphs,
    'themeVariant': ThemeVariant.name,
    'gpuAcceleration': GpuAcceleration,
    'unicodeVersion': UnicodeVersion,
    'tabStopWidth': TabStopWidth,
    'copyOnSelection': CopyOnSelection,
    'rightClickBehavior': RightClickBehavior,
    'middleClickBehavior': MiddleClickBehavior,
    'altClickMovesCursor': AltClickMovesCursor,
    'enableMultiLinePasteWarning': EnableMultiLinePasteWarning,
    'ignoreBracketedPasteMode': IgnoreBracketedPasteMode,
    'wordSeparators': WordSeparators,
    'osc52ClipboardMode': Osc52ClipboardMode,
    'imeCompositionBridge': ImeCompositionBridge,
    'sendKeybindingsToShell': SendKeybindingsToShell,
    'allowChords': AllowChords,
    'commandsToSkipShell': CommandsToSkipShell,
    'showKeyBarFKeys': ShowKeyBarFKeys,
    'enableBell': EnableBell,
    'enableVisualBell': EnableVisualBell,
    'bellDuration': BellDuration,
    'confirmOnExit': ConfirmOnExit,
    'confirmOnKill': ConfirmOnKill,
    'showExitAlert': ShowExitAlert,
    'enableImages': EnableImages,
    'enableFileLinks': EnableFileLinks,
    'allowedLinkSchemes': AllowedLinkSchemes,
    'showLinkHover': ShowLinkHover,
    'enableNotifications': EnableNotifications,
    'resizeDimensionsOverlayEnabled': ResizeDimensionsOverlayEnabled,
    'fixedDimensionsCols': FixedDimensionsCols,
    'fixedDimensionsRows': FixedDimensionsRows,
    'enableWin32InputMode': EnableWin32InputMode,
    'enableKittyKeyboardProtocol': EnableKittyKeyboardProtocol,
    'inheritEnv': InheritEnv,
    'detectLocale': DetectLocale,
    'defaultCwd': DefaultCwd,
    'defaultProfileWindows': DefaultProfileWindows,
    'defaultProfileLinux': DefaultProfileLinux,
    'persistentSessionScrollback': PersistentSessionScrollback,
    'ignoreProcessNames': IgnoreProcessNames,
    'tabs': {
      'enabled': TabsEnabled,
      'hideCondition': TabsHideCondition,
      'showActiveTerminal': TabsShowActiveTerminal,
      'showActions': TabsShowActions,
      'location': TabsLocation,
      'enableAnimation': TabsEnableAnimation,
      'focusMode': TabsFocusMode,
      'title': TabsTitle,
      'description': TabsDescription,
      'separator': TabsSeparator,
    },
    'shellIntegration': {
      'enabled': ShellIntegrationEnabled,
      'decorationsEnabled': ShellIntegrationDecorationsEnabled,
      'timeout': ShellIntegrationTimeout,
      'environmentReporting': ShellIntegrationEnvironmentReporting,
      'quickFixEnabled': ShellIntegrationQuickFixEnabled,
      'history': ShellIntegrationHistory,
      'showCommandGuide': ShowCommandGuide,
    },
    'stickyScroll': {
      'enabled': StickyScrollEnabled,
      'maxLineCount': StickyScrollMaxLineCount,
      'ignoredCommands': StickyScrollIgnoredCommands,
    },
    'suggest': {
      'enabled': SuggestEnabled,
      'quickSuggestions': SuggestQuickSuggestions,
      'runOnEnter': SuggestRunOnEnter,
      'showStatusBar': SuggestShowStatusBar,
    },
    'screenReaderMode': ScreenReaderMode,
    'reducedMotion': ReducedMotion,
    'autoReplies': AutoReplies.map((R) => R.ToJson()).toList(),
  };

  /// 构造推送给 `assets/terminal/terminal.js` `ApplyTerminalOptions(...)` 的载荷。
  Map<String, dynamic> ToBridgeOptions(
    Brightness HostBrightness, {
    String? AppFontFamily,
    List<String>? AppFontFallback,
  }) {
    final Theme = ResolveTheme(HostBrightness);
    final EffectiveFont = BuildCssFontFamily(
      AppFontFamily: AppFontFamily,
      AppFontFallback: AppFontFallback,
      CustomFontFamily: FontFamily,
      FollowAppFont: FollowAppFont,
    );
    return {
      'fontFamily': EffectiveFont,
      'fontSize': FontSize,
      'lineHeight': LineHeight,
      'letterSpacing': LetterSpacing,
      'fontWeight': FontWeight,
      'fontWeightBold': FontWeightBold,
      'fontLigatures': {
        'enabled': FontLigaturesEnabled,
        'featureSettings': FontLigaturesFeatureSettings,
        'fallbackLigatures': FontLigaturesFallbackLigatures,
      },
      'cursorStyle': CursorStyle,
      'cursorWidth': CursorWidth,
      'cursorBlink': CursorBlink,
      'cursorStyleInactive': CursorStyleInactive,
      'scrollback': Scrollback,
      'scrollSensitivity': ScrollSensitivity,
      'fastScrollSensitivity': FastScrollSensitivity,
      'smoothScrollDuration': ReducedMotion ? 0 : SmoothScrollDuration,
      'minimumContrastRatio': Theme.IsHighContrast
          ? (MinimumContrastRatio < 7.0 ? 7.0 : MinimumContrastRatio)
          : MinimumContrastRatio,
      'drawBoldTextInBrightColors':
          DrawBoldTextInBrightColors ?? Theme.DrawBoldInBrightColors,
      'customGlyphs': CustomGlyphs,
      'rescaleOverlappingGlyphs': RescaleOverlappingGlyphs,
      'gpuAcceleration': GpuAcceleration,
      'unicodeVersion': UnicodeVersion,
      'tabStopWidth': TabStopWidth,
      'screenReaderMode': ScreenReaderMode,
      'rightClickBehavior': RightClickBehavior,
      'copyOnSelection': CopyOnSelection,
      'altClickMovesCursor': AltClickMovesCursor,
      'ignoreBracketedPasteMode': IgnoreBracketedPasteMode,
      'wordSeparators': WordSeparators,
      'osc52ClipboardMode': Osc52ClipboardMode,
      'imeCompositionBridge': ImeCompositionBridge,
      'enableImages': EnableImages,
      'enableFileLinks': EnableFileLinks,
      'allowedLinkSchemes': AllowedLinkSchemes,
      'enableBell': EnableBell,
      'enableVisualBell': EnableVisualBell,
      'bellDuration': BellDuration,
      'stickyScrollEnabled': StickyScrollEnabled,
      'stickyScrollMaxLineCount': StickyScrollMaxLineCount,
      'stickyScrollIgnoredCommands': StickyScrollIgnoredCommands,
      'decorationsEnabled': ShellIntegrationDecorationsEnabled,
      'shellIntegrationEnabled': ShellIntegrationEnabled,
      'showCommandGuide': ShowCommandGuide,
      'resizeDimensionsOverlayEnabled': ResizeDimensionsOverlayEnabled,
      'fixedDimensionsCols': FixedDimensionsCols,
      'fixedDimensionsRows': FixedDimensionsRows,
      'theme': Theme.ToXtermJson(),
      'searchDecorations': Theme.ToSearchDecorations(),
    };
  }

  /// 反序列化并容忍未知字段；支持从旧版 `preferences`（`terminalFont`, `terminalDark`）迁移。
  static TerminalSettings FromJson(
    Map<String, dynamic> Json, {
    Map<String, dynamic>? LegacyPreferences,
  }) {
    final Lig = Json['fontLigatures'] is Map
        ? (Json['fontLigatures'] as Map).cast<String, dynamic>()
        : const <String, dynamic>{};
    final Tabs = Json['tabs'] is Map
        ? (Json['tabs'] as Map).cast<String, dynamic>()
        : const <String, dynamic>{};
    final Si = Json['shellIntegration'] is Map
        ? (Json['shellIntegration'] as Map).cast<String, dynamic>()
        : const <String, dynamic>{};
    final Sticky = Json['stickyScroll'] is Map
        ? (Json['stickyScroll'] as Map).cast<String, dynamic>()
        : const <String, dynamic>{};
    final Sug = Json['suggest'] is Map
        ? (Json['suggest'] as Map).cast<String, dynamic>()
        : const <String, dynamic>{};

    double Num(dynamic V, double Fallback) =>
        V is num ? V.toDouble() : Fallback;
    int Int(dynamic V, int Fallback) => V is num ? V.round() : Fallback;
    bool Bool(dynamic V, bool Fallback) => V is bool ? V : Fallback;
    String Str(dynamic V, String Fallback) =>
        V is String && V.isNotEmpty ? V : Fallback;
    List<String> StrList(dynamic V, List<String> Fallback) => V is List
        ? V.whereType<String>().toList()
        : Fallback;

    final LegacyFont = LegacyPreferences?['terminalFont'];
    final LegacyDark = LegacyPreferences?['terminalDark'];
    final ThemeName = Json['themeVariant'] as String?;
    final ResolvedTheme = ThemeName != null
        ? TerminalThemeTokens.VariantFromName(ThemeName)
        : (LegacyDark is bool
              ? (LegacyDark
                    ? TerminalThemeVariant.VscodeDark
                    : TerminalThemeVariant.VscodeLight)
              : TerminalThemeVariant.VscodeDark);

    final Rules = <TerminalAutoReplyRule>[];
    if (Json['autoReplies'] is List) {
      for (final Entry in Json['autoReplies'] as List) {
        final Rule = TerminalAutoReplyRule.FromJson(Entry);
        if (Rule != null) Rules.add(Rule);
      }
    }

    return const TerminalSettings().CopyWith(
      FollowAppFont: Bool(Json['followAppFont'], true),
      FontFamily: Str(Json['fontFamily'], DefaultFontFamily),
      FontSize: Num(
        Json['fontSize'],
        LegacyFont is num ? LegacyFont.toDouble() : 13.5,
      ),
      LineHeight: Num(Json['lineHeight'], 1.32),
      LetterSpacing: Num(Json['letterSpacing'], 0.0),
      FontWeight: Str(Json['fontWeight'], '400'),
      FontWeightBold: Str(Json['fontWeightBold'], 'bold'),
      FontLigaturesEnabled: Bool(Lig['enabled'], true),
      FontLigaturesFeatureSettings: Str(
        Lig['featureSettings'],
        '"calt" 1, "liga" 1',
      ),
      FontLigaturesFallbackLigatures: Bool(Lig['fallbackLigatures'], false),
      FontRendering: Str(Json['fontRendering'], 'auto'),
      CursorStyle: Str(Json['cursorStyle'], 'bar'),
      CursorWidth: Int(Json['cursorWidth'], 2),
      CursorBlink: Bool(Json['cursorBlink'], false),
      CursorStyleInactive: Str(Json['cursorStyleInactive'], 'outline'),
      Scrollback: Int(Json['scrollback'], 5000),
      ScrollSensitivity: Num(Json['scrollSensitivity'], 1.4),
      FastScrollSensitivity: Num(Json['fastScrollSensitivity'], 5.0),
      MouseWheelScrollSensitivity: Num(
        Json['mouseWheelScrollSensitivity'],
        1.0,
      ),
      SmoothScrollDuration: Int(Json['smoothScrollDuration'], 150),
      MouseWheelZoom: Bool(Json['mouseWheelZoom'], false),
      MinimumContrastRatio: Num(Json['minimumContrastRatio'], 4.5),
      DrawBoldTextInBrightColors:
          Json['drawBoldTextInBrightColors'] is bool
              ? Json['drawBoldTextInBrightColors'] as bool
              : null,
      CustomGlyphs: Bool(Json['customGlyphs'], true),
      RescaleOverlappingGlyphs: Bool(Json['rescaleOverlappingGlyphs'], true),
      ThemeVariant: ResolvedTheme,
      GpuAcceleration: Str(Json['gpuAcceleration'], 'auto'),
      UnicodeVersion: Str(Json['unicodeVersion'], '11'),
      TabStopWidth: Int(Json['tabStopWidth'], 8),
      CopyOnSelection: Bool(Json['copyOnSelection'], false),
      RightClickBehavior: Str(Json['rightClickBehavior'], 'copyPaste'),
      MiddleClickBehavior: Str(Json['middleClickBehavior'], 'paste'),
      AltClickMovesCursor: Bool(Json['altClickMovesCursor'], true),
      EnableMultiLinePasteWarning: Bool(
        Json['enableMultiLinePasteWarning'],
        true,
      ),
      IgnoreBracketedPasteMode: Bool(Json['ignoreBracketedPasteMode'], false),
      WordSeparators:
          Json['wordSeparators'] is String
              ? Json['wordSeparators'] as String
              : r' ()[]{}",`' "'" r'─‘’“”',
      Osc52ClipboardMode: Str(Json['osc52ClipboardMode'], 'prompt'),
      ImeCompositionBridge: Bool(Json['imeCompositionBridge'], true),
      SendKeybindingsToShell: Bool(Json['sendKeybindingsToShell'], false),
      AllowChords: Bool(Json['allowChords'], true),
      CommandsToSkipShell: StrList(Json['commandsToSkipShell'], const [
        'find',
        'copy',
        'paste',
        'zoomIn',
        'zoomOut',
      ]),
      ShowKeyBarFKeys: Bool(Json['showKeyBarFKeys'], false),
      EnableBell: Bool(Json['enableBell'], true),
      EnableVisualBell: Bool(Json['enableVisualBell'], true),
      BellDuration: Int(Json['bellDuration'], 600),
      ConfirmOnExit: Bool(Json['confirmOnExit'], false),
      ConfirmOnKill: Bool(Json['confirmOnKill'], true),
      ShowExitAlert: Bool(Json['showExitAlert'], true),
      EnableImages: Bool(Json['enableImages'], false),
      EnableFileLinks: Bool(Json['enableFileLinks'], true),
      AllowedLinkSchemes: StrList(Json['allowedLinkSchemes'], const [
        'http',
        'https',
      ]),
      ShowLinkHover: Bool(Json['showLinkHover'], true),
      EnableNotifications: Bool(Json['enableNotifications'], true),
      ResizeDimensionsOverlayEnabled: Bool(
        Json['resizeDimensionsOverlayEnabled'],
        true,
      ),
      FixedDimensionsCols: Int(Json['fixedDimensionsCols'], 0),
      FixedDimensionsRows: Int(Json['fixedDimensionsRows'], 0),
      EnableWin32InputMode: Bool(Json['enableWin32InputMode'], false),
      EnableKittyKeyboardProtocol: Bool(
        Json['enableKittyKeyboardProtocol'],
        false,
      ),
      InheritEnv: Bool(Json['inheritEnv'], true),
      DetectLocale: Str(Json['detectLocale'], 'auto'),
      DefaultCwd: Json['defaultCwd'] is String ? Json['defaultCwd'] as String : '',
      DefaultProfileWindows: Str(Json['defaultProfileWindows'], 'PowerShell'),
      DefaultProfileLinux: Str(Json['defaultProfileLinux'], 'bash'),
      PersistentSessionScrollback: Int(
        Json['persistentSessionScrollback'],
        100,
      ),
      IgnoreProcessNames: StrList(Json['ignoreProcessNames'], const []),
      TabsEnabled: Bool(Tabs['enabled'], true),
      TabsHideCondition: Str(Tabs['hideCondition'], 'never'),
      TabsShowActiveTerminal: Str(
        Tabs['showActiveTerminal'],
        'singleTerminalOrNarrow',
      ),
      TabsShowActions: Str(Tabs['showActions'], 'always'),
      TabsLocation: Str(Tabs['location'], 'top'),
      TabsEnableAnimation: Bool(Tabs['enableAnimation'], true),
      TabsFocusMode: Bool(Tabs['focusMode'], false),
      TabsTitle: Str(Tabs['title'], r'${process}'),
      TabsDescription: Str(
        Tabs['description'],
        r'${task}${separator}${cwdFolder}',
      ),
      TabsSeparator:
          Tabs['separator'] is String ? Tabs['separator'] as String : ' - ',
      ShellIntegrationEnabled: Bool(Si['enabled'], true),
      ShellIntegrationDecorationsEnabled: Str(
        Si['decorationsEnabled'],
        'both',
      ),
      ShellIntegrationTimeout: Int(Si['timeout'], 1000),
      ShellIntegrationEnvironmentReporting: Bool(
        Si['environmentReporting'],
        false,
      ),
      ShellIntegrationQuickFixEnabled: Bool(Si['quickFixEnabled'], true),
      ShellIntegrationHistory: Int(Si['history'], 100),
      ShowCommandGuide: Bool(Si['showCommandGuide'], true),
      StickyScrollEnabled: Bool(Sticky['enabled'], true),
      StickyScrollMaxLineCount: Int(Sticky['maxLineCount'], 5),
      StickyScrollIgnoredCommands: StrList(
        Sticky['ignoredCommands'],
        const ['clear', 'cls', 'Clear-Host'],
      ),
      SuggestEnabled: Bool(Sug['enabled'], true),
      SuggestQuickSuggestions: Bool(Sug['quickSuggestions'], false),
      SuggestRunOnEnter: Str(Sug['runOnEnter'], 'never'),
      SuggestShowStatusBar: Bool(Sug['showStatusBar'], false),
      ScreenReaderMode: Bool(Json['screenReaderMode'], false),
      ReducedMotion: Bool(Json['reducedMotion'], false),
      AutoReplies: Rules,
    );
  }

  static String _OneOf(String Value, List<String> Allowed, String Fallback) =>
      Allowed.contains(Value) ? Value : Fallback;
}

/// 终端设置持久化与实时变更广播仓库（支持导出/导入/重置与旧版键迁移）。
class TerminalSettingsStore extends ChangeNotifier {
  TerminalSettingsStore({MobileStore? Store}) : _Store = Store ?? MobileStore();

  static const String StorageKey = 'terminalSettings';
  final MobileStore _Store;
  TerminalSettings _Current = const TerminalSettings();
  bool _Loaded = false;

  TerminalSettings get Current => _Current;
  bool get Loaded => _Loaded;

  Future<TerminalSettings> Load() async {
    try {
      final Raw = await _Store.Read(StorageKey);
      Map<String, dynamic>? Legacy;
      final PrefRaw = await _Store.Read('preferences');
      if (PrefRaw != null && PrefRaw.isNotEmpty) {
        final Decoded = jsonDecode(PrefRaw);
        if (Decoded is Map) Legacy = Decoded.cast<String, dynamic>();
      }
      if (Raw != null && Raw.isNotEmpty) {
        final Decoded = jsonDecode(Raw);
        if (Decoded is Map) {
          _Current = TerminalSettings.FromJson(
            Decoded.cast<String, dynamic>(),
            LegacyPreferences: Legacy,
          );
        }
      } else if (Legacy != null) {
        _Current = TerminalSettings.FromJson(
          const {},
          LegacyPreferences: Legacy,
        );
      }
    } catch (_) {
      // 损坏的设置文件不阻塞进入终端，回退默认值。
    }
    _Loaded = true;
    notifyListeners();
    return _Current;
  }

  Future<void> Update(TerminalSettings Next) async {
    _Current = Next;
    notifyListeners();
    try {
      await _Store.Write(StorageKey, jsonEncode(Next.ToJson()));
      await _Store.UpdateMap('preferences', (Fields) {
        Fields['terminalFont'] = Next.FontSize.round().clamp(10, 28);
        Fields['terminalDark'] =
            Next.ThemeVariant != TerminalThemeVariant.VscodeLight &&
            Next.ThemeVariant != TerminalThemeVariant.VscodeHighContrastLight &&
            Next.ThemeVariant != TerminalThemeVariant.PrimerLight;
      });
    } catch (_) {}
  }

  Future<void> Reset() => Update(const TerminalSettings());

  String ExportJson() =>
      const JsonEncoder.withIndent('  ').convert(_Current.ToJson());

  Future<void> ImportJson(String Raw) async {
    final Decoded = jsonDecode(Raw);
    if (Decoded is! Map) {
      throw const FormatException('终端设置 JSON 必须是对象');
    }
    await Update(TerminalSettings.FromJson(Decoded.cast<String, dynamic>()));
  }
}
