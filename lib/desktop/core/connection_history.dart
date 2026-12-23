import 'dart:convert';
import 'dart:io';

import 'workspace.dart';

/// 历史按本机发起的连接分组。投递给诊断服务时再从白名单重新构造摘要。
class ConnectionHistory {
  ConnectionHistory(Fields Data)
    : Rows = (Data['rows'] as List? ?? const [])
          .whereType<Fields>()
          .take(193)
          .toList(),
      StorageError = Data['storageError'] == true;

  final List<Fields> Rows;
  final bool StorageError;
  static int Read(Fields Data, String Key) {
    final Value = Data[Key];
    return Value is int && Value >= 0 ? Value : 0;
  }

  int Sum(String Key) => Rows.fold(0, (N, R) => N + Read(R, Key));
  static List<Fields> Issues(Fields Row) => (Row['events'] as List? ?? const [])
      .whereType<Fields>()
      .where((E) => Read(E, 'kind') > 0 && Read(E, 'kind') <= 10)
      .take(8)
      .toList();
  static String Time(int Seconds) {
    String Two(int V) => V.toString().padLeft(2, '0');
    return '${Two(Seconds ~/ 3600)}:${Two(Seconds ~/ 60 % 60)}:${Two(Seconds % 60)}';
  }

  static String Volume(int Bytes) {
    if (Bytes >= 1000000000) return '${(Bytes / 1e9).toStringAsFixed(2)} GB';
    if (Bytes >= 1000000) return '${(Bytes / 1e6).toStringAsFixed(1)} MB';
    if (Bytes >= 1000) return '${(Bytes / 1000).toStringAsFixed(1)} KB';
    return '$Bytes B';
  }

  static String Route(int Mask) => [
    if (Mask & 1 != 0) '局域网',
    if (Mask & 2 != 0) '公网直连',
    if (Mask & 4 != 0) 'TURN UDP',
    if (Mask & 8 != 0) 'TURN TLS',
    if (Mask & 16 != 0) '异地组网',
    if (Mask == 0) '未建立连接',
  ].join(' / ');

  static String Describe(Fields E) {
    final Value = Read(E, 'value');
    return switch (Read(E, 'kind')) {
      1 => Value > 0 ? '画面已停顿 $Value ms' : '媒体中断',
      2 => '链路恢复中',
      3 => '采样期间丢包 $Value 个',
      4 => '高延迟 $Value ms',
      5 => '媒体或输入异常',
      6 => '网络中断',
      7 => '未获授权',
      8 => '设备不可用',
      10 => '文件传输失败',
      _ => '连接异常',
    };
  }

  /// 仅上传故障会话的数字字段，不上传时间、标识、文件名、原始日志或地址。
  List<Map<String, int>> get Reports {
    final Result = <Map<String, int>>[];
    for (final Row in Rows) {
      final Events = Issues(Row);
      if (Events.isEmpty &&
          Read(Row, 'dropped') == 0 &&
          Row['connected'] != false)
        continue;
      if (Row['live'] == true && Events.isEmpty) continue;
      final Issue = Events.isEmpty ? 9 : Read(Events.first, 'kind');
      Result.add({
        'network': Read(Row, 'network') & 31,
        'duration': ((Read(Row, 'lanMs') + Read(Row, 'otherMs')) ~/ 1000).clamp(
          0,
          4294967295,
        ),
        for (final Key in [
          'stalls',
          'recoveries',
          'lost',
          'dropped',
          'rtt',
          'jitter',
        ])
          Key: Read(Row, Key).clamp(0, 4294967295),
        'issue': Issue,
      });
      if (Result.length == 12) break;
    }
    return Result;
  }

  String get Payload =>
      jsonEncode({'schema': 1, 'version': '0.6.63', 'sessions': Reports});

  static Uri? Endpoint(String Text) {
    final Url = Uri.tryParse(Text.trim());
    if (Url == null ||
        !Url.hasAuthority ||
        Url.host.isEmpty ||
        Url.userInfo.isNotEmpty ||
        Url.hasQuery ||
        Url.hasFragment ||
        Text.length > 1024)
      return null;
    final Local =
        Url.scheme == 'http' && (Url.host == '127.0.0.1' || Url.host == '::1');
    if (Url.scheme != 'https' && !Local) return null;
    return Url.path.isEmpty || Url.path == '/'
        ? Url.replace(path: '/v1/diagnostics')
        : Url;
  }

  Future<void> Upload(
    String Address, {
    required bool Function() Allowed,
  }) async {
    final Target = Endpoint(Address);
    if (!Allowed() || Target == null || Reports.isEmpty)
      throw const FormatException();
    final Client = HttpClient()..connectionTimeout = const Duration(seconds: 6);
    try {
      final Request = await Client.postUrl(
        Target,
      ).timeout(const Duration(seconds: 8));
      if (!Allowed()) {
        Request.abort();
        throw const FormatException();
      }
      final Bytes = utf8.encode(Payload);
      Request.followRedirects = false;
      Request.headers.contentType = ContentType.json;
      Request.contentLength = Bytes.length;
      Request.add(Bytes);
      final Response = await Request.close().timeout(
        const Duration(seconds: 8),
      );
      if (Response.statusCode < 200 || Response.statusCode >= 300) {
        throw const HttpException('report rejected');
      }
    } finally {
      Client.close(force: true);
    }
  }
}
