import 'dart:async';
import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';
import 'package:webview_flutter/webview_flutter.dart';

import '../pairing/add_device.dart';
import '../theme/coloros_icons.dart';
import '../theme/coloros_style.dart';
import '../tools/dev_preview_page.dart';
import '../core/device_identity.dart';
import '../core/mobile_pairing.dart';
import '../core/native_bridges.dart';
import '../core/task_center.dart';
import 'terminal_client.dart';
import 'terminal_history.dart';
import 'terminal_projects.dart';
import 'terminal_settings.dart';
import 'terminal_settings_page.dart';
import 'terminal_theme.dart';
import 'terminal_workspace.dart';

part 'terminal_sheets.dart';
part 'terminal_toolbar.dart';

/// VS Code 级移动端交互终端视图：
/// - 驱动 WebGL + DOM fallback、Unicode11、WebLinks、Serialize、Image、Progress、OSC 633/133/7
/// - 双语义 Token（Flutter Chrome 与 xterm ITheme 同源，宿主 Brightness 为唯一真源）
/// - 支持受控多标签工作台（Embedded: true 时无重复 AppBar）
class TerminalPage extends StatefulWidget {
  const TerminalPage(
    this.Peer,
    this.Identity,
    this.Resume,
    this.Remember,
    this.Forget, {
    super.key,
    this.Project,
    this.ReadOnlySpectator = false,
    this.TakeoverWriter = false,
    this.OnConnected,
    this.Tasks,
    this.Embedded = false,
    this.IsActive = true,
    this.OnDarkChanged,
    this.SettingsStore,
    this.OnTitleChanged,
    this.OnCwdChanged,
    this.OnBell,
    this.OnProgress,
    this.OnExitCode,
    this.OnStatusChanged,
    this.OnBookmarkChanged,
  });

  final TerminalProject? Project;
  final VoidCallback? OnConnected;
  final PairedDevice Peer;
  final DeviceIdentity Identity;
  final TerminalBookmark? Resume;
  final Future<void> Function(TerminalBookmark) Remember, Forget;
  final bool ReadOnlySpectator;
  final bool TakeoverWriter;
  final TaskCenterController? Tasks;
  final bool Embedded;
  final bool IsActive;
  final ValueChanged<bool>? OnDarkChanged;
  final TerminalSettingsStore? SettingsStore;
  final ValueChanged<String>? OnTitleChanged;
  final ValueChanged<String>? OnCwdChanged;
  final VoidCallback? OnBell;
  final void Function(int State, int Value)? OnProgress;
  final ValueChanged<int>? OnExitCode;
  final ValueChanged<TerminalTabStatus>? OnStatusChanged;
  final ValueChanged<TerminalBookmark>? OnBookmarkChanged;

  @override
  State<TerminalPage> createState() => TerminalPageState();
}

