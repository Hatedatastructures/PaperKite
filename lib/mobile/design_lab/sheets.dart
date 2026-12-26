part of 'main.dart';

extension _PreviewRoutes on _HomeState {
  Future<T?> _Sheet<T>(Widget Body) => showModalBottomSheet<T>(
    context: context,
    backgroundColor: _Surface,
    isScrollControlled: true,
    useSafeArea: true,
    showDragHandle: true,
    constraints: const BoxConstraints(maxWidth: 560),
    builder: (Context) => SafeArea(
      top: false,
      child: Padding(
        padding: EdgeInsets.only(
          bottom: MediaQuery.viewInsetsOf(Context).bottom,
        ),
        child: SingleChildScrollView(
          padding: const EdgeInsets.fromLTRB(22, 0, 22, 28),
          child: Body,
        ),
      ),
    ),
  );

  void _Inspect(_Peer Peer) {
    _Sheet<void>(_DeviceDetails(Peer, 201, InSheet: true));
  }

  void _Message(String Title, String Content) {
    _Sheet<void>(
      Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        mainAxisSize: MainAxisSize.min,
        children: [
          _Text(Title, 23, Weight: FontWeight.w600, Lines: null),
          const SizedBox(height: 14),
          _Text(Content, 16, Ink: _Muted, Lines: null),
          const SizedBox(height: 24),
          _Primary('知道了', () => Navigator.pop(context)),
        ],
      ),
    );
  }

  void _Info(_Peer Peer) => _Message(
    Peer.Name,
    '${Peer.System}  ·  已配对\n${Peer.Route}  ·  ${Peer.Address}\n${Peer.Online ? '上次连接' : '上次在线'}  ${Peer.Last}\n\n设计预览中的设备和地址均为示例。',
  );

  Future<void> _Search({bool Inline = false}) async {
    var Query = '';
    final Match = await _Sheet<_Peer>(
      StatefulBuilder(
        builder: (Context, Update) {
          final Found = _Peers.where((Item) => Item.Matches(Query)).toList();
          return Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              TextField(
                autofocus: true,
                onChanged: (Value) => Update(() => Query = Value),
                decoration: InputDecoration(
                  prefixIcon: const Icon(PaperKiteSymbols.Search, size: 18),
                  filled: true,
                  fillColor: _Soft,
                  hintText: '搜索设备或地址',
                ),
              ),
              const SizedBox(height: 16),
              if (Found.isEmpty)
                _Text('没有匹配的设备', 16, Ink: _Muted, AlignValue: TextAlign.center)
              else
                _Rows(Found, Select: (Item) => Navigator.pop(Context, Item)),
            ],
          );
        },
      ),
    );
    if (!mounted || Match == null) return;
    _Select(Match);
    if (_Version == Concept.Gallery ||
        (_Version == Concept.Resume && !Match.Online) ||
        (_Version == Concept.Workbench && !Inline)) {
      _Inspect(Match);
    }
  }

  void _Add() {
    _Sheet<void>(
      Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        mainAxisSize: MainAxisSize.min,
        children: [
          _Text('添加设备', 24, Weight: FontWeight.w600),
          const SizedBox(height: 10),
          _Text('在电脑端打开纸鸢，进入「本机接收」生成添加码。', 15, Lines: null, Ink: _Muted),
          const SizedBox(height: 20),
          _Option(
            PaperKiteSymbols.QrCode,
            '扫码配对',
            () => _Message('扫码配对', '用手机扫描电脑端的配对二维码。设计预览不会调用摄像头。'),
          ),
          _Option(
            PaperKiteSymbols.KeyRound,
            '输入添加码',
            () => _Message('输入添加码', '在正式版中使用电脑端提供的一次性添加码。预览不会收集添加码。'),
          ),
          const SizedBox(height: 18),
          _Primary('载入示例设备', () {
            Navigator.pop(context);
            _SetData(Scenario.Mixed);
          }),
        ],
      ),
    );
  }

  void _Launch(_Peer Peer, [String Mode = '桌面']) {
    if (!Peer.Online) return;
    _Select(Peer);
    if (Mode != '桌面' && Mode != '仅观看') {
      final Content = switch (Mode) {
        '文件' => '单独收发文件，无需进入桌面。',
        '终端' => '查看或新建终端会话。',
        _ => '将这台设备用作电脑的扩展显示器。',
      };
      _Message('${Peer.Name} · $Mode', '$Content\n\n当前为交互预览，未向设备发送请求。');
      return;
    }
    Navigator.push<void>(
      context,
      MaterialPageRoute(
        builder: (Context) => Scaffold(
          backgroundColor: Colors.black,
          body: Stack(
            fit: StackFit.expand,
            children: [
              DemoWallpaper(Peer.Wall),
              SafeArea(
                child: Align(
                  alignment: Alignment.topCenter,
                  child: Padding(
                    padding: const EdgeInsets.all(18),
                    child: _Card(
                      Row(
                        mainAxisSize: MainAxisSize.min,
                        children: [
                          const SizedBox(width: 18),
                          Flexible(
                            child: _Text(
                              '${Peer.Name} · $Mode预览',
                              15,
                              Ink: Colors.white,
                            ),
                          ),
                          const SizedBox(width: 12),
                          _IconAction(
                            PaperKiteSymbols.X,
                            '退出预览',
                            () => Navigator.pop(Context),
                            Ink: Colors.white,
                            Fill: Colors.transparent,
                          ),
                        ],
                      ),
                      Fill: const Color(0xc51a2030),
                    ),
                  ),
                ),
              ),
            ],
          ),
        ),
      ),
    );
  }

  Widget _Option(IconData IconValue, String Title, VoidCallback OnTap) =>
      _Press(
        Padding(
          padding: const EdgeInsets.symmetric(horizontal: 16, vertical: 18),
          child: Row(
            children: [
              Icon(IconValue, size: 22, color: _Blue),
              const SizedBox(width: 16),
              Expanded(
                child: _Text(Title, 16, Weight: FontWeight.w500, Lines: null),
              ),
              Icon(PaperKiteSymbols.ChevronRight, size: 17, color: _Muted),
            ],
          ),
        ),
        OnTap,
      );

  Widget _Secondary(String Title, List<Widget> Children) => _Centered(
    ListView(
      padding: const EdgeInsets.fromLTRB(20, 28, 20, 108),
      children: [
        _Brand(Title: Title, SizeValue: 28),
        const SizedBox(height: 26),
        ...Children,
      ],
    ),
  );

  Widget _Welcome() => _Secondary('我的设备', [
    ClipRRect(
      borderRadius: BorderRadius.circular(28),
      child: ColoredBox(
        color: _Surface,
        child: Column(
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            const AspectRatio(
              aspectRatio: 2.55,
              child: DemoWallpaper(DeskArt.Kite),
            ),
            Padding(
              padding: const EdgeInsets.all(22),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.stretch,
                children: [
                  _Text('连接第一台电脑', 24, Weight: FontWeight.w600),
                  const SizedBox(height: 10),
                  _Text(
                    '在电脑端打开纸鸢的「本机接收」，然后扫码或输入添加码。',
                    15,
                    Ink: _Muted,
                    Lines: null,
                  ),
                  const SizedBox(height: 22),
                  _Primary('添加设备', _Add),
                ],
              ),
            ),
          ],
        ),
      ),
    ),
  ]);

  Widget _Assistance() => _Secondary('远程协助', [
    _Card(
      Padding(
        padding: const EdgeInsets.all(5),
        child: Row(
          children: [
            for (final Receive in [false, true])
              Expanded(
                child: _Press(
                  AnimatedContainer(
                    duration: _Motion,
                    padding: const EdgeInsets.symmetric(vertical: 14),
                    alignment: Alignment.center,
                    decoration: BoxDecoration(
                      color: _Receive == Receive ? _Soft : Colors.transparent,
                      borderRadius: BorderRadius.circular(20),
                    ),
                    child: _Text(
                      Receive ? '请别人协助' : '协助别人',
                      15,
                      Weight: FontWeight.w600,
                      Ink: _Receive == Receive ? _Blue : _Muted,
                    ),
                  ),
                  () => _Direction(Receive),
                ),
              ),
          ],
        ),
      ),
    ),
    const SizedBox(height: 22),
    _Card(
      Column(
        crossAxisAlignment: CrossAxisAlignment.stretch,
        children: [
          Icon(
            _Receive ? PaperKiteSymbols.Inbox : PaperKiteSymbols.HandHeart,
            size: 44,
            color: _Blue,
          ),
          const SizedBox(height: 18),
          _Text(
            _Receive ? '邀请对方协助本机' : '连接伙伴电脑',
            23,
            Weight: FontWeight.w600,
            AlignValue: TextAlign.center,
          ),
          const SizedBox(height: 10),
          _Text(
            _Receive ? '只向信任的人分享一次性邀请。' : '先让对方在电脑端打开「本机接收」。',
            15,
            Ink: _Muted,
            Lines: null,
            AlignValue: TextAlign.center,
          ),
          const SizedBox(height: 24),
          _Primary(
            _Receive ? '创建邀请' : '扫码或输入添加码',
            _Receive
                ? () => _Message('邀请预览', '正式版需要接收权限和可用的中继。预览不会开放本机接收。')
                : _Add,
          ),
        ],
      ),
      PaddingValue: const EdgeInsets.all(26),
    ),
  ]);

  Widget _Profile() => _Secondary('我的', [
    _Section('外观'),
    _Card(
      Column(
        children: [
          _Option(
            PaperKiteSymbols.Palette,
            _Dark ? '切换到浅色' : '切换到深色',
            () => widget.OnTheme(!_Dark),
          ),
          _Option(
            PaperKiteSymbols.SlidersHorizontal,
            _Controls ? '隐藏设计预览栏' : '显示设计预览栏',
            _ToggleControls,
          ),
        ],
      ),
    ),
    const SizedBox(height: 26),
    _Section('选择布局'),
    _Card(
      Column(
        children: [
          for (final Value in Concept.values)
            _Option(
              Value == _Version
                  ? PaperKiteSymbols.Check
                  : PaperKiteSymbols.LayoutGrid,
              '${Value.Code}  ${Value.Title}',
              () => _SetVersion(Value),
            ),
        ],
      ),
    ),
    const SizedBox(height: 20),
    _Text('仅使用本地演示数据，切换外观不会影响正式版。', 14, Ink: _Muted, Lines: null),
  ]);
}
