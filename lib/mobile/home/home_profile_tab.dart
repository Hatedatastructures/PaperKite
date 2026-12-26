part of 'mobile_home.dart';

enum _ProfileSection { Settings, Account, Relay, Fingerprint }

extension _HomeProfileTab on _MobileHomeState {
  Widget _ProfileTab(
    BuildContext Context, {
    required bool IsWide,
    required bool Workbench,
  }) {
    final Pane = PaneTransition(
      key: _ProfilePaneKey,
      Selection: _ProfileSubPane,
      Travel: const Offset(14, 0),
      Child: KeyedSubtree(
        key: ValueKey(_ProfileSubPane),
        child: _BuildProfileSubPane(),
      ),
    );
    if (!IsWide) {
      if (_KeepProfilePane) {
        return SafeArea(
          bottom: false,
          child: Column(
            children: [
              Align(
                alignment: Alignment.centerLeft,
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(14, 8, 14, 0),
                  child: TextButton.icon(
                    onPressed: _BackFromProfile,
                    icon: const Icon(PaperKiteSymbols.ArrowLeft, size: 18),
                    label: const Text('返回我的'),
                  ),
                ),
              ),
              Expanded(
                child: Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 16),
                  child: Pane,
                ),
              ),
            ],
          ),
        );
      }
      return SafeArea(
        bottom: false,
        child: Center(
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 600),
            child: _ProfileMenu(Context, Split: false),
          ),
        ),
      );
    }
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Detail = Padding(
      padding: const EdgeInsets.symmetric(horizontal: 20),
      child: Pane,
    );
    // 工作台将左侧设备目录临时切为个人菜单；避免在右侧面板内再分一次栏。
    if (Workbench) return Detail;
    return SafeArea(
      bottom: false,
      child: Row(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          SizedBox(
            width: (MediaQuery.sizeOf(Context).width * .3).clamp(288.0, 354.0),
            child: _ProfileMenu(Context, Split: true),
          ),
          Expanded(
            child: Container(
              margin: const EdgeInsets.fromLTRB(0, 12, 12, 4),
              decoration: BoxDecoration(
                color: Dark ? const Color(0xff202228) : const Color(0xfffafbfd),
                borderRadius: BorderRadius.circular(30),
                border: Border.all(
                  color: ColorOsPalette.Hairline(Dark),
                  width: .7,
                ),
              ),
              clipBehavior: Clip.antiAlias,
              child: Detail,
            ),
          ),
        ],
      ),
    );
  }

  void _ChooseProfileSection(_ProfileSection Section) {
    if (_KeepProfilePane && _ProfileSubPane == Section) return;
    FocusManager.instance.primaryFocus?.unfocus();
    HapticCue.Detent();
    _SetState(() {
      _ProfileSubPane = Section;
      _KeepProfilePane = true;
    });
  }

  Future<void> _OpenRelaySettings() async {
    final Identity = _Identity;
    if (Identity == null || _Busy) return;
    await Navigator.push(
      context,
      ColorOsPageRoute((_) => RelayPage(Identity, _Relay, _Store)),
    );
    if (mounted) await _Load();
  }

  Widget _ProfileMenu(
    BuildContext Context, {
    required bool Split,
    bool Workbench = false,
  }) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Ink = ColorOsPalette.Ink(Dark);
    final Accent = Dark ? const Color(0xff8abaff) : const Color(0xff0065d5);
    final Muted = Dark ? const Color(0xffadb5c3) : const Color(0xff606b7c);
    final Identity = _Identity;
    final Online = _Devices.where(
      (Peer) => _Directory.Status[Peer.Fingerprint] == '在线',
    ).length;
    final Pad = Split ? 16.0 : 20.0;
    final Header = Row(
      children: [
        Expanded(
          child: Text(
            '我的',
            style: TextStyle(
              color: Ink,
              fontSize: 28,
              fontWeight: FontWeight.w600,
              letterSpacing: -.5,
            ),
          ),
        ),
        if (!Split || Workbench)
          TextButton.icon(
            key: ValueKey(Workbench ? 'profile-devices' : 'profile-settings'),
            style: TextButton.styleFrom(
              minimumSize: const Size(48, 44),
              foregroundColor: Accent,
              backgroundColor: ColorOsPalette.Surface(Dark),
              padding: const EdgeInsets.symmetric(horizontal: 14),
            ),
            onPressed: Workbench
                ? () => _SelectTab(0)
                : () => _SetState(() => _SettingsOpen = true),
            icon: Icon(
              Workbench
                  ? PaperKiteSymbols.ArrowLeft
                  : PaperKiteSymbols.Settings,
              size: 18,
            ),
            label: Text(Workbench ? '我的设备' : '设置'),
          ),
      ],
    );
    final Account = _ProfileAccountCard(
      AccountName: _AccountName,
      Ready: _AccountTag.isNotEmpty,
      Selected: Split && _ProfileSubPane == _ProfileSection.Account,
      Total: _Devices.length,
      Online: Online,
      OnAccount: _Busy
          ? null
          : Split
          ? () => _ChooseProfileSection(_ProfileSection.Account)
          : _SaveAccountName,
      OnDevices: () => _SelectTab(0),
    );
    Widget Entry(
      _ProfileSection? Section,
      IconData IconValue,
      String Label,
      VoidCallback? Open, {
      String? Detail,
    }) {
      // 扫码是独立操作，返回后继续显示原来的设置面板。
      final InPane = Split && Section != null;
      final Selected = InPane && _ProfileSubPane == Section;
      return Semantics(
        selected: InPane ? Selected : null,
        button: true,
        enabled: Open != null,
        child: Material(
          color: Selected
              ? ColorOsPalette.AccentSubtle(Dark)
              : Colors.transparent,
          borderRadius: BorderRadius.circular(16),
          clipBehavior: Clip.antiAlias,
          child: InkWell(
            onTap: Open == null
                ? null
                : InPane
                ? () => _ChooseProfileSection(Section)
                : Open,
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 15),
              child: Row(
                children: [
                  Icon(IconValue, size: 21, color: Selected ? Accent : Ink),
                  const SizedBox(width: 13),
                  Expanded(
                    child: Text(
                      Label,
                      maxLines: 2,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontSize: 16,
                        fontWeight: Selected
                            ? FontWeight.w600
                            : FontWeight.w500,
                        color: Selected ? Accent : Ink,
                      ),
                    ),
                  ),
                  if (Detail != null) ...[
                    const SizedBox(width: 8),
                    Text(Detail, style: TextStyle(fontSize: 13, color: Muted)),
                  ],
                  if (!InPane) ...[
                    const SizedBox(width: 6),
                    Icon(PaperKiteSymbols.ChevronRight, size: 16, color: Muted),
                  ],
                ],
              ),
            ),
          ),
        ),
      );
    }

    final Navigation = Material(
      color: ColorOsPalette.Surface(Dark),
      borderRadius: BorderRadius.circular(22),
      child: Padding(
        padding: const EdgeInsets.all(5),
        child: Column(
          children: [
            if (Split)
              Entry(
                _ProfileSection.Settings,
                PaperKiteSymbols.Settings,
                '设置',
                () => _ChooseProfileSection(_ProfileSection.Settings),
              ),
            Entry(
              null,
              PaperKiteSymbols.QrCode,
              '扫码配对',
              _Busy || Identity == null ? null : _ScanAndAdd,
            ),
            Entry(
              _ProfileSection.Relay,
              PaperKiteSymbols.Globe,
              '自建中继服务',
              Identity == null || _Busy ? null : _OpenRelaySettings,
              Detail: _Relay == null ? '未配置' : '已配置',
            ),
            if (Identity != null)
              Entry(
                _ProfileSection.Fingerprint,
                PaperKiteSymbols.ShieldCheck,
                '本机证书指纹',
                () => Navigator.push(
                  Context,
                  ColorOsPageRoute((_) => FingerprintPage(Identity: Identity)),
                ),
              ),
          ],
        ),
      ),
    );
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Padding(
          padding: EdgeInsets.fromLTRB(Pad + 2, 18, Pad + 2, 14),
          child: Header,
        ),
        Expanded(
          child: ListView(
            primary: false,
            key: PageStorageKey(Split ? 'profile-sidebar' : 'profile-scroll'),
            padding: EdgeInsets.fromLTRB(Pad, 2, Pad, 22),
            children: [
              Account,
              Padding(
                padding: const EdgeInsets.fromLTRB(6, 24, 6, 10),
                child: Text(
                  Split ? '偏好与连接' : '连接管理',
                  style: TextStyle(
                    fontSize: 14,
                    fontWeight: FontWeight.w500,
                    color: Muted,
                  ),
                ),
              ),
              Navigation,
              if (Workbench) ...[
                const SizedBox(height: 16),
                TextButton.icon(
                  key: const ValueKey('workbench-nav-1'),
                  onPressed: () => _SelectTab(1),
                  icon: const Icon(PaperKiteSymbols.HandHeart, size: 19),
                  label: const Text('远程协助'),
                ),
              ],
            ],
          ),
        ),
      ],
    );
  }

  MobileSettingsPage _BuildSettingsPage({required bool Embedded}) =>
      MobileSettingsPage(
        OnOpenPhoneHost: () => _ShowDetail(const PhoneHostPage()),
        LockedOnLeave: widget.LockedOnLeave,
        OnToggleLock: widget.ToggleLock,
        TabletMode: _TabletMode,
        OnTabletModeChanged: !_InitialLoaded || _SavingLayout
            ? null
            : _SetTabletMode,
        HapticsEnabled: _HapticsEnabled,
        HapticsBusy: _SavingHaptics || !_InitialLoaded,
        OnToggleHaptics: _SetHaptics,
        NotificationsEnabled: _AllowNotifications,
        OnToggleNotifications: () async {
          await _Tasks.EnableNotifications();
        },
        SaveNotifications: _SetNotifications,
        Embedded: Embedded,
      );

  Widget _BuildProfileSubPane() {
    final Identity = _Identity;
    return switch (_ProfileSubPane) {
      _ProfileSection.Account => AccountPage(
        InitialName: _AccountName,
        InitialSecretHex: _AccountSecretHex,
        PairedCount: _Devices.length,
        Identity: Identity,
        Embedded: true,
        OnSaved: (Saved) => unawaited(_ApplyAccountResult(Saved)),
      ),
      _ProfileSection.Relay when Identity != null => RelayPage(
        Identity,
        _Relay,
        _Store,
        Embedded: true,
        OnSaved: () => unawaited(_Load()),
      ),
      _ProfileSection.Fingerprint when Identity != null => FingerprintPage(
        Identity: Identity,
        Embedded: true,
      ),
      _ => _BuildSettingsPage(Embedded: true),
    };
  }
}

