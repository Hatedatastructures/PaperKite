part of 'terminal_page.dart';

extension _TerminalToolbarUi on TerminalPageState {
  Widget _KeyCap(
    TerminalThemeTokens Tokens,
    String Label,
    VoidCallback? OnTap, {
    VoidCallback? OnDoubleTap,
    bool Highlighted = false,
    bool AccentDanger = false,
    IconData? LeadingIcon,
    bool ShowDot = false,
  }) {
    final Bg = Highlighted
        ? Tokens.Accent
        : AccentDanger
        ? const Color(0xFFEF4444).withValues(alpha: Tokens.IsDark ? 0.14 : 0.10)
        : Tokens.SurfaceRaised;
    final Fg = Highlighted
        ? (Tokens.IsDark ? const Color(0xFF0A0A0A) : Colors.white)
        : AccentDanger
        ? (Tokens.IsDark ? const Color(0xFFFCA5A5) : const Color(0xFFDC2626))
        : Tokens.Fg;
    return Padding(
      padding: const EdgeInsets.only(right: 5),
      child: Material(
        color: Bg,
        shape: RoundedRectangleBorder(
          borderRadius: BorderRadius.circular(6),
          side: BorderSide(
            color: Highlighted ? Colors.transparent : Tokens.Border,
            width: 0.7,
          ),
        ),
        child: InkWell(
          borderRadius: BorderRadius.circular(6),
          onTap: OnTap,
          onDoubleTap: OnDoubleTap,
          child: ConstrainedBox(
            constraints: const BoxConstraints(minWidth: 38, minHeight: 34),
            child: Padding(
              padding: const EdgeInsets.symmetric(horizontal: 9, vertical: 5),
              child: Row(
                mainAxisSize: MainAxisSize.min,
                mainAxisAlignment: MainAxisAlignment.center,
                children: [
                  if (LeadingIcon != null) ...[
                    Icon(
                      LeadingIcon,
                      size: 12,
                      color: OnTap == null ? Fg.withValues(alpha: 0.35) : Fg,
                    ),
                    const SizedBox(width: 4),
                  ] else if (ShowDot) ...[
                    Container(
                      width: 5,
                      height: 5,
                      decoration: BoxDecoration(
                        shape: BoxShape.circle,
                        color: OnTap == null ? Fg.withValues(alpha: 0.35) : Fg,
                      ),
                    ),
                    const SizedBox(width: 4),
                  ],
                  Text(
                    Label,
                    style: TextStyle(
                      fontFamily: TerminalSettings.AppPrimaryFontFamily,
                      fontFamilyFallback: TerminalSettings.AppFontFallback,
                      fontSize: 11.5,
                      fontWeight: FontWeight.w600,
                      fontFeatures: const [FontFeature.tabularFigures()],
                      color: OnTap == null ? Fg.withValues(alpha: 0.35) : Fg,
                    ),
                  ),
                ],
              ),
            ),
          ),
        ),
      ),
    );
  }

  Widget _KeyDivider(TerminalThemeTokens Tokens) => Container(
    width: 1,
    height: 18,
    margin: const EdgeInsets.only(left: 2, right: 7),
    color: Tokens.Border,
  );

  Widget _TogglePill(
    TerminalThemeTokens Tokens,
    String Label,
    bool Active,
    String TooltipText,
    VoidCallback OnTap,
  ) => Tooltip(
    message: TooltipText,
    child: InkWell(
      borderRadius: BorderRadius.circular(4),
      onTap: OnTap,
      child: Container(
        margin: const EdgeInsets.symmetric(horizontal: 1.5),
        padding: const EdgeInsets.symmetric(horizontal: 5, vertical: 3),
        decoration: BoxDecoration(
          color: Active
              ? Tokens.Accent.withValues(alpha: Tokens.IsDark ? 0.28 : 0.16)
              : Colors.transparent,
          borderRadius: BorderRadius.circular(4),
          border: Border.all(
            color: Active ? Tokens.Accent : Colors.transparent,
            width: 0.8,
          ),
        ),
        child: Text(
          Label,
          style: TextStyle(
            fontFamily: TerminalSettings.AppPrimaryFontFamily,
            fontFamilyFallback: TerminalSettings.AppFontFallback,
            fontSize: 11,
            fontWeight: FontWeight.w600,
            color: Active ? Tokens.Accent : Tokens.FgMuted,
          ),
        ),
      ),
    ),
  );

