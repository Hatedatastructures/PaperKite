part of 'mobile_home.dart';

extension _HomeDialogs on _MobileHomeState {
  /// 当发现的局域网主机尚未匹配同账号、也未开启可信局域网直连时，给出清晰的直连引导。
  Future<void> _ShowLanConnectSheet(DiscoveredLanHost Host) async {
    final Dark = Theme.of(context).brightness == Brightness.dark;
    final Accent = ColorOsPalette.Accent(Dark);
    final Mint = ColorOsPalette.AccentMint(Dark);
    final Ink = ColorOsPalette.Ink(Dark);
    final Muted = ColorOsPalette.Muted(Dark);
    final Hairline = ColorOsPalette.Hairline(Dark);

    final Choice = await showModalBottomSheet<String>(
      context: context,
      backgroundColor: ColorOsPalette.SurfaceElevated(Dark),
      showDragHandle: true,
      builder: (Sheet) => SafeArea(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(20, 4, 20, 22),
          child: ConstrainedBox(
            constraints: const BoxConstraints(maxWidth: 460),
            child: ListView(
              shrinkWrap: true,
              children: [
                Text(
                  '连接到 ${Host.Name}',
                  style: Theme.of(Sheet).textTheme.titleLarge,
                ),
                const SizedBox(height: 4),
                Text(
                  '${Host.Address} · 请选择免批准直连或配对方式',
                  style: TextStyle(fontSize: 13, color: Muted),
                ),
                const SizedBox(height: 16),
                LuminousGlassCard(
                  Radius: 20,
                  Padding: EdgeInsets.zero,
                  Margin: EdgeInsets.zero,
                  Child: Column(
                    children: [
                      ListTile(
                        leading: LuminousIconBadge(
                          Glyph: ColorOsGlyph.TeamShield,
                          Tone: Mint,
                          Size: 38,
                          Solid: true,
                        ),
                        title: Text(
                          _AccountName.isEmpty ? '登录同账号免批准直连' : '切换/核对同账号',
                          style: TextStyle(
                            color: Ink,
                            fontSize: 15.5,
                            fontWeight: FontWeight.w500,
                          ),
                        ),
                        subtitle: Text(
                          '与电脑端输入相同离线账号密码，以后同局域网一点秒连',
                          style: TextStyle(fontSize: 12.5, color: Muted),
                        ),
                        onTap: () => Navigator.pop(Sheet, 'account'),
                      ),
                      Divider(
                        height: 0.5,
                        thickness: 0.5,
                        indent: 68,
                        endIndent: 16,
                        color: Hairline,
                      ),
                      ListTile(
                        leading: LuminousIconBadge(
                          Glyph: ColorOsGlyph.Add,
                          Tone: Accent,
                          Size: 38,
                          Solid: true,
                        ),
                        title: Text(
                          '扫码或输入添加码配对',
                          style: TextStyle(
                            color: Ink,
                            fontSize: 15.5,
                            fontWeight: FontWeight.w500,
                          ),
                        ),
                        subtitle: Text(
                          '配对一次后永久记住设备，之后直接进入桌面',
                          style: TextStyle(fontSize: 12.5, color: Muted),
                        ),
                        onTap: () => Navigator.pop(Sheet, 'pair'),
                      ),
                    ],
                  ),
                ),
                const SizedBox(height: 12),
                Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 6),
                  child: Text(
                    '提示：如果是在家里私人网络，也可以直接在电脑端「本机接收」开启「信任当前局域网免批准直连」，无需登录账号即可一键直连。',
                    style: TextStyle(fontSize: 12, height: 1.48, color: Muted),
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
    if (!mounted || Choice == null) return;
    if (Choice == 'account') {
      await _SaveAccountName();
      if (!mounted) return;
      if (Host.MatchesAccount(_AccountTag) && _AccountSecret != null) {
        await _SelectLanHost(Host);
      }
    } else if (Choice == 'pair') {
      await _Add(Host.Fingerprint);
    }
  }

  Future<bool> _Forget(PairedDevice Peer) async {
    if (_Busy) return false;
    _SetState(() => _Busy = true);
    try {
      final Allow = await showDialog<bool>(
        context: context,
        builder: (Context) => AlertDialog(
          title: Text('移除 ${Peer.Name}？'),
          content: const Text('从本机移除并清理关联记录。主机上的授权可在电脑端随时撤销。'),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(Context),
              child: const Text('取消'),
            ),
            FilledButton(
              onPressed: () => Navigator.pop(Context, true),
              child: const Text('移除'),
            ),
          ],
        ),
      );
      if (Allow == true && mounted) {
        await _Save(
          _Devices.where(
            (Other) => Other.Fingerprint != Peer.Fingerprint,
          ).toList(),
        );
        await _Directory.RemoveDevice(Peer.Fingerprint);
        await _Transfers.PurgeDevice(Peer.Fingerprint);
        await _Tasks.PurgeDevice(Peer.Fingerprint);
        await _Store.UpdateMap(
          'viewports',
          (All) => All.remove(Peer.Fingerprint),
        );
        await _Store.UpdateMap(
          'terminals',
          (All) => All.remove(Peer.Fingerprint),
        );
        return true;
      }
      return false;
    } catch (_) {
      _SetState(() => _Issue = '无法保存设备变更。');
      return false;
    } finally {
      _SetState(() => _Busy = false);
    }
  }

  Widget _TabletDetailOverlay({
    required PairedDevice? Peer,
    required double DrawerWidth,
  }) {
    void Close() => _SetState(() => _InspectedPeerFingerprint = null);
    return TabletDetailDrawer(
      Width: DrawerWidth,
      OnClose: Close,
      Content: Peer == null
          ? null
          : _BuildDeviceDetailWidget(Peer, Embedded: true, OnClose: Close),
    );
  }
}
