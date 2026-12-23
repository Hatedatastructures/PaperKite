import 'dart:async';
import 'package:material_ui/material_ui.dart';

import '../../core/connection_history.dart';
import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../core/workspace_icons.dart';
import '../../widgets/winui3/winui3_controls.dart';

/// 设备详情使用指纹筛选，诊断页汇总本机所有异常。仅展开面板时读本地数据。
class ConnectionRecords extends StatefulWidget {
  const ConnectionRecords(this.Model, {this.DeviceId, super.key});
  final WorkspaceController Model;
  final String? DeviceId;

  @override
  State<ConnectionRecords> createState() => _ConnectionRecordsState();
}

class _ConnectionRecordsState extends State<ConnectionRecords> {
  ConnectionHistory? _Data;
  bool _Failed = false, _Loading = false;
  int _Count = 6;
  Timer? _Refresh;
  bool get _Local => widget.DeviceId == null;

  @override
  void initState() {
    super.initState();
    unawaited(_Read());
  }

  @override
  void dispose() {
    _Refresh?.cancel();
    super.dispose();
  }

  Future<void> _Read() async {
    if (_Loading) return;
    _Loading = true;
    try {
      final Data = await widget.Model.Bridge
          .Connections(widget.DeviceId)
          .timeout(const Duration(seconds: 4));
      if (!mounted) return;
      if (Data == null) throw const FormatException();
      _Data = ConnectionHistory(Data);
      _Failed = false;
    } catch (_) {
      _Failed = true;
    } finally {
      _Loading = false;
      if (mounted) {
        _Refresh?.cancel();
        if (!_Failed &&
            (_Data?.Rows.any((Row) => Row['live'] == true) ?? false)) {
          _Refresh = Timer(const Duration(seconds: 2), _Read);
        }
        setState(() {});
      }
    }
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Data = _Data;
    if (_Failed) return WinUiButton(Label: '暂时无法读取，重试', OnPressed: _Read);
    if (Data == null) return const LinearProgressIndicator();
    final Muted = TextStyle(
      fontSize: 12.5,
      height: 1.55,
      color: T.InkSecondary,
    );
    final Rows = Data.Rows.where(
      (R) =>
          !_Local ||
          ConnectionHistory.Issues(R).isNotEmpty ||
          ConnectionHistory.Read(R, 'dropped') > 0 ||
          R['connected'] == false,
    ).toList();
    final Total = Data.Sum('lanMs') + Data.Sum('otherMs');
    Widget Network(bool Lan) {
      final Key = Lan ? 'lan' : 'other';
      return WinUiSurface(
        Radius: 7,
        PaddingValue: const EdgeInsets.all(14),
        Child: Column(
          crossAxisAlignment: CrossAxisAlignment.start,
          children: [
            Row(
              children: [
                WorkspaceIcon(
                  Lan ? WorkspaceSymbols.Network : WorkspaceSymbols.Globe,
                  SizeValue: 16,
                  ColorValue: T.Accent,
                ),
                const SizedBox(width: 8),
                Flexible(
                  child: Text(
                    Lan ? '局域网' : '公网及其他网络',
                    style: TextStyle(color: T.Ink, fontSize: 13),
                  ),
                ),
              ],
            ),
            const SizedBox(height: 7),
            Text(
              ConnectionHistory.Volume(Data.Sum(Key)),
              style: TextStyle(
                fontWeight: FontWeight.w600,
                fontSize: 21,
                color: T.Ink,
              ),
            ),
            Text(
              '时长  ${ConnectionHistory.Time(Data.Sum('${Key}Ms') ~/ 1000)}',
              style: Muted,
            ),
          ],
        ),
      );
    }

    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      mainAxisSize: MainAxisSize.min,
      children: [
        if (Data.StorageError) const Text('无法保存或读取历史记录。原记录已保留，以下仅显示可用数据。'),
        if (!_Local) ...[
          const SizedBox(height: 10),
          LayoutBuilder(
            builder: (Context, Bounds) =>
                Bounds.maxWidth < 360 ||
                    MediaQuery.textScalerOf(Context).scale(1) > 1.4
                ? Column(
                    crossAxisAlignment: CrossAxisAlignment.stretch,
                    children: [
                      Network(true),
                      const SizedBox(height: 8),
                      Network(false),
                    ],
                  )
                : Row(
                    children: [
                      Expanded(child: Network(true)),
                      const SizedBox(width: 10),
                      Expanded(child: Network(false)),
                    ],
                  ),
          ),
          const SizedBox(height: 12),
          Text(
            '${Rows.where((R) => R['connected'] == true).length} 次连接   ·   ${ConnectionHistory.Time(Total ~/ 1000)}   ·   ${Data.Sum('stalls')} 次卡顿   ·   ${Data.Sum('recoveries')} 次恢复',
            style: TextStyle(fontSize: 13, color: T.Ink),
          ),
          const SizedBox(height: 4),
          Text('本机发起的会话按实际链路统计。异地组网计入其他网络。应用收发量不含外层协议与运营商开销。', style: Muted),
        ] else ...[
          Text('按时间记录中断、卡顿、丢包及高延迟。静止画面不算卡顿。每次连接保留最近 8 条事件。', style: Muted),
          if (Data.Reports.isNotEmpty)
            ListenableBuilder(
              listenable: widget.Model,
              builder: (_, Child) =>
                  widget.Model.View?.ReportAllowed == true &&
                      widget.Model.View?.Hosting != true
                  ? Child!
                  : const SizedBox.shrink(),
              child: Align(
                alignment: Alignment.centerLeft,
                child: WinUiButton(
                  Label: '预览并上传错误摘要',
                  Hyperlink: true,
                  OnPressed: () => showDialog<void>(
                    context: Context,
                    builder: (_) => _Report(widget.Model, Data),
                  ),
                ),
              ),
            ),
        ],
        const SizedBox(height: 8),
        Row(
          children: [
            Expanded(
              child: Text(
                _Local ? '异常记录' : '最近连接',
                style: TextStyle(
                  fontSize: 14,
                  fontWeight: FontWeight.w600,
                  color: T.Ink,
                ),
              ),
            ),
            WinUiIconButton(
              Label: '刷新连接记录',
              IconValue: WorkspaceSymbols.RefreshCw,
              IconSize: 15,
              OnPressed: _Read,
            ),
          ],
        ),
        if (Rows.isEmpty)
          Padding(
            padding: const EdgeInsets.symmetric(vertical: 15),
            child: Text(_Local ? '暂未记录异常。' : '这台设备还没有连接记录。', style: Muted),
          ),
        for (final Row in Rows.take(_Count))
          _Record(Row, ExpandedAtStart: _Local),
        if (Rows.length > _Count)
          WinUiButton(
            Label: '查看更多',
            Hyperlink: true,
            OnPressed: () => setState(() => _Count += 10),
          ),
        Text('本机最多保留最近 192 次连接的摘要。', style: Muted),
      ],
    );
  }
}

