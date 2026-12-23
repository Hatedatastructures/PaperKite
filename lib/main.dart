import 'dart:async';
import 'dart:io' show Platform;

import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter/foundation.dart'
    show TargetPlatform, defaultTargetPlatform;
import 'package:flutter/services.dart';
import 'package:material_ui/material_ui.dart';

import 'desktop/features/workspace/session_tool_app.dart';
import 'desktop/features/workspace/workspace_shell.dart';
import 'mobile/theme/coloros_style.dart';
import 'mobile/home/security_gate.dart';
import 'desktop/widgets/winui3/winui3_controls.dart';
import 'desktop/core/workspace.dart';
import 'desktop/core/workspace_controller.dart';

export 'desktop/features/workspace/workspace_shell.dart' show WorkspaceScreen;

void main(List<String> Arguments) {
  final Mode = Arguments.contains('--theme=light')
      ? ThemeMode.light
      : Arguments.contains('--theme=dark')
      ? ThemeMode.dark
      : ThemeMode.system;
  for (final Argument in Arguments) {
    final Displays = Argument.startsWith('--display-window=');
    final Prefix = Displays ? '--display-window=' : '--quality-window=';
    if (!Argument.startsWith(Prefix)) continue;
    final Generation = int.tryParse(Argument.substring(Prefix.length));
    if (Generation != null) {
      runApp(
        SessionToolApp(Generation: Generation, Displays: Displays, Mode: Mode),
      );
      return;
    }
  }
  if (Platform.isAndroid || Platform.isIOS) {
    WidgetsFlutterBinding.ensureInitialized();
    unawaited(SystemChrome.setEnabledSystemUIMode(SystemUiMode.edgeToEdge));
    MobileThemeMode.value = Mode;
    unawaited(LoadMobileThemeMode());
    runApp(
      ValueListenableBuilder<ThemeMode>(
        valueListenable: MobileThemeMode,
        builder: (_, ActiveMode, _) => MaterialApp(
          title: 'PaperKite',
          debugShowCheckedModeBanner: false,
          scrollBehavior: const ColorOsScrollBehavior(),
          theme: BuildColorOsTheme(Brightness.light),
          darkTheme: BuildColorOsTheme(Brightness.dark),
          themeMode: ActiveMode,
          home: const MobileSecurityGate(),
        ),
      ),
    );
    return;
  }
  runApp(
    PaperKiteApp(
      ThemeModeValue: Mode,
      ReceiverOnly: Arguments.contains('--installed-receiver'),
    ),
  );
}

class PaperKiteApp extends StatefulWidget {
  const PaperKiteApp({
    super.key,
    this.WorkspaceValue = const Workspace(),
    this.ThemeModeValue = ThemeMode.system,
    this.ReceiverOnly = false,
  });
  final Workspace WorkspaceValue;
  final ThemeMode ThemeModeValue;
  final bool ReceiverOnly;

  @override
  State<PaperKiteApp> createState() => _PaperKiteAppState();
}

class _PaperKiteAppState extends State<PaperKiteApp> {
  static const _Channel = MethodChannel('lanremote/appearance');
  late ThemeMode _Mode = widget.ThemeModeValue;
  WinUiAccents? _SystemAccent;
  WinUiAccents? _CachedThemeAccent;
  bool _ThemesBuilt = false;
  late ThemeData _CachedLightTheme;
  late ThemeData _CachedDarkTheme;
  late FluentTokens _CachedLightTokens;
  late FluentTokens _CachedDarkTokens;
  bool? _NativeDark;
  bool _Saving = false;
  String? _Issue;
  int _Revision = 0;

  void _EnsureThemeCache() {
    if (_ThemesBuilt && _CachedThemeAccent == _SystemAccent) return;
    _CachedThemeAccent = _SystemAccent;
    _CachedLightTheme = BuildWorkspaceTheme(
      Brightness.light,
      SystemAccent: _SystemAccent?.Light,
    );
    _CachedDarkTheme = BuildWorkspaceTheme(
      Brightness.dark,
      SystemAccent: _SystemAccent?.Dark,
    );
    _CachedLightTokens = FluentTokens.Of(
      Brightness.light,
      SystemAccent: _SystemAccent?.Light,
    );
    _CachedDarkTokens = FluentTokens.Of(
      Brightness.dark,
      SystemAccent: _SystemAccent?.Dark,
    );
    _ThemesBuilt = true;
  }

