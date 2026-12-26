part of 'mobile_home.dart';

const _ResumeTools = [
  ('文件', '文件', PaperKiteSymbols.FolderOpen, Color(0xffb5660c)),
  ('终端', '终端', PaperKiteSymbols.SquareTerminal, Color(0xff008564)),
  ('副屏', '无线副屏', PaperKiteSymbols.PictureInPicture2, Color(0xff6b54d4)),
  ('只看', '仅观看', PaperKiteSymbols.Eye, Color(0xff096ed8)),
];

extension _HomeResume on _MobileHomeState {
  // 手动选择只影响当前界面。探测先后顺序不能覆盖用户选择或最后成功的记录。
  PairedDevice? _ResumeTarget(List<PairedDevice> Online) {
    PairedDevice? Best;
    for (final Peer in Online) {
      final Id = Peer.Fingerprint;
      if (Id == _SelectedPeer) return Peer;
      if (Best == null ||
          Id == _Recent.Peer ||
          (Best.Fingerprint != _Recent.Peer &&
              _Recent.LastUse(Id) > _Recent.LastUse(Best.Fingerprint))) {
        Best = Peer;
      }
    }
    return Best;
  }

  void _EndBrowse() {
    _SearchFocus.unfocus();
    _SearchText.clear();
    _Query = '';
    _DeviceFilter = 'all';
    _BrowsingDevices = false;
  }

