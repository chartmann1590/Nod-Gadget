import 'dart:async';
import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:flutter/foundation.dart';
import 'package:flutter/services.dart';
import 'package:shared_preferences/shared_preferences.dart';
import 'package:universal_ble/universal_ble.dart';

import 'firmware.dart';
import 'link.dart';
import 'place.dart';

const _service = '7d1c0001-6e6f-4467-8164-676574000000';
const _toGadget = '7d1c0002-6e6f-4467-8164-676574000000';
const _toPhone = '7d1c0003-6e6f-4467-8164-676574000000';
const _releases = 'https://api.github.com/repos/chartmann1590/Nod-Gadget/releases/latest';

/// The same as in pubspec.yaml; a test compares them.
const appVersion = '1.5.1';

enum Phase { loading, noGadget, bluetoothOff, away, connecting, ready }

/// The last thing the gadget told us about itself.
class GadgetState {
  GadgetState(this._json);
  final Map<String, dynamic> _json;

  String _text(String key) => _json[key] is String ? _json[key] as String : '';
  int _number(String key) => _json[key] is num ? (_json[key] as num).toInt() : 0;
  bool _flag(String key) => _json[key] == true;
  List<String> _texts(String key) => [
    if (_json[key] case final List<dynamic> list)
      for (final item in list)
        if (item is String) item,
  ];

  String get firmware => _text('firmware');
  String get tag => _text('tag');
  int? get battery => _json['battery'] is num ? _number('battery') : null;
  bool get charging => _flag('charging');
  int get millivolts => _number('millivolts');

  /// 'wifi', 'phone' or 'none'.
  String get via => _text('via');
  bool get online => _flag('online');
  bool get weakUsb => _flag('weakUsb');
  bool get paired => _flag('paired');
  String get server => _text('server');

  /// How the last pairing or address check went.
  String get message => _text('message');
  String get wifi => _text('ssid');
  String get joining => _text('trying');
  String get wifiError => _text('error');
  bool get scanning => _flag('scanning');
  int get signal => _number('rssi');
  String get ip => _text('ip');
  List<String> get savedNetworks => _texts('saved');
  List<String> get networksInRange => _texts('seen').toSet().toList();
  String get agent => _text('agent');
  List<({String id, String name, String job})> get agents => [
    (id: 'auto', name: 'Auto', job: 'Nod picks who answers'),
    if (_json['agents'] case final List<dynamic> list)
      for (final a in list)
        if (a is Map && a['id'] is String && a['id'] != 'auto')
          (id: a['id'] as String, name: '${a['name'] ?? ''}', job: '${a['job'] ?? ''}'),
  ];
  int get volume => _number('volume');
  int get brightness => _number('brightness');
  int get sleep => _number('sleep');
  bool get ringing => _flag('ringing');
  bool get locked => _flag('locked');
  Duration get uptime => Duration(seconds: _number('uptime'));
  int get freeMemory => _number('freeMemory');

  bool get needsSetup => server.isEmpty || !paired;

  /// "host:port", the only place the gadget may connect to through the phone.
  String get serverAddress {
    final uri = Uri.tryParse(server);
    return uri == null || uri.host.isEmpty ? '' : '${uri.host}:${uri.port}';
  }

  GadgetState copyWith(Map<String, Object?> changes) => GadgetState({..._json, ...changes});
}

typedef Release = ({String version, Uri file, String notes});

/// Whether version [a] is newer than [b], such as 1.10.0 and 1.9.2.
bool isNewer(String a, String b) {
  List<int> parts(String v) =>
      [for (final p in v.replaceFirst('v', '').split('.')) int.tryParse(p.split('-').first) ?? 0];
  final x = parts(a), y = parts(b);
  for (var i = 0; i < 3; i++) {
    final d = (i < x.length ? x[i] : 0) - (i < y.length ? y[i] : 0);
    if (d != 0) return d > 0;
  }
  return false;
}

