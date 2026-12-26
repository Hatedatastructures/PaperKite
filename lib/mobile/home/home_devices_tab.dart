part of 'mobile_home.dart';

extension _HomeDevicesTab on _MobileHomeState {
  // 页面切换、重排时复用同一个局域网发现监听。
  Widget _Nearby({required bool Grid}) => !widget.DiscoverNearby
      ? const SizedBox.shrink()
      : NearbyDevices(
          (Id) => unawaited(_Add(Id)),
          key: _NearbyKey,
          LocalAccountTag: _AccountTag,
          PairedFingerprints: {for (final D in _Devices) D.Fingerprint},
          OnSelectLanHost: (Host) => unawaited(_SelectLanHost(Host)),
          OnHostsChanged: _OnLanHostsChanged,
          IsGrid: Grid,
          HasPairedDevices: _Devices.isNotEmpty,
        );

  List<PairedDevice> _SearchMatches() => _Directory.Groups(
    _Devices,
    _Query,
    Grouped: false,
  ).values.expand((Items) => Items).toList(growable: false);

  Widget _DevicesTab(
    BuildContext Context, {
    bool IsGrid = false,
    bool IsWide = false,
    bool CompactLandscape = false,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Window = MediaQuery.of(Context);
    final Scale = Window.textScaler.scale(1);
    final InlineSearch =
        (IsWide && Window.textScaler.scale(16) <= 22) ||
        (CompactLandscape &&
            Window.size.width - Window.padding.horizontal >= 580 &&
            Window.textScaler.scale(16) <= 20);
    final HorizontalPad = IsWide ? 24.0 : (IsGrid ? 20.0 : 16.0);
    final BottomPad =
        (CompactLandscape ? 88.0 : 104.0) + Window.viewPadding.bottom;

    final ShowSearch =
        _BrowsingDevices || _Devices.length >= 4 || _Query.isNotEmpty;
    final IsSearching = _Query.isNotEmpty;

    final List<PairedDevice> FilteredMatches = IsSearching
        ? _SearchMatches()
        : const [];

    final OnlinePeers = IsSearching
        ? const <PairedDevice>[]
        : _Devices.where(
            (D) => _Directory.DisplayStatus(D.Fingerprint) == '在线',
          ).toList(growable: false);
    final OtherPeers = IsSearching
        ? const <PairedDevice>[]
        : _Devices.where(
            (D) => _Directory.DisplayStatus(D.Fingerprint) != '在线',
          ).toList(growable: false);

    final DiscoverySection = _Nearby(Grid: IsGrid && !IsWide);

    final Target = _ResumeTarget(OnlinePeers);
    if (_InitialLoaded &&
        (_Devices.isEmpty ||
            (!_BrowsingDevices &&
                !IsSearching &&
                _DeviceFilter == 'all' &&
                Target != null))) {
      return _ResumeHome(
        Context,
        Target,
        [
          for (final Peer in OnlinePeers)
            if (Peer != Target) Peer,
          ...OtherPeers,
        ],
        DiscoverySection,
        Wide: IsWide,
        Tablet: IsGrid,
      );
    }

    final HeaderSubtitle = !_InitialLoaded
        ? null
        : _Devices.isEmpty
        ? '扫描二维码或同账号免码直连'
        : OnlinePeers.isNotEmpty
        ? '${OnlinePeers.length} 台在线 · 共 ${_Devices.length} 台设备'
        : '共 ${_Devices.length} 台设备';

    Widget BuildFilterChips() {
      final Mint = ColorOsPalette.AccentMint(Dark);
      final Chips = [
        ('all', '全部', false),
        ('online', '在线 ${OnlinePeers.length}', OnlinePeers.isNotEmpty),
        (
          'offline',
          '${OtherPeers.every((Peer) => _Directory.DisplayStatus(Peer.Fingerprint) == '离线') ? '离线' : '其他'} ${OtherPeers.length}',
          false,
        ),
      ];
      return SingleChildScrollView(
        scrollDirection: Axis.horizontal,
        padding: const EdgeInsets.only(bottom: 10),
        child: Row(
          children: [
            for (var I = 0; I < Chips.length; ++I) ...[
              if (I > 0) const SizedBox(width: 8),
              Builder(
                builder: (_) {
                  final KeyValue = Chips[I].$1;
                  final Label = Chips[I].$2;
                  final ShowDot = Chips[I].$3;
                  final Selected = _DeviceFilter == KeyValue;
                  return SpringPressable(
                    OnTap: () {
                      if (!Selected) {
                        HapticCue.Detent();
                        _SetState(() => _DeviceFilter = KeyValue);
                      }
                    },
                    PressedScale: 0.94,
                    BorderRadiusValue: 999,
                    Child: LuminousSurface(
                      MaterialKind: Selected
                          ? LuminousMaterial.FloatingChipActive
                          : LuminousMaterial.FloatingChip,
                      RadiusValue: 999,
                      Weight: 2.0,
                      Height: 34,
                      EnableBlur: false,
                      Padding: const EdgeInsets.symmetric(horizontal: 14),
                      Child: Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          if (ShowDot) ...[
                            Container(
                              width: 6,
                              height: 6,
                              decoration: BoxDecoration(
                                shape: BoxShape.circle,
                                color: Mint,
                                boxShadow: [
                                  BoxShadow(
                                    color: Mint.withValues(alpha: 0.65),
                                    blurRadius: 5,
                                  ),
                                ],
                              ),
                            ),
                            const SizedBox(width: 6),
                          ],
                          Text(
                            Label,
                            maxLines: 1,
                            style: TextStyle(
                              fontSize: 13,
                              fontWeight: Selected
                                  ? FontWeight.w600
                                  : FontWeight.w500,
                              color: Selected ? Ink : Muted,
                              fontFeatures: const [
                                FontFeature.tabularFigures(),
                              ],
                            ),
                          ),
                        ],
                      ),
                    ),
                  );
                },
              ),
            ],
          ],
        ),
      );
    }

