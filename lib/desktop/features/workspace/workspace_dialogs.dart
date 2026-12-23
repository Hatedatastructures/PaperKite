import 'package:flutter/foundation.dart'
    show TargetPlatform, defaultTargetPlatform;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';
import '../../core/workspace.dart';
import '../../core/workspace_controller.dart';
import '../../widgets/workspace/workspace_widgets.dart';
import 'relay_connection_fields.dart';

class CommandDialog extends StatefulWidget {
  const CommandDialog({
    super.key,
    required this.Title,
    required this.Action,
    required this.FieldsValue,
    required this.Submit,
    this.IconValue = WorkspaceSymbols.SlidersHorizontal,
    this.Description,
    this.SendingAction,
    this.Unavailable,
    this.DraftRevision,
    this.Width = 430,
    this.WinUiActions = false,
    this.Opaque = false,
    this.Alternative,
    this.OnClose,
    this.Inline = false,
  });
  final String Title, Action;
  final IconData IconValue;
  final String? Description, SendingAction;
  final Widget Function(VoidCallback Submit) FieldsValue;
  final Future<String?> Function() Submit;
  final ({String Label, Future<String?> Function() Submit})? Alternative;
  final String? Unavailable;

  /// 提交时读取输入框的最新版本，防止在同一帧编辑并提交时丢掉校验错误。
  final int Function()? DraftRevision;
  final double Width;
  final bool WinUiActions;
  final bool Opaque;
  final VoidCallback? OnClose;
  final bool Inline;

  @override
  State<CommandDialog> createState() => _CommandDialogState();
}

class _CommandDialogState extends State<CommandDialog> {
  final _Notice = GlobalKey();
  bool _Sending = false;
  String? _Error;
  int? _SubmittedRevision;

  @override
  void didUpdateWidget(CommandDialog Old) {
    super.didUpdateWidget(Old);
    if (_SubmittedRevision != widget.DraftRevision?.call()) _Error = null;
  }

  Future<void> _Submit({bool Alternative = false}) async {
    if (_Sending || widget.Unavailable != null) return;
    _SubmittedRevision = widget.DraftRevision?.call();
    setState(() {
      _Sending = true;
      _Error = null;
    });
    String? Error;
    try {
      Error = await (Alternative
          ? widget.Alternative!.Submit
          : widget.Submit)();
    } on Exception catch (Failure) {
      Error = CommandMessage(Failure);
    } on TypeError catch (Failure) {
      Error = CommandMessage(Failure);
    }
    if (!mounted) return;
    setState(() {
      _Sending = false;
      _Error = _SubmittedRevision == widget.DraftRevision?.call()
          ? Error
          : null;
    });
    if (Error == null) {
      if (widget.OnClose case final Close?) {
        Close();
      } else {
        Navigator.pop(context, true);
      }
    } else {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        final Notice = _Notice.currentContext;
        if (Notice != null) Scrollable.ensureVisible(Notice);
      });
    }
  }

  List<Widget> _Actions(BuildContext Context) {
    final Cancel = _Sending
        ? null
        : widget.OnClose ?? () => Navigator.pop(Context);
    final Confirm = _Sending || widget.Unavailable != null ? null : _Submit;
    final Label = _Sending
        ? widget.SendingAction ?? widget.Action
        : widget.Action;
    if (widget.WinUiActions) {
      if (widget.Alternative case final Other?) {
        return [
          WinUiButton(Label: Label, Accent: true, OnPressed: Confirm),
          WinUiButton(
            Label: Other.Label,
            OnPressed: Confirm == null
                ? null
                : () => _Submit(Alternative: true),
          ),
          WinUiButton(Label: '取消', OnPressed: Cancel),
        ];
      }
      final Width = (widget.Width - 8) / 2;
      return [
        SizedBox(
          width: Width,
          child: WinUiButton(Label: Label, Accent: true, OnPressed: Confirm),
        ),
        SizedBox(
          width: Width,
          child: WinUiButton(Label: '取消', OnPressed: Cancel),
        ),
      ];
    }
    return [
      TextButton(onPressed: Cancel, child: const Text('取消')),
      FilledButton(onPressed: Confirm, child: Text(Label)),
    ];
  }

  @override
  Widget build(BuildContext Context) => CallbackShortcuts(
    bindings: {
      const SingleActivator(LogicalKeyboardKey.enter, control: true): _Submit,
      if (widget.OnClose case final Close?)
        const SingleActivator(LogicalKeyboardKey.escape): () {
          if (!_Sending) Close();
        },
    },
    child: PopScope(
      canPop: !_Sending,
      child: WorkspaceDialog(
        Title: widget.Title,
        IconValue: widget.IconValue,
        Description: widget.Description,
        Width: widget.Width,
        Inline: widget.Inline,
        Opaque: widget.Opaque,
        Content: Column(
          mainAxisSize: MainAxisSize.min,
          crossAxisAlignment: CrossAxisAlignment.stretch,
          children: [
            widget.FieldsValue(_Submit),
            if (widget.Unavailable ?? _Error case final Message?)
              Padding(
                padding: const EdgeInsets.only(top: 8),
                child: InlineNotice(Message, key: _Notice, Error: true),
              ),
          ],
        ),
        Actions: _Actions(Context),
      ),
    ),
  );
}