  Widget _BuildWorkspaceBody(BuildContext Context) {
    final Tokens = _Tokens(Context);
    final Active = _Session?.Ready == true;
    final Takeover = _Spectator && _Running;
    final ShowStatusBanner = Takeover || (!Active && _LocalReady);
    final StatusDot = Active
        ? const Color(0xFF23D18B)
        : (_Ended ? const Color(0xFF94A3B8) : const Color(0xFFF59E0B));

    return ColoredBox(
      color: Tokens.Canvas,
      child: Column(
        children: [
          // 保持无障碍 liveRegion 始终挂载，但不占正常会话的垂直空间。
          Semantics(
            liveRegion: true,
            label: _Announcement.isNotEmpty ? _Announcement : _Status,
            child: const SizedBox.shrink(),
          ),

          // 仅在异常/旁观/断开/未连接时呈现纤细提示条（健康会话零视觉杂讯，对齐 VS Code）。
          if (ShowStatusBanner)
            Container(
              height: 30,
              padding: const EdgeInsets.symmetric(horizontal: 12),
              decoration: BoxDecoration(
                color: Tokens.Surface,
                border: Border(
                  bottom: BorderSide(color: Tokens.Border, width: 0.6),
                ),
              ),
              child: Row(
                children: [
                  Container(
                    width: 6,
                    height: 6,
                    decoration: BoxDecoration(
                      shape: BoxShape.circle,
                      color: StatusDot,
                    ),
                  ),
                  const SizedBox(width: 8),
                  Expanded(
                    child: Text(
                      '$_Status'
                      '${_Bookmark != null ? ' · ${_Bookmark!.Shell}' : ''}'
                      '${_LastExitCode != null ? ' · 退出 $_LastExitCode' : ''}',
                      maxLines: 1,
                      overflow: TextOverflow.ellipsis,
                      style: TextStyle(
                        fontFamily: TerminalSettings.AppPrimaryFontFamily,
                        fontFamilyFallback: TerminalSettings.AppFontFallback,
                        fontSize: 11.5,
                        color: Tokens.FgMuted,
                        fontFeatures: const [FontFeature.tabularFigures()],
                      ),
                    ),
                  ),
                  if (Takeover || (!_Running && !_Ended && _LocalReady))
                    InkWell(
                      borderRadius: BorderRadius.circular(5),
                      onTap: () {
                        HapticCue.Confirm();
                        if (Takeover) {
                          _Session?.Detach();
                          _SetState(() {
                            _Spectator = false;
                            _Takeover = true;
                            _Running = false;
                          });
                        }
                        unawaited(_Connect());
                      },
                      child: Container(
                        padding: const EdgeInsets.symmetric(
                          horizontal: 8,
                          vertical: 2,
                        ),
                        decoration: BoxDecoration(
                          color: Tokens.Accent.withValues(alpha: 0.16),
                          borderRadius: BorderRadius.circular(5),
                          border: Border.all(
                            color: Tokens.Accent.withValues(alpha: 0.35),
                            width: 0.6,
                          ),
                        ),
                        child: Text(
                          Takeover ? '接管输入' : '重新连接',
                          style: TextStyle(
                            fontSize: 11,
                            fontWeight: FontWeight.w600,
                            color: Tokens.Accent,
                          ),
                        ),
                      ),
                    ),
                ],
              ),
            ),

          // Quick Fix 失败命令建议栏（需点击确认，绝不自动执行）
          if (_QuickFixes.isNotEmpty)
            Container(
              padding: const EdgeInsets.symmetric(horizontal: 10, vertical: 4),
              decoration: BoxDecoration(
                color: Tokens.SurfaceRaised,
                border: Border(
                  bottom: BorderSide(color: Tokens.Border, width: 0.6),
                ),
              ),
              child: SingleChildScrollView(
                scrollDirection: Axis.horizontal,
                child: Row(
                  children: [
                    Icon(Icons.lightbulb_outline_rounded, size: 14, color: Tokens.Accent),
                    const SizedBox(width: 6),
                    for (final Fix in _QuickFixes)
                      Padding(
                        padding: const EdgeInsets.only(right: 6),
                        child: ActionChip(
                          visualDensity: VisualDensity.compact,
                          label: Text(
                            Fix.Label,
                            style: TextStyle(
                              fontFamily: TerminalSettings.AppPrimaryFontFamily,
                              fontFamilyFallback: TerminalSettings.AppFontFallback,
                              fontSize: 11.5,
                              color: Tokens.Fg,
                            ),
                          ),
                          onPressed: () {
                            _Input(Fix.Command);
                            _SetState(() => _QuickFixes = const []);
                          },
                        ),
                      ),
                    IconButton(
                      visualDensity: VisualDensity.compact,
                      tooltip: '关闭提示',
                      icon: Icon(Icons.close_rounded, size: 15, color: Tokens.FgMuted),
                      onPressed: () => _SetState(() => _QuickFixes = const []),
                    ),
                  ],
                ),
              ),
            ),

          // 终端主画布 + VS Code 浮动搜索框
          Expanded(
            child: Stack(
              fit: StackFit.expand,
              children: [
                WebViewWidget(controller: _Web),
                if (_Searching)
                  Positioned(
                    top: 8,
                    right: 12,
                    child: _BuildFloatingFindWidget(Tokens),
                  ),
                if (!_LocalReady)
                  ColoredBox(
                    color: Tokens.Canvas,
                    child: Center(
                      child: Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          SizedBox(
                            width: 14,
                            height: 14,
                            child: CircularProgressIndicator(
                              strokeWidth: 1.8,
                              color: Tokens.FgMuted,
                            ),
                          ),
                          const SizedBox(width: 10),
                          Text(
                            _Status,
                            style: TextStyle(
                              fontFamily: TerminalSettings.AppPrimaryFontFamily,
                              fontFamilyFallback: TerminalSettings.AppFontFallback,
                              fontSize: 12.5,
                              color: Tokens.FgMuted,
                            ),
                          ),
                        ],
                      ),
                    ),
                  ),
              ],
            ),
          ),

          // 扩展键坞（粘滞 Ctrl/Alt/Shift、命令导航、方向与符号、F1–F12 可折叠）
          SafeArea(
            top: false,
            child: Container(
              decoration: BoxDecoration(
                color: Tokens.Surface,
                border: Border(top: BorderSide(color: Tokens.Border, width: 0.7)),
              ),
              padding: const EdgeInsets.fromLTRB(8, 5, 4, 5),
              child: Column(
                mainAxisSize: MainAxisSize.min,
                children: [
                  if (_ShowFKeys)
                    Padding(
                      padding: const EdgeInsets.only(bottom: 5),
                      child: SingleChildScrollView(
                        scrollDirection: Axis.horizontal,
                        child: Row(
                          children: [
                            for (final Entry in const {
                              'Home': '\x1b[H',
                              'End': '\x1b[F',
                              'PgUp': '\x1b[5~',
                              'PgDn': '\x1b[6~',
                              'Ins': '\x1b[2~',
                              'Del': '\x1b[3~',
                              'F1': '\x1bOP',
                              'F2': '\x1bOQ',
                              'F3': '\x1bOR',
                              'F4': '\x1bOS',
                              'F5': '\x1b[15~',
                              'F6': '\x1b[17~',
                              'F7': '\x1b[18~',
                              'F8': '\x1b[19~',
                              'F9': '\x1b[20~',
                              'F10': '\x1b[21~',
                              'F11': '\x1b[23~',
                              'F12': '\x1b[24~',
                            }.entries)
                              _KeyCap(
                                Tokens,
                                Entry.key,
                                Active ? () => _Input(Entry.value) : null,
                              ),
                          ],
                        ),
                      ),
                    ),
                  Row(
                    children: [
                      Expanded(
                        child: SingleChildScrollView(
                          scrollDirection: Axis.horizontal,
                          child: Row(
                            children: [
                              _KeyCap(
                                Tokens,
                                'Ctrl',
                                Active
                                    ? () {
                                        HapticCue.Detent();
                                        _SetState(() {
                                          if (_Ctrl && !_CtrlLocked) {
                                            _CtrlLocked = true;
                                          } else {
                                            _Ctrl = !_Ctrl;
                                            _CtrlLocked = false;
                                          }
                                        });
                                      }
                                    : null,
                                Highlighted: _Ctrl,
                                LeadingIcon: _CtrlLocked ? Icons.lock_rounded : null,
                                ShowDot: _Ctrl && !_CtrlLocked,
                              ),
                              _KeyCap(
                                Tokens,
                                'Alt',
                                Active
                                    ? () {
                                        HapticCue.Detent();
                                        _SetState(() => _Alt = !_Alt);
                                      }
                                    : null,
                                Highlighted: _Alt,
                                ShowDot: _Alt,
                              ),
                              _KeyCap(
                                Tokens,
                                'Shift',
                                Active
                                    ? () {
                                        HapticCue.Detent();
                                        _SetState(() => _Shift = !_Shift);
                                      }
                                    : null,
                                Highlighted: _Shift,
                                ShowDot: _Shift,
                              ),
                              _KeyDivider(Tokens),
                              for (final Key in const {
                                'Esc': '\x1b',
                                'Tab': '\t',
                                '↑': '\x1b[A',
                                '↓': '\x1b[B',
                                '←': '\x1b[D',
                                '→': '\x1b[C',
                              }.entries)
                                _KeyCap(
                                  Tokens,
                                  Key.key,
                                  Active ? () => _Input(Key.value) : null,
                                ),
                              _KeyDivider(Tokens),
                              for (final Key in const {
                                '/': '/',
                                '-': '-',
                                '~': '~',
                                '|': '|',
                              }.entries)
                                _KeyCap(
                                  Tokens,
                                  Key.key,
                                  Active ? () => _Input(Key.value) : null,
                                ),
                              if (Active && _Settings.ShellIntegrationEnabled) ...[
                                _KeyDivider(Tokens),
                                _KeyCap(
                                  Tokens,
                                  '上条',
                                  () => unawaited(
                                    _Web.runJavaScript(
                                      'if (window.NavigateCommand) NavigateCommand(-1)',
                                    ),
                                  ),
                                ),
                                _KeyCap(
                                  Tokens,
                                  '下条',
                                  () => unawaited(
                                    _Web.runJavaScript(
                                      'if (window.NavigateCommand) NavigateCommand(1)',
                                    ),
                                  ),
                                ),
                              ],
                              _KeyDivider(Tokens),
                              _KeyCap(Tokens, '粘贴', Active ? _PasteClipboard : null),
                              _KeyCap(
                                Tokens,
                                _HasSelection ? '复制' : 'Ctrl+C',
                                Active ? _CopyOrInterrupt : null,
                                AccentDanger: !_HasSelection,
                              ),
                              _KeyCap(
                                Tokens,
                                _ShowFKeys ? 'F▾' : 'F▸',
                                () => _SetState(() => _ShowFKeys = !_ShowFKeys),
                              ),
                            ],
                          ),
                        ),
                      ),
                      IconButton(
                        visualDensity: VisualDensity.compact,
                        tooltip: '收起键盘',
                        color: Tokens.FgMuted,
                        onPressed: () =>
                            FocusManager.instance.primaryFocus?.unfocus(),
                        icon: const Icon(Icons.keyboard_hide_rounded, size: 18),
                      ),
                    ],
                  ),
                ],
              ),
            ),
          ),
        ],
      ),
    );
  }

  Widget _BuildFloatingFindWidget(TerminalThemeTokens Tokens) => Material(
    color: Tokens.SurfaceRaised,
    elevation: 0,
    shape: RoundedRectangleBorder(
      borderRadius: BorderRadius.circular(8),
      side: BorderSide(color: Tokens.Border, width: 0.9),
    ),
    child: Container(
      constraints: const BoxConstraints(maxWidth: 344),
      decoration: BoxDecoration(
        borderRadius: BorderRadius.circular(8),
        boxShadow: [
          BoxShadow(
            color: Colors.black.withValues(alpha: Tokens.IsDark ? 0.42 : 0.14),
            blurRadius: 16,
            offset: const Offset(0, 6),
          ),
        ],
      ),
      padding: const EdgeInsets.fromLTRB(8, 6, 4, 6),
      child: Column(
        mainAxisSize: MainAxisSize.min,
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Row(
            children: [
              Expanded(
                child: SizedBox(
                  height: 28,
                  child: TextField(
                    autofocus: true,
                    style: TextStyle(
                      fontFamily: TerminalSettings.AppPrimaryFontFamily,
                      fontFamilyFallback: TerminalSettings.AppFontFallback,
                      fontSize: 12,
                      color: Tokens.Fg,
                    ),
                    onChanged: (Value) {
                      _Query = Value;
                      _RunSearch(false);
                    },
                    onSubmitted: (_) => _RunSearch(false),
                    decoration: InputDecoration(
                      isDense: true,
                      hintText: '查找…',
                      hintStyle: TextStyle(color: Tokens.FgMuted, fontSize: 12),
                      contentPadding: const EdgeInsets.symmetric(
                        horizontal: 8,
                        vertical: 6,
                      ),
                      filled: true,
                      fillColor: Tokens.Canvas,
                      border: OutlineInputBorder(
                        borderRadius: BorderRadius.circular(5),
                        borderSide: BorderSide(color: Tokens.Border, width: 0.8),
                      ),
                      enabledBorder: OutlineInputBorder(
                        borderRadius: BorderRadius.circular(5),
                        borderSide: BorderSide(color: Tokens.Border, width: 0.8),
                      ),
                      focusedBorder: OutlineInputBorder(
                        borderRadius: BorderRadius.circular(5),
                        borderSide: BorderSide(color: Tokens.Accent, width: 1.0),
                      ),
                    ),
                  ),
                ),
              ),
              const SizedBox(width: 4),
              _TogglePill(Tokens, 'Aa', _SearchCase, '区分大小写', () {
                _SetState(() => _SearchCase = !_SearchCase);
                _RunSearch(false);
              }),
              _TogglePill(Tokens, 'ab', _SearchWholeWord, '全词匹配', () {
                _SetState(() => _SearchWholeWord = !_SearchWholeWord);
                _RunSearch(false);
              }),
              _TogglePill(Tokens, '.*', _SearchRegex, '正则表达式', () {
                _SetState(() => _SearchRegex = !_SearchRegex);
                _RunSearch(false);
              }),
              if (_Query.isNotEmpty)
                Padding(
                  padding: const EdgeInsets.symmetric(horizontal: 4),
                  child: Text(
                    _SearchCount > 0 ? '${_SearchIndex + 1}/$_SearchCount' : '无',
                    style: TextStyle(
                      fontFamily: TerminalSettings.AppPrimaryFontFamily,
                      fontFamilyFallback: TerminalSettings.AppFontFallback,
                      fontSize: 11,
                      color: _SearchCount > 0 ? Tokens.FgMuted : const Color(0xFFF14C4C),
                      fontFeatures: const [FontFeature.tabularFigures()],
                    ),
                  ),
                ),
              for (final Back in [true, false])
                InkWell(
                  borderRadius: BorderRadius.circular(4),
                  onTap: () => _RunSearch(Back),
                  child: Padding(
                    padding: const EdgeInsets.all(3),
                    child: Icon(
                      Back
                          ? Icons.keyboard_arrow_up_rounded
                          : Icons.keyboard_arrow_down_rounded,
                      size: 16,
                      color: Tokens.FgMuted,
                    ),
                  ),
                ),
              InkWell(
                borderRadius: BorderRadius.circular(4),
                onTap: ToggleSearch,
                child: Padding(
                  padding: const EdgeInsets.all(3),
                  child: Icon(Icons.close_rounded, size: 15, color: Tokens.FgMuted),
                ),
              ),
            ],
          ),
          if (_SearchError.isNotEmpty)
            Padding(
              padding: const EdgeInsets.only(top: 4, left: 2),
              child: Text(
                _SearchError,
                maxLines: 1,
                overflow: TextOverflow.ellipsis,
                style: const TextStyle(fontSize: 11, color: Color(0xFFF14C4C)),
              ),
            ),
        ],
      ),
    ),
  );
}
