import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:material_ui/material_ui.dart';

import '../../widgets/winui3/winui3_controls.dart';
import '../../widgets/workspace/notices.dart';

/// Windows 连接中转服务的字段。
///
/// 连接码使用实色输入框和原生遮蔽；只有用户主动点击粘贴才会读取剪贴板。
/// 已保存的服务显示地址和开关，更换时为原来的服务保留具体地址，避免误改。
class RelayConnectionFields extends StatelessWidget {
  const RelayConnectionFields({
    super.key,
    required this.Controller,
    required this.Valid,
    required this.Saved,
    required this.Enabled,
    required this.Address,
    required this.Port,
    required this.PasteError,
    required this.OnCodeChanged,
    required this.OnPaste,
    required this.OnSubmitted,
    required this.OnEnabledChanged,
    required this.OnReplace,
    required this.Replacing,
    required this.Saving,
    this.CodeFocus,
  });

  final TextEditingController Controller;
  final bool Valid, Saved, Enabled, Replacing, Saving;
  final String Address;
  final int Port;
  final String? PasteError;
  final ValueChanged<String> OnCodeChanged;
  final VoidCallback OnPaste;
  final VoidCallback OnSubmitted;
  final ValueChanged<bool> OnEnabledChanged;
  final VoidCallback OnReplace;
  final FocusNode? CodeFocus;

  static const Invalid = '连接码不完整或格式有误，请重新复制。';

  @override
  Widget build(BuildContext Context) =>
      Saved && !Replacing ? _SavedService(Context) : _ConnectionCode(Context);

  Widget _SavedService(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Disabled = Saving;
    final ServiceAddress = '$Address:$Port';
    return Column(
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Row(
          children: [
            Expanded(
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text(
                    '启用中转服务',
                    style: TextStyle(
                      fontSize: 14,
                      fontWeight: FontWeight.w700,
                      color: T.Ink,
                    ),
                  ),
                  const SizedBox(height: 2),
                  Text(
                    ServiceAddress,
                    style: TextStyle(
                      fontFamily: WindowsTextFamily,
                      fontFamilyFallback: WindowsTextFallback,
                      fontSize: 12.5,
                      color: T.InkSecondary,
                    ),
                  ),
                ],
              ),
            ),
            const SizedBox(width: 12),
            Semantics(
              toggled: Enabled,
              enabled: !Disabled,
              label: '启用中转服务',
              onTap: Disabled ? null : () => OnEnabledChanged(!Enabled),
              excludeSemantics: true,
              child: fluent.ToggleSwitch(
                checked: Enabled,
                onChanged: Disabled ? null : (Value) => OnEnabledChanged(Value),
                semanticLabel: '启用中转服务',
              ),
            ),
          ],
        ),
        if (Enabled) ...[
          const SizedBox(height: 10),
          Align(
            alignment: Alignment.centerLeft,
            child: WinUiButton(
              Label: '更换中转服务',
              Compact: true,
              Subtle: true,
              OnPressed: Disabled ? null : OnReplace,
            ),
          ),
          const SizedBox(height: 4),
          Text(
            '已启用。更换服务会重新验证连接码。',
            style: TextStyle(fontSize: 12, color: T.InkSecondary),
          ),
        ] else ...[
          const SizedBox(height: 8),
          Text(
            '已停用。同网直连无需配置中转。',
            style: TextStyle(fontSize: 12, color: T.InkSecondary),
          ),
        ],
      ],
    );
  }

  Widget _ConnectionCode(BuildContext Context) {
    final T = FluentTokens.FromContext(Context);
    final Draft = Controller.text.trim();
    final Invalid = Draft.isNotEmpty && !Valid;
    final Disabled = Saving;
    final Border = WinUiInputBorder(
      borderSide: BorderSide(color: T.ControlStroke),
      BottomColor: T.ControlBottomStroke,
      BottomWidth: 1.2,
    );
    final Focused = WinUiInputBorder(
      borderSide: BorderSide(color: T.ControlStroke),
      BottomColor: Invalid ? T.Danger : T.Accent,
      BottomWidth: 2,
    );
    final InvalidBorder = WinUiInputBorder(
      borderSide: BorderSide(color: T.DangerStroke),
      BottomColor: T.Danger,
      BottomWidth: 2,
    );
    return Column(
      mainAxisSize: MainAxisSize.min,
      crossAxisAlignment: CrossAxisAlignment.stretch,
      children: [
        Text(
          '同网直连无需中转。跨网时请使用这台电脑专属的连接码。',
          style: TextStyle(fontSize: 13, height: 1.5, color: T.InkSecondary),
        ),
        const SizedBox(height: 14),
        Row(
          crossAxisAlignment: CrossAxisAlignment.center,
          children: [
            Expanded(
              child: Semantics(
                label: '服务连接码',
                child: TextField(
                  key: const ValueKey('relay-code-field'),
                  controller: Controller,
                  focusNode: CodeFocus,
                  autofocus: true,
                  enabled: !Disabled,
                  autocorrect: false,
                  enableSuggestions: false,
                  enableIMEPersonalizedLearning: false,
                  obscureText: true,
                  maxLines: 1,
                  scrollPadding: const EdgeInsets.all(24),
                  style: TextStyle(
                    fontFamily: WindowsTextFamily,
                    fontFamilyFallback: WindowsTextFallback,
                    fontSize: 13,
                    color: T.Ink,
                  ),
                  decoration: InputDecoration(
                    hintText: '输入或粘贴服务连接码',
                    hintStyle: TextStyle(
                      fontFamily: WindowsTextFamily,
                      fontFamilyFallback: WindowsTextFallback,
                      fontSize: 13,
                      color: T.InkSecondary,
                    ),
                    hintMaxLines: 1,
                    isDense: true,
                    filled: true,
                    fillColor: T.CardBg,
                    contentPadding: const EdgeInsets.symmetric(
                      horizontal: 12,
                      vertical: 13,
                    ),
                    border: Border,
                    enabledBorder: Invalid ? InvalidBorder : Border,
                    focusedBorder: Focused,
                    disabledBorder: Border,
                    errorBorder: InvalidBorder,
                    focusedErrorBorder: Focused,
                  ),
                  onChanged: OnCodeChanged,
                  onSubmitted: (_) => OnSubmitted(),
                ),
              ),
            ),
            const SizedBox(width: 8),
            _PasteButton(Disabled: Disabled, OnPressed: OnPaste),
          ],
        ),
        if (PasteError case final Message?) ...[
          const SizedBox(height: 4),
          InlineNotice(
            Message,
            key: const ValueKey('relay-paste-error'),
            Error: true,
          ),
        ],
      ],
    );
  }
}

