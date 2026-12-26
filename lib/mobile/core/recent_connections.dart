import 'dart:convert';

/// 复用移动端 recent 记录。在线探测和选择设备都不代表连接成功。
class RecentConnections {
  String? Peer;
  String? Task;
  final _LastUse = <String, int>{};
  final _Desktops = <String>{};

  static bool _IsDesktop(String? Mode) =>
      const {'桌面', '只看', '副屏'}.contains(Mode);

  void Restore(String? Raw) {
    Peer = null;
    Task = null;
    _LastUse.clear();
    _Desktops.clear();
    if (Raw == null || Raw.isEmpty) return;
    final Object? Value;
    try {
      Value = jsonDecode(Raw);
    } on FormatException {
      return;
    }
    if (Value is! Map) return;
    if (Value['peer'] case final String Id) {
      Peer = Id;
      if (Value['task'] case final String Mode) Task = Mode;
      // 兼容旧版仅保存的最后一次成功会话，不推断其他设备的使用时间。
      if (_IsDesktop(Task)) _Desktops.add(Id);
    }
    if (Value['lastUse'] case final Map Entries) {
      for (final Entry in Entries.entries) {
        final Millis = Entry.value;
        if (Entry.key is String &&
            Millis is int &&
            Millis > 0 &&
            Millis <= 8640000000000000) {
          _LastUse[Entry.key] = Millis;
        }
      }
    }
    if (Value['desktops'] case final List Ids)
      _Desktops.addAll(Ids.whereType<String>());
  }

  bool Retain(Set<String> Known) {
    final Previous = (_LastUse.length, _Desktops.length, Peer);
    _LastUse.removeWhere((Id, _) => !Known.contains(Id));
    _Desktops.retainAll(Known);
    if (!Known.contains(Peer)) {
      Peer = null;
      Task = null;
    }
    return Previous != (_LastUse.length, _Desktops.length, Peer);
  }

  void Connected(String Id, String Mode, DateTime At) {
    Peer = Id;
    Task = Mode;
    _LastUse[Id] = At.millisecondsSinceEpoch;
    if (_IsDesktop(Mode)) _Desktops.add(Id);
  }

  bool HasDesktop(String Id) => _Desktops.contains(Id);
  int LastUse(String Id) => _LastUse[Id] ?? 0;

  String Encode() => jsonEncode({
    if (Peer != null) 'peer': Peer,
    if (Task != null) 'task': Task,
    if (_LastUse.isNotEmpty) 'lastUse': _LastUse,
    if (_Desktops.isNotEmpty) 'desktops': _Desktops.toList(),
  });
}
