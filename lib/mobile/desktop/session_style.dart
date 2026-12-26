import 'package:material_ui/material_ui.dart';

/// ColorOS 17 凝光浮层色板，覆盖实时远控视频画面。
///
/// 双模式在叠加纯黑 / 纯白视频底图时均严格满足 WCAG >= 4.5 可读对比度。
/// 绝不将这些色彩施加于远控视频纹理本身。
class SessionStyle {
  const SessionStyle._(this.Dark);
  final bool Dark;

  static SessionStyle of(BuildContext Context) =>
      Theme.of(Context).brightness == Brightness.dark
      ? const SessionStyle._(true)
      : const SessionStyle._(false);

  Color get Ink => Dark ? const Color(0xFFFFFFFF) : const Color(0xFF14161A);
  Color get Muted => Dark ? const Color(0xFFB8C0CC) : const Color(0xFF595E66);
  Color get Disabled =>
      Dark ? const Color(0xFF7D8592) : const Color(0xFF8A9099);
  Color get Accent => Dark ? const Color(0xFF5C9DFF) : const Color(0xFF0068D6);
  Color get Toggle => Dark ? const Color(0xFF1A8CFF) : const Color(0xFF0080FF);
  Color get Inactive =>
      Dark ? const Color(0xFF4A4D55) : const Color(0xFFC2C6CC);
  Color get Selected =>
      Dark ? const Color(0xFF1A2D46) : const Color(0xFFE3F0FF);
  Color get Panel => Dark ? const Color(0xEB141518) : const Color(0xEEF0F1F2);
  Color get Surface => Dark ? const Color(0xF0222429) : const Color(0xF5FFFFFF);
  Color get Floating =>
      Dark ? const Color(0xEB1C1E22) : const Color(0xF2FAFAFA);
  Color get Rail => Dark ? const Color(0xEB121316) : const Color(0xEBE6E8EB);
  Color get Thumb => Dark ? const Color(0xFF343740) : const Color(0xFFFFFFFF);
  Color get Line => Dark ? const Color(0x26FFFFFF) : const Color(0x1F000000);
  Color get Danger => Dark ? const Color(0xFFFF6C61) : const Color(0xFFDB382C);
  Color get DangerSurface =>
      Dark ? const Color(0xFF3E2222) : const Color(0xFFFCE8E6);

  ThemeData PanelTheme(ThemeData Base) => Base.copyWith(
    splashFactory: InkRipple.splashFactory,
    switchTheme: SwitchThemeData(
      trackOutlineColor: const WidgetStatePropertyAll(Colors.transparent),
      thumbColor: WidgetStateProperty.resolveWith((States) {
        if (States.contains(WidgetState.disabled)) return Disabled;
        return Colors.white;
      }),
      trackColor: WidgetStateProperty.resolveWith((States) {
        final ColorValue = States.contains(WidgetState.selected)
            ? Toggle
            : Inactive;
        return States.contains(WidgetState.disabled)
            ? ColorValue.withValues(alpha: .45)
            : ColorValue;
      }),
    ),
    expansionTileTheme: ExpansionTileThemeData(
      iconColor: Accent,
      collapsedIconColor: Muted,
      shape: const Border(),
      collapsedShape: const Border(),
    ),
  );
}

/// A single accessible toggle with a full-row touch target. Disabled rows
/// preserve their explanation without advertising an action.
class SessionSwitchRow extends StatelessWidget {
  const SessionSwitchRow({
    super.key,
    required this.Title,
    required this.Glyph,
    required this.Value,
    required this.OnChanged,
    this.Note,
  });
  final String Title;
  final IconData Glyph;
  final String? Note;
  final bool Value;
  final ValueChanged<bool>? OnChanged;

  @override
  Widget build(BuildContext context) {
    final Style = SessionStyle.of(context);
    final Changed = OnChanged;
    return MergeSemantics(
      child: InkWell(
        onTap: Changed == null ? null : () => Changed(!Value),
        excludeFromSemantics: true,
        borderRadius: BorderRadius.circular(14),
        child: Padding(
          padding: const EdgeInsets.fromLTRB(14, 6, 10, 6),
          child: Row(
            children: [
              Icon(
                Glyph,
                size: 21,
                color: Changed == null
                    ? Style.Disabled
                    : Value
                    ? Style.Accent
                    : Style.Muted,
              ),
              const SizedBox(width: 12),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      Title,
                      style: TextStyle(
                        color: Changed == null ? Style.Muted : Style.Ink,
                        fontSize: 14.5,
                        fontWeight: FontWeight.w500,
                      ),
                    ),
                    if (Note != null)
                      Text(
                        Note!,
                        style: TextStyle(
                          color: Style.Muted,
                          fontSize: 12,
                          height: 1.35,
                        ),
                      ),
                  ],
                ),
              ),
              Switch(value: Value, onChanged: Changed),
            ],
          ),
        ),
      ),
    );
  }
}
