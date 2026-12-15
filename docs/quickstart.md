# Quick start

English | [中文 README](../README.zh.md)

From parts on the desk to video on the ground station. rkfpv is **alpha** software for people comfortable with building firmware and wiring a flight controller.

> **Before you power anything:** power the WiFi card from a separate 5 V BEC (common ground with the board), not through the board's USB-C. An 8812AU at high TX power draws more current than the board can pass through, and the board has no current limit.

## 1. What you need

| Part | Notes |
|---|---|
| Luckfox Pico Mini (RV1103, 64 MB) or Pico Pro (RV1106G2, 128 MB) | Mini boots from the TF card; Pro boots from its SPI NAND and records to a TF card in the slot |
| SC3336 camera | the camera the Luckfox kits ship with |
| TF card | Mini: holds the system and the recordings. Pro: recordings only |
| WiFi card | RTL8812AU, RTL8812CU / 8822CU or RTL8812EU, with antennas for the band you fly on |
| USB OTG adapter or cable | board's USB-C to the WiFi card |
| 5 V BEC | powers the WiFi card |
| Ground station | anything that runs OpenIPC's wfb-ng ground side: PixelPilot, a Linux PC with an RTL8812AU / 8812CU, or CoreELEC |
| Optional | flight controller on UART3 (MAVLink, OSD), Betaflight blackbox on UART4 |

## 2. Get an image

There are no prebuilt images yet, so build one:

1. Follow [build-steps.md](build-steps.md) sections 1–5 (Pico Pro: section 16). This sets up the Luckfox SDK with a few local edits, builds rkfpv, wfb-ng and the WiFi drivers, and packs everything into an image with `luckfox/mkoverlay.sh`.
2. Use your own link keys. `mkoverlay.sh` copies `drone.key` into the image from `DRONE_KEY=...`; the ground station needs the matching `gs.key`. wfb-ng's `wfb_keygen` makes a fresh pair. OpenIPC's published default keys work, but then anyone with them can watch and command your link.

## 3. Flash

- **Pico Mini:** write `output/image/sd_update.img` to the TF card (build-steps.md section 6). Check the device name twice before `dd`.
- **Pico Pro:** flash `output/image/update.img` to the SPI NAND (build-steps.md section 16). Later updates can go over adb with `luckfox/push-update.sh`.

Do not hold the BOOT button while powering on: that enters maskrom (flashing) mode.

## 4. First boot on the PC (debug mode)

1. Leave the WiFi card **unplugged**. Connect the board's USB-C to a PC and power up.
2. After about 10 seconds the board finds no WiFi card and stays a USB device. The PC gets an address by DHCP (no driver on Windows 10/11 or Linux; macOS is not supported yet).
3. Open **http://10.0.0.1/** in Chrome or Edge. This is the configurator, served by the board itself.
4. Check the **Status** tab, then press **▶ Preview** to see the camera. Fix the picture now (Image tab, `mirror` / `flip` in Camera) while the board is easy to reach.

## 5. Match the ground station

On the **Radio** tab, or with `fpv set` in `adb shell`, set the link to the same values as your ground station:

| Setting | Default | Must match the ground station |
|---|---|---|
| `channel` | 161 | yes |
| `width` | 20 MHz | yes |
| `link_id` | 7669206 | yes |
| keys | `drone.key` in the image | yes, its pair `gs.key` |
| `mcs_index`, `fec_k` / `fec_n` | 2, 8/12 | no, air side only |

The defaults are OpenIPC's, so an OpenIPC ground station on channel 161 works as is. Save, then pick a preset under **Presets & Backup** if you like (Bench, Long range, Low latency).

## 6. Fly mode

1. Power down. Connect the WiFi card to the USB-C through the OTG adapter, and its 5 V to the BEC.
2. Power up with no PC attached. S99fpv switches the USB port to host, loads the right WiFi driver and starts video, telemetry and (if `dvr = 1`) recording.
3. On the ground station you should see video within a few seconds.

On a Linux ground station:

```sh
gs/build.sh                     # once: driver and wfb_rx into gs/build/
sudo gs/gs_start.sh 161         # monitor mode on the ground card, start wfb_rx
gs/view.sh                      # video (as your normal user)
gs/stats.sh                     # packets, losses, FEC, RSSI
```

To change settings without landing, see "Ground station: settings over the radio link" in the [README](../README.md).

## 7. Getting back to a PC, and recordings

- **Hotspot:** with the board running in fly mode, hold **BOOT for about 2 s**. The WiFi card becomes the hotspot `rkfpv-XXXX`; open https://kkbin505.github.io/rkfpv/app/ on your phone (install it to the home screen beforehand) to change settings and download recordings. Hold BOOT again to fly. Only use a hotspot channel your antennas support.
- **USB:** power up with the PC attached and no WiFi card, as in step 4.
- **Stuck in host mode?** Once switched to host, the board doesn't return to ADB on its own. Use the serial console (`echo device > /sys/class/usb_role/*/role`), or `touch /userdata/fpv.off` and reboot on the PC, or on the Mini delete `/etc/init.d/S99fpv` from the TF card on a PC.

## Troubleshooting

| Symptom | Check |
|---|---|
| No video on the ground | channel, width, link_id and keys match; `fpv status` and `fpv log rkfpv` over USB |
| Video drops when the motors spin up | WiFi card power: use a BEC, not the board |
| No voltage on the OSD (ArduPilot / PX4) | UART3 wiring and 115200 MAVLink; mavbridge asks the FC for the messages, see the README |
| Board hangs with recording on (Mini) | memory: keep `dvr_size = link`; the Mini has very little free RAM |
| H.265 recordings won't play on Windows | install "HEVC Video Extensions", or use VLC |
| Preview says no H.265 decoder | use Chrome or Edge on a GPU with H.265 decoding, or open it in ffplay |

Bugs and questions: [GitHub issues](https://github.com/kkbin505/rkfpv/issues). Include the board, WiFi card, ground station and the output of `fpv status --json`.
