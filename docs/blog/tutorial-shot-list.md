# rkfpv tutorial: shot list and video storyboard

Every image placeholder in the posts, in order. File names match the `![...](/img/tutorial/...)` links in both the English and Chinese posts, so one set of pictures serves both.

Conventions: **desktop** screenshots at about 1280 px wide, browser zoom 100 %, light theme; **phone** screenshots in portrait. Blur the real hotspot password. Configurator = the board's own page at http://10.0.0.1/ (alpha-rc2).

## Part 1: Flashing rkfpv to a Luckfox Pico Mini A or B
Post: `tutorial-01-flash-pico-mini.md` / `tutorial-01-flash-pico-mini.zh.md`

| # | File | What to show |
|---|---|---|
| 1.1 | `01-mini-a-vs-b.jpg` (photo) | photo, Mini A and Mini B side by side, top side up, arrow on the SPI NAND chip of the Mini B |
| 1.2 | `01-release-page.png` (desktop) | GitHub release page, assets list expanded, highlight the mini-a and mini-b images and SHA256SUMS-images |
| 1.3 | `01-etcher.png` (desktop) | balenaEtcher (or Rufus) with rkfpv-<version>-mini-a-sd_update.img and the TF card selected, just before Flash |
| 1.4 | `01-soctoolkit.png` (desktop) | SocToolKit main window, chip RV1103 selected, device found in maskrom, image loaded, Download button highlighted |
| 1.5 | `01-boot-button.jpg` (photo) | close-up photo of a finger on the BOOT button of the Mini B while plugging in the cable |
| 1.6 | `01-status-version.png` (desktop) | configurator Status tab over USB, highlight the "firmware <version>" line and the Debug mode badge |

**Video:** Show both boards, point at the NAND chip. Screen-record the release page and the SHA256 check. Mini A: Etcher write. Mini B: hold BOOT while plugging in, SocToolKit Download. End on the Status tab with the version.

## Part 2: Connecting the Air Unit to the Configurator
Post: `tutorial-02-connect-configurator.md` / `tutorial-02-connect-configurator.zh.md`

| # | File | What to show |
|---|---|---|
| 2.1 | `02-status.png` (desktop) | desktop, http://10.0.0.1/ Status tab after connecting; highlight the mode badge (Debug), firmware version, temperature, memory |
| 2.2 | `02-save.png` (desktop) | Video tab, bitrate changed (orange), the "1 unsaved change" bar with Save / Revert visible |
| 2.3 | `02-tags.png` (desktop) | Radio tab, close-up of a few rows showing the live / link tags and the "(default …)" hint |
| 2.4 | `02-preview.png` (desktop) | desktop, Image tab open with the Preview panel showing live video on the right |

**Video:** Explain the three modes with the board in hand. Plug in without the WiFi card, open 10.0.0.1, tour the tabs, change one value (orange → Save), point at the live/restart/link tags, open Preview, save a backup.

## Part 3: Radio Settings and RTL8812 Best Practice
Post: `tutorial-03-radio-settings.md` / `tutorial-03-radio-settings.zh.md`

| # | File | What to show |
|---|---|---|
| 3.1 | `03-radio-tab.png` (desktop) | desktop, Radio tab, whole form visible (channel … link_id), defaults loaded |
| 3.2 | `03-txpower.png` (desktop) | Radio tab, the three txpower rows, highlight the "in use" tag on the row for the plugged-in card (FPV mode or after a flight) |
| 3.3 | `03-recommended.png` (desktop) | Radio tab after entering MCS 1, FEC 8/16, STBC/LDPC 0, changed rows orange, before Save |
| 3.4 | `03-video-slices.png` (desktop) | Video tab, bitrate 3800 and slice_bytes 1300 entered, highlight the slice_bytes description |

**Video:** Walk down the Radio tab top to bottom. TX power: show the in-use tag, say the level/2 = dBm rule. Draw the FEC 8/16 idea (16 boxes, cross out 8). Enter the recommended settings, Save, Restart for slices. Show the wall-test table.

## Part 4: Camera Settings
Post: `tutorial-04-camera-settings.md` / `tutorial-04-camera-settings.zh.md`

