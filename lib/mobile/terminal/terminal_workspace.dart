import 'dart:convert';
import 'package:flutter/foundation.dart';

import 'terminal_client.dart';
import 'terminal_projects.dart';

/// 终端标签连接状态。
enum TerminalTabStatus { Connecting, Connected, Disconnected, Exited }

/// 单个终端标签的完整状态（与 Widget 解耦，可单测与序列化）。
class TerminalTabState {
  TerminalTabState({
    required this.Id,
    required this.Title,
    this.CustomTitle,
    this.Shell = '终端',
    this.Cwd = '',
    this.Status = TerminalTabStatus.Connecting,
    this.ExitCode,
    this.UnreadBell = false,
    this.ProgressState = 0,
    this.ProgressValue = 0,
    this.ColorValue,
    this.IconName,
    this.GroupId = 'g1',
    this.ReadOnly = false,
    this.TakeoverWriter = false,
    this.Bookmark,
    this.Project,
    this.CreatedAtMs,
  });

  final String Id;
  String Title;
  String? CustomTitle;
  String Shell;
  String Cwd;
  TerminalTabStatus Status;
  int? ExitCode;
  bool UnreadBell;
  int ProgressState; // 0=hidden, 1=normal, 2=error, 3=indeterminate, 4=paused
  int ProgressValue; // 0..100
  int? ColorValue;
  String? IconName;
  String GroupId;
  bool ReadOnly;
  bool TakeoverWriter;
  TerminalBookmark? Bookmark;
  TerminalProject? Project;
  final int? CreatedAtMs;

  String get DisplayTitle =>
      (CustomTitle != null && CustomTitle!.trim().isNotEmpty)
          ? CustomTitle!.trim()
          : (Title.trim().isNotEmpty ? Title.trim() : Shell);

  String get TooltipText =>
      Cwd.isNotEmpty ? '$Shell · $Cwd' : Shell;

  String SemanticsLabel(bool IsActive) {
    final StateText = switch (Status) {
      TerminalTabStatus.Connecting => '连接中',
      TerminalTabStatus.Connected => '运行中',
      TerminalTabStatus.Disconnected => '已断开',
      TerminalTabStatus.Exited =>
        ExitCode == 0 ? '已成功退出' : '已退出，退出码 ${ExitCode ?? -1}',
    };
    final Parts = [
      DisplayTitle,
      if (IsActive) '活动',
      StateText,
      if (ReadOnly) '只读旁观',
      if (UnreadBell) '有未读响铃',
      if (ProgressState == 1 || ProgressState == 4) '进度 $ProgressValue%',
    ];
    return Parts.join('，');
  }

  /// 持久化序列化（严禁把 token 写入普通日志；bookmark 仅存入安全存储）。
  Map<String, dynamic> ToJson({bool IncludeBookmark = false}) => {
    'id': Id,
    'title': Title,
    if (CustomTitle != null) 'customTitle': CustomTitle,
    'shell': Shell,
    'cwd': Cwd,
    'status': Status == TerminalTabStatus.Connected
        ? TerminalTabStatus.Disconnected.name
        : Status.name,
    if (ExitCode != null) 'exitCode': ExitCode,
    if (ColorValue != null) 'colorValue': ColorValue,
    if (IconName != null) 'iconName': IconName,
    'groupId': GroupId,
    'readOnly': ReadOnly,
    if (Project != null) 'project': Project!.ToJson(),
    if (IncludeBookmark && Bookmark != null) 'bookmark': Bookmark!.ToJson(),
  };

