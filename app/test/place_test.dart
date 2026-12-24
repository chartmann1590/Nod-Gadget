import 'package:flutter_test/flutter_test.dart';
import 'package:nod_gadget/place.dart';

void main() {
  final now = DateTime(2026, 12, 24, 15);
  Place at(double accuracy, [Duration age = Duration.zero]) => Place(-33.8567844, 0.1, accuracy, now.subtract(age));

  test('a place survives being saved', () {
    final back = Place.fromText(at(12).toText())!;
    expect((back.latitude, back.longitude, back.accuracy, back.time), (-33.8567844, 0.1, 12.0, now));
    for (final bad in [null, '', 'x', '{}', '[1,2]', '["a",1,1,1]']) {
      expect(Place.fromText(bad), isNull, reason: '$bad');
    }
  });

  test('the map opens at the place', () {
    expect('${at(12).map}', 'geo:-33.856784,0.100000?q=-33.856784,0.100000(Nod%20Gadget)');
  });

  test('only fresh and more exact positions count', () {
    expect(isBetter(at(900), null, now), isTrue);
    expect(isBetter(at(20), at(900), now), isTrue);
    expect(isBetter(at(900), at(20), now), isFalse);
    expect(isBetter(at(5, const Duration(minutes: 5)), null, now), isFalse, reason: 'remembered from elsewhere');
  });
}
