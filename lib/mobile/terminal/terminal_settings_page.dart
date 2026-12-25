import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'terminal_profiles.dart';
import 'terminal_settings.dart';
import 'terminal_theme.dart';

/// VS Code 级终端设置页（分组、搜索、实时推送、重置/导出/导入与 Profile 状态展示）。
class TerminalSettingsPage extends StatefulWidget {
  const TerminalSettingsPage({
    super.key,
    required this.Store,
  });

  final TerminalSettingsStore Store;

  @override
  State<TerminalSettingsPage> createState() => _TerminalSettingsPageState();
}

class _TerminalSettingsPageState extends State<TerminalSettingsPage> {
  String _Filter = '';
  late List<TerminalProfile> _Profiles;

  @override
  void initState() {
    super.initState();
    _Profiles = TerminalProfileService.DetectLocalProfiles();
    widget.Store.addListener(_OnChanged);
  }

  @override
  void dispose() {
    widget.Store.removeListener(_OnChanged);
    super.dispose();
  }

  void _OnChanged() {
    if (mounted) setState(() {});
  }

  bool _Match(String Title, [String Subtitle = '']) {
    final Q = _Filter.trim().toLowerCase();
    if (Q.isEmpty) return true;
    return Title.toLowerCase().contains(Q) ||
        Subtitle.toLowerCase().contains(Q);
  }

  void _Update(TerminalSettings Next) => widget.Store.Update(Next);

  Future<void> _Export() async {
    await Clipboard.setData(ClipboardData(text: widget.Store.ExportJson()));
    if (mounted) {
      ScaffoldMessenger.of(context).showSnackBar(
        const SnackBar(content: Text('已复制终端设置 JSON 到剪贴板')),
      );
    }
  }