  static TerminalTabState? FromJson(Map<String, dynamic> Raw) {
    final Id = Raw['id'];
    if (Id is! String || Id.isEmpty) return null;
    TerminalBookmark? Bm;
    if (Raw['bookmark'] is Map) {
      try {
        Bm = TerminalBookmark.FromJson(
          (Raw['bookmark'] as Map).cast<String, dynamic>(),
        );
      } catch (_) {}
    }
    TerminalProject? Proj;
    if (Raw['project'] is Map) {
      try {
        Proj = TerminalProject.FromJson(
          (Raw['project'] as Map).cast<String, dynamic>(),
        );
      } catch (_) {}
    }
    final StatusName = Raw['status'] as String? ?? 'disconnected';
    final ParsedStatus = TerminalTabStatus.values.firstWhere(
      (S) => S.name == StatusName,
      orElse: () => TerminalTabStatus.Disconnected,
    );
    return TerminalTabState(
      Id: Id,
      Title: Raw['title'] as String? ?? '终端',
      CustomTitle: Raw['customTitle'] as String?,
      Shell: Raw['shell'] as String? ?? '终端',
      Cwd: Raw['cwd'] as String? ?? '',
      Status: ParsedStatus,
      ExitCode: Raw['exitCode'] as int?,
      ColorValue: Raw['colorValue'] as int?,
      IconName: Raw['iconName'] as String?,
      GroupId: Raw['groupId'] as String? ?? 'g1',
      ReadOnly: Raw['readOnly'] as bool? ?? false,
      Bookmark: Bm,
      Project: Proj,
    );
  }
}

/// 终端分组（支持平板宽屏 2 pane split）。
class TerminalGroupState {
  TerminalGroupState({required this.Id, List<String>? TabIds, this.ActiveTabId})
    : TabIds = TabIds ?? [];

  final String Id;
  final List<String> TabIds;
  String? ActiveTabId;

  Map<String, dynamic> ToJson() => {
    'id': Id,
    'tabIds': TabIds,
    'activeTabId': ActiveTabId,
  };
}

/// 纯 Dart VS Code 式终端工作台控制器（上限 3 个主机终端会话）。
class TerminalWorkspaceController extends ChangeNotifier {
  static const int MaxHostSessions = 3;
  static const int SchemaVersion = 2;

  final List<TerminalTabState> _Tabs = [];
  final List<TerminalGroupState> _Groups = [TerminalGroupState(Id: 'g1')];
  String _ActiveGroupId = 'g1';
  bool _SplitVertical = false; // false=左右并排，true=上下分屏
  bool _Maximized = false;
  int _Seq = 0;

  List<TerminalTabState> get Tabs => List.unmodifiable(_Tabs);
  List<TerminalGroupState> get Groups => List.unmodifiable(_Groups);
  String get ActiveGroupId => _ActiveGroupId;
  bool get SplitVertical => _SplitVertical;
  bool get IsSplit => _Groups.length > 1;
  bool get Maximized => _Maximized;

  TerminalGroupState get ActiveGroup =>
      _Groups.firstWhere((G) => G.Id == _ActiveGroupId, orElse: () => _Groups.first);

  String? get ActiveTabId => ActiveGroup.ActiveTabId;

  TerminalTabState? get ActiveTab =>
      ActiveTabId == null ? null : TabById(ActiveTabId!);

  TerminalTabState? TabById(String Id) {
    for (final T in _Tabs) {
      if (T.Id == Id) return T;
    }
    return null;
  }

  List<TerminalTabState> TabsInGroup(String GroupId) {
    final Group = _Groups.firstWhere(
      (G) => G.Id == GroupId,
      orElse: () => _Groups.first,
    );
    return [
      for (final Id in Group.TabIds)
        if (TabById(Id) != null) TabById(Id)!,
    ];
  }

  bool get CanAddTab => _Tabs.length < MaxHostSessions;

