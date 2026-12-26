import 'dart:async';
import 'dart:convert';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/desktop/desktop_page.dart';
import 'package:paperkite_workspace/mobile/core/device_identity.dart';
import 'package:paperkite_workspace/mobile/core/mobile_pairing.dart';
import 'package:paperkite_workspace/mobile/core/device_directory.dart';
import 'package:paperkite_workspace/mobile/home/mobile_home.dart';
import 'package:paperkite_workspace/mobile/theme/coloros_style.dart';
import 'package:material_ui/material_ui.dart';
import 'package:webview_flutter_platform_interface/webview_flutter_platform_interface.dart';

class _Page extends PlatformWebViewWidget {
  _Page(super.params) : super.implementation();

  @override
  Widget build(BuildContext Context) => const SizedBox.expand();
}

class _Navigation extends PlatformNavigationDelegate {
  _Navigation(super.params) : super.implementation();

  @override
  Future<void> setOnNavigationRequest(
    NavigationRequestCallback Callback,
  ) async {}
}

class _Browser extends PlatformWebViewController {
  _Browser(super.params) : super.implementation();

  JavaScriptChannelParams? Listener;
  int Loads = 0;
  final Scripts = <String>[];

  @override
  Future<void> setJavaScriptMode(JavaScriptMode Mode) async {}
  @override
  Future<void> setBackgroundColor(Color Value) async {}
  @override
  Future<void> setPlatformNavigationDelegate(
    PlatformNavigationDelegate Delegate,
  ) async {}
  @override
  Future<void> addJavaScriptChannel(JavaScriptChannelParams Channel) async {
    expect(Channel.name, 'DesktopUi');
    Listener = Channel;
  }

  @override
  Future<void> removeJavaScriptChannel(String Name) async {
    if (Listener?.name == Name) Listener = null;
  }

  @override
  Future<void> loadFlutterAsset(String Path) async {
    expect(Path, 'assets/desktop/index.html');
    Loads++;
  }

  @override
  Future<void> runJavaScript(String Script) async => Scripts.add(Script);
}

class _WebPlatform extends WebViewPlatform {
  final Created = <_Browser>[];
  @override
  PlatformNavigationDelegate createPlatformNavigationDelegate(
    PlatformNavigationDelegateCreationParams Params,
  ) => _Navigation(Params);

  @override
  PlatformWebViewWidget createPlatformWebViewWidget(
    PlatformWebViewWidgetCreationParams Params,
  ) => _Page(Params);

  @override
  PlatformWebViewController createPlatformWebViewController(
    PlatformWebViewControllerCreationParams Params,
  ) {
    final Result = _Browser(Params);
    Created.add(Result);
    return Result;
  }
}

