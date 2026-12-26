import 'dart:math' as math;
import 'dart:ui' show ImageFilter;

import 'package:material_ui/material_ui.dart';

import '../../desktop/core/os_icons.dart';
import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import 'wallpaper.dart';

part 'components.dart';
part 'workbench.dart';
part 'gallery.dart';
part 'resume.dart';
part 'sheets.dart';

/// 独立设计入口。只使用下方样例，不初始化工作区、账号、发现服务或平台会话。
void main() => runApp(const DesignLab());

enum Concept {
  Workbench('A', '双栏工作台'),
  Gallery('B', '壁纸画廊'),
  Resume('C', '最近连接');

  const Concept(this.Code, this.Title);
  final String Code;
  final String Title;
}

enum Scenario {
  Mixed('多台设备'),
  Single('单台在线'),
  Checking('正在检测'),
  Plain('无壁纸'),
  Offline('全部离线'),
  Empty('首次使用');

  const Scenario(this.Title);
  final String Title;
}

enum _Presence { Online, Checking, Offline }

class _Peer {
  const _Peer(
    this.Name,
    this.System,
    this.Wall,
    this.Route,
    this.Last,
    this.Address, {
    this.State = _Presence.Online,
  });

  final String Name;
  final String System;
  final DeskArt Wall;
  final _Presence State;
  final String Route;
  final String Last;
  final String Address;
  bool get Online => State == _Presence.Online;
  bool get Checking => State == _Presence.Checking;
  String get Status => Online
      ? '在线'
      : Checking
      ? '检测中'
      : '离线';
  bool get Local => Route == '局域网';
  String get Summary => Online
      ? '$System  ·  $Route'
      : Checking
      ? '检测中  ·  $Address'
      : '上次在线  $Last';
  bool Matches(String Text) => '$Name $Address $Route $System'
      .toLowerCase()
      .contains(Text.trim().toLowerCase());
}

const _Samples = [
  _Peer('书房工作站', 'Windows 11', DeskArt.Sunset, '局域网', '8 分钟前', '192.0.2.11'),
  _Peer('公司电脑', 'Windows 11', DeskArt.Kite, '异地', '今天 09:24', '192.0.2.12'),
  _Peer('客厅主机', 'Windows 10', DeskArt.Lake, '局域网', '昨天 21:06', '192.0.2.13'),
  _Peer(
    '旅途笔记本',
    'Ubuntu',
    DeskArt.Neutral,
    '异地',
    '昨天 16:30',
    '192.0.2.14',
    State: _Presence.Offline,
  ),
  _Peer(
    '剪辑室',
    'Windows 11',
    DeskArt.Neutral,
    '局域网',
    '周三 14:08',
    '192.0.2.15',
    State: _Presence.Offline,
  ),
];

List<_Peer> _WithoutArt({bool Checking = false}) => [
  for (final Peer in _Samples)
    _Peer(
      Peer.Name,
      Peer.System,
      DeskArt.Neutral,
      Peer.Route,
      Peer.Last,
      Peer.Address,
      State: Checking ? _Presence.Checking : Peer.State,
    ),
];
final _Plain = _WithoutArt();
final _Checking = _WithoutArt(Checking: true);

const _Tabs = [
  (Glyph: ColorOsGlyph.Devices, Label: '我的设备'),
  (Glyph: ColorOsGlyph.Assist, Label: '远程协助'),
  (Glyph: ColorOsGlyph.Account, Label: '我的'),
];

class DesignLab extends StatefulWidget {
  const DesignLab({
    super.key,
    this.Initial = Concept.Workbench,
    this.Data = Scenario.Mixed,
    this.Night,
    this.ShowControls = true,
    this.PreviewFont,
  });

  final Concept Initial;
  final Scenario Data;
  final bool? Night;
  final bool ShowControls;
  final String? PreviewFont;

  @override
  State<DesignLab> createState() => _DesignLabState();
}

