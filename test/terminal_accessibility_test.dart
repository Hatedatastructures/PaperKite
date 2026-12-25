import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_settings.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_settings_page.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_theme.dart';

void main() {
  testWidgets('TerminalSettingsPage renders groups, filters by query, and toggles screenReaderMode', (Tester) async {
    final Handle = Tester.ensureSemantics();
    final Store = TerminalSettingsStore();
    await Tester.pumpWidget(
      MaterialApp(
        home: TerminalSettingsPage(Store: Store),
      ),
    );
    await Tester.pumpAndSettle();

    expect(find.text('终端设置'), findsOneWidget);
    expect(find.text('外观与主题'), findsOneWidget);

    await Tester.enterText(find.byType(TextField), '读屏');
    await Tester.pumpAndSettle();
    expect(find.text('屏幕阅读器模式（ARIA 文本树）'), findsOneWidget);

    await Tester.tap(find.text('屏幕阅读器模式（ARIA 文本树）'));
    await Tester.pumpAndSettle();
    expect(Store.Current.ScreenReaderMode, isTrue);
    expect(
      TerminalThemeTokens.ContrastRatio(
        TerminalThemeTokens.VscodeHighContrastDark.Fg,
        TerminalThemeTokens.VscodeHighContrastDark.Canvas,
      ),
      greaterThanOrEqualTo(7.0),
    );
    Handle.dispose();
  });
}
