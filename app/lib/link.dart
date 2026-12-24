import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:math';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';

/// What the gadget answered when it could not do something.
class GadgetError implements Exception {
  GadgetError(this.message);
  final String message;
  @override
  String toString() => message;
}

const _open = 1, _data = 2, _close = 3, _credit = 4, _json = 5, _update = 6;
const _updateStream = 0xFF;
const _window = 16 * 1024;

/// The conversation with a gadget over a Bluetooth connection. One frame per
/// packet: type, stream, payload. The gadget's copy is firmware/main/ble.c.
///
/// The gadget opens internet connections through [_open] frames. It speaks TLS
/// with Nod itself, so everything carried here is encrypted end to end.
class Link {
  Link(this._send, {required this.maxFrame, required this.mayConnect, this.onTraffic});

  final Future<void> Function(Uint8List packet) _send;
  final int maxFrame;

  /// Whether the gadget may connect to this "host:port". Only its own Nod
  /// server is allowed, never the rest of the phone's network.
  final Future<List<InternetAddress>> Function(String address) mayConnect;
  final void Function(int bytes)? onTraffic;

  Future<void> _queue = Future.value();
  final _replies = <int, Completer<Map<String, dynamic>>>{};
  final _streams = <int, _Stream>{};
  final _incoming = BytesBuilder(copy: false);
  int _lastId = 0;
  bool _closed = false;

  int _updateCredit = 0;
  Completer<void>? _updateMore;
  Completer<void>? _updateDone;

  int get _payload => maxFrame - 2;

  Future<void> _frame(int type, int stream, [List<int> payload = const []]) {
    if (_closed) return Future.error(GadgetError('The gadget is out of reach.'));
    final packet = Uint8List(payload.length + 2)
      ..[0] = type
      ..[1] = stream
      ..setAll(2, payload);
    final sent = _queue.then((_) => _send(packet));
    _queue = sent.catchError((Object _) {}); // a failed packet must not block the rest
    return sent;
  }

  /// Ask the gadget to do something and wait for its answer.
  Future<Map<String, dynamic>> call(String what, [Map<String, Object?> args = const {}]) async {
    final id = ++_lastId;
    final reply = _replies[id] = Completer();
    try {
      final bytes = utf8.encode(jsonEncode({'id': id, 'do': what, ...args}));
      // All pieces are queued at once, so another request cannot get in between.
      await Future.wait([
        for (var at = 0; at < bytes.length; at += _payload)
          _frame(
            _json,
            at + _payload < bytes.length ? 1 : 0,
            bytes.sublist(at, min(at + _payload, bytes.length)),
          ),
      ]);
      final answer = await reply.future.timeout(
        const Duration(seconds: 10),
        onTimeout: () => throw GadgetError('The gadget did not answer.'),
      );
      if (answer['error'] case final String error) throw GadgetError(error);
      return answer;
    } finally {
      _replies.remove(id);
    }
  }

  /// Hand over every packet the gadget sends.
  void receive(Uint8List packet) {
    if (_closed || packet.length < 2) return;
    final stream = packet[1];
    final payload = Uint8List.sublistView(packet, 2);
    switch (packet[0]) {
      case _json:
        _incoming.add(Uint8List.fromList(payload));
        if (stream == 0) _message(_incoming.takeBytes());
      case _open:
        unawaited(_connect(stream, utf8.decode(payload, allowMalformed: true)));
      case _data:
        onTraffic?.call(payload.length);
        _streams[stream]?.fromGadget(Uint8List.fromList(payload));
      case _close:
        _streams.remove(stream)?.finish();
      case _credit when payload.length == 4:
        final bytes = ByteData.sublistView(payload).getUint32(0, Endian.little);
        if (stream == _updateStream) {
          _updateCredit += bytes;
          _updateMore?.complete();
          _updateMore = null;
        } else {
          _streams[stream]?.addCredit(bytes);
        }
    }
  }

  void _message(List<int> bytes) {
    final Object? json;
    try {
      json = jsonDecode(utf8.decode(bytes, allowMalformed: true));
    } on FormatException {
      return;
    }
    if (json is! Map<String, dynamic>) return;
    if (json['update'] case final Map<String, dynamic> result) {
      final done = _updateDone;
      if (done != null && !done.isCompleted) {
        result['ok'] == true
            ? done.complete()
            : done.completeError(GadgetError('${result['error'] ?? 'The update failed.'}'));
      }
      return;
    }
    final reply = _replies[json['id']];
    if (reply != null && !reply.isCompleted) reply.complete(json);
  }

  // ---------------- Internet for the gadget ----------------

