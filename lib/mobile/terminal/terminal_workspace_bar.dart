part of 'terminals_page.dart';

extension _TerminalWorkspaceBar on _TerminalsPageState {
  static const List<int> _TabPaletteColors = [
    0xFF3794FF,
    0xFF0DBC79,
    0xFFE5C07B,
    0xFFF14C4C,
    0xFFBC8CFF,
    0xFF11A8CD,
  ];

  Widget _BuildTerminalWorkspace(BuildContext Context) {
    final Tokens = _SettingsStore.Current.ResolveTheme(
      Theme.of(Context).brightness,
    );
    final Wide = MediaQuery.sizeOf(Context).width >= 700;
    final ShowSplit = Wide && _Controller.IsSplit;

    return Scaffold(
      backgroundColor: Tokens.Canvas,
      body: Column(
        children: [
          if (!_Controller.Maximized)
            Container(
              color: Tokens.Surface,
              child: SafeArea(
                bottom: false,
                child: Container(
                  height: 42,
                  decoration: BoxDecoration(
                    border: Border(
                      bottom: BorderSide(color: Tokens.Border, width: 0.7),
                    ),
                  ),
                  child: Row(
                    children: [
                      const SizedBox(width: 4),
                      _ChromeIconButton(
                        Tokens: Tokens,
                        TooltipText: '返回终端目录',
                        OnPressed: () => _SetState(() => _ShowHub = true),
                        Child: ColorOsIcon(
                          ColorOsGlyph.Back,
                          ColorValue: Tokens.FgMuted,
                          Size: 16,
                        ),
                      ),
                      const SizedBox(width: 2),
                      Expanded(
                        child: _BuildTabStrip(
                          Context,
                          _Controller.ActiveGroup,
                          Tokens,
                        ),
                      ),
                      if (Wide)
                        _ChromeIconButton(
                          Tokens: Tokens,
                          TooltipText: _Controller.IsSplit ? '关闭分屏' : '分屏终端',
                          OnPressed: () {
                            if (_Controller.IsSplit) {
                              _Controller.CloseGroup(_Controller.Groups.last.Id);
                            } else if (!_Controller.SplitGroup(Vertical: false)) {
                              _ShowLimitBanner();
                            }
                          },
                          Child: Icon(
                            _Controller.IsSplit
                                ? Icons.view_stream_outlined
                                : Icons.vertical_split_outlined,
                            size: 16.5,
                            color: Tokens.FgMuted,
                          ),
                        ),
                      _ChromeIconButton(
                        Tokens: Tokens,
                        TooltipText: '最大化/还原',
                        OnPressed: _Controller.ToggleMaximized,
                        Child: Icon(
                          Icons.open_in_full_rounded,
                          size: 15,
                          color: Tokens.FgMuted,
                        ),
                      ),
                      _ChromeIconButton(
                        Tokens: Tokens,
                        TooltipText: '搜索输出',
                        OnPressed: () => _CurrentTerminalState?.ToggleSearch(),
                        Child: Icon(Icons.search_rounded, size: 17, color: Tokens.FgMuted),
                      ),
                      _ChromeIconButton(
                        Tokens: Tokens,
                        TooltipText: '终端设置',
                        OnPressed: () => Navigator.push(
                          Context,
                          ColorOsPageRoute(
                            (_) => TerminalSettingsPage(Store: _SettingsStore),
                          ),
                        ),
                        Child: Icon(Icons.tune_rounded, size: 16.5, color: Tokens.FgMuted),
                      ),
                      _ChromeIconButton(
                        Tokens: Tokens,
                        TooltipText: '终端选项',
                        OnPressed: () => _CurrentTerminalState?.OpenToolsSheet(),
                        Child: Icon(
                          Icons.more_horiz_rounded,
                          size: 18,
                          color: Tokens.FgMuted,
                        ),
                      ),
                      const SizedBox(width: 4),
                    ],
                  ),
                ),
              ),
            ),
          if (_Controller.Maximized)
            SafeArea(
              bottom: false,
              child: Align(
                alignment: Alignment.centerRight,
                child: TextButton.icon(
                  onPressed: _Controller.ToggleMaximized,
                  icon: Icon(Icons.close_fullscreen_rounded, size: 15, color: Tokens.FgMuted),
                  label: Text('退出最大化', style: TextStyle(fontSize: 12, color: Tokens.FgMuted)),
                ),
              ),
            ),
          Expanded(
            child: ShowSplit
                ? (_Controller.SplitVertical
                      ? Column(
                          children: [
                            Expanded(
                              child: _BuildGroupPane(_Controller.Groups[0], Tokens),
                            ),
                            Divider(height: 1, thickness: 1, color: Tokens.Border),
                            Expanded(
                              child: _BuildGroupPane(_Controller.Groups[1], Tokens),
                            ),
                          ],
                        )
                      : Row(
                          children: [
                            Expanded(
                              child: _BuildGroupPane(_Controller.Groups[0], Tokens),
                            ),
                            VerticalDivider(width: 1, thickness: 1, color: Tokens.Border),
                            Expanded(
                              child: _BuildGroupPane(_Controller.Groups[1], Tokens),
                            ),
                          ],
                        ))
                : _BuildAllTabsStack(_Controller.ActiveTabId),
          ),
        ],
      ),
    );
  }