class _PasteButton extends StatelessWidget {
  const _PasteButton({required this.Disabled, required this.OnPressed});

  final bool Disabled;
  final VoidCallback OnPressed;

  @override
  Widget build(BuildContext Context) => Semantics(
    button: true,
    enabled: !Disabled,
    label: '粘贴服务连接码',
    onTap: Disabled ? null : OnPressed,
    hint: '读取剪贴板并填入连接码',
    excludeSemantics: true,
    child: fluent.HoverButton(
      onPressed: Disabled ? null : OnPressed,
      builder: (Context, States) {
        final T = FluentTokens.FromContext(Context);
        final Ink = Disabled
            ? T.InkTertiary
            : States.isHovered || States.isFocused
            ? T.Accent
            : T.Ink;
        final Bg = Disabled
            ? T.SubCard
            : States.isPressed
            ? T.ControlPressed
            : States.isHovered
            ? T.ControlHover
            : T.ControlBg;
        return Container(
          constraints: const BoxConstraints(minHeight: 36),
          padding: const EdgeInsets.symmetric(horizontal: 12, vertical: 8),
          decoration: BoxDecoration(
            color: Bg,
            borderRadius: BorderRadius.circular(5),
            border: Border.all(color: T.ControlStroke),
          ),
          child: Row(
            mainAxisSize: MainAxisSize.min,
            children: [
              FluentLineIcon(
                WorkspaceSymbols.ClipboardPaste,
                SizeValue: 15,
                ColorValue: Ink,
                Disabled: Disabled,
              ),
              const SizedBox(width: 6),
              Text('粘贴', style: TextStyle(fontSize: 13, color: Ink)),
            ],
          ),
        );
      },
    ),
  );
}