| # | File | What to show |
|---|---|---|
| 4.1 | `04-camera-tab.png` (desktop) | Camera tab, video_mode dropdown open showing 720p30 / 1080p30 / 1296p30 / 648p60 / custom; mirror and flip below |
| 4.2 | `04-image-exposure.png` (desktop) | Image tab, Exposure section with isp_exp_max set to 6, isp_metering bottom_strong, preview visible on the right |
| 4.3 | `04-live-tab.png` (desktop) | Live tab, big preview of an outdoor scene through a window, sliders below |
| 4.4 | `04-iq.png` (desktop) | Image tab, IQ file section with stock / custom switch, upload, history |

**Video:** Camera tab: switch to 648p60, Restart. Image tab with Preview: drag isp_exp_max from 30 to 6 while waving a hand in front of the lens (blur disappears). Live tab outdoors through a window. IQ section briefly.

## Part 5: DVR Settings
Post: `tutorial-05-dvr-settings.md` / `tutorial-05-dvr-settings.zh.md`

| # | File | What to show |
|---|---|---|
| 5.1 | `05-dvr-tab.png` (desktop) | DVR tab over USB: recording state, "x GB free of y GB", file list with a few rec_ files, settings below |
| 5.2 | `05-dvr-settings.png` (desktop) | DVR tab settings section: dvr = 1, dvr_trigger = arm, dvr_arm_tail 5, dvr_segment, dvr_min_free, dvr_overwrite |
| 5.3 | `05-dvr-files.png` (desktop) | DVR tab file list, a recording and its .bbl, Download / Play / Delete buttons highlighted |

**Video:** Format the card (Mini B), turn dvr on, set trigger arm. Power-cycle in FPV, show REC in the OSD. Back on USB: download a file and play it.

## Part 6: The OSD
Post: `tutorial-06-osd.md` / `tutorial-06-osd.zh.md`

| # | File | What to show |
|---|---|---|
| 6.1 | `06-osd-tab.png` (desktop) | desktop, OSD tab with Preview running: element list on the left (all ticked), live picture with dashed handles on the right |
| 6.2 | `06-osd-drag.png` (desktop) | OSD tab, the battery element being dragged to a new position, snap grid visible |
| 6.3 | `06-osd-ground.jpg` (photo) | photo or screenshot of the ground station (PixelPilot / CoreELEC) showing the OSD in flight or on the bench with FC data |

**Video:** OSD tab with Preview: untick/tick an element, drag the battery to a corner, watch the real OSD follow. Default layout button. Show the result on the ground station.

## Part 7: Blackbox and MAVLink
Post: `tutorial-07-blackbox-mavlink.md` / `tutorial-07-blackbox-mavlink.zh.md`

| # | File | What to show |
|---|---|---|
| 7.1 | `07-pins.jpg` (photo) | close-up photo of the Mini header, pins 10, 12, 13 and GND labelled, wires to the FC |
| 7.2 | `07-telemetry.png` (desktop) | Telemetry tab with telemetry_enabled true, baud 115200, remote_enabled false and its description |
| 7.3 | `07-betaflight.png` (desktop) | Betaflight Configurator: Ports tab with the UART set to Blackbox logging at 1500000, and the Blackbox tab with Serial port selected |
| 7.4 | `07-blackbox-settings.png` (desktop) | DVR tab, blackbox = 1, blackbox_baud 1500000, blackbox_osd 1; file list showing a .mp4 with its .bbl |

**Video:** Close-up of the header wiring. Loopback jumper + selftest output. Betaflight Ports/Blackbox tabs. rkfpv settings. Arm on the bench, disarm, show the .bbl next to the .mp4.

## Part 8: WiFi Hotspot Mode
Post: `tutorial-08-wifi-hotspot.md` / `tutorial-08-wifi-hotspot.zh.md`

| # | File | What to show |
|---|---|---|
| 8.1 | `08-boot-press.jpg` (photo) | photo of a finger holding BOOT on the finished air unit (with antennas), for the video: count 2 seconds |
| 8.2 | `08-status-hotspot.png` (desktop) | Status tab over USB, WiFi hotspot panel with SSID rkfpv-XXXX and password (blur the real password), hotspot settings below |
| 8.3 | `08-phone.png` (phone) | phone screenshot, configurator over the hotspot: preview on top, tab bar at the bottom, Status tab showing "hotspot on, 1 client" |
| 8.4 | `08-phone-dvr.png` (phone) | phone screenshot, DVR tab file list with Play / Download |

**Video:** Hold BOOT 2 s on the finished unit (count aloud). Join the WiFi on the phone, open 10.0.0.1, change a setting, play a recording. Hold BOOT 2 s again, picture back on the ground station.
