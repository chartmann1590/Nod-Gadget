# The gadget

## What is Nod Gadget? *
Firmware, a phone app and a server add-on that turn a small round touch display into a push-to-talk remote for [Nod](https://github.com/n8n-io/nod). You hold a button, talk and let go. Your Nod server answers on the screen and out loud.

## Which hardware do I need? *
The Waveshare ESP32-S3-Touch-AMOLED-1.75C, with the C at the end. It has the round 466 by 466 touch screen, two microphones, a speaker and two buttons. The 1.75 without the C is wired differently and does not work. If you want to carry it around, get the version with a battery.

## Do you sell the gadget?
No. You buy the display from Waveshare or a shop that carries it, and install Nod Gadget on it yourself.

## What does it cost? *
Nod Gadget is free and open source, under the MIT License. You pay for the display, and for whatever your Nod server uses, such as the AI model and voice provider you chose there.

## How does it save its battery?
When the screen is off and the gadget is not on a cable, its chip sleeps between checks. After five minutes it also asks Nod for news less often, about every 40 seconds. How long a charge lasts depends on your battery, how much you use it and how good its Wi-Fi is.

## Is it always listening? *
No. There is no wake word. It records only while you hold the top button or the button on the screen.

# Your Nod server

## Does it work without a Nod server?
No. The gadget is a remote. Nod does the thinking, on a server that you run.

## Does it work with the Nod desktop app?
No. The gadget needs an add-on, and that can only be added to a self-hosted Nod that runs from its source code with Docker. The [guide](/guide/) explains how to move from the ready-made bundle to the source version and keep your data.

## Is it made by n8n or Waveshare?
No. Nod Gadget is an independent project. It is not affiliated with or endorsed by n8n, who make Nod, or Waveshare, who make the display.

## Is my Nod server open to the internet then?
Only the gadget's part, if you use Tailscale Funnel or Cloudflare Tunnel as the guide describes. Your chats, settings and Nod's website are not served at that address, and no ports are opened on your router. You can also keep it on your home network only.

# Phone app and internet

## Do I need the phone app? *
No. The gadget works by itself on Wi-Fi. The app adds settings and updates from your phone, and internet over Bluetooth when there is no Wi-Fi.

## How does it work away from home?
Two ways. Add your phone's hotspot as a second Wi-Fi network, set to 2.4 GHz. Or use the phone app, which lends the gadget your phone's internet over Bluetooth without a hotspot.

## Is there an iPhone app?
Yes, but not in the App Store. You install it yourself with a free Apple ID and a tool such as Sideloadly. With a free Apple ID it has to be renewed every 7 days. The [guide](/guide/#5-the-phone-app-optional) has the steps.

## Is the Android app on Google Play?
No. You download it from the Devices page of your own Nod server. After that, it tells you about new versions and can update itself.

# Privacy and safety

## Who can hear or read what I say?
Your Nod server gets your recording, and passes it to the voice and AI providers that you set up in Nod. Nothing goes to the makers of Nod Gadget. The [privacy policy](/privacy/) has the details.

## What if I lose it?
Make it ring with **Find Me** in Nod, which can take a minute or two to start, or with the phone app, which rings it within seconds when you are near. **Show me the way** in the app shows how close you are and the likely direction. Out of Bluetooth reach, it leads to where your phone last had the gadget, if you switched on saving that place. If it is gone for good, remove it under Devices in Nod. Its key stops working at once.

## Can I lock it from afar?
Yes. **Lock my gadget** in the app does it at once in Bluetooth reach, and **Lock** under Devices in Nod does it from anywhere while the gadget is online. Until you unlock it in the app or in Nod, nobody can talk to Nod with it, see your tasks or approve anything. Ringing still works. The lock does not encrypt what is stored on the gadget, so if it is stolen, remove it in Nod and change your Wi-Fi password.

## Can it do things without asking me?
It follows the rules of your Nod server. If Nod asks for permission, the gadget shows what it wants to do, and you approve or deny it. If you switched on auto-approve in Nod, that applies to requests from the gadget as well.
