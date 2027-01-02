import 'dart:io';
import 'dart:math';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:geolocator/geolocator.dart';
import 'package:material_ui/material_ui.dart';
import 'package:nod_gadget/about.dart';
import 'package:nod_gadget/gadget.dart';
import 'package:nod_gadget/guide.dart';
import 'package:nod_gadget/home.dart';
import 'package:nod_gadget/main.dart';
import 'package:nod_gadget/place.dart';
import 'package:nod_gadget/seek.dart';
import 'package:nod_gadget/setup.dart';
import 'package:universal_ble/universal_ble.dart';

const _sharp = int.fromEnvironment('sharp', defaultValue: 1) * 1.0; // 3 for pictures on the website
const _height = int.fromEnvironment('height', defaultValue: 1500) * 1.0; // 824 for the store page

final sample = GadgetState({
  'firmware': '1.1.1', 'battery': 86, 'charging': true, 'millivolts': 4002, 'via': 'phone', 'online': true,
  'paired': true, 'server': 'https://gadget.example.com', 'ssid': 'Home', 'rssi': -47, 'ip': '192.168.1.20',
  'saved': ['Home', 'Workshop'], 'seen': ['Home', 'Cafe', 'A neighbour with a really quite long network name'],
  'agent': 'auto', 'agents': [{'id': 'b', 'name': 'Homelab', 'job': 'Looks after servers'}],
  'volume': 80, 'brightness': 60, 'sleep': 60, 'uptime': 7300, 'freeMemory': 40000,
});

Gadget at(Phase phase, [Map<String, Object?> changes = const {}]) => Gadget()
  ..phase = phase
  ..id = 'x'
  ..name = 'Nod Gadget 12AB'
  ..approved = 'gadget.example.com:443'
  ..state = phase == Phase.noGadget ? null : sample.copyWith(changes);

/// A gadget to the east, heard by someone who turns around.
class _Heard extends Gadget {
  _Heard([this.shade = 12]) {
    phase = Phase.ready;
    id = 'x';
    state = sample;
  }
  final double shade;
  @override
  Future<int> signal() async => (-62 + shade / 2 * cos((_heading - 90) * pi / 180)).round();
}

class _BluetoothOff extends UniversalBlePlatform {
  @override
  Future<AvailabilityState> getBluetoothAvailabilityState() async => AvailabilityState.poweredOff;
  @override
  dynamic noSuchMethod(Invocation invocation) => super.noSuchMethod(invocation);
}

class _Lockable extends Gadget {
  _Lockable() {
    phase = Phase.ready;
    id = 'x';
    state = sample;
  }
  final asked = <bool>[];
  @override
  Future<void> lock(bool on) async {
    asked.add(on);
    state = state!.copyWith({'locked': on});
    notifyListeners();
  }
}

var _heading = 0.0;
Stream<double> _turning() => Stream.periodic(const Duration(milliseconds: 100), (i) => _heading = i * 6.0 % 360);

Position _standing(double latitude, double longitude) => Position(
  latitude: latitude, longitude: longitude, timestamp: DateTime(2026), accuracy: 5, altitude: 0, altitudeAccuracy: 0,
  heading: 0, headingAccuracy: 0, speed: 0, speedAccuracy: 0,
);

