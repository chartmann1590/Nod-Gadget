# Wireless charging for the Nod Gadget — parts + wiring plan

Goal: charge the Waveshare ESP32-S3-Touch-AMOLED-1.75C by dropping it on
a standard Qi pad. The board has NO wireless charging built in — charging
is USB-C into the AXP2101 PMIC, which charges the 3.7 V cell on the
MX1.25 connector. This mod adds a Qi receiver whose 5 V output feeds the
same VBUS line the USB-C port feeds, so the AXP2101 charges the battery
exactly as if the cable were plugged in. No firmware change.

## The two traps

1. **The case is CNC aluminum.** Qi is a magnetic field; a coil inside
   the case barely couples and mostly heats the case. The coil MUST sit
   outside the metal — this plan sticks it on the back cover.
2. **Most cheap "wireless charging modules" are not Qi.** The common
   XKT-3168/XKT-412 pairs are a proprietary always-on resonant link: a
   Qi pad will not power that receiver (the pad pings, gets no Qi
   answer, and stops), and that transmitter won't charge Qi devices.
   If you want to use normal Qi pads (or a MagSafe puck), the receiver
   must be a real Qi receiver — the BQ51013B-based module below. (The
   XKT pair only makes sense if you also build its matched transmitter
   into a custom dock.)

## Parts

| # | Part | Spec | Notes |
|---|------|------|-------|
| 1 | Adafruit Universal Qi Wireless Receiver Module (PID 1901) | Regulated 5 V / 500 mA out, solder pads V+ and GND. Coil 41 x 29 mm on a 48 x 32 mm ferrite shield sticker; driver PCB 19 x 12 mm. (Adafruit has revised the receiver IC over the years — BQ51013B originally, current DigiKey stock lists an IP6833; all revisions are true Qi receivers with the same 5 V/500 mA solder-terminal output.) | **In stock at DigiKey, $14.95** (checked Dec 26, 2026): https://www.digikey.com/en/products/detail/adafruit-industries-llc/1901/5629432 — out of stock at Adafruit itself. This is THE part; substitutes must be true-Qi receiver boards with solderable 5 V output |
| 2 | Any standard Qi transmitter pad — specced: Anker 313 Wireless Charger (Pad), A2503 | 5 W mode is what the receiver uses; USB-powered | **$18.99 at Anker** (checked Dec 26, 2026): https://www.anker.com/products/a2503 — any other standard Qi pad works too, and a MagSafe puck works as a plain Qi source, just without magnetic snap (see step 5 note) |
| 3 | SS14 (or 1N5819) Schottky diode, 1 pc | 1 A, 40 V | Recommended, in series with the receiver's V+ line: isolates the receiver from the USB port so the pad and a plugged-in cable never fight, and the pad can't back-feed out the USB-C port. Costs ~0.3 V — VBUS sees ~4.7 V, which the AXP2101 charges from happily. **$0.44 at DigiKey**, same order as the receiver: https://www.digikey.com/en/products/detail/onsemi/SS14/965474 |
| — | Bench consumables | 30 AWG silicone wire (red/black), Kapton tape, thin double-sided adhesive tape, heat shrink | No buy link — standard bench stock |

## Fit check — from the vendor, the FCC, and the real device (Dec 26)

What each source actually says — checked, not guessed:

- **Waveshare's official dimension drawing** (read in full): it
  dimensions exactly four things — case **Ø55.00 mm**, glass
  Ø48.96 mm, display area Ø43.76 mm, thickness **15.05 mm**. Front
  and side renders only. **The back is not dimensioned anywhere in
  it**; the side render shows a flat center plateau with the rim
  doming away around it.
- **FCC: there is NO FCC filing for this device.** Waveshare's FCC
  grantee code is 2BHC7 (Shenzhen Waveshare Electronics); their
  complete FCC ID list is two products (a LoRa HAT and an NFC
  e-paper module). The 1.75C's radio approval rides on the Espressif
  ESP32-S3 module grant, which covers the bare module — so no FCC
  internal photos or case dimensions exist for it.
