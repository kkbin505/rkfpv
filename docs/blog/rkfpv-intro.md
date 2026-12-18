---
title: "rkfpv: An Open-Source Digital FPV Air Unit on a Tiny RV1103 Board"
date: 2026-12-01
lang: en
---

![rkfpv air unit on a Luckfox Pico Mini](/img/rkfpv_hero.jpg)

# rkfpv: An Open-Source Digital FPV Air Unit on a Tiny RV1103 Board

rkfpv is a digital FPV air unit built on the Luckfox RV1103 Pico Mini. The board is cheap and tiny, and it already has a camera connector, USB-C and a TF card slot, so it's a good fit for an air unit. That's how this project started. After SimpleTX, it's another really fun one.

GitHub: [github.com/kkbin505/rkfpv](https://github.com/kkbin505/rkfpv)

## Why I built it

I started with OpenIPC on a Pico Mini. It worked, but when I panned quickly the picture **tore and shifted**. I tried three ground stations (PixelPilot, a Linux PC, CoreELEC) and all of them showed the same thing, so the problem was on the air side.

OpenIPC's streamer is **majestic**, and majestic is closed source. I could only change the parameters it exposes, not read the code. I only use Rockchip chips anyway, so I dropped that layer and called the Rockchip media SDK directly. That became rkfpv.

## How it works

![rkfpv signal chain](/img/rkfpv_pipeline.png)

```
camera → ISP → H.265 encoder → rkfpv (RTP) → wfb-ng → RTL8812 card → air → ground station
```

- **rkfpv** (my code): camera, ISP, H.265 encoder and RTP.
- **wfb-ng** (unchanged): the broadcast link with FEC and encryption.
- **Ground side: nothing changes.** Keys, link ID, channel and ports are the same as OpenIPC, so PixelPilot and the other OpenIPC ground stations just work.

The only closed parts left are Rockchip's own libraries.

## Hardware

- **Board**: Luckfox Pico Mini A (boots from TF card) or Mini B (onboard NAND), both RV1103. The Pico Pro / Max (RV1106) works too.
- **Camera**: SC3336.
- **WiFi card**: RTL8812AU, RTL8812CU or RTL8812EU on the board's USB-C port. The driver is picked from the USB ID.
- **Power**: at high TX power the card draws a lot of current. Give the card its own 5 V BEC (common ground with the board).

![Hardware setup](/img/rkfpv_hardware.jpg)

## What it does

**Image settings you can change in flight.** rkfpv calls the Rockchip ISP runtime API directly, so exposure cap, noise reduction, metering, colour and so on apply right away. The stock IQ file lets exposure go up to 30 ms; for FPV I use 2–8 ms to keep motion blur down. IQ files can be uploaded and rolled back, and if a modified one fails rkfpv falls back to the stock file, so you always get a picture.

**DVR to the TF card.** Fragmented MP4, so a power cut loses at most the last second or two. Memory use stays around 2–3 MB whatever the bitrate, which matters on a 64 MB board.

**Telemetry and OSD.** MAVLink from the flight controller goes over the radio and onto the OSD. For Betaflight, the blackbox goes into a second UART: it's saved next to each video for Gyroflow, and the OSD reads battery, link quality and flight mode from it.

**Setup without an app.** Plug the board into a PC (WiFi card off) and open **http://10.0.0.1/**. Or hold **BOOT** for 2 s and the WiFi card becomes a hotspot for your phone.

![Web configurator](/img/rkfpv_configurator.png)

**One command for everything.**

```sh
fpv get                         # all settings
fpv set bitrate 4000 mcs_index 3
fpv status                      # mode, fps/bitrate, radio, memory, temperature
fpv dvr list
```

The web page is built on the same commands.

**Room for your own code.** Plugin scripts that start and stop with the video, OSD boxes and text over UDP, and a small grayscale frame in shared memory for vision code.

## Testing

I spent 16 years in CAE, where you don't trust a result you haven't verified, so there's a lot of testing here: host unit tests, hardware-in-the-loop tests on the real board's UARTs, and an automated TX power sweep per WiFi card. And real flights. They found things the bench never did (see the tutorials).

## Open source

My code is **MIT**. It stands on [OpenIPC](https://github.com/OpenIPC), [wfb-ng](https://github.com/svpcom/wfb-ng), [Luckfox](https://github.com/LuckfoxTECH/luckfox-pico) and the Realtek driver maintainers. Thank you!

It's an alpha. If you fly OpenIPC, or just want a digital FPV link you can read and change, give it a try and tell me how it flies. Issues and pull requests are welcome on [GitHub](https://github.com/kkbin505/rkfpv).

The step-by-step series starts here: [Tutorial 1: flashing the Pico Mini](tutorial-01-flash-pico-mini.md).

Enjoy your flight!
