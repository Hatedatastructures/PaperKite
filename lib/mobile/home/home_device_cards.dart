part of 'mobile_home.dart';

extension _HomeDeviceCards on _MobileHomeState {
  Widget _SetupOptions(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Scale = MediaQuery.textScalerOf(Context).scale(1);

    final AccountBento = _ConnectivityBentoCard(
      Symbol: PaperKiteSymbols.User,
      Tone: Mint,
      Title: '同账号直连',
      Subtitle: _AccountTag.isNotEmpty ? '已登录 $_AccountName' : '同局域网免批准自动发现',
      OnTap: _Busy ? null : _SaveAccountName,
    );
    final ReceiveBento = PhoneHostChannel.Supported
        ? _ConnectivityBentoCard(
            Symbol: PaperKiteSymbols.Inbox,
            Tone: Accent,
            Title: '让电脑远控本机',
            Subtitle: '开启接收与局域网共享策略',
            OnTap: () => _ShowDetail(const PhoneHostPage()),
          )
        : _ConnectivityBentoCard(
            Symbol: PaperKiteSymbols.ShieldCheck,
            Tone: Accent,
            Title: '端到端身份校验',
            Subtitle: '查看本机 TLS 证书指纹',
            OnTap: _Identity == null
                ? null
                : () => Navigator.push(
                    Context,
                    ColorOsPageRoute(
                      (_) => FingerprintPage(Identity: _Identity!),
                    ),
                  ),
          );

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        LayoutBuilder(
          builder: (Context, Bounds) {
            if (Bounds.maxWidth < 340 * Scale) {
              return Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  AccountBento,
                  const SizedBox(height: 10),
                  ReceiveBento,
                ],
              );
            }
            return IntrinsicHeight(
              child: Row(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  Expanded(child: AccountBento),
                  const SizedBox(width: 12),
                  Expanded(child: ReceiveBento),
                ],
              ),
            );
          },
        ),
      ],
    );
  }

  /// 平板单台在线电脑：紧凑横向两段式 `R=20dp` 白卡（约 180dp 高，零冗余信息）。
  Widget _OnlineFeatureCard(
    BuildContext Context,
    PairedDevice Peer, {
    required bool TabletDrawer,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Specs = _Directory.HostSpecs[Peer.Fingerprint];
    final OsText = Specs?.Os.trim() ?? '';

    void OpenDetails() =>
        unawaited(_OpenDeviceDetail(Peer, TabletDrawer: TabletDrawer));
    void EnterDesktop() {
      HapticCue.Confirm();
      _Open(Peer, '桌面');
    }

    const InnerShape = ColorOsSquircleShape(RadiusValue: 14, Weight: 2.5);
    final WallpaperBox = GestureDetector(
      behavior: HitTestBehavior.opaque,
      onTap: EnterDesktop,
      child: ClipPath(
        clipper: const ShapeBorderClipper(shape: InnerShape),
        child: AspectRatio(
          aspectRatio: 16 / 10,
          child: Stack(
            fit: StackFit.expand,
            children: [
              DeviceWallpaper(
                Bytes: _Wallpaper(Peer),
                Online: true,
                UseAmbientFallback: true,
              ),
              Positioned(
                left: 10,
                top: 10,
                child: ColorOsFluidBadge(
                  Label: '在线',
                  DotColor: Mint,
                  Compact: true,
                ),
              ),
            ],
          ),
        ),
      ),
    );

    final Buttons = Row(
      children: [
        Expanded(
          child: SpringPressable(
            OnTap: () => _ShowQuickToolsSheet(Peer),
            PressedScale: 0.95,
            BorderRadiusValue: 999,
            Child: LuminousSurface(
              MaterialKind: LuminousMaterial.SecondaryCapsule,
              Height: 42,
              RadiusValue: 999,
              Weight: 2.0,
              EnableBlur: false,
              Padding: const EdgeInsets.symmetric(horizontal: 12),
              Child: Center(
                child: Text(
                  '工具',
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 14,
                    fontWeight: FontWeight.w600,
                    color: Ink,
                  ),
                ),
              ),
            ),
          ),
        ),
        const SizedBox(width: 10),
        Expanded(
          flex: 2,
          child: SpringPressable(
            OnTap: EnterDesktop,
            PressedScale: 0.96,
            BorderRadiusValue: 999,
            Child: LuminousPrimaryButton(
              Label: '进入桌面',
              Height: 42,
              Tone: Accent,
              FontSize: 14,
              Trailing: const PaperKiteEnterArrow(
                ColorValue: Colors.white,
                SizeValue: Size(13, 9),
              ),
              OnPressed: EnterDesktop,
            ),
          ),
        ),
      ],
    );

    return LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.all(12),
      Margin: EdgeInsets.zero,
      Child: LayoutBuilder(
        builder: (Context, Bounds) {
          final Scale = MediaQuery.textScalerOf(Context).scale(1);
          final StackVertically = Bounds.maxWidth < 500 * Scale || Scale > 1.25;
          final InfoPane = Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            mainAxisAlignment: MainAxisAlignment.spaceBetween,
            mainAxisSize: StackVertically ? MainAxisSize.min : MainAxisSize.max,
            children: [
              Row(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Expanded(
                    child: InkWell(
                      borderRadius: BorderRadius.circular(10),
                      onTap: OpenDetails,
                      child: Column(
                        crossAxisAlignment: CrossAxisAlignment.start,
                        children: [
                          Text(
                            Peer.Name,
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              fontSize: 20,
                              fontWeight: FontWeight.w600,
                              color: Ink,
                              letterSpacing: -0.3,
                            ),
                          ),
                          const SizedBox(height: 4),
                          Text(
                            OsText.isEmpty
                                ? Peer.Address
                                : '${Peer.Address} · $OsText',
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              fontSize: 13,
                              color: Muted,
                              fontFeatures: const [
                                FontFeature.tabularFigures(),
                              ],
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
                  Tooltip(
                    message: '设备详情',
                    child: SpringPressable(
                      OnTap: OpenDetails,
                      PressedScale: 0.90,
                      BorderRadiusValue: 999,
                      Child: LuminousSurface(
                        MaterialKind: LuminousMaterial.TopBarButton,
                        Width: 36,
                        Height: 36,
                        RadiusValue: 999,
                        Weight: 2.0,
                        EnableBlur: false,
                        Child: Center(
                          child: Icon(
                            PaperKiteSymbols.Ellipsis,
                            color: Muted,
                            size: 18,
                          ),
                        ),
                      ),
                    ),
                  ),
                ],
              ),
              SizedBox(height: StackVertically ? 14 : 20),
              Buttons,
            ],
          );

          if (StackVertically) {
            return Column(
              crossAxisAlignment: CrossAxisAlignment.stretch,
              children: [
                WallpaperBox,
                const SizedBox(height: 12),
                Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 4),
                  child: InfoPane,
                ),
              ],
            );
          }
          return Row(
            crossAxisAlignment: CrossAxisAlignment.center,
            children: [
              Expanded(flex: 44, child: WallpaperBox),
              const SizedBox(width: 16),
              Expanded(
                flex: 56,
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(0, 2, 4, 2),
                  child: InfoPane,
                ),
              ),
            ],
          );
        },
      ),
    );
  }

  /// 平板多台在线电脑：紧凑 2~3 列 `R=20dp` 实时壁纸卡片。
  Widget _OnlineGridCard(BuildContext Context, PairedDevice Peer) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);

    void OpenDetails() =>
        unawaited(_OpenDeviceDetail(Peer, TabletDrawer: true));
    void EnterDesktop() {
      HapticCue.Confirm();
      _Open(Peer, '桌面');
    }

    const InnerShape = ColorOsSquircleShape(RadiusValue: 14, Weight: 2.5);
    return LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.all(8),
      Margin: EdgeInsets.zero,
      OnTap: OpenDetails,
      Child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          GestureDetector(
            onTap: EnterDesktop,
            child: ClipPath(
              clipper: const ShapeBorderClipper(shape: InnerShape),
              child: AspectRatio(
                aspectRatio: 16 / 10,
                child: Stack(
                  fit: StackFit.expand,
                  children: [
                    DeviceWallpaper(
                      Bytes: _Wallpaper(Peer),
                      Online: true,
                      UseAmbientFallback: true,
                    ),
                    Positioned(
                      left: 8,
                      top: 8,
                      child: ColorOsFluidBadge(
                        Label: '在线',
                        DotColor: Mint,
                        Compact: true,
                      ),
                    ),
                  ],
                ),
              ),
            ),
          ),
          Padding(
            padding: const EdgeInsets.fromLTRB(6, 10, 4, 4),
            child: Row(
              children: [
                Expanded(
                  child: Column(
                    crossAxisAlignment: CrossAxisAlignment.start,
                    children: [
                      Text(
                        Peer.Name,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 15.5,
                          fontWeight: FontWeight.w600,
                          color: Ink,
                        ),
                      ),
                      const SizedBox(height: 2),
                      Text(
                        Peer.Address,
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 12.5,
                          color: Muted,
                          fontFeatures: const [FontFeature.tabularFigures()],
                        ),
                      ),
                    ],
                  ),
                ),
                const SizedBox(width: 8),
                SizedBox(
                  height: 32,
                  child: FilledButton(
                    style: FilledButton.styleFrom(
                      elevation: 0,
                      backgroundColor: Accent,
                      foregroundColor: Colors.white,
                      minimumSize: const Size(52, 32),
                      padding: const EdgeInsets.symmetric(horizontal: 14),
                      shape: const StadiumBorder(),
                      textStyle: const TextStyle(
                        fontSize: 12.5,
                        fontWeight: FontWeight.w600,
                      ),
                    ),
                    onPressed: EnterDesktop,
                    child: const Text('连接'),
                  ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }

  /// 手机在线电脑：紧凑单列 `R=20dp` 横向卡片（`84×56` 缩略图 + `连接` 胶囊）。
  Widget _OnlinePhoneCard(BuildContext Context, PairedDevice Peer) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);

    void OpenDetails() =>
        unawaited(_OpenDeviceDetail(Peer, TabletDrawer: false));
    void EnterDesktop() {
      HapticCue.Confirm();
      _Open(Peer, '桌面');
    }

    const ThumbShape = ColorOsSquircleShape(RadiusValue: 12, Weight: 2.5);
    return LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.all(10),
      Margin: EdgeInsets.zero,
      OnTap: OpenDetails,
      Child: Row(
        children: [
          GestureDetector(
            onTap: EnterDesktop,
            child: ClipPath(
              clipper: const ShapeBorderClipper(shape: ThumbShape),
              child: SizedBox(
                width: 84,
                height: 56,
                child: DeviceWallpaper(
                  Bytes: _Wallpaper(Peer),
                  Online: true,
                  UseAmbientFallback: true,
                ),
              ),
            ),
          ),
          const SizedBox(width: 12),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              children: [
                Text(
                  Peer.Name,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 15.5,
                    fontWeight: FontWeight.w600,
                    color: Ink,
                  ),
                ),
                const SizedBox(height: 3),
                Row(
                  children: [
                    Container(
                      width: 6,
                      height: 6,
                      decoration: BoxDecoration(
                        shape: BoxShape.circle,
                        color: Mint,
                      ),
                    ),
                    const SizedBox(width: 5),
                    Expanded(
                      child: Text(
                        '在线 · ${Peer.Address}',
                        maxLines: 1,
                        overflow: TextOverflow.ellipsis,
                        style: TextStyle(
                          fontSize: 12.5,
                          color: Muted,
                          fontFeatures: const [FontFeature.tabularFigures()],
                        ),
                      ),
                    ),
                  ],
                ),
              ],
            ),
          ),
          const SizedBox(width: 8),
          SizedBox(
            height: 32,
            child: FilledButton(
              style: FilledButton.styleFrom(
                elevation: 0,
                backgroundColor: Accent,
                foregroundColor: Colors.white,
                minimumSize: const Size(52, 32),
                padding: const EdgeInsets.symmetric(horizontal: 14),
                shape: const StadiumBorder(),
                textStyle: const TextStyle(
                  fontSize: 12.5,
                  fontWeight: FontWeight.w600,
                ),
              ),
              onPressed: EnterDesktop,
              child: const Text('连接'),
            ),
          ),
        ],
      ),
    );
  }

  /// 紧凑设备目录卡片：零方框图标，无缩略图用裸 22dp 线性图标，有缩略图用 `52×36` `R=8dp` 预览。
  Widget _CompactDeviceTile(
    BuildContext Context,
    PairedDevice Peer, {
    required bool Tablet,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Status = _Directory.DisplayStatus(Peer.Fingerprint);
    final Online = Status == '在线';
    final Owner = _Directory.For(Peer).Owner;
    final ThumbBytes = _Wallpaper(Peer);

    const MiniShape = ColorOsSquircleShape(RadiusValue: 10, Weight: 2.5);
    final Leading = ThumbBytes != null
        ? SizedBox(
            width: 52,
            height: 36,
            child: ClipPath(
              clipper: const ShapeBorderClipper(shape: MiniShape),
              child: DeviceWallpaper(Bytes: ThumbBytes, Online: Online),
            ),
          )
        : SizedBox(
            width: 28,
            child: Center(
              child: Icon(
                PaperKiteSymbols.Monitor,
                size: 22,
                color: Online ? Accent : Muted,
              ),
            ),
          );

    return LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.fromLTRB(14, 13, 12, 13),
      Margin: EdgeInsets.zero,
      OnTap: () => Online
          ? _ChoosePeer(Peer)
          : unawaited(_OpenDeviceDetail(Peer, TabletDrawer: Tablet)),
      Child: Row(
        children: [
          Leading,
          const SizedBox(width: 12),
          Expanded(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: [
                Text(
                  Peer.Name,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 15.5,
                    fontWeight: FontWeight.w600,
                    color: Online ? Ink : Ink.withValues(alpha: 0.85),
                  ),
                ),
                const SizedBox(height: 2),
                Text(
                  Owner.isEmpty ? Peer.Address : '${Peer.Address} · $Owner',
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(
                    fontSize: 12.5,
                    color: Muted,
                    fontFeatures: const [FontFeature.tabularFigures()],
                  ),
                ),
              ],
            ),
          ),
          const SizedBox(width: 8),
          Text(
            Status,
            style: TextStyle(
              fontSize: 12,
              color: Online
                  ? ColorOsPalette.AccentMint(Dark)
                  : ColorOsPalette.SecondaryVariant(Dark),
            ),
          ),
          const SizedBox(width: 4),
          Icon(
            PaperKiteSymbols.ChevronRight,
            size: 16,
            color: ColorOsPalette.Tertiary(Dark),
          ),
        ],
      ),
    );
  }

  /// 「全部设备」单台在线卡片的快速工具浮窗。
  Future<void> _ShowQuickToolsSheet(PairedDevice Peer) async {
    final Dark = Theme.of(context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Violet = ColorOsPalette.AccentViolet(Dark);
    final Amber = ColorOsPalette.AccentAmber(Dark);
    final Tools = [
      ('只看', '观看模式', '只浏览画面，不发送键鼠操作', PaperKiteSymbols.Eye, Accent),
      (
        '副屏',
        '无线副屏',
        '将此设备作为电脑的扩展屏幕',
        PaperKiteSymbols.PictureInPicture2,
        Violet,
      ),
      ('文件', '文件', '收发电脑文件与管理传输队列', PaperKiteSymbols.FolderOpen, Amber),
      ('终端', '终端', '打开远程交互命令行会话', PaperKiteSymbols.SquareTerminal, Mint),
    ];
    final Mode = await showModalBottomSheet<String>(
      context: context,
      useSafeArea: true,
      isScrollControlled: true,
      backgroundColor: Colors.transparent,
      builder: (Sheet) => SafeArea(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(14, 0, 14, 16),
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 460),
            child: Material(
              color: ColorOsPalette.SurfaceElevated(Dark),
              shape: const ColorOsSquircleShape(RadiusValue: 30, Weight: 3.0),
              clipBehavior: Clip.antiAlias,
              child: Padding(
                padding: const EdgeInsets.fromLTRB(16, 18, 16, 16),
                child: Column(
                  mainAxisSize: MainAxisSize.min,
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    Padding(
                      padding: const EdgeInsets.fromLTRB(6, 0, 6, 12),
                      child: Text(
                        '${Peer.Name} · 工具',
                        style: TextStyle(
                          fontSize: 18,
                          fontWeight: FontWeight.w600,
                          color: ColorOsPalette.Ink(Dark),
                        ),
                      ),
                    ),
                    for (var I = 0; I < Tools.length; ++I) ...[
                      if (I > 0)
                        Divider(
                          height: 0.5,
                          thickness: 0.5,
                          indent: 48,
                          endIndent: 8,
                          color: ColorOsPalette.Hairline(Dark),
                        ),
                      ColorOsSettingRow(
                        Symbol: Tools[I].$4,
                        Tone: Tools[I].$5,
                        Title: Tools[I].$2,
                        Subtitle: Tools[I].$3,
                        OnTap: () => Navigator.pop(Sheet, Tools[I].$1),
                      ),
                    ],
                  ],
                ),
              ),
            ),
          ),
        ),
      ),
    );
    if (mounted && Mode != null) {
      HapticCue.Confirm();
      _Open(Peer, Mode);
    }
  }
}