class _DesignLabState extends State<DesignLab> {
  late bool? _Night = widget.Night;

  ThemeData _Theme(Brightness Value) {
    final Base = BuildColorOsTheme(Value);
    if (widget.PreviewFont == null) return Base;
    return Base.copyWith(
      textTheme: Base.textTheme.apply(fontFamily: widget.PreviewFont),
    );
  }

  @override
  Widget build(BuildContext Context) => MaterialApp(
    title: '纸鸢 · 移动端设计预览',
    debugShowCheckedModeBanner: false,
    theme: _Theme(Brightness.light),
    darkTheme: _Theme(Brightness.dark),
    themeMode: _Night == null
        ? ThemeMode.system
        : _Night!
        ? ThemeMode.dark
        : ThemeMode.light,
    home: _Home(
      Initial: widget.Initial,
      Data: widget.Data,
      ShowControls: widget.ShowControls,
      OnTheme: (Value) => setState(() => _Night = Value),
    ),
  );
}

class _Home extends StatefulWidget {
  const _Home({
    required this.Initial,
    required this.Data,
    required this.ShowControls,
    required this.OnTheme,
  });
  final Concept Initial;
  final Scenario Data;
  final bool ShowControls;
  final ValueChanged<bool> OnTheme;

  @override
  State<_Home> createState() => _HomeState();
}

class _HomeState extends State<_Home> {
  late Concept _Version = widget.Initial;
  late Scenario _Data = widget.Data;
  late bool _Controls = widget.ShowControls;
  late _Peer _Chosen = _Peers.firstOrNull ?? _Samples.first;
  int _Tab = 0;
  String _Filter = '全部';
  bool _Receive = false;

  List<_Peer> get _Peers => switch (_Data) {
    Scenario.Mixed => _Samples,
    Scenario.Plain => _Plain,
    Scenario.Checking => _Checking,
    Scenario.Single => [_Samples.first, ..._Samples.skip(3)],
    Scenario.Offline => _Samples.skip(3).toList(),
    Scenario.Empty => const [],
  };
  List<_Peer> get _Online => _Peers.where((Peer) => Peer.Online).toList();
  List<_Peer> get _Unavailable => _Peers.where((Peer) => !Peer.Online).toList();
  String get _UnavailableTitle => _Data == Scenario.Checking ? '正在检测' : '离线';
  bool get _Dark => Theme.of(context).brightness == Brightness.dark;
  Color get _Ink => _Dark ? const Color(0xfff1f3fa) : const Color(0xff161b24);
  Color get _Muted => _Dark ? const Color(0xffaeb6c3) : const Color(0xff5d6777);
  Color get _Blue => _Dark ? const Color(0xff89beff) : const Color(0xff0064ce);
  Color get _Surface => ColorOsPalette.Surface(_Dark);
  Color get _Soft => _Dark ? const Color(0xff292c32) : const Color(0xfff1f4f8);
  Color get _Stroke => ColorOsPalette.Hairline(_Dark);
  Color get _Green => _Dark ? const Color(0xff61e8b4) : const Color(0xff007956);
  Duration get _Motion => MediaQuery.disableAnimationsOf(context)
      ? Duration.zero
      : const Duration(milliseconds: 240);

  void _Select(_Peer Peer) => setState(() {
    _Chosen = Peer;
    _Tab = 0;
  });
  void _ChangeTab(int Index) => setState(() => _Tab = Index);
  void _ChangeFilter(String Value) => setState(() => _Filter = Value);
  void _Direction(bool Value) => setState(() => _Receive = Value);
  void _ToggleControls() => setState(() => _Controls = !_Controls);

  void _SetData(Scenario Value) => setState(() {
    _Data = Value;
    _Chosen = _Peers.firstOrNull ?? _Samples.first;
    _Tab = 0;
    _Filter = '全部';
  });

  void _SetVersion(Concept Value) => setState(() {
    _Version = Value;
    _Tab = 0;
    _Filter = '全部';
  });

