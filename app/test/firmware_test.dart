import 'dart:convert';
import 'dart:io';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';
import 'package:flutter_test/flutter_test.dart';
import 'package:nod_gadget/firmware.dart';
import 'package:nod_gadget/link.dart';

Uint8List make({String project = 'nod_gadget', int chip = 9}) {
  final body = Uint8List(4064);
  body[0] = 0xE9;
  body[12] = chip;
  body[23] = 1;
  ByteData.sublistView(body).setUint32(32, 0xABCD5432, Endian.little);
  body.setAll(48, ascii.encode('1.2.3'));
  body.setAll(80, ascii.encode(project));
  return Uint8List.fromList([...body, ...sha256.convert(body).bytes]);
}

void main() {
  Matcher refuses(String why) => throwsA(isA<GadgetError>().having((e) => '$e', 'text', contains(why)));

  test('good firmware', () => expect(checkFirmware(make()), '1.2.3'));
  test('something else', () {
    expect(() => checkFirmware(Uint8List(10)), refuses('not a firmware'));
    expect(() => checkFirmware(Uint8List(5000)), refuses('not a firmware'));
    expect(() => checkFirmware(make(project: 'blink')), refuses('another device'));
    expect(() => checkFirmware(make(chip: 5)), refuses('another device'));
  });
  test('damaged or cut short', () {
    expect(() => checkFirmware(make()..[2000] ^= 1), refuses('damaged'));
    expect(() => checkFirmware(make().sublist(0, 3000)), refuses('damaged'));
  });

  const built = String.fromEnvironment('firmware'); // a real build, when given
  test('real firmware', () => expect(checkFirmware(File(built).readAsBytesSync()), isNotEmpty), skip: built.isEmpty);
}
