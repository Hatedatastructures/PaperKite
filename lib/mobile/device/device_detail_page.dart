import 'dart:async';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import '../core/device_directory.dart';
import '../core/mobile_pairing.dart';
import '../core/native_bridges.dart';

part 'device_actions_panel.dart';
part 'device_hero_header.dart';
part 'device_specs_section.dart';

/// 手机详情页与平板抽屉共用。先显示连接信息，硬件规格和指纹在展开时构建。
class DeviceDetailPage extends StatefulWidget {
  const DeviceDetailPage({
    super.key,
    required this.Peer,
    required this.Labels,
    required this.Online,
    this.StatusRevision,
    this.ReadStatus,
    this.ReadThumbnail,
    this.ReadOnline,
    this.Thumbnail,
    this.Specs,
    this.OnRefreshSpecs,
    required this.OnOpenMode,
    required this.OnWake,
    required this.OnEditLabels,
    required this.OnRemove,
    this.Embedded = false,
    this.OnClose,
  });

  final PairedDevice Peer;
  final DeviceLabels Labels;
  final bool Online;
  final ValueListenable<int>? StatusRevision;
  final String Function()? ReadStatus;
  final Uint8List? Function()? ReadThumbnail;
  final bool Function()? ReadOnline;
  final Uint8List? Thumbnail;
  final HostHardwareInfo? Specs;
  final Future<HostHardwareInfo?> Function()? OnRefreshSpecs;
  final ValueChanged<String> OnOpenMode;
  final Future<void> Function() OnWake;
  final Future<DeviceLabels?> Function() OnEditLabels;
  final Future<bool> Function() OnRemove;
  final bool Embedded;
  final VoidCallback? OnClose;

  @override
  State<DeviceDetailPage> createState() => _DeviceDetailPageState();
}

typedef _DeviceView = ({bool Online, String Status, Uint8List? Thumbnail});

class _DeviceDetailPageState extends State<DeviceDetailPage> {
  late DeviceLabels _Labels;
  late _DeviceView _View;
  HostHardwareInfo? _Specs;
  bool _LoadingSpecs = false;
  bool _DetailsExpanded = false;
  bool _Copied = false;
  Timer? _CopyReset;
  int _Visit = 0;

  bool get _Online => _View.Online;
  bool _Current(int Visit) => mounted && Visit == _Visit;

  _DeviceView _ReadView(bool Fallback) {
    final Online = widget.ReadOnline?.call() ?? Fallback;
    return (
      Online: Online,
      Status: widget.ReadStatus?.call() ?? (Online ? '在线' : '离线'),
      Thumbnail: widget.ReadThumbnail == null
          ? widget.Thumbnail
          : widget.ReadThumbnail!(),
    );
  }

  void _SelectPeer() {
    _Visit++;
    _CopyReset?.cancel();
    _Labels = widget.Labels;
    _View = _ReadView(widget.Online);
    _Specs = widget.Specs;
    _LoadingSpecs = _DetailsExpanded = _Copied = false;
    if (_Online) unawaited(_RefreshSpecs(Silent: true));
  }

  @override
  void initState() {
    super.initState();
    _SelectPeer();
    widget.StatusRevision?.addListener(_SyncLiveOnline);
  }

  @override
  void didUpdateWidget(DeviceDetailPage Old) {
    super.didUpdateWidget(Old);
    if (Old.StatusRevision != widget.StatusRevision) {
      Old.StatusRevision?.removeListener(_SyncLiveOnline);
      widget.StatusRevision?.addListener(_SyncLiveOnline);
    }
    if (Old.Peer.Fingerprint != widget.Peer.Fingerprint) {
      _SelectPeer();
      return;
    }
    _Labels = widget.Labels;
    if (!(_Specs?.HasAny ?? false)) _Specs = widget.Specs ?? _Specs;
    final WasOnline = _Online;
    _View = _ReadView(Old.Online == widget.Online ? WasOnline : widget.Online);
    if (!WasOnline && _Online && !(_Specs?.HasAny ?? false)) {
      unawaited(_RefreshSpecs(Silent: true));
    }
  }

  @override
  void dispose() {
    _CopyReset?.cancel();
    widget.StatusRevision?.removeListener(_SyncLiveOnline);
    super.dispose();
  }

