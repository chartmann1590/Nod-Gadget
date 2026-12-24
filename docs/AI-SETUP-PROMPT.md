# Let an AI agent set it up

Open an agent that can run commands on the computer that runs Nod, such as
Claude Code. Paste everything in the box.

````text
Set up "Nod Gadget" for my self-hosted Nod server on this computer.
Nod Gadget is a small voice remote: https://github.com/chartmann1590/Nod-Gadget

Read first: README.md and docs/SETUP.md in that repository. They are the
reference; this is what I want from you.

RULES
- Find out how things are before you change anything, and tell me your plan in a
  few lines. Then go ahead, but ask me before you: restart Nod while it is
  working on something, install software, or make anything reachable from the
  internet.
- Never show, log or send my keys, tokens, passwords or the contents of any
  .env file. Check whether a setting exists without printing its value.
- Never run "docker compose down --volumes", delete volumes, or run "git reset",
  "git checkout ." , "git clean" or "git stash" in my Nod folder. I may have my
  own changes there.
- Do not weaken Nod's sign-in or its approvals to make something work.
- If a step fails, find the cause. Do not work around a safety check.

STEP 1: LOOK
- Find the Nod source folder (it contains deployment/self-host and
  src/server/access.ts) and the running containers. Note the commit, any local
  changes, the port, and whether NOD_PUBLIC_URL is an https address.
- If Nod runs from the ready-made bundle or the desktop app instead of from
  source, stop and explain my options from docs/SETUP.md.
- Make a backup with Nod's own backup.sh. Tell me where it is.

STEP 2: AN ADDRESS THE GADGET CAN REACH
- If NOD_PUBLIC_URL is an https address that works from the internet, use it.
- Otherwise ask me to choose: Tailscale Funnel (free, no domain), Cloudflare
  Tunnel (I own a domain there), or home network only. Set it up as described in
  docs/SETUP.md. Only the path /api/gadget/ may become public, never the
  whole of Nod.
- Tell me exactly what to click when I have to sign in somewhere.

STEP 3: ADD THE GADGET TO NOD
- Clone the repository next to my Nod folder and read
  nod-server/add-gadget.sh and nod-server/nod-gadget.patch before you run them.
- Make sure Nod is not in the middle of something, then run:
  sh Nod-Gadget/nod-server/add-gadget.sh <nod folder> <address>
- If the script says the add-on does not fit my version: apply it with
  "git apply --3way" and resolve the conflicts by hand. Keep both my changes and
  Nod's newer code. The rules in src/server/access.ts matter most:
  * at the gadget address, only paths under /api/gadget/ are served
  * only the device routes listed there skip the sign-in, because they check the
    gadget's own token; making pairing codes and listing, ringing or removing
    gadgets must still need my sign-in
  Then run the type check and tests/gadget-access.test.ts and
  tests/gadget-audio.test.ts, set NOD_GADGET_URL in deployment/self-host/.env,
  and rebuild only the "server" service.

STEP 4: CHECK, AND SHOW ME THE RESULTS
- All Nod containers are healthy and Nod opens as before.
- <address>/api/gadget/poll answers 401 "Device token required".
- <address>/api/gadget/devices answers 401.
- <address>/api/gadget/app answers 200 with the version of the phone app.
- If the gadget has an address of its own: <address>/ answers 404 or an error
  page, not Nod's website.
- Tell me if no voice provider is set up in Nod. The gadget needs one to
  understand me and to speak.

STEP 5: HAND OVER
Tell me in simple words:
- my gadget address
- how to install the firmware: open https://chartmann1590.github.io/Nod-Gadget/install/
  in Chrome or Edge, plug the gadget in, press Install
- how to connect: scan the code on the gadget's screen, choose my Wi-Fi, enter
  the address and the six digits from Devices > Add device in Nod
- how to undo what you did: sh Nod-Gadget/nod-server/add-gadget.sh <nod folder>
  --undo, plus how to switch off the tunnel if you made one
````

Without an agent, follow [the setup guide](SETUP.md).