- **Waveshare docs "Mechanical Files"** — the vendor 2D+3D package
  (`ESP32-S3-Touch-AMOLED-1.75C-2D3D.zip`, files.waveshare.net;
  copies in `docs/vendor/`). **This settles it.** The 2D DXF is true
  CAD geometry, and three independent reads of it agree exactly:
  the back view's plateau circle is **Ø36.00 mm**; the bottom side
  view's flat segment measures 35.90 mm; the left side view's flat
  segment measures **36.00 mm**. The back profile (drop below the
  plateau plane vs radius from center, from the same CAD): r18 →
  0 mm (plateau edge), r19 → 0.09, r23 → ~1.65, r25 → ~3.2,
  r27 → ~7.6 (rim blend into the side wall). (The package's STEP
  file is the bare board assembly only — Ø53.8 x 10.07 mm, no case —
  so the case numbers come from the DXF.)
- **Charles's photos of the real unit**: the back DOES have a real
  machined flat plateau in the center (he was right; an earlier
  version of this doc called the whole back a dome — wrong). Photo
  measurement read ~Ø37–40 mm — close to, but not as good as, the
  CAD's exact Ø36.00.

| Piece | Size | Against the real back |
|---|---|---|
| Adafruit 1901 shield sticker | 48 x 32 mm, corner-to-corner 57.7 mm | **Way too big** — overhangs the Ø55 outline AND the plateau. Trim to the plateau: a Ø36 circle (or 36 mm octagon) |
| Adafruit 1901 coil itself | 41 x 29 mm, corner-to-corner ~50 mm (corner radius 25.0 mm) | **Bigger than the Ø36 plateau.** Centered on the plateau, its long edges (at r=20.5) hang ~0.5 mm off the metal and its corners (r=25) ~3.2 mm off. Electrically it still couples while it stays flat (the coil plane is what faces the pad), but only the Ø36 center is bonded — the overhang is unsupported, flexes, and peels. Not a proper fit without the seat (option B). What fits the plateau outright: a coil ≤ Ø34 round or ≤ 34 x 29 mm — but small-coil true-Qi receivers are OEM/bulk parts (30x30 coils exist, MOQ 100+); no mainstream single-unit retail module has one |
| Adafruit 1901 driver PCB | 19 x 12 x 1.3 mm | Fine — goes inside the case (see Placement); test-fit against the battery before soldering |

### Mounting options, given the dome

- **A. Smaller coil (≤ Ø38 mm round, or ≤ 38 x 29 mm)** that fits
  inside the flat center. Sits properly; smaller coupling area, and
  small-coil true-Qi receivers are uncommon parts.
- **B. Printed seat (RECOMMENDED — and now modeled in real 3D).**
  A thin 3D-printed saddle: underside matched to the CAD back
  profile (flat Ø36 center, then the measured blend: 0.09 mm at
  r19, ~1.65 at r23, ~3.2 at r25), top side flat for the 41 x 29
  coil + shield trimmed to match. **The seat is already designed**:
  `docs/3d/qi-seat.stl` (43.5 x 31.4 x 2.7 mm — the boolean followed
  the real dome, so it is ~1.6 mm thick over the plateau and ~2.7 mm
  at its skirt edge). Coil ends up fully supported, dead flat, and
  still touching the pad (the seat adds thickness behind the coil,
  not between coil and pad). Gadget also stops rocking on its back.
  Print in PETG/TPU; bond with the same double-sided tape as the
  shield. Full models: `docs/3d/gadget-case.step` (case revolved
  from the DXF profile, verified Ø55.00 x 15.05 in the model) and
  `docs/3d/gadget-with-qi-seat-coil.step` (assembly). Renders:
  `images/wireless-charging-3d-plates.png`,
  `images/wireless-charging-3d-assembled.png`,
  `images/wireless-charging-3d-exploded.png`.
