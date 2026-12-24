import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:nod_gadget/link.dart';

/// Plays the gadget's side of the conversation.
class FakeGadget {
  FakeGadget({bool Function(String)? allow}) {
    link = Link(
      (packet) async => onPacket(packet),
      maxFrame: 64,
      mayConnect: (address) async => [if (allow?.call(address) ?? true) InternetAddress.loopbackIPv4],
    );
  }
  late final Link link;
  final requests = <Map<String, dynamic>>[];
  final received = <int, BytesBuilder>{};
  final closed = <int>{};
  final firmware = BytesBuilder();
  final _json = BytesBuilder();
  int credited = 0, mostOutstanding = 0;
  bool grantCredit = true;

  void send(int type, int stream, List<int> payload) => link.receive(Uint8List.fromList([type, stream, ...payload]));
  void credit(int stream, int n) =>
      send(4, stream, (ByteData(4)..setUint32(0, n, Endian.little)).buffer.asUint8List());
  void json(Object value) {
    final bytes = utf8.encode(jsonEncode(value));
    for (var at = 0; at < bytes.length; at += 50) {
      final end = min(at + 50, bytes.length);
      send(5, end < bytes.length ? 1 : 0, bytes.sublist(at, end));
    }
  }

  void onPacket(Uint8List packet) {
    expect(packet.length, lessThanOrEqualTo(64));
    final payload = packet.sublist(2);
    switch (packet[0]) {
      case 5:
        _json.add(payload);
        if (packet[1] != 0) return;
        final request = jsonDecode(utf8.decode(_json.takeBytes())) as Map<String, dynamic>;
        requests.add(request);
        if (request['do'] == 'update') credit(0xFF, 500); // before the answer, as the real one may
        json({
          'id': request['id'],
          if (request['do'] == 'bad') 'error': 'No.' else 'state': {'note': 'x' * 200},
        });
      case 2:
        (received[packet[1]] ??= BytesBuilder()).add(payload);
        credited += payload.length;
        mostOutstanding = max(mostOutstanding, credited);
        if (grantCredit) {
          credited -= payload.length;
          credit(packet[1], payload.length);
        }
      case 3:
        closed.add(packet[1]);
      case 6:
        firmware.add(payload);
        scheduleMicrotask(() => credit(0xFF, payload.length));
    }
  }
}

Future<void> until(bool Function() ready) async {
  for (var i = 0; i < 500 && !ready(); i++) {
    await Future<void>.delayed(const Duration(milliseconds: 10));
  }
  expect(ready(), isTrue);
}

void main() {
  test('requests split over packets get their own answers', () async {
    final gadget = FakeGadget();
    final answers = await Future.wait([gadget.link.call('state', {'long': 'y' * 300}), gadget.link.call('state')]);
    expect(answers.map((a) => a['id']), [1, 2]);
    expect(gadget.requests.first['long'], 'y' * 300);
    expect(() => gadget.link.call('bad'), throwsA(isA<GadgetError>()));
  });

  test('internet: bytes arrive whole both ways, and the window is respected', () async {
    final server = await ServerSocket.bind(InternetAddress.loopbackIPv4, 0);
    final body = Uint8List.fromList(List.generate(100000, (i) => i * 7 & 0xFF));
    final asked = BytesBuilder();
    server.listen((socket) {
      socket.listen((bytes) {
        asked.add(bytes);
        if (asked.length == 5) {
          socket.add(body);
          socket.close();
        }
      });
    });
    final gadget = FakeGadget()..grantCredit = false;
    gadget.send(1, 9, utf8.encode('127.0.0.1:${server.port}'));
    gadget.send(2, 9, utf8.encode('hello')); // before the phone is connected
    await until(() => (gadget.received[9]?.length ?? 0) == 16 * 1024);
    await Future<void>.delayed(const Duration(milliseconds: 100));
    expect(gadget.received[9]!.length, 16 * 1024); // not a byte more without room
    gadget.grantCredit = true;
    gadget.credit(9, 16 * 1024);
    await until(() => gadget.closed.contains(9));
    expect(utf8.decode(asked.toBytes()), 'hello');
    expect(sha256.convert(gadget.received[9]!.toBytes()), sha256.convert(body));
    await server.close();
  });

  test('internet: only the Nod server, and failures close the connection', () async {
    final gadget = FakeGadget(allow: (address) => address == '127.0.0.1:1');
    gadget.send(1, 1, utf8.encode('10.0.0.1:22'));
    gadget.send(1, 2, utf8.encode('127.0.0.1:1')); // allowed, nothing listens there
    gadget.send(1, 3, utf8.encode('nonsense'));
    await until(() => gadget.closed.length == 3);
  });

  test('firmware arrives whole, and a refusal is reported', () async {
    final image = Uint8List.fromList(List.generate(20000, (i) => i * 31 & 0xFF));
    for (final ok in [true, false]) {
      final gadget = FakeGadget();
      double progress = 0;
      final result = gadget.link.update(image, (p) => progress = p);
      final outcome = ok ? expectLater(result, completes) : expectLater(result, throwsA(isA<GadgetError>()));
      await until(() => gadget.firmware.length == image.length);
      expect(progress, 1);
      expect(gadget.requests.single['sha256'], '${sha256.convert(gadget.firmware.toBytes())}');
      gadget.json({
        'update': {'ok': ok, if (!ok) 'error': 'The file is damaged.'},
      });
      await outcome;
    }
  });

  test('losing the connection ends everything that was waiting', () async {
    final link = Link((_) async {}, maxFrame: 64, mayConnect: (_) async => []);
    final waiting = expectLater(link.call('state'), throwsA(isA<GadgetError>()));
    await Future<void>.delayed(const Duration(milliseconds: 20));
    link.close();
    await waiting;
  });
}
