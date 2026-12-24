# Pin check — Waveshare ESP32-S3-Touch-AMOLED-1.75C

Date: 2026-12-23. Scope: every pin/chip the Nod-Gadget firmware uses,
checked line by line against primary sources before the first flash.
**Nothing was flashed.** The firmware originally carried several pin
assignments from the **non-C ESP32-S3-Touch-AMOLED-1.75** (a different
board with the same chips on different pins) — those are the FIXED rows.

## Sources (primary first)

1. **Waveshare official BSP for this exact board** —
   `waveshare/esp32_s3_touch_amoled_1_75c` (ESP Component Registry),
   source in Waveshare's official `Waveshare-ESP32-components` GitHub
   repo, `bsp/esp32_s3_touch_amoled_1_75c/include/bsp/esp32_s3_touch_amoled_1_75c.h`
   and the matching `.c`. This is the pin authority used below.
2. **Official schematic** — `ESP32-S3-Touch-AMOLED-1.75C-schematic.pdf`
   in Waveshare's official board repo
   `github.com/waveshareteam/ESP32-S3-Touch-AMOLED-1.75C` (`hardware/schematic/`).
   Net labels read from the PDF (e.g. `GPIO1 → LCD_RESET`, `GPIO2 → TP_RESET`,
   `GPIO9 → I2S_SCLK`, `GPIO10 → I2S_ASDOUT`, `GPIO16 → I2S_MCLK`,
   `GPIO45 → I2S_LRCK`, `GPIO46 → PA_CTRL`, `QMI_INT1 → GPIO21`).
3. **Waveshare product docs** — https://docs.waveshare.com/ESP32-S3-Touch-AMOLED-1.75C
   (chip inventory: CO5300, CST9217, ES8311, ES7210, QMI8658, AXP2101,
   dual mic, PWR + BOOT side buttons, 32 MB flash, 466×466).
4. QMI8658 register map — QST QMI8658 datasheet (CTRL1 0x02, CTRL2 0x03,
   CTRL7 0x08, accel data at 0x35, ±4 g = 8192 LSB/g), cross-checked
   against two independent open drivers.
5. `esp_lcd_touch_cst9217` component header (I2C address 0x5A) and
   `esp_codec_dev` defaults (ES8311 / ES7210 default addresses), as
   resolved in `firmware/managed_components/` by the previous build.

## Verdict table

| Signal | Firmware (before → after) | Source value | Source | Verdict |
|---|---|---|---|---|
| Display controller | CO5300 via `esp_lcd_co5300` | CO5300 | Docs + BSP | OK |
| LCD QSPI CLK | GPIO38 | GPIO38 | BSP `BSP_LCD_PCLK`, schematic | OK |
| LCD QSPI D0–D3 | GPIO4/5/6/7 | GPIO4/5/6/7 | BSP, schematic | OK |
| LCD CS | GPIO12 | GPIO12 | BSP `BSP_LCD_CS` | OK |
| LCD RST | **GPIO39 → GPIO1** | GPIO1 | BSP `BSP_LCD_RST`; schematic `GPIO1 = LCD_RESET` | **FIXED** |
| LCD TE | not used (GPIO13 on board) | GPIO13 | Schematic `LCD_TE` | OK (unused) |
| Panel column gap | not set → `set_gap(6, 0)` | 6 px | BSP `bsp_display_new` | **FIXED** |
| Touch controller | CST9217 via `esp_lcd_touch_cst9217` | CST9217 | Docs + BSP | OK |
| Touch I2C address | 0x5A (component default) | 0x5A | Component header | OK |
| Touch RST | **GPIO40 → GPIO2** | GPIO2 | BSP `BSP_LCD_TOUCH_RST`; schematic `GPIO2 = TP_RESET` | **FIXED** |
| Touch INT | GPIO11 | GPIO11 | BSP `BSP_LCD_TOUCH_INT` | OK |
| I2C SDA | GPIO15 | GPIO15 | BSP `BSP_I2C_SDA`, schematic | OK |
| I2C SCL | GPIO14 | GPIO14 | BSP `BSP_I2C_SCL`, schematic | OK |
| Speaker codec | ES8311 | ES8311 → speaker (NS4150B amp) | Docs + BSP + schematic | OK |
| Mic ADC | **recorded via ES8311 → ES7210 added** | ES7210 = the board's dual mics | BSP `bsp_audio_codec_microphone_init`; docs | **FIXED** |
| I2S MCLK | GPIO16 | GPIO16 | BSP `BSP_I2S_MCLK`; schematic `I2S_MCLK` | OK |
| I2S BCLK | **GPIO41 → GPIO9** | GPIO9 | BSP `BSP_I2S_SCLK`; schematic `I2S_SCLK` | **FIXED** |
| I2S WS/LRCK | GPIO45 | GPIO45 | BSP `BSP_I2S_LCLK`; schematic `I2S_LRCK` | OK |
| I2S DOUT (ESP32→codec) | **GPIO42 → GPIO8** | GPIO8 | BSP `BSP_I2S_DOUT`; schematic (ES8311 DSDIN net) | **FIXED** |
| I2S DIN (ADC→ESP32) | **GPIO43 → GPIO10** | GPIO10 | BSP `BSP_I2S_DSIN`; schematic `I2S_ASDOUT` | **FIXED** |
| Speaker PA enable | GPIO46 | GPIO46 | BSP `BSP_POWER_AMP_IO`; schematic `PA_CTRL` | OK |
| PMIC | AXP2101 @ I2C 0x34, battery % reg 0xA4 | AXP2101 @ 0x34 | Docs + BSP examples; AXP2101 datasheet | OK |
| PMIC IRQ GPIO | not used | net `AXP_IRQ`, GPIO not confirmed | Schematic (net present, destination not legible in text extract) | **UNRESOLVED — not used by the firmware** (battery is polled over I2C) |
| IMU | QMI8658 @ I2C 0x6B | QMI8658 @ 0x6B (SA0 open) | Docs + schematic | OK |
| IMU INT1 | not used (GPIO21 on board) | GPIO21 | Schematic `QMI_INT1 → GPIO21` | OK (unused; firmware polls) |
| IMU configuration | **no init → CTRL1 0x60, CTRL2 ±4 g, CTRL7 accel on** | sensors are OFF at power-up; data at reg 0x35, ±4 g = 8192 LSB/g | QMI8658 datasheet | **FIXED** (pocket lock would have read a dead sensor) |
| PTT button | GPIO0, active low (= BOOT button) | BOOT key → GPIO0, active low | Schematic; docs ("BOOT button, programmable") | OK |
| PWR button | not used | wired to AXP2101 `PWRON`, not an ESP32 GPIO | Schematic; docs | OK (correctly unused) |
| RTC | not used | inside the AXP2101 | Docs/schematic (`VCC-RTC` is the AXP rail) | OK (unused) |
| Flash size | 32 MB (`sdkconfig.defaults`) | 32 MB per docs + factory image; schematic BOM prints a 16 MB part number (XM25QH128D) | Docs vs schematic — vendor sources conflict | OK per docs; conflict noted, see below |