  /// 新增终端标签；超过主机 3 会话上限时返回 null（调用方必须向用户明确提示）。
  TerminalTabState? AddTab({
    String? Title,
    String? CustomTitle,
    String? Shell,
    String? Cwd,
    TerminalBookmark? Bookmark,
    TerminalProject? Project,
    bool ReadOnly = false,
    bool TakeoverWriter = false,
    String? GroupId,
    int? ColorValue,
    String? IconName,
  }) {
    if (_Tabs.length >= MaxHostSessions) {
      return null;
    }
    final Num = ++_Seq;
    final Id = 'tab-$Num';
    final TargetGroup = GroupId != null && _Groups.any((G) => G.Id == GroupId)
        ? _Groups.firstWhere((G) => G.Id == GroupId)
        : ActiveGroup;
    final BaseTitle =
        Title ??
        Project?.Name ??
        (Bookmark != null ? '${Bookmark.Shell} #${Bookmark.Pid}' : '终端 $Num');
    final Tab = TerminalTabState(
      Id: Id,
      Title: ReadOnly ? '$BaseTitle · 旁观' : BaseTitle,
      CustomTitle: CustomTitle,
      Shell: Shell ?? Bookmark?.Shell ?? '终端',
      Cwd: Cwd ?? Project?.Directory ?? '',
      Status: TerminalTabStatus.Connecting,
      ColorValue: ColorValue,
      IconName: IconName,
      GroupId: TargetGroup.Id,
      ReadOnly: ReadOnly,
      TakeoverWriter: TakeoverWriter,
      Bookmark: Bookmark,
      Project: Project,
      CreatedAtMs: DateTime.now().millisecondsSinceEpoch,
    );
    _Tabs.add(Tab);
    TargetGroup.TabIds.add(Id);
    TargetGroup.ActiveTabId = Id;
    _ActiveGroupId = TargetGroup.Id;
    notifyListeners();
    return Tab;
  }

