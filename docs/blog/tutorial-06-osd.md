---
title: "rkfpv Tutorial 6: The OSD"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 6
---

# rkfpv Tutorial 6: The OSD

rkfpv draws the OSD (flight mode, battery, timer, link quality…) **on the air unit, straight into the video**. So whatever ground station shows the video also shows the OSD: PixelPilot, a Radxa or CoreELEC stick, a PC. Nothing to set up on the ground.

**You will need**

- the configurator (part 2), easiest with **▶ Preview** running
- for battery and flight mode: a flight controller on MAVLink or blackbox (part 7)

**You will learn**

- turning the OSD on and off
- arranging the elements in the OSD tab
- where each element gets its data
- the OSD in the DVR recording

> The OSD is **experimental** in the alpha. It's on by default (`osd = 1`) and works in my flights, but expect rough edges.

## The OSD tab

If you've used Betaflight's OSD tab, you already know this one:

- **Left:** the element list. Tick to show, untick to hide.
- **Right:** the picture. **Drag** an element to move it; it snaps to a character grid.
- **Background:** with the preview running, it's the **live camera picture** with the board's real OSD on it. The dashed boxes are just handles; about a second after you let go, the real OSD follows. Without a preview you get a sky-and-ground wallpaper with sample values.

![OSD tab with live background](/img/tutorial/06-osd-tab.png)
<!-- SHOT 06-osd-tab: desktop, OSD tab with Preview running: element list on the left (all ticked), live picture with dashed handles on the right -->

**Every tick and every drag is saved to the board right away.** There's no Save button on this tab, and no video restart.

**Default layout** puts everything back where it started and turns it all on.

### Alignment

Each element is a box as wide as its longest text. In the **left third** of the picture the text is left-aligned, in the **middle third** centred, in the **right third** right-aligned. So something you put at the right edge stays at the right edge when its text gets longer.

Positions are stored in thousandths of the picture, so the layout doesn't move when you change resolution (720p, 648p60, a 1080p recording).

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

**Flight-controller data comes from one of two places:**

- **MAVLink on UART3**: ArduPilot, PX4, INAV, or Betaflight's MAVLink telemetry (part 7).
- **The Betaflight blackbox** (`blackbox = 1`, and `blackbox_osd = 1`, which is the default): for a Betaflight quad with no UART left for MAVLink. My quad is exactly that, so this is what I fly with. Part 7 has the details.

With neither, the OSD shows **NO FC DATA**, and only the board's own elements (REC, temperature, resolution, crosshair) have values.

ArduPilot and PX4 only send battery and RC messages when a ground station asks for them. `mav_request_hz` (Telemetry tab, default 2) makes the board ask. Nothing gets saved on the flight controller.

## OSD settings

| Setting | Default | What it does |
|---|---|---|
| `osd` | 1 | OSD burned into the video on/off (restart) |
| `osd_layout` | (set by the tab) | position and on/off of every element, `name:on:x:y` |
| `osd_ext_port` | 0 (off) | UDP port where other programs on the board can draw boxes and text (for example object detection; see `docs/extending.md`) |

With `osd = 0` the OSD tab shows a notice and a button to turn it back on.

## OSD in the recording

With `dvr_size = link` (the default), the recording **is** the radio stream, so it has the same OSD you see in the goggles.

For a clean recording without OSD (for Gyroflow), set `dvr_osd = 0`. That only works when the recording has its own encoder (`dvr_size` is a resolution, not `link`). On my Mini, a 1080p recording next to the 720p30 link works; at 648p60 the sensor can't feed a 1080p recording too, so there it's `link` only. If you're stuck on `link`, just turn off the elements you don't want in the video.

## My layout

Battery bottom-left, flight mode and armed state top-left, timer and temperature top-right, link quality bottom-right, crosshair off. Keep the middle of the picture clear: that's where your eyes are when you fly.

![The OSD in the goggles / ground station](/img/tutorial/06-osd-ground.jpg)
<!-- SHOT 06-osd-ground: photo or screenshot of the ground station (PixelPilot / CoreELEC) showing the OSD in flight or on the bench with FC data -->

## Checklist

- [ ] `osd = 1`
- [ ] Elements arranged in the OSD tab, middle of the picture clear
- [ ] FC data shows up (no **NO FC DATA**) once part 7 is wired
- [ ] Checked in a DVR recording

**Next:** [Part 7: Blackbox and MAVLink](tutorial-07-blackbox-mavlink.md)
