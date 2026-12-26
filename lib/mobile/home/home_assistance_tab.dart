part of 'mobile_home.dart';

extension _HomeAssistanceTab on _MobileHomeState {
  /// 远程协助真实连接逻辑：支持 LR1/LR2 添加码、8 位中继码或匹配已配对主机 IP/名称直接进入远控。
  Future<void> _SubmitAssist() async {
    if (_AssistBusy || _Busy || _Identity == null) return;
    final Input = _AssistCode.text.trim();
    if (Input.isEmpty) {
      HapticCue.ErrorReject();
      _SetState(() => _Issue = '请输入对方电脑生成的添加码、8 位中继码或主机 IP。');
      return;
    }
    const Mode = '桌面';

    final Matched = _Devices.where(
      (D) =>
          D.Address.toLowerCase() == Input.toLowerCase() ||
          D.Name.toLowerCase() == Input.toLowerCase(),
    ).toList();
    if (Matched.isNotEmpty) {
      await _ConfirmAssist(Matched, Mode);
      return;
    }

    _SetState(() {
      _AssistBusy = true;
      _Issue = '正在核验对方设备并建立安全连接…';
    });
    _AssistAttempt?.Cancel();
    final Attempt = _AssistAttempt = MobilePairing();
    try {
      void UpdateStatus(String Msg) {
        _SetState(() => _Issue = Msg);
      }

      late final PairedDevice Peer;
      if (RegExp(r'^\d{8}$').hasMatch(Input)) {
        if (_Relay == null) {
          throw const MobileIssue('使用 8 位中继码前，请先在「我的 → 自建中继服务」登记中继。');
        }
        Peer = await Attempt.Redeem(Input, _Relay!, _Identity!, UpdateStatus);
      } else if (Input.startsWith('LR1:') || Input.startsWith('LR2:')) {
        final Code = LanPairCode.Parse(Input);
        Peer = await Attempt.Pair(
          Code,
          _Identity!,
          UpdateStatus,
          Relay: _Relay,
        );
      } else {
        throw const MobileIssue(
          '未找到该已配对设备。请在电脑端「本机接收」复制完整添加码（LR1:/LR2: 或 8 位码）或点击扫码。',
        );
      }

      if (!mounted) return;
      final Merged = Peer.Merge(
        _Devices.where(
          (Other) => Other.Fingerprint == Peer.Fingerprint,
        ).firstOrNull,
      );
      await _Save([
        Merged,
        ..._Devices.where((Other) => Other.Fingerprint != Peer.Fingerprint),
      ]);
      if (!mounted || !identical(_AssistAttempt, Attempt)) return;
      _AssistCode.clear();
      _SetState(() => _Issue = null);
      HapticCue.Grab();
      await _ConfirmAssist([Merged], Mode);
    } catch (Error) {
      HapticCue.ErrorReject();
      _SetState(() => _Issue = ConnectionMessage(Error));
    } finally {
      if (identical(_AssistAttempt, Attempt)) _AssistAttempt = null;
      _SetState(() => _AssistBusy = false);
    }
  }

  PairedDevice? get _LastConnected =>
      _Devices.where((D) => D.Fingerprint == _Recent.Peer).firstOrNull;

