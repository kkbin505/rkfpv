# rkfpv v0.1.0-alpha.1 (draft release notes)

<!-- Draft. Copy to release/notes.md (docs/release.md, step 5) and replace every "TO BE FILLED" before publishing. -->

rkfpv is open-source firmware that turns a Luckfox Pico board with an SC3336 camera and an RTL8812AU / CU / EU USB WiFi card into a digital FPV air unit. Video is H.265 over [wfb-ng](https://github.com/svpcom/wfb-ng), compatible with OpenIPC ground stations (PixelPilot, the OpenIPC / Radxa ground station images, a Linux PC). It replaces majestic on the RV1103 / RV1106 and adds a web configurator on the board, an OSD, DVR recording to a TF card, Betaflight blackbox logging for Gyroflow, and a WiFi hotspot for a phone.

> **This is the first public alpha.** Expect bugs. Do not fly it where losing the picture would put people or property at risk, and bench-test every image before you fly it.

## Supported hardware

| | |
|---|---|
| Boards | Luckfox **Pico Mini A** (RV1103, TF card), **Pico Mini B** (RV1103, 128 MB SPI NAND), **Pico Pro / Max** (RV1106, SPI NAND) |
| Camera | **SC3336** |
| WiFi cards (air) | **RTL8812AU**, **RTL8812CU**, **RTL8812EU** (RTL8822CU should work, not tested) |
| Ground stations | PixelPilot (Android), OpenIPC / Radxa ground station images, Linux PC (`gs/` in the repo) |

## Which image

| Board | File | Flash with |
|---|---|---|
| Pico Mini A | `rkfpv-v0.1.0-alpha.1-mini-a-sd_update.img` | write to a TF card (`dd`, balenaEtcher / Rufus untested) |
| Pico Mini B | `rkfpv-v0.1.0-alpha.1-mini-b-update.img` | SocToolKit (choose **RV1103**) or `upgrade_tool uf`, BOOT held while plugging USB |
| Pico Pro / Max | `rkfpv-v0.1.0-alpha.1-pro-update.img` | SocToolKit (choose **RV1106**) or `upgrade_tool uf`, BOOT held while plugging USB |

The Mini A card image also boots a Mini B from its TF slot. **On a Mini B, a bootable TF card takes priority over the NAND**: for recordings use a card with no system on it, and format it once with the **Format card** button (DVR tab) or `fpv dvr format --yes`.

Check the files against `SHA256SUMS-images`. Step-by-step: [quick start](https://github.com/kkbin505/rkfpv/blob/main/docs/quickstart.md).

## Safety and legal

- **Never power the WiFi card without antennas.** It transmits as soon as the board starts in FPV mode (and in hotspot mode).
- The default TX power (`auto`) is **high**, close to the card's maximum, and the default channel is **161** (5.805 GHz). You are responsible for using a channel, bandwidth and TX power that are legal where you fly. Start with low TX power on the bench.

## The default key is public

The images ship OpenIPC's default wfb-ng key pair so that every OpenIPC ground station works out of the box. That key is public: anyone on your channel can **watch** your video, and anyone can **spoof** packets or **jam** the link. Because of that, **commands over the radio link are off by default** (`remote_enabled = false`); turning them on with the default key shows a warning, and even then only a short, harmless list of commands is accepted over the radio. Make your own key pair for anything beyond bench tests: [docs/keys.md](https://github.com/kkbin505/rkfpv/blob/main/docs/keys.md).

## What is new in this release

- Video: H.265 RTP to wfb-ng, 720p30 by default; 1080p30; 1152x648 at 60 fps (experimental, `fpv set video_mode 648p60`; one `video_mode` setting picks 720p30 / 1080p30 / 1296p30 / 648p60).
- Web configurator served by the board at http://10.0.0.1/ (USB cable or hotspot), also as a PWA on GitHub Pages; live preview, settings, OSD layout editor, DVR download, presets, backup / restore.
- OSD (on by default), MAVLink telemetry bridge, Betaflight blackbox logging and blackbox OSD.
- DVR to the TF card.
- Video watchdog: rkfpv is restarted if it stops or frames stop for 3 s. Bad lines in `/etc/rkfpv.conf` are logged and ignored (the setting keeps its default) instead of stopping the video; a `sensor` / `size` / `fps` combination that does not fit falls back to 720p30.
- Defaults: camera upright (`mirror = 0`, `flip = 0`; set both to 1 for an upside-down mount), OSD on.
- Hotspot password: 12+ random characters generated on the first boot, shown by `fpv hotspot status` over USB and in the web page.
- Hardening: SSH and ADB over TCP are disabled in the images (ADB over the USB cable stays); radio commands off by default and limited to get / status / log / set / restart / version / schema, `dvr status|start|stop|list`, `blackbox status`, `iq status|list`. Formatting the card and Boot mode "Always FPV" work only over the USB cable, not from the WiFi hotspot.
- Mini B: system on the NAND (rootfs 106 MB, userdata 16 MB).

## Tested on hardware

| What | Result |
|---|---|
| Pico Mini (RV1103), flights 2026-12-04 and 2026-12-06 | 720p30 and 1080p30, ground stations Radxa Zero 3 + PixelPilot and an Amlogic CoreELEC ground station |
| Packet loss on the PC receiver (same flights) | 0.11-0.16 % |
| Blackbox OSD | with a real Betaflight flight controller |
| 1152x648 at 60 fps | 60.0 fps on USB power (debug mode) on the Mini A and on the Mini B NAND image; frame rate in FPV mode with the WiFi card still to be measured |
| Pico Pro / Max, release image | TO BE FILLED (boot test / video / DVR / hotspot) |
| Pico Mini B, release image (NAND) | TO BE FILLED (boot test / video / DVR on a card / hotspot) |
| Pico Mini A, release image | TO BE FILLED (smoke test of the exact release file, docs/release.md step 4) |
| Hotspot on a phone | TO BE FILLED (which card) |

## Known issues

- **PixelPilot freezes for up to ~1 s after packet loss**: the air unit does not get keyframe requests from the ground station yet.
- An **RTL8812CU as the ground card** (Linux `rtw88` driver) receives video but cannot send commands to the air unit.
- **Latency not measured** properly; by eye about 70 ms at 30 fps.
- **Outdoors the picture is overexposed** with the default image settings.
- **No adaptive link**: MCS and bitrate do not follow the link quality.
- **Hotspot on an RTL8812CU** does not come up on 5 GHz (default channel 36, issue #16): use an 8812AU / 8812EU for the hotspot.
- **MSP is not supported** yet: OSD data comes from MAVLink or the Betaflight blackbox.
- **Windows untested**: the USB cable page (RNDIS, expected to need no driver), WebUSB, and writing the Mini A card on Windows have not been tried.
- Pro (probably also Mini B, not verified): a TF card inserted after power-on is not seen; insert it before power-up.
- The Mini has 64 MB of RAM: extra programs on the board can cost frames.

## Reporting bugs

Open an issue at https://github.com/kkbin505/rkfpv/issues with what you did, what you expected and what happened; your board (Mini A / Mini B / Pro), camera, WiFi card and ground station; and the output of, from `adb shell` with the board on USB:

```sh
fpv version
fpv status
fpv log rkfpv 200
fpv log fpv 100
```

## Source

rkfpv's own code is MIT licensed. The images contain third-party software under GPL, LGPL and other licenses (THIRD_PARTY_NOTICES.md); the corresponding source is attached to this release (`rkfpv-v0.1.0-alpha.1-sources`, `deps/`, Buildroot legal-info).
