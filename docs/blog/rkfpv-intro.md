---
title: "rkfpv: An Open-Source Digital FPV Air Unit on a Tiny RV1103 Board"
date: 2026-12-01
lang: en
---

![rkfpv air unit on a Luckfox Pico Mini](/img/rkfpv_hero.jpg)

# rkfpv: An Open-Source Digital FPV Air Unit on a Tiny RV1103 Board

Welcome to our Tech blog. In this post I will introduce **rkfpv**, the digital FPV air unit software I have been building for the Rockchip RV1103 / RV1106. It runs on a Luckfox Pico board the size of a postage stamp, talks to the same ground stations as OpenIPC, and every line of it is open source.

GitHub: [github.com/kkbin505/rkfpv](https://github.com/kkbin505/rkfpv)

## Why I Built It

I started with OpenIPC on a Luckfox Pico Mini. It worked, but whenever I panned quickly the picture **tore and shifted**. I tried three different ground stations (PixelPilot, Linux, CoreELEC) and all of them showed the same artifact, so the problem was on the air side.

The streamer in OpenIPC is **majestic**, and majestic is closed source. I could only change the parameters it exposes, and I could not read the code to find the bug. Since I only use one chip family (Rockchip), I decided to drop that layer and call the Rockchip media SDK directly.

That decision became rkfpv.

## How It Works

![rkfpv signal chain](/img/rkfpv_pipeline.png)

```
camera → ISP → H.265 encoder → rkfpv (RTP) → wfb-ng → RTL8812 card → air → ground station
```

- **rkfpv** (my code): camera, ISP, H.265 encoder and RTP packetizing.
- **wfb-ng** (unchanged): the proven broadcast link with FEC and encryption.
- **Ground side: nothing changes.** Keys, link ID, channels and ports are the same as OpenIPC, so PixelPilot and the other OpenIPC ground stations just work.

The only closed parts left in the chain are the chip vendor's own libraries.

## Hardware

- **Board**: Luckfox Pico Mini (RV1103, boots from TF card) or Luckfox Pico Pro (RV1106G2, SPI NAND).
- **Camera**: SC3336.
- **WiFi card**: RTL8812AU, RTL8812CU or RTL8812EU, plugged into the board's USB-C port. The driver is picked automatically from the USB ID.
- **Power**: at high TX power the card draws a lot of current, so I recommend a separate 5 V BEC for the card (common ground with the board).

![Hardware setup](/img/rkfpv_hardware.jpg)

## Key Features

**1. Image tuning you can change in flight**

rkfpv calls the Rockchip ISP runtime API directly (majestic does not on this chip). Every setting applies immediately while flying:

- **Max exposure**: the biggest factor for motion blur. The stock IQ file allows 30 ms; for FPV I use 2–8 ms.
- **Temporal / spatial noise reduction**: off by default, so fast motion does not smear.
- **Metering**: a "bottom strong" default that keeps the ground visible when flying into the sun.
- Brightness, contrast, saturation, sharpness, white balance, dehaze and more.
- IQ files can be uploaded and rolled back. If a modified IQ file fails, rkfpv falls back to the stock one, so you always get a picture.

**2. DVR to the TF card**

- Fragmented MP4: a power cut loses at most the last 1–2 seconds.
- Memory stays at about 2–3 MB regardless of bitrate, which matters on a 64 MB board.
- Files split every 10 minutes; oldest recordings are removed automatically when the card is full.

**3. Telemetry and OSD**

- **MAVLink** (ArduPilot, PX4, INAV): `mavbridge` forwards the flight controller's UART over the radio, packed on frame boundaries so a lost packet never leaves half a message. If the FC is silent about battery data, it politely asks for it.
- **Betaflight over MSP** (new): `mspbridge` reads armed state, flight mode, voltage, current, mAh and RSSI from Betaflight and shows them on the same OSD.
- **Blackbox for Gyroflow**: Betaflight blackbox goes into a second UART and is saved next to each video with the same name, ready for stabilization.

**4. No-app setup**

- **USB**: plug the board into a PC (no WiFi card) and open **http://10.0.0.1/**. No driver, no internet needed.
- **WiFi hotspot**: hold the **BOOT button** for 2 seconds and the WiFi card becomes a hotspot. Use your phone to change settings, watch live video and download recordings with the [web configurator](https://kkbin505.github.io/rkfpv/).
- **Betaflight Configurator over WiFi**: in hotspot mode, the desktop Betaflight Configurator connects to `tcp://10.0.0.1:5761` to tune the flight controller without unplugging anything.

![Web configurator](/img/rkfpv_configurator.png)

**5. One command for everything**

```sh
fpv get                         # all settings
fpv set bitrate 4000 mcs_index 3
fpv status                      # mode, fps/bitrate, radio, memory, temperature
fpv dvr list
```

The same commands work over USB, SSH, the hotspot web page, and even over the wfb-ng radio link from the ground.

**6. Open for your own code**

Your own programs (object detection, custom OSD, control) can plug in without touching rkfpv:

- plugin scripts that start and stop with the video;
- draw boxes and text on the OSD over UDP;
- a small grayscale frame in shared memory for vision code;
- optional NPU driver loading.

## Testing

I come from 16 years of CAE, where you don't trust a result you have not verified, so testing is a big part of this project:

- Host unit tests for RTP packing, telemetry decoding, the settings command and the bridges.
- **Hardware-in-the-loop tests** on the real board: for example, the Betaflight bridge is tested with a simulated flight controller through the board's real UARTs at 115200, 230400 and 921600 baud.
- An automated TX power sweep to measure link quality against power for each WiFi card.

## Open Source

- My code is under the **MIT** license.
- Built on the shoulders of [OpenIPC](https://github.com/OpenIPC), [wfb-ng](https://github.com/svpcom/wfb-ng), [Luckfox](https://github.com/LuckfoxTECH/luckfox-pico) and the Realtek driver maintainers. Thank you!

## What's Next

- Flight testing Betaflight MSP on real quads.
- More WiFi cards tested, with a recommended power table for each.
- English documentation for everything.

If you fly OpenIPC or want an open digital FPV link you can actually read and change, give rkfpv a try and let me know how it flies. Issues and pull requests are welcome on [GitHub](https://github.com/kkbin505/rkfpv).

Enjoy your flight!
