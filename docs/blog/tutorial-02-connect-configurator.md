---
title: "rkfpv Tutorial 2: Connecting the Air Unit to the Configurator"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 2
---

# rkfpv Tutorial 2: Connecting the Air Unit to the Configurator

In part 1 we flashed rkfpv. Now we connect to the board and look around the **configurator**, the Betaflight-style web page where you change every setting. The rest of the series uses it, so it's worth getting comfortable here.

**You will need**

- the flashed rv1103 board from part 1
- a USB-C data cable and a PC with **Chrome or Edge**
- the airunit WiFi card **unplugged** for now

**You will learn**

- the board's three modes: FPV, debug and hotspot
- the three ways to open the configurator
- what each tab is for
- how saving works, and what the **live / restart / link** tags mean

## Three modes

The board has a single USB-C port. In flight it drives the WiFi card; on the bench it talks to your PC. It decides which at power-up:

| Mode | How you get there | What it does |
|---|---|---|
| **FPV** | power up with **no PC** on the USB port | the WiFi card transmits video and telemetry |
| **Debug** (USB) | power up **plugged into a PC** | no video link; the board appears as a small network device at **http://10.0.0.1/** |
| **Hotspot** | in FPV mode with wifi plugged in, **hold BOOT for 2 s** | the WiFi card becomes an access point for your phone (part 8) |

At power-up the board waits **up to 10 seconds** for a PC before it starts FPV. So for the bench: unplug the WiFi card, plug the board into the PC, and wait.

> **RF safety:** every FPV or hotspot start makes the WiFi card transmit. Never power the card without an antenna on every antenna port. Doing so can destroy its amplifier within seconds.

## Three ways to open the configurator

It's the same interface every time; only the connection differs.

| | How to open it | When to use it |
|---|---|---|
| **The board's own page** (easiest) | board on USB → open **http://10.0.0.1/** | Always works and needs no internet. The page comes from the firmware, so it always matches it |
| **Hosted web app** | https://kkbin505.github.io/rkfpv/app/ → choose **Network (USB cable / WiFi)** or **USB** (WebUSB) → **Connect** | Newer UI from the web; also works on an Android phone |
| **PC app** `rkfpvconf.py` | `python3 configurator/rkfpvconf.py` (needs Python 3.8+ and `adb`) | Development: installs scripts, opens previews in ffplay |

For this series I use the board's own page. Over the USB cable your PC gets an extra network adapter, and the board hands it an address (10.0.0.10–50) by DHCP. It doesn't give a gateway or DNS, so your normal internet connection keeps working. `adb` keeps working too.

![Configurator connected over USB, Status tab](/img/tutorial/02-status.png)
<!-- SHOT 02-status: desktop, http://10.0.0.1/ Status tab after connecting; highlight the mode badge (Debug), firmware version, temperature, memory -->

## The tabs

| Tab | What it's for | Part |
|---|---|---|
| **Status** | mode, firmware version, video stream and radio summary, temperature, memory; **Boot mode**; hotspot name and password | 2, 8 |
| **Live** | large live preview with the most-used picture sliders | 4 |
| **Video** | bitrate, rate control, keyframe interval, slices | 3, 4 |
| **OSD** | drag-and-drop OSD layout | 6 |
| **Camera** | resolution and frame rate (`video_mode`), mirror and flip | 4 |
| **Image** | Image quality control, exposure, colour, noise reduction, IQ files | 4 |
| **Radio** | channel, TX power, MCS, FEC, link ID | 3 |
| **Telemetry** | MAVLink, flight-controller baud rate, radio commands | 7 |
| **DVR** | recording status, files on the card, DVR and blackbox settings | 5, 7 |
| **Presets** | backup and restore, ready-made presets | below |
| **Logs** | rkfpv, boot and kernel logs (for bug reports) | — |
| **CLI** | run `fpv` commands on the board | below |

## Changing a setting

The setting tabs are built from the board's own list of settings, so every setting has a short description and shows its default and allowed range.

1. Change a value. **Changed settings turn orange.**
2. Click **Save**. The board checks every value before it writes anything. An out-of-range value is refused, with the reason.
3. **Revert** throws away unsaved changes.

![A changed setting in orange, with the Save button](/img/tutorial/02-save.png)
<!-- SHOT 02-save: Video tab, bitrate changed (orange), the "1 unsaved change" bar with Save / Revert visible -->

The tag next to each setting tells you **when it takes effect**:

| Tag | Meaning |
|---|---|
| **live** | applies immediately while FPV is running (encoder settings, TX power, MCS, FEC) |
| **restart** | needs a video restart; after Save a **Restart** button appears |
| **link** | channel, width, link ID, telemetry: **the ground station must be changed to match**, or you lose the link |
| **next boot** / **next hotspot** | used the next time the board starts in that mode |

In debug mode the radio isn't running, so radio settings are saved and used at the next FPV boot.

![Setting tags: live, restart, link](/img/tutorial/02-tags.png)
<!-- SHOT 02-tags: Radio tab, close-up of a few rows showing the live / link tags and the "(default …)" hint -->

## Boot mode

The Status tab has a **Boot mode** switch:

- **Auto** (default): FPV without a PC, debug with a PC, as described above.
- **Always debug**: never starts the radio. Handy for long bench sessions.
- **Always FPV**: starts FPV even when a PC is plugged in. **This one can only be set over the USB cable**, not from the hotspot.

## Preview

With the board on USB, click **▶ Preview** at the top right. The live video appears at the side and stays there while you switch tabs. It's the same stream the radio would send, with the same encoder, bitrate and OSD; only radio loss is missing. It needs Chrome or Edge with hardware H.265 decoding. If your PC can't decode H.265, the panel says so. Python configurator has an option to open a separate preview window that decodes on the CPU.

![Preview panel next to the settings](/img/tutorial/02-preview.png)
<!-- SHOT 02-preview: desktop, Image tab open with the Preview panel showing live video on the right -->

## Presets and backup

The **Presets** tab can:

- **Save backup to PC**: all settings into a `.json` file. Do this before you experiment.
- **Restore from file…**: shows a comparison table (current value → new value) with a tick box per row; only ticked rows are written.
- Apply a **preset**: Factory defaults, **Bench** (low TX power on every card for desk testing), **Long range**, **Low latency**.

Link settings (channel, width, link ID, telemetry) are **unticked by default** in restores and never part of presets, so you can't cut your own link by accident.

## Command line

Everything in the configurator is an `fpv` command on the board. You can type them in the **CLI** tab, or use `adb shell`:

```sh
fpv status              # mode, video, radio, memory, temperature
fpv get                 # all settings
fpv set bitrate 4000    # change one (several pairs at once also work)
fpv help
```

I'll show the command next to each setting in the following parts. It's often quicker when you know what you want.

## Checklist

- [ ] Board in debug mode, http://10.0.0.1/ opens, the Status tab shows **Debug**
- [ ] You know the **live / restart / link** tags
- [ ] A backup saved to the PC from the Presets tab
- [ ] Optional: the preview shows the camera picture

**Next:** [Part 3: Radio settings and 8812 best practice](tutorial-03-radio-settings.md)
