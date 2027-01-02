# Nod Gadget — 3D-Printed Charging Case (Dec 26, 2026)

Charles's call: skip the Qi surgery — a printed clamshell case the
gadget sleeps in, charged by a plain USB-C cable overnight.
**Everything is 3D printed, including the hinge and its pin.**

Built from the same vendor CAD as the fit work: the recess is the
gadget's real back profile (Ø36.00 plateau + measured dome blend),
the lid clears the real front profile. Case + gadget verified in the
model, and the hinge swing was collision-tested in CAD at 45/90/135/
180 degrees — **0.00 mm³ overlap at every angle.**

## The design

- **Base** — the gadget drops into a dome-matched cradle and sits
  recessed: 11.5 mm of its 15.05 mm inside the base, screen up.
  0.3 mm radial clearance on the rim. A relief groove inside the
  rim band (z 7.0–13.2) keeps the PWR/BOOT buttons from ever being
  pressed by the case.
- **USB-C** — a notch in the right wall lines up with the gadget's
  port (gadget sits with its port facing the notch; the plugged-in
  cable also stops the gadget rotating). Plug the cable in, drop
  the gadget in, close the lid. A channel under the case lets the
  cable route out from underneath in any direction.
- **Lid** — closes over the front with 0.6 mm clearance over the
  glass/front profile. Snap latch at the front: printed flex tab on
  the lid, catch pocket in the base.
- **Hinge** — five printed knuckles (3 base, 2 lid) on a printed
  pin (Ø3.8 pin in Ø4.6 bores, 0.4 mm running clearance, pin head
  captures it). No metal, no bought parts.
- Closed size: Ø60.4 mm × ~20 mm tall (plus hinge barrels at the
  back). Parts: base 12.6 cm³, lid 6.1 cm³ of plastic — a small,
  quick print.

## Files (docs/3d/)

- `case-base.stl`, `case-lid.stl`, `case-pin.stl` — print these
- `charging-case-assembly.step` — the closed case in CAD
- Renders: `docs/images/charging-case-closed.png`,
  `charging-case-open-gadget.png`, `charging-case-open-empty.png`,
  combined plate `charging-case-plates.png`

## Sliced and ready on the printer (Dec 26, 2026 — NOT started)

`nod-gadget-case.gcode` is loaded in the **nod-gadget-case** folder
on OctoPrint (the Da Vinci's Pi), all three parts on one 200x200
plate (base left, lid flipped roof-down right, pin across the back),
sliced with Charles's proven Da Vinci ABS profile
(`charles-abs-raft.ini`: 240 C nozzle / 100 C bed, 0.3 mm layers,
3-layer raft, 4 perimeters, 20% gyroid, his start/end code):
**2 h 14 m, 17.1 g ABS.** PrusaSlicer-format thumbnails (32x32 +
220x124, rendered from the plate) are embedded in the file — the
toolpaths were verified byte-identical with the thumbnails stripped
back out, and the thumbnail OctoPrint serves was MD5-checked against
the render. Plate bounds x 27.8–175.2, y 27.6–158.3 (raft included
in the margins). **The job is staged only; nothing has been
printed.**

Note: the Slicer Thumbnails plugin on the Pi was broken (crashed on
every upload — `octoprint.util.comm` never imported after an
OctoPrint update). Fixed Dec 26 with a one-line import patch
(backup: `__init__.py.bak-sakura-20261226` beside the plugin) and an
OctoPrint restart; extraction verified working on this file.

## Printing notes

- PETG or PLA, 0.4 nozzle, 0.2 layers. Base prints as modeled
  (bottom down). Lid prints flipped (roof on the bed). Pin prints
  lying on its side.
- No supports needed except possibly inside the hinge barrels —
  they're short horizontal tubes (Ø4.6 bore); most printers bridge
  them clean. If a barrel sags, a rolled bit of sandpaper on the
  pin cleans it.
- Fit is modeled at 0.3 mm clearance around the gadget. If your
  printer runs tight, print the base at 101% — but try as-is first.
- The latch is a standard printed snap; if it's stiff or loose
  after the first print, that's the one spot a light file pass
  tunes. Everything else is dimensioned off the CAD, not eyeballed.
