# Setting up Nod Gadget

From a bare board to talking to your own Nod. No programming needed.

1. [An address for Nod](#1-an-address-for-nod)
2. [Add the gadget to Nod](#2-add-the-gadget-to-nod)
3. [Install the firmware](#3-install-the-firmware)
4. [Connect the gadget](#4-connect-the-gadget)
5. [The phone app (optional)](#5-the-phone-app-optional)
6. [Updating](#6-updating)
7. [When something does not work](#7-when-something-does-not-work)

Prefer to have it done? Give [this prompt](AI-SETUP-PROMPT.md) to an AI agent
that can run commands on the computer that runs Nod.

**You need**

- A Waveshare ESP32-S3-Touch-AMOLED-1.75C and a USB **data** cable
- A self-hosted Nod server that runs from its source code with Docker
  ([Nod's guide](https://nod.n8n.io/docs/deploy/self-host/), "Build from
  source"). The desktop app cannot be extended this way.
- A voice provider set up in Nod, for understanding you and for speaking
- 2.4 GHz Wi-Fi. The gadget cannot see 5 GHz networks.

Running Nod from the ready-made bundle? You can move to the source version and
keep everything:

1. Make a backup with `sh backup.sh` in the bundle's folder.
2. Get the source: `git clone https://github.com/n8n-io/nod.git ~/nod`
3. Copy the bundle's `.env` to `~/nod/deployment/self-host/.env`. It holds the
   keys and the name of your data, so the source version continues with them.
   Never run both at the same time.

## 1. An address for Nod

The gadget needs a web address that leads to your Nod. Pick **one** row:

| Your situation | Do this |
|---|---|
| You open Nod at an `https://` address, also away from home | Nothing. Use that address. |
| Nod only works at home, and you want the easiest free way out | [Tailscale Funnel](#tailscale-funnel) |
| You own a domain | [Cloudflare Tunnel](#cloudflare-tunnel) |
| The gadget never leaves the house | [Home network only](#home-network-only) |

**Is that safe?** With Tailscale Funnel or Cloudflare Tunnel as described here,
the internet can only reach the gadget's part of Nod (`/api/gadget/`). Nod's
website, chats and settings are not served at that address. Each gadget has its
own key, which you can cancel under Devices in Nod. No ports are opened on your
router.

### Tailscale Funnel

Free, and no domain needed.

1. Install [Tailscale](https://tailscale.com/download) on the computer that runs
   Nod and sign in.
2. Run this on that computer (on Linux, put `sudo` in front):

   ```sh
   tailscale funnel --bg --https=8443 --set-path=/api/gadget http://127.0.0.1:4310/api/gadget
   ```

   If Nod uses another port than 4310, change it in the command. The first time,
   Tailscale may show a link to switch on Funnel. Open it, agree, and run the
   command again.
3. It prints an address such as
   `https://my-server.tail1234.ts.net:8443/api/gadget`. Your address is the part
   before `/api`: `https://my-server.tail1234.ts.net:8443`.

It keeps running after a restart. A new address can take ten minutes to work
everywhere. To stop: `tailscale funnel --https=8443 --set-path=/api/gadget off`.

### Cloudflare Tunnel

For a domain that is managed by Cloudflare. Free.

1. In the [Cloudflare dashboard](https://one.dash.cloudflare.com/), open
   **Networks**, then the tunnels page, and create a tunnel of the type
   **Cloudflared**.
2. Follow the instructions it shows to install the connector on the computer
   that runs Nod.
3. Add a public hostname (Cloudflare may call it a published application):
   - Subdomain and domain: for example `gadget` and `example.com`
   - Path: `^/api/gadget/`
   - Service: type `HTTP`, URL `localhost:4310`
4. Your address is `https://gadget.example.com`.

Do not put a Cloudflare Access login or a bot challenge on this address. The
gadget cannot answer those, and it has its own key.

### Home network only

1. Find the local address of the computer that runs Nod, for example
   `192.168.1.20`, and reserve it in your router so that it stays the same.
2. In Nod's `deployment/self-host/.env`, set `NOD_BIND_ADDRESS=0.0.0.0`.
3. Your address is `http://192.168.1.20:4310`.

This connection is not encrypted. Use it only on a network you trust.

## 2. Add the gadget to Nod

On the computer that runs Nod, open a terminal (on Windows, a WSL or Git Bash
window) and run these two lines. Replace `~/nod` with the folder of your Nod
source, and the address with yours from step 1:

```sh
git clone https://github.com/chartmann1590/Nod-Gadget.git
sh Nod-Gadget/nod-server/add-gadget.sh ~/nod https://nod.example.com
```

The script

- checks that the add-on fits your version of Nod, and changes nothing if not
- adds a **Devices** page and the gadget's part of the server
- puts the phone apps into Nod, so that you can download them from that page and
  the Android app can update itself
- writes your address into Nod's `.env` as `NOD_GADGET_URL` (the old file is
  kept as `.env.before-gadget`)
- rebuilds and restarts Nod, then tests the address

It leaves your chats, memory, keys and other settings alone. Nod is away for
less than a minute at the end, so wait until it is not working on something.

You are done when it says **Nod answers gadgets at** your address.

**Another address later?** Run the script again with the new one.
**Changed your mind?** `sh Nod-Gadget/nod-server/add-gadget.sh ~/nod --undo`

### By hand

The script does no more than this:

```sh
cd ~/nod
git apply --check /path/to/Nod-Gadget/nod-server/nod-gadget.patch
git apply /path/to/Nod-Gadget/nod-server/nod-gadget.patch
echo 'NOD_GADGET_URL=https://nod.example.com' >> deployment/self-host/.env
cd deployment/self-host
docker compose up -d --build --wait server
```

To check the result, open `https://nod.example.com/api/gadget/poll` (with your
address). `Device token required` is the right answer.

### If the add-on does not fit

The add-on fits **Nod 0.11.4** and Nod's source of **December 26, 2026** (commit
`390e9c1`). Nod changes quickly, and a later version, or your own changes, can
touch the same lines. An older Nod: update it first. A newer Nod, or your own
changes:

- use a version that it fits: `git checkout nod-v0.11.4` in the Nod folder.
  Only on a new server: do not take a Nod that has already run back to an older
  version, because its data may be newer; or
- see if this repository has a newer add-on: `git pull` in `Nod-Gadget`; or
- let Git merge it: `git apply --3way /path/to/nod-gadget.patch` in the Nod
  folder, and solve the places it marks. They are small: the new files stand on
  their own, and Nod's own files only get a few lines each; or
- give that job to an AI agent with [the prompt](AI-SETUP-PROMPT.md).

## 3. Install the firmware

1. On a computer, open <https://chartmann1590.github.io/Nod-Gadget/install/> in Chrome
   or Edge.
2. Plug the gadget in, press **Install**, and choose **USB JTAG/serial**.
3. Wait until it says that the installation is complete.

If the gadget does not show up, use another cable (many only charge). If that
does not help, hold the bottom button while you plug it in, and try again.

You can also [build it yourself](../firmware/README.md).

## 4. Connect the gadget

1. The gadget shows a QR code. Scan it with your phone's camera and join the
   network it offers. A setup page opens. If not, go to `http://192.168.4.1`.
   Your phone may warn that this network has no internet: stay connected.
2. **Wi-Fi:** pick your network and enter its password. You can add more
   networks, such as a phone hotspot set to 2.4 GHz. The gadget uses whichever
   is in range.
3. **Your Nod server:** enter your address from step 1. The page says **Found
   your Nod server** when it is right.
4. **Pair:** in Nod, open **Devices**, choose **Add device**, and enter the six
   digits. A code works once and for a few minutes.

Now hold the top button, say something, and let go.

To come back to this page: on the gadget, open Settings, then **Wi-Fi and
server**.

## 5. The phone app (optional)

The gadget does not need the app. It adds two things: control from your phone,
and internet for the gadget through your phone when there is no Wi-Fi. That
works over Bluetooth, so you do not have to switch on a hotspot.

**Android:** on your phone, open **Devices** in Nod, choose **Download for
Android**, and open the file. Android asks if you want to allow installing from
this source. The app is also in the
[latest release](https://github.com/chartmann1590/Nod-Gadget/releases/latest).

**iPhone:** Apple only lets you add apps from outside its store with your own
Apple ID, through a computer:

1. On a Windows PC or Mac, install [Sideloadly](https://sideloadly.io). Open
   **Devices** in Nod there and choose **Download for iPhone**.
2. Connect the iPhone with a cable and choose **Trust** on it.
3. Drop `nod-gadget.ipa` into Sideloadly, enter your Apple ID, and choose
   **Start**.
4. On the iPhone, open Settings, **General**, **VPN & Device Management**,
   choose your Apple ID, then **Trust**.
5. Open Settings, **Privacy & Security**, and switch on **Developer Mode**. The
   iPhone restarts.

With a free Apple ID, the app stops after 7 days. Sideloadly can renew it by
itself while the computer is on.

With a Mac and Xcode you can also build it yourself: `app/ios/Runner.xcworkspace`.

Then:

1. On the gadget, open Settings, then **Phone app**. A gadget that is still on
   its setup screen is ready as it is.
2. In the app, press **Find my gadget** and choose yours.
3. Type the PIN from the gadget's screen on your phone.
4. New gadget? Enter your Nod address and the six-digit code, as in step 4.
5. On Android, press **Allow** at "Let it run in the background". Without it,
   the phone may cut the gadget off when its screen is dark.

From then on they find each other by themselves. While the phone is near, the
gadget goes online through it and its Wi-Fi rests. That is because Wi-Fi and
Bluetooth share one radio in the gadget and get in each other's way. When the
phone leaves or has no internet, the gadget is back on Wi-Fi within seconds. At
home your phone is on Wi-Fi as well, so this uses no mobile data. To keep the
gadget on Wi-Fi, switch off **Share this phone's internet** in the app.

At the top of the gadget's screen you see how it is online: a Bluetooth sign with
**Phone**, or a Wi-Fi sign. On Android, a notification shows if the gadget is
connected for as long as the app runs.

**If you lose the gadget:** switch on **Save its last location** in the app and
allow location all the time. When the phone loses the gadget, the app saves where
the phone was at that moment and shows it with a button for the map. The phone
notices the loss up to half a minute late, and Bluetooth reaches a few rooms, so
look around that spot. The location stays on your phone.

**Show me the way** in the app helps you look:

- In Bluetooth reach, a ring fills up as you get closer. To see a direction, hold
  the phone flat against your chest and turn around once, slowly. Your body blocks
  the signal from behind, so the app can tell which side it is strongest on.
  Walls reflect the signal, so the arrow is a good guess and not exact.
- Out of reach, an arrow leads to the saved location and shows how far it is.

**Lock my gadget** in the app, or **Lock** under Devices in Nod, makes it useless to anyone else, such as when you leave
it somewhere. It then shows only "Locked": no talking, no tasks, no approvals, no
settings and no new phones, also after a restart. Ringing and **Find Me** still work.
Only a paired phone or your Nod can unlock it.

- The app locks it at once, in Bluetooth reach. Nod locks it from anywhere, as soon as
  the gadget is online: within seconds, or a minute or two when its screen has been off.
- **Remove** in Nod also lifts the lock once the gadget is online, because its key is
  gone then and it has to be paired again.
- The lock keeps people from using the gadget. It does not encrypt what is stored on it, so if it
  is stolen, remove it in Nod and change your Wi-Fi password.
- The app needs version 1.5.0 and firmware 1.3.1 or newer. Nod needs firmware 1.4.0 and
  the newest add-on ([Updating](#6-updating)), and shows the button once the gadget has both.

To save its battery, the gadget asks Nod for news only every 40 seconds or so once its
screen has been off for five minutes. **Find Me** in Nod can take a
minute or two to start. **Ring my gadget** in the app rings within seconds.

Good to know:

- Only phones that were paired with the PIN can connect, and new phones only
  while the gadget shows its Phone app or setup screen. To remove all phones:
  Settings, **Phone app**, **Forget phones**.
- The phone passes on encrypted data. It cannot read your messages or see the
  gadget's key.
- The app only connects the gadget to the Nod address you allowed on the phone,
  nothing else. If the address changes on the gadget, the app asks you again.
- On an iPhone, closing the app by swiping it away also ends the connection.

## 6. Updating

**The gadget:** in the app, open **Firmware**, then **Install**. You can also
choose a `nod_gadget.bin` that is on your phone. The app checks that it is
complete and made for this gadget before it sends it. Or use the installer page again and leave "Erase device" unticked. Settings and pairing
stay. With the app, a new version that cannot reach Nod is undone at the next
restart.

**The phone app:** it asks your Nod server for a newer version, and tells you with
a notification and a card when there is one. **About** shows the version you have
and a button to check now. On Android, press **Update**. On an iPhone, download the new
file from Nod and install it with Sideloadly like the first time; your settings
stay.

**Nod:** take the add-on out, update, and put it back:

```sh
sh Nod-Gadget/nod-server/add-gadget.sh ~/nod --undo
cd ~/nod && git pull && cd -
cd Nod-Gadget && git pull && cd ..
sh Nod-Gadget/nod-server/add-gadget.sh ~/nod
```

Your gadgets stay paired.

**Only the add-on:** `git pull` in the `Nod-Gadget` folder, then run the script again.
It replaces the older add-on by itself.

## 7. When something does not work

| What you see | What to do |
|---|---|
| **Network not found** | It must be 2.4 GHz. In a phone's hotspot settings, look for "2.4 GHz", "band" or "extend compatibility". |
| **Nothing answered at that address** | Open the address plus `/api/gadget/poll` in a browser with the phone's Wi-Fi off. You should see `Device token required`. If not, look at step 1 again. |
| **That server has no Nod gadget add-on** | Step 2 is not done, or the address leads to something else. |
| **This host is not permitted** in the browser | `NOD_GADGET_URL` in Nod's `.env` is not exactly the address you use, including any `:8443`. Run the script again with the right one. |
| **That address redirects** | Enter the final address, usually with `https://`. |
| **Wrong or expired code** | Make a new one under Devices > Add device. |
| **Voice transcription is not set up** | Set up a voice provider in Nod's settings. |
| It answers but does not speak | The same: speaking needs a voice provider. Check the volume too. |
| **weak USB power**, or the battery does not fill up | The port, hub or cable gives too little. Use a phone charger or a port on the computer itself. |
| It does not react at all | Hold the bottom button for two seconds to power off, then press the top button. |
| The app does not find the gadget | On the gadget, open Settings, then Phone app. Another phone that is connected keeps it hidden. |
| The app says it could not pair | Remove "Nod Gadget" from the phone's own Bluetooth list and try again. |

Lost it? In Nod under Devices, choose **Find Me**, or **Ring my gadget** in the
app. If it is gone for good, choose **Remove** in Nod: its key stops working
at once.