class _Record extends StatefulWidget {
  const _Record(this.Row, {required this.ExpandedAtStart});
  final Fields Row;
  final bool ExpandedAtStart;

  @override
  State<_Record> createState() => _RecordState();
}

class _RecordState extends State<_Record> {
  late bool _Expanded = widget.ExpandedAtStart;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Row = widget.Row;
    int N(String Key) => ConnectionHistory.Read(Row, Key);
    final Started = DateTime.fromMillisecondsSinceEpoch(
      N('started').clamp(0, 253402300799) * 1000,
    ).toLocal();
    String Two(int X) => X.toString().padLeft(2, '0');
    final Stamp =
        '${Started.year}/${Two(Started.month)}/${Two(Started.day)}  ${Two(Started.hour)}:${Two(Started.minute)}';
    final Issues = ConnectionHistory.Issues(Row);
    final Kind = Row['files'] == true ? '文件' : '远控';
    final Title = Row['live'] == true
        ? '进行中'
        : Row['connected'] == true
        ? Kind
        : '未连接';
    final Muted = TextStyle(fontSize: 12.5, height: 1.6, color: T.InkSecondary);
    final Total = ConnectionHistory.Volume(N('lan') + N('other'));
    final Elapsed = ConnectionHistory.Time((N('lanMs') + N('otherMs')) ~/ 1000);
    return Padding(
      padding: const EdgeInsets.only(bottom: 8),
      child: WinUiSurface(
        Radius: 6,
        Child: ExpansionTile(
          initiallyExpanded: widget.ExpandedAtStart,
          onExpansionChanged: (Value) => setState(() => _Expanded = Value),
          trailing: AnimatedRotation(
            turns: _Expanded ? 0.25 : 0,
            duration: const Duration(milliseconds: 140),
            child: WorkspaceIcon(
              WorkspaceSymbols.ChevronRight,
              SizeValue: 15,
              ColorValue: T.InkSecondary,
            ),
          ),
          tilePadding: const EdgeInsets.symmetric(horizontal: 14, vertical: 1),
          childrenPadding: const EdgeInsets.fromLTRB(14, 0, 14, 12),
          expandedCrossAxisAlignment: CrossAxisAlignment.start,
          shape: const Border(),
          collapsedShape: const Border(),
          iconColor: T.InkSecondary,
          collapsedIconColor: T.InkSecondary,
          title: Text(
            '$Stamp   ·   $Title',
            style: TextStyle(
              color: T.Ink,
              fontSize: 13.5,
              fontWeight: FontWeight.w500,
            ),
          ),
          subtitle: Text(
            '${ConnectionHistory.Route(N('network'))}   ·   $Elapsed   ·   $Total${Issues.isEmpty ? '' : '   ·   有异常'}',
            style: Muted,
          ),
          children: [
            SizedBox(
              width: double.infinity,
              child: Text(
                '局域网 ${ConnectionHistory.Volume(N('lan'))}   ·   其他网络 ${ConnectionHistory.Volume(N('other'))}',
                style: Muted,
              ),
            ),
            Text(
              '峰值往返 ${N('rtt') > 0 ? "${N('rtt')} ms" : "—"}   ·   抖动 ${N('jitter')} ms   ·   丢包 ${N('lost')}   ·   丢帧 ${N('dropped')}',
              style: Muted,
            ),
            Text(
              '卡顿 ${N('stalls')} 次   ·   链路恢复 ${N('recoveries')} 次',
              style: Muted,
            ),
            for (final Event in Issues)
              Text(
                '+${ConnectionHistory.Time(ConnectionHistory.Read(Event, 'second'))}   ${ConnectionHistory.Describe(Event)}',
                style: TextStyle(fontSize: 12.5, height: 1.6, color: T.Ink),
              ),
          ],
        ),
      ),
    );
  }
}

