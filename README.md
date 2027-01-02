# Nod Gadget

**[Website](https://chartmann1590.github.io/Nod-Gadget/)** | [Tutorials](https://chartmann1590.github.io/Nod-Gadget/tutorials/) | [Setup guide](https://chartmann1590.github.io/Nod-Gadget/guide/) | [FAQ](https://chartmann1590.github.io/Nod-Gadget/faq/)

A pocket voice remote for your own [Nod](https://github.com/n8n-io/nod)
server. Hold the top button, talk, let go. Nod's answer appears on the round
screen and is read out loud.

It runs on the Waveshare **ESP32-S3-Touch-AMOLED-1.75C**. Other boards,
including the 1.75 without the C, are wired differently and will not work.

- Talk to Nod or to one of your bots, and see what you said and what it answers
- Approve or deny what Nod asks permission for (it respects Nod's auto-approve)
- See your tasks and schedules, and what Nod is waiting to hear from you
- Find it again: ring it from Nod or your phone, or let the phone app show you the way
- Lock it from your phone or from Nod, so nobody else can use it until you unlock it
- Pocket mode: with the screen off, touch is off too and only the top button wakes it.
  The gadget sleeps between checks to save its battery
- Online over Wi-Fi, or over Bluetooth through a phone app
- No account and no cloud of ours: the gadget talks to your server only

## Set it up

You need a self-hosted Nod server that runs from its source code, the gadget,
and a USB data cable. **[The setup guide](docs/SETUP.md) explains every step**, and the
[tutorials](https://chartmann1590.github.io/Nod-Gadget/tutorials/) show it with pictures.
In short:

### 1. Give Nod an address the gadget can reach

Skip this if you already open Nod at an `https://` address from outside your
home. Otherwise the guide shows two free ways to make one.

### 2. Add the gadget to your Nod server

On the computer that runs Nod, with your own folder and address:

```sh
git clone https://github.com/chartmann1590/Nod-Gadget.git
sh Nod-Gadget/nod-server/add-gadget.sh ~/nod https://nod.example.com
```

It fits Nod 0.11.4 and Nod's source of December 26, 2026. If yours is different and
does not match, the script says so and changes nothing.

### 3. Install the firmware

Open **[the installer page](https://chartmann1590.github.io/Nod-Gadget/install/)** in
Chrome or Edge on a computer, plug the gadget in, and press Install.

### 4. Connect it

Scan the code on the gadget's screen with your phone. On the page that opens,
pick your Wi-Fi, then enter your Nod address and the six-digit code from
**Devices > Add device** in Nod. That's it.

**Prefer to let an AI do it?** Give [this prompt](docs/AI-SETUP-PROMPT.md) to
Claude Code or another agent that can run commands on your Nod computer.

## Buttons

| Button | Press | Hold |
|---|---|---|
| Top | Turn the screen on | Talk; let go to send |
| Bottom | Turn the screen off | Power off, even when something hangs |

You can also hold the picture on the screen to talk. Volume, brightness, Wi-Fi
and everything else are in Settings on the gadget.

## Phone app

Optional. The app in [`app/`](app) (Android and iPhone, built with Flutter)
connects over Bluetooth. It shows the gadget's battery and status, changes its
settings, updates its firmware, and lends it the phone's internet, so that it
works away from Wi-Fi without a hotspot.

**Show me the way** in the app helps you find a lost gadget. In Bluetooth reach, a
ring fills up as you get closer, and after you turn around once an arrow shows the
likely direction. Out of reach, it leads you to where your phone last had it, if you
switched on saving that place.

The gadget's connection to Nod is encrypted from end to end, so the
app cannot read your messages. See
[the guide](docs/SETUP.md#5-the-phone-app-optional).

## For developers

| Folder | What it is |
|---|---|
| `firmware/` | The gadget: ESP-IDF 5.5.7, C, LVGL 9. See [firmware/README.md](firmware/README.md) |
| `app/` | The phone app: Flutter |
| `nod-server/` | The add-on for Nod: a patch and its installer |
| `web/` | The website with the installer: `python web/build.py OUT` |
| `bridge/` | The original stand-alone test server for the protocol, kept as a reference |

Pushing a tag such as `v1.0.0` builds the firmware and app, publishes them as a
release, and updates the website, which every push to `web/` or the guide does too.

## License

[MIT](LICENSE). Nod's own code in `nod-server/nod-gadget.patch`, and its
character and logo in `avatars/`, belong to Nod and stay under its
[Apache License 2.0](https://github.com/n8n-io/nod/blob/main/LICENSE). The
website's fonts, Unbounded and Figtree, are under the SIL Open Font License.