void main() {
  test('version order', () {
    expect(isNewer('1.10.0', '1.9.2'), isTrue);
    expect(isNewer('v1.0.0', '1.0.0'), isFalse);
    expect(isNewer('1.0.0', '1.0.1'), isFalse);
  });

  testWidgets('everything can be tried on the example gadget', (tester) async {
    final gadget = Gadget()..startDemo();
    expect(gadget.phase, Phase.ready);
    await gadget.set({'volume': 10});
    expect(gadget.state!.volume, 10);
    await gadget.lock(true);
    await gadget.refresh();
    expect(gadget.state!.locked, isTrue);
    await gadget.lock(false);
    await gadget.addNetwork('Cafe', 'secret');
    await gadget.forgetNetwork('Home');
    expect(gadget.state!.savedNetworks, ['Cafe']);
    await gadget.unpairFromNod();
    expect(gadget.state!.needsSetup, isTrue);
    await gadget.setServer('nod.test');
    expect(await gadget.result(), startsWith('Found'));
    await gadget.pairWithNod('123456');
    expect(await gadget.result(), startsWith('Paired'));
    expect(gadget.state!.needsSetup, isFalse);
    expect(gadget.serverApproved, isTrue);
    await gadget.restart();
    expect(gadget.phase, Phase.away);
    await tester.pump(const Duration(seconds: 11));
    expect(gadget.phase, Phase.ready);
    await gadget.powerOff();
    expect(gadget.phase, Phase.away);
    gadget.dispose();
  });

  test('without a gadget, the first page stays when Bluetooth is off', () async {
    UniversalBle.setInstance(_BluetoothOff());
    final gadget = Gadget()
      ..startDemo()
      ..stopDemo();
    await Future<void>.delayed(const Duration(milliseconds: 50));
    expect(gadget.phase, Phase.noGadget, reason: 'the example gadget can only be opened there');
    gadget.dispose();
  });

  test('every tutorial link goes to the website', () {
    for (final c in chapters) {
      expect(c.link, startsWith('https://chartmann1590.github.io/Nod-Gadget/tutorials/'));
      expect(File('assets/guide/${c.picture}.webp').existsSync(), isTrue, reason: c.picture);
    }
  });

  testWidgets('the lock button asks the gadget and then offers to unlock', (tester) async {
    tester.view
      ..physicalSize = const Size(412, 1500)
      ..devicePixelRatio = 1;
    addTearDown(tester.view.reset);
    final gadget = _Lockable();
    await tester.pumpWidget(
      MaterialApp(
        theme: nodTheme(Brightness.dark),
        home: ListenableBuilder(listenable: gadget, builder: (_, _) => HomePage(gadget)),
      ),
    );
    await tester.tap(find.text('Lock my gadget'));
    await tester.pump();
    expect(find.text('Locked'), findsOneWidget);
    await tester.tap(find.text('Unlock my gadget'));
    await tester.pump();
    expect(gadget.asked, [true, false]);
    expect(find.text('Lock my gadget'), findsOneWidget);
  });

  testWidgets('the screen stays on during an update, and not after one that fails', (tester) async {
    final calls = <Object?>[];
    tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(phoneChannel, (call) async {
      calls.add((call.method, call.arguments));
      return null;
    });
    addTearDown(() => tester.binding.defaultBinaryMessenger.setMockMethodCallHandler(phoneChannel, null));
    await expectLater(
      Gadget().withScreenOn<void>(() async {
        expect(calls, [('screenOn', true)]);
        throw StateError('lost');
      }),
      throwsStateError,
    );
    expect(calls, [('screenOn', true), ('screenOn', false)]);
  });

  test('the app knows its own version', () {
    expect(File('pubspec.yaml').readAsStringSync(), contains('version: $appVersion+'));
  });

  test('only the Nod server\'s own address is known', () {
    expect(sample.serverAddress, 'gadget.example.com:443');
    expect(sample.copyWith({'server': 'http://10.0.0.5:4310'}).serverAddress, '10.0.0.5:4310');
    expect(sample.copyWith({'server': ''}).serverAddress, '');
    final gadget = at(Phase.ready);
    expect(gadget.serverApproved, isTrue);
    gadget.state = sample.copyWith({'server': 'http://192.168.1.1'});
    expect(gadget.serverApproved, isFalse, reason: 'the gadget cannot approve its own server');
  });

  final pages = <String, Widget Function()>{
    'find': () => FindPage(at(Phase.noGadget)),
    'nod': () => NodPage(at(Phase.ready, {'paired': false, 'server': ''}), first: true),
    'home': () => HomePage(at(Phase.ready)),
    'ringing': () => HomePage(at(Phase.ready, {'ringing': true, 'via': 'wifi'})),
    'locked': () => HomePage(at(Phase.ready, {'locked': true})),
    'away': () => HomePage(at(Phase.away)),
    'lost': () => HomePage(
      at(Phase.away)
        ..savePlace = true
        ..place = Place(51.4779, -0.0015, 14, DateTime(2026, 12, 24, 15, 42)),
    ),
    'location notice': () => const LocationNotice(),
    'details': () => DetailsPage(at(Phase.ready)),
    'new server': () => HomePage(at(Phase.ready)..approved = ''),
    'about': () => AboutPage(at(Phase.ready)),
    'demo': () => HomePage(Gadget()..startDemo()),
    'guide': () => const GuidePage(),
    for (final c in chapters) 'guide ${c.picture}': () => ChapterPage(c),
    'way': () => SeekPage(_Heard(), heading: _turning()),
    'way unclear': () => SeekPage(_Heard(0), heading: _turning()),
    'way start': () => SeekPage(_Heard(), heading: const Stream.empty()),
    'way no compass': () => SeekPage(_Heard(), heading: Stream.error('none')),
    'way back': () => SeekPage(
      at(Phase.away)..place = Place(51.4779, -0.0015, 14, DateTime(2026, 12, 24, 15, 42)),
      heading: Stream.value(20.0),
      position: Stream.value(_standing(51.4787, -0.0015)),
    ),
    'way there': () => SeekPage(
      at(Phase.away)..place = Place(51.4779, -0.0015, 14, DateTime(2026, 12, 24, 15, 42)),
      heading: Stream.value(20.0),
      position: Stream.value(_standing(51.47791, -0.0015)),
    ),
    'about new': () => AboutPage(at(Phase.noGadget)),
  };
  for (final MapEntry(key: name, value: page) in pages.entries) {
    for (final (variant, brightness, width, scale) in [
      ('dark', Brightness.dark, 412.0, 1.0),
      ('light', Brightness.light, 412.0, 1.0),
      ('small', Brightness.dark, 320.0, 1.6), // narrow phone, large text
    ]) {
      testWidgets('$name fits: $variant', (tester) async {
        tester.view
          ..physicalSize = Size(width, _height) * _sharp
          ..devicePixelRatio = _sharp;
        tester.platformDispatcher.textScaleFactorTestValue = scale;
        addTearDown(tester.view.reset);
        addTearDown(tester.platformDispatcher.clearAllTestValues);
        await tester.pumpWidget(
          MaterialApp(debugShowCheckedModeBanner: false, theme: nodTheme(brightness), home: page()),
        );
        // Pictures load outside the test's own clock.
        await tester.runAsync(() async {
          for (final image in tester.widgetList<Image>(find.byType(Image))) {
            await precacheImage(image.image, tester.element(find.byType(MaterialApp)));
          }
        });
        await tester.pump(const Duration(seconds: 1));
        if (name.startsWith('way')) {
          for (var i = 0; i < 70; i++) {
            await tester.pump(const Duration(milliseconds: 100));
          }
          expect(find.bySemanticsLabel(RegExp('Ahead|To the|Behind')), name == 'way' || name == 'way back' ? findsOneWidget : findsNothing);
        }
        expect(tester.takeException(), isNull);
        // flutter test --update-goldens --dart-define=shots=true  draws every screen
        if (const bool.fromEnvironment('shots')) {
          await expectLater(find.byType(MaterialApp), matchesGoldenFile('shots/$name-$variant.png'));
        }
      });
    }
  }

  setUpAll(() async {
    const root = String.fromEnvironment('fonts'); // real letters in the drawings
    if (root.isEmpty) return;
    for (final (family, file) in [('Roboto', 'Roboto-Regular.ttf'), ('monospace', 'Roboto-Regular.ttf'), ('MaterialIcons', 'MaterialIcons-Regular.otf')]) {
      final bytes = File('$root/$file').readAsBytesSync();
      await (FontLoader(family)..addFont(Future.value(ByteData.sublistView(bytes)))).load();
    }
  });
}