class InfoDialog extends StatelessWidget {
  const InfoDialog(
    this.Title,
    this.Content, {
    super.key,
    this.IconValue = WorkspaceSymbols.Info,
  });
  final String Title;
  final Widget Content;
  final IconData IconValue;

  @override
  Widget build(BuildContext Context) => WorkspaceDialog(
    Title: Title,
    IconValue: IconValue,
    Content: Content,
    Actions: [
      TextButton(
        onPressed: () => Navigator.pop(Context),
        child: const Text('关闭'),
      ),
    ],
  );
}

class AddDeviceDialog extends StatefulWidget {
  const AddDeviceDialog(
    this.Model, {
    super.key,
    this.Device,
    this.OnSubmitted,
    this.PasteOnOpen = false,
  });
  final WorkspaceController Model;
  final RemoteDevice? Device;

  /// 仅限用户在设备首页按下 Ctrl+V 或点击粘贴入口。
  final bool PasteOnOpen;
  final void Function(int RequestId, bool Connect, String? ExpectedId)?
  OnSubmitted;

  @override
  State<AddDeviceDialog> createState() => _AddDeviceDialogState();
}

class _AddDeviceDialogState extends State<AddDeviceDialog> {
  static final _NumericCode = RegExp(r'^[0-9]{8}$');
  static final _Fingerprint = RegExp(r'^[a-fA-F0-9]{64}$');
  static int _NextRequest = DateTime.now().microsecondsSinceEpoch;
  int _Revision = 0;
  bool _Pasting = false;
  bool _Remote = false;
  String? _PasteError;
  final _Code = TextEditingController();
  final _Focus = FocusNode(debugLabel: '对方的添加码');
  bool get _Windows => defaultTargetPlatform == TargetPlatform.windows;
  late final _CanContinue =
      _Windows &&
      widget.OnSubmitted != null &&
      widget.Model.View?.PairRequestId != null &&
      widget.Device?.PhoneHost != true;

  @override
  void initState() {
    super.initState();
    if (widget.PasteOnOpen) {
      WidgetsBinding.instance.addPostFrameCallback((_) {
        if (mounted &&
            _Revision == 0 &&
            ModalRoute.of(context)?.isCurrent == true)
          _Paste();
      });
    }
  }

  String _Clean(String TextValue) {
    final Value = TextValue.trim();
    if (Value.length > 320) return Value;
    final Joined = Value.replaceAll(RegExp(r'\s'), '');
    if (_NumericCode.hasMatch(Joined) ||
        Joined.startsWith('LR1:') ||
        Joined.startsWith('LR2:')) {
      return Joined;
    }
    return Value;
  }

  @override
  void dispose() {
    _Focus.dispose();
    _Code.dispose();
    super.dispose();
  }

