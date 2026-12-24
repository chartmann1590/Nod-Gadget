# Agent avatars — where they come from

The gadget shows the **real** Nod agents, with the avatars Nod itself uses.

How Nod avatars work (checked in the live source, 2026-12-23): a bot's
`avatar` field (`src/shared/bots.ts`) is one of — an emoji glyph, a
`clay:` procedural-avatar config, or an uploaded image at
`/api/artifacts/<uuid>`. Main Nod uses the clay `nod` character, whose
static image is `public/nod-character.png` in the Nod repo.

What the five live bots actually use — read from the running instance's
`bots` table on 2026-12-23:

| Agent | Example id | Avatar in Nod | Asset here |
|---|---|---|---|
| Nod (main) | — | `public/nod-character.png` | `avatar_nod.png` |
| PC Operator | pc-operator | 💻 emoji | `avatar_pc_operator.png` |
| Homelab | homelab | 🏠 emoji | `avatar_homelab.png` |
| Church | church | ⛪ emoji | `avatar_church.png` |
| Calls | calls | 📞 emoji | `avatar_calls.png` |
| Content | content | 📰 emoji | `avatar_content.png` |

`source/nod-character.png` is the original file copied from the Nod repo.
`tools/make_avatars.py` renders each emoji in colour (Segoe UI Emoji on
Windows) on a soft accent disc — the same way Nod's web UI presents the
glyph in a round tile — and emits:

- `avatars/avatar_<agent>.png` — 240×240, served by the bridge at
  `/api/gadget/avatars/<file>` (the gadget can fetch + cache these at
  pairing time), and
- `firmware/main/assets/avatar_<agent>.c` — 160×160 RGB565 LVGL images
  compiled into the firmware (talking screen at full size, selector rows
  scaled down by LVGL).

If you change a bot's name/avatar in Nod: update `bridge/src/agents.js`,
re-run `python tools/make_avatars.py`, rebuild. (Once the in-Nod module in
`nod-server/` is deployed, its `/api/gadget/agents` reads the bots table
live; the firmware's compiled-in images remain the offline fallback.)
