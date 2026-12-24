title: What you need for a Nod Gadget: display, server and cable
description: The parts list for a Nod Gadget: the right Waveshare round display, a self-hosted Nod server, a voice provider, a USB data cable and 2.4 GHz Wi-Fi.
name: What you need
heading: What you need
lead: One small display, and the Nod server you already run or are about to set up.
picture: need
alt: A round gadget, a USB data cable, 2.4 GHz Wi-Fi, and a computer that runs Nod
---
## The display

Get the **Waveshare ESP32-S3-Touch-AMOLED-1.75C**. The C at the end matters: the 1.75 without it is wired differently and does not work.

It has a round touch screen, two microphones, a speaker and two buttons. To carry it around, choose the version with a battery.

## A USB data cable

You need it once, to install the firmware from a computer. Many cables only charge. If the computer does not see the gadget later on, try another cable first.

## Your own Nod server

[Nod](https://github.com/n8n-io/nod) is an open-source assistant that you run yourself. The gadget is a remote for it and does nothing without it.

- Nod has to run **from its source code with Docker**. [Nod's guide](https://nod.n8n.io/docs/deploy/self-host/) shows how, under "Build from source".
- The Nod desktop app does not work, because it cannot be extended.
- Do you run the ready-made bundle? You can move to the source version and keep your data. [The guide has the steps.](/guide/)

## A voice provider

It turns what you say into text, and the answers into speech. Set one up in Nod's settings and try it there before you go on. Your provider may charge for it.

## 2.4 GHz Wi-Fi

The gadget cannot see 5 GHz networks. Most routers offer both. Without Wi-Fi, the gadget can go online through the phone app.
