# Nod Gadget

Turns a Waveshare **ESP32-S3-Touch-AMOLED-1.75C** (round 466x466 AMOLED,
dual mics, speaker, side button) into a voice remote for a self-hosted
**Nod** server: hold-to-talk with spoken and captioned replies, an agent
selector, approval cards, a task list, Find Me and a pocket lock.

**Status:** work in progress. It runs on hardware and pairs, polls and
reports in, but touch input is unreliable and the firmware is due a rewrite.

## Layout

- `firmware/`: ESP-IDF v5.5.7 project (C, LVGL 9)
- `nod-server/`: the gadget module and Devices page added to a customized Nod
  server. Reference copy, not a drop-in for stock Nod.
- `bridge/`: standalone reference implementation of the protocol, with tests
- `avatars/`, `tools/`: agent avatars and the script that generates them

## Build

1. Copy `firmware/main/nod_secrets.example.h` to
   `firmware/main/nod_secrets.h` and fill in your server URL, Wi-Fi and bot
   ids. That file is gitignored. Built binaries contain these values, so
   don't share them.
2. With ESP-IDF v5.5.7 active, in `firmware/`: `idf.py set-target esp32s3`,
   then `idf.py build`.
3. Flash with `idf.py -p COMx flash monitor` (see `firmware/FLASHING.md`).
4. In Nod, open Devices, choose Add device, and type the 6-digit code on the
   gadget.

The gadget can't run a VPN client, so your server must be reachable from its
network. If you expose it publicly, forward only `/api/gadget/*`.

Bridge tests: `cd bridge && npm test`.