class TerminalPageState extends State<TerminalPage>
    with WidgetsBindingObserver {
  late final WebViewController _Web;
  late final TerminalSettingsStore _SettingsStore;
  late final bool _OwnsSettingsStore;
  final _History = TerminalHistoryStore();
  TerminalClient? _Session;
  late TerminalBookmark? _Bookmark = widget.Resume;
  String _Status = '正在连接主机终端…';
  String _Announcement = '';
  String _Query = '';
  String _SearchError = '';
  int _SearchIndex = -1;
  int _SearchCount = 0;
  bool _SearchRegex = false;
  bool _SearchCase = false;
  bool _SearchWholeWord = false;
  bool _LocalReady = false,
      _Running = false,
      _Ended = false,
      _Ctrl = false,
      _Alt = false,
      _Shift = false,
      _CtrlLocked = false,
      _Searching = false,
      _HasSelection = false,
      _ShowFKeys = false;
  String _CurrentCwd = '';
  String _LastCommandLine = '';
  List<TerminalQuickFix> _QuickFixes = const [];
  String _LastSnapshot = '';
  String _AutoReplyTail = '';
  Timer? _AutoReplyTimer;
  int _Columns = 80, _Rows = 24;
  Completer<void>? _Rendered;
  late bool _Spectator = widget.ReadOnlySpectator;
  late bool _Takeover = widget.TakeoverWriter;
  bool _WatchTask = false;
  int? _LastExitCode;
  String _RendererMode = 'dom';

  TerminalSettings get _Settings => _SettingsStore.Current;
  TerminalThemeTokens _Tokens(BuildContext Context) =>
      _Settings.ResolveTheme(Theme.of(Context).brightness);
  bool get IsDark => _Settings
      .ResolveTheme(
        mounted ? Theme.of(context).brightness : Brightness.dark,
      )
      .IsDark;

  void _SetState(VoidCallback Fn) {
    if (mounted) setState(Fn);
  }

  @override
  void initState() {
    super.initState();
    WidgetsBinding.instance.addObserver(this);
    _OwnsSettingsStore = widget.SettingsStore == null;
    _SettingsStore = widget.SettingsStore ?? TerminalSettingsStore();
    _SettingsStore.addListener(_OnSettingsChanged);
    _Web = WebViewController();
    unawaited(_History.LoadForDevice(widget.Peer.Fingerprint));
    unawaited(_Load());
  }

  @override
  void didUpdateWidget(covariant TerminalPage OldWidget) {
    super.didUpdateWidget(OldWidget);
    if (widget.IsActive && !OldWidget.IsActive && _LocalReady) {
      unawaited(_Web.runJavaScript('FocusTerminal()').catchError((Object _) {}));
    }
  }

  void _OnSettingsChanged() {
    if (!mounted) return;
    setState(() => _ShowFKeys = _Settings.ShowKeyBarFKeys);
    if (_LocalReady) {
      unawaited(_ApplyOptions());
    }
  }

  Future<void> _Load() async {
    try {
      if (!_SettingsStore.Loaded) {
        await _SettingsStore.Load();
      }
      if (!mounted) return;
      final Tokens = _Tokens(context);
      widget.OnDarkChanged?.call(Tokens.IsDark);
      await _Web.setBackgroundColor(Tokens.Canvas);
      await _Web.setJavaScriptMode(JavaScriptMode.unrestricted);
      await _Web.setNavigationDelegate(
        NavigationDelegate(
          onNavigationRequest: (Request) {
            final UriValue = Uri.tryParse(Request.url);
            return UriValue?.scheme == 'file' &&
                    UriValue!.path.endsWith('/assets/terminal/index.html')
                ? NavigationDecision.navigate
                : NavigationDecision.prevent;
          },
        ),
      );
      await _Web.addJavaScriptChannel(
        'TerminalUi',
        onMessageReceived: _Message,
      );
      await _Web.loadFlutterAsset('assets/terminal/index.html');
    } catch (Error) {
      _Report(ConnectionMessage(Error));
    }
  }

  void _Message(JavaScriptMessage Message) {
    if (!mounted) return;
    Map<String, dynamic> Data;
    try {
      final Decoded = jsonDecode(Message.message);
      if (Decoded is! Map) return;
      Data = Decoded.cast<String, dynamic>();
    } catch (_) {
      return;
    }
    switch (Data['type']) {
      case 'clipboard':
        if (Data['value'] is String && (Data['value'] as String).isNotEmpty) {
          unawaited(
            Clipboard.setData(ClipboardData(text: Data['value'] as String)),
          );
        }
      case 'clipboardPrompt':
        final TextVal = Data['value'];
        if (TextVal is String && TextVal.isNotEmpty) {
          unawaited(_PromptOsc52Clipboard(TextVal));
        }
      case 'link':
        final UriStr = Data['value'];
        if (UriStr is String && UriStr.isNotEmpty) {
          unawaited(_PromptOpenLink(UriStr));
        }
      case 'fileLink':
        if (Data['value'] is Map) {
          final M = Data['value'] as Map;
          final PathVal = M['path'] as String? ?? '';
          if (PathVal.isNotEmpty) unawaited(_PromptOpenLink(PathVal, IsFile: true));
        }
      case 'title':
        final Title = Data['value'];
        if (Title is String && Title.trim().isNotEmpty) {
          widget.OnTitleChanged?.call(Title.trim());
        }
      case 'cwd':
        final Cwd = Data['value'];
        if (Cwd is String && Cwd.isNotEmpty) {
          _CurrentCwd = Cwd;
          _History.RecordCwd(Cwd);
          unawaited(_History.SaveForDevice(widget.Peer.Fingerprint));
          widget.OnCwdChanged?.call(Cwd);
        }
      case 'command':
        if (Data['value'] is Map) _HandleCommandEvent(Data['value'] as Map);
      case 'bell':
        if (_Settings.EnableBell) HapticCue.Detent();
        widget.OnBell?.call();
      case 'progress':
        if (Data['value'] is Map) {
          final P = Data['value'] as Map;
          final St = (P['state'] as num?)?.toInt() ?? 0;
          final Val = (P['value'] as num?)?.toInt() ?? 0;
          widget.OnProgress?.call(St, Val);
        }
      case 'renderer':
        if (Data['value'] is String) {
          _RendererMode = Data['value'] as String;
        }
      case 'selection':
        if (Data['value'] is Map) {
          final Has = (Data['value'] as Map)['hasSelection'] == true;
          if (Has != _HasSelection) setState(() => _HasSelection = Has);
        }
      case 'searchResults':
        if (Data['value'] is Map) {
          final R = Data['value'] as Map;
          setState(() {
            _SearchError = '';
            _SearchIndex = (R['resultIndex'] as num?)?.toInt() ?? -1;
            _SearchCount = (R['resultCount'] as num?)?.toInt() ?? 0;
          });
        }
      case 'searchError':
        setState(() => _SearchError = '${Data['value'] ?? '正则表达式无效'}');
      case 'shortcut':
        if (Data['value'] == 'find') ToggleSearch();
        if (Data['value'] == 'paste') unawaited(_PasteClipboard());
      case 'fontSize':
        final Size = (Data['value'] as num?)?.toDouble();
        if (Size != null) {
          unawaited(_SettingsStore.Update(_Settings.CopyWith(FontSize: Size)));
        }
      case 'binaryInput':
        if (widget.IsActive && Data['value'] is List) {
          try {
            _Session?.InputBytes((Data['value'] as List).cast<int>());
          } catch (_) {}
        }
      case 'ready':
      case 'resize':
        final Size = Data['value'] as List;
        _Columns = (Size[0] as int).clamp(1, 600);
        _Rows = (Size[1] as int).clamp(1, 300);
        _Session?.Resize(_Columns, _Rows);
        if (Data['type'] == 'ready' && !_LocalReady) {
          _LocalReady = true;
          unawaited(_ApplyOptions());
          unawaited(_Connect());
        }
      case 'input':
        if (!widget.IsActive) return;
        var Value = Data['value'] as String;
        Value = _ApplyLocalModifiers(Value);
        _Input(Value);
      case 'rendered':
        if (_Rendered != null && !_Rendered!.isCompleted) {
          _Rendered!.complete();
        }
        _Rendered = null;
    }
  }

  String _ApplyLocalModifiers(String Value) {
    var Out = Value;
    if (_Ctrl && Out.length == 1) {
      final Code = Out.toUpperCase().codeUnitAt(0);
      if (Code >= 64 && Code <= 95) Out = String.fromCharCode(Code - 64);
      if (!_CtrlLocked) setState(() => _Ctrl = false);
    }
    if (_Alt && Out.length == 1) {
      Out = '\x1b$Out';
      setState(() => _Alt = false);
    }
    if (_Shift && Out.length == 1) {
      Out = Out.toUpperCase();
      setState(() => _Shift = false);
    }
    return Out;
  }

  void _HandleCommandEvent(Map Evt) {
    final Kind = Evt['kind'];
    final Rec = Evt['record'];
    if (Rec is! Map) return;
    final Cmd = Rec['commandLine'] as String? ?? '';
    final Trusted = Rec['trusted'] == true;
    final ExitCode = (Rec['exitCode'] as num?)?.toInt();
    final Cwd = (Rec['cwd'] as String?) ?? _CurrentCwd;
    if (Kind == 'commandStart') {
      _LastCommandLine = Cmd;
      setState(() => _QuickFixes = const []);
    } else if (Kind == 'commandEnd' && ExitCode != null) {
      if (Cmd.isNotEmpty) {
        _History.RecordCommand(
          CommandLine: Cmd,
          Cwd: Cwd,
          ExitCode: ExitCode,
          Trusted: Trusted,
        );
        unawaited(_History.SaveForDevice(widget.Peer.Fingerprint));
      }
      final Fixes = _Settings.ShellIntegrationQuickFixEnabled
          ? TerminalHistoryStore.SuggestQuickFixes(
              CommandLine: Cmd.isNotEmpty ? Cmd : _LastCommandLine,
              ExitCode: ExitCode,
              RecentCwds: _History.Cwds,
              IsWindows: _Bookmark?.Shell.toLowerCase().contains('power') ?? true,
            )
          : const <TerminalQuickFix>[];
      setState(() {
        _LastExitCode = ExitCode;
        _QuickFixes = Fixes;
        _Announcement = ExitCode == 0 ? '命令已完成，退出码 0' : '命令已结束，退出码 $ExitCode';
      });
      widget.OnExitCode?.call(ExitCode);
    }
  }

  Future<void> _PromptOsc52Clipboard(String TextValue) async {
    if (!mounted) return;
    final Allow = await showDialog<bool>(
      context: context,
      builder: (Ctx) => AlertDialog(
        title: const Text('远端请求写入剪贴板（OSC 52）'),
        content: Text(
          TextValue.length > 200 ? '${TextValue.substring(0, 200)}…' : TextValue,
          style: const TextStyle(
  fontFamily: TerminalSettings.AppPrimaryFontFamily,
  fontFamilyFallback: TerminalSettings.AppFontFallback,
  fontSize: 12,
),
        ),
        actions: [
          TextButton(
            onPressed: () => Navigator.pop(Ctx, false),
            child: const Text('拒绝'),
          ),
          TextButton(
            onPressed: () => Navigator.pop(Ctx, true),
            child: const Text('复制'),
          ),
        ],
      ),
    );
    if (Allow == true) {
      await Clipboard.setData(ClipboardData(text: TextValue));
    }
  }

  Future<void> _PromptOpenLink(String Target, {bool IsFile = false}) async {
    if (!mounted) return;
    final Scheme = Uri.tryParse(Target)?.scheme.toLowerCase() ?? '';
    if (!IsFile && !_Settings.AllowedLinkSchemes.contains(Scheme)) return;
    await showModalBottomSheet<void>(
      context: context,
      showDragHandle: true,
      builder: (Ctx) => SafeArea(
        child: Padding(
          padding: const EdgeInsets.fromLTRB(16, 4, 16, 16),
          child: Column(
            mainAxisSize: MainAxisSize.min,
            crossAxisAlignment: CrossAxisAlignment.stretch,
            children: [
              Text(
                IsFile ? '路径链接' : '外部链接',
                style: const TextStyle(fontWeight: FontWeight.w600, fontSize: 15),
              ),
              const SizedBox(height: 6),
              Text(
                Target,
                maxLines: 3,
                overflow: TextOverflow.ellipsis,
                style: const TextStyle(
  fontFamily: TerminalSettings.AppPrimaryFontFamily,
  fontFamilyFallback: TerminalSettings.AppFontFallback,
  fontSize: 12,
),
              ),
              const SizedBox(height: 12),
              ListTile(
                leading: const Icon(Icons.copy_rounded),
                title: const Text('复制'),
                onTap: () {
                  Navigator.pop(Ctx);
                  unawaited(Clipboard.setData(ClipboardData(text: Target)));
                },
              ),
            ],
          ),
        ),
      ),
    );
  }

  Future<void> _ApplyOptions() async {
    if (!mounted) return;
    final HostBrightness = Theme.of(context).brightness;
    final BodyStyle = Theme.of(context).textTheme.bodyMedium;
    final Tokens = _Settings.ResolveTheme(HostBrightness);
    await _Web.setBackgroundColor(Tokens.Canvas);
    final Payload = jsonEncode(
      _Settings.ToBridgeOptions(
        HostBrightness,
        AppFontFamily: BodyStyle?.fontFamily,
        AppFontFallback: BodyStyle?.fontFamilyFallback,
      ),
    );
    await _Web.runJavaScript(
      'if (window.ApplyTerminalOptions) ApplyTerminalOptions(${jsonEncode(Payload)})',
    );
    widget.OnDarkChanged?.call(Tokens.IsDark);
  }

  void _Report(String Value) {
    if (mounted) setState(() => _Status = Value);
  }

  void ToggleSearch() {
    if (!mounted) return;
    setState(() {
      _Searching = !_Searching;
      if (!_Searching) {
        _SearchError = '';
        _SearchIndex = -1;
        _SearchCount = 0;
        unawaited(
          _Web.runJavaScript('if (window.ClearSearch) ClearSearch()')
              .catchError((Object _) {}),
        );
      }
    });
  }

  void _RunSearch(bool Back) {
    final Opts = jsonEncode({
      'regex': _SearchRegex,
      'caseSensitive': _SearchCase,
      'wholeWord': _SearchWholeWord,
    });
    unawaited(
      _Web.runJavaScript(
        'FindText(${jsonEncode(_Query)},$Back,${jsonEncode(Opts)})',
      ).catchError((Object _) {}),
    );
  }

  Future<void> OpenToolsSheet() => _ShowToolsSheetImpl();

  Future<void> OpenSettingsPage() async {
    await Navigator.push(
      context,
      ColorOsPageRoute(
        (_) => TerminalSettingsPage(Store: _SettingsStore),
      ),
    );
  }

  Future<void> _Connect() async {
    if (_Running || !_LocalReady || _Ended) return;
    final Session = TerminalClient(widget.Peer, widget.Identity)
      ..Resize(_Columns, _Rows);
    setState(() {
      _Running = true;
      _Session = Session;
      _Status = '正在连接主机…';
    });
    widget.OnStatusChanged?.call(TerminalTabStatus.Connecting);
    var Reset = true;
    try {
      final Ended = await Session.Run(
        Resume: _Bookmark,
        Directory: widget.Project?.Directory,
        ReadOnlySpectator: _Spectator,
        TakeoverWriter: _Takeover,
        Status: (Msg) {
          _Report(Msg);
          if (Session.Ready) {
            widget.OnStatusChanged?.call(TerminalTabStatus.Connected);
          }
        },
        Opened: (Bookmark) async {
          if (!mounted) return;
          widget.OnConnected?.call();
          _Bookmark = Bookmark;
          widget.OnBookmarkChanged?.call(Bookmark);
          await widget.Remember(Bookmark);
          if (widget.Tasks != null) {
            await widget.Tasks!.Upsert(
              TaskItem(
                Id: 'term-${Bookmark.Token.substring(0, 12)}',
                Kind: TaskKind.Terminal,
                DeviceFingerprint: widget.Peer.Fingerprint,
                DeviceName: widget.Peer.Name,
                Title:
                    '${widget.Project?.Name ?? Bookmark.Shell} (PID ${Bookmark.Pid})',
                Detail: _Spectator ? '只读旁观中' : '交互终端运行中',
                Status: TaskStatus.Running,
                UpdatedAtMs: DateTime.now().millisecondsSinceEpoch,
              ),
            );
          }
        },
        Output: (Bytes, Gap) async {
          if (!mounted) return;
          if (Gap) _Report('较早输出已超出主机缓冲');
          final ExitCode = ParseOsc133ExitCode(Bytes);
          if (ExitCode != null) {
            setState(() {
              _LastExitCode = ExitCode;
              _Announcement =
                  ExitCode == 0 ? '命令已完成，退出码 0' : '命令已结束，退出码 $ExitCode';
            });
            widget.OnExitCode?.call(ExitCode);
            if (_WatchTask && widget.Tasks != null && _Bookmark != null) {
              _WatchTask = false;
              await widget.Tasks!.Upsert(
                TaskItem(
                  Id: 'term-${_Bookmark!.Token.substring(0, 12)}',
                  Kind: TaskKind.Terminal,
                  DeviceFingerprint: widget.Peer.Fingerprint,
                  DeviceName: widget.Peer.Name,
                  Title: '命令已结束 · ${widget.Project?.Name ?? _Bookmark!.Shell}',
                  Detail: ExitCode == 0 ? '退出码 0（成功）' : '退出码 $ExitCode（异常）',
                  Status: ExitCode == 0
                      ? TaskStatus.Completed
                      : TaskStatus.Failed,
                  UpdatedAtMs: DateTime.now().millisecondsSinceEpoch,
                  Version: DateTime.now().millisecondsSinceEpoch,
                ),
                SendNotification: true,
              );
            }
          }
          final Ack = _Rendered = Completer<void>();
          await _Web.runJavaScript(
            'RenderOutput("${base64.encode(Bytes)}",${Reset || Gap})',
          );
          Reset = false;
          if (_LastSnapshot.isNotEmpty) _LastSnapshot = '';
          await Ack.future.timeout(
            const Duration(seconds: 6),
            onTimeout: () {
              if (identical(_Rendered, Ack)) _Rendered = null;
            },
          );
          _ScheduleAutoReply(Bytes);
        },
      );
      if (Ended && _Bookmark != null) {
        _Ended = true;
        await widget.Forget(_Bookmark!);
        _Report('会话已结束');
        widget.OnStatusChanged?.call(TerminalTabStatus.Exited);
      } else {
        widget.OnStatusChanged?.call(TerminalTabStatus.Disconnected);
      }
    } catch (Error) {
      if (_Session == Session) {
        _Report(ConnectionMessage(Error));
        widget.OnStatusChanged?.call(TerminalTabStatus.Disconnected);
      }
    } finally {
      Session.Detach();
      if (mounted) setState(() => _Running = false);
    }
  }

  void _Input(String TextValue) {
    try {
      _Session?.Input(TextValue);
    } catch (Error) {
      _Report(ConnectionMessage(Error));
    }
  }

  void _ScheduleAutoReply(Uint8List Bytes) {
    if (_Spectator || !widget.IsActive || _Settings.AutoReplies.isEmpty) return;
    final Chunk = utf8.decode(Bytes, allowMalformed: true);
    if (Chunk.isEmpty) return;
    final Combined = _AutoReplyTail + Chunk;
    _AutoReplyTail = Combined.length > 512
        ? Combined.substring(Combined.length - 512)
        : Combined;
    final Reply = MatchTerminalAutoReply(_Settings.AutoReplies, _AutoReplyTail);
    if (Reply == null) return;
    _AutoReplyTail = '';
    _AutoReplyTimer?.cancel();
    _AutoReplyTimer = Timer(const Duration(milliseconds: 250), () {
      if (mounted && !_Spectator && widget.IsActive && _Session?.Ready == true) {
        _Input(Reply);
      }
    });
  }

  void _Detach() {
    _AutoReplyTimer?.cancel();
    _AutoReplyTimer = null;
    if (_LocalReady) {
      unawaited(_CaptureBufferSnapshot());
    }
    _Session?.Detach();
    _Session = null;
    _Ctrl = false;
    _Alt = false;
    _Shift = false;
    _CtrlLocked = false;
    _Report('已分离保留（10 分钟内可续接）');
    widget.OnStatusChanged?.call(TerminalTabStatus.Disconnected);
    if (_Bookmark != null && widget.Tasks != null) {
      unawaited(
        widget.Tasks!.Upsert(
          TaskItem(
            Id: 'term-${_Bookmark!.Token.substring(0, 12)}',
            Kind: TaskKind.Terminal,
            DeviceFingerprint: widget.Peer.Fingerprint,
            DeviceName: widget.Peer.Name,
            Title:
                '${widget.Project?.Name ?? _Bookmark!.Shell} (PID ${_Bookmark!.Pid})',
            Detail: '已分离保留，点击可原位续接',
            Status: TaskStatus.Detached,
            UpdatedAtMs: DateTime.now().millisecondsSinceEpoch,
            ExpiresAtMs: DateTime.now().millisecondsSinceEpoch + 10 * 60 * 1000,
          ),
        ),
      );
    }
  }

  Future<void> _CaptureBufferSnapshot() async {
    try {
      final Raw = await _Web.runJavaScriptReturningResult(
        'window.SerializeBuffer ? SerializeBuffer() : ""',
      );
      final Str = Raw.toString();
      if (Str.length > 2) {
        final Decoded = jsonDecode(Str);
        if (Decoded is String) _LastSnapshot = Decoded;
      }
    } catch (_) {}
  }

  @override
  void didChangeAppLifecycleState(AppLifecycleState State) {
    if (State == AppLifecycleState.paused && _Running) _Detach();
  }

  @override
  void dispose() {
    _AutoReplyTimer?.cancel();
    _AutoReplyTimer = null;
    WidgetsBinding.instance.removeObserver(this);
    _SettingsStore.removeListener(_OnSettingsChanged);
    if (_OwnsSettingsStore) _SettingsStore.dispose();
    _Session?.Detach();
    if (_Rendered != null && !_Rendered!.isCompleted) {
      _Rendered!.complete();
    }
    _Rendered = null;
    if (_LocalReady) {
      unawaited(
        _Web.runJavaScript(
          'if (window.DisposeTerminal) DisposeTerminal()',
        ).catchError((Object _) {}),
      );
    }
    unawaited(
      _Web.removeJavaScriptChannel('TerminalUi').catchError((Object _) {}),
    );
    super.dispose();
  }

  Future<void> _CopyOrInterrupt() async {
    HapticCue.Confirm();
    final Value = await _Web.runJavaScriptReturningResult(
      'JSON.stringify(Array.from(new TextEncoder().encode(Selection())))',
    );
    dynamic Units = jsonDecode(Value.toString());
    if (Units is String) Units = jsonDecode(Units);
    final Selected = utf8.decode((Units as List).cast<int>());
    if (Selected.isNotEmpty) {
      await Clipboard.setData(
        ClipboardData(text: Selected.replaceAll('\r\n', '\n')),
      );
      unawaited(_Web.runJavaScript('if (window.ClearSelection) ClearSelection()'));
    } else {
      _Input('\x03');
    }
  }

  Future<void> _PasteClipboard() async {
    final Data = await Clipboard.getData(Clipboard.kTextPlain);
    final Value = Data?.text;
    if (Value == null || Value.isEmpty) return;
    final HasMultiLine = Value.contains('\n') || Value.contains('\r');
    final HasControl = RegExp(r'[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]').hasMatch(Value);
    if (_Settings.EnableMultiLinePasteWarning && (HasMultiLine || HasControl) && mounted) {
      final Ok = await showDialog<bool>(
        context: context,
        builder: (Ctx) => AlertDialog(
          title: Text(HasControl ? '包含控制字符，确认粘贴？' : '多行文本粘贴确认'),
          content: Text(
            Value.length > 260 ? '${Value.substring(0, 260)}…' : Value,
            style: const TextStyle(
  fontFamily: TerminalSettings.AppPrimaryFontFamily,
  fontFamilyFallback: TerminalSettings.AppFontFallback,
  fontSize: 12,
),
          ),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(Ctx, false),
              child: const Text('取消'),
            ),
            TextButton(
              onPressed: () => Navigator.pop(Ctx, true),
              child: const Text('粘贴'),
            ),
          ],
        ),
      );
      if (Ok != true || !mounted) return;
    }
    HapticCue.Confirm();
    await _Web.runJavaScript(
      'if (window.PasteText) PasteText(${jsonEncode(Value)})',
    );
  }

  Future<void> _ConfirmAndEndSession() async {
    if (_Settings.ConfirmOnKill && mounted) {
      final Ok = await showDialog<bool>(
        context: context,
        builder: (Ctx) => AlertDialog(
          title: const Text('结束终端进程？'),
          content: const Text('将向主机发送结束请求并终止当前 shell。'),
          actions: [
            TextButton(
              onPressed: () => Navigator.pop(Ctx, false),
              child: const Text('取消'),
            ),
            TextButton(
              onPressed: () => Navigator.pop(Ctx, true),
              child: const Text('结束', style: TextStyle(color: Color(0xFFEF4444))),
            ),
          ],
        ),
      );
      if (Ok != true) return;
    }
    _Session?.End();
  }

  String get SnapshotText => _LastSnapshot;
  String get RendererMode => _RendererMode;

  @override
  Widget build(BuildContext Context) {
    if (widget.Embedded) {
      return _BuildWorkspaceBody(Context);
    }
    final Tokens = _Tokens(Context);
    return Scaffold(
      backgroundColor: Tokens.Canvas,
      appBar: AppBar(
        backgroundColor: Tokens.Surface,
        foregroundColor: Tokens.Fg,
        surfaceTintColor: Colors.transparent,
        scrolledUnderElevation: 0,
        leading: IconButton(
          tooltip: '返回',
          icon: ColorOsIcon(ColorOsGlyph.Back, ColorValue: Tokens.Fg, Size: 18),
          onPressed: () => Navigator.maybePop(Context),
        ),
        title: Text(
          widget.Project?.Name ?? widget.Peer.Name,
          style: TextStyle(
            fontSize: 15.5,
            fontWeight: FontWeight.w600,
            color: Tokens.Fg,
          ),
        ),
        actions: [
          IconButton(
            tooltip: '搜索输出',
            icon: const Icon(Icons.search_rounded, size: 20),
            onPressed: ToggleSearch,
          ),
          IconButton(
            tooltip: '终端设置',
            icon: const Icon(Icons.tune_rounded, size: 20),
            onPressed: OpenSettingsPage,
          ),
          IconButton(
            tooltip: '终端选项',
            icon: const Icon(Icons.more_horiz_rounded, size: 21),
            onPressed: OpenToolsSheet,
          ),
        ],
      ),
      body: _BuildWorkspaceBody(Context),
    );
  }
}
