---
title: "rkfpv Tutorial 6: The OSD"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 6
---

# rkfpv Tutorial 6: The OSD

rkfpv draws its OSD (flight mode, battery, timer, link quality…) **on the air unit, straight into the video**. Any ground station that shows the video therefore shows the OSD too: PixelPilot, the Radxa or CoreELEC stick, a PC. Nothing needs to be set up on the ground. This part shows how to place the elements, where their data comes from, and how it ends up in the recording.

**You will need**

- the configurator (part 2); with **▶ Preview** running it's easiest
- for battery and flight-mode data: a flight controller connected by MAVLink or blackbox (part 7)

**You will learn**

- turning the OSD on and off
- arranging the elements in the OSD tab
- what each element shows, and where its data comes from
- OSD in the DVR recording

> The OSD is **experimental** in the alpha. It's on by default (`osd = 1`) and works in my flights, but expect rough edges.

## The OSD tab

The **OSD** tab works like Betaflight's:

- **Left:** the element list. **Tick an element to show it**, untick to hide it.
- **Right:** the picture. **Drag** an element to move it; it snaps to a character grid.
- **Background:** with the preview running, it's the **live camera picture** with the OSD drawn by the board itself. The dashed boxes are the handles you drag, and about a second after you let go the real OSD follows. Without a preview the background is a sky-and-ground wallpaper with sample values.

![OSD tab with live background](/img/tutorial/06-osd-tab.png)
<!-- SHOT 06-osd-tab: desktop, OSD tab with Preview running: element list on the left (all ticked), live picture with dashed handles on the right -->

**Every tick and every drag is saved to the board immediately.** There's no Save button here. With FPV or the preview running it applies right away, without a video restart.

**Default layout** puts every element back to its default position and turns them all on.

### Alignment

Each element is a box as wide as its longest text. In the **left third** of the picture the text is left-aligned, in the **middle third** centred, and in the **right third** right-aligned. So an element at the right edge stays at the right edge when its text gets longer.

Positions are stored in thousandths of the picture, so the layout stays the same when you change resolution (720p, 648p60, a 1080p recording).

![Dragging an element](/img/tutorial/06-osd-drag.png)
<!-- SHOT 06-osd-drag: OSD tab, the battery element being dragged to a new position, snap grid visible -->

## The elements

| Element | Shows | Data from |
|---|---|---|
| Flight mode | ACRO, STABILIZE, RTL… | flight controller |
| Armed / disarmed | ARMED / DISARMED | flight controller |
| Recording | REC while the DVR records | the board |
| Flight timer | time since arming | flight controller (arm) |
| CPU temperature | the RV1103's temperature | the board |
| Battery V / A / % | voltage, current, percentage | flight controller |
| Used capacity | mAh used | flight controller (or counted by the board from current) |
| Resolution / fps | e.g. 1152x648 60 | the board |
| Uplink RSSI / LQ | the ground-to-air radio link | wfb-ng |
| RC link quality | your RC receiver's link quality | flight controller |
| Crosshair | a centre mark | — |

**Where the flight-controller data comes from:**

- **MAVLink on UART3**: ArduPilot, PX4, INAV, or Betaflight's MAVLink telemetry (part 7).
- **The Betaflight blackbox** (`blackbox_osd = 1`, default on): for a Betaflight quad with no free UART for MAVLink. The board decodes the blackbox log it records anyway and takes battery, current, RSSI and flight mode from it (part 7).

Without either, the OSD shows **NO FC DATA**, and only the board's own elements (REC, temperature, resolution, crosshair) have values.

For ArduPilot and PX4: they only send battery and RC messages when a ground station asks. `mav_request_hz` (Telemetry tab, default 2) makes the board ask for them. Nothing is saved on the flight controller.

## OSD settings

| Setting | Default | What it does |
|---|---|---|
| `osd` | 1 | OSD burned into the video on/off (restart) |
| `osd_layout` | (set by the tab) | position and on/off of every element, `name:on:x:y` |
| `osd_ext_port` | 0 (off) | UDP port where other programs on the board can draw boxes and text (for example object detection; see `docs/extending.md`) |

If `osd = 0`, the OSD tab shows a notice with a button to turn it on.

## OSD in the recording

With `dvr_size = link` (the default, and the only practical choice on the Mini), the recording **is** the radio stream, so it has the same OSD as your goggles.

If you want a clean recording without OSD, for example for Gyroflow, set `dvr_osd = 0`. This only works with a separate recording encoder (`dvr_size` not `link`), which needs more RAM than the Mini has. On the Mini, the alternative is to turn the OSD elements you don't need off.

## A tidy layout for FPV

What I use: the battery in the bottom-left corner, flight mode and armed state top-left, timer and temperature top-right, link quality bottom-right, and the crosshair off. Keep the centre of the picture clear; that's where you're looking when you fly.

![The OSD in the goggles / ground station](/img/tutorial/06-osd-ground.jpg)
<!-- SHOT 06-osd-ground: photo or screenshot of the ground station (PixelPilot / CoreELEC) showing the OSD in flight or on the bench with FC data -->

## Checklist

- [ ] `osd = 1`
- [ ] Elements arranged in the OSD tab, centre of the picture clear
- [ ] FC data appears (no **NO FC DATA**) once part 7 is wired
- [ ] Checked in a DVR recording

**Next:** [Part 7: Blackbox and MAVLink](tutorial-07-blackbox-mavlink.md)
