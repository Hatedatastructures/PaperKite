part of 'mobile_home.dart';

/// 平板模式只改变设备目录和当前目标的排布。窄窗沿用同一选择和发现监听。
extension _HomeWorkbench on _MobileHomeState {
  Widget _Workbench(
    BuildContext Context,
    Widget Function(Widget) Tabs, {
    required double? Side,
    required bool Tablet,
  }) {
    final Peers = _Query.isEmpty ? _Devices : _SearchMatches();
    final Online = <PairedDevice>[];
    final Others = <PairedDevice>[];
    for (final Peer in Peers) {
      (_Directory.Status[Peer.Fingerprint] == '在线' ? Online : Others).add(Peer);
    }
    final Active = _ResumeTarget(Online);
    if (Side == null) {
      return Tabs(
        _WorkbenchDirectory(Context, Active, Online, Others, Tablet: Tablet),
      );
    }

    // 允许明确选中离线设备来查看状态、唤醒或管理，轮询不会把该面板改成另一台。
    final Selected =
        Peers.where((Peer) => Peer.Fingerprint == _SelectedPeer).firstOrNull ??
        Active ??
        Peers.where((Peer) => Peer.Fingerprint == _Recent.Peer).firstOrNull ??
        Peers.firstOrNull;
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    return ColoredBox(
      key: const ValueKey('workbench-split'),
      color: Dark ? const Color(0xff15171b) : const Color(0xffedf1f6),
      child: SafeArea(
        child: Row(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            SizedBox(
              width: Side,
              // 个人菜单占用原来的侧栏，后台保留发现监听和设备列表滚动位置。
              child: PaneTransition(
                Selection: _TabIndex == 2,
                Travel: const Offset(-12, 0),
                Child: IndexedStack(
                  index: _TabIndex == 2 ? 1 : 0,
                  sizing: StackFit.expand,
                  children: [
                    TickerMode(
                      enabled: _TabIndex != 2,
                      child: _WorkbenchSidebar(
                        Context,
                        Peers,
                        Selected,
                        Online.length,
                      ),
                    ),
                    if (_TabIndex == 2)
                      _ProfileMenu(Context, Split: true, Workbench: true),
                  ],
                ),
              ),
            ),
            Expanded(
              child: Container(
                margin: const EdgeInsets.fromLTRB(0, 12, 12, 12),
                clipBehavior: Clip.antiAlias,
                decoration: BoxDecoration(
                  color: Dark
                      ? const Color(0xff202228)
                      : const Color(0xfffafbfd),
                  border: Border.all(
                    color: ColorOsPalette.Hairline(Dark),
                    width: .7,
                  ),
                  borderRadius: BorderRadius.circular(30),
                ),
                child: Tabs(
                  PaneTransition(
                    key: const ValueKey('workbench-panel-motion'),
                    Selection: Selected?.Fingerprint,
                    Child: _WorkbenchPanel(Context, Selected),
                  ),
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }

  void _PickWorkbenchDevice(PairedDevice Peer) {
    if (!_Devices.any((D) => D.Fingerprint == Peer.Fingerprint)) return;
    HapticCue.Detent();
    _SearchFocus.unfocus();
    _SelectTab(0);
    _SetState(() {
      _SelectedPeer = Peer.Fingerprint;
      _Issue = null;
    });
  }

  Widget _WorkbenchHeader(
    BuildContext Context, {
    required bool Sidebar,
    bool Large = false,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Blue = ColorOsPalette.Accent(Dark);
    return Row(
      children: [
        Expanded(
          child: Row(
            children: [
              const PaperKiteBrandMark(SizeValue: 32),
              const SizedBox(width: 10),
              Flexible(
                child: FittedBox(
                  fit: BoxFit.scaleDown,
                  child: Text(
                    Sidebar ? 'PaperKite' : '我的设备',
                    style: TextStyle(
                      color: Ink,
                      fontFamily: Sidebar ? 'Cascadia Code' : null,
                      fontSize: Sidebar
                          ? 19
                          : Large
                          ? 30
                          : 26,
                      fontWeight: FontWeight.w600,
                    ),
                  ),
                ),
              ),
            ],
          ),
        ),
        const SizedBox(width: 8),
        TactilePressFrame(
          BorderRadiusValue: 24,
          Child: IconButton(
            tooltip: '添加设备',
            style: IconButton.styleFrom(
              foregroundColor: Sidebar ? Blue : Colors.white,
              backgroundColor: Sidebar
                  ? ColorOsPalette.Surface(Dark)
                  : const Color(0xff0869db),
              minimumSize: const Size.square(46),
            ),
            icon: const Icon(PaperKiteSymbols.Plus, size: 22),
            onPressed: _Busy || _Identity == null ? null : _Add,
          ),
        ),
      ],
    );
  }

  Widget _WorkbenchSidebar(
    BuildContext Context,
    List<PairedDevice> Peers,
    PairedDevice? Target,
    int Online,
  ) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Blue = ColorOsPalette.Accent(Dark);
    final Checking =
        Peers.isNotEmpty &&
        Peers.every((D) => _Directory.Status[D.Fingerprint] == null);
    final Footer = Column(
      mainAxisSize: MainAxisSize.min,
      children: [
        Divider(height: 22, color: ColorOsPalette.Hairline(Dark)),
        for (final (Index, IconValue) in const [
          (1, PaperKiteSymbols.HandHeart),
          (2, PaperKiteSymbols.User),
        ])
          Semantics(
            selected: _TabIndex == Index,
            button: true,
            child: SpringPressable(
              key: ValueKey('workbench-nav-$Index'),
              OnTap: () => _SelectTab(Index),
              Child: Padding(
                padding: const EdgeInsets.symmetric(
                  horizontal: 14,
                  vertical: 13,
                ),
                child: Row(
                  children: [
                    Icon(
                      IconValue,
                      size: 21,
                      color: _TabIndex == Index ? Blue : Ink,
                    ),
                    const SizedBox(width: 16),
                    Expanded(
                      child: Text(
                        _MobileHomeState._NavItems[Index].Label,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          color: _TabIndex == Index ? Blue : Ink,
                          fontSize: 16,
                          fontWeight: FontWeight.w500,
                        ),
                      ),
                    ),
                    Icon(PaperKiteSymbols.ChevronRight, color: Muted, size: 16),
                  ],
                ),
              ),
            ),
          ),
      ],
    );
    return Padding(
      padding: const EdgeInsets.fromLTRB(16, 0, 16, 12),
      child: LayoutBuilder(
        builder: (Context, Bounds) {
          // 软键盘弹出或横向分屏时让导航一起滚动，搜索框始终可达。
          final Short =
              Bounds.maxHeight < 410 ||
              MediaQuery.viewInsetsOf(Context).bottom > 0;
          return Column(
            children: [
              if (!Short) ...[
                const SizedBox(height: 22),
                _WorkbenchHeader(Context, Sidebar: true),
                const SizedBox(height: 22),
              ] else
                const SizedBox(height: 8),
              _DeviceSearch(Context),
              Expanded(
                child: RefreshIndicator(
                  onRefresh: _Refresh,
                  child: CustomScrollView(
                    primary: false,
                    key: PageStorageKey(
                      _Query.isEmpty
                          ? 'workbench-devices'
                          : 'workbench-matches',
                    ),
                    physics: const AlwaysScrollableScrollPhysics(),
                    slivers: [
                      SliverToBoxAdapter(
                        child: Padding(
                          padding: EdgeInsets.fromLTRB(
                            10,
                            Short ? 10 : 19,
                            10,
                            4,
                          ),
                          child: InkWell(
                            onTap: () => _SelectTab(0),
                            borderRadius: BorderRadius.circular(14),
                            child: ConstrainedBox(
                              constraints: const BoxConstraints(minHeight: 38),
                              child: Row(
                                children: [
                                  Expanded(
                                    child: Text(
                                      '我的设备',
                                      maxLines: 1,
                                      overflow: TextOverflow.ellipsis,
                                      style: TextStyle(
                                        fontSize: 16,
                                        color: Ink,
                                        fontWeight: FontWeight.w600,
                                      ),
                                    ),
                                  ),
                                  Text(
                                    Checking ? '检测中' : '$Online 在线',
                                    style: TextStyle(
                                      fontSize: 13,
                                      color: Muted,
                                    ),
                                  ),
                                ],
                              ),
                            ),
                          ),
                        ),
                      ),
                      if (Peers.isEmpty)
                        SliverToBoxAdapter(
                          child: Padding(
                            padding: const EdgeInsets.all(14),
                            child: Text(
                              _Query.isEmpty ? '尚未添加电脑' : '没有匹配的设备',
                              style: TextStyle(color: Muted),
                            ),
                          ),
                        ),
                      SliverList.builder(
                        itemCount: Peers.length,
                        itemBuilder: (Context, Index) {
                          final Peer = Peers[Index];
                          return _WorkbenchRow(
                            Context,
                            Peer,
                            _TabIndex == 0 && Target == Peer,
                          );
                        },
                      ),
                      SliverToBoxAdapter(
                        child: Offstage(
                          offstage: _Query.isNotEmpty,
                          child: _Nearby(Grid: false),
                        ),
                      ),
                      if (Short) SliverToBoxAdapter(child: Footer),
                    ],
                  ),
                ),
              ),
              if (!Short) Footer,
            ],
          );
        },
      ),
    );
  }

  Widget _WorkbenchRow(BuildContext Context, PairedDevice Peer, bool Selected) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Blue = ColorOsPalette.Accent(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Status = _Directory.DisplayStatus(Peer.Fingerprint);
    final Online = Status == '在线';
    final Motion = MediaQuery.disableAnimationsOf(Context)
        ? Duration.zero
        : const Duration(milliseconds: 200);
    return Semantics(
      key: ValueKey('workbench-peer-${Peer.Fingerprint}'),
      button: true,
      selected: Selected,
      label: Status,
      child: SpringPressable(
        OnTap: () => _PickWorkbenchDevice(Peer),
        BorderRadiusValue: 18,
        Child: AnimatedContainer(
          duration: Motion,
          curve: Curves.easeOutCubic,
          padding: const EdgeInsets.symmetric(vertical: 13),
          decoration: BoxDecoration(
            color: Selected
                ? (Dark ? const Color(0xff2a3342) : Colors.white)
                : Colors.transparent,
            borderRadius: BorderRadius.circular(18),
          ),
          child: Row(
            children: [
              AnimatedContainer(
                duration: Motion,
                width: 4,
                height: Selected ? 26 : 0,
                decoration: BoxDecoration(
                  color: Blue,
                  borderRadius: BorderRadius.circular(8),
                ),
              ),
              const SizedBox(width: 10),
              Container(
                width: 8,
                height: 8,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  color: Online
                      ? ColorOsPalette.AccentMint(Dark)
                      : Muted.withValues(alpha: .58),
                ),
              ),
              const SizedBox(width: 10),
              _SystemIcon(Peer, Online ? Blue : Muted),
              const SizedBox(width: 13),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.start,
                  children: [
                    Text(
                      Peer.Name,
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontSize: 16,
                        color: ColorOsPalette.Ink(Dark),
                        fontWeight: Selected
                            ? FontWeight.w600
                            : FontWeight.w500,
                      ),
                    ),
                    const SizedBox(height: 4),
                    Text(
                      Online
                          ? _PeerDescription(Peer)
                          : _OtherStatus(Peer, Status),
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(fontSize: 12.5, color: Muted),
                    ),
                  ],
                ),
              ),
              if (Online && !Peer.HasLan)
                Icon(PaperKiteSymbols.Globe, color: Muted, size: 16),
              const SizedBox(width: 10),
            ],
          ),
        ),
      ),
    );
  }

  Widget _WorkbenchDirectory(
    BuildContext Context,
    PairedDevice? Active,
    List<PairedDevice> Online,
    List<PairedDevice> Others, {
    required bool Tablet,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Window = MediaQuery.sizeOf(Context);
    final Large = Tablet && Window.height >= 650;
    final Spotlight = Large && _Query.isEmpty ? Active : null;
    final Available = Online.where((Peer) => Peer != Spotlight).toList();
    final Pad = Large ? 30.0 : 18.0;
    final Soft = Dark ? const Color(0xff121419) : const Color(0xfff1f4f8);
    final Checking = Others.where(
      (D) => _Directory.Status[D.Fingerprint] == null,
    ).toList();
    final Offline = Others.where(
      (D) => _Directory.Status[D.Fingerprint] == '离线',
    ).toList();
    final Issues = Others.where(
      (D) => _Directory.HasVerifiedError(D.Fingerprint),
    ).toList();
    return ColoredBox(
      color: Soft,
      child: SafeArea(
        bottom: false,
        child: LayoutBuilder(
          builder: (Context, Bounds) {
            final Margin =
                ((Bounds.maxWidth - 820) / 2).clamp(0.0, double.infinity) + Pad;
            return RefreshIndicator(
              onRefresh: _Refresh,
              child: CustomScrollView(
                key: const PageStorageKey('workbench-directory'),
                controller: _ResumeScroll,
                physics: const AlwaysScrollableScrollPhysics(),
                slivers: [
                  SliverPadding(
                    padding: EdgeInsets.fromLTRB(
                      Margin,
                      Large ? 30 : 22,
                      Margin,
                      110 + MediaQuery.viewPaddingOf(Context).bottom,
                    ),
                    sliver: SliverMainAxisGroup(
                      slivers: [
                        SliverToBoxAdapter(
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              _WorkbenchHeader(
                                Context,
                                Sidebar: false,
                                Large: Large,
                              ),
                              const SizedBox(height: 20),
                              if (_Devices.isNotEmpty) ...[
                                _DeviceSearch(Context),
                                const SizedBox(height: 24),
                              ],
                              if (_Issue != null) ...[
                                _NoticeBanner(
                                  Context,
                                  ColorOsPalette.Accent(Dark),
                                ),
                                const SizedBox(height: 12),
                              ],
                              if (_Devices.isEmpty)
                                _WorkbenchWelcome(Context)
                              else if (Online.isEmpty && Others.isEmpty)
                                const Center(child: Text('没有匹配的设备')),
                              if (Spotlight != null) ...[
                                _WorkbenchCover(
                                  Context,
                                  Spotlight,
                                  (Window.height * .29).clamp(220.0, 370.0),
                                  WithTitle: true,
                                ),
                                const SizedBox(height: 12),
                                _ResumeActions(Spotlight, OnArt: false),
                                const SizedBox(height: 20),
                              ],
                            ],
                          ),
                        ),
                        for (final (Heading, Items) in [
                          (Spotlight == null ? '在线' : '其他在线设备', Available),
                          ('检测中', Checking),
                          ('离线', Offline),
                          ('需要处理', Issues),
                        ])
                          if (Items.isNotEmpty) ...[
                            SliverToBoxAdapter(
                              child: Padding(
                                padding: const EdgeInsets.fromLTRB(4, 0, 4, 10),
                                child: Row(
                                  children: [
                                    Text(
                                      Heading,
                                      style: TextStyle(
                                        fontSize: 17,
                                        fontWeight: FontWeight.w600,
                                        color: ColorOsPalette.Ink(Dark),
                                      ),
                                    ),
                                    const SizedBox(width: 10),
                                    Text(
                                      '${Items.length}',
                                      style: TextStyle(
                                        color: ColorOsPalette.Muted(Dark),
                                      ),
                                    ),
                                  ],
                                ),
                              ),
                            ),
                            SliverPadding(
                              padding: const EdgeInsets.only(bottom: 22),
                              sliver: SliverList.builder(
                                itemCount: Items.length,
                                itemBuilder: (Context, Index) => _SwitchRow(
                                  Items[Index],
                                  BorderRadius.vertical(
                                    top: Radius.circular(Index == 0 ? 22 : 0),
                                    bottom: Radius.circular(
                                      Index + 1 == Items.length ? 22 : 0,
                                    ),
                                  ),
                                  Split: false,
                                  Tablet: Tablet,
                                  DividerBelow: Index + 1 < Items.length,
                                  Direct: true,
                                  SelectOnTap: Large,
                                ),
                              ),
                            ),
                          ],
                        SliverToBoxAdapter(
                          child: Offstage(
                            offstage: _Query.isNotEmpty,
                            child: _Nearby(Grid: Large),
                          ),
                        ),
                      ],
                    ),
                  ),
                ],
              ),
            );
          },
        ),
      ),
    );
  }
}