  Future<String?> _Pair({bool Connect = false}) async {
    if (_Pasting) return '请等待粘贴完成。';
    final Code = _Clean(_Code.text);
    if (Code.isEmpty) return '请输入对方生成的完整添加码。';
    if (Code.length > 320) return '内容太长，请只复制对方生成的添加码。';
    if (Code.startsWith('LRH1:') || Code.startsWith('LRH2:')) {
      return '这是服务连接码，请先配置自建服务，再输入对方的添加码。';
    }
    final Device = widget.Device;
    if (Device != null && Device.Tailnet && !Code.startsWith('LR1:')) {
      return '请使用 ${Device.Name} 生成的局域网添加码。';
    }
    final Numeric = _NumericCode.hasMatch(Code);
    if (widget.Model.View?.SupportsHub == false &&
        (Code.startsWith('LR2:') || Numeric)) {
      return '请在被控机的「本机接收」生成局域网添加码。';
    }
    if (Numeric && widget.Model.View?.Hub['enabled'] != true) {
      return '请先启用双方使用的自建中继。';
    }
    // 组网码保留被控端的本地地址，宿主按所选指纹校验原码并重选可达的组网地址。
    if (Device != null &&
        !Device.Tailnet &&
        (!Code.startsWith('LR1:') || Code.split(':')[1] != Device.Address)) {
      return '请使用 ${Device.Name} 生成的局域网添加码。';
    }
    final Current = widget.Model.View;
    if (Current == null || !Current.CanConnect) return '请先结束当前请求或会话。';
    if (_CanContinue && Current.PairRequestId == null)
      return '接收服务已切换，请重新打开配对窗口。';
    final Parts = Code.split(':');
    final Expected = Parts.length >= 5 && _Fingerprint.hasMatch(Parts[3])
        ? Parts[3].toLowerCase()
        : null;
    if (_CanContinue &&
        Device != null &&
        _Fingerprint.hasMatch(Device.Id) &&
        Expected != Device.Id.toLowerCase()) {
      return '添加码与所选电脑不符，请重新复制 ${Device.Name} 的添加码。';
    }
    final RequestId = ++_NextRequest;
    final Error = await widget.Model.Submit('pair', {
      'code': Code,
      if (_CanContinue) 'pairRequestId': RequestId,
      if (Device != null && Device.Tailnet) 'tailnetPeer': Device.Id,
    });
    if (mounted && Error == null && _CanContinue) {
      widget.OnSubmitted!(RequestId, Connect, Expected);
    }
    return Error;
  }

  void _EditCode(String TextValue) {
    final Code = _Clean(TextValue);
    setState(() {
      ++_Revision;
      _Remote =
          widget.Device == null &&
          widget.Model.View?.SupportsHub != false &&
          (Code.startsWith('LR2:') ||
              Code.startsWith('LRH') ||
              _NumericCode.hasMatch(Code));
      _PasteError = null;
    });
  }

  Future<void> _Paste() async {
    if (_Pasting) return;
    final Before = _Revision;
    setState(() => _Pasting = true);
    try {
      final Code = (await Clipboard.getData(
        Clipboard.kTextPlain,
      ))?.text?.trim();
      if (!mounted || Before != _Revision) return;
      if (Code == null || Code.isEmpty) {
        setState(() => _PasteError = '剪贴板没有可粘贴的文本。');
        return;
      }
      if (Code.length > 320) {
        setState(() => _PasteError = '内容太长，请只复制对方生成的添加码。');
        return;
      }
      final Clean = _Clean(Code);
      _Code.value = TextEditingValue(
        text: Clean,
        selection: TextSelection.collapsed(offset: Clean.length),
      );
      _EditCode(Clean);
      _Focus.requestFocus();
    } on PlatformException {
      if (mounted && Before == _Revision)
        setState(() => _PasteError = '无法读取剪贴板，请手动粘贴。');
    } finally {
      if (mounted) setState(() => _Pasting = false);
    }
  }