/// The version in the Nod server's answer, or null when it offers none.
String? versionIn(String answer) {
  try {
    if (jsonDecode(answer) case {'version': final String version} when RegExp(r'^\d+\.\d+\.\d+$').hasMatch(version)) {
      return version;
    }
  } on FormatException {
    // Some other page.
  }
  return null;
}

/// Finds the gadget, keeps the connection, and lends it the phone's internet.
class Gadget extends ChangeNotifier {
  static const _background = MethodChannel('nod_gadget/background');

  late final SharedPreferences _prefs;
  Phase phase = Phase.loading;
  GadgetState? state;
  String? id;
  String name = 'Nod Gadget';
  bool shareInternet = true;
  bool runsFreely = true; // Android may not pause us
  int traffic = 0;
  bool savePlace = false; // remember where the gadget was lost
  Place? place;
  String approved = ''; // "host:port" of the Nod server
  String? newerApp; // version of this app that the Nod server offers
  DateTime? appChecked;
  bool checkingApp = false;

  Link? _link;
  StreamSubscription<Uint8List>? _packets;
  StreamSubscription<BleConnectionChange>? _connection;
  Timer? _refresh;
  bool _settingUp = false, _visible = true, _locating = false;
  int _attempt = 0;
  DateTime _lastBusy = DateTime(0), _appAsked = DateTime(0);
  String _shown = '', _server = '';

  Future<void> start() async {
    _prefs = await SharedPreferences.getInstance();
    id = _prefs.getString('gadget');
    name = _prefs.getString('name') ?? name;
    shareInternet = _prefs.getBool('share') ?? true;
    _server = _prefs.getString('server') ?? '';
    approved = _prefs.getString('approved') ?? '';
    savePlace = _prefs.getBool('savePlace') ?? false;
    place = Place.fromText(_prefs.getString('place'));
    addListener(_showStatus);
    UniversalBle.availabilityStream.listen((_) => _checkBluetooth());
    var ticks = 0;
    _refresh = Timer.periodic(const Duration(seconds: 3), (_) {
      // In the background, only often enough for the notification.
      if (phase == Phase.ready && (_visible || ticks++ % 10 == 0)) refresh();
      _checkForApp();
    });
    _syncBackground();
    await _checkBluetooth();
    await checkBackground();
    await _checkPlace();
  }

  void setVisible(bool visible) {
    _visible = visible;
    if (visible) {
      refresh();
      checkBackground();
      _checkPlace();
      _checkForApp(10);
    }
  }

  void _to(Phase next) {
    final lost = phase == Phase.ready && next != Phase.ready && id != null;
    phase = next;
    notifyListeners();
    if (lost) unawaited(_rememberPlace());
  }

  // ---------------- Last known place ----------------

  Future<void> _rememberPlace() async {
    if (!savePlace || _locating) return;
    _locating = true;
    final lost = id;
    try {
      if (Platform.isAndroid) _background.invokeMethod<void>('busy', 35000).ignore();
      await locate((found) {
        if (!savePlace || id != lost) return; // switched off or removed meanwhile
        place = found;
        _prefs.setString('place', found.toText()).ignore();
        notifyListeners();
      });
    } on Object {
      // The place before this one stays, with its own time.
    } finally {
      _locating = false;
    }
  }

  Future<void> setSavePlace(bool on) async {
    if (on) await askToLocate();
    savePlace = on;
    if (!on) place = null;
    notifyListeners();
    await _prefs.setBool('savePlace', on);
    if (!on) await _prefs.remove('place');
  }

  // The permission can be taken away in the phone's settings. The switch then
  // shows that nothing is being saved.
  Future<void> _checkPlace() async {
    if (!savePlace || await mayLocate()) return;
    savePlace = false;
    notifyListeners();
    await _prefs.setBool('savePlace', false);
  }

  Future<void> _checkBluetooth() async {
    final on = await UniversalBle.getBluetoothAvailabilityState() == AvailabilityState.poweredOn;
    if (id == null) return _to(on || phase == Phase.loading ? Phase.noGadget : Phase.bluetoothOff);
    if (!on) {
      _dropLink();
      return _to(Phase.bluetoothOff);
    }
    if (phase == Phase.loading || phase == Phase.bluetoothOff) _keepConnected();
  }

