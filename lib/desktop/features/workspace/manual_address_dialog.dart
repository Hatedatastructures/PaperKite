part of 'workspace_shell.dart';

/// 手动 IPv4 输入的检查结果。只决定即时提示，提交仍由本机服务复核。
enum ManualAddressIssue { Empty, Format, NonLocal, Loopback, Protocol }

/// 检查手动填入的 IPv4 是否为服务接受的局域网范围。
///
/// 范围与 `IPv4::IsLocalRange()` 对齐：RFC 1918、链路本地 169.254/16 和
/// 100.64/10（Tailscale 等组网地址）。回环、公网和其他保留地址在本地即时说明，
/// 不发出连接命令。点分十进制的每一段须为 1–3 位数字，与原生解析一致。
ManualAddressIssue? CheckManualAddress(String TextValue) {
  final Text = TextValue.trim();
  if (Text.isEmpty) return ManualAddressIssue.Empty;
  if (Text.contains('://')) return ManualAddressIssue.Protocol;
  final Match = RegExp(
    r'^(\d{1,3})\.(\d{1,3})\.(\d{1,3})\.(\d{1,3})$',
  ).firstMatch(Text);
  if (Match == null) return ManualAddressIssue.Format;
  final Parts = List<int>.generate(
    4,
    (Index) => int.parse(Match.group(Index + 1)!),
  );
  if (Parts.any((Part) => Part > 255)) return ManualAddressIssue.Format;
  final First = Parts[0], Second = Parts[1];
  if (First == 127) return ManualAddressIssue.Loopback;
  if (First == 0 || First >= 224) return ManualAddressIssue.NonLocal;
  final Local =
      First == 10 ||
      (First == 172 && Second >= 16 && Second <= 31) ||
      (First == 192 && Second == 168) ||
      (First == 169 && Second == 254) ||
      (First == 100 && Second >= 64 && Second <= 127);
  return Local ? null : ManualAddressIssue.NonLocal;
}

/// 仅为同一台已配对电脑保留上一次的手动地址。点击粘贴才读取剪贴板。
class ManualAddressDialog extends StatefulWidget {
  const ManualAddressDialog({
    super.key,
    required this.DeviceName,
    this.InitialAddress = '',
    required this.OnSubmit,
  });

  final String DeviceName;
  final String InitialAddress;

  final Future<String?> Function(String Address) OnSubmit;

  @override
  State<ManualAddressDialog> createState() => _ManualAddressDialogState();
}

class _ManualAddressDialogState extends State<ManualAddressDialog> {
  static const _ErrorKey = ValueKey('manual-address-error');
  static const _PasteErrorKey = ValueKey('manual-address-paste-error');
  static const _DeviceKey = ValueKey('manual-address-device');

  late final TextEditingController _Address = TextEditingController(
    text: widget.InitialAddress,
  );
  final FocusNode _AddressFocus = FocusNode(debugLabel: '手动 IPv4 地址');
  String? _PasteError;
  String? _SubmitError;
  bool _Attempted = false;
  bool _Pasting = false;
  bool _Sending = false;

  @override
  void dispose() {
    _AddressFocus.dispose();
    _Address.dispose();
    super.dispose();
  }

  String? get _InlineError {
    final Issue = CheckManualAddress(_Address.text);
    if (Issue == null) return null;
    if (!_Attempted &&
        (Issue == ManualAddressIssue.Empty ||
            (Issue == ManualAddressIssue.Format &&
                RegExp(r'^[\d.]{1,15}$').hasMatch(_Address.text))))
      return null;
    return switch (Issue) {
      ManualAddressIssue.Empty => '请输入已配对电脑的 IPv4 地址。',
      ManualAddressIssue.Format => '地址格式不完整，请按 192.168.1.20 的形式输入。',
      ManualAddressIssue.NonLocal =>
        '只能手动连接局域网地址（如 192.168.1.20）。100.64.0.0/10 内的 Tailscale 组网地址也可以填写。',
      ManualAddressIssue.Loopback => '不能连接本机回环地址（127 开头），请填写对方的局域网地址。',
      ManualAddressIssue.Protocol => '这里只需要 IPv4 地址，不用填写 http:// 或端口。',
    };
  }

