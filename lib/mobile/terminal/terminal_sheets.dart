part of 'terminal_page.dart';

extension _TerminalSheets on TerminalPageState {
  Future<void> _ShowToolsSheetImpl() async {
    final Active = _Session?.Ready == true;
    final Tokens = _Tokens(context);
    final S = _Settings;

    await showModalBottomSheet<void>(
      context: context,
      backgroundColor: Tokens.SurfaceRaised,
      showDragHandle: true,
      builder: (Sheet) => StatefulBuilder(
        builder: (Sheet, RefreshSheet) {
          final Cur = _Settings;
          final CurTokens = Cur.ResolveTheme(Theme.of(Sheet).brightness);
          return SafeArea(
            child: SingleChildScrollView(
              padding: const EdgeInsets.fromLTRB(18, 2, 18, 20),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  Text(
                    '终端选项',
                    style: TextStyle(
                      fontSize: 17,
                      fontWeight: FontWeight.w700,
                      color: CurTokens.Fg,
                    ),
                  ),
                  const SizedBox(height: 14),
                  Row(
                    children: [
                      Text(
                        '字体大小',
                        style: TextStyle(
                          fontSize: 14.5,
                          fontWeight: FontWeight.w500,
                          color: CurTokens.Fg,
                        ),
                      ),
                      const Spacer(),
                      _StepChip(
                        Label: 'A-',
                        Tokens: CurTokens,
                        OnTap: Cur.FontSize <= 10
                            ? null
                            : () {
                                HapticCue.Detent();
                                unawaited(
                                  _SettingsStore.Update(
                                    Cur.CopyWith(FontSize: Cur.FontSize - 1),
                                  ),
                                );
                                RefreshSheet(() {});
                              },
                      ),
                      Padding(
                        padding: const EdgeInsets.symmetric(horizontal: 12),
                        child: Text(
                          '${Cur.FontSize.toStringAsFixed(1)}px',
                          style: TextStyle(
                            fontSize: 13.5,
                            fontWeight: FontWeight.w600,
                            fontFeatures: const [FontFeature.tabularFigures()],
                            color: CurTokens.Fg,
                          ),
                        ),
                      ),
                      _StepChip(
                        Label: 'A+',
                        Tokens: CurTokens,
                        OnTap: Cur.FontSize >= 32
                            ? null
                            : () {
                                HapticCue.Detent();
                                unawaited(
                                  _SettingsStore.Update(
                                    Cur.CopyWith(FontSize: Cur.FontSize + 1),
                                  ),
                                );
                                RefreshSheet(() {});
                              },
                      ),
                    ],
                  ),
                  const SizedBox(height: 12),
                  Row(
                    children: [
                      Text(
                        '终端主题',
                        style: TextStyle(
                          fontSize: 14.5,
                          fontWeight: FontWeight.w500,
                          color: CurTokens.Fg,
                        ),
                      ),
                      const Spacer(),
                      _StepChip(
                        Label: '深色',
                        Selected: CurTokens.IsDark,
                        Tokens: CurTokens,
                        OnTap: () {
                          HapticCue.Detent();
                          unawaited(
                            _SettingsStore.Update(
                              Cur.CopyWith(
                                ThemeVariant: TerminalThemeVariant.VscodeDark,
                              ),
                            ),
                          );
                          RefreshSheet(() {});
                        },
                      ),
                      const SizedBox(width: 8),
                      _StepChip(
                        Label: '浅色',
                        Selected: !CurTokens.IsDark,
                        Tokens: CurTokens,
                        OnTap: () {
                          HapticCue.Detent();
                          unawaited(
                            _SettingsStore.Update(
                              Cur.CopyWith(
                                ThemeVariant: TerminalThemeVariant.VscodeLight,
                              ),
                            ),
                          );
                          RefreshSheet(() {});
                        },
                      ),
                    ],
                  ),
                  Divider(height: 22, thickness: 0.5, color: CurTokens.Border),
                  ListTile(
                    dense: true,
                    contentPadding: EdgeInsets.zero,
                    leading: Icon(Icons.tune_rounded, color: CurTokens.Accent, size: 20),
                    title: Text(
                      '全部终端设置',
                      style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                    ),
                    subtitle: Text(
                      '字体、光标、WebGL、Shell 集成、无障碍 · 渲染：$_RendererMode',
                      style: TextStyle(color: CurTokens.FgMuted, fontSize: 12),
                    ),
                    onTap: () {
                      Navigator.pop(Sheet);
                      unawaited(OpenSettingsPage());
                    },
                  ),
                  if (_History.Commands.isNotEmpty)
                    ListTile(
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      leading: Icon(Icons.history_rounded, color: CurTokens.Accent, size: 20),
                      title: Text(
                        '最近命令（${_History.Commands.length}）',
                        style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                      ),
                      onTap: Active
                          ? () {
                              Navigator.pop(Sheet);
                              unawaited(_PickRecentCommand());
                            }
                          : null,
                    ),
                  if (_History.Cwds.isNotEmpty)
                    ListTile(
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      leading: Icon(Icons.folder_open_rounded, color: CurTokens.Accent, size: 20),
                      title: Text(
                        '最近目录（${_History.Cwds.length}）',
                        style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                      ),
                      onTap: Active
                          ? () {
                              Navigator.pop(Sheet);
                              unawaited(_PickRecentCwd());
                            }
                          : null,
                    ),
                  if (widget.Project?.Commands.isNotEmpty == true)
                    ListTile(
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      leading: Icon(Icons.code_rounded, color: CurTokens.Accent, size: 20),
                      title: Text(
                        '项目常用命令',
                        style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                      ),
                      subtitle: Text(
                        '${widget.Project!.Commands.length} 条预设命令',
                        style: TextStyle(color: CurTokens.FgMuted, fontSize: 12),
                      ),
                      onTap: Active
                          ? () {
                              Navigator.pop(Sheet);
                              unawaited(_PickProjectCommand());
                            }
                          : null,
                    ),
                  ListTile(
                    dense: true,
                    contentPadding: EdgeInsets.zero,
                    leading: Icon(
                      _WatchTask
                          ? Icons.notifications_active_rounded
                          : Icons.notifications_none_rounded,
                      color: _WatchTask ? CurTokens.Accent : CurTokens.FgMuted,
                      size: 20,
                    ),
                    title: Text(
                      _WatchTask ? '已开启命令完成提醒' : '命令完成提醒',
                      style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                    ),
                    subtitle: Text(
                      '耗时构建或脚本结束后推送系统通知',
                      style: TextStyle(color: CurTokens.FgMuted, fontSize: 12),
                    ),
                    onTap: () {
                      HapticCue.Toggle(!_WatchTask);
                      _SetState(() => _WatchTask = !_WatchTask);
                      RefreshSheet(() {});
                    },
                  ),
                  ListTile(
                    dense: true,
                    contentPadding: EdgeInsets.zero,
                    leading: Icon(Icons.preview_outlined, color: CurTokens.FgMuted, size: 20),
                    title: Text(
                      '受限开发服务预览',
                      style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                    ),
                    onTap: () {
                      Navigator.pop(Sheet);
                      Navigator.push(
                        context,
                        ColorOsPageRoute(
                          (_) => DevPreviewPage(
                            widget.Peer,
                            widget.Identity,
                            DefaultLabel: widget.Project?.Name ?? '',
                          ),
                        ),
                      );
                    },
                  ),
                  if (Active) ...[
                    Divider(height: 16, thickness: 0.5, color: CurTokens.Border),
                    ListTile(
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      leading: Icon(
                        Icons.pause_circle_outline_rounded,
                        color: CurTokens.FgMuted,
                        size: 20,
                      ),
                      title: Text(
                        '分离并保留会话（10 分钟）',
                        style: TextStyle(color: CurTokens.Fg, fontSize: 14.5),
                      ),
                      onTap: () {
                        Navigator.pop(Sheet);
                        _Detach();
                      },
                    ),
                    ListTile(
                      dense: true,
                      contentPadding: EdgeInsets.zero,
                      leading: const Icon(
                        Icons.power_settings_new_rounded,
                        color: Color(0xFFEF4444),
                        size: 20,
                      ),
                      title: Text(
                        S.ConfirmOnKill ? '结束终端进程…' : '结束终端进程',
                        style: const TextStyle(
                          color: Color(0xFFEF4444),
                          fontSize: 14.5,
                          fontWeight: FontWeight.w600,
                        ),
                      ),
                      onTap: () {
                        Navigator.pop(Sheet);
                        unawaited(_ConfirmAndEndSession());
                      },
                    ),
                  ],
                ],
              ),
            ),
          );
        },
      ),
    );
  }

  Future<void> _PickRecentCommand() async {
    final Selected = await showModalBottomSheet<String>(
      context: context,
      showDragHandle: true,
      builder: (Sheet) => SafeArea(
        child: ListView(
          shrinkWrap: true,
          padding: const EdgeInsets.fromLTRB(16, 0, 16, 16),
          children: [
            for (final Entry in _History.Commands)
              ListTile(
                title: Text(
                  Entry.CommandLine,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    fontFamily: TerminalSettings.AppPrimaryFontFamily,
                    fontFamilyFallback: TerminalSettings.AppFontFallback,
                    fontSize: 13,
                  ),
                ),
                subtitle: Text(
                  Entry.Cwd,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(fontSize: 11),
                ),
                onTap: () => Navigator.pop(Sheet, Entry.CommandLine),
              ),
          ],
        ),
      ),
    );
    if (Selected != null && mounted && _Session?.Ready == true) {
      HapticCue.Confirm();
      _Input(Selected);
    }
  }

  Future<void> _PickRecentCwd() async {
    final IsWin = _Bookmark?.Shell.toLowerCase().contains('power') ?? true;
    final Selected = await showModalBottomSheet<String>(
      context: context,
      showDragHandle: true,
      builder: (Sheet) => SafeArea(
        child: ListView(
          shrinkWrap: true,
          padding: const EdgeInsets.fromLTRB(16, 0, 16, 16),
          children: [
            for (final Dir in _History.Cwds)
              ListTile(
                leading: const Icon(Icons.folder_outlined, size: 18),
                title: Text(
                  Dir,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    fontFamily: TerminalSettings.AppPrimaryFontFamily,
                    fontFamilyFallback: TerminalSettings.AppFontFallback,
                    fontSize: 12.5,
                  ),
                ),
                onTap: () => Navigator.pop(Sheet, Dir),
              ),
          ],
        ),
      ),
    );
    if (Selected != null && mounted && _Session?.Ready == true) {
      HapticCue.Confirm();
      _Input(TerminalHistoryStore.FormatCdCommand(Selected, IsWindows: IsWin));
    }
  }

  Future<void> _PickProjectCommand() async {
    final Commands = widget.Project?.Commands;
    if (Commands == null || Commands.isEmpty) return;
    final Selected = await showModalBottomSheet<String>(
      context: context,
      showDragHandle: true,
      builder: (Sheet) => SafeArea(
        child: ListView(
          shrinkWrap: true,
          padding: const EdgeInsets.fromLTRB(16, 0, 16, 16),
          children: [
            for (final Entry in Commands.entries)
              ListTile(
                title: Text(Entry.key),
                subtitle: Text(
                  Entry.value,
                  maxLines: 1,
                  overflow: TextOverflow.ellipsis,
                  style: const TextStyle(
                    fontFamily: TerminalSettings.AppPrimaryFontFamily,
                    fontFamilyFallback: TerminalSettings.AppFontFallback,
                    fontSize: 12,
                  ),
                ),
                onTap: () => Navigator.pop(Sheet, Entry.value),
              ),
          ],
        ),
      ),
    );
    if (Selected != null && mounted && _Session?.Ready == true) {
      HapticCue.Confirm();
      _Input('${Selected.replaceAll('\r\n', '\n').replaceAll('\n', '\r')}\r');
    }
  }
}

class _StepChip extends StatelessWidget {
  const _StepChip({
    required this.Label,
    required this.Tokens,
    this.Selected = false,
    required this.OnTap,
  });

  final String Label;
  final TerminalThemeTokens Tokens;
  final bool Selected;
  final VoidCallback? OnTap;

  @override
  Widget build(BuildContext Context) {
    final Bg = Selected
        ? Tokens.Accent.withValues(alpha: Tokens.IsDark ? 0.24 : 0.14)
        : Tokens.Surface;
    final Fg = Selected ? Tokens.Accent : Tokens.Fg;
    return Material(
      color: Bg,
      borderRadius: BorderRadius.circular(10),
      child: InkWell(
        borderRadius: BorderRadius.circular(10),
        onTap: OnTap,
        child: Padding(
          padding: const EdgeInsets.symmetric(horizontal: 14, vertical: 7),
          child: Text(
            Label,
            style: TextStyle(
              fontSize: 13,
              fontWeight: FontWeight.w600,
              color: OnTap == null ? Fg.withValues(alpha: 0.35) : Fg,
            ),
          ),
        ),
      ),
    );
  }
}