void main() {
  TestWidgetsFlutterBinding.ensureInitialized();
  final Messenger =
      TestDefaultBinaryMessengerBinding.instance.defaultBinaryMessenger;
  testWidgets('首次连接不读预取壁纸，桌面就绪回调后才保存，返回后只显示对应设备壁纸', (Tester) async {
    final Previous = WebViewPlatform.instance;
    WebViewPlatform.instance = _WebPlatform();
    if (Previous != null)
      addTearDown(() => WebViewPlatform.instance = Previous);
    final Peer = PairedDevice('工作站', '192.0.2.11', 45861, '1' * 64);
    final Directory = DeviceDirectory()..SetOnline(Peer.Fingerprint, true);
    final Bytes = await Tester.runAsync(
      () => rootBundle.load('assets/desktop/workspace-cover.webp'),
    );
    Directory.Thumbnails[Peer.Fingerprint] = Bytes!.buffer.asUint8List();
    final Store = <String, String>{
      'identity': jsonEncode({'certificate': 'fixture', 'key': 'fixture'}),
      'devices': jsonEncode([Peer.ToJson()]),
      'preferences': jsonEncode({'haptics': false}),
    };
    var WallpaperReads = 0;
    const Channel = MethodChannel('lanremote/mobile_store');
    Messenger.setMockMethodCallHandler(Channel, (Call) async {
      final Key = Call.arguments['key'] as String;
      if (Key == 'wallpapers_v2') WallpaperReads++;
      if (Call.method == 'write') Store[Key] = Call.arguments['value'];
      return Call.method == 'read' ? Store[Key] : null;
    });
    addTearDown(() => Messenger.setMockMethodCallHandler(Channel, null));
    for (final Name in ['network_events', 'gamepad_events', 'audio_events']) {
      final Events = MethodChannel('lanremote/$Name');
      Messenger.setMockMethodCallHandler(Events, (_) async => null);
      addTearDown(() => Messenger.setMockMethodCallHandler(Events, null));
    }
    Tester.view.devicePixelRatio = 1;
    Tester.view.physicalSize = const Size(1152, 720);
    addTearDown(Tester.view.reset);
    await Tester.pumpWidget(
      MaterialApp(
        home: MobileHome(
          LockedOnLeave: false,
          ToggleLock: () async => null,
          CreateDirectory: () => Directory,
        ),
      ),
    );
    await Tester.pumpAndSettle();
    final InitialReads = WallpaperReads;
    await Tester.tap(find.text('进入桌面'));
    await Tester.pump();
    await Tester.pump(const Duration(milliseconds: 600));
    final Page = Tester.widget<MobileDesktopPage>(
      find.byType(MobileDesktopPage),
    );
    expect(Page.FirstDesktop, isTrue);
    expect(Page.BackdropBytes, isNull);
    expect(WallpaperReads, InitialReads);
    expect(
      find.descendant(
        of: find.byType(MobileDesktopPage),
        matching: find.image(
          const AssetImage('assets/mobile/windows_light.jpg'),
        ),
      ),
      findsOneWidget,
    );
    expect(Store['recent'], isNull);
    Page.OnConnected!();
    await Tester.pump();
    final Saved = jsonDecode(Store['recent']!);
    expect(Saved['peer'], Peer.Fingerprint);
    expect(Saved['desktops'], [Peer.Fingerprint]);
    expect(Saved['lastUse'][Peer.Fingerprint], isPositive);
    Navigator.of(Tester.element(find.byType(MobileDesktopPage))).pop();
    await Tester.pumpAndSettle();
    expect(
      Tester.widget<DeviceWallpaper>(find.byType(DeviceWallpaper)).Bytes,
      same(Directory.Thumbnails[Peer.Fingerprint]),
    );
    expect(find.textContaining('上次连接'), findsOneWidget);
    await Tester.pumpWidget(const SizedBox.shrink());
    await Tester.pump(const Duration(seconds: 7));
  });
  for (final WebFirst in [false, true]) {
    for (final Close in [false, true]) {
      for (final Broken in [false, true]) {
        testWidgets(
          'desktop startup webFirst=$WebFirst close=$Close badSettings=$Broken',
          (Tester) async {
            final Previous = WebViewPlatform.instance;
            final Platform = _WebPlatform();
            WebViewPlatform.instance = Platform;
            if (Previous != null)
              addTearDown(() => WebViewPlatform.instance = Previous);

            void Mock(String Name, Future<Object?> Function(MethodCall) Run) {
              final Channel = MethodChannel('lanremote/$Name');
              Messenger.setMockMethodCallHandler(Channel, Run);
              addTearDown(
                () => Messenger.setMockMethodCallHandler(Channel, null),
              );
            }

            for (final Name in [
              'network_events',
              'gamepad_events',
              'audio_events',
            ]) {
              Mock(Name, (_) async => null);
            }
            final Viewport = Completer<String?>();
            var Reads = 0, Permissions = 0;
            Mock('mobile_store', (Call) async {
              if (Call.method != 'read' || Call.arguments['key'] != 'viewports')
                return null;
              Reads++;
              return Viewport.future;
            });
            Mock('conditions', (Call) async {
              Permissions++;
              return {'network': 'cellular', 'refreshRate': 120};
            });
            final Peer = PairedDevice('Fixture', '127.0.0.1', 45861, '0' * 64);
            await Tester.pumpWidget(
              MaterialApp(
                home: MobileDesktopPage(
                  Peer,
                  DeviceIdentity('fixture', 'fixture'),
                ),
              ),
            );
            await Tester.pump();
            expect(Reads, 1);
            final Web = Platform.Created.single;
            expect(Web.Loads, 1);
            final Listener = Web.Listener!;
            void Ready() {
              for (var I = 0; I < 3; I++) {
                Listener.onMessageReceived(
                  const JavaScriptMessage(message: '{"type":"ready"}'),
                );
              }
            }

            void Restore() => Viewport.complete(Broken ? '{' : '{}');
            (WebFirst ? Ready : Restore)();
            await Tester.pump();
            expect(Permissions, 0);
            if (Close) await Tester.pumpWidget(const SizedBox());
            (WebFirst ? Restore : Ready)();
            await Tester.pump();
            await Tester.pump(const Duration(milliseconds: 350));
            expect(Permissions, Close ? 0 : 1);
            expect(
              find.text('使用蜂窝网络串流？'),
              Close ? findsNothing : findsOneWidget,
            );
            if (!Close) {
              await Tester.tap(find.text('取消'));
              await Tester.pumpAndSettle();
              await Tester.pumpWidget(const SizedBox());
            }
            await Tester.pump(const Duration(milliseconds: 500));
            expect(Web.Listener, isNull);
            expect(
              Web.Scripts.any((Value) => Value.contains('StartDesktop(')),
              isFalse,
            );
            expect(Tester.takeException(), isNull);
          },
        );
      }
    }
  }
}
