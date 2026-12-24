title: Nod Gadget does not work? The usual causes and what helps
description: Fix the usual problems with a Nod Gadget: not found by the app, wrong Wi-Fi, an address that does not answer, expired codes, and no sound.
name: Fix problems
heading: When something does not work
lead: Most problems have one of four causes. Start with those.
picture: help
alt: Four questions: is the Wi-Fi 2.4 GHz, does the address open with Wi-Fi off, is the code new, is the Phone app page open
---
## The app does not find the gadget

- On the gadget, open **Settings**, then **Phone app**. It only accepts new phones while that page or its setup screen is open.
- Another phone that is connected keeps the gadget hidden. Turn off Bluetooth there for a moment.
- Is Bluetooth on, and did you allow the app to find nearby devices?

## It could not pair

Remove "Nod Gadget" from the Bluetooth list in your phone's own settings. Then try again and type the PIN that is on the gadget now.

## Network not found

The network must be 2.4 GHz. For a phone's hotspot, look for "2.4 GHz", "band" or "extend compatibility" in the hotspot settings.

## Nothing answered at that address

Turn off Wi-Fi on your phone and open your address in its browser, with `/api/gadget/poll` behind it.

- **`Device token required`**: the address is right. Try again on the gadget.
- **Anything else**: go back to [your address](/tutorials/address/).

## Wrong or expired code

Make a new one in Nod under **Devices**, **Add device**. A code works once and for a few minutes.

## It answers but does not speak

Check the volume on the gadget or in the app. Then check the voice provider in Nod's settings.

## It does not react at all

Hold the **bottom button** for two seconds to power off. Then press the top button. If nothing happens, charge it with a phone charger first.

## Something else

The [setup guide](/guide/#7-when-something-does-not-work) has a longer list. You can also [ask on GitHub](https://github.com/chartmann1590/Nod-Gadget/issues). What you write there is public, so leave out addresses and passwords.