  Future<void> _ConfirmAssist(List<PairedDevice> Targets, String Mode) async {
    if (!mounted || _Confirming || _DesktopOpen) return;
    _Confirming = true;
    FocusManager.instance.primaryFocus?.unfocus();
    try {
      final Id = await showModalBottomSheet<String>(
        context: context,
        useSafeArea: true,
        backgroundColor: Colors.transparent,
        isScrollControlled: true,
        builder: (Sheet) {
          final Dark = Theme.of(Sheet).brightness == Brightness.dark;
          return SafeArea(
            child: Padding(
              padding: const EdgeInsets.fromLTRB(14, 0, 14, 16),
              child: Material(
                color: ColorOsPalette.SurfaceElevated(Dark),
                shape: const ColorOsSquircleShape(RadiusValue: 30, Weight: 3.0),
                clipBehavior: Clip.antiAlias,
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(12, 18, 12, 14),
                  child: ListView(
                    shrinkWrap: true,
                    children: [
                      Padding(
                        padding: const EdgeInsets.fromLTRB(10, 0, 10, 10),
                        child: Text(
                          Targets.length > 1 ? '选择要连接的电脑' : '确认连接 · $Mode',
                          style: TextStyle(
                            fontSize: 18,
                            fontWeight: FontWeight.w600,
                            color: ColorOsPalette.Ink(Dark),
                          ),
                        ),
                      ),
                      for (final Peer in Targets)
                        ListTile(
                          leading: const Icon(PaperKiteSymbols.Monitor),
                          title: Text(Peer.Name),
                          subtitle: Text(
                            '${Peer.Address}:${Peer.Port} · ${_Directory.DisplayStatus(Peer.Fingerprint)}\n${Peer.Fingerprint}',
                          ),
                          trailing: const Icon(
                            PaperKiteSymbols.ChevronRight,
                            size: 16,
                          ),
                          onTap: () => Navigator.pop(Sheet, Peer.Fingerprint),
                        ),
                    ],
                  ),
                ),
              ),
            ),
          );
        },
      );
      if (!mounted || Id == null) return;
      final Peer = _Devices.where((D) => D.Fingerprint == Id).firstOrNull;
      if (Peer != null) _Open(Peer, Mode);
    } finally {
      _Confirming = false;
    }
  }

  void _ConnectRecent() {
    final Recent = _LastConnected;
    if (Recent == null) {
      _SetState(() => _Issue = '暂无最近连接记录，请先添加或扫码配对电脑。');
      return;
    }
    HapticCue.Grab();
    unawaited(_ConfirmAssist([Recent], _Recent.Task ?? '桌面'));
  }

  // ================= TAB 2：远程协助（官方 ColorOS 17 `R=20dp` 纯白卡 + 双胶囊按钮 + `设备互联` 双列卡片） =================
  Widget _AssistTab(
    BuildContext Context, {
    bool IsWide = false,
    bool IsMedium = false,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final HorizontalPad = IsWide ? 24.0 : (IsMedium ? 24.0 : 16.0);
    final RecentPeer = _LastConnected;
    final Scale = MediaQuery.textScalerOf(Context).scale(1);

    final MainCard = LuminousGlassCard(
      Radius: 22,
      Padding: const EdgeInsets.fromLTRB(20, 20, 20, 14),
      Margin: EdgeInsets.zero,
      Child: ValueListenableBuilder<TextEditingValue>(
        valueListenable: _AssistCode,
        builder: (Context, Value, _) {
          final Ready = Value.text.trim().isNotEmpty && !_AssistBusy && !_Busy;
          return Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Text(
                '连接伙伴电脑',
                style: TextStyle(
                  fontSize: 17,
                  fontWeight: FontWeight.w600,
                  color: Ink,
                ),
              ),
              const SizedBox(height: 4),
              Text(
                '输入添加码、8 位中继码，或已配对电脑名与 IP',
                style: TextStyle(fontSize: 13, height: 1.4, color: Muted),
              ),
              const SizedBox(height: 16),
              TextField(
                controller: _AssistCode,
                enabled: !_AssistBusy,
                textInputAction: TextInputAction.go,
                onSubmitted: (_) => unawaited(_SubmitAssist()),
                style: TextStyle(fontSize: 15, color: Ink),
                decoration: InputDecoration(
                  hintText: '添加码、电脑名称或 IP',
                  hintStyle: TextStyle(color: Muted, fontSize: 14),
                  filled: true,
                  fillColor: ColorOsPalette.ControlBg(Dark),
                  contentPadding: const EdgeInsets.symmetric(
                    horizontal: 16,
                    vertical: 14,
                  ),
                  suffixIcon: Value.text.isNotEmpty
                      ? IconButton(
                          tooltip: '清空',
                          onPressed: _AssistCode.clear,
                          icon: Icon(
                            Icons.cancel_rounded,
                            size: 18,
                            color: Muted,
                          ),
                        )
                      : TextButton(
                          onPressed: () async {
                            final Clip = await Clipboard.getData(
                              Clipboard.kTextPlain,
                            );
                            final TextVal = Clip?.text?.trim() ?? '';
                            if (TextVal.isNotEmpty) {
                              _AssistCode.text = TextVal;
                              HapticCue.Tap();
                            }
                          },
                          child: const Text('粘贴'),
                        ),
                  border: OutlineInputBorder(
                    borderRadius: BorderRadius.circular(999),
                    borderSide: BorderSide.none,
                  ),
                  enabledBorder: OutlineInputBorder(
                    borderRadius: BorderRadius.circular(999),
                    borderSide: BorderSide.none,
                  ),
                  focusedBorder: OutlineInputBorder(
                    borderRadius: BorderRadius.circular(999),
                    borderSide: BorderSide(color: Accent, width: 1.4),
                  ),
                ),
              ),
              const SizedBox(height: 16),
              // 官方 ColorOS 17 双胶囊按钮节奏（左海石次要 / 右凝光蓝主操作）
              Row(
                children: [
                  Expanded(
                    child: SpringPressable(
                      OnTap: _Busy || _AssistBusy ? null : _ScanAndAdd,
                      PressedScale: 0.95,
                      BorderRadiusValue: 999,
                      Child: LuminousSurface(
                        MaterialKind: LuminousMaterial.SecondaryCapsule,
                        Height: 44,
                        RadiusValue: 999,
                        Weight: 2.0,
                        EnableBlur: false,
                        Padding: const EdgeInsets.symmetric(horizontal: 14),
                        Child: Center(
                          child: Text(
                            '扫码添加',
                            maxLines: 1,
                            overflow: TextOverflow.ellipsis,
                            style: TextStyle(
                              fontSize: 14.5,
                              fontWeight: FontWeight.w600,
                              color: _Busy || _AssistBusy ? Muted : Ink,
                            ),
                          ),
                        ),
                      ),
                    ),
                  ),
                  const SizedBox(width: 12),
                  Expanded(
                    child: SpringPressable(
                      OnTap: !Ready ? null : () => unawaited(_SubmitAssist()),
                      PressedScale: 0.96,
                      BorderRadiusValue: 999,
                      Child: LuminousPrimaryButton(
                        Label: _AssistBusy ? '连接中…' : '开始远控',
                        Height: 44,
                        Tone: Accent,
                        FontSize: 14.5,
                        OnPressed: !Ready
                            ? null
                            : () => unawaited(_SubmitAssist()),
                      ),
                    ),
                  ),
                ],
              ),
              const SizedBox(height: 6),
              Center(
                child: TextButton(
                  onPressed: RecentPeer == null || _AssistBusy
                      ? null
                      : _ConnectRecent,
                  child: Text(
                    '最近连接',
                    style: TextStyle(
                      color: RecentPeer == null || _AssistBusy
                          ? Muted
                          : ColorOsPalette.AccentText(Dark),
                      fontSize: 13.5,
                      fontWeight: FontWeight.w500,
                    ),
                  ),
                ),
              ),
            ],
          );
        },
      ),
    );

    final ScanBento = _ConnectivityBentoCard(
      Symbol: PaperKiteSymbols.QrCode,
      Tone: Accent,
      Title: '扫码配对',
      Subtitle: '扫描电脑端二维码，核验指纹后自动连接',
      OnTap: _Busy || _AssistBusy ? null : _ScanAndAdd,
    );
    final SecondBento = RecentPeer != null
        ? _ConnectivityBentoCard(
            Symbol: PaperKiteSymbols.RefreshCw,
            Tone: Mint,
            Title: '上次连接',
            Subtitle: '${RecentPeer.Name} · ${RecentPeer.Address}',
            OnTap: _AssistBusy ? null : _ConnectRecent,
          )
        : _ConnectivityBentoCard(
            Symbol: PaperKiteSymbols.User,
            Tone: Mint,
            Title: '同账号直连',
            Subtitle: '登录相同离线账号，同局域网免码直连',
            OnTap: _Busy || _AssistBusy ? null : _SaveAccountName,
          );

    final QuickBento = LayoutBuilder(
      builder: (Context, Bounds) {
        if (Bounds.maxWidth < 330 * Scale) {
          return Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [ScanBento, const SizedBox(height: 10), SecondBento],
          );
        }
        return IntrinsicHeight(
          child: Row(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Expanded(child: ScanBento),
              const SizedBox(width: 12),
              Expanded(child: SecondBento),
            ],
          ),
        );
      },
    );

    final ReceiveAssistView = Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        LuminousGlassCard(
          Radius: 20,
          Padding: const EdgeInsets.all(20),
          Margin: EdgeInsets.zero,
          Child: Column(
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Text(
                '邀请对方协助本机',
                style: TextStyle(
                  fontSize: 17,
                  fontWeight: FontWeight.w600,
                  color: Ink,
                ),
              ),
              const SizedBox(height: 4),
              Text(
                '每次连接都会在本机核验来源 IP 并由你确认放行',
                style: TextStyle(fontSize: 13, height: 1.45, color: Muted),
              ),
              if (PhoneHostChannel.Supported) ...[
                const SizedBox(height: 18),
                SizedBox(
                  height: 44,
                  child: FilledButton(
                    style: FilledButton.styleFrom(
                      elevation: 0,
                      shape: const StadiumBorder(),
                    ),
                    onPressed: () => _ShowDetail(const PhoneHostPage()),
                    child: const Text('打开电脑远控本机'),
                  ),
                ),
              ],
            ],
          ),
        ),
        const SizedBox(height: 12),
        ColorOsCardGroup(
          DividerIndent: 16,
          Margin: EdgeInsets.zero,
          Children: [
            if (_Identity != null)
              ColorOsSettingRow(
                ShowIcon: false,
                Tone: Accent,
                Title: '查看本机指纹',
                Subtitle:
                    '${_Identity!.Fingerprint.toUpperCase().substring(0, 12)}…',
                OnTap: () => Navigator.push(
                  Context,
                  ColorOsPageRoute(
                    (_) => FingerprintPage(Identity: _Identity!),
                  ),
                ),
              ),
            ColorOsSettingRow(
              ShowIcon: false,
              Tone: Accent,
              Title: '配置自建中继',
              Subtitle: _Relay == null
                  ? '尚未登记，跨公网协助前请先配置'
                  : '${_Relay!.Address}:${_Relay!.Port}',
              OnTap: _Identity == null || _Busy
                  ? null
                  : () async {
                      await Navigator.push(
                        Context,
                        ColorOsPageRoute(
                          (_) => RelayPage(_Identity!, _Relay, _Store),
                        ),
                      );
                      if (mounted) await _Load();
                    },
            ),
          ],
        ),
      ],
    );

    final ModeSwitcher = SizedBox(
      width: 280,
      child: ColorOsSegmentedPill(
        Labels: const ['协助别人', '请别人协助'],
        SelectedIndex: _AssistHelpOther ? 0 : 1,
        OnChanged: (Idx) {
          if (_AssistHelpOther == (Idx == 0)) return;
          FocusManager.instance.primaryFocus?.unfocus();
          HapticCue.Detent();
          _SetState(() => _AssistHelpOther = Idx == 0);
        },
      ),
    );

    return SafeArea(
      left: true,
      bottom: false,
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          PaperKitePageHeader(
            Title: '远程协助',
            Subtitle: '添加码、中继码或同局域网 IP 一键连接',
            ShowBrandMark: !IsWide,
            IsWide: IsWide,
            PaddingValue: EdgeInsets.fromLTRB(
              HorizontalPad,
              IsWide ? 20 : 12,
              HorizontalPad,
              10,
            ),
          ),
          Expanded(
            child: ListView(
              key: const PageStorageKey('assist-scroll'),
              padding: EdgeInsets.fromLTRB(
                HorizontalPad,
                2,
                HorizontalPad,
                IsWide ? 28 : 104,
              ),
              children: [
                Align(
                  alignment: IsWide ? Alignment.centerLeft : Alignment.center,
                  child: ModeSwitcher,
                ),
                const SizedBox(height: 16),
                PaneTransition(
                  key: const ValueKey('assist-mode-motion'),
                  Selection: _AssistHelpOther,
                  Travel: Offset(_AssistHelpOther ? -12 : 12, 0),
                  Child: IsWide
                      ? ConstrainedBox(
                          constraints: const BoxConstraints(maxWidth: 920),
                          child: Column(
                            crossAxisAlignment: CrossAxisAlignment.stretch,
                            children: [
                              if (_Issue != null) ...[
                                _NoticeBanner(Context, Accent),
                                const SizedBox(height: 12),
                              ],
                              if (_AssistHelpOther)
                                Row(
                                  crossAxisAlignment: CrossAxisAlignment.start,
                                  children: [
                                    Expanded(flex: 56, child: MainCard),
                                    const SizedBox(width: 14),
                                    Expanded(flex: 44, child: QuickBento),
                                  ],
                                )
                              else
                                Align(
                                  alignment: Alignment.centerLeft,
                                  child: ConstrainedBox(
                                    constraints: const BoxConstraints(
                                      maxWidth: 580,
                                    ),
                                    child: ReceiveAssistView,
                                  ),
                                ),
                            ],
                          ),
                        )
                      : Center(
                          child: ConstrainedBox(
                            constraints: BoxConstraints(
                              maxWidth: IsMedium ? 580 : double.infinity,
                            ),
                            child: Column(
                              crossAxisAlignment: CrossAxisAlignment.stretch,
                              children: [
                                if (_Issue != null) ...[
                                  _NoticeBanner(Context, Accent),
                                  const SizedBox(height: 12),
                                ],
                                if (_AssistHelpOther) ...[
                                  MainCard,
                                  const SizedBox(height: 12),
                                  QuickBento,
                                ] else
                                  ReceiveAssistView,
                              ],
                            ),
                          ),
                        ),
                ),
              ],
            ),
          ),
        ],
      ),
    );
  }
}
