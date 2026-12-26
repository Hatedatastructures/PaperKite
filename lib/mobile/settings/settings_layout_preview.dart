part of 'settings_page.dart';

/// 与首页同方向的小幅布局示意，不展示实际设备信息。
class _LayoutPreview extends StatelessWidget {
  const _LayoutPreview({required this.Tablet});
  final bool Tablet;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Blue = ColorOsPalette.Accent(Dark);
    final Art = ClipRRect(
      borderRadius: BorderRadius.circular(5),
      child: Image.asset(
        'assets/mobile/windows_${Dark ? 'dark' : 'light'}.jpg',
        fit: BoxFit.cover,
        cacheWidth: 192,
        excludeFromSemantics: true,
      ),
    );
    return ExcludeSemantics(
      child: Container(
        width: 74,
        height: 50,
        padding: const EdgeInsets.all(4),
        decoration: BoxDecoration(
          borderRadius: BorderRadius.circular(10),
          color: Dark ? const Color(0xff293545) : const Color(0xffeaf1fc),
          border: Border.all(color: Blue.withValues(alpha: .25)),
        ),
        child: Row(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            if (Tablet) ...[
              Column(
                mainAxisAlignment: MainAxisAlignment.spaceEvenly,
                children: [
                  for (var I = 0; I < 4; ++I)
                    Container(
                      width: 16,
                      height: 5,
                      decoration: BoxDecoration(
                        borderRadius: BorderRadius.circular(3),
                        color: I == 0 ? Blue : Blue.withValues(alpha: .24),
                      ),
                    ),
                ],
              ),
              const SizedBox(width: 4),
              Expanded(child: Art),
            ] else
              Expanded(
                child: Stack(
                  fit: StackFit.expand,
                  children: [
                    Art,
                    Align(
                      alignment: const Alignment(0, .78),
                      child: Container(
                        width: 26,
                        height: 5,
                        decoration: BoxDecoration(
                          color: Colors.white,
                          borderRadius: BorderRadius.circular(5),
                        ),
                      ),
                    ),
                  ],
                ),
              ),
          ],
        ),
      ),
    );
  }
}