    Widget BuildTopHeader(BoxConstraints Bounds) {
      final ShowScanBtn = Bounds.maxWidth >= 420 * Scale;
      final CanReturn =
          _BrowsingDevices ||
          (_DeviceFilter != 'all' && OnlinePeers.isNotEmpty);
      return PaperKitePageHeader(
        Title: '可控设备',
        Subtitle: HeaderSubtitle,
        ShowBrandMark: true,
        Compact: CompactLandscape,
        IsWide: IsWide,
        PaddingValue: EdgeInsets.fromLTRB(
          HorizontalPad,
          CompactLandscape ? 6 : (IsWide ? 20 : 12),
          HorizontalPad,
          CompactLandscape ? 6 : 10,
        ),
        Trailing: [
          if (InlineSearch && ShowSearch) ...[
            _DeviceSearch(Context, Width: IsWide ? 240 : 200),
            const SizedBox(width: 10),
          ],
          if (ShowScanBtn)
            GlassCircleAction(
              Symbol: PaperKiteSymbols.QrCode,
              TooltipText: '扫码配对',
              OnPressed: _Busy ? null : _ScanAndAdd,
            ),
          if (CanReturn) ...[
            const SizedBox(width: 6),
            GlassCircleAction(
              Symbol: PaperKiteSymbols.X,
              TooltipText: '返回最近连接',
              OnPressed: () => _SetState(_EndBrowse),
            ),
          ] else ...[
            const SizedBox(width: 6),
            LuminousActionOrb(
              Symbol: PaperKiteSymbols.Plus,
              TooltipText: '添加设备',
              Tone: Accent,
              SizeValue: 40,
              IconSize: 19,
              OnPressed: _Busy ? null : _Add,
            ),
          ],
        ],
      );
    }

