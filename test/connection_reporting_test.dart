import 'dart:convert';
import 'dart:io';

import 'package:flutter_test/flutter_test.dart';
import 'package:paperkite_workspace/desktop/core/connection_history.dart';

void main() {
  final Sample = ConnectionHistory({
    'rows': [
      {
        'started': 123456789,
        'network': 4,
        'connected': true,
        'otherMs': 98234,
        'stalls': 1,
        'lost': 3,
        'events': [
          {'kind': 1, 'value': 795},
        ],
        'name': 'private-data',
      },
    ],
  });

  test('diagnostic consent, exact wire payload and redirects', () async {
    final Server = await HttpServer.bind(InternetAddress.loopbackIPv4, 0);
    final Address = 'http://127.0.0.1:${Server.port}';
    addTearDown(() => Server.close(force: true));
    final Requests = <String>[];
    Server.listen((Request) async {
      Requests.add(Request.uri.path);
      expect(Request.method, 'POST');
      expect(Request.headers.contentType?.mimeType, 'application/json');
      final Body = await utf8.decoder.bind(Request).join();
      expect(Body, Sample.Payload);
      expect(Body, isNot(contains('private-data')));
      expect(Body, isNot(contains('123456789')));
      if (Request.uri.path == '/redirect') {
        Request.response.statusCode = 307;
        Request.response.headers.set('location', '$Address/unwanted');
      } else {
        Request.response.statusCode = 204;
      }
      await Request.response.close();
    });
    await expectLater(
      Sample.Upload(Address, Allowed: () => false),
      throwsFormatException,
    );
    expect(Requests, isEmpty);
    await Sample.Upload(Address, Allowed: () => true);
    await expectLater(
      Sample.Upload('$Address/redirect', Allowed: () => true),
      throwsA(isA<HttpException>()),
    );
    expect(Requests, ['/v1/diagnostics', '/redirect']);
  });

  const Port = int.fromEnvironment('PAPERKITE_TEST_COLLECTOR');
  if (Port > 0 && Port <= 65535) {
    test('send a synthetic record to the bundled loopback collector', () async {
      await Sample.Upload('http://127.0.0.1:$Port', Allowed: () => true);
    });
  }
}