## Counts

- **28 signals/items checked**
- **20 OK** (incl. 4 present-but-deliberately-unused: TE, IMU INT1, PWR button, RTC)
- **8 FIXED**: LCD RST, touch RST, I2S BCLK, I2S DOUT, I2S DIN, ES7210 mic
  path (chip split), panel gap, QMI8658 init sequence
- **1 UNRESOLVED**: AXP2101 IRQ GPIO — could not be confirmed from the
  primary sources; the firmware does not use it, so it does not block flashing.

## Notes

- The wrong values (LCD RST 39, touch RST 40, I2S on 41/42/43) match the
  **non-C 1.75** board exactly — that board's BSP puts LCD/touch reset on
  GPIO39/40. On the 1.75C those GPIOs are not the resets (schematic shows
  them only as test-point nets). This is why the check mattered.
- An official managed BSP for this exact board exists and is the better
  long-term foundation, but adopting it means moving the app to
  `esp_lv_adapter`/`esp_board_manager` — a rewrite, not a pin fix. The
  firmware instead uses the same standalone driver components the BSP
  wraps, now with BSP-verified pins and the BSP's ES8311-out / ES7210-in
  split. Recorded in `firmware/main/idf_component.yml` too.
- Flash-size conflict: Waveshare's docs, product page, their
  `sdkconfig.defaults` files and the ~33 MB factory image all say 32 MB;
  the schematic's flash part number decodes to 16 MB. The firmware keeps
  32 MB (also what the previous Muse firmware on the owner's actual unit
  used). If a future flash ever fails size checks, revisit this row first.
- UART0 (GPIO43/44) is the board's USB-serial/JTAG flashing path —
  note the old (wrong) I2S DIN on GPIO43 would have fought it.

## Build after fixes

- ESP-IDF: v5.5.7 (`H:\esp`, tools at `H:\esp\tools` — `IDF_TOOLS_PATH`
  must point there for `export.bat` to find its Python env)
- `idf.py build`: **exit 0** ("Project build complete", 2026-12-23)
- `nod_gadget.bin`: **2,017,920 bytes** (was 2,013,088 before the fixes;
  the growth is the ES7210 mic path), SHA-256
  `C5CD6D594E25641D4650152F0AFD146C170D2E4F683C2D9ADF86A66FE39CD02B`
- Flash layout (from the build's own esptool line): bootloader
  `build/bootloader/bootloader.bin` (22,000 B) @ 0x0, partition table
  `build/partition_table/partition-table.bin` (3,072 B) @ 0x8000,
  app @ 0x10000. Flash-ready via `firmware/flash.ps1` — see
  `firmware/FLASHING.md`. **Not flashed.**
