part of 'device_detail_page.dart';

/// 桌面直连与二级工具菜单。菜单关闭后再打开选定的会话。
class _DeviceActionsPanel extends StatelessWidget {
  const _DeviceActionsPanel({
    required this.Surface,
    required this.Subtle,
    required this.Ink,
    required this.Accent,
    required this.OnOpenMode,
  });

  final Color Surface;
  final Color Subtle;
  final Color Ink;
  final Color Accent;
  final ValueChanged<String> OnOpenMode;

  Future<void> _ChooseTool(BuildContext Context) async {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Tools = [
      ('只看', '观看模式', PaperKiteSymbols.Eye, Accent),
      (
        '副屏',
        '无线副屏',
        PaperKiteSymbols.PictureInPicture2,
        ColorOsPalette.AccentViolet(Dark),
      ),
      (
        '文件',
        '文件',
        PaperKiteSymbols.FolderOpen,
        ColorOsPalette.AccentAmber(Dark),
      ),
      (
        '终端',
        '终端',
        PaperKiteSymbols.SquareTerminal,
        ColorOsPalette.AccentMint(Dark),
      ),
    ];
    final Mode = await showModalBottomSheet<String>(
      context: Context,
      useSafeArea: true,
      isScrollControlled: true,
      backgroundColor: Colors.transparent,
      builder: (Sheet) => SafeArea(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(14, 0, 14, 16),
          child: Material(
            color: ColorOsPalette.SurfaceElevated(Dark),
            shape: const ColorOsSquircleShape(RadiusValue: 30, Weight: 3.0),
            clipBehavior: Clip.antiAlias,
            child: Padding(
              padding: const EdgeInsets.fromLTRB(12, 14, 12, 14),
              child: ListView(
                shrinkWrap: true,
                children: [
                  for (var I = 0; I < Tools.length; ++I) ...[
                    if (I > 0)
                      Divider(
                        height: 0.5,
                        thickness: 0.5,
                        indent: 48,
                        endIndent: 12,
                        color: ColorOsPalette.Hairline(Dark),
                      ),
                    ColorOsSettingRow(
                      Symbol: Tools[I].$3,
                      Tone: Tools[I].$4,
                      Title: Tools[I].$2,
                      OnTap: () => Navigator.pop(Sheet, Tools[I].$1),
                    ),
                  ],
                ],
              ),
            ),
          ),
        ),
      ),
    );
    if (Context.mounted && Mode != null) {
      HapticCue.Confirm();
      OnOpenMode(Mode);
    }
  }

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Muted = ColorOsPalette.Muted(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Amber = ColorOsPalette.AccentAmber(Dark);
    final Violet = ColorOsPalette.AccentViolet(Dark);

    Widget OrbAction({
      required IconData Symbol,
      required String Label,
      required Color Tone,
      required VoidCallback OnTap,
      bool Highlighted = false,
    }) => Expanded(
      child: SpringPressable(
        OnTap: OnTap,
        PressedScale: 0.90,
        BorderRadiusValue: 20,
        Child: Column(
          mainAxisSize: MainAxisSize.min,
          children: [
            Highlighted
                ? Container(
                    width: 50,
                    height: 50,
                    decoration: BoxDecoration(
                      shape: BoxShape.circle,
                      color: ColorOsPalette.AccentSubtle(Dark),
                      border: Border.all(
                        color: Accent.withValues(alpha: Dark ? 0.50 : 0.34),
                        width: 0.9,
                      ),
                      boxShadow: [
                        BoxShadow(
                          color: Accent.withValues(alpha: Dark ? 0.28 : 0.18),
                          blurRadius: 12,
                          offset: const Offset(0, 4),
                        ),
                      ],
                    ),
                    child: Center(
                      child: Icon(Symbol, size: 22, color: Accent),
                    ),
                  )
                : LuminousSurface(
                    MaterialKind: LuminousMaterial.TopBarButton,
                    Width: 50,
                    Height: 50,
                    RadiusValue: 999,
                    Weight: 2.0,
                    EnableBlur: false,
                    Child: Center(
                      child: Icon(Symbol, size: 21, color: Tone),
                    ),
                  ),
            const SizedBox(height: 6),
            Text(
              Label,
              maxLines: 1,
              overflow: TextOverflow.ellipsis,
              style: TextStyle(
                fontSize: 12,
                fontWeight: Highlighted ? FontWeight.w600 : FontWeight.w500,
                color: Highlighted ? ColorOsPalette.AccentText(Dark) : Muted,
              ),
            ),
          ],
        ),
      ),
    );

    // 直接参考 ColorOS 17 `OPPO Enco Free4` 四圆快捷控制球（`07_blur_more_2.jpg`）。
    // 「终端」按既有产品契约收口于「工具」浮层内，不在主详情首屏直接暴露。
    return Row(
      children: [
        OrbAction(
          Symbol: PaperKiteSymbols.Monitor,
          Label: '远程桌面',
          Tone: Accent,
          Highlighted: true,
          OnTap: () {
            HapticCue.Confirm();
            OnOpenMode('桌面');
          },
        ),
        OrbAction(
          Symbol: PaperKiteSymbols.Eye,
          Label: '观看',
          Tone: Mint,
          OnTap: () {
            HapticCue.Confirm();
            OnOpenMode('只看');
          },
        ),
        OrbAction(
          Symbol: PaperKiteSymbols.PictureInPicture2,
          Label: '副屏',
          Tone: Amber,
          OnTap: () {
            HapticCue.Confirm();
            OnOpenMode('副屏');
          },
        ),
        OrbAction(
          Symbol: PaperKiteSymbols.LayoutGrid,
          Label: '工具',
          Tone: Violet,
          OnTap: () => _ChooseTool(Context),
        ),
      ],
    );
  }
}