- **C. Bend the flex coil over the dome and tape the edges.** The
  ferrite sheet can crack when bent, coupling stays uneven, edges
  peel. Not recommended.

With option B, the trim step still applies to the shield sticker
(octagon ~Ø46 to match the seat). With option A, trim the shield to
the coil.

Alternative module with the same footprint class: the generic
BQ51013 "mini" receiver boards (Aideepen etc.) — coil ~41 x 28.5 mm,
electronics ~25 x 14 mm on a ~98 mm lead, 5 V/1 A out. Same dome
problem for their coil; the longer lead makes the inside PCB
placement easier.

## Placement (Charles's call, Dec 26)

- **Coil: OUTSIDE** the case, stuck on the back cover.
- **Receiver PCB: INSIDE** the case. It's 19 x 12 x 1.3 mm — small
  enough to Kapton-tape to the inside face of the back cover or on top
  of the battery. Check clearance before closing: if it fouls the
  battery or the speaker, the inside of the back cover is the spot.
  Only the coil's two thin leads cross the case wall.

## Wiring

```
Qi coil (outside back cover, shield sticker against the case, coil out)
   |  (coil leads pass through the back-cover seam / edge notch)
receiver PCB (INSIDE the case, Kapton-taped down)
   |  V+ ----[SS14 diode, band toward the board]----> VBUS pad at USB-C connector
   |  GND ------------------------------------------> GND (USB-C shell tab or any GND pad)
```

- Solder V+ (through the diode) to the **VBUS net at the USB-C
  connector** — the connector's VBUS pins, or follow the VBUS trace to
  its first pad/via. Solder GND to the connector's shell tab (largest,
  easiest pad on the board) or any ground pad.
- **Verify before powering the coil:** with a USB cable plugged in,
  meter continuity from the USB-C VBUS pin to your solder point, and
  confirm 5 V there. Meter the receiver on a pad by itself first too:
  4.8–5.2 V across V+/GND before it's connected to the board.
- Never connect the receiver output to the battery connector or the
  battery side of the AXP2101. VBUS is the only correct entry point —
  the AXP2101 does the actual battery charging.

## Assembly

1. Open the back cover (Waveshare has a battery-install video showing
   the cover screws). Unplug the battery while soldering.
2. Stick the receiver's shield sticker + coil centered on the OUTSIDE
   of the back cover. Center matters: the pad's coil has to line up
   with it — the gadget charges lying on its BACK (screen up), coil
   against the pad. The outside stack is just the 0.5 mm coil sticker,
   so it sits nearly flat.
3. Kapton-tape the receiver PCB INSIDE the case (inside face of the
   back cover, or on top of the battery if clearance allows — test-fit
   the cover before soldering anything). The diode goes right at the
   PCB's V+ pad.
4. The coil's two leads pass from the outside coil to the inside PCB
   through the back-cover seam at the cover's edge. The seam may pinch
   them — a ~1.5 mm notch filed in the cover's edge lip gives a clean,
   strain-free pass. (Fallback: two 1 mm holes drilled in the back
   cover near the edge.) Then run 30 AWG from the PCB to the USB-C
   connector inside, leaving slack so the cover can come off again.
5. Optional alignment aid: the gadget's back is ~57 mm across — a
   standard MagSafe magnet ring (~56 mm OD) is the size of the whole
   back, so skip the ring. Just center the coil on the pad's mark.
6. Reconnect the battery, close up, meter VBUS on the pad before the
   first full charge.

## Expectations

- 5 V / 500 mA max from the receiver: the ~500 mAh cell charges in
  roughly 1.5–2 h wirelessly. This is an overnight / on-the-desk mod,
  not a fast charge.
- One power source at a time as a habit (pad OR cable), diode or not.
- The Nod firmware already reports battery % over heartbeat, so charge
  state is visible on the Devices page with no changes.