  Widget _BuildTabStrip(
    BuildContext Context,
    TerminalGroupState Group,
    dynamic Tokens,
  ) {
    final GroupTabs = _Controller.TabsInGroup(Group.Id);
    return ListView(
      scrollDirection: Axis.horizontal,
      children: [
        for (var I = 0; I < GroupTabs.length; ++I)
          _TerminalTabPill(
            Tab: GroupTabs[I],
            Selected: _Controller.ActiveTabId == GroupTabs[I].Id,
            Accent: Tokens.Accent,
            Fg: Tokens.Fg,
            FgMuted: Tokens.FgMuted,
            Canvas: Tokens.Canvas,
            BorderColor: Tokens.Border,
            OnTap: () {
              if (_Controller.ActiveTabId != GroupTabs[I].Id) HapticCue.Detent();
              _Controller.SetActiveTab(GroupTabs[I].Id);
            },
            OnClose: () => _CloseTab(GroupTabs[I].Id),
            OnLongPress: () => _ShowTabContextMenu(Context, GroupTabs[I], I, GroupTabs.length),
          ),
        Center(
          child: Padding(
            padding: const EdgeInsets.symmetric(horizontal: 4),
            child: Tooltip(
              message: _Controller.CanAddTab ? '新建终端' : '已达主机上限 3',
              child: InkWell(
                borderRadius: BorderRadius.circular(6),
                onTap: _Saved == null ? null : () => _OpenInTab(),
                child: SizedBox(
                  width: 28,
                  height: 28,
                  child: Icon(
                    Icons.add_rounded,
                    size: 17,
                    color: _Controller.CanAddTab ? Tokens.FgMuted : Tokens.FgMuted.withValues(alpha: 0.4),
                  ),
                ),
              ),
            ),
          ),
        ),
      ],
    );
  }

  Widget _BuildGroupPane(TerminalGroupState Group, dynamic Tokens) {
    final ActiveId = Group.ActiveTabId;
    if (ActiveId == null) return const SizedBox.shrink();
    final Tab = _Controller.TabById(ActiveId);
    if (Tab == null) return const SizedBox.shrink();
    return GestureDetector(
      behavior: HitTestBehavior.translucent,
      onTap: () => _Controller.SetActiveTab(ActiveId),
      child: _BuildTerminalWidget(Tab, IsActive: _Controller.ActiveTabId == ActiveId),
    );
  }

  Widget _BuildAllTabsStack(String? ActiveId) {
    final Tabs = _Controller.Tabs;
    final ActiveIdx = Tabs.indexWhere((T) => T.Id == ActiveId).clamp(0, Tabs.length - 1);
    return IndexedStack(
      index: ActiveIdx,
      children: [
        for (final Tab in Tabs)
          _BuildTerminalWidget(Tab, IsActive: Tab.Id == ActiveId),
      ],
    );
  }

  Widget _BuildTerminalWidget(TerminalTabState Tab, {required bool IsActive}) =>
      TerminalPage(
        widget.Peer,
        widget.Identity,
        Tab.Bookmark,
        (Item) => _Update(Item, true),
        (Item) => _Update(Item, false),
        key: _KeyFor(Tab.Id),
        Project: Tab.Project,
        ReadOnlySpectator: Tab.ReadOnly,
        TakeoverWriter: Tab.TakeoverWriter,
        OnConnected: widget.OnConnected,
        Tasks: widget.Tasks,
        Embedded: true,
        IsActive: IsActive,
        SettingsStore: _SettingsStore,
        OnTitleChanged: (Title) =>
            _Controller.UpdateFromBridge(Tab.Id, Title: Title),
        OnCwdChanged: (Cwd) => _Controller.UpdateFromBridge(Tab.Id, Cwd: Cwd),
        OnBell: () => _Controller.UpdateFromBridge(Tab.Id, Bell: true),
        OnProgress: (St, Val) => _Controller.UpdateFromBridge(
          Tab.Id,
          ProgressState: St,
          ProgressValue: Val,
        ),
        OnExitCode: (Code) =>
            _Controller.UpdateFromBridge(Tab.Id, ExitCode: Code),
        OnStatusChanged: (Status) =>
            _Controller.UpdateFromBridge(Tab.Id, Status: Status),
        OnBookmarkChanged: (Bm) =>
            _Controller.UpdateFromBridge(Tab.Id, Bookmark: Bm),
        OnDarkChanged: (IsDark) {
          if (mounted && _TerminalDark != IsDark) {
            _SetState(() => _TerminalDark = IsDark);
          }
        },
      );

