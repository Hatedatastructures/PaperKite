part of 'main.dart';

extension _WorkbenchDesign on _HomeState {
  Widget _Workbench(BoxConstraints Bounds) {
    final Side = (Bounds.maxWidth * .265).clamp(260.0, 344.0);
    final Height = math.min(
      (Bounds.maxWidth - Side - 80) * .5625,
      (Bounds.maxHeight - 336).clamp(216.0, 630.0),
    );
    return ColoredBox(
      color: _Dark ? const Color(0xff15171b) : const Color(0xffedf1f6),
      child: Row(
        children: [
          SizedBox(
            width: Side,
            child: Padding(
              padding: const EdgeInsets.fromLTRB(16, 22, 16, 12),
              child: Column(
                children: [
                  Row(
                    children: [
                      Expanded(child: _Brand()),
                      _IconAction(
                        PaperKiteSymbols.Plus,
                        '添加设备',
                        _Add,
                        Ink: _Blue,
                      ),
                    ],
                  ),
                  const SizedBox(height: 22),
                  _SearchButton(Inline: true),
                  const SizedBox(height: 26),
                  Padding(
                    padding: const EdgeInsets.symmetric(horizontal: 10),
                    child: Row(
                      children: [
                        Expanded(
                          child: _Text('我的设备', 16, Weight: FontWeight.w600),
                        ),
                        _Text(
                          _Data == Scenario.Checking
                              ? '检测中'
                              : '${_Online.length} 在线',
                          13,
                          Ink: _Muted,
                        ),
                      ],
                    ),
                  ),
                  const SizedBox(height: 10),
                  Expanded(
                    child: ListView(
                      padding: EdgeInsets.zero,
                      children: [
                        for (final Peer in _Peers)
                          _DeviceRow(
                            Peer,
                            () => _Select(Peer),
                            Thumbnail: false,
                            Chosen: _Tab == 0 && _Chosen == Peer,
                          ),
                      ],
                    ),
                  ),
                  Divider(height: 22, color: _Stroke),
                  for (final (Index, IconValue) in const [
                    (1, PaperKiteSymbols.HandHeart),
                    (2, PaperKiteSymbols.User),
                  ])
                    _Press(
                      Padding(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 14,
                          vertical: 14,
                        ),
                        child: Row(
                          children: [
                            Icon(
                              IconValue,
                              size: 21,
                              color: _Tab == Index ? _Blue : _Ink,
                            ),
                            const SizedBox(width: 16),
                            Expanded(
                              child: _Text(
                                _Tabs[Index].Label,
                                16,
                                Ink: _Tab == Index ? _Blue : _Ink,
                                Weight: FontWeight.w500,
                              ),
                            ),
                            Icon(
                              PaperKiteSymbols.ChevronRight,
                              color: _Muted,
                              size: 15,
                            ),
                          ],
                        ),
                      ),
                      () => _ChangeTab(Index),
                    ),
                ],
              ),
            ),
          ),
          Expanded(
            child: Container(
              margin: const EdgeInsets.fromLTRB(0, 12, 12, 12),
              decoration: BoxDecoration(
                color: _Dark
                    ? const Color(0xff202228)
                    : const Color(0xfffafbfd),
                border: Border.all(color: _Stroke, width: .7),
                borderRadius: BorderRadius.circular(30),
              ),
              clipBehavior: Clip.antiAlias,
              child: AnimatedSwitcher(
                duration: _Motion,
                switchInCurve: Curves.easeOutCubic,
                child: switch (_Tab) {
                  1 => _Assistance(),
                  2 => _Profile(),
                  _ => ListView(
                    key: ValueKey(_Chosen.Name),
                    padding: const EdgeInsets.fromLTRB(28, 20, 28, 20),
                    children: [_DeviceDetails(_Chosen, Height)],
                  ),
                },
              ),
            ),
          ),
        ],
      ),
    );
  }

  // 竖屏平板把预览放在列表上方。手机优先让每个目标都可见。
  Widget _Directory(BoxConstraints Bounds) {
    final Tablet = Bounds.maxWidth >= 600 && Bounds.maxHeight >= 650;
    final Spotlight = Tablet
        ? (_Chosen.Online ? _Chosen : _Online.firstOrNull)
        : null;
    final Others = _Online.where((Item) => Item != Spotlight).toList();
    final Pad = Tablet ? 30.0 : 18.0;
    return _Centered(
      ListView(
        padding: EdgeInsets.fromLTRB(Pad, Tablet ? 30 : 22, Pad, 112),
        children: [
          Row(
            children: [
              Expanded(
                child: _Brand(Title: '我的设备', SizeValue: Tablet ? 30 : 26),
              ),
              _IconAction(
                PaperKiteSymbols.Plus,
                '添加设备',
                _Add,
                Ink: Colors.white,
                Fill: const Color(0xff0869db),
              ),
            ],
          ),
          const SizedBox(height: 20),
          _SearchButton(),
          const SizedBox(height: 26),
          if (Spotlight != null) ...[
            _Cover(
              Spotlight,
              (Bounds.maxHeight * .29).clamp(220, 370),
              WithTitle: true,
            ),
            const SizedBox(height: 12),
            _ToolsRow(Spotlight),
            const SizedBox(height: 24),
          ],
          if (Others.isNotEmpty) ...[
            _Section(
              Spotlight == null ? '在线' : '其他在线设备',
              Count: '${Others.length}',
            ),
            _Rows(Others, Direct: true),
            const SizedBox(height: 24),
          ],
          if (_Unavailable.isNotEmpty) ...[
            _Section(_UnavailableTitle, Count: '${_Unavailable.length}'),
            _Rows(_Unavailable),
          ],
        ],
      ),
      Width: 820,
    );
  }

  Widget _Cover(_Peer Peer, double Height, {bool WithTitle = false}) => _Press(
    ClipRRect(
      borderRadius: BorderRadius.circular(24),
      child: SizedBox(
        height: Height,
        child: Stack(
          fit: StackFit.expand,
          children: [
            DemoWallpaper(Peer.Wall),
            const DecoratedBox(
              decoration: BoxDecoration(
                gradient: LinearGradient(
                  begin: Alignment.topCenter,
                  end: Alignment.bottomCenter,
                  colors: [
                    Colors.transparent,
                    Color(0x05000000),
                    Color(0x9908111d),
                  ],
                  stops: [0, .52, 1],
                ),
              ),
            ),
            Positioned(
              left: 22,
              right: 22,
              bottom: 23,
              child: Row(
                mainAxisAlignment: MainAxisAlignment.center,
                children: [
                  if (WithTitle)
                    Expanded(
                      child: _Text(
                        Peer.Name,
                        23,
                        Ink: Colors.white,
                        Weight: FontWeight.w600,
                      ),
                    ),
                  _Text('进入桌面', 17, Ink: Colors.white, Weight: FontWeight.w600),
                  const SizedBox(width: 12),
                  const PaperKiteEnterArrow(SizeValue: Size(22, 15)),
                ],
              ),
            ),
          ],
        ),
      ),
    ),
    () => _Launch(Peer),
    KeyValue: ValueKey('cover-${Peer.Name}'),
    Radius: 24,
  );

  Widget _DeviceDetails(_Peer Peer, double Height, {bool InSheet = false}) {
    final Online = Peer.Online;
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(
              child: Row(
                children: [
                  Flexible(
                    child: _Text(
                      Peer.Name,
                      InSheet ? 24 : 29,
                      Weight: FontWeight.w600,
                      Lines: 2,
                    ),
                  ),
                  if (!InSheet) ...[
                    const SizedBox(width: 6),
                    _IconAction(
                      PaperKiteSymbols.Ellipsis,
                      '更多设备信息',
                      () => _Info(Peer),
                      Fill: Colors.transparent,
                    ),
                  ],
                ],
              ),
            ),
            const SizedBox(width: 8),
            _Status(Peer),
          ],
        ),
        const SizedBox(height: 18),
        if (Online) ...[
          _Cover(Peer, Height),
          const SizedBox(height: 14),
          _ToolsRow(Peer),
          const SizedBox(height: 16),
        ] else ...[
          _Card(
            Padding(
              padding: const EdgeInsets.symmetric(vertical: 36, horizontal: 18),
              child: Column(
                children: [
                  Icon(PaperKiteSymbols.Monitor, color: _Muted, size: 44),
                  const SizedBox(height: 14),
                  _Text(
                    Peer.Checking ? '正在检测连接状态' : '设备暂时离线',
                    18,
                    Weight: FontWeight.w600,
                  ),
                  const SizedBox(height: 6),
                  _Text(
                    Peer.Checking
                        ? '确认设备在线后，即可进入桌面。'
                        : '确认电脑已开机，并在纸鸢中开启「本机接收」。',
                    14,
                    Ink: _Muted,
                    Lines: null,
                    AlignValue: TextAlign.center,
                  ),
                ],
              ),
            ),
            Fill: _Soft,
          ),
          const SizedBox(height: 14),
        ],
        LayoutBuilder(
          builder: (Context, Bounds) {
            final Two =
                Bounds.maxWidth >= MediaQuery.textScalerOf(Context).scale(490);
            return Wrap(
              spacing: 12,
              runSpacing: 10,
              children: [
                for (final (IconValue, Title, Subtitle) in [
                  (
                    PaperKiteSymbols.Network,
                    !Online
                        ? '上次使用的地址'
                        : Peer.Local
                        ? '局域网直连'
                        : '异地连接',
                    Peer.Address,
                  ),
                  (
                    PaperKiteSymbols.Monitor,
                    '${Peer.System}  ·  已配对',
                    '${Online ? '上次连接' : '上次在线'}  ${Peer.Last}',
                  ),
                ])
                  SizedBox(
                    width: Two ? (Bounds.maxWidth - 12) / 2 : Bounds.maxWidth,
                    child: _Press(
                      _Card(
                        Padding(
                          padding: const EdgeInsets.symmetric(
                            horizontal: 18,
                            vertical: 16,
                          ),
                          child: Row(
                            children: [
                              Icon(IconValue, size: 22, color: _Blue),
                              const SizedBox(width: 13),
                              Expanded(
                                child: Column(
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  children: [
                                    _Text(Title, 15, Weight: FontWeight.w500),
                                    const SizedBox(height: 5),
                                    _Text(Subtitle, 13, Ink: _Muted, Lines: 2),
                                  ],
                                ),
                              ),
                              Icon(
                                PaperKiteSymbols.ChevronRight,
                                size: 16,
                                color: _Muted,
                              ),
                            ],
                          ),
                        ),
                        Fill: InSheet ? _Soft : _Surface,
                        Radius: 18,
                      ),
                      () => _Info(Peer),
                    ),
                  ),
              ],
            );
          },
        ),
      ],
    );
  }
}