  @override
  Widget build(BuildContext Context) => CommandDialog(
    Title: widget.Device == null ? '添加设备' : '配对 ${widget.Device!.Name}',
    IconValue: WorkspaceSymbols.MonitorSmartphone,
    Opaque: _Windows,
    WinUiActions: _Windows,
    DraftRevision: () => _Revision,
    Description: widget.Device == null
        ? '请在另一台电脑打开纸鸢，从「本机接收」复制添加码。'
        : widget.Device!.Tailnet
        ? '已通过 Tailscale 发现，首次配对需对方确认'
        : '请在这台设备的「本机接收」中生成添加码。',
    Action: _CanContinue ? '配对并连接' : '核对设备',
    SendingAction: '正在发送…',
    Submit: () => _Pair(Connect: _CanContinue),
    Alternative: _CanContinue ? (Label: '仅配对', Submit: () => _Pair()) : null,
    FieldsValue: (Submit) => Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        TextField(
          key: const ValueKey('pair-code'),
          controller: _Code,
          focusNode: _Focus,
          autofocus: true,
          minLines: _Windows ? 1 : 2,
          maxLines: _Windows ? 3 : 4,
          textInputAction: _Windows ? TextInputAction.done : null,
          onSubmitted: _Windows ? (_) => Submit() : null,
          autocorrect: false,
          enableSuggestions: false,
          onChanged: _EditCode,
          decoration: InputDecoration(
            labelText: '添加码',
            suffixIcon: _Windows
                ? Padding(
                    padding: const EdgeInsets.all(5),
                    child: Tooltip(
                      message: '粘贴添加码',
                      child: WinUiButton(
                        Label: '粘贴',
                        Compact: true,
                        OnPressed: _Pasting ? null : _Paste,
                      ),
                    ),
                  )
                : IconButton(
                    tooltip: '粘贴添加码',
                    onPressed: _Paste,
                    icon: const Icon(WorkspaceSymbols.Clipboard, size: 17),
                  ),
          ),
        ),
        const SizedBox(height: 8),
        InlineNotice(
          widget.Device?.Tailnet == true
              ? '请粘贴对方「本机接收」里的完整局域网添加码，异地也可使用。'
              : _Remote
              ? (_Code.text.trimLeft().startsWith('LRH')
                    ? '服务连接码用于配置自建服务。'
                    : '已识别异地添加码。两端需配置同一自建服务。')
              : _CanContinue
              ? '只想保存设备、稍后再连接？请选择「仅配对」。'
              : '请对方在「本机接收」生成添加码。',
          ActionLabel: _Remote && widget.Model.View?.Hub['enabled'] != true
              ? '配置自建服务'
              : null,
          Action: _Remote && widget.Model.View?.Hub['enabled'] != true
              ? () => showDialog<bool>(
                  context: Context,
                  builder: (_) => HubDialog(widget.Model, Enable: true),
                )
              : null,
        ),
        if (_PasteError case final Error?) InlineNotice(Error, Error: true),
      ],
    ),
  );
}

class HubDialog extends StatefulWidget {
  const HubDialog(this.Model, {super.key, this.Enable = false});
  final WorkspaceController Model;
  final bool Enable;

  @override
  State<HubDialog> createState() => _HubDialogState();
}

class _HubDialogState extends State<HubDialog> {
  late final _Hub = widget.Model.View!.Hub;
  late final bool _HasSaved =
      (_Hub['address'] as String? ?? '').isNotEmpty &&
      (_Hub['pin'] as String? ?? '').isNotEmpty;
  late bool _Enabled = widget.Enable || _Hub['enabled'] == true;
  bool _Replacing = false;
  bool _Sending = false;
  int _DraftRevision = 0;
  final _ConnectionCode = TextEditingController();
  final _CodeFocus = FocusNode(debugLabel: '服务连接码');
  String? _PasteError;

  @override
  void dispose() {
    _CodeFocus.dispose();
    _ConnectionCode.dispose();
    super.dispose();
  }

  bool get _ValidCode {
    final Match = RegExp(
      r'^LRH([12]):([0-9.]{7,15}):([0-9]{1,5}):[0-9a-fA-F]{64}(:[0-9a-fA-F]{64})?$',
    ).firstMatch(_ConnectionCode.text.trim());
    if (Match == null || (Match.group(1) == '2') != (Match.group(4) != null)) {
      return false;
    }
    final Parts = Match.group(2)!.split('.');
    final Port = int.tryParse(Match.group(3)!) ?? 0;
    return Port >= 1 &&
        Port <= 65535 &&
        Parts.length == 4 &&
        Parts.every((Part) {
          final Octet = int.tryParse(Part);
          return Octet != null &&
              Part.length <= 3 &&
              Octet >= 0 &&
              Octet <= 255;
        });
  }

  Future<void> _Paste() async {
    if (_Sending) return;
    final Before = _DraftRevision;
    String? Code;
    try {
      Code = (await Clipboard.getData(Clipboard.kTextPlain))?.text?.trim();
    } on Exception {
      // An unavailable clipboard uses the same recovery as an empty one.
    }
    if (!mounted || _Sending || Before != _DraftRevision) return;
    setState(() {
      _DraftRevision++;
      if (Code == null || Code.isEmpty) {
        _PasteError = '剪贴板没有文本，请复制服务提供者发来的连接码。';
        return;
      }
      _ConnectionCode.text = Code;
      _PasteError = null;
    });
  }