    Widget BuildEmptySearchState() => LuminousGlassCard(
      Radius: 20,
      Padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 32),
      Margin: EdgeInsets.zero,
      Child: Column(
        children: [
          Icon(PaperKiteSymbols.Search, color: Muted, size: 28),
          const SizedBox(height: 12),
          Text(
            '没有匹配的设备',
            style: TextStyle(
              fontSize: 16,
              fontWeight: FontWeight.w600,
              color: Ink,
            ),
          ),
          const SizedBox(height: 4),
          Text(
            '试试其他设备名、IPv4 地址或负责人备注。',
            textAlign: TextAlign.center,
            style: TextStyle(fontSize: 13, color: Muted),
          ),
          const SizedBox(height: 14),
          TextButton(
            onPressed: () {
              _SearchText.clear();
              _SetState(() => _Query = '');
            },
            child: const Text('清除搜索'),
          ),
        ],
      ),
    );

    final ShowOnlineSection =
        _DeviceFilter != 'offline' && OnlinePeers.isNotEmpty;
    final ShowOtherSection = _DeviceFilter != 'online' && OtherPeers.isNotEmpty;
    final ShowOnlineEmpty = _DeviceFilter == 'online' && OnlinePeers.isEmpty;
    final ShowOtherEmpty = _DeviceFilter == 'offline' && OtherPeers.isEmpty;

    Widget BuildFilterEmptyCard(String Title, String Subtitle) =>
        LuminousGlassCard(
          Radius: 22,
          Padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 28),
          Margin: EdgeInsets.zero,
          Child: Column(
            children: [
              Text(
                Title,
                style: TextStyle(
                  fontSize: 15.5,
                  fontWeight: FontWeight.w600,
                  color: Ink,
                ),
              ),
              const SizedBox(height: 4),
              Text(
                Subtitle,
                textAlign: TextAlign.center,
                style: TextStyle(fontSize: 13, color: Muted),
              ),
            ],
          ),
        );

    final OtherLabel = OnlinePeers.isEmpty
        ? '全部设备 ${OtherPeers.length}'
        : (OtherPeers.every(
                (D) => _Directory.DisplayStatus(D.Fingerprint) == '离线',
              )
              ? '离线设备 ${OtherPeers.length}'
              : '其他设备 ${OtherPeers.length}');

    return SafeArea(
      left: true,
      bottom: false,
      child: LayoutBuilder(
        builder: (Context, HeaderBounds) => Column(
          children: [
            BuildTopHeader(HeaderBounds),
            Expanded(
              child: RefreshIndicator(
                color: Accent,
                onRefresh: _Refresh,
                child: CustomScrollView(
                  key: const PageStorageKey('device-scroll'),
                  physics: const AlwaysScrollableScrollPhysics(),
                  slivers: [
                    SliverPadding(
                      padding: EdgeInsets.fromLTRB(
                        HorizontalPad,
                        4,
                        HorizontalPad,
                        BottomPad,
                      ),
                      sliver: SliverMainAxisGroup(
                        slivers: [
                          SliverToBoxAdapter(
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.stretch,
                              children: [
                                if (_Issue != null) ...[
                                  _NoticeBanner(Context, Accent),
                                  const SizedBox(height: 12),
                                ],
                                if (!InlineSearch && ShowSearch) ...[
                                  _DeviceSearch(Context),
                                  const SizedBox(height: 12),
                                ],
                              ],
                            ),
                          ),
                          if (!_InitialLoaded)
                            const SliverToBoxAdapter(child: SizedBox(height: 8))
                          else if (IsSearching) ...[
                            if (FilteredMatches.isEmpty)
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: const EdgeInsets.only(bottom: 14),
                                  child: BuildEmptySearchState(),
                                ),
                              )
                            else ...[
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: const EdgeInsets.fromLTRB(
                                    4,
                                    4,
                                    4,
                                    8,
                                  ),
                                  child: Text(
                                    '匹配设备 ${FilteredMatches.length}',
                                    style: TextStyle(
                                      fontSize: 13,
                                      fontWeight: FontWeight.w500,
                                      color: Muted,
                                      fontFeatures: const [
                                        FontFeature.tabularFigures(),
                                      ],
                                    ),
                                  ),
                                ),
                              ),
                              _CompactDirectorySliver(
                                Items: FilteredMatches,
                                IsGrid: IsGrid,
                                IsWide: IsWide,
                                CompactLandscape: CompactLandscape,
                              ),
                            ],
                            SliverToBoxAdapter(
                              key: const ValueKey('nearby'),
                              child: Padding(
                                padding: const EdgeInsets.only(top: 10),
                                child: DiscoverySection,
                              ),
                            ),
                          ] else ...[
                            SliverToBoxAdapter(child: BuildFilterChips()),
                            if (ShowOnlineEmpty)
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: const EdgeInsets.only(bottom: 12),
                                  child: BuildFilterEmptyCard(
                                    '当前没有在线设备',
                                    '确认电脑端已开启 PaperKite 并在同一局域网后下拉刷新。',
                                  ),
                                ),
                              ),
                            if (ShowOtherEmpty)
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: const EdgeInsets.only(bottom: 12),
                                  child: BuildFilterEmptyCard(
                                    '所有已配对设备均在线',
                                    '切换至「全部」或「在线」查看实时桌面。',
                                  ),
                                ),
                              ),
                            if (ShowOnlineSection) ...[
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: const EdgeInsets.fromLTRB(
                                    4,
                                    4,
                                    4,
                                    8,
                                  ),
                                  child: Text(
                                    '在线设备 ${OnlinePeers.length}',
                                    style: TextStyle(
                                      fontSize: 13,
                                      fontWeight: FontWeight.w500,
                                      color: Muted,
                                      fontFeatures: const [
                                        FontFeature.tabularFigures(),
                                      ],
                                    ),
                                  ),
                                ),
                              ),
                              if (OnlinePeers.length == 1 && IsGrid)
                                SliverToBoxAdapter(
                                  child: Padding(
                                    padding: const EdgeInsets.only(bottom: 12),
                                    child: _OnlineFeatureCard(
                                      Context,
                                      OnlinePeers.first,
                                      TabletDrawer: true,
                                    ),
                                  ),
                                )
                              else
                                _OnlineDevicesSliver(
                                  Items: OnlinePeers,
                                  IsGrid: IsGrid,
                                  IsWide: IsWide,
                                ),
                            ],
                            if (ShowOtherSection) ...[
                              SliverToBoxAdapter(
                                child: Padding(
                                  padding: EdgeInsets.fromLTRB(
                                    4,
                                    ShowOnlineSection ? 12 : 4,
                                    4,
                                    8,
                                  ),
                                  child: Text(
                                    OtherLabel,
                                    style: TextStyle(
                                      fontSize: 13,
                                      fontWeight: FontWeight.w500,
                                      color: Muted,
                                      fontFeatures: const [
                                        FontFeature.tabularFigures(),
                                      ],
                                    ),
                                  ),
                                ),
                              ),
                              _CompactDirectorySliver(
                                Items: OtherPeers,
                                IsGrid: IsGrid,
                                IsWide: IsWide,
                                CompactLandscape: CompactLandscape,
                              ),
                            ],
                            SliverToBoxAdapter(
                              key: const ValueKey('nearby'),
                              child: Padding(
                                padding: const EdgeInsets.only(top: 12),
                                child: DiscoverySection,
                              ),
                            ),
                          ],
                        ],
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }

  Widget _DeviceSearch(BuildContext Context, {double? Width}) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Muted = ColorOsPalette.Muted(Dark);
    return LuminousSurface(
      MaterialKind: LuminousMaterial.SearchCapsule,
      Width: Width,
      Height: _TabletMode ? 46 : 42,
      RadiusValue: 999,
      Weight: 2.0,
      EnableBlur: false,
      Child: Row(
        children: [
          const SizedBox(width: 15),
          Icon(PaperKiteSymbols.Search, color: Muted, size: 16),
          const SizedBox(width: 9),
          Expanded(
            child: TextField(
              controller: _SearchText,
              focusNode: _SearchFocus,
              onChanged: (V) => _SetState(() => _Query = V.trim()),
              textAlignVertical: TextAlignVertical.center,
              style: TextStyle(
                fontSize: 14,
                color: ColorOsPalette.Ink(Dark),
                height: 1.2,
              ),
              decoration: InputDecoration(
                isDense: true,
                hintText: _TabletMode ? '搜索设备或地址' : '搜索设备、地址或负责人',
                hintStyle: TextStyle(fontSize: 13.5, color: Muted, height: 1.2),
                filled: false,
                contentPadding: const EdgeInsets.symmetric(vertical: 10),
                border: InputBorder.none,
                enabledBorder: InputBorder.none,
                focusedBorder: InputBorder.none,
              ),
            ),
          ),
          if (_SearchText.text.isNotEmpty)
            IconButton(
              tooltip: '清空搜索',
              onPressed: () {
                _SearchText.clear();
                _SetState(() => _Query = '');
              },
              icon: Icon(Icons.cancel_rounded, size: 18, color: Muted),
            )
          else
            const SizedBox(width: 14),
        ],
      ),
    );
  }

  Widget _OnlineDevicesSliver({
    required List<PairedDevice> Items,
    required bool IsGrid,
    required bool IsWide,
  }) => SliverLayoutBuilder(
    builder: (Context, Bounds) {
      final Width = Bounds.crossAxisExtent;
      final Scale = MediaQuery.textScalerOf(Context).scale(1);
      final Columns = IsGrid
          ? (IsWide && Width >= 980 && Scale <= 1.2 ? 3 : 2)
          : 1;
      const Gap = 12.0;
      final Rows = (Items.length + Columns - 1) ~/ Columns;

      return SliverList(
        delegate: SliverChildBuilderDelegate((Context, RowIndex) {
          Widget Tile(int I) {
            if (I >= Items.length) return const SizedBox.shrink();
            final Peer = Items[I];
            return KeyedSubtree(
              key: ValueKey(Peer.Fingerprint),
              child: IsGrid
                  ? _OnlineGridCard(Context, Peer)
                  : _OnlinePhoneCard(Context, Peer),
            );
          }

          return Padding(
            padding: EdgeInsets.only(bottom: RowIndex + 1 == Rows ? 4 : Gap),
            child: Columns == 1
                ? Tile(RowIndex)
                : Row(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      for (var C = 0; C < Columns; ++C) ...[
                        if (C > 0) const SizedBox(width: Gap),
                        Expanded(child: Tile(RowIndex * Columns + C)),
                      ],
                    ],
                  ),
          );
        }, childCount: Rows),
      );
    },
  );

  Widget _CompactDirectorySliver({
    required List<PairedDevice> Items,
    required bool IsGrid,
    required bool IsWide,
    required bool CompactLandscape,
  }) => SliverLayoutBuilder(
    builder: (Context, Bounds) {
      final Width = Bounds.crossAxisExtent;
      final Scale = MediaQuery.textScalerOf(Context).scale(1);
      final Columns = IsWide
          ? (Width >= 980 && Scale <= 1.15 ? 3 : (Width >= 560 ? 2 : 1))
          : IsGrid
          ? (Width >= 560 ? 2 : 1)
          : (CompactLandscape && Width >= 560 && Scale <= 1.25 ? 2 : 1);
      final Gap = IsGrid ? 12.0 : 10.0;
      final Rows = (Items.length + Columns - 1) ~/ Columns;

      return SliverList(
        delegate: SliverChildBuilderDelegate((Context, RowIndex) {
          Widget Tile(int I) {
            if (I >= Items.length) return const SizedBox.shrink();
            final Peer = Items[I];
            return KeyedSubtree(
              key: ValueKey(Peer.Fingerprint),
              child: _CompactDeviceTile(Context, Peer, Tablet: IsGrid),
            );
          }

          return Padding(
            padding: EdgeInsets.only(bottom: RowIndex + 1 == Rows ? 4 : Gap),
            child: Columns == 1
                ? Tile(RowIndex)
                : Row(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      for (var C = 0; C < Columns; ++C) ...[
                        if (C > 0) SizedBox(width: Gap),
                        Expanded(child: Tile(RowIndex * Columns + C)),
                      ],
                    ],
                  ),
          );
        }, childCount: Rows),
      );
    },
  );
}