  Future<void> _Import() async {
    final Controller = TextEditingController();
    final Raw = await showDialog<String>(
      context: context,
      builder: (Ctx) => AlertDialog(
        title: const Text('导入终端设置 JSON'),
        content: TextField(
          controller: Controller,
          maxLines: 8,
          decoration: const InputDecoration(hintText: '{"fontSize": 14, ...}'),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(Ctx),
            child: const Text('取消'),
          ),
          TextButton(
            onPressed: () => Navigator.pop(Ctx, Controller.text),
            child: const Text('导入'),
          ),
        ],
      ),
    );
    Controller.dispose();
    if (Raw == null || Raw.trim().isEmpty || !mounted) return;
    try {
      await widget.Store.ImportJson(Raw);
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          const SnackBar(content: Text('已导入终端设置')),
        );
      }
    } catch (Err) {
      if (mounted) {
        ScaffoldMessenger.of(context).showSnackBar(
          SnackBar(content: Text('导入失败：$Err')),
        );
      }
    }
  }

  @override
  Widget build(BuildContext Context) {
    final S = widget.Store.Current;
    final Tokens = S.ResolveTheme(Theme.of(Context).brightness);
    return Scaffold(
      backgroundColor: Tokens.Surface,
      appBar: AppBar(
        backgroundColor: Tokens.SurfaceRaised,
        foregroundColor: Tokens.Fg,
        title: const Text('终端设置'),
        actions: [
          IconButton(
            tooltip: '导出 JSON',
            icon: const Icon(Icons.upload_outlined),
            onPressed: _Export,
          ),
          IconButton(
            tooltip: '导入 JSON',
            icon: const Icon(Icons.download_outlined),
            onPressed: _Import,
          ),
          IconButton(
            tooltip: '恢复默认',
            icon: const Icon(Icons.restart_alt_rounded),
            onPressed: () => widget.Store.Reset(),
          ),
        ],
      ),
      body: ListView(
        padding: const EdgeInsets.fromLTRB(16, 12, 16, 32),
        children: [
          TextField(
            style: TextStyle(color: Tokens.Fg),
            decoration: InputDecoration(
              prefixIcon: Icon(Icons.search_rounded, color: Tokens.FgMuted),
              hintText: '搜索设置项（字体、光标、主题、无障碍…）',
              hintStyle: TextStyle(color: Tokens.FgMuted),
              filled: true,
              fillColor: Tokens.Canvas,
              border: OutlineInputBorder(
                borderRadius: BorderRadius.circular(12),
                borderSide: BorderSide(color: Tokens.Border),
              ),
            ),
            onChanged: (V) => setState(() => _Filter = V),
          ),
          const SizedBox(height: 12),

          _Group(Tokens, '外观与主题', [
            if (_Match('主题配色', 'vscode dark light high contrast system'))
              _DropdownTile<TerminalThemeVariant>(
                Tokens: Tokens,
                Title: '主题配色',
                Value: S.ThemeVariant,
                Items: const {
                  TerminalThemeVariant.System: '跟随系统',
                  TerminalThemeVariant.VscodeDark: 'VS Code Dark+',
                  TerminalThemeVariant.VscodeLight: 'VS Code Light+',
                  TerminalThemeVariant.VscodeHighContrastDark: '高对比深色',
                  TerminalThemeVariant.VscodeHighContrastLight: '高对比浅色',
                  TerminalThemeVariant.PrimerDark: 'Primer 深色（备用）',
                  TerminalThemeVariant.PrimerLight: 'Primer 浅色（备用）',
                },
                OnChanged: (V) => _Update(S.CopyWith(ThemeVariant: V)),
              ),
            if (_Match('最小对比度', 'minimumContrastRatio'))
              _SliderTile(
                Tokens: Tokens,
                Title: '最小对比度（WCAG）',
                Value: S.MinimumContrastRatio,
                Min: 1.0,
                Max: 21.0,
                Divisions: 40,
                Label: S.MinimumContrastRatio.toStringAsFixed(1),
                OnChanged: (V) => _Update(S.CopyWith(MinimumContrastRatio: V)),
              ),
            if (_Match('GPU 加速', 'WebGL DOM fallback'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: 'GPU 加速（WebGL）',
                Value: S.GpuAcceleration,
                Items: const {'auto': '自动（失败回退 DOM）', 'on': '开启', 'off': '关闭（纯 DOM）'},
                OnChanged: (V) => _Update(S.CopyWith(GpuAcceleration: V)),
              ),
          ]),

          _Group(Tokens, '字体与排版', [
            if (_Match('跟随主界面字体', 'followAppFont Cascadia Code 主界面 字体'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '跟随主界面字体',
                Subtitle: '与主界面共享 Cascadia Code 与系统中文字体',
                Value: S.FollowAppFont,
                OnChanged: (V) => _Update(S.CopyWith(FollowAppFont: V)),
              ),
            if (!S.FollowAppFont && _Match('自定义终端字体', 'fontFamily 字体'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: '自定义终端字体',
                Value: S.FontFamily,
                Items: const {
                  TerminalSettings.DefaultFontFamily: 'Cascadia Code（主界面）',
                  "'Cascadia Mono',monospace": 'Cascadia Mono',
                  "'JetBrains Mono',monospace": 'JetBrains Mono',
                  'Consolas,monospace': 'Consolas',
                  'monospace': '系统等宽',
                },
                OnChanged: (V) => _Update(S.CopyWith(FontFamily: V)),
              ),
            if (_Match('字体大小', 'fontSize'))
              _SliderTile(
                Tokens: Tokens,
                Title: '字体大小',
                Value: S.FontSize,
                Min: 10.0,
                Max: 32.0,
                Divisions: 44,
                Label: '${S.FontSize.toStringAsFixed(1)} px',
                OnChanged: (V) => _Update(S.CopyWith(FontSize: V)),
              ),
            if (_Match('行高', 'lineHeight'))
              _SliderTile(
                Tokens: Tokens,
                Title: '行高',
                Value: S.LineHeight,
                Min: 0.9,
                Max: 2.0,
                Divisions: 22,
                Label: S.LineHeight.toStringAsFixed(2),
                OnChanged: (V) => _Update(S.CopyWith(LineHeight: V)),
              ),
            if (_Match('字体连字', 'fontLigatures'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '启用编程连字（CSS 特性）',
                Value: S.FontLigaturesEnabled,
                OnChanged: (V) => _Update(S.CopyWith(FontLigaturesEnabled: V)),
              ),
            if (_Match('Unicode 版本', 'unicode11 emoji 中文宽度'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: 'Unicode 宽度版本',
                Value: S.UnicodeVersion,
                Items: const {'11': 'Unicode 11（推荐）', '6': 'Unicode 6（兼容）'},
                OnChanged: (V) => _Update(S.CopyWith(UnicodeVersion: V)),
              ),
          ]),

          _Group(Tokens, '光标与滚动', [
            if (_Match('光标样式', 'cursorStyle'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: '光标样式',
                Value: S.CursorStyle,
                Items: const {'bar': '竖线 (bar)', 'block': '方块 (block)', 'underline': '下划线 (underline)'},
                OnChanged: (V) => _Update(S.CopyWith(CursorStyle: V)),
              ),
            if (_Match('光标闪烁', 'cursorBlink'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '光标闪烁',
                Subtitle: '默认关闭以省电',
                Value: S.CursorBlink,
                OnChanged: (V) => _Update(S.CopyWith(CursorBlink: V)),
              ),
            if (_Match('回滚行数', 'scrollback'))
              _SliderTile(
                Tokens: Tokens,
                Title: '回滚缓冲区行数',
                Value: S.Scrollback.toDouble(),
                Min: 500,
                Max: 10000,
                Divisions: 19,
                Label: '${S.Scrollback}',
                OnChanged: (V) => _Update(S.CopyWith(Scrollback: V.round())),
              ),
          ]),

          _Group(Tokens, '输入、剪贴板与安全', [
            if (_Match('IME 组合兜底', 'imeCompositionBridge 中文'))
              _SwitchTile(
                Tokens: Tokens,
                Title: 'IME 组合输入兜底',
                Subtitle: '仅在组合结束时提交一次文本',
                Value: S.ImeCompositionBridge,
                OnChanged: (V) => _Update(S.CopyWith(ImeCompositionBridge: V)),
              ),
            if (_Match('选中即复制', 'copyOnSelection'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '选中文字时自动复制',
                Value: S.CopyOnSelection,
                OnChanged: (V) => _Update(S.CopyWith(CopyOnSelection: V)),
              ),
            if (_Match('多行粘贴确认', 'enableMultiLinePasteWarning'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '多行/控制字符粘贴前确认',
                Value: S.EnableMultiLinePasteWarning,
                OnChanged: (V) =>
                    _Update(S.CopyWith(EnableMultiLinePasteWarning: V)),
              ),
            if (_Match('OSC 52 剪贴板', 'osc52ClipboardMode'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: 'OSC 52 远端剪贴板策略',
                Value: S.Osc52ClipboardMode,
                Items: const {
                  'prompt': '询问确认（推荐）',
                  'off': '禁止',
                  'allow': '直接允许',
                },
                OnChanged: (V) => _Update(S.CopyWith(Osc52ClipboardMode: V)),
              ),
            if (_Match('内联图像', 'SIXEL iTerm enableImages'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '启用内联图像（SIXEL / iTerm）',
                Subtitle: '会增加内存占用',
                Value: S.EnableImages,
                OnChanged: (V) => _Update(S.CopyWith(EnableImages: V)),
              ),
            if (_Match('结束进程确认', 'confirmOnKill'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '结束进程前弹出确认',
                Value: S.ConfirmOnKill,
                OnChanged: (V) => _Update(S.CopyWith(ConfirmOnKill: V)),
              ),
          ]),

          _Group(Tokens, 'Shell Integration 与装饰', [
            if (_Match('启用 Shell 集成', 'OSC 633'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '启用 Shell Integration（OSC 633）',
                Value: S.ShellIntegrationEnabled,
                OnChanged: (V) =>
                    _Update(S.CopyWith(ShellIntegrationEnabled: V)),
              ),
            if (_Match('命令装饰', 'decorationsEnabled gutter overviewRuler'))
              _DropdownTile<String>(
                Tokens: Tokens,
                Title: '命令装饰显示位置',
                Value: S.ShellIntegrationDecorationsEnabled,
                Items: const {
                  'both': '左侧栏 + 右侧标尺',
                  'gutter': '仅左侧栏',
                  'overviewRuler': '仅右侧标尺',
                  'never': '隐藏',
                },
                OnChanged: (V) =>
                    _Update(S.CopyWith(ShellIntegrationDecorationsEnabled: V)),
              ),
            if (_Match('置顶滚动', 'stickyScroll'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '启用置顶命令（Sticky Scroll）',
                Value: S.StickyScrollEnabled,
                OnChanged: (V) => _Update(S.CopyWith(StickyScrollEnabled: V)),
              ),
            if (_Match('命令面包屑', 'commandGuide'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '显示命令指引（cwd > cmd）',
                Value: S.ShowCommandGuide,
                OnChanged: (V) => _Update(S.CopyWith(ShowCommandGuide: V)),
              ),
          ]),

          _Group(Tokens, '无障碍与响应', [
            if (_Match('读屏模式', 'screenReaderMode ARIA'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '屏幕阅读器模式（ARIA 文本树）',
                Value: S.ScreenReaderMode,
                OnChanged: (V) => _Update(S.CopyWith(ScreenReaderMode: V)),
              ),
            if (_Match('减少动态效果', 'reducedMotion'))
              _SwitchTile(
                Tokens: Tokens,
                Title: '减少动态效果',
                Value: S.ReducedMotion,
                OnChanged: (V) => _Update(S.CopyWith(ReducedMotion: V)),
              ),
          ]),

          _Group(Tokens, '本机检测到的 Profiles（只读展示）', [
            for (final P in _Profiles)
              if (_Match(P.Name, P.Path))
                ListTile(
                  dense: true,
                  leading: Icon(
                    P.Available
                        ? Icons.check_circle_outline_rounded
                        : Icons.remove_circle_outline_rounded,
                    color: P.Available ? Tokens.Accent : Tokens.FgMuted,
                    size: 20,
                  ),
                  title: Text(P.Name, style: TextStyle(color: Tokens.Fg)),
                  subtitle: Text(
                    P.Available
                        ? '${P.Path}（远端宿主自动选型，未扩 OpenTerminal 协议）'
                        : '未检测到',
                    style: TextStyle(color: Tokens.FgMuted, fontSize: 12),
                  ),
                ),
          ]),
        ],
      ),
    );
  }

  Widget _Group(TerminalThemeTokens Tokens, String Title, List<Widget> Items) {
    if (Items.isEmpty) return const SizedBox.shrink();
    return Padding(
      padding: const EdgeInsets.only(bottom: 14),
      child: Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Padding(
            padding: const EdgeInsets.fromLTRB(4, 4, 4, 6),
            child: Text(
              Title,
              style: TextStyle(
                fontSize: 13,
                fontWeight: FontWeight.w600,
                color: Tokens.FgMuted,
              ),
            ),
          ),
          Material(
            color: Tokens.Canvas,
            shape: RoundedRectangleBorder(
              borderRadius: BorderRadius.circular(14),
              side: BorderSide(color: Tokens.Border, width: 0.7),
            ),
            clipBehavior: Clip.antiAlias,
            child: Column(children: Items),
          ),
        ],
      ),
    );
  }
}

class _SwitchTile extends StatelessWidget {
  const _SwitchTile({
    required this.Tokens,
    required this.Title,
    this.Subtitle,
    required this.Value,
    required this.OnChanged,
  });

  final TerminalThemeTokens Tokens;
  final String Title;
  final String? Subtitle;
  final bool Value;
  final ValueChanged<bool> OnChanged;

  @override
  Widget build(BuildContext Context) => SwitchListTile(
    title: Text(Title, style: TextStyle(color: Tokens.Fg, fontSize: 14)),
    subtitle: Subtitle == null
        ? null
        : Text(Subtitle!, style: TextStyle(color: Tokens.FgMuted, fontSize: 12)),
    value: Value,
    activeThumbColor: Tokens.Accent,
    onChanged: OnChanged,
  );
}

class _SliderTile extends StatelessWidget {
  const _SliderTile({
    required this.Tokens,
    required this.Title,
    required this.Value,
    required this.Min,
    required this.Max,
    required this.Divisions,
    required this.Label,
    required this.OnChanged,
  });

  final TerminalThemeTokens Tokens;
  final String Title;
  final double Value, Min, Max;
  final int Divisions;
  final String Label;
  final ValueChanged<double> OnChanged;

  @override
  Widget build(BuildContext Context) => Padding(
    padding: const EdgeInsets.fromLTRB(16, 10, 12, 4),
    child: Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(
              child: Text(Title, style: TextStyle(color: Tokens.Fg, fontSize: 14)),
            ),
            Text(
              Label,
              style: TextStyle(
                color: Tokens.Accent,
                fontSize: 13,
                fontWeight: FontWeight.w600,
              ),
            ),
          ],
        ),
        Slider(
          value: Value.clamp(Min, Max),
          min: Min,
          max: Max,
          divisions: Divisions,
          activeColor: Tokens.Accent,
          onChanged: OnChanged,
        ),
      ],
    ),
  );
}

class _DropdownTile<T> extends StatelessWidget {
  const _DropdownTile({
    required this.Tokens,
    required this.Title,
    required this.Value,
    required this.Items,
    required this.OnChanged,
  });

  final TerminalThemeTokens Tokens;
  final String Title;
  final T Value;
  final Map<T, String> Items;
  final ValueChanged<T> OnChanged;

  @override
  Widget build(BuildContext Context) => ListTile(
    title: Text(Title, style: TextStyle(color: Tokens.Fg, fontSize: 14)),
    trailing: DropdownButton<T>(
      value: Items.containsKey(Value) ? Value : Items.keys.first,
      dropdownColor: Tokens.SurfaceRaised,
      style: TextStyle(color: Tokens.Fg, fontSize: 13),
      underline: const SizedBox.shrink(),
      items: [
        for (final E in Items.entries)
          DropdownMenuItem<T>(value: E.key, child: Text(E.value)),
      ],
      onChanged: (V) {
        if (V != null) OnChanged(V);
      },
    ),
  );
}