/// 低频维护操作（局域网唤醒、备注与 MAC、移除设备）收口至顶部「更多」菜单。
Future<void> _ShowDeviceMoreSheet({
  required BuildContext Context,
  required DeviceLabels Labels,
  required Future<void> Function() OnWake,
  required Future<void> Function() OnEdit,
  required Future<void> Function() OnRemove,
}) async {
  final Dark = Theme.of(Context).brightness == Brightness.dark;
  final Ink = ColorOsPalette.Ink(Dark);
  final Red = ColorOsPalette.AccentRed(Dark);
  final Accent = ColorOsPalette.Accent(Dark);

  await showModalBottomSheet<void>(
    context: Context,
    backgroundColor: Colors.transparent,
    builder: (Sheet) => SafeArea(
      child: Padding(
        padding: const EdgeInsets.fromLTRB(14, 0, 14, 16),
        child: Material(
          color: ColorOsPalette.SurfaceElevated(Dark),
          shape: const ColorOsSquircleShape(RadiusValue: 30, Weight: 3.0),
          clipBehavior: Clip.antiAlias,
          child: Padding(
            padding: const EdgeInsets.fromLTRB(14, 18, 14, 14),
            child: Column(
              mainAxisSize: MainAxisSize.min,
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                Padding(
                  padding: const EdgeInsets.fromLTRB(8, 0, 8, 10),
                  child: Text(
                    '更多操作',
                    style: TextStyle(
                      fontSize: 18,
                      fontWeight: FontWeight.w600,
                      color: Ink,
                    ),
                  ),
                ),
                ColorOsSettingRow(
                  Symbol: PaperKiteSymbols.Power,
                  Tone: Accent,
                  Title: '局域网唤醒 (WoL)',
                  Subtitle: Labels.MacAddress.isEmpty
                      ? '需先在备注中登记 MAC 地址'
                      : Labels.MacAddress,
                  OnTap: () {
                    Navigator.pop(Sheet);
                    OnWake();
                  },
                ),
                Divider(
                  height: 0.5,
                  thickness: 0.5,
                  indent: 48,
                  endIndent: 12,
                  color: ColorOsPalette.Hairline(Dark),
                ),
                ColorOsSettingRow(
                  Symbol: PaperKiteSymbols.Pencil,
                  Tone: Ink,
                  Title: '编辑备注与 MAC',
                  OnTap: () {
                    Navigator.pop(Sheet);
                    OnEdit();
                  },
                ),
                Divider(
                  height: 0.5,
                  thickness: 0.5,
                  indent: 48,
                  endIndent: 12,
                  color: ColorOsPalette.Hairline(Dark),
                ),
                ColorOsSettingRow(
                  Symbol: PaperKiteSymbols.X,
                  Tone: Red,
                  Title: '移除此设备',
                  OnTap: () {
                    Navigator.pop(Sheet);
                    OnRemove();
                  },
                ),
              ],
            ),
          ),
        ),
      ),
    ),
  );
}