  void _Dismiss() {
    if (widget.Embedded) {
      widget.OnClose?.call();
    } else {
      Navigator.maybePop(context);
    }
  }

  void _SyncLiveOnline() {
    if (!mounted) return;
    final Next = _ReadView(_Online);
    // 目录级通知可能只影响其他设备。缩略图按发布的字节数组身份比较。
    if (Next == _View) return;
    final Refresh = Next.Online && !_Online && !(_Specs?.HasAny ?? false);
    setState(() => _View = Next);
    if (Refresh) unawaited(_RefreshSpecs(Silent: true));
  }

  Future<void> _RefreshSpecs({bool Silent = false}) async {
    final Fetch = widget.OnRefreshSpecs;
    if (Fetch == null || _LoadingSpecs) return;
    final Visit = _Visit;
    _LoadingSpecs = true;
    if (!Silent) setState(() {});
    try {
      final Result = await Fetch();
      if (!_Current(Visit)) return;
      if (Result != null && Result.HasAny) {
        _Specs = Result;
        _View = _ReadView(true);
      }
    } catch (_) {
      // 保留已有规格，允许当前设备下次刷新。
    } finally {
      if (_Current(Visit)) setState(() => _LoadingSpecs = false);
    }
  }

  void _ToggleDetails() {
    HapticCue.Detent();
    setState(() => _DetailsExpanded = !_DetailsExpanded);
  }

  Future<void> _CopyFingerprint() async {
    final Visit = _Visit;
    await Clipboard.setData(ClipboardData(text: widget.Peer.Fingerprint));
    if (!_Current(Visit)) return;
    HapticCue.Confirm();
    _CopyReset?.cancel();
    setState(() => _Copied = true);
    _CopyReset = Timer(const Duration(seconds: 2), () {
      if (_Current(Visit)) setState(() => _Copied = false);
    });
  }

  Future<void> _Edit() async {
    final Visit = _Visit;
    final Updated = await widget.OnEditLabels();
    if (Updated != null && _Current(Visit)) setState(() => _Labels = Updated);
  }

  Future<void> _Remove() async {
    final Visit = _Visit;
    if (await widget.OnRemove() && _Current(Visit)) _Dismiss();
  }

  Future<void> _ShowMoreSheet() => _ShowDeviceMoreSheet(
    Context: context,
    Labels: _Labels,
    OnWake: widget.OnWake,
    OnEdit: _Edit,
    OnRemove: _Remove,
  );

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Surface = ColorOsPalette.Surface(Dark);
    final Subtle = ColorOsPalette.SurfaceSubtle(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);

    final Mint = ColorOsPalette.AccentMint(Dark);
    final HeroSubtitle = (_Specs?.Os.isNotEmpty ?? false)
        ? _Specs!.Os
        : ((_Specs?.Uptime.isNotEmpty ?? false)
              ? 'Windows · 已运行 ${_Specs!.Uptime}'
              : 'Windows');