  Future<void> _ShowTabContextMenu(
    BuildContext Context,
    TerminalTabState Tab,
    int Index,
    int Total,
  ) async {
    await showModalBottomSheet<void>(
      context: Context,
      showDragHandle: true,
      builder: (Sheet) => SafeArea(
        child: ListView(
          shrinkWrap: true,
          padding: const EdgeInsets.fromLTRB(12, 0, 12, 16),
          children: [
            ListTile(
              leading: const Icon(Icons.edit_outlined),
              title: const Text('重命名标签'),
              onTap: () {
                Navigator.pop(Sheet);
                unawaited(_PromptRenameTab(Context, Tab));
              },
            ),
            ListTile(
              leading: const Icon(Icons.palette_outlined),
              title: const Text('设置标签颜色'),
              subtitle: Row(
                children: [
                  for (final C in _TabPaletteColors)
                    GestureDetector(
                      onTap: () {
                        _Controller.SetTabColor(Tab.Id, C);
                        Navigator.pop(Sheet);
                      },
                      child: Container(
                        width: 24,
                        height: 24,
                        margin: const EdgeInsets.only(right: 8, top: 6),
                        decoration: BoxDecoration(
                          color: Color(C),
                          shape: BoxShape.circle,
                        ),
                      ),
                    ),
                  TextButton(
                    onPressed: () {
                      _Controller.SetTabColor(Tab.Id, null);
                      Navigator.pop(Sheet);
                    },
                    child: const Text('清除'),
                  ),
                ],
              ),
            ),
            ListTile(
              leading: const Icon(Icons.content_copy_rounded),
              title: const Text('复制标签（新建同目录）'),
              onTap: () {
                Navigator.pop(Sheet);
                if (_Controller.DuplicateTab(Tab.Id) == null) _ShowLimitBanner();
              },
            ),
            if (Index > 0)
              ListTile(
                leading: const Icon(Icons.arrow_back_rounded),
                title: const Text('向左移动'),
                onTap: () {
                  Navigator.pop(Sheet);
                  _Controller.MoveTab(Tab.Id, -1);
                },
              ),
            if (Index < Total - 1)
              ListTile(
                leading: const Icon(Icons.arrow_forward_rounded),
                title: const Text('向右移动'),
                onTap: () {
                  Navigator.pop(Sheet);
                  _Controller.MoveTab(Tab.Id, 1);
                },
              ),
            ListTile(
              leading: const Icon(Icons.close_rounded),
              title: const Text('关闭此标签'),
              onTap: () {
                Navigator.pop(Sheet);
                _CloseTab(Tab.Id);
              },
            ),
            if (_Controller.Tabs.length > 1)
              ListTile(
                leading: const Icon(Icons.tab_unselected_rounded),
                title: const Text('关闭其他标签'),
                onTap: () {
                  Navigator.pop(Sheet);
                  _Controller.CloseOtherTabs(Tab.Id);
                },
              ),
            ListTile(
              leading: const Icon(Icons.clear_all_rounded),
              title: const Text('关闭全部标签'),
              onTap: () {
                Navigator.pop(Sheet);
                _Controller.CloseAllTabs();
                _SetState(() => _ShowHub = true);
              },
            ),
          ],
        ),
      ),
    );
  }

  Future<void> _PromptRenameTab(
    BuildContext Context,
    TerminalTabState Tab,
  ) async {
    final Ctl = TextEditingController(text: Tab.CustomTitle ?? Tab.Title);
    final Name = await showDialog<String>(
      context: Context,
      builder: (Ctx) => AlertDialog(
        title: const Text('重命名标签'),
        content: TextField(
          controller: Ctl,
          autofocus: true,
          maxLength: 40,
          decoration: const InputDecoration(hintText: '留空则恢复自动标题'),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(Ctx),
            child: const Text('取消'),
          ),
          TextButton(
            onPressed: () => Navigator.pop(Ctx, Ctl.text),
            child: const Text('确定'),
          ),
        ],
      ),
    );
    Ctl.dispose();
    if (Name != null) _Controller.RenameTab(Tab.Id, Name);
  }
}

class _ChromeIconButton extends StatelessWidget {
  const _ChromeIconButton({
    required this.Tokens,
    required this.TooltipText,
    required this.OnPressed,
    required this.Child,
  });