  // ---------------- Finding ----------------

  Future<Stream<BleDevice>> scan() async {
    if (!await UniversalBle.hasPermissions()) await UniversalBle.requestPermissions();
    if (await UniversalBle.getBluetoothAvailabilityState() != AvailabilityState.poweredOn) {
      throw GadgetError('Turn on Bluetooth, then try again.');
    }
    await UniversalBle.startScan(scanFilter: ScanFilter(withServices: const [_service]));
    return UniversalBle.scanStream;
  }

  Future<void> stopScan() => UniversalBle.stopScan().catchError((Object _) {});

  /// First connection. The phone asks for the PIN on the gadget's screen.
  Future<void> adopt(BleDevice device) async {
    await stopScan();
    id = device.deviceId;
    name = device.name ?? name;
    _listen();
    _to(Phase.connecting);
    try {
      await UniversalBle.connect(device.deviceId, timeout: const Duration(seconds: 25));
      await _setUp();
      if (phase != Phase.ready) throw GadgetError('The gadget did not accept this phone.');
      await _prefs.setString('gadget', device.deviceId);
      await _prefs.setString('name', name);
      _syncBackground();
    } on Object catch (e) {
      final gone = id;
      _dropLink();
      await _connection?.cancel();
      id = null;
      if (gone != null) await UniversalBle.disconnect(gone).catchError((Object _) {});
      _to(Phase.noGadget);
      if (e is GadgetError) rethrow;
      throw GadgetError(
        'Could not pair. On the gadget, open Settings, then Phone app, and try again. '
        'The PIN shows on its screen.',
      );
    }
  }

  Future<void> forget() async {
    final old = id;
    id = null;
    _attempt++;
    _dropLink();
    await _connection?.cancel();
    state = null;
    await _prefs.remove('gadget');
    await _prefs.remove('approved');
    await _prefs.remove('place');
    approved = '';
    place = null;
    _syncBackground();
    _to(Phase.noGadget);
    if (old != null) {
      await UniversalBle.disconnect(old).catchError((Object _) {});
      await UniversalBle.unpair(old).catchError((Object _) {});
    }
  }

  // ---------------- Connection ----------------

  void _listen() {
    _connection?.cancel();
    _connection = UniversalBle.connectionChangeStream(id!).listen((change) {
      if (change.isConnected) {
        if (phase != Phase.connecting) _setUp();
      } else if (phase == Phase.ready || phase == Phase.connecting) {
        final wasReady = phase == Phase.ready;
        _dropLink();
        if (wasReady) {
          _to(Phase.away);
          _keepConnected();
        }
      }
    });
  }

  // The system connects whenever the gadget comes near, for almost no battery.
  Future<void> _keepConnected() async {
    final target = id;
    if (target == null) return;
    final attempt = ++_attempt;
    _listen();
    if (phase != Phase.away) _to(Phase.away);
    while (attempt == _attempt && id == target && phase == Phase.away) {
      try {
        await UniversalBle.connect(target, autoConnect: true, timeout: const Duration(minutes: 10));
        return;
      } on Object {
        await Future<void>.delayed(const Duration(seconds: 5));
      }
    }
  }

  bool _lookAgain = false;

