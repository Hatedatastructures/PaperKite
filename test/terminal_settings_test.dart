import 'dart:convert';
import 'dart:ui' show Brightness;
import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_settings.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_theme.dart';

void main() {
  test('TerminalSettings round-trip, clamps ranges, and tolerates unknown fields', () {
    const Default = TerminalSettings();
    final Json = Default.ToJson();
    Json['futureUnknownFlag'] = 'keep-calm';
    Json['fontSize'] = 999; // clamp -> 32
    Json['scrollback'] = 50; // clamp -> 100
    Json['cursorWidth'] = 99; // clamp -> 8
    Json['minimumContrastRatio'] = 0.2; // clamp -> 1.0
    Json['stickyScroll'] = {'enabled': false, 'maxLineCount': 99};

    final Parsed = TerminalSettings.FromJson(Json);
    expect(Parsed.FontSize, 32.0);
    expect(Parsed.Scrollback, 100);
    expect(Parsed.CursorWidth, 8);
    expect(Parsed.MinimumContrastRatio, 1.0);
    expect(Parsed.StickyScrollEnabled, isFalse);
    expect(Parsed.StickyScrollMaxLineCount, 10);
    expect(Parsed.Osc52ClipboardMode, 'prompt');
    expect(Parsed.UnicodeVersion, '11');

    final Again = TerminalSettings.FromJson(
      jsonDecode(jsonEncode(Default.ToJson())) as Map<String, dynamic>,
    );
    expect(Again.FontFamily, Default.FontFamily);
    expect(Again.FontSize, Default.FontSize);
    expect(Again.ThemeVariant, Default.ThemeVariant);
    expect(Again.ScreenReaderMode, isFalse);
  });

  test('Legacy preferences (terminalFont, terminalDark) migrate cleanly', () {
    final MigratedLight = TerminalSettings.FromJson(
      const {},
      LegacyPreferences: const {'terminalFont': 18, 'terminalDark': false},
    );
    expect(MigratedLight.FontSize, 18.0);
    expect(MigratedLight.ThemeVariant, TerminalThemeVariant.VscodeLight);

    final MigratedDark = TerminalSettings.FromJson(
      const {},
      LegacyPreferences: const {'terminalFont': 11, 'terminalDark': true},
    );
    expect(MigratedDark.FontSize, 11.0);
    expect(MigratedDark.ThemeVariant, TerminalThemeVariant.VscodeDark);
  });

  test('ToBridgeOptions enforces HC contrast >= 7.0 and respects reducedMotion', () {
    const Hc = TerminalSettings(
      ThemeVariant: TerminalThemeVariant.VscodeHighContrastLight,
      ReducedMotion: true,
      MinimumContrastRatio: 4.5,
    );
    final Bridge = Hc.ToBridgeOptions(Brightness.light);
    expect(Bridge['minimumContrastRatio'], 7.0);
    expect(Bridge['smoothScrollDuration'], 0);
    expect(Bridge['drawBoldTextInBrightColors'], isFalse);
    final SearchDeco = Bridge['searchDecorations'] as Map<String, String>;
    expect(RegExp(r'^#[0-9a-f]{6}$').hasMatch(SearchDeco['matchBackground']!), isTrue);
    expect(RegExp(r'^#[0-9a-f]{6}$').hasMatch(SearchDeco['activeMatchBackground']!), isTrue);
  });

  test('TerminalAutoReplyRule validates regex and drops invalid rules', () {
    final Valid = TerminalAutoReplyRule.FromJson({'matcher': r'^y/n$', 'reply': 'y\r'});
    expect(Valid, isNotNull);
    expect(TerminalAutoReplyRule.FromJson({'matcher': '[invalid', 'reply': 'x'}), isNull);
    expect(TerminalAutoReplyRule.FromJson({'matcher': '', 'reply': 'x'}), isNull);
    expect(MatchTerminalAutoReply([Valid!], 'Continue?\ny/n'), 'y\r');
    expect(MatchTerminalAutoReply([Valid], 'no match here'), isNull);
  });

  test('FollowAppFont aligns terminal font stack with main UI Cascadia Code and CJK fallbacks', () {
    const Default = TerminalSettings();
    expect(Default.FollowAppFont, isTrue);
    final Followed = TerminalSettings.BuildCssFontFamily(
      AppFontFamily: 'Cascadia Code',
      AppFontFallback: const ['OPPO Sans', 'PingFang SC'],
      FollowAppFont: true,
    );
    expect(Followed.startsWith("'Cascadia Code'"), isTrue);
    expect(Followed, contains("'OPPO Sans'"));
    expect(Followed, contains("'Microsoft YaHei UI'"));
    expect(Followed.endsWith('monospace'), isTrue);

    final Custom = TerminalSettings.BuildCssFontFamily(
      CustomFontFamily: "'JetBrains Mono',monospace",
      FollowAppFont: false,
    );
    expect(Custom.startsWith("'JetBrains Mono'"), isTrue);
    expect(Custom, contains("'Microsoft YaHei UI'"));
  });
}