  Widget _Toolbar() => Material(
    color: _Surface,
    child: Row(
      children: [
        const SizedBox(width: 8),
        Expanded(
          child: LayoutBuilder(
            builder: (Context, Bounds) {
              final Full =
                  Bounds.maxWidth >=
                  MediaQuery.textScalerOf(Context).scale(380);
              return Row(
                children: [
                  for (final Value in Concept.values)
                    Expanded(
                      child: TextButton(
                        key: ValueKey('version-${Value.Code}'),
                        style: TextButton.styleFrom(
                          foregroundColor: _Version == Value ? _Blue : _Muted,
                          padding: EdgeInsets.zero,
                          backgroundColor: _Version == Value
                              ? _Blue.withValues(alpha: .1)
                              : null,
                        ),
                        onPressed: () => _SetVersion(Value),
                        child: Text(
                          Full ? '${Value.Code}  ${Value.Title}' : Value.Code,
                          maxLines: 1,
                        ),
                      ),
                    ),
                ],
              );
            },
          ),
        ),
        PopupMenuButton<Scenario>(
          tooltip: '切换样例',
          initialValue: _Data,
          icon: const Icon(PaperKiteSymbols.SlidersHorizontal, size: 19),
          onSelected: _SetData,
          itemBuilder: (_) => [
            for (final Value in Scenario.values)
              PopupMenuItem(value: Value, child: Text(Value.Title)),
          ],
        ),
        IconButton(
          tooltip: '切换明暗',
          onPressed: () => widget.OnTheme(!_Dark),
          icon: Icon(
            _Dark ? Icons.light_mode_outlined : Icons.dark_mode_outlined,
            size: 20,
          ),
        ),
        IconButton(
          tooltip: '隐藏预览栏，点纸鸢图标恢复',
          onPressed: _ToggleControls,
          icon: const Icon(PaperKiteSymbols.X, size: 19),
        ),
      ],
    ),
  );

  @override
  Widget build(BuildContext Context) => Scaffold(
    backgroundColor: _Soft,
    body: SafeArea(
      child: Column(
        children: [
          if (_Controls) _Toolbar(),
          Expanded(
            child: LayoutBuilder(
              builder: (Context, Bounds) {
                final Scale = MediaQuery.textScalerOf(Context).scale(1);
                final Wide =
                    Bounds.maxWidth >= 840 &&
                    Bounds.maxHeight >= 460 &&
                    Scale <= 1.35;
                final Split =
                    Wide && _Version == Concept.Workbench && _Peers.isNotEmpty;
                final Body = switch (_Tab) {
                  _ when Split => _Workbench(Bounds),
                  1 => _Assistance(),
                  2 => _Profile(),
                  _ when _Peers.isEmpty => _Welcome(),
                  _ => switch (_Version) {
                    Concept.Workbench => _Directory(Bounds),
                    Concept.Gallery => _Gallery(Bounds),
                    Concept.Resume => _Resume(Bounds, Wide),
                  },
                };
                return Stack(
                  fit: StackFit.expand,
                  children: [
                    Body,
                    if (!Split)
                      Positioned(
                        bottom: 0,
                        left: 0,
                        right: 0,
                        child: LiquidGlassTabBar(
                          Items: _Tabs,
                          SelectedIndex: _Tab,
                          OnSelected: _ChangeTab,
                          TrailingAction:
                              _Tab == 0 &&
                                  _Version == Concept.Gallery &&
                                  _Peers.isNotEmpty
                              ? LuminousActionOrb(
                                  Symbol: PaperKiteSymbols.Plus,
                                  TooltipText: '添加设备',
                                  Tone: ColorOsPalette.Accent(_Dark),
                                  OnPressed: _Add,
                                )
                              : null,
                        ),
                      ),
                  ],
                );
              },
            ),
          ),
        ],
      ),
    ),
  );
}
