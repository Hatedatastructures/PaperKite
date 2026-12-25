import 'dart:ui' show Brightness;
import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_theme.dart';

void main() {
  test('All built-in themes meet WCAG AA (>=4.5) foreground/background contrast', () {
    for (final Theme in [
      TerminalThemeTokens.VscodeDark,
      TerminalThemeTokens.VscodeLight,
      TerminalThemeTokens.VscodeHighContrastDark,
      TerminalThemeTokens.VscodeHighContrastLight,
      TerminalThemeTokens.PrimerDark,
      TerminalThemeTokens.PrimerLight,
    ]) {
      final Ratio = TerminalThemeTokens.ContrastRatio(Theme.Fg, Theme.Canvas);
      expect(
        Ratio,
        greaterThanOrEqualTo(Theme.IsHighContrast ? 7.0 : 4.5),
        reason: '${Theme.Id} fg/canvas contrast $Ratio below target',
      );
      final ChromeRatio = TerminalThemeTokens.ContrastRatio(Theme.Fg, Theme.Surface);
      expect(
        ChromeRatio,
        greaterThanOrEqualTo(4.5),
        reason: '${Theme.Id} fg/surface contrast $ChromeRatio below 4.5',
      );
    }
  });

  test('VS Code Dark+ and Light+ match terminalColorRegistry.ts ANSI anchors', () {
    final Light = TerminalThemeTokens.VscodeLight.ToXtermJson();
    expect(Light['foreground'], '#333333');
    expect(Light['green'], '#107c10');
    expect(Light['blue'], '#0451a5');
    expect(Light['brightWhite'], '#a5a5a5');

    final Dark = TerminalThemeTokens.VscodeDark.ToXtermJson();
    expect(Dark['foreground'], '#cccccc');
    expect(Dark['green'], '#0dbc79');
    expect(Dark['blue'], '#2472c8');
    expect(Dark['brightGreen'], '#23d18b');
  });

  test('ThemeVariant.System follows Flutter HostBrightness', () {
    expect(
      TerminalThemeTokens.Resolve(
        TerminalThemeVariant.System,
        HostBrightness: Brightness.dark,
      ).Id,
      'vscode-dark',
    );
    expect(
      TerminalThemeTokens.Resolve(
        TerminalThemeVariant.System,
        HostBrightness: Brightness.light,
      ).Id,
      'vscode-light',
    );
  });
}
