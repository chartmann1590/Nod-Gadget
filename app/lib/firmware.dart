import 'dart:convert';
import 'dart:typed_data';

import 'package:crypto/crypto.dart';

import 'link.dart';

const maxFirmware = 6 << 20; // one half of the gadget's flash

/// Checks that a file is complete, undamaged Nod Gadget firmware, and returns
/// its version. The layout is esp_image_header_t and esp_app_desc_t in ESP-IDF.
String checkFirmware(Uint8List file) {
  final data = ByteData.sublistView(file);
  if (file.length < 1024 || file[0] != 0xE9 || data.getUint32(32, Endian.little) != 0xABCD5432) {
    throw GadgetError('This is not a firmware file. Choose nod_gadget.bin.');
  }
  String text(int at) {
    final field = file.sublist(at, at + 32);
    final end = field.indexOf(0);
    return latin1.decode(end < 0 ? field : field.sublist(0, end));
  }

  if (data.getUint16(12, Endian.little) != 9 || text(80) != 'nod_gadget') {
    throw GadgetError('This firmware is for another device.');
  }
  if (file.length > maxFirmware) throw GadgetError('This firmware is too large for the gadget.');
  // The file ends with a SHA-256 of everything before it.
  final body = file.length - 32;
  final sum = sha256.convert(Uint8List.sublistView(file, 0, body)).bytes;
  var same = file[23] == 1;
  for (var i = 0; i < 32; i++) {
    same = same && sum[i] == file[body + i];
  }
  if (!same) throw GadgetError('This file is damaged or incomplete. Download it again.');
  return text(48);
}
