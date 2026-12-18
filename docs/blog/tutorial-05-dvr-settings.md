---
title: "rkfpv Tutorial 5: DVR Settings"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 5
---

# rkfpv Tutorial 5: DVR Settings

The air unit can record video to its own TF card: full quality, no radio glitches. Good for reviewing a crash, sharing a flight, or stabilising in Gyroflow later (part 7). This part is about the **DVR** tab: preparing the card, the recording settings, and getting the files onto your PC.

**You will need**

- a TF card in the board, **inserted before power-on** (Mini A: the system card itself; Mini B: a card with no system on it, see part 1)
- the configurator over the USB cable (part 2)

**You will learn**

- formatting the card, and why it's ext4
- turning recording on, and recording only while armed
- file length, free space, overwriting old files
- downloading and deleting recordings

![DVR tab](/img/tutorial/05-dvr-tab.png)
<!-- SHOT 05-dvr-tab: DVR tab over USB: recording state, "x GB free of y GB", file list with a few rec_ files, settings below -->

## The card

Use a decent card. My first card was an old generic 4 GB one, and it died under DVR writes (I/O errors, the kernel timing out on the card). I swapped it for an **A1 16 GB** card and haven't had a problem since.

- **Mini A:** nothing to do. The first boot already turned the rest of the system card into the recordings partition.
- **Mini B / Pro:** a new card has to be formatted once. Click **Format card** in the DVR tab, or:

  ```sh
  fpv dvr format --yes
  ```

  **This erases the card.** Formatting only works over the USB cable, not from the hotspot.

If the DVR tab says **card not ext4**, the card hasn't been formatted for recordings yet.

### Why ext4 and not exFAT?

ext4 has a **journal**. Pull the battery mid-recording or crash, and the file system stays consistent. exFAT has no journal: a power cut at the wrong moment can break the card's file system, and then you lose more than the last file. The downside is that Windows can't open ext4, so you download recordings through the configurator (below), not with a card reader.

The recordings are **fragmented MP4**: a power cut loses at most the last second or two, and the rest of the file still plays.

## Turn recording on

DVR is **off by default** (it uses RAM, and the Mini only has 64 MB). Set `dvr` to 1 and Save. From the next FPV start the board records on its own.

```sh
fpv set dvr 1
```

| Setting | Default | What it does |
|---|---|---|
| `dvr` | 0 | DVR on/off. On = record from FPV start. |
| `dvr_trigger` | always | **always** = from FPV start; **arm** = only from arming until `dvr_arm_tail` seconds after disarming |
| `dvr_arm_tail` | 5 s | with `arm`: keep recording after disarming (landing, crash) |
| `dvr_usb` | 0 | also record in debug mode on the bench (off: no recordings on the desk unless you press Start) |
| `dvr_segment` | 600 s | length of each file; the next file starts at the next keyframe |
| `dvr_min_free` | 300 MB | space to keep free on the card |
| `dvr_overwrite` | 1 | when the card is full: 1 = delete the oldest recordings; 0 = stop recording |
| `dvr_format` | mp4 | mp4 (fragmented, plays after a power cut) or ts |

### Recording only while armed

`dvr_trigger = arm` saves you from scrolling through minutes of the quad sitting on the ground. The arm signal comes from the flight controller, either the Betaflight **blackbox** or **MAVLink** telemetry (part 7). Without one of those, use `always`.

```sh
fpv set dvr_trigger arm dvr_arm_tail 5
```

There's no video from before arming: the Mini doesn't have the RAM for a pre-record buffer. The new file also opens a little after you arm. In my logs that was 0.1–0.5 s, so the first moment of the takeoff can be missing.

![DVR settings](/img/tutorial/05-dvr-settings.png)
<!-- SHOT 05-dvr-settings: DVR tab settings section: dvr = 1, dvr_trigger = arm, dvr_arm_tail 5, dvr_segment, dvr_min_free, dvr_overwrite -->

## What gets recorded: dvr_size

| `dvr_size` | Meaning |
|---|---|
| **link** (default) | records **the radio stream itself**: same resolution, bitrate and OSD as your goggles. No extra RAM. |
| 1920x1080, 1280x720, 2304x1296 | a **second encoder** makes a separate, higher-quality recording. Uses more RAM. |

`link` is the safe choice and works with every `video_mode`. With `link` the OSD is always in the recording, because the radio stream carries it.

A separate recording gives you a much nicer file. My flight setup is 720p30 on the link plus a 1920x1080 recording at 10000 kbit/s VBR with `dvr_osd = 0` (no OSD, clean for Gyroflow):

```sh
fpv set dvr_size 1920x1080 dvr_bitrate 10000 dvr_rc vbr dvr_osd 0
```

Things to know before you do the same:

- It doesn't work with **648p60**: the sensor can't do 60 fps and a 1080p recording at the same time.
- The RV1103 (Mini) handles it: I tested 1080p at 10 Mbit/s on 2026-12-17.
- The RV1106 (Pico Pro / Max) has much more headroom: it handled DVR up to 35 Mbit/s. The setting currently stops at 20000 kbit/s, though.
- I also tried 15000 kbit/s: after 3–5 minutes the ground station lost video. I haven't found out why yet, so I stay at 10000.

`dvr_bitrate`, `dvr_rc`, `dvr_gop` and `dvr_osd` only apply with a second encoder.

## Start, stop and status

In FPV mode the DVR tab shows the recording state:

- **● REC**: recording, with the MB written
- **waiting for keyframe**: recording starts at the next keyframe, usually within a second
- **card full** / **error**: check the card

**Start recording** / **Stop recording** work while `dvr` is on. In debug mode on the bench FPV isn't running, so these buttons are greyed out, but you can still download and delete files.

If the status shows **frames dropped (card too slow?)**, get a faster card (A1 / U3).

## Download and delete

The file list shows every recording with its size. Files are named `rec_SSSS_NN.mp4`: **SSSS** counts power-ups (sessions), **NN** counts files within that session. If you use the blackbox, its log sits next to the video as `rec_SSSS_NN.bbl` (part 7).

- **Over the USB cable:** **Download** asks where to save and copies the file over USB. **Download all** gets everything.
- **Over the hotspot (part 8):** Download saves with the phone's browser; **Play** opens the file in a new tab. There's also a lighter page with only the recordings at `http://10.0.0.1/recordings`.
- **Delete** / **Delete all** remove files from the card.

The file being recorded right now can't be downloaded or deleted.

![File list with download buttons](/img/tutorial/05-dvr-files.png)
<!-- SHOT 05-dvr-files: DVR tab file list, a recording and its .bbl, Download / Play / Delete buttons highlighted -->

From the command line:

```sh
fpv dvr status
fpv dvr list
fpv dvr start        # / stop
```

## Checklist

- [ ] Card inserted before power-on; formatted (Mini B / Pro)
- [ ] `dvr = 1`; `dvr_trigger` = `arm` if the FC is connected, `always` if not
- [ ] `dvr_size`: `link`, or a separate 1080p recording (10000 kbit/s)
- [ ] A test recording downloaded and played on the PC

**Next:** [Part 6: OSD](tutorial-06-osd.md)