  Future<void> _setUp() async {
    final target = id;
    if (_settingUp || target == null) return;
    _settingUp = true;
    try {
      var mtu = 185;
      try {
        mtu = await UniversalBle.requestMtu(target, 517);
      } on Object {
        // The system chose one already.
      }
      // Android remembers what a paired device offers. When what it remembers is
      // broken, every try fails the same way, so after a failure it looks again.
      await UniversalBle.discoverServices(
        target,
        platformConfig: DiscoverServicesPlatformConfig(
          android: AndroidDiscoverServicesOptions(clearGattCache: _lookAgain),
        ),
      );
      if (Platform.isAndroid && await UniversalBle.isPaired(target) != true) {
        await UniversalBle.pair(target, timeout: const Duration(seconds: 60));
      }
      await _packets?.cancel();
      _packets = UniversalBle.characteristicValueStream(target, _toPhone).listen((packet) => _link?.receive(packet));
      // On iPhone this is what brings up the PIN question.
      await UniversalBle.subscribeNotifications(target, _service, _toPhone, timeout: const Duration(seconds: 60));
      _link?.close();
      _link = Link(
        (packet) => UniversalBle.write(target, _service, _toGadget, packet, withoutResponse: true),
        maxFrame: (mtu - 3).clamp(20, 509),
        mayConnect: _mayConnect,
        onTraffic: _onTraffic,
      );
      state = GadgetState((await _link!.call('state'))['state'] as Map<String, dynamic>);
      await _lend();
      _lookAgain = false;
      _to(Phase.ready);
      _syncBackground();
    } on Object {
      _lookAgain = true;
      _dropLink();
      if (phase == Phase.connecting) rethrow;
      // Dropping the connection lets the system start over from a clean one.
      await UniversalBle.disconnect(target).catchError((Object _) {});
      if (id == target) {
        _to(Phase.away);
        unawaited(Future<void>.delayed(const Duration(seconds: 5), _keepConnected));
      }
    } finally {
      _settingUp = false;
    }
  }

  void _dropLink() {
    _link?.close();
    _link = null;
    _packets?.cancel();
    _packets = null;
  }

  /// Whether the owner agreed, on this phone, to the server the gadget uses. The
  /// gadget's word alone is not enough to reach something through the phone.
  bool get serverApproved => approved.isNotEmpty && state?.serverAddress == approved;

  Future<List<InternetAddress>> _mayConnect(String address) async {
    if (!shareInternet || approved.isEmpty || address != approved) return const [];
    final found = await InternetAddress.lookup(Uri.parse('tcp://$address').host);
    return found.where((a) => !a.isLoopback && !a.isLinkLocal && !a.isMulticast).toList();
  }

  Future<void> approveServer(String server) async {
    await _prefs.setString('approved', approved = GadgetState({'server': server}).serverAddress);
    notifyListeners();
    if (_link != null) await _lend();
  }

  // With another server than the approved one, the gadget should stay on Wi-Fi.
  // Without a server it may ask: the next one comes from this phone.
  Future<void> _lend() =>
      _call('internet', {'on': shareInternet && (serverApproved || (state?.server.isEmpty ?? true))});

  void _onTraffic(int bytes) {
    traffic += bytes;
    _stayAwake();
  }

  /// Keeps the phone awake for the rest of this exchange, also with a dark screen.
  void _stayAwake() {
    final now = DateTime.now();
    if (Platform.isAndroid && now.difference(_lastBusy).inSeconds >= 5) {
      _lastBusy = now;
      _background.invokeMethod<void>('busy').ignore();
    }
  }

  // ---------------- Requests ----------------

  Future<Map<String, dynamic>> _call(String what, [Map<String, Object?> args = const {}]) {
    final link = _link;
    if (link == null) throw GadgetError('The gadget is out of reach.');
    return link.call(what, args);
  }

  Future<void> refresh() async {
    try {
      final answer = await _call('state');
      if (answer['state'] case final Map<String, dynamic> json) {
        final before = state?.server;
        state = GadgetState(json);
        notifyListeners();
        if (before != state!.server) await _lend();
      }
    } on GadgetError {
      // The connection stream reports a lost gadget.
    }
  }

  /// Change settings: volume, brightness, sleep or agent.
  Future<void> set(Map<String, Object?> changes) async {
    state = state?.copyWith(changes); // show it at once
    notifyListeners();
    await _call('set', changes);
  }

  /// How strong the phone hears it, in dBm.
  Future<int> signal() => UniversalBle.readRssi(id!);

  Future<void> ring(bool on) async {
    await _call('ring', {'on': on});
    state = state?.copyWith({'ringing': on});
    notifyListeners();
  }

