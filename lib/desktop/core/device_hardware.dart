import 'dart:convert';

/// 仅保存已配对设备在当前工作区主动查阅过的硬件信息。旧端可能只提供部分字段。
class DeviceHardware {
  DeviceHardware._(this.Rows) : Updated = DateTime.now();

  final Map<String, String> Rows;
  final DateTime Updated;

  static const _Names = {
    'os': '系统版本',
    'cpu': '处理器',
    'ram': '总内存',
    'gpu': '显卡',
    'board': '主板',
    'nic': '网卡',
    'display': '显示器',
    'uptime': '运行时间',
  };

  static DeviceHardware? Parse(String? Payload) {
    if (Payload == null || Payload.isEmpty || Payload.length > 16384)
      return null;
    final Object? Data;
    try {
      Data = jsonDecode(Payload);
    } on FormatException {
      return null;
    }
    if (Data is! Map<String, dynamic>) return null;
    final Values = <String, String>{};
    for (final Entry in _Names.entries) {
      final Value = Data[Entry.key];
      if (Value is! String || Value.length > 1024) continue;
      final Text = Value.replaceAll(
        RegExp(r'[\x00-\x1f\x7f\u202a-\u202e\u2066-\u2069]+'),
        ' ',
      ).trim();
      if (Text.isNotEmpty) Values[Entry.value] = Text;
    }
    return Values.isEmpty ? null : DeviceHardware._(Map.unmodifiable(Values));
  }
}
