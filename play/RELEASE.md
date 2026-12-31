# Nod Gadget Helper on Google Play

This branch holds the Google Play version of the phone app. It never goes back
into `main`. To bring changes over: `git merge main` in this branch, and keep
this branch's side for what is listed under "Different from main".

## Different from main

- Name, app id (`io.github.chartmann1590.nodgadget.helper`) and version of its own
- Banner ads with Google's consent form (`app/lib/ads.dart`)
- A guide inside the app (`app/lib/guide.dart`), with links to the tutorials
- An example gadget, for people and reviewers without one
- A notice before the location permission (`LocationNotice` in `app/lib/home.dart`)
- No updating itself, which Google Play forbids. No links to the version outside Play.
- Only the workflow `play.yml`

## Before the first release

1. **Play Console:** an account at <https://play.google.com/console> (25 USD, once).
   Google checks your identity and shows your name, and an email address, on the
   app's page.
2. **AdMob:** at <https://admob.google.com>, add an Android app ("not published yet")
   and one **banner** ad unit. Under **Privacy & messaging**, create and publish the
   messages for European regulations and for US states. Without the European
   message, no ads are shown there.
3. **Secrets:** in the repository's settings, or with `gh secret set NAME`:
   `ADMOB_APP_ID` (the one with `~`) and `ADMOB_BANNER_ID` (the one with `/`).
4. Start the workflow **Google Play** on this branch and download the bundle.
5. In the Play Console, create the app, accept Play App Signing, and upload the
   bundle to **internal testing** first. Try it on your phone with a real gadget.
6. Fill in the store page and forms from [LISTING.md](LISTING.md) and
   [DECLARATIONS.md](DECLARATIONS.md).
7. **Closed test:** a personal account made after November 13, 2023 needs 12 testers
   who stay in for 14 days in a row. Then ask for production access.
8. After the app is public, link it in AdMob, and put AdMob's line in an
   `app-ads.txt` file. AdMob only accepts it at the root of the website given on the
   store page. `chartmann1590.github.io/Nod-Gadget/` is not a root, so this needs a
   repository named `chartmann1590.github.io` or a domain of your own.

Never touch your own live ads, and do not ask others to. AdMob closes accounts
for that. On your own phone, add it as a test device in AdMob first.

## Every release

Raise both numbers in `app/pubspec.yaml` (`1.0.1+2`) and `appVersion` in
`app/lib/gadget.dart`, push, and upload the new bundle. If the app starts to
collect or send something new, change
[the privacy policy](https://chartmann1590.github.io/Nod-Gadget/privacy-play/) (on
`main`), the data safety form, and DECLARATIONS.md first.

## Rules that are easy to break later

- Try the release build itself, on Android 14 or newer, before it goes to Google. A debug
  build does not show what the code shrinker removes: 1.0.0 was refused because it crashed
  on every start (see `app/android/app/proguard-rules.pro`).
- No ads on the pages for searching, the PIN, pairing, Wi-Fi and firmware, no
  full-screen ads, and none in notifications.
- No link to, or mention of, installing the app from outside Google Play.
- The location is never used for ads; the notice in the app and the privacy policy say
  so. Google's current ad library (`play-services-ads`) does not read it. The newer one
  (`USE_NEXT_GEN_SDK`, or a later `google_mobile_ads` that uses it by default) reads the
  rough location of any app that has the permission. Before changing to it, switch that
  off with `setCoarseLocationCollectionEnabled(false)`.
- Google raises the required Android version (`targetSdk`) every August.
- From January 27, 2027, precise location needs a declaration of its own.