  /// Makes the gadget useless to anyone without this phone, until unlocked.
  Future<void> lock(bool on) async {
    await _call('lock', {'on': on});
    state = state?.copyWith({'locked': on});
    notifyListeners();
  }

  Future<void> addNetwork(String ssid, String password) => _net({'ssid': ssid, 'pass': password});
  Future<void> forgetNetwork(String ssid) => _net({'forget': ssid});
  Future<void> searchNetworks() => _net({'scan': true});
  Future<void> setServer(String address) async {
    await approveServer(address.contains('://') ? address : 'https://$address');
    // It checks the new address right away. _mayConnect allows only that one.
    await _call('internet', {'on': shareInternet});
    await _net({'server': address});
    await _lend();
  }

  Future<void> pairWithNod(String code) => _net({'code': code});

  Future<void> _net(Map<String, Object?> action) async {
    await _call('net', action);
    await refresh();
  }

  /// Wait for the gadget to finish checking an address or code.
  Future<String> result() async {
    for (var i = 0; i < 45; i++) {
      await refresh();
      final message = state?.message ?? '';
      if (message.isNotEmpty && !message.endsWith('...')) return message;
      await Future<void>.delayed(const Duration(seconds: 1));
    }
    throw GadgetError('That took too long. Check the connection and try again.');
  }

  Future<void> restart() => _call('restart');
  Future<void> powerOff() => _call('off');
  Future<void> unpairFromNod() => _call('unpair');

  Future<void> setShareInternet(bool on) async {
    shareInternet = on;
    notifyListeners();
    await _prefs.setBool('share', on);
    _syncBackground();
    if (_link != null) await _lend();
  }

  // ---------------- Firmware ----------------

  Future<Release?> newestRelease() async {
    final body = utf8.decode(await _download(Uri.parse(_releases), 1 << 20));
    final json = jsonDecode(body) as Map<String, dynamic>;
    for (final asset in json['assets'] as List<dynamic>? ?? const []) {
      if (asset is Map && asset['name'] == 'nod_gadget.bin') {
        return (
          version: '${json['tag_name']}'.replaceFirst('v', ''),
          file: Uri.parse('${asset['browser_download_url']}'),
          notes: '${json['body'] ?? ''}',
        );
      }
    }
    return null;
  }

  Future<Uint8List> downloadFirmware(Release release) => _download(release.file, maxFirmware);

  /// Keeps the screen on during an update. A phone that falls asleep would end it.
  Future<T> withScreenOn<T>(Future<T> Function() work) async {
    final channel = Platform.isAndroid ? _background : phoneChannel;
    channel.invokeMethod<void>('screenOn', true).ignore();
    try {
      return await work();
    } finally {
      channel.invokeMethod<void>('screenOn', false).ignore();
    }
  }

  Future<void> install(Uint8List image, void Function(double) onProgress) async {
    checkFirmware(image);
    final link = _link;
    if (link == null) throw GadgetError('The gadget is out of reach.');
    if (Platform.isAndroid) {
      UniversalBle.requestConnectionPriority(id!, BleConnectionPriority.highPerformance).ignore();
    }
    await link.update(image, (progress) {
      _stayAwake();
      onProgress(progress);
    });
  }

  Future<Uint8List> _download(
    Uri uri,
    int limit, {
    void Function(double)? onProgress,
    String missing = 'No firmware has been published yet.',
  }) async {
    final client = HttpClient()..connectionTimeout = const Duration(seconds: 15);
    try {
      final request = await client.getUrl(uri);
      request.headers.set(HttpHeaders.userAgentHeader, 'nod-gadget-app');
      final response = await request.close();
      if (response.statusCode == 404) throw GadgetError(missing);
      if (response.statusCode != 200) throw GadgetError('${uri.host} answered ${response.statusCode}. Try again later.');
      final bytes = BytesBuilder();
      await for (final part in response) {
        bytes.add(part);
        if (bytes.length > limit) throw GadgetError('The download is too large.');
        if (response.contentLength > 0) onProgress?.call(bytes.length / response.contentLength);
      }
      return bytes.takeBytes();
    } on IOException {
      throw GadgetError('The download failed. Check your internet connection.');
    } finally {
      client.close(force: true);
    }
  }