  void _Changed(String _) => setState(() {
    _PasteError = null;
    _SubmitError = null;
    _Attempted = false;
  });

  void _Cancel() {
    if (_Sending) return;
    Navigator.of(context).pop();
  }

  Future<void> _Submit() async {
    if (_Sending || _Pasting) return;
    final Issue = CheckManualAddress(_Address.text);
    if (Issue != null) {
      setState(() => _Attempted = true);
      _AddressFocus.requestFocus();
      return;
    }
    final Address = _Address.text.trim();
    setState(() {
      _SubmittingReset();
      _Sending = true;
    });
    String? Error;
    try {
      Error = await widget.OnSubmit(Address);
    } on Exception catch (Failure) {
      Error = CommandMessage(Failure);
    } on TypeError catch (Failure) {
      Error = CommandMessage(Failure);
    }
    if (!mounted) return;
    setState(() {
      _Sending = false;
      _SubmitError = Error;
    });
    if (Error == null) Navigator.of(context).pop(true);
  }

  void _SubmittingReset() {
    _SubmitError = null;
    _PasteError = null;
  }

  Future<void> _Paste() async {
    if (_Pasting || _Sending) return;
    setState(() => _Pasting = true);
    try {
      final Value = (await Clipboard.getData(Clipboard.kTextPlain))?.text;
      if (!mounted) return;
      final Text = Value?.trim() ?? '';
      setState(() {
        _SubmittingReset();
        if (Text.isEmpty) {
          _PasteError = '剪贴板没有文本，请先复制对方的 IPv4 地址。';
          return;
        }
        _Address.value = TextEditingValue(
          text: Text,
          selection: TextSelection.collapsed(offset: Text.length),
        );
        _Attempted = true;
      });
      _AddressFocus.requestFocus();
    } on PlatformException {
      if (mounted) setState(() => _PasteError = '无法读取剪贴板，请手动输入地址。');
    } finally {
      if (mounted) setState(() => _Pasting = false);
    }
  }

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Error = _InlineError;
    Widget Caption(String TextValue, {bool Strong = false, Key? KeyValue}) =>
        Text(
          TextValue,
          key: KeyValue,
          style: TextStyle(
            fontSize: Strong ? 15 : 12.5,
            fontWeight: Strong ? FontWeight.w600 : FontWeight.w400,
            height: 1.45,
            color: Strong ? T.Ink : T.InkSecondary,
          ),
        );
    final Border = WinUiInputBorder(
      borderSide: BorderSide(color: T.ControlStroke),
      BottomColor: T.ControlBottomStroke,
      BottomWidth: 1.2,
    );
    final FocusedBorder = WinUiInputBorder(
      borderSide: BorderSide(color: T.ControlStroke),
      BottomColor: Error != null ? T.Danger : T.Accent,
      BottomWidth: 2,
    );
    final ErrorBorder = WinUiInputBorder(
      borderSide: BorderSide(color: T.DangerStroke),
      BottomColor: T.Danger,
      BottomWidth: 2,
    );
    final AddressRow = Row(
      crossAxisAlignment: CrossAxisAlignment.center,
      children: [
        Expanded(
          child: Semantics(
            label: '对方的 IPv4 地址',
            child: TextField(
              key: const ValueKey('manual-address-field'),
              controller: _Address,
              focusNode: _AddressFocus,
              autofocus: true,
              readOnly: _Sending || _Pasting,
              autocorrect: false,
              enableSuggestions: false,
              enableIMEPersonalizedLearning: false,
              maxLines: 1,
              scrollPadding: const EdgeInsets.all(24),
              style: TextStyle(
                fontFamily: WindowsTextFamily,
                fontFamilyFallback: WindowsTextFallback,
                fontSize: 14,
                height: 1.4,
                color: T.Ink,
              ),
              decoration: InputDecoration(
                hintText: '例如 192.168.1.20',
                hintStyle: TextStyle(
                  fontFamily: WindowsTextFamily,
                  fontFamilyFallback: WindowsTextFallback,
                  fontSize: 13.5,
                  color: T.InkSecondary,
                ),
                filled: true,
                fillColor: T.CardBg,
                isDense: true,
                contentPadding: const EdgeInsets.symmetric(
                  horizontal: 12,
                  vertical: 12,
                ),
                border: Border,
                enabledBorder: Error != null ? ErrorBorder : Border,
                focusedBorder: FocusedBorder,
                disabledBorder: Border,
                errorBorder: ErrorBorder,
                focusedErrorBorder: FocusedBorder,
              ),
              onChanged: _Changed,
              onSubmitted: (_) => _Submit(),
            ),
          ),
        ),
        const SizedBox(width: 8),
        _ManualPasteButton(
          KeyValue: const ValueKey('manual-address-paste'),
          Disabled: _Pasting || _Sending,
          OnPressed: _Paste,
        ),
      ],
    );
    final Body = Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            const FluentLineIcon(WorkspaceSymbols.Monitor, SizeValue: 18),
            const SizedBox(width: 8),
            Expanded(
              child: Caption(
                widget.DeviceName,
                Strong: true,
                KeyValue: _DeviceKey,
              ),
            ),
            const SizedBox(width: 8),
            Text('已配对', style: TextStyle(fontSize: 12, color: T.InkSecondary)),
          ],
        ),
        const SizedBox(height: 20),
        Caption('对方的 IPv4 地址'),
        const SizedBox(height: 7),
        AddressRow,
        const SizedBox(height: 8),
        if (Error == null && _PasteError == null && _SubmitError == null)
          Caption('填写局域网或 Tailscale 组网地址，无需端口。'),
        if (Error != null) InlineNotice(Error, key: _ErrorKey, Error: true),
        if (_SubmitError case final Message?)
          InlineNotice(
            Message,
            key: const ValueKey('manual-address-submit-error'),
            Error: true,
          ),
        if (_PasteError case final Message?)
          InlineNotice(Message, key: _PasteErrorKey, Error: true),
      ],
    );
    final ActionWidth = (400 - 8) / 2;
    return CallbackShortcuts(
      bindings: {
        const SingleActivator(LogicalKeyboardKey.enter): _Submit,
        const SingleActivator(LogicalKeyboardKey.numpadEnter): _Submit,
        const SingleActivator(LogicalKeyboardKey.escape): _Cancel,
      },
      child: PopScope(
        canPop: !_Sending,
        child: WorkspaceDialog(
          Title: '通过 IPv4 连接',
          IconValue: WorkspaceSymbols.Globe,
          Width: 400,
          Opaque: true,
          Content: Body,
          Actions: [
            SizedBox(
              width: ActionWidth,
              child: WinUiButton(
                Label: _Sending ? '正在连接…' : '连接',
                Accent: true,
                OnPressed: _Sending ? null : _Submit,
              ),
            ),
            SizedBox(
              width: ActionWidth,
              child: WinUiButton(
                Label: '取消',
                OnPressed: _Sending ? null : _Cancel,
              ),
            ),
          ],
        ),
      ),
    );
  }
}

class _ManualPasteButton extends StatelessWidget {
  const _ManualPasteButton({
    required this.KeyValue,
    required this.Disabled,
    required this.OnPressed,
  });

  final Key KeyValue;
  final bool Disabled;
  final VoidCallback OnPressed;

  @override
  Widget build(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    return Semantics(
      button: true,
      enabled: !Disabled,
      label: '粘贴 IPv4 地址',
      hint: '读取剪贴板并填入地址',
      onTap: Disabled ? null : OnPressed,
      excludeSemantics: true,
      child: WinUiButton(
        key: KeyValue,
        Label: '粘贴',
        Compact: true,
        OnPressed: Disabled ? null : OnPressed,
        Child: Row(
          mainAxisSize: MainAxisSize.min,
          children: [
            FluentLineIcon(
              WorkspaceSymbols.ClipboardPaste,
              SizeValue: 15,
              ColorValue: T.Ink,
              Disabled: Disabled,
            ),
            const SizedBox(width: 6),
            const Text('粘贴', style: TextStyle(fontSize: 13)),
          ],
        ),
      ),
    );
  }
}
