---
title: "rkfpv Tutorial 8: WiFi Hotspot Mode"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 8
---

# rkfpv Tutorial 8: WiFi Hotspot Mode

At the field you don't want to take a laptop and a USB cable out. In **hotspot mode** the air unit's WiFi card becomes a normal WiFi access point. You connect your phone, open the configurator in the browser, change settings, watch the live picture, and download recordings. Then you press the button again and you're back in FPV mode.

**You will need**

- the air unit fully built, **antennas on**, in FPV mode (powered from the battery, no PC)
- an **RTL8812AU or RTL8812EU** card (see the 8812CU note below)
- a phone with Chrome, Edge or Samsung Internet

**You will learn**

- switching between FPV and hotspot with the BOOT button
- finding the network name and password
- what works over the hotspot and what doesn't
- hotspot settings: channel and country

> **RF safety:** the hotspot transmits from the same WiFi card. Antennas on, and **only use a channel in the band your antenna is made for**. Transmitting on the wrong band can damage the card.

## Switching to the hotspot

1. Power the air unit normally (FPV mode).
2. **Hold BOOT for 2 seconds.** The video link stops, and the WiFi card starts the hotspot.
3. To go back: **hold BOOT for 2 seconds again**. The board returns to FPV.

If the hotspot doesn't come up for any reason, the board goes back to FPV by itself.

While the hotspot is on there is **no video link**: the card can only do one job at a time. Use it on the ground, not in the air.

![Pressing BOOT on the built air unit](/img/tutorial/08-boot-press.jpg)
<!-- SHOT 08-boot-press: photo of a finger holding BOOT on the finished air unit (with antennas), for the video: count 2 seconds -->

## Network name and password

On the first boot the board makes up a network name **rkfpv-XXXX** and a random password of 12 or more characters. To find them:

- the **Status** tab over the USB cable shows the hotspot name and password;
- or `adb shell fpv hotspot status`.

Write them down, or save them in your phone, before you go to the field.

![Status tab hotspot panel](/img/tutorial/08-status-hotspot.png)
<!-- SHOT 08-status-hotspot: Status tab over USB, WiFi hotspot panel with SSID rkfpv-XXXX and password (blur the real password), hotspot settings below -->

## Connecting the phone

1. Join the WiFi network **rkfpv-XXXX** with the password.
2. Open **http://10.0.0.1/** in the browser. The automatic captive-portal popup on phones is *not yet tested*, so type the address yourself.
3. The configurator opens in the phone layout: preview at the top, tabs at the bottom.

![Configurator on a phone over the hotspot](/img/tutorial/08-phone.png)
<!-- SHOT 08-phone: phone screenshot, configurator over the hotspot: preview on top, tab bar at the bottom, Status tab showing "hotspot on, 1 client" -->

## What you can do over the hotspot

| Works | Only over the USB cable |
|---|---|
| all settings (Video, Camera, Image, Radio, Telemetry, DVR, OSD) | **Format card** |
| live picture | **Boot mode → Always FPV** |
| download and play recordings | installing scripts, the blackbox self-test |
| presets, backup, logs, `fpv` commands | |

The page greys out the USB-only buttons when you're on the hotspot.

**Recordings:** **Download** saves the file with the phone's browser, and **Play** opens it in a new tab. `http://10.0.0.1/recordings` is a lighter page with only the recordings list. It's handy for reviewing a crash at the field.

![DVR tab on the phone](/img/tutorial/08-phone-dvr.png)
<!-- SHOT 08-phone-dvr: phone screenshot, DVR tab file list with Play / Download -->

**Changing radio settings over the hotspot:** they're saved and used when you go back to FPV. If you change the channel or link ID, change the ground station too (part 3).

## Hotspot settings

The Status tab, under the hotspot panel (applied **next hotspot**, i.e. the next time you switch it on):

| Setting | Default | What it does |
|---|---|---|
| `hotspot_ssid` | rkfpv-XXXX (generated) | network name |
| `hotspot_pass` | random | WPA2 password, 8–63 characters |
| `hotspot_channel` | 36 | 36–161 = 5 GHz; 1 / 6 / 11 = 2.4 GHz. **Pick the band your antenna is made for.** |
| `hotspot_country` | US | two-letter country code; decides which 5 GHz channels may run an access point |

Set `hotspot_country` to where you are. Some 5 GHz channels aren't allowed for access points in some countries, and then the hotspot won't start on them.

## The RTL8812CU: no 5 GHz hotspot yet

**RTL8812CU cards don't bring up the 5 GHz hotspot yet** (issue #16). The 2.4 GHz channels haven't been tested on the 8812CU, and they're only safe with a 2.4 GHz antenna, which a 5.8 GHz FPV antenna isn't. With an 8812CU, use the USB cable (part 2) for now, or an 8812AU / 8812EU card if you need the hotspot.

## Checklist

- [ ] Hotspot name and password noted (Status tab over USB)
- [ ] `hotspot_country` set; `hotspot_channel` in your antenna's band
- [ ] BOOT 2 s → phone joins → http://10.0.0.1/ opens
- [ ] BOOT 2 s again → back to FPV, picture on the ground station

That's the end of the basic series. You now have a flashed, configured air unit with tuned radio and camera, recordings, OSD and flight-controller data. In the next posts I'll go into troubleshooting: what to do about freezes, black screens and brownouts.

**Start over:** [Part 1: Flashing rkfpv](tutorial-01-flash-pico-mini.md)
