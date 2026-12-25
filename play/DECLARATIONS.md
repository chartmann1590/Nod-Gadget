# Answers for the Play Console

Under **Policy and programs > App content**. Check each against the app as it is on
the day you send it. You sign them, not this file.

## Privacy policy

https://chartmann1590.github.io/Nod-Gadget/privacy-play/

## App access

Choose "All or some functionality is restricted", and give these instructions
(no user name or password):

> No login exists. The app controls a physical device (Nod Gadget), and you do not need
> one: on the first page, press "Look around without a gadget". The example gadget opens
> every page and does everything: settings, Wi-Fi, server and code (any address and any
> six digits), firmware, restart. To see the location feature, switch on "Save its last
> location", then choose Restart or Power off in the menu at the top: the last location
> appears while the gadget is away. Only the Bluetooth search and PIN need the real device.

## Ads

Yes, it contains ads.

## Advertising ID

Yes. Purpose: **Advertising or marketing**. (Google's ad software adds the permission.)

## Content rating

Category: utility. No to all questions about violence, sexuality, language, drugs
and gambling. It has no chat between users, does not share the user's location with
other users, and has no purchases.

## Target audience

**18 and over** only. Not designed for children.

## Data safety

Collected or shared: **yes**. Encrypted in transit: **yes**. A way to ask for
deletion: **no**. We hold no data, and there are no accounts.

All of it comes from Google's ad software. Source:
<https://developers.google.com/admob/android/privacy/play-data-disclosure>

| Type | Collected | Shared | Required | Purposes |
|---|---|---|---|---|
| Approximate location (from the internet address) | yes | yes | yes | Advertising, analytics, fraud prevention |
| App interactions | yes | yes | yes | Advertising, analytics, fraud prevention |
| Crash logs, diagnostics, other performance data | yes | yes | yes | Advertising, analytics, fraud prevention |
| Device or other IDs | yes | yes | yes | Advertising, analytics, fraud prevention |

**Precise location: no.** Google counts only data that leaves the phone as
"collected", and the saved place does not. The declaration below is still needed.
What the app passes between the gadget and the owner's server is the owner's own
transfer and is not collected by us.

## Location permissions (background)

One feature only, as Google asks:

> **Find a lost gadget.** The gadget is a small device that people carry and leave
> behind. When the Bluetooth connection to it is lost, the app saves where the phone
> was at that moment, so that the owner can look there. The phone is then usually in a
> pocket with the app closed. With access only while the app is open, no place would be
> saved in exactly the cases the feature is for. It is off by default. It looks for up
> to 30 seconds after the connection is lost, keeps only the last place, and keeps it
> on the phone. It is not used for ads.

**Video** (30 seconds or less, for example an unlisted YouTube video):

1. The home page with a connected gadget. Switch on **Save its last location**.
2. The notice "Use your location?" is readable for a few seconds. Press **Continue**.
3. Android's questions. Choose **While using the app**, then **Allow all the time**.
4. Go to the phone's home screen. Turn the gadget off, or walk away with it.
5. Open the app: **Last location** is there. Press **Open map**.

If Google refuses: take the feature out (`place.dart`, its parts in `gadget.dart` and
`home.dart`, and the background permission), and its text in LISTING.md and the
privacy policy. Everything else works without it.

## Foreground service

Type: **connected device**. Use case: **continuous data transfer to an external
device** over Bluetooth.

> The app keeps a Bluetooth connection to the owner's gadget and lends it the phone's
> internet, so that the gadget can talk to its server. The owner starts it by pairing a
> gadget, and a notification shows the state for as long as it runs. If the system
> interrupts it, the gadget goes offline in the middle of a question.

**Video:** open the app, press **Find my gadget**, type the PIN, see "Online through this
phone", turn the screen off, ask the gadget something, and show the notification.

## Battery optimization

The app asks to be left out of battery optimization. Android's documentation allows
this for a "peripheral device companion app" whose core function is a persistent
connection "for the purpose of providing the peripheral device internet access".

## Not in the app

Health, financial features, government, news, user accounts, and installing other apps.
