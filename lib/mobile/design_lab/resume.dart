part of 'main.dart';

extension _ResumeDesign on _HomeState {
  Widget _Resume(BoxConstraints Bounds, bool Wide) {
    // 离线时不再把失效的「进入桌面」留在最大的位置。
    if (_Online.isEmpty) return _Directory(Bounds);
    final Peer = _Chosen.Online ? _Chosen : _Online.first;
    final Others = _Peers.where((Item) => Item != Peer).toList();
    final Pad = Wide ? (Bounds.maxWidth * .046).clamp(36.0, 80.0) : 20.0;
    final Header = Row(
      children: [
        Expanded(child: _Brand(Ink: Colors.white)),
        _IconAction(
          PaperKiteSymbols.Search,
          '搜索设备',
          _Search,
          Fill: const Color(0x44ffffff),
          Ink: Colors.white,
        ),
        const SizedBox(width: 10),
        _IconAction(
          PaperKiteSymbols.Plus,
          '添加设备',
          _Add,
          Fill: const Color(0x44ffffff),
          Ink: Colors.white,
        ),
      ],
    );
    final Switcher = Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        _Section('切换设备'),
        _Rows(
          Others,
          Fill: Wide ? Colors.transparent : _Surface,
          Select: (Item) => Item.Online ? _Select(Item) : _Inspect(Item),
        ),
      ],
    );
    final Title = Column(
      crossAxisAlignment: CrossAxisAlignment.start,
      mainAxisSize: MainAxisSize.min,
      children: [
        Row(
          children: [
            const Icon(
              PaperKiteSymbols.Activity,
              color: Colors.white,
              size: 17,
            ),
            const SizedBox(width: 9),
            Expanded(
              child: _Text('上次连接  ·  ${Peer.Last}', 14, Ink: Colors.white),
            ),
          ],
        ),
        const SizedBox(height: 9),
        _Press(
          Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              Flexible(
                child: _Text(
                  Peer.Name,
                  Wide ? 46 : 34,
                  Ink: Colors.white,
                  Weight: FontWeight.w600,
                ),
              ),
              const SizedBox(width: 6),
              const Icon(
                PaperKiteSymbols.ChevronRight,
                size: 23,
                color: Colors.white,
              ),
            ],
          ),
          () => _Inspect(Peer),
          Hint: '设备详情',
        ),
        const SizedBox(height: 9),
        Row(
          children: [
            const DecoratedBox(
              decoration: BoxDecoration(
                shape: BoxShape.circle,
                color: Color(0xff67ffbd),
              ),
              child: SizedBox.square(dimension: 9),
            ),
            const SizedBox(width: 9),
            Expanded(
              child: _Text(
                '在线  ·  ${Peer.Route}  ·  ${Peer.System}',
                15,
                Ink: Colors.white,
              ),
            ),
          ],
        ),
        SizedBox(height: Wide ? 30 : 21),
        _Primary('进入桌面', () => _Launch(Peer), White: true, Arrow: true),
      ],
    );
    final Backdrop = Stack(
      fit: StackFit.expand,
      children: [
        AnimatedSwitcher(
          duration: _Motion,
          layoutBuilder: (Child, Previous) =>
              Stack(fit: StackFit.expand, children: [...Previous, ?Child]),
          child: DemoWallpaper(
            Peer.Wall,
            key: ValueKey(Peer.Name),
            Focus: Wide,
          ),
        ),
        DecoratedBox(
          decoration: BoxDecoration(
            gradient: LinearGradient(
              begin: Alignment.topCenter,
              end: Alignment.bottomCenter,
              colors: [
                const Color(0x65061328),
                const Color(0x00061328),
                _Dark ? const Color(0xb2071124) : const Color(0x75061124),
              ],
              stops: const [0, .34, 1],
            ),
          ),
        ),
        DecoratedBox(
          decoration: BoxDecoration(
            gradient: LinearGradient(
              colors: [
                const Color(0x990e1329),
                const Color(0x88111b33),
                Colors.transparent,
              ],
              stops: [0, Wide ? .32 : .39, Wide ? .62 : .81],
            ),
          ),
        ),
      ],
    );
    if (Wide) {
      return Stack(
        fit: StackFit.expand,
        children: [
          Backdrop,
          ListView(
            padding: EdgeInsets.fromLTRB(Pad, 28, Pad, 108),
            children: [
              Header,
              const SizedBox(height: 28),
              ConstrainedBox(
                constraints: BoxConstraints(
                  minHeight: (Bounds.maxHeight - 218).clamp(0, 960),
                ),
                child: Row(
                  children: [
                    Expanded(
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          Title,
                          const SizedBox(height: 38),
                          ConstrainedBox(
                            constraints: const BoxConstraints(maxWidth: 388),
                            child: _ToolsRow(Peer, OnArt: true),
                          ),
                        ],
                      ),
                    ),
                    const SizedBox(width: 20),
                    ClipRRect(
                      borderRadius: BorderRadius.circular(32),
                      child: BackdropFilter(
                        filter: ImageFilter.blur(sigmaX: 30, sigmaY: 30),
                        child: Container(
                          width: (Bounds.maxWidth * .31).clamp(306, 410),
                          padding: const EdgeInsets.fromLTRB(16, 24, 16, 14),
                          decoration: BoxDecoration(
                            color: _Surface.withValues(
                              alpha: _Dark ? .82 : .88,
                            ),
                            borderRadius: BorderRadius.circular(32),
                            border: Border.all(color: const Color(0x55ffffff)),
                          ),
                          child: Switcher,
                        ),
                      ),
                    ),
                  ],
                ),
              ),
            ],
          ),
        ],
      );
    }
    final HeroHeight =
        (Bounds.maxHeight * .41).clamp(336.0, 535.0) +
        (MediaQuery.textScalerOf(context).scale(110) - 110).clamp(0, 220);
    return ListView(
      padding: EdgeInsets.zero,
      children: [
        SizedBox(
          height: HeroHeight,
          child: Stack(
            fit: StackFit.expand,
            children: [
              Backdrop,
              Padding(
                padding: EdgeInsets.fromLTRB(Pad, 19, Pad, 58),
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  mainAxisAlignment: MainAxisAlignment.spaceBetween,
                  children: [Header, Title],
                ),
              ),
              Positioned(
                bottom: -1,
                left: 0,
                right: 0,
                child: Container(
                  height: 30,
                  decoration: BoxDecoration(
                    color: _Soft,
                    borderRadius: const BorderRadius.vertical(
                      top: Radius.circular(32),
                    ),
                  ),
                ),
              ),
            ],
          ),
        ),
        _Centered(
          Padding(
            padding: EdgeInsets.fromLTRB(Pad, 0, Pad, 108),
            child: Column(
              children: [_ToolsRow(Peer), const SizedBox(height: 24), Switcher],
            ),
          ),
        ),
      ],
    );
  }
}