class _Report extends StatefulWidget {
  const _Report(this.Model, this.Data);
  final WorkspaceController Model;
  final ConnectionHistory Data;
  @override
  State<_Report> createState() => _ReportState();
}

class _ReportState extends State<_Report> {
  final _Target = TextEditingController();
  bool _Busy = false;
  String? _Message;
  @override
  void dispose() {
    _Target.dispose();
    super.dispose();
  }

  bool _Allowed() =>
      mounted &&
      widget.Model.View?.ReportAllowed == true &&
      widget.Model.View?.Hosting != true;
  Future<void> _Send() async {
    if (_Busy) return;
    if (!_Allowed()) {
      setState(() => _Message = '请先结束被控会话并允许错误上报。');
      return;
    }
    if (ConnectionHistory.Endpoint(_Target.text) == null) {
      setState(() => _Message = '请输入可信的 HTTPS 地址，不要包含账号、查询参数或片段。');
      return;
    }
    setState(() {
      _Busy = true;
      _Message = null;
    });
    try {
      await widget.Data.Upload(_Target.text, Allowed: _Allowed);
      if (mounted) setState(() => _Message = '错误摘要已提交。');
    } catch (_) {
      if (mounted) {
        setState(
          () =>
              _Message = _Allowed() ? '提交未获确认。请检查接收服务和证书。' : '请先结束被控会话并允许错误上报。',
        );
      }
    } finally {
      if (mounted) setState(() => _Busy = false);
    }
  }

  @override
  Widget build(BuildContext Context) => ListenableBuilder(
    listenable: widget.Model,
    builder: (Context, _) {
      final Allowed = _Allowed();
      final T = FluentTokens.FromContext(Context);
      return AlertDialog(
        title: const Text('上传错误摘要'),
        content: SizedBox(
          width: 500,
          child: SingleChildScrollView(
            child: Column(
              crossAxisAlignment: CrossAxisAlignment.start,
              mainAxisSize: MainAxisSize.min,
              children: [
                Text(
                  '仅提交最近 ${widget.Data.Reports.length} 次异常连接的数值摘要。接收方可以看到请求来源 IP。确认后仅发送一次。',
                ),
                const SizedBox(height: 12),
                TextField(
                  controller: _Target,
                  enabled: !_Busy && Allowed,
                  autocorrect: false,
                  decoration: const InputDecoration(
                    labelText: '自建接收地址',
                    hintText: 'https://example.org/v1/diagnostics',
                  ),
                ),
                const SizedBox(height: 12),
                SelectableText(
                  widget.Data.Payload,
                  style: const TextStyle(fontSize: 12),
                ),
                if (!Allowed)
                  Text(
                    '请先结束被控会话并允许错误上报。',
                    style: TextStyle(fontSize: 12.5, color: T.Danger),
                  ),
                if (_Message != null) Text(_Message!),
              ],
            ),
          ),
        ),
        actions: [
          WinUiButton(Label: '关闭', OnPressed: () => Navigator.pop(Context)),
          WinUiButton(
            Label: _Busy ? '提交中…' : '确认上传',
            Accent: true,
            OnPressed: _Busy || !Allowed ? null : _Send,
          ),
        ],
      );
    },
  );
}