class _ProfileAccountCard extends StatelessWidget {
  const _ProfileAccountCard({
    required this.AccountName,
    required this.Ready,
    required this.Selected,
    required this.Total,
    required this.Online,
    required this.OnAccount,
    required this.OnDevices,
  });
  final String AccountName;
  final bool Ready, Selected;
  final int Total, Online;
  final VoidCallback? OnAccount, OnDevices;

  @override
  Widget build(BuildContext Context) {
    final Dark = Theme.of(Context).brightness == Brightness.dark;
    final Tone = Dark ? const Color(0xffb6d9ff) : const Color(0xff1354ad);
    final Ink = Dark ? const Color(0xffeff6ff) : const Color(0xff112c54);
    final Muted = Dark ? const Color(0xffb6cce7) : const Color(0xff465e80);
    return DecoratedBox(
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(24),
        gradient: LinearGradient(
          begin: Alignment.topLeft,
          end: Alignment.bottomRight,
          colors: Dark
              ? const [Color(0xff1c3453), Color(0xff223453), Color(0xff222c42)]
              : const [Color(0xffd9ecff), Color(0xffe4ecff), Color(0xfff3f6ff)],
        ),
        border: Selected
            ? Border.all(color: Tone, width: 1.3)
            : Border.all(color: Colors.transparent, width: 1.3),
      ),
      child: Material(
        color: Colors.transparent,
        borderRadius: BorderRadius.circular(23),
        clipBehavior: Clip.antiAlias,
        child: Column(
          children: [
            Semantics(
              selected: Selected,
              button: true,
              child: InkWell(
                key: const ValueKey('profile-account'),
                onTap: OnAccount,
                child: Padding(
                  padding: const EdgeInsets.fromLTRB(16, 20, 12, 18),
                  child: Row(
                    children: [
                      Container(
                        width: 48,
                        height: 48,
                        alignment: Alignment.center,
                        decoration: BoxDecoration(
                          shape: BoxShape.circle,
                          color: Dark ? const Color(0x331a8cff) : Colors.white,
                        ),
                        child: AccountName.isEmpty
                            ? const PaperKiteBrandMark(SizeValue: 32)
                            : Text(
                                AccountName.characters.first.toUpperCase(),
                                style: TextStyle(
                                  fontSize: 21,
                                  fontWeight: FontWeight.w600,
                                  color: Tone,
                                ),
                              ),
                      ),
                      const SizedBox(width: 12),
                      Expanded(
                        child: Column(
                          crossAxisAlignment: CrossAxisAlignment.start,
                          children: [
                            Text(
                              AccountName.isEmpty ? '同账号直连' : AccountName,
                              maxLines: 1,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                fontSize: 19,
                                fontWeight: FontWeight.w600,
                                color: Ink,
                              ),
                            ),
                            const SizedBox(height: 4),
                            Text(
                              Ready ? '局域网直连已就绪' : '设置账号，自动发现电脑',
                              maxLines: 2,
                              overflow: TextOverflow.ellipsis,
                              style: TextStyle(
                                fontSize: 13,
                                color: Muted,
                                height: 1.4,
                              ),
                            ),
                          ],
                        ),
                      ),
                      const SizedBox(width: 6),
                      Icon(
                        PaperKiteSymbols.ChevronRight,
                        color: Tone,
                        size: 18,
                      ),
                    ],
                  ),
                ),
              ),
            ),
            Divider(
              height: 1,
              indent: 16,
              endIndent: 16,
              color: Tone.withValues(alpha: .12),
            ),
            InkWell(
              key: const ValueKey('profile-device-summary'),
              onTap: OnDevices,
              child: Padding(
                padding: const EdgeInsets.fromLTRB(16, 14, 14, 14),
                child: Row(
                  children: [
                    Icon(
                      PaperKiteSymbols.MonitorSmartphone,
                      size: 18,
                      color: Tone,
                    ),
                    const SizedBox(width: 9),
                    Expanded(
                      child: Text(
                        '已配对 $Total 台',
                        style: TextStyle(fontSize: 13, color: Ink),
                      ),
                    ),
                    if (Online > 0) ...[
                      const _OnlineDot(Small: true),
                      const SizedBox(width: 6),
                    ],
                    Text(
                      '$Online 台在线',
                      style: TextStyle(fontSize: 13, color: Ink),
                    ),
                    if (OnDevices != null) ...[
                      const SizedBox(width: 6),
                      Icon(
                        PaperKiteSymbols.ChevronRight,
                        color: Muted,
                        size: 15,
                      ),
                    ],
                  ],
                ),
              ),
            ),
          ],
        ),
      ),
    );
  }
}