  bool get _Windows => defaultTargetPlatform == TargetPlatform.windows;

  @override
  void initState() {
    super.initState();
    if (_Windows) {
      unawaited(_LoadAppearance());
    }
  }

  void _SetAccent(WinUiAccents Next) {
    if (mounted && _SystemAccent != Next) setState(() => _SystemAccent = Next);
  }

  Future<void> _LoadAppearance() async {
    final Revision = _Revision;
    try {
      final Stored = await _Channel.invokeMethod<String>('read');
      final Mode = switch (Stored) {
        'light' => ThemeMode.light,
        'dark' => ThemeMode.dark,
        'system' => ThemeMode.system,
        _ => widget.ThemeModeValue,
      };
      if (mounted && _Revision == Revision && _Mode != Mode) {
        setState(() => _Mode = Mode);
      }
    } on Exception {
      // The system theme remains usable if a profile or older runner cannot read preferences.
    }
  }

  Future<void> _SwitchAppearance(ThemeMode Mode) async {
    if (_Saving || Mode == _Mode) return;
    ++_Revision;
    setState(() {
      _Issue = null;
      _Saving = true;
    });
    try {
      await _Channel.invokeMethod<void>('write', Mode.name);
      if (mounted) setState(() => _Mode = Mode);
    } on Exception catch (Error) {
      if (mounted) setState(() => _Issue = CommandMessage(Error));
    } finally {
      if (mounted) setState(() => _Saving = false);
    }
  }

  Future<void> _ApplyNativeTheme(bool Dark) async {
    try {
      await _Channel.invokeMethod<void>('apply', Dark);
    } on Exception {
      // The Flutter surface can still honor its theme without a native session window.
    }
  }

  @override
  Widget build(BuildContext Context) {
    _EnsureThemeCache();
    return MaterialApp(
      debugShowCheckedModeBanner: false,
      title: 'PaperKite',
      localizationsDelegates: const [
        fluent.FluentLocalizations.delegate,
        DefaultMaterialLocalizations.delegate,
        DefaultWidgetsLocalizations.delegate,
      ],
      theme: _CachedLightTheme,
      darkTheme: _CachedDarkTheme,
      themeMode: _Mode,
      themeAnimationDuration: _Windows
          ? Duration.zero
          : kThemeAnimationDuration,
      builder: (Context, Child) {
        final BrightnessValue = Theme.of(Context).brightness;
        final Dark = BrightnessValue == Brightness.dark;
        final Tokens = Dark ? _CachedDarkTokens : _CachedLightTokens;
        if (_Windows && _NativeDark != Dark) {
          _NativeDark = Dark;
          WidgetsBinding.instance.addPostFrameCallback((_) {
            if (mounted && _NativeDark == Dark) {
              unawaited(_ApplyNativeTheme(Dark));
            }
          });
        }
        return WinUiWindowMaterial(
          Tokens: Tokens,
          SystemAccent: Dark ? _SystemAccent?.Dark : _SystemAccent?.Light,
          OnAccent: _SetAccent,
          OnReload: (Name) {
            if (!mounted || _Saving) return;
            ++_Revision;
            setState(() {
              _Issue = null;
              _Mode = switch (Name) {
                'dark' => ThemeMode.dark,
                'light' => ThemeMode.light,
                _ => ThemeMode.system,
              };
            });
          },
          Child: Child!,
        );
      },
      home: WorkspaceScreen(
        WorkspaceValue: widget.WorkspaceValue,
        Appearance: _Mode,
        ChangeAppearance: _Windows && !_Saving ? _SwitchAppearance : null,
        AppearanceIssue: _Issue,
        ReceiverOnly: widget.ReceiverOnly,
      ),
    );
  }
}