  Future<String?> _Save() async {
    if (!_HasSaved || (_Enabled && _Replacing)) {
      if (!_ValidCode) return '请重新粘贴完整的连接码。';
      setState(() => _Sending = true);
      try {
        return await widget.Model.Submit('joinRelay', {
          'connectionCode': _ConnectionCode.text.trim(),
        });
      } finally {
        if (mounted) setState(() => _Sending = false);
      }
    }
    if (_Enabled == (_Hub['enabled'] == true)) return null;
    setState(() => _Sending = true);
    try {
      return await widget.Model.Submit('hub', {
        'enabled': _Enabled,
        'address': _Hub['address'],
        'port': _Hub['port'],
        'pin': _Hub['pin'],
      });
    } finally {
      if (mounted) setState(() => _Sending = false);
    }
  }

  Widget _Windows(BuildContext Context) => CommandDialog(
    Title: '连接中转服务',
    IconValue: WorkspaceSymbols.Globe,
    DraftRevision: () => _DraftRevision,
    Unavailable: _ConnectionCode.text.trim().isNotEmpty && !_ValidCode
        ? RelayConnectionFields.Invalid
        : null,
    Width: 380,
    WinUiActions: true,
    Opaque: true,
    Action: !_HasSaved || (_Enabled && _Replacing) ? '验证并连接' : '保存',
    SendingAction: '正在验证连接…',
    Submit: _Save,
    FieldsValue: (Submit) => RelayConnectionFields(
      Controller: _ConnectionCode,
      CodeFocus: _CodeFocus,
      Valid: _ValidCode,
      Saved: _HasSaved,
      Enabled: _Enabled,
      Address: _Hub['address'] as String? ?? '',
      Port: _Hub['port'] as int? ?? 443,
      PasteError: _PasteError,
      Replacing: _Replacing,
      Saving: _Sending,
      OnCodeChanged: (_) => setState(() {
        _DraftRevision++;
        _PasteError = null;
      }),
      OnPaste: _Paste,
      OnSubmitted: Submit,
      OnEnabledChanged: (Value) => setState(() {
        _DraftRevision++;
        _Enabled = Value;
      }),
      OnReplace: () => setState(() {
        _DraftRevision++;
        _Replacing = true;
        _PasteError = null;
      }),
    ),
  );

  @override
  Widget build(BuildContext Context) =>
      defaultTargetPlatform == TargetPlatform.windows
      ? _Windows(Context)
      : _OtherDialog();

  Widget _OtherDialog() => CommandDialog(
    Title: '连接中转服务',
    IconValue: WorkspaceSymbols.Globe,
    Action: !_HasSaved || (_Enabled && _Replacing) ? '验证并连接' : '保存',
    SendingAction: '正在验证连接…',
    Submit: _Save,
    FieldsValue: (Submit) => Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        if (_HasSaved)
          SwitchListTile(
            contentPadding: EdgeInsets.zero,
            title: const Text('启用中转服务'),
            subtitle: Text('已保存的服务 · ${_Hub['address']}:${_Hub['port']}'),
            value: _Enabled,
            onChanged: (Value) => setState(() => _Enabled = Value),
          ),
        if (_HasSaved && _Enabled && !_Replacing)
          Align(
            alignment: Alignment.centerLeft,
            child: TextButton(
              onPressed: () => setState(() => _Replacing = true),
              child: const Text('更换中继'),
            ),
          ),
        if (!_HasSaved || (_Enabled && _Replacing)) ...[
          const Text('请向你信任的服务提供者获取这台电脑专用的连接码。'),
          const SizedBox(height: 12),
          TextField(
            controller: _ConnectionCode,
            autofocus: !_HasSaved,
            autocorrect: false,
            enableSuggestions: false,
            obscureText: true,
            decoration: InputDecoration(
              labelText: '服务连接码',
              errorText: _ConnectionCode.text.trim().isNotEmpty && !_ValidCode
                  ? '连接码不完整或格式有误，请重新复制。'
                  : null,
              errorMaxLines: 2,
            ),
            onChanged: (_) => setState(() => _PasteError = null),
            onSubmitted: (_) => Submit(),
          ),
          Align(
            alignment: Alignment.centerLeft,
            child: TextButton.icon(
              onPressed: _Paste,
              icon: const Icon(WorkspaceSymbols.ClipboardPaste),
              label: const Text('粘贴连接码'),
            ),
          ),
          if (_PasteError case final Error?) InlineNotice(Error, Error: true),
        ],
      ],
    ),
  );
}
