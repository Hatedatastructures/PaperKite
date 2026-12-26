part of 'main.dart';

extension _GalleryDesign on _HomeState {
  Widget _Gallery(BoxConstraints Bounds) {
    final Pad = Bounds.maxWidth >= 840
        ? 40.0
        : Bounds.maxWidth >= 600
        ? 28.0
        : 16.0;
    final Compact = Bounds.maxWidth < 600;
    final Online = _Online.where(
      (Item) => _Filter == '全部' || _Filter == Item.Route,
    ).toList();
    final Inactive = _Unavailable.where(
      (Item) => _Filter == '全部' || _Filter == Item.Route,
    ).toList();
    return DecoratedBox(
      decoration: BoxDecoration(
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: _Dark
              ? const [Color(0xff202839), Color(0xff101215), Color(0xff13181d)]
              : const [Color(0xffdcecff), Color(0xfff3f5fa), Color(0xffe3f3f2)],
          stops: const [0, .54, 1],
        ),
      ),
      child: _Centered(
        ListView(
          padding: EdgeInsets.fromLTRB(Pad, Compact ? 20 : 32, Pad, 110),
          children: [
            Row(
              children: [
                Expanded(
                  child: _Brand(Title: '我的设备', SizeValue: Compact ? 26 : 32),
                ),
                if (!Compact)
                  SizedBox(width: 250, child: _SearchButton())
                else
                  _SearchButton(Compact: true),
                const SizedBox(width: 10),
                _IconAction(PaperKiteSymbols.QrCode, '扫码配对', _Add),
              ],
            ),
            SizedBox(height: Compact ? 16 : 24),
            Row(
              children: [
                Expanded(
                  child: SingleChildScrollView(
                    scrollDirection: Axis.horizontal,
                    child: Row(
                      children: [
                        for (final Name in const ['全部', '局域网', '异地']) ...[
                          _Press(
                            AnimatedContainer(
                              duration: _Motion,
                              padding: const EdgeInsets.symmetric(
                                horizontal: 18,
                                vertical: 11,
                              ),
                              decoration: BoxDecoration(
                                color: Name == _Filter
                                    ? _Ink
                                    : _Surface.withValues(alpha: .67),
                                borderRadius: BorderRadius.circular(30),
                              ),
                              child: _Text(
                                Name,
                                14,
                                Weight: FontWeight.w500,
                                Ink: Name == _Filter ? _Surface : _Muted,
                              ),
                            ),
                            () => _ChangeFilter(Name),
                            Radius: 24,
                            KeyValue: ValueKey('filter-$Name'),
                          ),
                          const SizedBox(width: 8),
                        ],
                      ],
                    ),
                  ),
                ),
                if (!Compact && Online.isNotEmpty) ...[
                  _Dot(true),
                  const SizedBox(width: 8),
                  _Text('${Online.length} 台在线', 14, Ink: _Muted),
                ],
              ],
            ),
            SizedBox(height: Compact ? 16 : 24),
            LayoutBuilder(
              builder: (Context, Area) {
                final Gap = Compact ? 12.0 : 20.0;
                final Width = Area.maxWidth;
                final Triple =
                    Width >= 820 &&
                    MediaQuery.textScalerOf(Context).scale(1) <= 1.35;
                final Pair =
                    Width >= MediaQuery.textScalerOf(Context).scale(316);
                // 竖屏保留首张横幅，末行有两台就均分。只剩一台时压缩最大高度。
                final Lead = !Triple && Online.length.isOdd;
                final Count = Triple
                    ? Online.length
                    : Pair
                    ? 2
                    : 1;
                return Wrap(
                  spacing: Gap,
                  runSpacing: Gap,
                  children: [
                    for (final Peer in Online)
                      _GalleryTile(
                        Peer,
                        (Lead && Peer == Online.first)
                            ? Width
                            : (Width + Gap) / Count - Gap,
                        Bounds.maxHeight,
                        Compact,
                      ),
                  ],
                );
              },
            ),
            if (Inactive.isNotEmpty) ...[
              if (Online.isNotEmpty) SizedBox(height: Compact ? 22 : 30),
              _Section(_UnavailableTitle, Count: '${Inactive.length}'),
              LayoutBuilder(
                builder: (Context, Area) {
                  if (Area.maxWidth < 660) return _Rows(Inactive);
                  return Wrap(
                    spacing: 20,
                    runSpacing: 12,
                    children: [
                      for (final Peer in Inactive)
                        SizedBox(
                          width: (Area.maxWidth - 20) / 2,
                          child: _Rows([Peer]),
                        ),
                    ],
                  );
                },
              ),
            ],
          ],
        ),
        Width: 1500,
      ),
    );
  }

  Widget _GalleryTile(_Peer Peer, double Width, double Height, bool Compact) {
    final Small = Width < 232;
    final Radius = Small ? 20.0 : 26.0;
    final CoverHeight = (Width * (Compact ? (Small ? .6 : .48) : .62)).clamp(
      102.0,
      (Height * .33).clamp(176.0, 320.0),
    );
    return SizedBox(
      width: Width,
      child: ClipRRect(
        borderRadius: BorderRadius.circular(Radius),
        child: ColoredBox(
          color: _Surface,
          child: Column(
            children: [
              _Press(
                SizedBox(
                  height: CoverHeight,
                  child: Stack(
                    fit: StackFit.expand,
                    children: [
                      DemoWallpaper(Peer.Wall),
                      Positioned(
                        top: Small ? 10 : 15,
                        left: Small ? 10 : 15,
                        child: Container(
                          padding: const EdgeInsets.symmetric(
                            horizontal: 10,
                            vertical: 5,
                          ),
                          decoration: BoxDecoration(
                            color: const Color(0xa0192333),
                            borderRadius: BorderRadius.circular(24),
                          ),
                          child: Row(
                            mainAxisSize: MainAxisSize.min,
                            children: [
                              const DecoratedBox(
                                decoration: BoxDecoration(
                                  shape: BoxShape.circle,
                                  color: Color(0xff5df0b4),
                                ),
                                child: SizedBox.square(dimension: 7),
                              ),
                              const SizedBox(width: 6),
                              _Text(
                                Peer.Route,
                                Small ? 11 : 12,
                                Ink: Colors.white,
                                Weight: FontWeight.w500,
                              ),
                            ],
                          ),
                        ),
                      ),
                      Positioned(
                        bottom: Small ? 10 : 16,
                        right: Small ? 10 : 16,
                        child: Container(
                          width: Small ? 32 : 42,
                          height: Small ? 32 : 42,
                          decoration: const BoxDecoration(
                            color: Color(0xeeffffff),
                            shape: BoxShape.circle,
                          ),
                          child: const Center(
                            child: PaperKiteEnterArrow(
                              ColorValue: Color(0xff1a2431),
                            ),
                          ),
                        ),
                      ),
                    ],
                  ),
                ),
                () => _Launch(Peer),
                Hint: '进入${Peer.Name}桌面',
                KeyValue: ValueKey('cover-${Peer.Name}'),
              ),
              _Press(
                Padding(
                  padding: EdgeInsets.fromLTRB(
                    Small ? 13 : 18,
                    Small ? 12 : 17,
                    Small ? 10 : 18,
                    Small ? 12 : 17,
                  ),
                  child: Row(
                    children: [
                      if (!Small) ...[
                        _Platform(Peer, SizeValue: 24),
                        const SizedBox(width: 12),
                      ],
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            _Text(
                              Peer.Name,
                              Small ? 15 : 18,
                              Weight: FontWeight.w600,
                            ),
                            const SizedBox(height: 4),
                            _Text(Peer.System, Small ? 12 : 13, Ink: _Muted),
                          ],
                        ),
                      ),
                      Icon(
                        PaperKiteSymbols.Ellipsis,
                        color: _Muted,
                        size: Small ? 17 : 21,
                      ),
                    ],
                  ),
                ),
                () => _Inspect(Peer),
                Hint: '${Peer.Name}详情和工具',
                KeyValue: ValueKey('row-${Peer.Name}'),
              ),
            ],
          ),
        ),
      ),
    );
  }
}
