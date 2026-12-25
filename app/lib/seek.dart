import 'dart:async';
import 'dart:math';

import 'package:flutter/services.dart';
import 'package:geolocator/geolocator.dart';
import 'package:material_ui/material_ui.dart';

import 'face.dart';
import 'gadget.dart';
import 'place.dart';
import 'home.dart' show LastPlaceCard;

/// Which way the top of the phone points, in degrees from north. Near [place],
/// north is the map's and not the compass needle's.
Stream<double> compass([Place? place]) => const EventChannel('nod_gadget/heading')
    .receiveBroadcastStream(place == null ? null : [place.latitude, place.longitude])
    .map((degrees) => (degrees as num).toDouble());

/// Finds out where the signal comes from while the owner turns around once.
/// Bluetooth itself has no direction, but a body in the way costs a lot of it:
/// it is strongest when facing the gadget, with the phone at the chest.
class Turn {
  static const _slices = 12, _needed = 10;
  static const _clear = 3.0; // dB. Without a direction, noise alone rarely gets there
  static const _memory = Duration(seconds: 45); // older ones are from another spot
  final _samples = <(DateTime, double, int)>[];

  void add(double heading, int signal, DateTime now) {
    _samples
      ..removeWhere((s) => now.difference(s.$1) > _memory)
      ..add((now, heading % 360, signal));
  }

  void clear() => _samples.clear();

  // One average for each slice, so that it does not matter where they lingered.
  Map<int, double> get _averages {
    final all = <int, List<int>>{};
    for (final (_, heading, signal) in _samples) {
      all.putIfAbsent(heading * _slices ~/ 360 % _slices, () => []).add(signal);
    }
    return all.map((slice, signals) => MapEntry(slice, signals.reduce((a, b) => a + b) / signals.length));
  }

  /// How much of the circle is done, up to 1.
  double get progress => min(1, _averages.length / _needed);

  /// Degrees from north, or null when no side stands out.
  double? get direction {
    final averages = _averages;
    if (averages.length < _needed) return null;
    final middle = averages.values.reduce((a, b) => a + b) / averages.length;
    var east = 0.0, north = 0.0;
    averages.forEach((slice, signal) {
      final angle = (slice + 0.5) * 2 * pi / _slices;
      east += (signal - middle) * sin(angle);
      north += (signal - middle) * cos(angle);
    });
    if (sqrt(east * east + north * north) * 2 / averages.length < _clear) return null;
    return atan2(east, north) * 180 / pi % 360;
  }
}

String closeness(double signal) => switch (signal) {
  > -55 => 'Right here',
  > -68 => 'Close',
  > -80 => 'Nearby',
  _ => 'Far off',
};

String _metres(double m) => m < 1000 ? '${m.round()} m' : '${(m / 1000).toStringAsFixed(1)} km';

/// Leads the way to the gadget: by its Bluetooth signal, or out of reach to the
/// place where the phone lost it.
class SeekPage extends StatefulWidget {
  const SeekPage(this.gadget, {this.heading, this.position, super.key});
  final Gadget gadget;
  final Stream<double>? heading; // for tests
  final Stream<Position>? position;
  @override
  State<SeekPage> createState() => _SeekPageState();
}

class _SeekPageState extends State<SeekPage> {
  final _turn = Turn();
  StreamSubscription<double>? _compass;
  StreamSubscription<Position>? _where;
  late final Timer _timer;
  double? _heading, _signal, _direction;
  Position? _here;
  bool _asking = false, _noCompass = false, _unclear = false;

  bool get _near => widget.gadget.phase == Phase.ready;

  @override
  void initState() {
    super.initState();
    // The arrow is relative to the top of the phone.
    SystemChrome.setPreferredOrientations([DeviceOrientation.portraitUp]);
    _compass = (widget.heading ?? compass(widget.gadget.place)).listen(
      (h) => setState(() => _heading = h),
      onError: (Object _) => setState(() => _noCompass = true),
    );
    _timer = Timer.periodic(const Duration(milliseconds: 300), (_) => _measure());
    if (widget.gadget.place != null) _follow();
  }

  Future<void> _follow() async {
    try {
      final allowed = widget.position != null || await Geolocator.checkPermission().then(
        (p) => p == LocationPermission.always || p == LocationPermission.whileInUse,
      );
      if (!allowed || !mounted) return;
      _where = (widget.position ?? Geolocator.getPositionStream()).listen(
        (p) => setState(() => _here = p),
        onError: (Object _) {}, // location is off: the map still works
      );
    } on Exception {
      // The same.
    }
  }

  Future<void> _measure() async {
    if (_asking) return;
    if (!_near) {
      _signal = _direction = null;
      _turn.clear();
      return;
    }
    _asking = true;
    try {
      final signal = await widget.gadget.signal();
      if (!mounted || signal >= 0) return; // 0 and 127 mean unknown
      setState(() {
        _signal = _signal == null ? signal.toDouble() : _signal! + (signal - _signal!) / 5;
        final heading = _heading;
        if (heading == null) return;
        _turn.add(heading, signal, DateTime.now());
        if (_turn.progress < 1) return;
        final found = _turn.direction;
        _unclear = found == null;
        _direction = found;
      });
    } on Object {
      // Out of reach for a moment. The page hears about it from the gadget.
    } finally {
      _asking = false;
    }
  }