  final dynamic Tokens;
  final String TooltipText;
  final VoidCallback OnPressed;
  final Widget Child;

  @override
  Widget build(BuildContext Context) => Tooltip(
    message: TooltipText,
    child: InkWell(
      borderRadius: BorderRadius.circular(6),
      hoverColor: Tokens.SurfaceRaised,
      onTap: OnPressed,
      child: SizedBox(width: 30, height: 30, child: Center(child: Child)),
    ),
  );
}

class _TerminalTabPill extends StatelessWidget {
  const _TerminalTabPill({
    required this.Tab,
    required this.Selected,
    required this.Accent,
    required this.Fg,
    required this.FgMuted,
    required this.Canvas,
    required this.BorderColor,
    required this.OnTap,
    required this.OnClose,
    required this.OnLongPress,
  });

  final TerminalTabState Tab;
  final bool Selected;
  final Color Accent;
  final Color Fg;
  final Color FgMuted;
  final Color Canvas;
  final Color BorderColor;
  final VoidCallback OnTap;
  final VoidCallback OnClose;
  final VoidCallback OnLongPress;

  @override
  Widget build(BuildContext Context) {
    final TabAccent = Tab.ColorValue != null ? Color(Tab.ColorValue!) : Accent;
    Widget StatusGlyph;
    if (Tab.ProgressState == 1 || Tab.ProgressState == 3) {
      StatusGlyph = SizedBox(
        width: 11,
        height: 11,
        child: CircularProgressIndicator(
          strokeWidth: 1.6,
          value: Tab.ProgressState == 1 ? Tab.ProgressValue / 100.0 : null,
          color: TabAccent,
        ),
      );
    } else if (Tab.Status == TerminalTabStatus.Exited) {
      StatusGlyph = Icon(
        Tab.ExitCode == 0 ? Icons.check_circle_outline_rounded : Icons.error_outline_rounded,
        size: 13,
        color: Tab.ExitCode == 0
            ? const Color(0xFF23D18B)
            : const Color(0xFFF14C4C),
      );
    } else if (Tab.UnreadBell) {
      StatusGlyph = const Icon(
        Icons.notifications_active_rounded,
        size: 12.5,
        color: Color(0xFFE5C07B),
      );
    } else {
      StatusGlyph = Icon(
        Icons.terminal_rounded,
        size: 13.5,
        color: Tab.Status == TerminalTabStatus.Connected
            ? (Selected ? TabAccent : FgMuted)
            : FgMuted.withValues(alpha: 0.6),
      );
    }

    return Semantics(
      label: Tab.SemanticsLabel(Selected),
      selected: Selected,
      button: true,
      child: Tooltip(
        message: Tab.TooltipText,
        child: InkWell(
          onTap: OnTap,
          onLongPress: OnLongPress,
          child: Container(
            height: double.infinity,
            decoration: BoxDecoration(
              color: Selected ? Canvas : Colors.transparent,
              border: Border(
                top: BorderSide(
                  color: Selected ? TabAccent : Colors.transparent,
                  width: 2,
                ),
                right: BorderSide(
                  color: BorderColor.withValues(alpha: Selected ? 0.7 : 0.4),
                  width: 0.7,
                ),
                left: BorderSide(
                  color: Selected ? BorderColor.withValues(alpha: 0.5) : Colors.transparent,
                  width: 0.5,
                ),
              ),
            ),
            padding: const EdgeInsets.only(left: 11, right: 6),
            child: Row(
              mainAxisSize: MainAxisSize.min,
              children: [
                StatusGlyph,
                const SizedBox(width: 6),
                ConstrainedBox(
                  constraints: const BoxConstraints(maxWidth: 132),
                  child: Text(
                    Tab.DisplayTitle,
                    maxLines: 1,
                    overflow: TextOverflow.ellipsis,
                    style: TextStyle(
                      fontFamily: TerminalSettings.AppPrimaryFontFamily,
                      fontFamilyFallback: TerminalSettings.AppFontFallback,
                      fontSize: 12,
                      fontWeight: Selected ? FontWeight.w600 : FontWeight.w400,
                      color: Selected ? Fg : FgMuted,
                    ),
                  ),
                ),
                const SizedBox(width: 4),
                InkWell(
                  borderRadius: BorderRadius.circular(4),
                  onTap: OnClose,
                  child: Padding(
                    padding: const EdgeInsets.all(3),
                    child: Icon(
                      Icons.close_rounded,
                      size: 13.5,
                      color: Selected ? FgMuted : FgMuted.withValues(alpha: 0.55),
                    ),
                  ),
                ),
              ],
            ),
          ),
        ),
      ),
    );
  }
}