    final IdentityBlock = Padding(
      padding: const EdgeInsets.fromLTRB(4, 0, 4, 10),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.start,
        children: [
          Text(
            widget.Peer.Name,
            maxLines: 1,
            overflow: TextOverflow.ellipsis,
            style: TextStyle(
              fontSize: 25,
              fontWeight: FontWeight.w700,
              color: Ink,
              letterSpacing: -0.45,
            ),
          ),
          const SizedBox(height: 5),
          Row(
            children: [
              Container(
                width: 7,
                height: 7,
                decoration: BoxDecoration(
                  shape: BoxShape.circle,
                  color: _Online ? Mint : Muted,
                  boxShadow: _Online
                      ? [
                          BoxShadow(
                            color: Mint.withValues(alpha: 0.72),
                            blurRadius: 6,
                          ),
                        ]
                      : null,
                ),
              ),
              const SizedBox(width: 6),
              Text(
                _View.Status,
                style: TextStyle(
                  fontSize: 13,
                  fontWeight: FontWeight.w600,
                  color: _Online ? Mint : Muted,
                ),
              ),
              Text(
                '  |  ',
                style: TextStyle(
                  fontSize: 12,
                  color: ColorOsPalette.Tertiary(Dark),
                ),
              ),
              Expanded(
                child: Text(
                  HeroSubtitle,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: TextStyle(fontSize: 13, color: Muted),
                ),
              ),
            ],
          ),
        ],
      ),
    );

    void LaunchDesktop() {
      HapticCue.Confirm();
      _Dismiss();
      widget.OnOpenMode('桌面');
    }

    final Window = MediaQuery.sizeOf(Context);
    final Compact =
        !widget.Embedded && Window.width >= 600 && Window.height < 460;
    final ActionsPanel = _DeviceActionsPanel(
      Surface: Surface,
      Subtle: Subtle,
      Ink: Ink,
      Accent: Accent,
      OnOpenMode: (Mode) {
        _Dismiss();
        widget.OnOpenMode(Mode);
      },
    );
    final PreviewStage = _DeviceHeroHeader(
      Online: _Online,
      Thumbnail: _View.Thumbnail,
      OnTapPreview: !_Online ? null : LaunchDesktop,
    );
    final Hero = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        IdentityBlock,
        PreviewStage,
        if (!Compact) ...[const SizedBox(height: 14), ActionsPanel],
      ],
    );
    final PrimaryCta = Padding(
      padding: const EdgeInsets.only(top: 12),
      child: SpringPressable(
        OnTap: LaunchDesktop,
        PressedScale: 0.96,
        BorderRadiusValue: 999,
        Child: LuminousPrimaryButton(
          Label: '进入远程桌面',
          Height: 48,
          Tone: Accent,
          FontSize: 15,
          Trailing: const PaperKiteEnterArrow(
            ColorValue: Colors.white,
            SizeValue: Size(15, 10),
          ),
          OnPressed: LaunchDesktop,
        ),
      ),
    );
    final Info = _InfoCards(Dark);
    final ContentList = ListView(
      padding: EdgeInsets.fromLTRB(
        18,
        widget.Embedded ? 4 : 8,
        18,
        widget.Embedded ? 22 : 28,
      ),
      children: [
        if (Compact)
          Row(
            crossAxisAlignment: CrossAxisAlignment.start,
            children: [
              Expanded(child: Hero),
              const SizedBox(width: 16),
              Expanded(
                child: Column(
                  crossAxisAlignment: CrossAxisAlignment.stretch,
                  children: [
                    ActionsPanel,
                    PrimaryCta,
                    const SizedBox(height: 14),
                    ...Info,
                  ],
                ),
              ),
            ],
          )
        else ...[
          Hero,
          const SizedBox(height: 12),
          ...Info,
          PrimaryCta,
        ],
      ],
    );

    if (widget.Embedded) {
      return Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(16, 14, 14, 8),
            child: Row(
              children: [
                SpringPressable(
                  OnTap: _Dismiss,
                  PressedScale: 0.92,
                  BorderRadiusValue: 999,
                  Child: Tooltip(
                    message: '关闭',
                    child: LuminousSurface(
                      MaterialKind: LuminousMaterial.TopBarButton,
                      EnableBlur: false,
                      Height: 36,
                      RadiusValue: 999,
                      Weight: 2.0,
                      Padding: const EdgeInsets.symmetric(horizontal: 16),
                      Child: Center(
                        child: Text(
                          '关闭',
                          style: TextStyle(
                            fontSize: 13.5,
                            fontWeight: FontWeight.w600,
                            color: Ink,
                          ),
                        ),
                      ),
                    ),
                  ),
                ),
                const Spacer(),
                GlassCircleAction(
                  Symbol: PaperKiteSymbols.Ellipsis,
                  TooltipText: '更多操作',
                  EnableBlur: false,
                  OnPressed: _ShowMoreSheet,
                ),
              ],
            ),
          ),
          Expanded(child: ContentList),
        ],
      );
    }

    return ColorOsBackdrop(
      Child: Scaffold(
        backgroundColor: Colors.transparent,
        appBar: MobilePageBar(
          Context,
          const Text('设备详情'),
          OnBack: _Dismiss,
          Actions: [
            Padding(
              padding: const EdgeInsets.only(right: 12),
              child: GlassCircleAction(
                Glyph: ColorOsGlyph.More,
                TooltipText: '更多操作',
                OnPressed: _ShowMoreSheet,
              ),
            ),
          ],
        ),
        body: SafeArea(
          child: Center(
            child: ConstrainedBox(
              constraints: BoxConstraints(maxWidth: Compact ? 920 : 640),
              child: ContentList,
            ),
          ),
        ),
      ),
    );
  }
}