/// 官方 ColorOS 17 `09_privacy_ui.jpg` 风格双列功能卡：
/// `R=22dp` 海石卡片 + 裸 24dp 彩色图标 + 右上角极淡 `>` + 16sp 半粗标题 + 13sp 简介。
class _ConnectivityBentoCard extends StatelessWidget {
  const _ConnectivityBentoCard({
    required this.Symbol,
    required this.Tone,
    required this.Title,
    required this.Subtitle,
    required this.OnTap,
  });

  final IconData Symbol;
  final Color Tone;
  final String Title;
  final String Subtitle;
  final VoidCallback? OnTap;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    return LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.all(18),
      Margin: EdgeInsets.zero,
      OnTap: OnTap,
      Child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        mainAxisSize: MainAxisSize.min,
        children: [
          Row(
            children: [
              Icon(Symbol, size: 24, color: Tone),
              const Spacer(),
              Icon(
                PaperKiteSymbols.ChevronRight,
                size: 15,
                color: ColorOsPalette.Tertiary(Dark),
              ),
            ],
          ),
          const SizedBox(height: 14),
          Text(
            Title,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              fontSize: 16,
              fontWeight: FontWeight.w600,
              color: Ink,
            ),
          ),
          const SizedBox(height: 4),
          Text(
            Subtitle,
            maxLines: 2,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(fontSize: 13, height: 1.38, color: Muted),
          ),
        ],
      ),
    );
  }
}
