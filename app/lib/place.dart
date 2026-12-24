import 'dart:async';
import 'dart:convert';
import 'dart:io';

import 'package:flutter/services.dart';
import 'package:flutter/widgets.dart';
import 'package:geolocator/geolocator.dart';

import 'link.dart' show GadgetError;

/// The iPhone's side of what plugins do not cover: ios/Runner/AppDelegate.swift.
const phoneChannel = MethodChannel('nod_gadget/phone');

/// Where the phone was when it lost the gadget. It never leaves the phone.
class Place {
  const Place(this.latitude, this.longitude, this.accuracy, this.time);
  final double latitude, longitude;
  final double accuracy; // metres
  final DateTime time;

  String toText() => jsonEncode([latitude, longitude, accuracy, time.millisecondsSinceEpoch]);

  static Place? fromText(String? text) {
    if (text == null) return null;
    try {
      if (jsonDecode(text) case [final num lat, final num lon, final num accuracy, final int time]) {
        return Place(
          lat.toDouble(),
          lon.toDouble(),
          accuracy.toDouble(),
          DateTime.fromMillisecondsSinceEpoch(time),
        );
      }
    } on FormatException {
      // Written by some other version.
    }
    return null;
  }

  String get _point => '${latitude.toStringAsFixed(6)},${longitude.toStringAsFixed(6)}';

  Uri get map => Platform.isIOS
      ? Uri.https('maps.apple.com', '/', {'ll': _point, 'q': 'Nod Gadget'})
      : Uri.parse('geo:$_point?q=$_point(Nod%20Gadget)');
}

/// Better than [best]: the first one, or a more exact one. Positions from well
/// before [since] are the phone's memory of somewhere else.
bool isBetter(Place next, Place? best, DateTime since) =>
    !next.time.isBefore(since.subtract(const Duration(minutes: 1))) &&
    (best == null || next.accuracy < best.accuracy);

/// Asks the phone where it is for up to half a minute, and hands over each
/// position that is better than the one before.
Future<void> locate(void Function(Place) onBetter) async {
  final since = DateTime.now();
  Place? best;
  final settings = Platform.isIOS
      ? AppleSettings(accuracy: LocationAccuracy.best, allowBackgroundLocationUpdates: true)
      : AndroidSettings(accuracy: LocationAccuracy.best, intervalDuration: const Duration(seconds: 1));
  final done = Completer<void>();
  void finish([Object? _]) {
    if (!done.isCompleted) done.complete();
  }

  final positions = Geolocator.getPositionStream(locationSettings: settings).listen(
    (p) {
      final place = Place(p.latitude, p.longitude, p.accuracy, p.timestamp.toLocal());
      if (!isBetter(place, best, since)) return;
      onBetter(best = place);
      if (place.accuracy <= 20) finish();
    },
    onError: finish, // location is off, or no longer allowed
    onDone: finish,
  );
  await done.future.timeout(const Duration(seconds: 30), onTimeout: () {});
  await positions.cancel();
}

Future<bool> mayLocate() async => await Geolocator.checkPermission() == LocationPermission.always;

/// The gadget usually gets lost with the phone in a pocket, so only
/// "all the time" helps. Both systems ask for that in a second step.
Future<void> askToLocate() async {
  if (!await Geolocator.isLocationServiceEnabled()) throw GadgetError('Turn on location on this phone, then try again.');
  var allowed = await Geolocator.checkPermission();
  if (allowed == LocationPermission.denied) allowed = await Geolocator.requestPermission();
  if (allowed == LocationPermission.whileInUse) {
    if (Platform.isIOS) {
      await phoneChannel.invokeMethod<void>('always');
      await Future<void>.delayed(const Duration(seconds: 1));
      // The question covers the app. iOS asks it only once.
      while (WidgetsBinding.instance.lifecycleState == AppLifecycleState.inactive) {
        await Future<void>.delayed(const Duration(milliseconds: 300));
      }
      allowed = await Geolocator.checkPermission();
    } else {
      allowed = await Geolocator.requestPermission();
    }
  }
  if (allowed == LocationPermission.always) return;
  if (allowed != LocationPermission.denied) await Geolocator.openAppSettings();
  throw GadgetError(
    'Set location for this app to ${Platform.isIOS ? '"Always"' : '"Allow all the time"'} in the phone’s settings, '
    'then try again.',
  );
}
