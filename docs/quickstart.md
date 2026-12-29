# rkfpv quick start

From a bare board to a picture on your ground station.

> **Alpha software.** Expect bugs. Do not fly where losing the picture would put people or property at risk. Bench-test every new image before you fly it.

> **RF safety: never power the WiFi card without an antenna on every antenna port.** Transmitting into an open port can destroy the card's amplifier within seconds. The card transmits as soon as the board starts in FPV mode, so the antennas go on **before** the first power-up, every time.

<!-- PHOTO: hero shot. A finished air unit (board + camera + WiFi card + antenna), ideally on a quad. Save as docs/img/quickstart/hero.jpg -->

## 1. What you need

| Part | Supported |
|---|---|
| Board | **Luckfox Pico Mini A** (RV1103, boots from a TF card), **Luckfox Pico Mini B** (RV1103, boots from its 128 MB SPI NAND), **Luckfox Pico Pro / Max** (RV1106, boots from its SPI NAND) |
| Camera | **SC3336** (the Luckfox camera module), or a GC2093 module ([docs/gc2093.md](gc2093.md)) |
| WiFi card | Tested: **RTL8812AU**, **RTL8812CU**, **RTL8812EU**. Should work, not yet tested: RTL8822CU (same driver as the 8812CU). The driver is picked automatically from the card's USB ID. |
| Antennas | one for each antenna port of the card, made for the band you use (5.8 GHz by default) |
| Power | a **5 V BEC** able to supply the WiFi card. At high TX power these cards draw well over an amp. |
| TF card | Mini A: the system and recordings, 8 GB or more, A1 class recommended. Mini B and Pro: optional, for recordings only. |
| Ground station | anything that runs OpenIPC's wfb-ng ground side: **PixelPilot** (Android), the OpenIPC / Radxa ground station images, or a Linux PC (`gs/` in this repo) |

<!-- TODO: name the exact card modules you tested (brand / board), with the TX power you recommend for each. -->

<!-- PHOTO: all the parts laid out side by side, labelled. Save as docs/img/quickstart/parts.jpg -->

## 2. Flash the firmware

