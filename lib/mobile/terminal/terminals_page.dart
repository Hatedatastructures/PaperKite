import 'dart:async';
import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import '../tools/dev_preview_page.dart';
import '../core/device_identity.dart';
import '../core/mobile_pairing.dart';
import '../core/native_bridges.dart';
import '../core/task_center.dart';
import 'terminal_client.dart';
import 'terminal_page.dart';
import 'terminal_projects.dart';
import 'terminal_settings.dart';
import 'terminal_settings_page.dart';
import 'terminal_workspace.dart';

part 'terminal_session_list.dart';
part 'terminal_workspace_bar.dart';

/// VS Code 级移动端多标签终端工作台（解耦 `TerminalWorkspaceController` + 分屏 + 持久化）。
class TerminalsPage extends StatefulWidget {
  const TerminalsPage(
    this.Peer,
    this.Identity, {
    super.key,
    this.OnConnected,
    this.Tasks,
  });

  final VoidCallback? OnConnected;
  final PairedDevice Peer;
  final DeviceIdentity Identity;
  final TaskCenterController? Tasks;

  @override
  State<TerminalsPage> createState() => _TerminalsPageState();
}

class _TerminalsPageState extends State<TerminalsPage> {
  static const String WorkspaceKey = 'terminalWorkspaceV2';
  final _Store = MobileStore();
  final _Controller = TerminalWorkspaceController();
  final _SettingsStore = TerminalSettingsStore();
  final Map<String, GlobalKey<TerminalPageState>> _TabKeys = {};
  Map<String, dynamic>? _Saved;
  List<HostTerminalEntry> _HostDirectory = const [];
  bool _ShowHub = true;
  bool _LoadingHost = false;
  bool _TerminalDark = true;
  String? _Issue;

  void _SetState(VoidCallback Fn) {
    if (mounted) setState(Fn);
  }

  @override
  void initState() {
    super.initState();
    _Controller.addListener(_OnWorkspaceChanged);
    _SettingsStore.addListener(_OnSettingsChanged);
    unawaited(_SettingsStore.Load());
    unawaited(_Load());
    if (widget.Identity.Certificate != 'fixture') {
      unawaited(_RefreshHostDirectory());
    }
  }

  @override
  void dispose() {
    _Controller.removeListener(_OnWorkspaceChanged);
    _SettingsStore.removeListener(_OnSettingsChanged);
    _Controller.dispose();
    _SettingsStore.dispose();
    super.dispose();
  }

  void _OnSettingsChanged() {
    if (mounted) setState(() {});
  }

  void _OnWorkspaceChanged() {
    // 清理已关闭标签对应的 GlobalKey
    final LiveIds = _Controller.Tabs.map((T) => T.Id).toSet();
    _TabKeys.removeWhere((K, _) => !LiveIds.contains(K));
    unawaited(_PersistWorkspace());
    if (mounted) setState(() {});
  }

  GlobalKey<TerminalPageState> _KeyFor(String TabId) =>
      _TabKeys.putIfAbsent(TabId, () => GlobalKey<TerminalPageState>());

  List<TerminalBookmark> get _Items =>
      ((_Saved?[widget.Peer.Fingerprint] as List?) ?? [])
          .cast<Map<String, dynamic>>()
          .map(TerminalBookmark.FromJson)
          .toList();

  Future<void> _Load() async {
    try {
      final TextValue = await _Store.Read('terminals');
      final Saved = TextValue == null
          ? <String, dynamic>{}
          : jsonDecode(TextValue) as Map<String, dynamic>;
      final Rows = (Saved[widget.Peer.Fingerprint] as List?) ?? [];
      for (final Row in Rows) {
        TerminalBookmark.FromJson(Row as Map<String, dynamic>);
      }
      final WsRaw = await _Store.Read(WorkspaceKey);
      if (WsRaw != null && WsRaw.isNotEmpty) {
        final All = jsonDecode(WsRaw);
        if (All is Map && All[widget.Peer.Fingerprint] is Map) {
          _Controller.RestoreFromJson(
            (All[widget.Peer.Fingerprint] as Map).cast<String, dynamic>(),
          );
        }
      }
      if (mounted) {
        setState(() {
          _Saved = Saved;
          _Issue = null;
        });
      }
    } catch (_) {
      if (mounted) setState(() => _Issue = '无法读取安全存储中的终端记录。');
    }
  }

  Future<void> _PersistWorkspace() async {
    try {
      await _Store.UpdateMap(WorkspaceKey, (All) {
        All[widget.Peer.Fingerprint] = _Controller.ToJson(
          IncludeBookmarks: true,
        );
      });
    } catch (_) {}
  }

  Future<void> _RefreshHostDirectory() async {
    if (_LoadingHost) return;
    setState(() => _LoadingHost = true);
    try {
      final List = await FetchHostTerminals(widget.Peer, widget.Identity);
      if (mounted) setState(() => _HostDirectory = List);
    } catch (_) {
    } finally {
      if (mounted) setState(() => _LoadingHost = false);
    }
  }

  Future<void> _Update(TerminalBookmark Item, bool Keep) async {
    final Current = _Saved ?? <String, dynamic>{};
    final Next = {
      ...Current,
      widget.Peer.Fingerprint: [
        if (Keep) Item.ToJson(),
        for (final Other in _Items)
          if (Item.Token != Other.Token) Other.ToJson(),
      ],
    };
    await _Store.Write('terminals', jsonEncode(Next));
    if (mounted) setState(() => _Saved = Next);
  }

  void _ShowLimitBanner() {
    if (!mounted) return;
    ScaffoldMessenger.of(context).showSnackBar(
      const SnackBar(
        content: Text('已达主机上限 3，可关闭一个'),
        duration: Duration(seconds: 3),
      ),
    );
  }

  void _OpenInTab({
    TerminalBookmark? Resume,
    TerminalProject? Project,
    bool ReadOnlySpectator = false,
    bool TakeoverWriter = false,
    String? CustomLabel,
  }) {
    HapticCue.Confirm();
    final Tab = _Controller.AddTab(
      Title: CustomLabel,
      Bookmark: Resume,
      Project: Project,
      ReadOnly: ReadOnlySpectator,
      TakeoverWriter: TakeoverWriter,
    );
    if (Tab == null) {
      _ShowLimitBanner();
      return;
    }
    setState(() => _ShowHub = false);
  }

  void _CloseTab(String TabId) {
    HapticCue.Detent();
    _Controller.CloseTab(TabId);
    if (_Controller.Tabs.isEmpty) {
      setState(() => _ShowHub = true);
    }
  }

  TerminalPageState? get _CurrentTerminalState {
    final ActiveId = _Controller.ActiveTabId;
    if (ActiveId == null) return null;
    return _TabKeys[ActiveId]?.currentState;
  }

  @override
  Widget build(BuildContext Context) {
    final InTerminal = !_ShowHub && _Controller.Tabs.isNotEmpty;
    final Dark = InTerminal
        ? _TerminalDark
        : Theme.of(Context).brightness == Brightness.dark;

    return PopScope(
      canPop: !InTerminal,
      onPopInvokedWithResult: (DidPop, _) {
        if (!DidPop && InTerminal) {
          setState(() => _ShowHub = true);
        }
      },
      child: AnnotatedRegion<SystemUiOverlayStyle>(
        value: Dark ? SystemUiOverlayStyle.light : SystemUiOverlayStyle.dark,
        child: InTerminal
            ? _BuildTerminalWorkspace(Context)
            : _BuildHubScaffold(Context),
      ),
    );
  }
}
