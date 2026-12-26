part of 'main.dart';

const _Tools = [
  (PaperKiteSymbols.FolderOpen, '文件', 0xffb5660c),
  (PaperKiteSymbols.SquareTerminal, '终端', 0xff008564),
  (PaperKiteSymbols.PictureInPicture2, '无线副屏', 0xff6b54d4),
  (PaperKiteSymbols.Eye, '仅观看', 0xff096ed8),
];

extension _Pieces on _HomeState {
  Widget _Text(
    String Label,
    double SizeValue, {
    Color? Ink,
    FontWeight Weight = FontWeight.w400,
    int? Lines = 1,
    String? Family,
    TextAlign? AlignValue,
  }) => Text(
    Label,
    maxLines: Lines,
    overflow: Lines == null ? null : TextOverflow.ellipsis,
    textAlign: AlignValue,
    style: TextStyle(
      color: Ink ?? _Ink,
      fontSize: SizeValue,
      fontWeight: Weight,
      height: Lines == 1 ? 1.3 : 1.55,
      letterSpacing: SizeValue > 23 ? -.65 : 0,
      fontFamily: Family,
    ),
  );

  Widget _Press(
    Widget Child,
    VoidCallback OnTap, {
    String? Hint,
    double Radius = 18,
    Key? KeyValue,
  }) {
    final Button = TactilePressFrame(
      key: KeyValue,
      BorderRadiusValue: Radius,
      Child: Material(
        type: MaterialType.transparency,
        child: InkWell(
          borderRadius: BorderRadius.circular(Radius),
          onTap: OnTap,
          child: Child,
        ),
      ),
    );
    return Hint == null ? Button : Tooltip(message: Hint, child: Button);
  }

  Widget _IconAction(
    IconData Symbol,
    String Hint,
    VoidCallback OnTap, {
    Color? Fill,
    Color? Ink,
  }) => _Press(
    Container(
      width: 46,
      height: 46,
      decoration: BoxDecoration(
        shape: BoxShape.circle,
        color: Fill ?? _Surface,
      ),
      child: Icon(Symbol, size: 21, color: Ink ?? _Ink),
    ),
    OnTap,
    Hint: Hint,
    Radius: 23,
  );