  // ---------------- Updates of this app ----------------

  /// Asks the Nod server which version it offers.
  Future<void> lookForApp() async {
    final server = serverApproved ? state!.server : _server;
    if (server.isEmpty) throw GadgetError('Connect your gadget to Nod first. Updates come from your Nod server.');
    _appAsked = DateTime.now();
    checkingApp = true;
    notifyListeners();
    try {
      if (server != _server) await _prefs.setString('server', _server = server);
      final bytes = await _download(
        Uri.parse('$server/api/gadget/app'),
        1 << 16,
        missing: 'Your Nod server does not offer this app yet. Update its gadget add-on.',
      );
      final version = versionIn(utf8.decode(bytes, allowMalformed: true));
      if (version == null) throw GadgetError('Your Nod server does not offer this app yet.');
      newerApp = isNewer(version, appVersion) ? version : null;
      appChecked = DateTime.now();
      if (newerApp != null) await _announce(version);
    } finally {
      checkingApp = false;
      notifyListeners();
    }
  }

  /// The same, by itself: now and then, and without a word when it fails.
  Future<void> _checkForApp([int minutes = 60]) async {
    if (checkingApp || DateTime.now().difference(_appAsked).inMinutes < minutes) return;
    try {
      await lookForApp();
    } on Exception {
      // No connection, or not set up yet.
    }
  }

  /// A notification of its own, once for each version.
  Future<void> _announce(String version) async {
    if (_prefs.getString('announced') == version) return;
    await (Platform.isAndroid ? _background : phoneChannel).invokeMethod<void>('update', version);
    await _prefs.setString('announced', version);
  }

  /// Android checks that it comes from the same maker, and asks before installing.
  Future<void> updateApp(void Function(double) onProgress) async {
    final apk = await _download(
      Uri.parse('$_server/api/gadget/app/nod-gadget.apk'),
      200 << 20,
      onProgress: onProgress,
      missing: 'Your Nod server does not have the file. Try again later.',
    );
    final file = File('${Directory.systemTemp.path}/nod-gadget.apk');
    await file.writeAsBytes(apk, flush: true);
    if (await _background.invokeMethod<bool>('install', file.path) != true) {
      throw GadgetError('Allow this app to install updates, then press Update again.');
    }
  }

  // ---------------- Running in the background (Android) ----------------

  /// One line on how the gadget is doing, for the notification.
  (String, String) get status => switch (phase) {
    Phase.ready when state?.online != true => ('$name is connected', 'It cannot reach Nod right now'),
    Phase.ready when state?.via == 'phone' => ('$name is connected', 'Online through this phone'),
    Phase.ready => ('$name is connected', 'Online on ${state?.wifi}'),
    Phase.bluetoothOff => ('$name is not connected', 'Bluetooth is off'),
    _ => ('$name is not connected', 'It connects by itself when it is near'),
  };

  void _showStatus() {
    if (!Platform.isAndroid || id == null) return;
    var (title, text) = status;
    final battery = state?.battery;
    if (phase == Phase.ready && battery != null) text = '$text. Battery $battery%';
    if (newerApp != null) text = '$text. App update ready';
    if (_shown == '$title$text') return;
    _shown = '$title$text';
    _background.invokeMethod<void>('status', {'title': title, 'text': text}).ignore();
  }

  void _syncBackground() {
    if (!Platform.isAndroid) return;
    _background.invokeMethod<void>('keep', id != null).ignore();
  }

  Future<void> checkBackground() async {
    if (!Platform.isAndroid) return;
    try {
      runsFreely = await _background.invokeMethod<bool>('unrestricted') ?? true;
      notifyListeners();
    } on PlatformException {
      // Not essential.
    }
  }

  Future<void> askToRunFreely() async => _background.invokeMethod<void>('askUnrestricted');

  @override
  void dispose() {
    _refresh?.cancel();
    _connection?.cancel();
    _dropLink();
    super.dispose();
  }
}
