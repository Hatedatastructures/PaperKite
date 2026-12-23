import 'package:fluent_ui/fluent_ui.dart' as fluent;
import 'package:flutter_test/flutter_test.dart';
import 'package:material_ui/material_ui.dart';
import 'package:paperkite_workspace/desktop/core/workspace.dart';
import 'package:paperkite_workspace/desktop/core/workspace_controller.dart';
import 'package:paperkite_workspace/desktop/features/devices/connection_records.dart';
import 'package:paperkite_workspace/desktop/widgets/winui3/winui3_controls.dart'
    show BuildFluentTheme, WinUiButton;

import 'workspace_fixture.dart';

class _RecordsBridge extends Workspace {
  const _RecordsBridge();
  @override
  Future<Fields?> Connections([String? Id]) async => {
    'rows': [
      {
        'started': 123456789,
        'network': 4,
        'connected': true,
        'stalls': 1,
        'events': [
          {'kind': 1, 'value': 795},
        ],
      },
    ],
  };
}

WorkspaceSnapshot _Snapshot({bool Allowed = true, bool Hosting = false}) =>
    WorkspaceSnapshot({
      ...SnapshotValue(),
      'reportAllowed': Allowed,
      'hosting': Hosting,
    });

Widget _Page(WorkspaceController Model) => fluent.FluentTheme(
  data: BuildFluentTheme(Brightness.light),
  child: MaterialApp(
    home: Scaffold(
      body: SingleChildScrollView(child: ConnectionRecords(Model)),
    ),
  ),
);

void main() {
  testWidgets('a controlled computer cannot upload error reports', (
    Tester,
  ) async {
    final Model = WorkspaceController(const _RecordsBridge())
      ..View = _Snapshot(Hosting: true);
    addTearDown(Model.dispose);
    await Tester.pumpWidget(_Page(Model));
    await Tester.pumpAndSettle();
    expect(find.text('预览并上传错误摘要'), findsNothing);
    for (final State in [
      _Snapshot(),
      _Snapshot(Allowed: false),
      _Snapshot(),
      _Snapshot(Hosting: true),
    ]) {
      Model.View = State;
      Model.notifyListeners();
      await Tester.pumpAndSettle();
      expect(
        find.text('预览并上传错误摘要'),
        State.ReportAllowed && !State.Hosting ? findsOneWidget : findsNothing,
      );
    }
  });

  testWidgets('the preview reacts to changes in control and consent', (
    Tester,
  ) async {
    final Model = WorkspaceController(const _RecordsBridge())
      ..View = _Snapshot();
    addTearDown(Model.dispose);
    await Tester.pumpWidget(_Page(Model));
    await Tester.pumpAndSettle();
    await Tester.tap(find.text('预览并上传错误摘要'));
    await Tester.pumpAndSettle();
    expect(find.text('上传错误摘要'), findsOneWidget);
    final Confirm = find.ancestor(
      of: find.text('确认上传'),
      matching: find.byType(WinUiButton),
    );
    for (final State in [
      _Snapshot(Hosting: true),
      _Snapshot(),
      _Snapshot(Allowed: false),
    ]) {
      Model.View = State;
      Model.notifyListeners();
      await Tester.pumpAndSettle();
      final Enabled = State.ReportAllowed && !State.Hosting;
      expect(Tester.widget<WinUiButton>(Confirm).OnPressed != null, Enabled);
      expect(
        find.text('请先结束被控会话并允许错误上报。'),
        Enabled ? findsNothing : findsOneWidget,
      );
    }
  });
}