  Widget _Brand({
    String Title = 'PaperKite',
    Color? Ink,
    double SizeValue = 19,
  }) => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      _Press(
        const SizedBox.square(
          dimension: 44,
          child: Center(child: PaperKiteBrandMark(SizeValue: 32)),
        ),
        _ToggleControls,
        Hint: '显示或隐藏设计预览栏',
      ),
      const SizedBox(width: 5),
      Flexible(
        child: _Text(
          Title,
          SizeValue,
          Ink: Ink,
          Weight: FontWeight.w600,
          Family: Title == 'PaperKite' ? 'Cascadia Code' : null,
        ),
      ),
    ],
  );

  Widget _Platform(_Peer Peer, {double SizeValue = 22}) => OsSvgIcon(
    Data: Peer.System == 'Ubuntu' ? OsBrandIcons.Ubuntu : OsBrandIcons.Windows,
    SizeValue: SizeValue,
    ColorValue: !Peer.Online ? _Muted : _Blue,
  );

  Widget _Dot(bool Online, {double Diameter = 8}) => Container(
    width: Diameter,
    height: Diameter,
    decoration: BoxDecoration(
      shape: BoxShape.circle,
      color: Online
          ? (_Dark ? const Color(0xff48dfaa) : const Color(0xff06a675))
          : const Color(0xff939ca8),
    ),
  );

  Widget _Status(_Peer Peer) => Row(
    mainAxisSize: MainAxisSize.min,
    children: [
      _Dot(Peer.Online),
      const SizedBox(width: 7),
      _Text(
        Peer.Status,
        14,
        Weight: FontWeight.w500,
        Ink: Peer.Online ? _Green : _Muted,
      ),
    ],
  );

  Widget _Primary(
    String Label,
    VoidCallback OnTap, {
    bool Arrow = false,
    bool White = false,
  }) {
    final Ink = White ? const Color(0xff162238) : Colors.white;
    return _Press(
      Container(
        constraints: const BoxConstraints(minHeight: 50),
        decoration: BoxDecoration(
          color: White ? Colors.white : const Color(0xff0667d8),
          borderRadius: BorderRadius.circular(50),
        ),
        padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 13),
        child: Row(
          mainAxisAlignment: MainAxisAlignment.center,
          mainAxisSize: MainAxisSize.min,
          children: [
            Flexible(
              child: _Text(Label, 16, Ink: Ink, Weight: FontWeight.w600),
            ),
            if (Arrow) ...[
              const SizedBox(width: 12),
              PaperKiteEnterArrow(ColorValue: Ink),
            ],
          ],
        ),
      ),
      OnTap,
      Radius: 32,
    );
  }

  Widget _Section(String Label, {String? Count}) => Padding(
    padding: const EdgeInsets.fromLTRB(4, 0, 4, 12),
    child: Row(
      children: [
        Flexible(child: _Text(Label, 17, Weight: FontWeight.w600)),
        if (Count != null) ...[
          const SizedBox(width: 9),
          _Text(Count, 14, Ink: _Muted),
        ],
      ],
    ),
  );

  Widget _ToolsRow(_Peer Peer, {bool OnArt = false}) => LayoutBuilder(
    builder: (Context, Bounds) {
      final Small = Bounds.maxWidth < 390;
      final Columns =
          MediaQuery.textScalerOf(Context).scale(13) * 4.25 >
              Bounds.maxWidth / 4
          ? 2
          : 4;
      return Wrap(
        runSpacing: 8,
        children: [
          for (final Tool in _Tools)
            SizedBox(
              width: Bounds.maxWidth / Columns,
              child: _Press(
                Padding(
                  padding: const EdgeInsets.symmetric(vertical: 6),
                  child: Column(
                    children: [
                      Container(
                        width: Small ? 42 : 50,
                        height: Small ? 42 : 50,
                        decoration: BoxDecoration(
                          shape: BoxShape.circle,
                          color: OnArt
                              ? const Color(0x33ffffff)
                              : Color(
                                  Tool.$3,
                                ).withValues(alpha: _Dark ? .23 : .10),
                        ),
                        child: Icon(
                          Tool.$1,
                          size: Small ? 21 : 24,
                          color: OnArt
                              ? Colors.white
                              : Color.lerp(
                                  Color(Tool.$3),
                                  Colors.white,
                                  _Dark ? .45 : 0,
                                ),
                        ),
                      ),
                      const SizedBox(height: 8),
                      _Text(
                        Tool.$2,
                        Small ? 13 : 14,
                        Ink: OnArt ? Colors.white : _Ink,
                        Weight: FontWeight.w500,
                      ),
                    ],
                  ),
                ),
                () => _Launch(Peer, Tool.$2),
              ),
            ),
        ],
      );
    },
  );

  Widget _Thumbnail(_Peer Peer, {double Width = 68}) => ClipRRect(
    borderRadius: BorderRadius.circular(11),
    child: SizedBox(
      width: Width,
      height: Width * .68,
      child: Peer.Online
          ? DemoWallpaper(Peer.Wall)
          : ColoredBox(
              color: _Soft,
              child: Center(child: _Platform(Peer)),
            ),
    ),
  );

  Widget _DeviceRow(
    _Peer Peer,
    VoidCallback OnTap, {
    bool Thumbnail = true,
    bool Direct = false,
    bool Chosen = false,
  }) {
    return Row(
      children: [
        Expanded(
          child: _Press(
            AnimatedContainer(
              duration: _Motion,
              curve: Curves.easeOutCubic,
              decoration: BoxDecoration(
                color: Chosen
                    ? (_Dark ? const Color(0xff2a3342) : _Surface)
                    : Colors.transparent,
                borderRadius: BorderRadius.circular(18),
              ),
              padding: const EdgeInsets.symmetric(vertical: 13),
              child: Row(
                children: [
                  AnimatedContainer(
                    duration: _Motion,
                    width: 4,
                    height: Chosen ? 26 : 0,
                    decoration: BoxDecoration(
                      color: _Blue,
                      borderRadius: BorderRadius.circular(8),
                    ),
                  ),
                  const SizedBox(width: 10),
                  if (Thumbnail)
                    _Thumbnail(Peer, Width: 62)
                  else ...[
                    _Dot(Peer.Online),
                    const SizedBox(width: 12),
                    _Platform(Peer, SizeValue: 24),
                  ],
                  const SizedBox(width: 13),
                  Expanded(
                    child: Column(
                      crossAxisAlignment: CrossAxisAlignment.start,
                      children: [
                        _Text(
                          Peer.Name,
                          16,
                          Weight: Chosen ? FontWeight.w600 : FontWeight.w500,
                        ),
                        const SizedBox(height: 4),
                        Row(
                          children: [
                            if (Thumbnail && Peer.Online) ...[
                              _Dot(true, Diameter: 7),
                              const SizedBox(width: 6),
                            ],
                            Expanded(
                              child: _Text(Peer.Summary, 12.5, Ink: _Muted),
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                  if (!Thumbnail && Peer.Online && !Peer.Local)
                    Icon(PaperKiteSymbols.Globe, size: 16, color: _Muted),
                  if (Thumbnail && (!Peer.Online || !Direct))
                    Icon(
                      PaperKiteSymbols.ChevronRight,
                      size: 18,
                      color: _Muted,
                    ),
                  const SizedBox(width: 12),
                ],
              ),
            ),
            OnTap,
            KeyValue: ValueKey('row-${Peer.Name}'),
          ),
        ),
        if (Direct && Peer.Online) ...[
          _IconAction(
            PaperKiteSymbols.ArrowRight,
            '进入${Peer.Name}桌面',
            () => _Launch(Peer),
            Fill: _Blue.withValues(alpha: .09),
            Ink: _Blue,
          ),
          const SizedBox(width: 12),
        ],
      ],
    );
  }

  Widget _Rows(
    List<_Peer> Items, {
    bool Direct = false,
    ValueChanged<_Peer>? Select,
    Color? Fill,
  }) => Container(
    decoration: BoxDecoration(
      color: Fill ?? _Surface,
      borderRadius: BorderRadius.circular(24),
    ),
    padding: const EdgeInsets.symmetric(vertical: 4),
    child: Column(
      children: [
        for (final Item in Items) ...[
          if (Item != Items.first)
            Divider(height: 1, indent: 89, endIndent: 16, color: _Stroke),
          _DeviceRow(Item, () => (Select ?? _Inspect)(Item), Direct: Direct),
        ],
      ],
    ),
  );

  Widget _SearchButton({bool Compact = false, bool Inline = false}) => Compact
      ? _IconAction(PaperKiteSymbols.Search, '搜索设备', _Search)
      : _Press(
          Container(
            height: 46,
            padding: const EdgeInsets.symmetric(horizontal: 16),
            decoration: BoxDecoration(
              color: _Surface.withValues(alpha: .84),
              borderRadius: BorderRadius.circular(30),
            ),
            child: Row(
              children: [
                Icon(PaperKiteSymbols.Search, size: 18, color: _Muted),
                const SizedBox(width: 10),
                Expanded(child: _Text('搜索设备或地址', 14, Ink: _Muted)),
              ],
            ),
          ),
          () => _Search(Inline: Inline),
          Radius: 24,
          Hint: '搜索设备',
        );

  Widget _Card(
    Widget Child, {
    double Radius = 24,
    Color? Fill,
    EdgeInsetsGeometry? PaddingValue,
  }) => Container(
    padding: PaddingValue,
    decoration: BoxDecoration(
      color: Fill ?? _Surface,
      borderRadius: BorderRadius.circular(Radius),
    ),
    child: Child,
  );

  Widget _Centered(Widget Child, {double Width = 720}) => Align(
    alignment: Alignment.topCenter,
    child: ConstrainedBox(
      constraints: BoxConstraints(maxWidth: Width),
      child: Child,
    ),
  );
}