  void SetActiveTab(String Id) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    final Group = _Groups.firstWhere(
      (G) => G.Id == Tab.GroupId,
      orElse: () => _Groups.first,
    );
    Group.ActiveTabId = Id;
    _ActiveGroupId = Group.Id;
    if (Tab.UnreadBell) Tab.UnreadBell = false;
    notifyListeners();
  }

  void NextTab() {
    final Group = ActiveGroup;
    if (Group.TabIds.length <= 1) return;
    final Idx = Group.TabIds.indexOf(Group.ActiveTabId ?? '');
    SetActiveTab(Group.TabIds[(Idx + 1) % Group.TabIds.length]);
  }

  void PreviousTab() {
    final Group = ActiveGroup;
    if (Group.TabIds.length <= 1) return;
    final Idx = Group.TabIds.indexOf(Group.ActiveTabId ?? '');
    SetActiveTab(
      Group.TabIds[(Idx - 1 + Group.TabIds.length) % Group.TabIds.length],
    );
  }

  void CloseTab(String Id) {
    final Idx = _Tabs.indexWhere((T) => T.Id == Id);
    if (Idx < 0) return;
    final Tab = _Tabs.removeAt(Idx);
    final Group = _Groups.firstWhere(
      (G) => G.Id == Tab.GroupId,
      orElse: () => _Groups.first,
    );
    final Pos = Group.TabIds.indexOf(Id);
    if (Pos >= 0) Group.TabIds.removeAt(Pos);
    if (Group.ActiveTabId == Id) {
      Group.ActiveTabId = Group.TabIds.isEmpty
          ? null
          : Group.TabIds[(Pos >= Group.TabIds.length ? Group.TabIds.length - 1 : Pos)];
    }
    if (Group.TabIds.isEmpty && _Groups.length > 1) {
      _Groups.remove(Group);
      _ActiveGroupId = _Groups.first.Id;
    }
    notifyListeners();
  }

  void CloseOtherTabs(String KeepId) {
    if (TabById(KeepId) == null) return;
    final ToClose = [
      for (final T in _Tabs)
        if (T.Id != KeepId) T.Id,
    ];
    for (final Id in ToClose) {
      CloseTab(Id);
    }
  }

  void CloseAllTabs() {
    _Tabs.clear();
    _Groups
      ..clear()
      ..add(TerminalGroupState(Id: 'g1'));
    _ActiveGroupId = 'g1';
    notifyListeners();
  }

  void ReorderTab(String GroupId, int OldIndex, int NewIndex) {
    final Group = _Groups.firstWhere(
      (G) => G.Id == GroupId,
      orElse: () => ActiveGroup,
    );
    if (OldIndex < 0 ||
        OldIndex >= Group.TabIds.length ||
        NewIndex < 0 ||
        NewIndex >= Group.TabIds.length ||
        OldIndex == NewIndex) {
      return;
    }
    final Moved = Group.TabIds.removeAt(OldIndex);
    Group.TabIds.insert(NewIndex, Moved);
    notifyListeners();
  }

  void MoveTab(String Id, int Delta) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    final Group = _Groups.firstWhere((G) => G.Id == Tab.GroupId);
    final OldIdx = Group.TabIds.indexOf(Id);
    final NewIdx = (OldIdx + Delta).clamp(0, Group.TabIds.length - 1);
    ReorderTab(Group.Id, OldIdx, NewIdx);
  }

  void MoveTabToStart(String Id) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    final Group = _Groups.firstWhere((G) => G.Id == Tab.GroupId);
    ReorderTab(Group.Id, Group.TabIds.indexOf(Id), 0);
  }

  void MoveTabToEnd(String Id) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    final Group = _Groups.firstWhere((G) => G.Id == Tab.GroupId);
    ReorderTab(Group.Id, Group.TabIds.indexOf(Id), Group.TabIds.length - 1);
  }

  void RenameTab(String Id, String? CustomTitle) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    final Trimmed = CustomTitle?.trim();
    Tab.CustomTitle = (Trimmed == null || Trimmed.isEmpty) ? null : Trimmed;
    notifyListeners();
  }

  void SetTabColor(String Id, int? ColorValue) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    Tab.ColorValue = ColorValue;
    notifyListeners();
  }

  void SetTabIcon(String Id, String? IconName) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    Tab.IconName = IconName;
    notifyListeners();
  }

  TerminalTabState? DuplicateTab(String Id) {
    final Src = TabById(Id);
    if (Src == null) return null;
    return AddTab(
      Title: Src.Title,
      Shell: Src.Shell,
      Cwd: Src.Cwd,
      Project: Src.Project,
      ColorValue: Src.ColorValue,
      IconName: Src.IconName,
      GroupId: Src.GroupId,
    );
  }

  /// 分屏新建第二组（最多 2 个 pane）。返回是否成功新建。
  bool SplitGroup({bool Vertical = false, TerminalProject? Project}) {
    if (_Groups.length >= 2) {
      _SplitVertical = Vertical;
      notifyListeners();
      return false;
    }
    final NewGroup = TerminalGroupState(Id: 'g2');
    _Groups.add(NewGroup);
    _SplitVertical = Vertical;
    if (CanAddTab) {
      AddTab(GroupId: NewGroup.Id, Project: Project);
    } else if (_Tabs.length >= 2) {
      // 已满 3 个标签时，将最后一个标签移入新分屏以便立刻可用。
      final Last = _Tabs.last;
      final OldGroup = _Groups.firstWhere((G) => G.Id == Last.GroupId);
      OldGroup.TabIds.remove(Last.Id);
      if (OldGroup.ActiveTabId == Last.Id) {
        OldGroup.ActiveTabId =
            OldGroup.TabIds.isEmpty ? null : OldGroup.TabIds.last;
      }
      Last.GroupId = NewGroup.Id;
      NewGroup.TabIds.add(Last.Id);
      NewGroup.ActiveTabId = Last.Id;
      _ActiveGroupId = NewGroup.Id;
      notifyListeners();
    } else {
      _Groups.remove(NewGroup);
      return false;
    }
    return true;
  }

  void CloseGroup(String GroupId) {
    if (_Groups.length <= 1) return;
    final GroupIdx = _Groups.indexWhere((G) => G.Id == GroupId);
    if (GroupIdx < 0) return;
    final Closing = _Groups.removeAt(GroupIdx);
    final Target = _Groups.first;
    for (final Id in Closing.TabIds) {
      final Tab = TabById(Id);
      if (Tab != null) {
        Tab.GroupId = Target.Id;
        Target.TabIds.add(Id);
      }
    }
    Target.ActiveTabId ??=
        Target.TabIds.isEmpty ? null : Target.TabIds.last;
    _ActiveGroupId = Target.Id;
    notifyListeners();
  }

  void FocusNextGroup() {
    if (_Groups.length <= 1) return;
    final Idx = _Groups.indexWhere((G) => G.Id == _ActiveGroupId);
    _ActiveGroupId = _Groups[(Idx + 1) % _Groups.length].Id;
    notifyListeners();
  }

  void ToggleMaximized() {
    _Maximized = !_Maximized;
    notifyListeners();
  }

  void UpdateFromBridge(
    String Id, {
    String? Title,
    String? Shell,
    String? Cwd,
    TerminalTabStatus? Status,
    int? ExitCode,
    bool? Bell,
    int? ProgressState,
    int? ProgressValue,
    TerminalBookmark? Bookmark,
  }) {
    final Tab = TabById(Id);
    if (Tab == null) return;
    var Changed = false;
    if (Title != null && Title.trim().isNotEmpty && Title != Tab.Title) {
      Tab.Title = Title.trim().length > 80
          ? Title.trim().substring(0, 80)
          : Title.trim();
      Changed = true;
    }
    if (Shell != null && Shell.isNotEmpty && Shell != Tab.Shell) {
      Tab.Shell = Shell;
      Changed = true;
    }
    if (Cwd != null && Cwd.isNotEmpty && Cwd != Tab.Cwd) {
      Tab.Cwd = Cwd;
      Changed = true;
    }
    if (Status != null && Status != Tab.Status) {
      Tab.Status = Status;
      Changed = true;
    }
    if (ExitCode != null && ExitCode != Tab.ExitCode) {
      Tab.ExitCode = ExitCode;
      Changed = true;
    }
    if (Bell == true && ActiveTabId != Id && !Tab.UnreadBell) {
      Tab.UnreadBell = true;
      Changed = true;
    }
    if (ProgressState != null && ProgressState != Tab.ProgressState) {
      Tab.ProgressState = ProgressState;
      Changed = true;
    }
    if (ProgressValue != null && ProgressValue != Tab.ProgressValue) {
      Tab.ProgressValue = ProgressValue.clamp(0, 100);
      Changed = true;
    }
    if (Bookmark != null) {
      Tab.Bookmark = Bookmark;
      Tab.Shell = Bookmark.Shell;
      Changed = true;
    }
    if (Changed) notifyListeners();
  }

  Map<String, dynamic> ToJson({bool IncludeBookmarks = false}) => {
    'schemaVersion': SchemaVersion,
    'seq': _Seq,
    'activeGroupId': _ActiveGroupId,
    'splitVertical': _SplitVertical,
    'groups': _Groups.map((G) => G.ToJson()).toList(),
    'tabs': _Tabs.map((T) => T.ToJson(IncludeBookmark: IncludeBookmarks)).toList(),
  };

  String Encode({bool IncludeBookmarks = false}) =>
      jsonEncode(ToJson(IncludeBookmarks: IncludeBookmarks));

  void RestoreFromJson(Map<String, dynamic> Raw) {
    _Tabs.clear();
    _Groups.clear();
    _Seq = (Raw['seq'] as int?) ?? 0;
    _SplitVertical = Raw['splitVertical'] as bool? ?? false;

    final TabRows = Raw['tabs'] is List ? Raw['tabs'] as List : const [];
    for (final Entry in TabRows) {
      if (_Tabs.length >= MaxHostSessions) break;
      if (Entry is Map) {
        final Tab = TerminalTabState.FromJson(Entry.cast<String, dynamic>());
        if (Tab != null) _Tabs.add(Tab);
      }
    }

    final GroupRows = Raw['groups'] is List ? Raw['groups'] as List : const [];
    for (final Entry in GroupRows) {
      if (Entry is! Map) continue;
      final G = Entry.cast<String, dynamic>();
      final Gid = G['id'] as String?;
      if (Gid == null || Gid.isEmpty) continue;
      final Ids = (G['tabIds'] is List ? G['tabIds'] as List : const [])
          .whereType<String>()
          .where((Id) => TabById(Id) != null)
          .toList();
      final Active = G['activeTabId'] as String?;
      _Groups.add(
        TerminalGroupState(
          Id: Gid,
          TabIds: Ids,
          ActiveTabId: Ids.contains(Active)
              ? Active
              : (Ids.isEmpty ? null : Ids.first),
        ),
      );
    }
    if (_Groups.isEmpty) _Groups.add(TerminalGroupState(Id: 'g1'));
    final TargetGroup = Raw['activeGroupId'] as String?;
    _ActiveGroupId = _Groups.any((G) => G.Id == TargetGroup)
        ? TargetGroup!
        : _Groups.first.Id;
    notifyListeners();
  }
}
