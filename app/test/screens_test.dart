import 'dart:io';
import 'dart:math';

import 'package:flutter/services.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:geolocator/geolocator.dart';
import 'package:material_ui/material_ui.dart';
import 'package:nod_gadget/about.dart';
import 'package:nod_gadget/gadget.dart';
import 'package:nod_gadget/home.dart';
import 'package:nod_gadget/main.dart';
import 'package:nod_gadget/place.dart';
import 'package:nod_gadget/seek.dart';
import 'package:nod_gadget/setup.dart';

const _sharp = int.fromEnvironment('sharp', defaultValue: 1) * 1.0; // 3 for pictures on the website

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

  test('the version a Nod server offers', () {
    expect(versionIn('{"version":"1.10.2","android":true}'), '1.10.2');
    for (final bad in ['', '<html>', '[]', '{}', '{"version":3}', '{"version":null}', '{"version":"soon"}']) {
      expect(versionIn(bad), isNull, reason: bad);
    }
  });

  testWidgets('checking without a Nod server says why', (tester) async {
    await tester.pumpWidget(MaterialApp(theme: nodTheme(Brightness.dark), home: AboutPage(Gadget())));
    await tester.tap(find.text('Check for updates'));
    await tester.pump();
    expect(find.textContaining('Connect your gadget to Nod first'), findsOneWidget);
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
    'details': () => DetailsPage(at(Phase.ready)),
    'new server': () => HomePage(at(Phase.ready)..approved = ''),
    'update': () => HomePage(at(Phase.ready)..newerApp = '9.0.0'),
    'about': () => AboutPage(at(Phase.ready)..appChecked = DateTime(2026, 12, 24, 15, 42)),
    'about update': () => AboutPage(
      at(Phase.ready)
        ..appChecked = DateTime(2026, 12, 24, 15, 42)
        ..newerApp = '9.0.0',
    ),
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
          ..physicalSize = Size(width, 1500) * _sharp
          ..devicePixelRatio = _sharp;
        tester.platformDispatcher.textScaleFactorTestValue = scale;
        addTearDown(tester.view.reset);
        addTearDown(tester.platformDispatcher.clearAllTestValues);
        await tester.pumpWidget(
          MaterialApp(debugShowCheckedModeBanner: false, theme: nodTheme(brightness), home: page()),
        );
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
    for (final (family, file) in [('Roboto', 'Roboto-Regular.ttf'), ('MaterialIcons', 'MaterialIcons-Regular.otf')]) {
      final bytes = File('$root/$file').readAsBytesSync();
      await (FontLoader(family)..addFont(Future.value(ByteData.sublistView(bytes)))).load();
    }
  });
}
