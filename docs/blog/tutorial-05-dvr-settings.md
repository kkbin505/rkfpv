---
title: "rkfpv Tutorial 5: DVR Settings"
date: 2026-12-15
lang: en
series: "rkfpv tutorial"
part: 5
---

# rkfpv Tutorial 5: DVR Settings

The air unit can record the video to its TF card. You get the full-quality picture with no radio glitches, which is great for reviewing a crash, sharing a flight, or stabilising in Gyroflow later (part 7). This part covers the **DVR** tab: preparing the card, the recording settings, and getting the files onto your PC.

**You will need**

- a TF card in the board, **inserted before power-on** (Mini A: the same card as the system; Mini B: a card with no system on it, see part 1)
- the configurator over the USB cable (part 2)

**You will learn**

- formatting the card, and why it's ext4
- turning recording on, and recording only while armed
- file length, keeping free space, overwriting old files
- downloading and deleting recordings

![DVR tab](/img/tutorial/05-dvr-tab.png)
<!-- SHOT 05-dvr-tab: DVR tab over USB: recording state, "x GB free of y GB", file list with a few rec_ files, settings below -->

## Prepare the card

- **Mini A:** nothing to do. The first boot already turned the rest of the system card into the recordings partition.
- **Mini B / Pro:** a new card has to be formatted once. Click **Format card** in the DVR tab, or:

  ```sh
  fpv dvr format --yes
  ```

  **This erases the card.** Formatting only works over the USB cable, not from the hotspot.

If the DVR tab says **card not ext4**, the card hasn't been formatted for recordings yet.

### Why ext4 and not exFAT?

ext4 has a **journal**. If the battery is unplugged in the middle of a recording, or you crash, the file system stays consistent. exFAT has no journal, so a power cut at the wrong moment can damage the card's file system, and you lose more than the last file. The downside: Windows can't open ext4 directly. That's why you download recordings through the configurator (below) instead of putting the card in a card reader.

The recordings themselves are **fragmented MP4**: a power cut loses at most the last second or two, and the rest of the file still plays.

## Turn recording on

DVR is **off by default** (it uses RAM, and the Mini only has 64 MB). Set `dvr` to 1 and Save. From the next FPV start the board records automatically.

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

`dvr_trigger = arm` saves you from scrolling through minutes of video of the quad sitting on the ground. The arm signal comes from the flight controller, either from the Betaflight **blackbox** or from **MAVLink** telemetry (part 7). Without one of those connections, use `always`.

```sh
fpv set dvr_trigger arm dvr_arm_tail 5
```

There's no video before arming: the Mini doesn't have the RAM to keep a pre-recording buffer.

![DVR settings](/img/tutorial/05-dvr-settings.png)
<!-- SHOT 05-dvr-settings: DVR tab settings section: dvr = 1, dvr_trigger = arm, dvr_arm_tail 5, dvr_segment, dvr_min_free, dvr_overwrite -->

## What gets recorded: dvr_size

| `dvr_size` | Meaning |
|---|---|
| **link** (default) | records **the radio stream itself**: same resolution, bitrate and OSD as your goggles. No extra RAM. |
| 1920x1080, 1280x720, 2304x1296 | a **second encoder** makes a separate, higher-quality recording. Needs much more RAM. |

**On the Mini, keep `link`.** The second encoder doesn't fit in 64 MB of RAM alongside everything else. `dvr_bitrate`, `dvr_rc`, `dvr_gop` and `dvr_osd = 0` (a clean recording without OSD) only apply with a second encoder. With `link`, the recording always has the OSD burned in, because that's what the radio stream carries.

## Start, stop and status

In FPV mode the DVR tab shows the recording state:

- **● REC**: recording, with the MB written
- **waiting for keyframe**: recording starts at the next keyframe, usually within a second
- **card full** / **error**: check the card

**Start recording** / **Stop recording** work while `dvr` is on. In debug mode on the bench FPV isn't running, so these buttons are greyed out, but you can still download and delete files.

If the status shows **frames dropped (card too slow?)**, use a faster card (A1 / U3).

## Download and delete

The file list shows every recording with its size. Files are named `rec_SSSS_NN.mp4`: **SSSS** counts power-ups (sessions), **NN** counts files within that session. A blackbox log, if you use one, sits next to its video as `rec_SSSS_NN.bbl` (part 7).

- **Over the USB cable:** **Download** asks where to save and copies the file over USB. **Download all** gets everything.
- **Over the hotspot (part 8):** Download saves with the phone's browser; **Play** opens the file in a new tab. There's also a lighter page with only the recordings at `http://10.0.0.1/recordings`.
- **Delete** / **Delete all** remove files from the card.

The file that is being recorded can't be downloaded or deleted.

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
- [ ] `dvr_size = link` on the Mini
- [ ] A test recording downloaded and played on the PC

**Next:** [Part 6: OSD](tutorial-06-osd.md)
