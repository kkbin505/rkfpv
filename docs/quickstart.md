# rkfpv quick start

From a bare board to a picture on your ground station.

> **Alpha software.** Expect bugs. Do not fly where losing the picture would put people or property at risk. Bench-test every new image before you fly it.

<!-- PHOTO: hero shot. A finished air unit (board + camera + WiFi card + antenna), ideally on a quad. Save as docs/img/quickstart/hero.jpg -->

## 1. What you need

| Part | Supported |
|---|---|
| Board | **Luckfox Pico Mini** (RV1103, boots from a TF card) or **Luckfox Pico Pro** (RV1106G2, boots from onboard flash) |
| Camera | **SC3336** (the Luckfox camera module) |
| WiFi card | Tested: **RTL8812AU**, **RTL8812CU**, **RTL8812EU**. Should work, not yet tested: RTL8822CU (same driver as the 8812CU). The driver is picked automatically from the card's USB ID. |
| Power | a **5 V BEC** able to supply the WiFi card. At high TX power these cards draw well over an amp. |
| TF card | Mini: the system and recordings, 8 GB or more, A1 class recommended. Pro: optional, for recordings. |
| Ground station | anything that runs OpenIPC's wfb-ng ground side: **PixelPilot** (Android), the OpenIPC / Radxa ground station images, or a Linux PC (`gs/` in this repo) |

<!-- TODO: name the exact card modules you tested (brand / board), with the TX power you recommend for each. -->

<!-- PHOTO: all the parts laid out side by side, labelled. Save as docs/img/quickstart/parts.jpg -->

## 2. Flash the firmware

