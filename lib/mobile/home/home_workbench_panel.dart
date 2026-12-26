part of 'mobile_home.dart';

extension _WorkbenchPanelContent on _MobileHomeState {
  Widget _WorkbenchPanel(BuildContext Context, PairedDevice? Peer) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Accent = ColorOsPalette.Accent(Dark);
    final Status = Peer == null
        ? ''
        : _Directory.DisplayStatus(Peer.Fingerprint);
    final Online = Status == '在线';
    final Tone = Online
        ? (Dark ? const Color(0xff5adfb4) : const Color(0xff007956))
        : ColorOsPalette.Muted(Dark);
    void Details() {
      if (Peer != null) unawaited(_OpenDeviceDetail(Peer, TabletDrawer: true));
    }

    return LayoutBuilder(
      builder: (Context, Bounds) {
        final Pad = Bounds.maxWidth >= 680 ? 28.0 : 20.0;
        final CoverHeight = (Bounds.maxHeight - 310).clamp(
          200.0,
          ((Bounds.maxWidth - 2 * Pad) * .5625).clamp(200.0, 630.0),
        );
        return RefreshIndicator(
          onRefresh: _Refresh,
          child: ListView(
            key: ValueKey('workbench-panel-${Peer?.Fingerprint}'),
            primary: false,
            physics: const AlwaysScrollableScrollPhysics(),
            padding: EdgeInsets.fromLTRB(Pad, 18, Pad, 20),
            children: [
              if (_Issue != null) ...[
                _NoticeBanner(Context, Accent),
                const SizedBox(height: 12),
              ],
              if (Peer == null && _Devices.isEmpty)
                _WorkbenchWelcome(Context)
              else if (Peer == null)
                Padding(
                  padding: const EdgeInsets.symmetric(vertical: 60),
                  child: Column(
                    children: [
                      Icon(
                        PaperKiteSymbols.Search,
                        color: ColorOsPalette.Muted(Dark),
                        size: 36,
                      ),
                      const SizedBox(height: 14),
                      const Text('试试其他设备名、地址或负责人'),
                      TextButton(
                        onPressed: () => _SetState(_EndBrowse),
                        child: const Text('清除搜索'),
                      ),
                    ],
                  ),
                )
              else ...[
                Row(
                  children: [
                    Expanded(
                      child: Row(
                        children: [
                          Flexible(
                            child: Text(
                              Peer.Name,
                              maxLines: 2,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                fontWeight: FontWeight.w600,
                                fontSize: 29,
                                color: Ink,
                                letterSpacing: -.4,
                              ),
                            ),
                          ),
                          const SizedBox(width: 6),
                          IconButton(
                            tooltip: '更多设备信息',
                            onPressed: Details,
                            icon: Icon(
                              PaperKiteSymbols.Ellipsis,
                              color: Ink,
                              size: 21,
                            ),
                          ),
                        ],
                      ),
                    ),
                    const SizedBox(width: 10),
                    Container(
                      width: 8,
                      height: 8,
                      decoration: BoxDecoration(
                        shape: BoxShape.circle,
                        color: Tone,
                      ),
                    ),
                    const SizedBox(width: 8),
                    Text(
                      Status,
                      style: TextStyle(
                        fontSize: 14,
                        color: Tone,
                        fontWeight: FontWeight.w500,
                      ),
                    ),
                  ],
                ),
                const SizedBox(height: 16),
                if (Online) ...[
                  _WorkbenchCover(Context, Peer, CoverHeight),
                  const SizedBox(height: 14),
                  _ResumeActions(Peer, OnArt: false),
                ] else
                  _UnavailablePanel(Context, Peer, Status, Details),
                const SizedBox(height: 16),
                _WorkbenchInfo(Context, Peer, Online, Details),
              ],
            ],
          ),
        );
      },
    );
  }

  Widget _WorkbenchCover(
    BuildContext Context,
    PairedDevice Peer,
    double Height, {
    bool WithTitle = false,
  }) {
    final Bytes = _Wallpaper(Peer);
    return Semantics(
      button: true,
      label: Peer.Name,
      child: SpringPressable(
        key: ValueKey('workbench-cover-${Peer.Fingerprint}'),
        BorderRadiusValue: 24,
        PressedScale: .984,
        OnTap: () => _LaunchCurrent(Peer, '桌面'),
        Child: ClipRRect(
          borderRadius: BorderRadius.circular(24),
          child: SizedBox(
            height: Height,
            child: Stack(
              fit: StackFit.expand,
              children: [
                DeviceWallpaper(
                  Bytes: Bytes,
                  Online: true,
                  UseAmbientFallback: true,
                ),
                const DecoratedBox(
                  decoration: BoxDecoration(
                    gradient: LinearGradient(
                      begin: Alignment.topCenter,
                      end: Alignment.bottomCenter,
                      colors: [
                        Colors.transparent,
                        Color(0x05000000),
                        Color(0xb008111d),
                      ],
                      stops: [0, .52, 1],
                    ),
                  ),
                ),
                if (WithTitle)
                  Positioned(
                    right: 12,
                    top: 12,
                    child: IconButton(
                      tooltip: '更多设备信息',
                      style: IconButton.styleFrom(
                        backgroundColor: const Color(0x66061124),
                        foregroundColor: Colors.white,
                        minimumSize: const Size.square(46),
                      ),
                      onPressed: () =>
                          _OpenDeviceDetail(Peer, TabletDrawer: true),
                      icon: const Icon(PaperKiteSymbols.Ellipsis, size: 21),
                    ),
                  ),
                Positioned(
                  left: 22,
                  right: 22,
                  bottom: 22,
                  child: Row(
                    mainAxisAlignment: MainAxisAlignment.center,
                    children: [
                      if (WithTitle)
                        Expanded(
                          child: Text(
                            Peer.Name,
                            maxLines: 2,
                            overflow: TextOverflow.ellipsis,
                            style: const TextStyle(
                              fontSize: 23,
                              color: Colors.white,
                              fontWeight: FontWeight.w600,
                            ),
                          ),
                        ),
                      if (WithTitle) const SizedBox(width: 12),
                      const Text(
                        '进入桌面',
                        style: TextStyle(
                          fontSize: 17,
                          color: Colors.white,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                      const SizedBox(width: 12),
                      const PaperKiteEnterArrow(
                        SizeValue: Size(22, 15),
                        ColorValue: Colors.white,
                      ),
                    ],
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }

  Widget _WorkbenchInfo(
    BuildContext Context,
    PairedDevice Peer,
    bool Online,
    VoidCallback Details,
  ) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Os = _Directory.HostSpecs[Peer.Fingerprint]?.Os.trim() ?? '';
    final Route = !Online
        ? '上次使用的地址'
        : !Peer.HasLan
        ? '异地连接'
        : Peer.Relay != null
        ? '局域网优先'
        : '局域网直连';
    final Seen = _Directory.For(Peer).LastSeen;
    final History =
        !Online && Seen > 0 && Seen <= DateTime.now().millisecondsSinceEpoch
        ? '上次在线  ${_When(Seen)}'
        : _ConnectionLabel(Peer);
    return LayoutBuilder(
      builder: (Context, Bounds) {
        final Two =
            Bounds.maxWidth >= MediaQuery.textScalerOf(Context).scale(490);
        return Wrap(
          spacing: 12,
          runSpacing: 10,
          children: [
            for (final (Symbol, Title, Note) in [
              (PaperKiteSymbols.Network, Route, Peer.Address),
              (
                PaperKiteSymbols.Monitor,
                Os.isEmpty ? '已配对' : '$Os  ·  已配对',
                History,
              ),
            ])
              SizedBox(
                width: Two ? (Bounds.maxWidth - 12) / 2 : Bounds.maxWidth,
                child: Material(
                  color: Dark ? const Color(0xff2c3037) : Colors.white,
                  borderRadius: BorderRadius.circular(18),
                  clipBehavior: Clip.antiAlias,
                  child: ColorOsSettingRow(
                    Symbol: Symbol,
                    Title: Title,
                    Subtitle: Note,
                    Tone: ColorOsPalette.Accent(Dark),
                    OnTap: Details,
                  ),
                ),
              ),
          ],
        );
      },
    );
  }

  Widget _UnavailablePanel(
    BuildContext Context,
    PairedDevice Peer,
    String Status,
    VoidCallback Details,
  ) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Checking = Status == '检测中';
    final Offline = Status == '离线';
    final Repair = Status == '未授权' || Status == '身份核验未通过';
    return Container(
      padding: const EdgeInsets.symmetric(horizontal: 18, vertical: 32),
      decoration: BoxDecoration(
        color: ColorOsPalette.SurfaceSubtle(Dark),
        borderRadius: BorderRadius.circular(24),
      ),
      child: Column(
        children: [
          Icon(
            Repair ? PaperKiteSymbols.ShieldCheck : PaperKiteSymbols.Monitor,
            size: 42,
            color: ColorOsPalette.Muted(Dark),
          ),
          const SizedBox(height: 14),
          Text(
            Checking
                ? '正在检测连接状态'
                : Offline
                ? '设备暂时离线'
                : '暂时无法连接',
            style: TextStyle(
              fontSize: 18,
              fontWeight: FontWeight.w600,
              color: ColorOsPalette.Ink(Dark),
            ),
          ),
          const SizedBox(height: 6),
          Text(
            Checking
                ? '确认设备在线后，即可进入桌面。'
                : Repair
                ? '请核对电脑端的身份和授权，再重新配对。'
                : Offline
                ? '确认电脑已开机，并在纸鸢中开启「本机接收」。'
                : '请核对电脑端版本、权限和连接状态。',
            textAlign: TextAlign.center,
            style: TextStyle(fontSize: 14, color: ColorOsPalette.Muted(Dark)),
          ),
          const SizedBox(height: 15),
          Wrap(
            spacing: 10,
            runSpacing: 8,
            alignment: WrapAlignment.center,
            children: [
              OutlinedButton(onPressed: Details, child: const Text('设备详情')),
              if (Repair)
                FilledButton(
                  onPressed: _Busy ? null : () => _Add(Peer.Fingerprint),
                  child: const Text('重新配对'),
                )
              else if (Offline && _Directory.For(Peer).MacAddress.isNotEmpty)
                FilledButton(
                  onPressed: _Busy ? null : () => _WakeHost(Peer),
                  child: const Text('唤醒电脑'),
                )
              else
                FilledButton(
                  onPressed: _Busy ? null : _Refresh,
                  child: const Text('刷新状态'),
                ),
            ],
          ),
        ],
      ),
    );
  }

  Widget _WorkbenchWelcome(BuildContext Context) => Column(
    crossAxisAlignment: CrossAxisAlignment.stretch,
    children: [
      ClipRRect(
        borderRadius: BorderRadius.circular(24),
        child: Stack(
          children: [
            const Positioned.fill(
              child: DeviceWallpaper(
                Bytes: null,
                Online: true,
                UseAmbientFallback: true,
              ),
            ),
            const Positioned.fill(
              child: DecoratedBox(
                decoration: BoxDecoration(
                  gradient: LinearGradient(
                    begin: Alignment.topCenter,
                    end: Alignment.bottomCenter,
                    colors: [Color(0x10091831), Color(0xdd091831)],
                  ),
                ),
              ),
            ),
            Padding(
              padding: const EdgeInsets.fromLTRB(22, 102, 22, 24),
              child: _ResumeTitle(null, false, null),
            ),
          ],
        ),
      ),
      const SizedBox(height: 18),
      _SetupOptions(Context),
    ],
  );
}