  void _Browse({bool Focus = false}) {
    _SetState(() => _BrowsingDevices = true);
    if (Focus) {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted && _BrowsingDevices && _TabIndex == 0)
          _SearchFocus.requestFocus();
      });
    }
  }

  void _ChoosePeer(PairedDevice Peer) {
    if (_Directory.Status[Peer.Fingerprint] != '在线') return;
    HapticCue.Detent();
    _SetState(() {
      _EndBrowse();
      _SelectedPeer = Peer.Fingerprint;
      _Issue = null;
    });
    if (_ResumeScroll.hasClients) {
      if (MediaQuery.disableAnimationsOf(context)) {
        _ResumeScroll.jumpTo(0);
      } else {
        unawaited(
          _ResumeScroll.animateTo(
            0,
            duration: const Duration(milliseconds: 260),
            curve: Curves.easeOutCubic,
          ),
        );
      }
    }
  }

  void _LaunchCurrent(PairedDevice Target, String Mode) {
    final Current = _Devices.where(
      (D) => D.Fingerprint == Target.Fingerprint,
    ).firstOrNull;
    if (Current == null || _Directory.Status[Target.Fingerprint] != '在线')
      return;
    HapticCue.Confirm();
    _Open(Current, Mode);
  }

  String _ConnectionLabel(PairedDevice Peer) {
    final At = _Recent.LastUse(Peer.Fingerprint);
    if (At == 0) {
      return _Recent.HasDesktop(Peer.Fingerprint) ||
              _Recent.Peer == Peer.Fingerprint
          ? '最近连接'
          : '首次连接';
    }
    return '上次连接  ·  ${_When(At)}';
  }

  String _When(int At) {
    final Time = DateTime.fromMillisecondsSinceEpoch(At);
    final Today = DateTime.now();
    String Pair(int Value) => '$Value'.padLeft(2, '0');
    final Day = DateUtils.isSameDay(Time, Today)
        ? '今天'
        : DateUtils.isSameDay(
            Time,
            DateTime(Today.year, Today.month, Today.day - 1),
          )
        ? '昨天'
        : '${Time.year}/${Pair(Time.month)}/${Pair(Time.day)}';
    return '$Day ${Pair(Time.hour)}:${Pair(Time.minute)}';
  }

  String _OtherStatus(PairedDevice Peer, String Status) {
    final Seen = _Directory.For(Peer).LastSeen;
    if (Status == '离线' &&
        Seen > 0 &&
        Seen <= DateTime.now().millisecondsSinceEpoch) {
      return '上次在线  ${_When(Seen)}';
    }
    return '$Status  ·  ${Peer.Address}';
  }

  String _PeerDescription(PairedDevice Peer) {
    final NameCollision =
        _Devices.where((D) => D.Name == Peer.Name).take(2).length > 1;
    final System = _Directory.HostSpecs[Peer.Fingerprint]?.Os.trim() ?? '';
    final Network = Peer.HasLan
        ? Peer.Relay == null
              ? '局域网'
              : '局域网优先'
        : '异地';
    return [
      Network,
      if (NameCollision || System.isEmpty) Peer.Address else System,
    ].where((Label) => Label.isNotEmpty).join('  ·  ');
  }

  Widget _ResumeHome(
    BuildContext Context,
    PairedDevice? Target,
    List<PairedDevice> Others,
    Widget Discovery, {
    required bool Wide,
    required bool Tablet,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Soft = Dark ? const Color(0xff121419) : const Color(0xfff1f4f8);
    final Surface = ColorOsPalette.Surface(Dark);
    final Insets = MediaQuery.viewPaddingOf(Context);
    final Scale = MediaQuery.textScalerOf(Context).scale(1);
    final Bottom = 102 + Insets.bottom;
    final Backdrop = _ResumeBackdrop(
      Fingerprint: Target?.Fingerprint,
      Bytes: Target == null ? null : _Wallpaper(Target),
      Wide: Wide && Scale <= 1.35,
    );
    final Header = _ResumeHeader(Welcome: Target == null);
    final Notice = _Issue == null
        ? null
        : Padding(
            padding: const EdgeInsets.only(top: 12),
            child: _NoticeBanner(Context, ColorOsPalette.Accent(Dark)),
          );
    final Details = Target == null
        ? null
        : () => _OpenDeviceDetail(Target, TabletDrawer: Tablet);
    return AnnotatedRegion<SystemUiOverlayStyle>(
      value: SystemUiOverlayStyle.light,
      child: LayoutBuilder(
        builder: (Context, Bounds) {
          final Split = Wide && Scale <= 1.35;
          final Pad = Split ? (Bounds.maxWidth * .046).clamp(36.0, 80.0) : 20.0;
          final Title = _ResumeTitle(Target, Split, Details);
          final Panel = _SwitchPanel(
            Context,
            Target,
            Others,
            Discovery,
            Split: Split,
            Tablet: Tablet,
            Details: Details,
          );
          Widget Scroll(List<Widget> Slivers) => RefreshIndicator(
            onRefresh: _Refresh,
            edgeOffset: Insets.top,
            child: CustomScrollView(
              key: PageStorageKey(Split ? 'resume-wide' : 'resume-narrow'),
              controller: _ResumeScroll,
              physics: const AlwaysScrollableScrollPhysics(),
              slivers: Slivers,
            ),
          );
          if (Split) {
            final Available = (Bounds.maxHeight - Insets.top - Bottom - 110)
                .clamp(280.0, 1050.0);
            return Stack(
              fit: StackFit.expand,
              children: [
                Backdrop,
                Scroll([
                  SliverPadding(
                    padding: EdgeInsets.fromLTRB(
                      Insets.left + Pad,
                      Insets.top + 24,
                      Insets.right + Pad,
                      Bottom,
                    ),
                    sliver: SliverToBoxAdapter(
                      child: Column(
                        children: [
                          Header,
                          ?Notice,
                          const SizedBox(height: 28),
                          ConstrainedBox(
                            constraints: BoxConstraints(minHeight: Available),
                            child: Row(
                              children: [
                                Expanded(
                                  child: Column(
                                    mainAxisSize: MainAxisSize.min,
                                    crossAxisAlignment:
                                        CrossAxisAlignment.start,
                                    children: [
                                      Title,
                                      if (Target != null) ...[
                                        const SizedBox(height: 38),
                                        ConstrainedBox(
                                          constraints: const BoxConstraints(
                                            maxWidth: 388,
                                          ),
                                          child: _ResumeActions(
                                            Target,
                                            OnArt: true,
                                          ),
                                        ),
                                      ],
                                    ],
                                  ),
                                ),
                                const SizedBox(width: 24),
                                ClipRRect(
                                  borderRadius: BorderRadius.circular(32),
                                  child: Container(
                                    width: (Bounds.maxWidth * .31).clamp(
                                      306,
                                      410,
                                    ),
                                    constraints: BoxConstraints(
                                      maxHeight: Available,
                                    ),
                                    padding: const EdgeInsets.fromLTRB(
                                      16,
                                      18,
                                      16,
                                      14,
                                    ),
                                    decoration: BoxDecoration(
                                      color: Surface.withValues(
                                        alpha: Dark ? .95 : .97,
                                      ),
                                      borderRadius: BorderRadius.circular(32),
                                      border: Border.all(
                                        color: const Color(0x50ffffff),
                                      ),
                                    ),
                                    child: Panel,
                                  ),
                                ),
                              ],
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                ]),
              ],
            );
          }

          // 只设下限，让长名称、大字、键盘和错误提示自然撑开内容。
          final HeroHeight = (Bounds.maxHeight * .40).clamp(336.0, 535.0);
          return ColoredBox(
            color: Soft,
            child: Scroll([
              SliverToBoxAdapter(
                child: Stack(
                  children: [
                    Positioned.fill(child: Backdrop),
                    ConstrainedBox(
                      constraints: BoxConstraints(
                        minHeight: HeroHeight + Insets.top,
                      ),
                      child: Padding(
                        padding: EdgeInsets.fromLTRB(
                          Pad + Insets.left,
                          Insets.top + 18,
                          Pad + Insets.right,
                          56,
                        ),
                        child: Column(
                          mainAxisAlignment: MainAxisAlignment.spaceBetween,
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Column(
                              children: [
                                Header,
                                ?Notice,
                                const SizedBox(height: 28),
                              ],
                            ),
                            Title,
                          ],
                        ),
                      ),
                    ),
                    Positioned(
                      bottom: -1,
                      left: 0,
                      right: 0,
                      child: Container(
                        height: 29,
                        decoration: BoxDecoration(
                          color: Soft,
                          borderRadius: const BorderRadius.vertical(
                            top: Radius.circular(32),
                          ),
                        ),
                      ),
                    ),
                  ],
                ),
              ),
              if (Target != null)
                SliverPadding(
                  padding: EdgeInsets.fromLTRB(
                    Pad + Insets.left,
                    0,
                    Pad + Insets.right,
                    15,
                  ),
                  sliver: SliverToBoxAdapter(
                    child: _ResumeActions(Target, OnArt: false),
                  ),
                ),
              SliverPadding(
                padding: EdgeInsets.fromLTRB(
                  Pad + Insets.left,
                  0,
                  Pad + Insets.right,
                  Bottom,
                ),
                sliver: Panel,
              ),
            ]),
          );
        },
      ),
    );
  }

  Widget _ResumeHeader({required bool Welcome}) {
    Widget Button(IconData Symbol, String Hint, VoidCallback? Action) =>
        Tooltip(
          message: Hint,
          child: TactilePressFrame(
            BorderRadiusValue: 24,
            Child: IconButton(
              onPressed: Action,
              style: IconButton.styleFrom(
                backgroundColor: const Color(0x44ffffff),
                foregroundColor: Colors.white,
                minimumSize: const Size.square(48),
              ),
              icon: Icon(Symbol, size: 21),
            ),
          ),
        );
    return Row(
      children: [
        const PaperKiteBrandMark(SizeValue: 32),
        const SizedBox(width: 10),
        const Expanded(
          child: Text(
            'PaperKite',
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              fontFamily: 'Cascadia Code',
              color: Colors.white,
              fontWeight: FontWeight.w600,
              fontSize: 19,
            ),
          ),
        ),
        if (!Welcome) ...[
          Button(PaperKiteSymbols.Search, '搜索设备', () => _Browse(Focus: true)),
          const SizedBox(width: 10),
          Button(PaperKiteSymbols.Plus, '添加设备', _Busy ? null : _Add),
        ],
      ],
    );
  }

  Widget _ResumeTitle(PairedDevice? Peer, bool Wide, VoidCallback? Details) {
    final Welcome = Peer == null;
    Widget Action(
      String TextValue,
      VoidCallback? OnTap, {
      bool Secondary = false,
    }) => TactilePressFrame(
      BorderRadiusValue: 32,
      Child: FilledButton(
        style: FilledButton.styleFrom(
          minimumSize: const Size(0, 52),
          backgroundColor: Secondary ? const Color(0x4dffffff) : Colors.white,
          foregroundColor: Secondary ? Colors.white : const Color(0xff152136),
          shape: const StadiumBorder(),
          padding: const EdgeInsets.symmetric(horizontal: 24, vertical: 13),
        ),
        onPressed: OnTap,
        child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            Flexible(
              child: Text(
                TextValue,
                style: const TextStyle(
                  fontWeight: FontWeight.w600,
                  fontSize: 16,
                ),
              ),
            ),
            if (!Welcome) ...[
              const SizedBox(width: 12),
              const PaperKiteEnterArrow(ColorValue: Color(0xff152136)),
            ],
          ],
        ),
      ),
    );
    final Name = Row(
      mainAxisSize: MainAxisSize.min,
      children: [
        Flexible(
          child: Text(
            Peer?.Name ?? '连接第一台电脑',
            maxLines: 2,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              fontSize: Wide ? 46 : 34,
              fontWeight: FontWeight.w600,
              color: Colors.white,
              height: 1.26,
              letterSpacing: -.7,
            ),
          ),
        ),
        if (!Welcome)
          const Icon(
            PaperKiteSymbols.ChevronRight,
            color: Colors.white,
            size: 24,
          ),
      ],
    );
    // 状态回调可能恰好发生在按下和松手之间。换设备时销毁旧手势，禁止把点击转交下一台。
    return Column(
      key: ValueKey(Peer?.Fingerprint),
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.start,
      children: [
        if (Peer != null) ...[
          Row(
            children: [
              const Icon(
                PaperKiteSymbols.Activity,
                color: Colors.white,
                size: 17,
              ),
              const SizedBox(width: 9),
              Expanded(
                child: Text(
                  _ConnectionLabel(Peer),
                  style: const TextStyle(fontSize: 14, color: Colors.white),
                ),
              ),
            ],
          ),
          const SizedBox(height: 8),
        ],
        if (Welcome)
          Name
        else
          Tooltip(
            message: '设备详情',
            child: SpringPressable(
              OnTap: Details,
              Child: ConstrainedBox(
                constraints: const BoxConstraints(minHeight: 48),
                child: Name,
              ),
            ),
          ),
        const SizedBox(height: 9),
        if (Peer == null)
          const Text(
            '在电脑端打开纸鸢的「本机接收」，扫码或输入添加码。',
            style: TextStyle(fontSize: 15, color: Colors.white, height: 1.5),
          )
        else
          Row(
            children: [
              const _OnlineDot(),
              const SizedBox(width: 9),
              Expanded(
                child: Text(
                  '在线  ·  ${_PeerDescription(Peer)}',
                  maxLines: 2,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(fontSize: 15, color: Colors.white),
                ),
              ),
            ],
          ),
        SizedBox(height: Wide ? 30 : 21),
        if (Peer == null)
          Wrap(
            spacing: 12,
            runSpacing: 10,
            children: [
              Action('扫码配对', _Busy || _Identity == null ? null : _ScanAndAdd),
              Action(
                '添加电脑',
                _Busy || _Identity == null ? null : _Add,
                Secondary: true,
              ),
            ],
          )
        else
          Action('进入桌面', () => _LaunchCurrent(Peer, '桌面')),
      ],
    );
  }

  Widget _ResumeActions(PairedDevice Peer, {required bool OnArt}) =>
      LayoutBuilder(
        key: ValueKey(Peer.Fingerprint),
        builder: (Context, Bounds) {
          final Dark = Theme.of(Context).brightness == Brightness.dark;
          final Small = Bounds.maxWidth < 390;
          final Columns =
              MediaQuery.textScalerOf(Context).scale(13) * 4.3 >
                  Bounds.maxWidth / 4
              ? 2
              : 4;
          return Wrap(
            runSpacing: 8,
            children: [
              for (final Tool in _ResumeTools)
                SizedBox(
                  width: Bounds.maxWidth / Columns,
                  child: SpringPressable(
                    key: ValueKey('resume-tool-${Tool.$1}'),
                    OnTap: () => _LaunchCurrent(Peer, Tool.$1),
                    Child: Padding(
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
                                  : Tool.$4.withValues(alpha: Dark ? .23 : .10),
                            ),
                            child: Icon(
                              Tool.$3,
                              size: Small ? 21 : 24,
                              color: OnArt
                                  ? Colors.white
                                  : Color.lerp(
                                      Tool.$4,
                                      Colors.white,
                                      Dark ? .45 : 0,
                                    ),
                            ),
                          ),
                          const SizedBox(height: 8),
                          Text(
                            Tool.$2,
                            textAlign: TextAlign.center,
                            style: TextStyle(
                              fontSize: Small ? 13 : 14,
                              color: OnArt
                                  ? Colors.white
                                  : ColorOsPalette.Ink(Dark),
                              fontWeight: FontWeight.w500,
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                ),
            ],
          );
        },
      );

  Widget _SwitchPanel(
    BuildContext Context,
    PairedDevice? Target,
    List<PairedDevice> Others,
    Widget Discovery, {
    required bool Split,
    required bool Tablet,
    required VoidCallback? Details,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Slivers = <Widget>[
      if (Target == null)
        SliverToBoxAdapter(child: _SetupOptions(Context))
      else ...[
        SliverToBoxAdapter(
          child: Row(
            children: [
              const SizedBox(width: 4),
              Expanded(
                child: Text(
                  Others.isEmpty ? '设备信息' : '切换设备',
                  style: TextStyle(
                    fontSize: 17,
                    color: Ink,
                    fontWeight: FontWeight.w600,
                  ),
                ),
              ),
              TextButton(onPressed: _Browse, child: const Text('全部设备')),
            ],
          ),
        ),
        if (Others.isEmpty)
          SliverToBoxAdapter(
            child: LuminousGlassCard(
              Padding: const EdgeInsets.symmetric(horizontal: 4),
              Margin: EdgeInsets.zero,
              Child: Column(
                children: [
                  ColorOsSettingRow(
                    Symbol: PaperKiteSymbols.Monitor,
                    Tone: ColorOsPalette.Accent(Dark),
                    Title: '设备详情',
                    Subtitle: Target.Address,
                    OnTap: Details,
                  ),
                  ColorOsSettingRow(
                    Symbol: PaperKiteSymbols.QrCode,
                    Tone: ColorOsPalette.Accent(Dark),
                    Title: '扫码配对',
                    OnTap: _Busy ? null : _ScanAndAdd,
                  ),
                ],
              ),
            ),
          )
        else
          SliverList.builder(
            itemCount: Others.length,
            itemBuilder: (Context, Index) {
              final Peer = Others[Index];
              final Corners = BorderRadius.vertical(
                top: Radius.circular(Index == 0 ? 22 : 0),
                bottom: Radius.circular(Index == Others.length - 1 ? 22 : 0),
              );
              return _SwitchRow(
                Peer,
                Corners,
                Split: Split,
                Tablet: Tablet,
                DividerBelow: Index + 1 < Others.length,
              );
            },
          ),
      ],
      SliverPadding(
        padding: const EdgeInsets.only(top: 8),
        sliver: SliverToBoxAdapter(child: Discovery),
      ),
    ];
    if (!Split) return SliverMainAxisGroup(slivers: Slivers);
    return CustomScrollView(
      primary: false,
      shrinkWrap: true,
      key: const PageStorageKey('resume-switcher'),
      slivers: Slivers,
    );
  }

  Widget _SystemIcon(PairedDevice Peer, Color Muted) {
    final Os =
        _Directory.HostSpecs[Peer.Fingerprint]?.Os.trim().toLowerCase() ?? '';
    final Data = switch (Os) {
      _ when Os.contains('windows') => OsBrandIcons.Windows,
      _ when Os.contains('macos') || Os.contains('mac os') =>
        OsBrandIcons.Apple,
      _ when Os.contains('ubuntu') => OsBrandIcons.Ubuntu,
      _ when Os.contains('debian') => OsBrandIcons.Debian,
      _ when Os.contains('linux') => OsBrandIcons.Linux,
      _ when Os.contains('android') => OsBrandIcons.Android,
      _ => null,
    };
    if (Data == null)
      return Icon(PaperKiteSymbols.Monitor, color: Muted, size: 22);
    return Center(
      child: OsSvgIcon(Data: Data, SizeValue: 22, ColorValue: Muted),
    );
  }

  Widget _SwitchRow(
    PairedDevice Peer,
    BorderRadius Radius, {
    required bool Split,
    required bool Tablet,
    required bool DividerBelow,
    bool Direct = false,
    bool SelectOnTap = true,
  }) {
    final Dark = Theme.of(context).brightness == Brightness.dark;
    final Status = _Directory.DisplayStatus(Peer.Fingerprint);
    final Online = Status == '在线';
    final Muted = Dark ? const Color(0xffb7bfcc) : const Color(0xff596575);
    return DecoratedBox(
      decoration: BoxDecoration(
        color: Split ? Colors.transparent : ColorOsPalette.Surface(Dark),
        borderRadius: Radius,
      ),
      child: Column(
        children: [
          SpringPressable(
            key: ValueKey('switch-${Peer.Fingerprint}'),
            OnTap: () => Online && SelectOnTap
                ? _ChoosePeer(Peer)
                : unawaited(_OpenDeviceDetail(Peer, TabletDrawer: Tablet)),
            Child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 13),
              child: Row(
                children: [
                  ClipRRect(
                    borderRadius: BorderRadius.circular(11),
                    child: SizedBox(
                      width: 62,
                      height: 42,
                      child: Online
                          ? DeviceWallpaper(
                              Bytes: _Wallpaper(Peer),
                              Online: true,
                              UseAmbientFallback: true,
                            )
                          : ColoredBox(
                              color: ColorOsPalette.SurfaceSubtle(Dark),
                              child: _SystemIcon(Peer, Muted),
                            ),
                    ),
                  ),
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
                            color: ColorOsPalette.Ink(Dark),
                            fontWeight: FontWeight.w500,
                            fontSize: 16,
                          ),
                        ),
                        const SizedBox(height: 4),
                        Row(
                          children: [
                            if (Online) ...[
                              const _OnlineDot(Small: true),
                              const SizedBox(width: 6),
                            ],
                            Expanded(
                              child: Text(
                                Online
                                    ? _PeerDescription(Peer)
                                    : _OtherStatus(Peer, Status),
                                style: TextStyle(color: Muted, fontSize: 12.5),
                                maxLines: 1,
                                overflow: TextOverflow.ellipsis,
                              ),
                            ),
                          ],
                        ),
                      ],
                    ),
                  ),
                  if (Direct && Online)
                    IconButton(
                      tooltip: '进入${Peer.Name}桌面',
                      onPressed: () => _LaunchCurrent(Peer, '桌面'),
                      style: IconButton.styleFrom(
                        foregroundColor: ColorOsPalette.Accent(Dark),
                        backgroundColor: ColorOsPalette.AccentSubtle(Dark),
                        minimumSize: const Size.square(46),
                      ),
                      icon: const Icon(PaperKiteSymbols.ArrowRight, size: 21),
                    )
                  else
                    Icon(PaperKiteSymbols.ChevronRight, color: Muted, size: 17),
                ],
              ),
            ),
          ),
          if (DividerBelow)
            Divider(
              height: 1,
              indent: 87,
              endIndent: 14,
              color: ColorOsPalette.Hairline(Dark),
            ),
        ],
      ),
    );
  }
}