Download the image for your board from the [Releases page](https://github.com/kkbin505/rkfpv/releases), and check it against `SHA256SUMS-images`.

### Pico Mini (TF card)

Write `rkfpv-<version>-mini-sd_update.img` to the TF card:

- **Windows**: Luckfox **SocToolKit** in SD card mode, or any raw image writer such as balenaEtcher or Rufus.
- **Linux / macOS**: `dd`. Double-check the device name, because this erases it:

  ```sh
  sudo dd if=rkfpv-<version>-mini-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
  ```

Put the card in the Mini. On the first boot the rest of the card becomes the recordings partition. This takes a moment.

<!-- TODO: confirm SocToolKit SD-card mode and balenaEtcher both work with sd_update.img, and remove the one that does not. -->
<!-- PHOTO: SocToolKit (or Etcher) with the image selected, just before writing. Save as docs/img/quickstart/flash-mini.png -->

### Pico Pro (onboard flash)

1. Install Luckfox **SocToolKit** (Windows) and its USB driver.
2. **Hold the BOOT button** while you plug the board into the PC by USB. The board starts in maskrom mode.
3. In SocToolKit choose **RV1106**, load `rkfpv-<version>-pro-update.img`, and click **Download**.
4. Unplug, then plug in again normally.

On Linux, `upgrade_tool uf rkfpv-<version>-pro-update.img` does the same; it needs root.

Recordings go to a TF card in the slot. Insert it **before power-on**, because a card inserted later is not seen. A new card has to be formatted once: **Format card** in the configurator's DVR tab, or `fpv dvr format --yes`.

<!-- PHOTO: SocToolKit with RV1106 selected and update.img loaded. Save as docs/img/quickstart/flash-pro.png -->
<!-- PHOTO: close-up of the Pro's BOOT button, with a finger on it. Save as docs/img/quickstart/boot-button.jpg -->

## 3. Wiring

The board has **one USB-C port**. In flight it drives the WiFi card. On the bench it connects to your PC. At power-up the board decides which one it is talking to (section 4).

| Connection | Board pin | Connect to |
|---|---|---|
| WiFi card | USB-C (D+ / D−) | WiFi card USB data |
| Power | 5 V + GND | 5 V BEC. Power the WiFi card from the BEC too, and connect all grounds. |
| Telemetry (MAVLink, optional) | UART3: TX GPIO1_D0, RX GPIO1_D1 | FC UART set to MAVLink at 115200: board TX to FC RX, board RX to FC TX |
| Blackbox (optional) | UART4 **RX** GPIO1_C4: **Mini header pin 10, Pro header pin 7** | FC TX of a UART set to *Blackbox logging* ([blackbox.md](blackbox.md)) |

All signal pins are 3.3 V.

<!-- TODO: add the header pin numbers for UART3 on the Mini and the Pro, and the 5 V / GND pins you use. -->
<!-- TODO: describe how the WiFi card is wired to the USB-C port (adapter or soldered wires) and where its 5 V comes from. -->
<!-- PHOTO: Mini fully wired (camera, WiFi card, BEC, FC wires), top view, wires labelled. Save as docs/img/quickstart/wiring-mini.jpg -->
<!-- PHOTO: Pro fully wired, same view. Save as docs/img/quickstart/wiring-pro.jpg -->
<!-- PHOTO: close-up of the header pins with UART3 / UART4 / power marked. Save as docs/img/quickstart/pins.jpg -->

## 4. Power-up: three modes

| Mode | How you get there | What it does |
|---|---|---|
| **FPV** | power up with **no PC** on the USB port | the WiFi card transmits video and telemetry |
| **Debug** (USB) | power up **plugged into a PC** | no video link; the board is a small network device at **http://10.0.0.1/** |
| **Hotspot** | in FPV mode, **hold BOOT for 2 s** | the WiFi card becomes an access point for your phone; hold BOOT for 2 s again to go back to FPV |

At power-up the board waits up to 10 seconds for a PC before it starts FPV.

**Hotspot safety:** the hotspot uses 5 GHz channel 36 by default. Only use a channel in the band your antenna is made for: transmitting on the wrong band can damage the card.

## 5. Settings: the web configurator

### Over the USB cable (debug mode)

1. Plug the board into your PC with the WiFi card removed, then power it.
2. Open **http://10.0.0.1/** in Chrome or Edge. No driver or app is needed on Windows 10/11 or Linux.

The Status tab shows the firmware version, the mode and the board temperature. Settings are grouped by tab (Video, Camera, Image, Radio, Telemetry, DVR). Each setting explains itself, and changes are checked before they are saved.

<!-- PHOTO: screenshot of the Status tab over USB. Save as docs/img/quickstart/web-status.png -->

### Over the hotspot (phone)

1. In FPV mode, hold **BOOT** for 2 s.
2. Join the WiFi network **rkfpv-XXXX**. The network name and password are created on the first boot. Find them in the configurator's Status tab over USB, or with `fpv hotspot status`.
3. Open **http://10.0.0.1/**. You can change settings, watch live video and download recordings.

<!-- PHOTO: phone screenshot of the configurator over the hotspot. Save as docs/img/quickstart/web-phone.png -->

### Command line

Over USB (`adb shell`), every setting is also available as a command:

```sh
fpv status            # mode, video, radio, memory, temperature
fpv get               # all settings
fpv set bitrate 4000  # change one (several pairs at once also work)
fpv help
```

## 6. Ground station

Defaults, which match OpenIPC:

| Setting | Default |
|---|---|
| Channel | **161** (5.805 GHz), 20 MHz |
| Link ID | 7669206 |
| Key | OpenIPC's default key pair |
| Video | H.265, 1280x720, 30 fps, 3.5 Mbit/s, RTP on UDP 5600 |

- **PixelPilot**: set channel 161 and keep the default key. The picture should appear within a few seconds of powering the air unit.
- **OpenIPC / Radxa ground station**: channel 161, default `gs.key`.
- **Linux PC with an RTL8812AU or CU**: `gs/build.sh`, then `sudo gs/gs_start.sh` and `gs/view.sh`.

**About the default key:** it is public. Anyone with an OpenIPC ground station on your channel can watch your video, and anyone transmitting with that key can send packets to your air unit. [keys.md](keys.md) explains how to use your own key pair.

<!-- PHOTO: PixelPilot (or another ground station) showing the rkfpv picture. Save as docs/img/quickstart/gs-picture.jpg -->

## 7. First checks on the bench

- [ ] **Picture** on the ground station, with no tearing when you pan the camera.
- [ ] **TX power**: start low on the bench. The card gets hot without airflow, so give it a fan or a heatsink. Radio tab, one setting per card type.
- [ ] **DVR** (optional): turn DVR on in the DVR tab, power-cycle, record a minute, and download the file from the DVR tab.
- [ ] **OSD voltage** (optional, MAVLink FC): turn OSD on in the Video tab. The OSD is still experimental.
- [ ] **Range**: walk-test with the quad on the ground before the first flight.

## 8. Known issues (alpha)

- Not yet tested: the USB page and its live preview on **Windows** (RNDIS) and **macOS** (no RNDIS driver: use the hotspot); the captive-portal popup on phones.
- Pro: a TF card inserted after power-on is not seen.
- The Mini has 64 MB of RAM. Running extra programs on it can cost frames.
- The OSD burned into the video is experimental and off by default.

<!-- TODO: update this list for each release from the release notes. -->

## 9. Reporting a bug

Open an [issue on GitHub](https://github.com/kkbin505/rkfpv/issues) with:

1. what you did, what you expected, and what happened;
2. board, camera, WiFi card, ground station;
3. the output of these commands, from `adb shell` with the board on USB:

   ```sh
   fpv version
   fpv status
   fpv log rkfpv 200
   fpv log fpv 100
   ```

## 10. Legal

You are responsible for using a channel, bandwidth and TX power that are legal where you fly, and for following your local drone rules. rkfpv's defaults are not tuned for any country.

rkfpv's own code is MIT licensed. The firmware images also contain third-party software under its own licenses (see [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md)); each release includes the matching source.
