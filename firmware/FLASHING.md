# Flashing the Nod Gadget

## What you need

- The gadget and a **USB-C data cable** (charge-only cables won't work).
- The home PC, with this repo at `H:\Nod-Gadget` and ESP-IDF v5.5.7 at
  `H:\esp` (already installed).
- The board flashes over its native USB-Serial-JTAG (Type-C port on the
  case). No button dance is normally needed; if the port never appears,
  hold **BOOT**, tap **PWR/RST**, release BOOT — that forces download mode.

## The one command

```powershell
cd H:\Nod-Gadget\firmware
.\flash.ps1            # auto-detects the COM port
# or: .\flash.ps1 -Port COM7
# add -Monitor to watch the boot log afterwards
```

`flash.ps1` activates ESP-IDF, picks the USB/JTAG serial port (or takes
`-Port`), and runs `idf.py flash`, which writes the bootloader,
partition table and app at the right offsets from `firmware/build/`
(`bootloader.bin`, `partition_table.bin`, `nod_gadget.bin`).

## What you will see at first boot

1. The round screen lights up with the **Nod pairing screen** — it asks
   for the pairing code from the Nod Devices page (Devices → Add device).
2. Enter the pairing code. Wi-Fi comes from `main/nod_secrets.h` at build time.
3. After pairing: the home/clock face with the agent selector
   (Auto + the six Nod agents with their faces). Hold the **BOOT** side
   button to talk.

## If anything goes wrong

- Re-running `.\flash.ps1` is always safe — it just rewrites the same
  three images. A bad flash cannot brick this board; the ROM bootloader
  is in silicon and download mode (BOOT+PWR above) always works.
- Serial log: `.\flash.ps1 -Monitor`, or any terminal at 115200 baud.

