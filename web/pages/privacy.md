title: Privacy policy: Nod Gadget
description: What the Nod Gadget firmware, phone app, server add-on and website do with your data. No account, no tracking, no analytics.
heading: Privacy policy
lead: The short version: Nod Gadget has no account, no analytics and no server of ours. What you say goes to the Nod server that you run.
---
Last changed on January 1, 2027.

## Who this is about

Nod Gadget is a project by [chartmann1590 on GitHub](https://github.com/chartmann1590). "We" means that project. This policy covers the gadget's firmware, the phone app, the add-on for Nod, and this website. It does not cover Nod itself, or the services you connect to Nod. A version of the phone app made for Google Play shows ads and has [its own policy](/privacy-play/).

We do not receive your recordings, messages, location, contacts or settings. We could not hand them over or sell them, because we do not have them.

## The gadget

The gadget records only while you hold a talk button. It sends the recording to the Nod server address you entered.

It stores these on itself: your Wi-Fi names and passwords, your Nod address, the key it got when you paired it, its settings, and the phones you paired with it.

To remove a gadget's access, remove it under **Devices** in Nod. To clear what is stored on it, install the firmware again with "Erase device" ticked.

## Your Nod server

The add-on stores these in your own Nod database: the gadget's name and model, a hash of its key, its battery level, signal and firmware version, if it is locked, when it was paired and last seen, which conversations it started, commands sent to it, and the last picture of its screen if one was requested.

Your Nod server turns speech into text and creates answers with the voice and AI providers that you chose. What they do with your data is in their own privacy policies. How long Nod keeps your conversations depends on your Nod server.

## The phone app

The app has no account, no advertising and no analytics. It keeps its own data on your phone: which gadget you use, the Nod address you allowed, your choices in the app and, if you switch it on, one last location.

It uses these permissions:

| Permission | What for |
|---|---|
| Bluetooth | To find and connect to your gadget |
| Location, optional | To save where your phone was when it lost the gadget. While you have **Show me the way** open, also to lead you back to that place. The app does not send your location anywhere. If you open it on a map, your map app gets it. |
| Notifications | To show if the gadget is connected, and to tell you about updates |
| Running in the background | To keep the gadget online through your phone |
| Local network, on iPhone | To reach a Nod server on your own network |
| Installing apps, on Android | To install an update when you press **Update** |

When the app lends the gadget your phone's internet, it passes data between the gadget and your Nod server. With an https address, that data is encrypted between the two, and the app cannot read it. With an http address on your home network it is not encrypted.

The app asks your Nod server for new versions of itself, and GitHub for new versions of the firmware. GitHub then sees your phone's internet address, as any website does.

If you delete the app, its data on your phone is deleted as well. Your phone may include app data in its own backups.

## This website

This website sets no cookies and has no analytics, advertising or forms. The gadget on the home page is a demo. It does not use your microphone.

The website is hosted on GitHub Pages. GitHub logs the internet addresses of visitors for security, as described in the [GitHub privacy statement](https://docs.github.com/en/site-policy/privacy-policies/github-general-privacy-statement).

The [install page](/install/) can load the installer from the public service unpkg.com, which then sees your internet address too. The installer runs in your browser and writes to the gadget over USB.

## Children

Nod Gadget is not directed at children, and we do not knowingly collect data about anyone, including children.

## Your rights

Laws such as the GDPR and the CCPA let you ask for a copy of your data or have it deleted. We hold no data about you from the gadget, the app or the add-on. For data on a Nod server, ask the person who runs it. If you write to us on GitHub, you can edit or delete what you wrote there.

## Changes and questions

If this policy changes, the new version appears here with a new date. Earlier versions are in the [history on GitHub](https://github.com/chartmann1590/Nod-Gadget/commits/main/web/pages/privacy.md).

Questions? [Open an issue on GitHub](https://github.com/chartmann1590/Nod-Gadget/issues). Issues are public, so leave out anything private.