  Future<void> _connect(int id, String address) async {
    final stream = _streams[id] = _Stream(
      send: (bytes) {
        onTraffic?.call(bytes.length);
        return _frame(_data, id, bytes);
      },
      onDone: () {
        if (_streams.remove(id) != null) _frame(_close, id).ignore();
      },
      chunk: _payload,
    );
    try {
      final port = int.parse(address.substring(address.lastIndexOf(':') + 1));
      final targets = await mayConnect(address);
      if (targets.isEmpty) throw GadgetError('Not the Nod server.');
      // To the addresses that were checked, not to whatever the name means next.
      Socket? socket;
      for (final target in targets) {
        try {
          socket = await Socket.connect(target, port, timeout: const Duration(seconds: 8));
          break;
        } on IOException {
          if (target == targets.last) rethrow;
        }
      }
      stream.attach(socket!);
    } on Object {
      stream.fail();
    }
  }

  // ---------------- Firmware ----------------

  /// Install [image]. The gadget checks it and restarts by itself.
  Future<void> update(Uint8List image, void Function(double progress) onProgress) async {
    if (_updateDone != null) throw GadgetError('An update is already running.');
    _updateCredit = 0;
    final done = _updateDone = Completer<void>();
    done.future.ignore(); // it may fail while a packet is still on its way
    try {
      await call('update', {'size': image.length, 'sha256': '${sha256.convert(image)}'});
      for (var at = 0; at < image.length && !done.isCompleted;) {
        if (_updateCredit == 0) {
          final more = _updateMore = Completer<void>();
          await Future.any([more.future, done.future]).timeout(
            const Duration(seconds: 30),
            onTimeout: () => throw GadgetError('The gadget stopped answering.'),
          );
          continue;
        }
        final n = [_payload, _updateCredit, image.length - at].reduce(min);
        await _frame(_update, 0, Uint8List.sublistView(image, at, at + n));
        _updateCredit -= n;
        at += n;
        onProgress(at / image.length);
      }
      await done.future.timeout(
        const Duration(seconds: 60),
        onTimeout: () => throw GadgetError('The gadget stopped answering.'),
      );
    } finally {
      _updateDone = null;
      _updateMore = null;
    }
  }

  void close() {
    if (_closed) return;
    _closed = true;
    final gone = GadgetError('The gadget is out of reach.');
    for (final reply in _replies.values.toList()) {
      if (!reply.isCompleted) reply.completeError(gone);
    }
    final done = _updateDone;
    if (done != null && !done.isCompleted) done.completeError(gone);
    for (final stream in _streams.values.toList()) {
      stream.abort();
    }
    _streams.clear();
  }
}

/// One connection the gadget made to its server.
class _Stream {
  _Stream({required this.send, required this.onDone, required this.chunk});

  final Future<void> Function(Uint8List bytes) send;
  final void Function() onDone;
  final int chunk;

  Socket? _socket;
  StreamSubscription<Uint8List>? _reading;
  final _early = BytesBuilder(); // sent by the gadget before we were connected
  Uint8List _pending = Uint8List(0);
  int _credit = _window;
  bool _serverDone = false, _finished = false, _over = false;

  void attach(Socket socket) {
    if (_over) return socket.destroy();
    _socket = socket..setOption(SocketOption.tcpNoDelay, true);
    socket.done.catchError((Object _) {});
    if (_early.isNotEmpty) socket.add(_early.takeBytes());
    if (_finished) return finish();
    _reading = socket.listen(
      (bytes) {
        _pending = _pending.isEmpty ? bytes : Uint8List.fromList([..._pending, ...bytes]);
        _pump();
      },
      onError: (Object _) => fail(),
      onDone: () {
        _serverDone = true;
        _pump();
      },
      cancelOnError: true,
    );
  }

  // The gadget grants room as it empties its buffer; without room the server
  // is not read from, so nothing piles up in the phone.
  void _pump() {
    if (_over) return;
    while (_pending.isNotEmpty && _credit > 0) {
      final n = [chunk, _credit, _pending.length].reduce(min);
      _credit -= n;
      send(Uint8List.sublistView(_pending, 0, n)).catchError((Object _) => fail());
      _pending = Uint8List.sublistView(_pending, n);
    }
    if (_pending.isNotEmpty) {
      if (!(_reading?.isPaused ?? true)) _reading?.pause();
    } else if (_serverDone) {
      fail();
    } else if (_reading?.isPaused ?? false) {
      _reading?.resume();
    }
  }

  void addCredit(int bytes) {
    _credit += bytes;
    _pump();
  }

  void fromGadget(Uint8List bytes) {
    final socket = _socket;
    socket == null ? _early.add(bytes) : socket.add(bytes);
  }

  /// The gadget is done: let what it sent reach the server, then hang up.
  void finish() {
    _finished = true;
    final socket = _socket;
    if (socket == null) return;
    _over = true;
    _reading?.cancel();
    socket.flush().catchError((Object _) {}).whenComplete(socket.destroy);
  }

  void abort() {
    _over = true;
    _reading?.cancel();
    _socket?.destroy();
  }

  void fail() {
    if (_over) return;
    abort();
    onDone();
  }
}