class _OnlineDot extends StatelessWidget {
  const _OnlineDot({this.Small = false});
  final bool Small;
  @override
  Widget build(BuildContext Context) => SizedBox.square(
    dimension: Small ? 7 : 9,
    child: DecoratedBox(
      decoration: BoxDecoration(
        shape: BoxShape.circle,
        color: Small ? const Color(0xff05a776) : const Color(0xff67ffbd),
      ),
    ),
  );
}

class _ResumeBackdrop extends StatelessWidget {
  const _ResumeBackdrop({
    required this.Fingerprint,
    required this.Bytes,
    required this.Wide,
  });
  final String? Fingerprint;
  final Uint8List? Bytes;
  final bool Wide;

  @override
  Widget build(BuildContext Context) => ColoredBox(
    color: const Color(0xff16263e),
    child: Stack(
      fit: StackFit.expand,
      children: [
        AnimatedSwitcher(
          duration: MediaQuery.disableAnimationsOf(Context)
              ? Duration.zero
              : const Duration(milliseconds: 240),
          // 不在新标题下保留上一台电脑的画面。
          layoutBuilder: (Child, _) => Child!,
          child: RepaintBoundary(
            key: ValueKey((Fingerprint, Bytes)),
            child: DeviceWallpaper(
              Bytes: Bytes,
              Online: true,
              UseAmbientFallback: true,
            ),
          ),
        ),
        const DecoratedBox(
          decoration: BoxDecoration(
            gradient: LinearGradient(
              begin: Alignment.topCenter,
              end: Alignment.bottomCenter,
              colors: [Color(0x77061328), Color(0x00061328), Color(0x94061124)],
              stops: [0, .34, 1],
            ),
          ),
        ),
        DecoratedBox(
          decoration: BoxDecoration(
            gradient: LinearGradient(
              colors: const [
                Color(0x9f0e1329),
                Color(0x90111b33),
                Colors.transparent,
              ],
              stops: [0, Wide ? .32 : .42, Wide ? .62 : .9],
            ),
          ),
        ),
      ],
    ),
  );
}