Download the image for your board from the [Releases page](https://github.com/kkbin505/rkfpv/releases), and check it against `SHA256SUMS-images`.

| Board | Image | Where it goes |
|---|---|---|
| Pico Mini A | `rkfpv-<version>-mini-a-sd_update.img` | TF card |
| Pico Mini B | `rkfpv-<version>-mini-b-update.img` | onboard SPI NAND (SocToolKit / `upgrade_tool`) |
| Pico Pro / Max | `rkfpv-<version>-pro-update.img` | onboard SPI NAND (SocToolKit / `upgrade_tool`) |

The Mini A card image also boots a Mini B from its TF slot, if you would rather not touch the NAND.

### Pico Mini A (TF card)

Write `rkfpv-<version>-mini-a-sd_update.img` to the TF card. This erases the whole card.

- **Linux / macOS**: `dd`. Double-check the device name:

  ```sh
  sudo dd if=rkfpv-<version>-mini-a-sd_update.img of=/dev/sdX bs=4M conv=fsync status=progress
  ```

- **Windows**: a raw image writer such as **balenaEtcher** or **Rufus** should work (they write the file byte for byte, like `dd`), and Luckfox's **SocToolKit** has an SD card mode. *Not yet tested with rkfpv images: none of these has been tried on Windows yet. Please report which one worked for you.*

Put the card in the Mini. On the first boot the rest of the card becomes the recordings partition. This takes a moment.

<!-- PHOTO: Etcher (or SocToolKit) with the image selected, just before writing. Save as docs/img/quickstart/flash-mini.png -->

### Pico Mini B and Pico Pro / Max (onboard SPI NAND)

1. **Windows**: install Luckfox **SocToolKit** and its USB driver.
2. **Hold the BOOT button** while you plug the board into the PC by USB. The board starts in maskrom mode. Release BOOT.
3. In SocToolKit choose the chip: **RV1103 for the Mini B**, **RV1106 for the Pro / Max**. Load the image (`rkfpv-<version>-mini-b-update.img` or `rkfpv-<version>-pro-update.img`) and click **Download**.
4. Unplug, then plug in again normally.

On Linux, Luckfox's `upgrade_tool` does the same (maskrom mode as in step 2, needs root):

```sh
sudo upgrade_tool uf rkfpv-<version>-mini-b-update.img     # or ...-pro-update.img
```

On the Mini B the NAND holds the system (rootfs 106 MB) and your settings (userdata 16 MB).

**Recordings on the Mini B and the Pro** go to a TF card in the slot:

- **Mini B: use a card with no system on it.** A bootable card (for example one written with the Mini A image, or Luckfox's own images) takes priority over the NAND: the Mini B then boots from the card, not from your NAND install.
- Insert the card **before power-on**. Pro: a card inserted later is not seen. Mini B: it uses the same kind of device tree, so expect the same; *not yet verified on the Mini B*.
- A new card has to be formatted once: **Format card** in the configurator's DVR tab, or `fpv dvr format --yes`. This erases the card.

<!-- PHOTO: SocToolKit with RV1103 / RV1106 selected and the image loaded. Save as docs/img/quickstart/flash-nand.png -->
<!-- PHOTO: close-up of the BOOT button, with a finger on it. Save as docs/img/quickstart/boot-button.jpg -->

## 3. Wiring

The board has **one USB-C port**. In flight it drives the WiFi card. On the bench it connects to your PC. At power-up the board decides which one it is talking to (section 4).

> **Antennas on before power.** Screw the antennas onto the WiFi card before you connect power for the first time, and never remove them while the card has power.

| Connection | Board pin | Connect to |
|---|---|---|
| WiFi card data | USB-C (D+ / D−) | the card's USB D+ / D− |
| WiFi card power | (not from the board) | 5 V from the BEC; the card's GND to the common ground |
| Board power | Mini A / B: VBUS pin 1 + GND pin 2. Pro / Max: VBUS + GND pins of the header | 5 V BEC |
| Telemetry (MAVLink, optional) | UART3: TX GPIO1_D0, RX GPIO1_D1. Mini A / B: **pin 12 (TX), pin 13 (RX)**. Pro / Max: **pin 19 (TX), pin 20 (RX)** | FC UART set to MAVLink at 115200: board TX to FC RX, board RX to FC TX |
| Blackbox (optional) | UART4 **RX** GPIO1_C4: **Mini header pin 10, Pro header pin 7** | FC TX of a UART set to *Blackbox logging* ([blackbox.md](blackbox.md)) |

All signal pins are 3.3 V. Pin numbers count the way [blackbox.md](blackbox.md) does (Mini: pin 1 = VBUS next to the USB port, down one side and up the other; GND = pins 2 and 21), from the pin diagrams in the Luckfox SDK (`luckfox-config`). The UART3 pin numbers are derived from those diagrams, not yet checked with a meter on every board: compare with the GPIO names printed on Luckfox's pinout.

**WiFi card wiring** (general rule, not yet documented with photos): the card's USB data lines (D+, D−) go to the board's USB-C port, for example through a short USB-C OTG cable or wires soldered to a USB-C plug. The card's 5 V comes from the BEC, not from the board: in host mode the port's 5 V is passed straight through the board with no switch or current limit, and the card can draw well over an amp. Connect the grounds of the BEC, the board and the card together.

<!-- TODO: describe the exact WiFi card wiring used on the test quads (adapter or soldered wires), with a photo. -->
<!-- PHOTO: Mini fully wired (camera, WiFi card, BEC, FC wires), top view, wires labelled. Save as docs/img/quickstart/wiring-mini.jpg -->
<!-- PHOTO: Pro fully wired, same view. Save as docs/img/quickstart/wiring-pro.jpg -->
<!-- PHOTO: close-up of the header pins with UART3 / UART4 / power marked. Save as docs/img/quickstart/pins.jpg -->

## 4. Power-up: three modes

| Mode | How you get there | What it does |
|---|---|---|
| **FPV** | power up with **no PC** on the USB port | the WiFi card transmits video and telemetry |
| **Debug** (USB) | power up **plugged into a PC** | no video link; the board is a small network device at **http://10.0.0.1/** |
| **Hotspot** | in FPV mode, **hold BOOT for 2 s** | the WiFi card becomes an access point for your phone; hold BOOT for 2 s again to go back to FPV |

At power-up the board waits up to 10 seconds for a PC before it starts FPV. **Every FPV and hotspot start transmits: antennas on first.**

If the video program stops, or frames stop arriving for 3 s, the board restarts it on its own (video watchdog). A bad line in `/etc/rkfpv.conf` no longer stops the video: it is logged (`fpv log rkfpv`) and the setting keeps its default. A `size` / `fps` / `sensor` combination that does not fit falls back to 1280x720, 30 fps, sensor auto (also logged).

**Hotspot:**

- It uses 5 GHz channel 36 by default. Only use a channel in the band your antenna is made for: transmitting on the wrong band can damage the card.
- **RTL8812CU cards do not bring up the 5 GHz hotspot yet** (issue #16). Use an RTL8812AU or RTL8812EU card if you need the hotspot. A 2.4 GHz channel (1 / 6 / 11) has not been tested on the 8812CU, and is only safe with a 2.4 GHz antenna.
- If the hotspot does not come up, the board goes back to FPV.

## 5. Settings: the web configurator

### Over the USB cable (debug mode)

1. Unplug the WiFi card, then plug the board into your PC. The PC powers it.
2. Open **http://10.0.0.1/** in Chrome or Edge.
   - Linux: no driver needed (tested).
   - Windows 10/11: the board announces itself as an RNDIS network device, which Windows has a built-in driver for, so no driver should be needed. *Expected, but not yet tested.*
   - macOS: no RNDIS driver; use the hotspot instead.

The Status tab shows the firmware version, the mode, the board temperature and the hotspot name and password. Settings are grouped by tab (Video, Camera, Image, Radio, Telemetry, DVR). Each setting explains itself, and changes are checked before they are saved.

<!-- PHOTO: screenshot of the Status tab over USB. Save as docs/img/quickstart/web-status.png -->

### Over the hotspot (phone)

1. Antennas on, board in FPV mode: hold **BOOT** for 2 s.
2. Join the WiFi network **rkfpv-XXXX**. The network name and a random password (12 or more characters) are created on the first boot. Find them in the configurator's Status tab over USB, or with `fpv hotspot status` (`adb shell`).
3. Open **http://10.0.0.1/**. You can change settings, watch live video and download recordings. (`http://10.0.0.1/recordings` is a lighter page with only the recordings.)

Two things work only over the USB cable, not from the hotspot: **formatting the card** and **Boot mode → Always FPV**. The page disables those buttons on the hotspot.

<!-- PHOTO: phone screenshot of the configurator over the hotspot. Save as docs/img/quickstart/web-phone.png -->

### Command line

Over USB (`adb shell`), every setting is also available as a command. SSH and ADB over the network are switched off in the images: ADB works over the USB cable only.

```sh
fpv status            # mode, video, radio, memory, temperature
fpv get               # all settings
fpv set bitrate 4000  # change one (several pairs at once also work)
fpv help
```

### Camera orientation and OSD

The defaults assume the camera is mounted upright (`mirror = 0`, `flip = 0`). If the picture is upside down, set both to 1 (Camera tab, or `fpv set mirror 1 flip 1`). The OSD is on by default (`osd = 1`); move or hide its elements in the OSD tab.

## 6. Ground station

Defaults, which match OpenIPC:

| Setting | Default |
|---|---|
| Channel | **161** (5.805 GHz), 20 MHz |
| Link ID | 7669206 |
| Key | OpenIPC's default key pair (public, see below) |
| TX power | `auto`: the card's high default (see section 7) |
| Video | H.265, 1280x720, 30 fps, 3.5 Mbit/s, RTP on UDP 5600 |

- **PixelPilot**: set channel 161 and keep the default key. The picture should appear within a few seconds of powering the air unit.
- **OpenIPC / Radxa ground station**: channel 161, default `gs.key`.
- **Linux PC with an RTL8812AU or CU**: `gs/build.sh`, then `sudo gs/gs_start.sh` and `gs/view.sh`.

### The default key is public

rkfpv images ship OpenIPC's default key pair, which is published in OpenIPC's source code. With it:

- anyone with an OpenIPC-compatible ground station on your channel can **watch** your video;
- anyone who transmits on your channel with that key can **jam or spoof** the link: inject fake video, and send packets to your air unit, including telemetry to your flight controller;
- `fpv` commands over the radio link are therefore **off by default** (`remote_enabled = false`). Turning them on with the default key shows a warning. Even when on, only harmless commands are accepted over the radio (read settings and status, `set`, `restart`, start / stop DVR, ...): never format, delete, IQ install or self-test.

Use your own key pair for anything beyond bench tests: [keys.md](keys.md) shows how to make one (`wfb_keygen`) and put it on the air unit and the ground station.

<!-- PHOTO: PixelPilot (or another ground station) showing the rkfpv picture. Save as docs/img/quickstart/gs-picture.jpg -->

## 7. First checks on the bench

- [ ] **Antennas** on the WiFi card, on every port.
- [ ] **Picture** on the ground station, with no tearing when you pan the camera.
- [ ] **TX power**: the default (`auto`) is high, close to the card's maximum. Start low on the bench: set the Radio tab's TX power for your card type to a low value. The card gets hot without airflow, so give it a fan or a heatsink.
- [ ] **DVR** (optional): turn DVR on in the DVR tab, power-cycle, record a minute, and download the file from the DVR tab.
- [ ] **OSD voltage** (optional, MAVLink FC or Betaflight blackbox): the OSD is on by default. It is still experimental.
- [ ] **Range**: walk-test with the quad on the ground before the first flight.

## 8. Known issues (alpha)

- PixelPilot: after packet loss the picture can freeze for up to about 1 s (the air unit does not get keyframe requests yet).
- An RTL8812CU as the **ground** card (Linux `rtw88` driver) receives video but cannot send commands to the air unit.
- RTL8812CU as the air card: no 5 GHz hotspot (issue #16).
- Latency has not been measured properly; by eye about 70 ms at 30 fps.
- Outdoors in bright light the picture is overexposed with the default image settings.
- No adaptive link (MCS / bitrate do not follow the link quality).
- MSP (Betaflight / INAV telemetry over MSP) is not supported yet: OSD data comes from MAVLink or from the Betaflight blackbox.
- Not yet tested: the USB page and its live preview on **Windows** (RNDIS) and **macOS** (no RNDIS driver: use the hotspot); flashing the Mini A card on Windows; the captive-portal popup on phones.
- Pro (and probably Mini B): a TF card inserted after power-on is not seen.
- The Mini has 64 MB of RAM. Running extra programs on it can cost frames.

<!-- TODO: update this list for each release from the release notes. -->

## 9. Reporting a bug

Open an [issue on GitHub](https://github.com/kkbin505/rkfpv/issues) with:

1. what you did, what you expected, and what happened;
2. board (Mini A / Mini B / Pro), camera, WiFi card, ground station;
3. the output of these commands, from `adb shell` with the board on USB:

   ```sh
   fpv version
   fpv status
   fpv log rkfpv 200
   fpv log fpv 100
   ```

## 10. Legal and RF safety

- You are responsible for using a channel, bandwidth and TX power that are legal where you fly, and for following your local drone rules. rkfpv's defaults (channel 161, TX power `auto`, which is high) are not tuned for any country and may not be legal where you are.
- Never power the WiFi card without antennas. Start with low TX power on the bench.

rkfpv's own code is MIT licensed. The firmware images also contain third-party software under its own licenses (see [THIRD_PARTY_NOTICES.md](../THIRD_PARTY_NOTICES.md)); each release includes the matching source.
