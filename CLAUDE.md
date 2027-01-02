# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## This branch

`play` holds only the Google Play version of the phone app: ads, an in-app guide, and no self-updating. Never merge it into `main`; merge `main` into it. `play/RELEASE.md` says what differs and which rules must stay true. The firmware, add-on and website here are copies; change them on `main`.

## What this is

A push-to-talk remote for Nod, a self-hosted assistant server, on a Waveshare ESP32-S3-Touch-AMOLED-1.75C (round 466x466).

- `firmware/`: ESP-IDF v5.5.7 project (C, LVGL 9, NimBLE).
- `app/`: phone app (Flutter, Android and iPhone). Settings, firmware updates and internet for the gadget over Bluetooth.
- `nod-server/`: the add-on for a Nod source tree. `add-gadget.sh` applies `nod-gadget.patch` and downloads the phone apps; `src/` mirrors the add-on's main files for reading. Editing here deploys nothing. After changing the add-on in a Nod tree, regenerate the patch and the mirror together.
- `web/`: the website and browser installer on GitHub Pages. `python web/build.py OUT` (needs `markdown`) builds it from `web/pages/`, the tutorials from `web/pages/tutorials/`, and the guide from `docs/SETUP.md`; it fails on broken internal links. Serve OUT's parent with OUT named `Nod-Gadget`. Keep `privacy.md` and `privacy-play.md` (the Google Play app) true when the app, firmware or add-on starts storing or sending something new.
- `bridge/`: superseded standalone backend; protocol reference and tests only.
- Branch `play` (on the owner's PC also the worktree `H:\Nod-Gadget-play`): the Google Play version of the phone app, with ads and an in-app guide. Merge `main` into it, never the other way; read its `play/RELEASE.md` first.
- `tools/`: generate the avatars and app icons (need Pillow), and the tutorial pictures (`tutorial_art.py`, needs Chrome). Don't hand-edit `firmware/main/assets/avatar_*.c`.

`docs/SETUP.md` is the user guide. On the owner's PC, `docs/HANDOFF.md` and `PROGRESS.md` hold private operations notes and history; parts are older than the current firmware.

## Commands

Firmware, from `firmware/` in cmd.exe on the owner's PC (no unit tests):

```
set IDF_TOOLS_PATH=H:\esp\tools&& call H:\esp\esp-idf\export.bat
idf.py -B build_final build
```

App, from `app/`:

```
flutter analyze
flutter test
flutter test test/place_test.dart    # single file
flutter test --update-goldens --dart-define=shots=true    # also draws every screen into test/shots/
flutter build apk --release --target-platform android-arm,android-arm64
```

Bridge, from `bridge/`: `npm test`.

- `sdkconfig` is generated. Put changes in `sdkconfig.defaults`; they don't override an existing `sdkconfig`, so regenerate it (`idf.py set-target esp32s3`).
- **Flashing writes to the physical device: only do it when the owner says so.**
- The gadget can be controlled over USB (`CONFIG_NOD_USB_CONTROL`, on by default; the owner wants it in releases). The serial console (115200) takes commands: `tap X Y`, `hold X Y MS`, `ask TEXT`, `wake`, `lock`, `info`, `shot`, `wifi NAME<tab>PASSWORD`.

## Versions and releases

- Firmware: `NOD_FIRMWARE_VERSION` in `nod_api.h`. App: `pubspec.yaml` and `appVersion` in `gadget.dart` (a test compares them); raise the number after the `+` too, or Android refuses the update.
- Pushing tag `vX.Y.Z`, equal to the firmware version, makes the workflow publish a release (firmware, APK, unsigned IPA, `version.json`) and the installer page. The APK is signed with the secrets `ANDROID_KEYSTORE` and `ANDROID_KEYSTORE_PASSWORD`; another key cannot update installed apps.
- The app learns about new versions from its Nod server (`/api/gadget/app`), which serves `public/gadget-app/` baked into the image.

## Private data

This repo is public. The firmware contains no server, Wi-Fi or bot ids: all of it is set up on the device and kept in NVS. Keep hostnames, IPs, device ids and network names out of tracked files, and never force-add ignored files.

## Architecture

- **Pairing:** a six-digit code becomes a bearer token in NVS namespace `nodgadget`; the server stores only its hash.
- **Server to gadget** is poll-only: `/api/gadget/poll` returns commands, approvals, tasks, agents and the selected agent. Commands must be acked or they come again.
- **Voice turn:** upload, `202` with the turn id and transcript, follow `/api/gadget/turns/:id`, then play the reply audio (IMA ADPCM). Turns often take over a minute.
- **Tasks** (`main.c`): `sync` polls, `voice` runs turns, `button`/`bottom` handle the buttons. Each owns its own `nod_conn_t`. LVGL calls outside the LVGL task need `lvgl_port_lock`.
- **Internet through the phone:** `ble.c` tunnels raw TCP to the app over BLE, TLS still ends in the gadget. The app connects only to the server address approved on the phone (`_mayConnect` in `gadget.dart`).
- **One radio at a time:** Wi-Fi and Bluetooth share a radio and starve each other. With a phone near that shares its internet, Wi-Fi rests (`nod_phone_works()`, `ble_near()`); otherwise Wi-Fi is used and Bluetooth advertises rarely.
- **Battery:** in pocket mode without a USB cable the chip sleeps between tasks (`ui_save_power`, `board_power_save`), and after five minutes Wi-Fi is off between polls (`net_nap`). A Wi-Fi radio that is only "resting" still keeps the chip awake. Never save power on a cable: it kills the USB console. To measure, time `esp_light_sleep_start` itself (linker `--wrap`): the sleep share in `esp_pm_dump_locks` is far too low with two cores.
- **Find Me must always work:** the sync task may not block for long, the gadget restarts itself when stuck (`restart_if_stuck`), and when Nod cannot be reached it moves to another access point with the same name (`net_unreachable`): the strongest one can be broken.
- **Owner's lock** (`g_settings.owner_lock`, set by the app over BLE or by a `lock`/`unlock` command from Nod, kept in NVS) is not pocket mode (`ui_locked`). Change screens only through `show()` in `ui.c`, which keeps the lock screen up. Forgetting the pairing lifts it: removing the gadget in Nod is the way back in without the phone.
- **LVGL drawing** (`lv_refr_now`) needs a big stack: only from LVGL's own task, see `light_up`.
- **Only bonded phones** are asked for security, and strangers are disconnected unless the Phone app page is open. Anything else causes pairing popups on nearby phones.
- **App in the background:** on Android the Flutter engine belongs to `GadgetApp`, kept alive by the foreground service `RelayService`; the activity only shows it.

## Hardware constraints

- Internal RAM is scarce. Large buffers and most task stacks go in PSRAM, but a task that writes flash (NVS, OTA) needs an internal stack.
- The CST9217 touch config needs an explicit `scl_speed_hz`, or the display init crash-loops.
- Speaker (ES8311) and microphones (ES7210) are separate codecs on a shared I2S bus.
- Pins are in `board.h`, audited in `docs/PIN-CHECK.md`. The non-C 1.75 board is wired differently.
- With Bluetooth on, `WIFI_PS_NONE` is forbidden; `net.c` holds a force-wakeup lock instead.

## The owner's Nod server

Its tree carries uncommitted local patches: never `git reset`, `checkout` or `stash` there, and back up files before editing. Run no other containers on that machine.
