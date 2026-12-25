import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_client.dart';
import 'package:paperkite_workspace/mobile/terminal/terminal_workspace.dart';

void main() {
  test('TerminalWorkspaceController manages lifecycle, limit 3, reorder, rename, color, duplicate', () {
    final C = TerminalWorkspaceController();
    final T1 = C.AddTab(Title: 'One', Shell: 'PowerShell', Cwd: r'C:\A');
    final T2 = C.AddTab(Title: 'Two', Shell: 'pwsh', Cwd: r'C:\B');
    final T3 = C.AddTab(Title: 'Three', Shell: 'bash', Cwd: '/tmp');
    expect(T1, isNotNull);
    expect(T2, isNotNull);
    expect(T3, isNotNull);
    expect(C.Tabs.length, 3);
    expect(C.CanAddTab, isFalse);
    // 第 4 个必须返回 null（主机 3 会话约束）
    expect(C.AddTab(Title: 'Four'), isNull);

    C.RenameTab(T1!.Id, '主力构建');
    expect(T1.DisplayTitle, '主力构建');
    C.SetTabColor(T1.Id, 0xFF3794FF);
    expect(T1.ColorValue, 0xFF3794FF);

    // 切标签、重排、清除未读响铃
    C.UpdateFromBridge(T2!.Id, Bell: true);
    expect(T2.UnreadBell, isTrue);
    C.SetActiveTab(T2.Id);
    expect(T2.UnreadBell, isFalse);
    C.MoveTabToStart(T3!.Id);
    expect(C.TabsInGroup('g1').first.Id, T3.Id);

    // 关闭其他、复制、关闭最后一个不抛异常
    C.CloseOtherTabs(T1.Id);
    expect(C.Tabs.length, 1);
    final Dup = C.DuplicateTab(T1.Id);
    expect(Dup, isNotNull);
    expect(Dup!.Cwd, r'C:\A');
    C.CloseAllTabs();
    expect(C.Tabs, isEmpty);
    expect(C.ActiveTabId, isNull);
  });

  test('SplitGroup creates 2 panes and merges cleanly on close', () {
    final C = TerminalWorkspaceController();
    final T1 = C.AddTab(Title: 'Left')!;
    expect(C.SplitGroup(Vertical: false), isTrue);
    expect(C.IsSplit, isTrue);
    expect(C.Groups.length, 2);
    C.FocusNextGroup();
    C.CloseGroup('g2');
    expect(C.IsSplit, isFalse);
    expect(C.Tabs.length, 2);
    expect(C.Tabs.any((T) => T.Id == T1.Id), isTrue);
  });

  test('Serialize / Restore round-trip preserves tabs, groups, and bookmark safely', () {
    final C = TerminalWorkspaceController();
    final T1 = C.AddTab(
      Title: 'Build',
      Shell: 'pwsh',
      Cwd: r'H:\RemoteControl',
      Bookmark: TerminalBookmark(1234, 'AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA=', 'pwsh'),
    )!;
    C.RenameTab(T1.Id, 'PaperKite');
    C.UpdateFromBridge(T1.Id, ExitCode: 0, Status: TerminalTabStatus.Exited);

    final Encoded = C.ToJson(IncludeBookmarks: true);
    final Next = TerminalWorkspaceController()..RestoreFromJson(Encoded);
    expect(Next.Tabs.length, 1);
    expect(Next.Tabs.first.DisplayTitle, 'PaperKite');
    expect(Next.Tabs.first.Cwd, r'H:\RemoteControl');
    expect(Next.Tabs.first.Bookmark?.Pid, 1234);
    expect(Next.Tabs.first.ExitCode, 0);
  });

  test('Tab semantics label includes title, active, status, bell, and progress', () {
    final Tab = TerminalTabState(
      Id: 't1',
      Title: 'Server',
      Status: TerminalTabStatus.Connected,
      UnreadBell: true,
      ProgressState: 1,
      ProgressValue: 42,
      ReadOnly: true,
    );
    final Label = Tab.SemanticsLabel(true);
    expect(Label, contains('Server'));
    expect(Label, contains('活动'));
    expect(Label, contains('运行中'));
    expect(Label, contains('只读旁观'));
    expect(Label, contains('有未读响铃'));
    expect(Label, contains('42%'));
  });
}
