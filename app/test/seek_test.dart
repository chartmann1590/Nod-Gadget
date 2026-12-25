import 'dart:math';

import 'package:flutter_test/flutter_test.dart';
import 'package:nod_gadget/seek.dart';

void main() {
  final start = DateTime(2026, 12, 25, 12);

  // One slow turn of 20 seconds: a body takes [shade] dB from the signal behind.
  Turn turned(double gadget, {double shade = 12, double noise = 5, int seed = 1, double until = 360}) {
    final random = Random(seed);
    final turn = Turn();
    for (var i = 0; i < 66; i++) {
      final heading = 350 + i * 360 / 66;
      if (heading - 350 > until) break;
      final facing = cos((heading - gadget) * pi / 180);
      final wobble = (random.nextDouble() + random.nextDouble() + random.nextDouble() - 1.5) * 2 * noise;
      turn.add(heading, (-70 + shade / 2 * facing + wobble).round(), start.add(Duration(milliseconds: 300 * i)));
    }
    return turn;
  }

  double off(double a, double b) => ((a - b + 540) % 360 - 180).abs();

  test('a turn finds the side the signal comes from', () {
    for (var seed = 0; seed < 200; seed++) {
      final gadget = seed * 37.0 % 360;
      final found = turned(gadget, seed: seed).direction;
      expect(found, isNotNull, reason: 'seed $seed');
      expect(off(found!, gadget), lessThan(45), reason: 'seed $seed');
    }
  });

  test('without a clear side it says nothing', () {
    final guesses = [for (var seed = 0; seed < 200; seed++) turned(0, shade: 0, seed: seed).direction].nonNulls;
    expect(guesses.length, lessThan(10));
  });

  test('half a turn is not enough', () {
    final turn = turned(90, until: 180);
    expect(turn.direction, isNull);
    expect(turn.progress, inInclusiveRange(0.5, 0.8));
  });

  test('old measurements do not count', () {
    final turn = turned(90)..add(10, -60, start.add(const Duration(minutes: 5)));
    expect(turn.progress, closeTo(0.1, 0.001));
  });
}