  void _again() => setState(() {
    _turn.clear();
    _direction = null;
    _unclear = false;
  });

  @override
  void dispose() {
    _timer.cancel();
    _compass?.cancel();
    _where?.cancel();
    SystemChrome.setPreferredOrientations(const []);
    super.dispose();
  }

  @override
  Widget build(BuildContext context) => ListenableBuilder(listenable: widget.gadget, builder: (context, _) => _page(context));

  Widget _page(BuildContext context) {
    final gadget = widget.gadget;
    final text = Theme.of(context).textTheme;
    final colors = Theme.of(context).colorScheme;
    final place = gadget.place, here = _here, signal = _signal;
    final ringing = gadget.state?.ringing ?? false;

    double? target, level;
    String title, subtitle, help;
    if (_near) {
      target = _direction;
      level = signal == null ? 0 : ((signal + 95) / 45).clamp(0.02, 1);
      title = signal == null ? '…' : closeness(signal);
      subtitle = 'by its Bluetooth signal';
      help = 'Walk around. The ring fills up as you get closer.';
    } else if (place != null) {
      final away = here == null
          ? null
          : Geolocator.distanceBetween(here.latitude, here.longitude, place.latitude, place.longitude);
      // Standing on the spot, a bearing means nothing.
      final there = away != null && away <= max(8, place.accuracy);
      if (away != null && !there) {
        target = Geolocator.bearingBetween(here!.latitude, here.longitude, place.latitude, place.longitude);
      }
      title = away == null ? '…' : there ? 'About here' : _metres(away);
      subtitle = there ? 'is where it was last seen' : 'to where it was last seen';
      help = 'Out of Bluetooth reach. This leads to where the phone lost it, within ${place.accuracy.ceil()} m. '
          'Closer by, it switches to the gadget’s own signal.';
    } else {
      title = 'Out of reach';
      subtitle = 'no location saved';
      help = 'Walk around with the app open. It connects by itself when the gadget is near.';
    }
    final heading = _heading;
    final arrow = target == null || heading == null ? null : (target - heading) % 360;

    return NodScreen(
      title: 'Find it',
      children: [
        Center(
          child: SizedBox.square(
            dimension: 312,
            child: Stack(
              alignment: Alignment.center,
              children: [
                GadgetFace(level: level, title: title, subtitle: subtitle, active: _near, alert: _near && ringing),
                if (arrow != null)
                  Transform.rotate(
                    angle: arrow * pi / 180,
                    child: Align(
                      alignment: Alignment.topCenter,
                      child: Icon(Icons.navigation, size: 40, color: colors.primary, semanticLabel: _spoken(arrow)),
                    ),
                  ),
              ],
            ),
          ),
        ),
        const SizedBox(height: 12),
        Text(help, style: text.bodyLarge?.copyWith(color: colors.onSurfaceVariant), textAlign: TextAlign.center),
        const SizedBox(height: 24),
        if (_near) ...[
          FilledButton.icon(
            onPressed: () => attempt(context, () => gadget.ring(!ringing)),
            icon: Icon(ringing ? Icons.notifications_off_outlined : Icons.notifications_active_outlined),
            label: Text(ringing ? 'Stop ringing' : 'Ring my gadget'),
          ),
          const SizedBox(height: 20),
          Card(
            child: Padding(
              padding: const EdgeInsets.all(16),
              child: Column(
                crossAxisAlignment: CrossAxisAlignment.start,
                children: [
                  Text('Which way?', style: text.titleMedium),
                  const SizedBox(height: 6),
                  Text(switch (null) {
                    _ when _noCompass => 'This phone has no compass, so it cannot show a direction. Follow the ring.',
                    _ when _direction != null =>
                      'The arrow shows where the signal is strongest. Walls can bend it, so take it as a good guess '
                          'and turn again after a few steps.',
                    _ when _unclear =>
                      'No side stands out here. Take a few steps and turn again, more slowly.',
                    _ =>
                      'Hold the phone flat against your chest and turn around once, slowly. Your body blocks the '
                          'signal from behind, and that shows where it comes from.',
                  }),
                  if (!_noCompass) ...[
                    const SizedBox(height: 14),
                    if (_direction == null && !_unclear)
                      LinearProgressIndicator(value: _turn.progress, borderRadius: BorderRadius.circular(4), minHeight: 8)
                    else
                      OutlinedButton(onPressed: _again, child: const Text('Turn again')),
                  ],
                ],
              ),
            ),
          ),
        ] else if (place != null)
          LastPlaceCard(place),
      ],
    );
  }

  static String _spoken(double arrow) => switch (((arrow + 45) ~/ 90) % 4) {
    0 => 'Ahead',
    1 => 'To the right',
    2 => 'Behind you',
    _ => 'To the left',
  };
}
