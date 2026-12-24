# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## What this is

Firmware that turns a Waveshare ESP32-S3-Touch-AMOLED-1.75C (round 466x466) into a push-to-talk remote for Nod, a self-hosted assistant server, plus copies of the server-side module it talks to.

- `firmware/`: ESP-IDF v5.5.7 project (C, LVGL 9). The active code.
- `nod-server/`: **mirror** (only the gadget module and Devices page are tracked) of files and patches applied to the real Nod source tree on the Mac mini. Editing here deploys nothing, and the mirror can lag: the live server has `/api/gadget/screenshot` routes that this copy of `gadget.ts` lacks.
- `bridge/`: superseded standalone backend (Node, zero deps). Protocol reference and test suite only; do not run it in production.
- `tools/make_avatars.py`: generates `avatars/*.png` and `firmware/main/assets/avatar_*.c` (needs Pillow). Don't hand-edit the generated `.c` files.

Read `docs/HANDOFF.md` first for current state, open bugs (notably touch input, §9) and server/tunnel operations. `PROGRESS.md` is the chronological log with evidence. Where docs and code disagree on endpoints, trust `nod_api.c` and `gadget.ts`.

## Commands

Bridge tests (from `bridge/`, Node >= 20):

```
npm test
node --test --test-name-pattern="pairing flow" test/bridge.test.js   # single test
```

Firmware build (from `firmware/`, in cmd.exe; there are no firmware unit tests or linter):

```
set IDF_TOOLS_PATH=H:\esp\tools&& call H:\esp\esp-idf\export.bat
idf.py build
```

- A cold build takes about 14 min, incremental 2-3 min.
- `sdkconfig` is generated and gitignored. Put config changes in `sdkconfig.defaults`; they don't override values already in an existing `sdkconfig`, so regenerate it (`idf.py set-target esp32s3`).
- **Flashing writes to the physical device: only do it when the owner says so.** `flash.ps1 [-Port COMx] [-Monitor]` flashes from `build/`. The local `ng-*.ps1` scripts are obsolete: they inject credentials into `nod_config.h`, which no longer holds any.
- The device's serial console runs at 115200.

## Credentials

This repo is public. Server URL, Wi-Fi and bot ids live only in `firmware/main/nod_secrets.h` (gitignored; template in `nod_secrets.example.h`). Built binaries contain them. `PROGRESS.md`, `docs/HANDOFF.md`, `docs/REMOTE-ACCESS.md`, screenshots and most of `nod-server/` exist only on the home PC and are gitignored on purpose: never force-add them, and keep hostnames, IPs, device ids and network names out of tracked files.

## Firmware architecture

`main.c` ties together three layers: `ui.c` (LVGL screens), `nod_api.c` (NVS settings, Wi-Fi, HTTPS/JSON client) and `board.c`/`audio.c` (hardware).

- **Event flow:** LVGL callbacks and the PTT button task never do network or audio work. They emit a `ui_event_t` into a queue consumed by `net_task`, which handles voice turns, pairing, approvals and acks, and also polls every 5 s and sends a heartbeat every 30 s. It is one sequential task, so a voice turn blocks polling.
- **LVGL locking:** any LVGL call from outside the LVGL task must be wrapped in `lvgl_port_lock`/`lvgl_port_unlock`. Most `ui_*` functions do this internally.
- **Server-to-device** traffic is poll-only: `/api/gadget/poll` returns commands (`find_me`, `screenshot`), approvals, tasks and the selected agent. Commands must be acked or they are delivered again; a failed find-me ack is retried on later polls.
- **Voice turn:** WAV to `/api/gadget/voice`, reply JSON (text, answering agent, `audioUrl`), show captions, download and play the WAV.
- **Auth:** pairing exchanges a 6-digit code for a bearer token kept in NVS namespace `nodgadget`; the server stores only its hash. The server URL is in NVS too, so changing `NOD_SERVER_URL` doesn't affect a device that has already saved settings.
- **Agents** are a hard-coded table in `nod_api.c`, with ids from `nod_secrets.h` (the bridge uses placeholder ids). Adding one also means updating `NOD_AGENT_COUNT` and the avatar assets.
- Protocol changes touch `nod_api.c`, the live `gadget.ts` on the mini and its mirror here. New server routes also need checking against the session-guard exemptions in `access.ts`. The public tunnel forwards only `/api/gadget/*`.

## Hardware constraints learned the hard way

- Internal RAM is scarce. Large buffers go in PSRAM (`heap_caps_malloc(..., MALLOC_CAP_SPIRAM)`), and TLS certificate verification fails without `CONFIG_MBEDTLS_EXTERNAL_MEM_ALLOC=y`.
- `net_task` carries TLS on its 16 KB stack; keep large structs static (the poll result is about 4.5 KB).
- The CST9217 touch config needs an explicit `scl_speed_hz`, or the display init crash-loops.
- Speaker (ES8311) and microphones (ES7210) are separate codecs on a shared I2S bus.
- All pins are in `board.h`, audited in `docs/PIN-CHECK.md`. The non-C 1.75 board has different pins, so don't copy from its examples.

## Nod server tree (Mac mini)

It carries uncommitted local patches: never `git reset`, `checkout` or `stash` there, and back up files before editing. See `docs/HANDOFF.md` §4 and `nod-server/APPLY.md`.
