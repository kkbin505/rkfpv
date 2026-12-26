# rkfpv

English | [中文](README.zh.md)

Open-source HD digital FPV for Rockchip RV1103 / RV1106 boards (Luckfox Pico Mini, Pico Pro). rkfpv replaces OpenIPC's closed-source `majestic` streamer with its own code on top of the Rockchip SDK:

https://youtu.be/k6Tk9y6QGR4?si=juw96zTF-f5BXai9

<iframe width="560" height="315" src="https://www.youtube.com/embed/k6Tk9y6QGR4?si=juw96zTF-f5BXai9" title="YouTube video player" frameborder="0" allow="accelerometer; autoplay; clipboard-write; encrypted-media; gyroscope; picture-in-picture; web-share" referrerpolicy="strict-origin-when-cross-origin" allowfullscreen></iframe>


```
sensor → AIQ (ISP) → VI → VENC (H.265) → RTP/UDP → wfb_tx -u 5600 → radio


```

The ground side stays as it is: it receives H.265 RTP on UDP 5600 exactly as with OpenIPC, so PixelPilot, a Linux laptop or CoreELEC work unchanged.

**New here?** Start with the [Quick start](docs/quickstart.md).

## Features

- **Video**: H.265 over wfb-ng, settings that apply live (bitrate, GOP, rate control) without a restart.
- **Image quality**: rkaiq's runtime controls exposed as settings (max exposure, noise reduction, metering, colour). IQ files can be edited, uploaded and rolled back; a broken one falls back to the stock file automatically.
- **Telemetry**: MAVLink over UART3, packed on frame boundaries. With no ground station connected, `mavbridge` asks the flight controller for battery and RC messages, so the OSD still shows voltage.
- **DVR**: recording to the TF card (fragmented MP4 or TS), plus a Betaflight blackbox log saved next to each recording for Gyroflow.
- **Configuration**: the `fpv` command on the board, a web UI the board serves at http://10.0.0.1/ over the USB cable, a hosted web app for phones, a WiFi hotspot on the BOOT button, and `fpv` commands from the ground station over the radio link.
- **Extensions**: a plugin directory, a local MAVLink port, an external OSD input and a shared-memory frame tap, so your own programs can plug in without changing rkfpv.

## Supported hardware

| | Pico Mini | Pico Pro |
|---|---|---|
| SoC / RAM | RV1103, 64 MB | RV1106G2, 128 MB |
| Boot | TF card | onboard SPI NAND |
| Recordings | `dvr` partition on the same TF card | TF card in the slot |
| Build and flash | [docs/build-steps.md](docs/build-steps.md) sections 1–7 | same, section 16 |

- Camera: SC3336.
- WiFi cards (driver picked by USB ID): RTL8812AU (`88XXau.ko`), RTL8812CU / 8822CU (`88x2cu.ko`), RTL8812EU (`8812eu.ko`).
- Ground station: anything that runs OpenIPC's wfb-ng ground side. Keys, link_id, channel and radio ports match OpenIPC.

## Build

```sh
make            # cross-compile; output in build/ (default SDK=../luckfox-pico, override with make SDK=...)
make test       # host unit tests
```

Needs the prebuilt rockit / rkaiq / mpp / rga libraries and the uClibc toolchain from the Luckfox SDK; you do not have to build the whole SDK first. Building a full image is covered in [docs/build-steps.md](docs/build-steps.md).

## Stage A: no WiFi card, stream straight to a PC

The stock Luckfox firmware is enough, no kernel changes. Connect the board to the PC over USB (RNDIS, board address 172.32.0.93).

```sh
# on the PC
scp build/rkfpv root@172.32.0.93:/usr/bin/       # or: adb push build/rkfpv /usr/bin/
cd ..; ./play_video.sh h265                       # start the player first, listening on UDP 5600

# on the board (adb shell / ssh)
killall rkipc                                      # rkipc holds the camera
rkfpv -s dst=172.32.0.100 -s port=5600             # dst = the PC's address on the RNDIS network
```

Every 5 seconds rkfpv prints a `stats:` line with frame rate, bitrate, largest frame and packet rate.

**Check:**
- Colours look right. If not, make sure `iq_dir` contains the IQ file for your sensor.
- 720p30 is steady and the bitrate is near the setting.
- Pan the camera and look for tearing. There is no radio link here, so tearing at this stage comes from the camera or encoder.

## MAVLink telemetry (mavbridge)

Connect the flight controller to **UART3 (/dev/ttyS3)**, pins UART3_M1:

| Board pin | Function | Flight controller |
|---|---|---|
| GPIO1_D0 | UART3_TX | RX |
| GPIO1_D1 | UART3_RX | TX |
| GND | ground | GND |

Both sides are 3.3 V. Set the flight controller's UART to MAVLink at 115200.

**Testing in stage A:** UART3 is off in the stock firmware. Enable it with `luckfox-config` (takes effect after a reboot). Open QGroundControl listening on UDP 14550, then on the board:

```sh
mavbridge -d /dev/ttyS3 -b 115200 -o <PC IP>:14550 -s 5
```

If QGC connects and shows attitude, the UART and the forwarding work. `-s 5` prints stats every 5 seconds; a steadily growing junk byte count means the baud rate or protocol is wrong.

**With wfb**, `wfb.sh` starts mavbridge. Radio ports match OpenIPC, so the ground side needs no change:

```
UART3 → mavbridge → udp:14551 → wfb_tx -p 16  ──radio──▶ ground
UART3 ← mavbridge ← udp:14550 ← wfb_rx -p 144 ◀──radio── ground
```

`mavbridge` splits on MAVLink frame boundaries and packs up to 15 frames, at most 1000 bytes, into one UDP packet, waiting at most 30 ms. A lost radio packet therefore drops a few whole messages, never half a frame. Telemetry uses FEC 1/2 (each packet sent twice), so it never waits for a full block.

**OSD voltage, current, mAh and RC link quality** come from SYS_STATUS, BATTERY_STATUS and RC_CHANNELS. ArduPilot and PX4 only send these when a ground station asks; without one they send just heartbeats, and the OSD has no voltage. So when `mavbridge` sees heartbeats but none of these messages for 3 seconds, it requests them with MAV_CMD_SET_MESSAGE_INTERVAL (`mav_request_hz`, default 2 Hz, 0 = off):
- The request lives in the flight controller's memory only; no parameters are changed, and after an FC reboot `mavbridge` asks again.
- Once the messages arrive it stops asking; a ground station's own rates win.
- After 5 unanswered requests it gives up until the FC reboots. Betaflight / INAV send these anyway and are not affected.

## Settings: the `fpv` command and the configurator

The `fpv` command on the board manages `/etc/rkfpv.conf` and `/etc/wfb.yaml`. It works the same over `adb shell` and `ssh`:

```sh
fpv get                         # all settings
fpv set bitrate 4000 mcs_index 3   # validates everything first, then writes; live settings apply at once while FPV runs
fpv schema                      # range, default and how each setting applies
fpv status                      # mode, fps / bitrate, radio, memory, temperature
fpv log [rkfpv|rkfpv-prev|fpv|kernel]   # logs in /userdata/log survive a power cycle
fpv restart [video|link|all]    # apply settings that need a restart
fpv mode [auto|debug|fpv]       # boot mode (fpv = always FPV, ADB never appears: careful)
fpv reset                       # factory defaults
```

Add `--json` for machine-readable output. A new setting is one line in the parameter table in `files/fpv`.

**fpvd (UDP command service):** from boot, `fpvd` (`src/fpvd.c`) listens on UDP 7000 and runs only `fpv` subcommands (get/set/schema/status/log/restart/mode/reset/dvr/preview/hotspot/iq/blackbox/plugins; the list is in `src/fpvcmd.c`, shared with dvrhttpd). No shell, and arguments are limited to safe characters. It works over the USB cable's network interface (board 10.0.0.1, the PC gets an address by DHCP) and, in FPV mode, over the wfb-ng link itself (see "Ground station: settings over the radio link" below). No UART, and the USB port stays free.

The protocol is built for a lossy radio: a request is `FPV1 <id> <command> [args…]`; the reply is split into 1200-byte fragments, each `FPV1 <id> <n>/<total>\n<JSON fragment>`. On loss the client resends with **the same id** and fpvd returns the cached result without running the command again (a restart never runs twice).

**Configurator on the PC** (in the style of Betaflight Configurator): with the board on USB and booted into debug mode, run

```sh
python3 configurator/rkfpvconf.py
```

It opens in your browser. See [configurator/README.md](configurator/README.md) (Chinese).

**Plug and play over the USB cable:** with no WiFi card attached, plug the board into a PC and open **http://10.0.0.1/**. The board serves the configurator itself (settings, live view, recordings). The PC gets an address automatically; no drivers, no internet, and adb keeps working.

**Web app (no install on phones):** the same UI is hosted at https://kkbin505.github.io/rkfpv/app/ . Connect a phone to the board's WiFi hotspot (below) and open it in Chrome to change settings, watch live video and download recordings, in a portrait layout.

### Ground station: settings over the radio link

In FPV mode the board's only USB port carries the WiFi card, so no PC can be plugged in. The ground station can send `fpv` commands over the wfb-ng link itself, with no IP tunnel:

```
gs/fpv_air.py → wfb_tx -p 145 ══radio══▶ wfb_rx -p 145 → fpvd (127.0.0.1:7003)
gs/fpv_air.py ← udp 7002 ← wfb_rx -p 17 ◀══radio══ wfb_tx -p 17 ← fpvd reply (7004)
```

```sh
sudo gs/gs_start.sh [channel]       # ground card into monitor mode, start wfb_rx (8812AU or 8812CU)
sudo gs/gs_remote.sh                # then the command channel: wfb_tx -p 145 + wfb_rx -p 17
gs/fpv_air.py status                # any fpv command, JSON reply
gs/fpv_air.py set bitrate 4000
gs/txsweep.py                       # TX power sweep: RSSI per level, ceiling and heat fade; restores the original level
sudo gs/gs_remote.sh stop
```

- On the board this is `remote_enabled` in `wfb.yaml` (default on). `wfb.sh` starts `wfb_rx -p 145` / `wfb_tx -p 17`, and fpvd listens with `-r 7003:127.0.0.1:7004`.
- Encrypted with the link keys. On the ground the input is an abstract unix socket, so only programs on that PC can send commands.
- Requests from the radio may only use get, set, schema, status, log, restart, dvr, iq and blackbox. `mode`, `hotspot`, `reset`, `preview` and `plugins` are refused: they take the link down with no way back.
- Be just as careful with link settings such as channel and link_id: change the ground station too, or the link drops.
- The ground card must be able to inject. The 8812AU on the svpcom driver can; check an 8812CU on the kernel's rtw88 driver before relying on it. Details in [docs/build-steps.md](docs/build-steps.md) section 10.

### TX power

`txpower_8812au`, `txpower_8812cu` and `txpower_8812eu` apply to whichever card is plugged in, live while FPV runs. The default is `auto`: 55 for the 8812AU (power index, about 0.5 dB per step; 63 overheats without cooling), 40 (= 20 dBm) for the 8812CU and 8812EU. More power draws more current (see "Power" below). Check that your TX power is legal where you fly.

Editing the files directly works too:

```sh
vi /etc/rkfpv.conf
killall -HUP rkfpv
```

bitrate, max_bitrate, gop, rc and stat_time apply without a restart (and request an IDR). size, fps, dst and pkt_size need a restart.

On the command line, `-s key=value` overrides the config file and can be repeated.

## Stage B: WiFi card + wfb-ng

Needed:
1. cfg80211 in the kernel; in `rv1103g-luckfox-pico-mini.dts`, `dr_mode` set to `"otg"` (S99fpv switches to host at boot) and `&uart3` set to `status = "okay"`.
2. WiFi drivers (built by `luckfox/build-deps.sh`, installed to `/oem/usr/ko/`, chosen by `wfb.sh` from the USB ID): `88XXau.ko` (8812AU), `88x2cu.ko` (8812CU / 8822CU), `8812eu.ko` (8812EU).
3. wfb-ng cross-compiled (`wfb_tx`, `wfb_rx`, `wfb_tx_cmd`).

Then install:

```
build/rkfpv      -> /usr/bin/rkfpv
build/mavbridge  -> /usr/bin/mavbridge
files/wfb.sh     -> /usr/bin/wfb.sh
files/wfb.yaml   -> /etc/wfb.yaml        (channel and link_id must match the ground station)
files/rkfpv.conf -> /etc/rkfpv.conf
files/S99fpv     -> /etc/init.d/S99fpv
drone.key        -> /etc/drone.key      (never committed; mkoverlay.sh takes it from DRONE_KEY=...)
```

`luckfox/mkoverlay.sh` puts all of this, and the other programs, into an image for you.

### USB role and recovery

S99fpv decides once at boot: if a PC enumerates the USB gadget, the board stays in device mode (ADB / RNDIS). Otherwise it writes `host` to `/sys/class/usb_role/*/role` (dwc3 software role switch) and starts FPV. **Once switched to host it stays there: plugging in a PC later does not bring ADB back.** To recover:

- Serial console (UART2 debug port): `echo device > /sys/class/usb_role/*/role`
- Or `touch /userdata/fpv.off`, reboot, and boot with the PC plugged in
- Or take out the TF card and delete `/etc/init.d/S99fpv` on a PC

### Power

In host mode the WiFi card's 5 V comes from the board's USB-C VBUS, with no switch or current limit on the board. The 8812AU draws a lot of current at high TX power: **power the card from a separate 5 V BEC (common ground with the board)** instead of through the board.

## Files

| File | Purpose |
|---|---|
| `src/main.c` | VI / VENC setup, main loop, SIGHUP reload |
| `src/isp.c` | AIQ startup, fixed frame rate, mirror and flip, runtime image settings |
| `src/rtp_h265.c` | H.265 RTP packetizer (RFC 7798, single NAL + FU fragments) |
| `src/config.c` | key=value config parser |
| `src/mavbridge.c` | MAVLink serial ↔ UDP bridge, packed per frame, no dependencies |
| `src/fpvd.c` | UDP command service, runs `fpv` subcommands only |
| `src/frametap.c` / `frametap.h` | frame tap: a small grey copy of the picture in shared memory for other programs |
| `src/osd_ext.c` | other programs draw boxes and text on the OSD over UDP |
| `files/fpv` | the settings command on the board (get / set / status …) |
| `files/fpv-plugins` | starts and stops add-on programs in `/etc/fpv/plugins.d/` with the video |
| `configurator/`, `web/` | configurator UI |
| `gs/` | Linux ground station scripts |
| `test/` | host unit tests; `send_file` for end-to-end tests with GStreamer |

## WiFi hotspot mode (recordings and settings without USB)

Uses the board's **BOOT button**, no extra switch. After boot:

- **Hold BOOT for about 2 s:** video and wfb stop and the WiFi card becomes a WPA2 hotspot (`rkfpv-XXXX`; name and random password are generated at boot, shown by `fpv hotspot` in debug mode). The board is at 10.0.0.1.
  - Connect a phone or PC and open the web app in Chrome (https://kkbin505.github.io/rkfpv/app/ ; install it to the home screen while you have internet). Every setting can be changed, the Live tab shows video (this run does not record), and the DVR tab downloads and deletes recordings.
  - `rkfpvconf.py` on a PC with **WiFi hotspot** selected does the same.
  - `http://10.0.0.1/` in any browser is a simple recordings page.
- **Hold BOOT for about 2 s again:** back to FPV (wfb link + recording).
- Each hold toggles once; release before the next. The button does nothing while booting. **Holding BOOT at power-on enters maskrom (flashing) mode: don't.** The button also does nothing while the board is on a PC (debug mode).

`fpv hotspot status` shows the button state, hotspot name, password and connected clients. `hotspot_ssid` / `hotspot_pass` / `hotspot_channel` / `hotspot_country` take effect the next time the hotspot starts. Whether a 5 GHz hotspot works depends on the WiFi driver (the 8812CU can't yet, issue #16). **Only pick a band your antenna supports:** with a 5.8 GHz-only antenna, don't use channels 1/6/11 (2.4 GHz); the wrong band can damage the card. If the hotspot fails to start, the board goes back to FPV; it never switches channel on its own.

The hotspot's HTTP server (`dvrhttpd`) serves only `rec_*.mp4|ts|bbl` files (with resume and seeking), `/api/fpv` for the web app (whitelisted `fpv` subcommands, no shell) and `/live` (live video). Requests that change anything need a confirmation header, and CORS is answered only for the web app's origin, so other web pages cannot use your browser to change settings or delete files.

SDK changes needed (see docs/build-steps.md): `hostapd` and `dnsmasq` in buildroot. BOOT is read on SARADC channel 0, which the stock DTS already enables.

## Image quality (ISP) and IQ files

rkfpv calls rkaiq's runtime API directly (majestic does not use it on Rockchip). Like every other setting, each one is a line in the `fpv` parameter table, set with `fpv set`, and applies immediately while FPV runs:

| Setting | What it does |
|---|---|
| `isp_exp_max` | longest exposure (ms), the biggest factor in motion blur. The IQ file has 30 ms; FPV usually wants 2–8 ms. Below 10 ms anti-flicker turns off |
| `isp_nr_temporal` / `isp_nr_spatial` | temporal / spatial noise reduction, **off by default**: no smearing in fast motion, more noise in low light |
| `isp_gain_max` | maximum gain (512× in the IQ file) |
| `isp_ae_delay` / `isp_ae_damp` | auto-exposure delay and damping (bright to dark) |
| `isp_blc` / `isp_hlc` | backlight / highlight compensation (default `isp_hlc = 50`; backlight compensation overrides metering and blows out a quarter of the picture) |
| `isp_brightness` `contrast` `saturation` `hue` `sharpness` `wb` `dehaze` `antiflicker` | colour, sharpness, white balance and so on |
| `isp_metering` | metering: `bottom_strong` (default) / `bottom` (ground first, so the ground isn't dark against the sky), `average` (whole picture), `iq` (IQ file, centre-weighted: keeps the sky, darkens the ground) |

A setting at `iq` uses the IQ file's value. rkfpv reads the IQ file's values at start, so setting an item back to `iq` restores it at once.

**IQ files:** the stock files (`/oem/usr/share/iqfiles`) are never written. You edit a copy in `/userdata/iq`:
```sh
fpv iq status                      # which one is in use, and whether it fell back
fpv iq copy-stock                  # copy the stock file as a starting point (never overwrites an edited one)
fpv set iq_dir /userdata/iq        # use the edited copy (needs fpv restart video)
fpv iq history / rollback <file> [version]
```
The configurator's **Image** tab downloads and uploads IQ files. An upload is checked first (valid JSON, the sections rkaiq needs, the same file name as the stock file), written byte for byte (CRLF kept), checked by md5 on the board and only then swapped in; the last 5 versions are kept. If the edited file fails to start, or two starts in a row give no picture, rkfpv switches back to the stock IQ file so there is always a picture.

## DVR: recording to the TF card

> **Off by default (`dvr = 0`).** Measured on the board: of 64 MB RAM, 24 MB is CMA reserved for video and the kernel takes about 8 MB, leaving about 2 MB of normal memory once FPV runs. A second 1080p encoder runs the board out of memory and hangs it. With `dvr = 0` rkfpv allocates nothing for recording. When on (`fpv set dvr 1`, applied at the next boot), the default `dvr_size = link` records the link stream itself with no extra encoder.

The ISP has two scaled outputs: the main path can do 1080p for a separate, higher-bitrate recording; the self path does 720p for the link. With `dvr_size = 1920x1080` it looks like this, and **needs more memory than the Mini has free, so it can't be used yet:**

```
sensor → ISP ─ main path VI 0 (1920x1080) → VENC 1 (H.265 VBR 8 Mbit/s, GOP 1 s) → DVR
            └─ self path VI 1 (1280x720)  → VENC 0 (H.265 CBR 3.5 Mbit/s)       → RTP → wfb-ng
```

Settings: `dvr_size`, `dvr_bitrate`, `dvr_rc`, `dvr_gop`. With `dvr_size = link` the link stream is recorded as is. If the second stream can't be created (not enough CMA, say), recording falls back to the link stream.

**Memory:** high-bitrate recording easily runs a 64 MB board out of memory (as it did with majestic). Here the recorder's memory stays at about 2–3 MB whatever the bitrate:
- fMP4 holds one GOP per fragment in memory, so the recording stream gets its own 1 s GOP: about 1 MB at 8 Mbit/s. TS doesn't buffer fragments and uses the least memory.
- `syncfs` runs every second and written data is dropped from the page cache. `S99fpv` also lowers the kernel's dirty-data limit to 4 MB (default 20% of RAM).
- Encoder and camera buffers live in the 24 MB CMA reserve, apart from normal memory (one 720p stream uses about 11 MB of CMA). Normal memory is the bottleneck, as above.
- `fpv dvr status` and the configurator's DVR tab show free memory.

- **Partition:** `luckfox/mkoverlay.sh` changes the partition table to `…,256M(userdata),512M(rootfs),-(dvr)`, giving the rest of the card to DVR. On first boot `S99fpv` formats it as ext4 and mounts it at `/mnt/dvr`, only if the kernel names that partition `dvr`. **A changed partition table means reflashing the card.**
- **Format:** fragmented MP4 by default, playable after a power cut (losing at most the last 1–2 s); TS is an option. Uses the SDK's `librkmuxer`, as rkipc does.
- **Splitting:** a new file every 10 minutes by default, at the next keyframe. Files are named `rec_<session>_<n>.mp4`, e.g. `rec_0003_01.mp4`. The board has no real-time clock, so each recording start is a new session with a higher number.
- **Space:** below `dvr_min_free`, the oldest recordings are deleted (`dvr_overwrite = 1`) or recording stops (`= 0`).
- **Control:** with `dvr = 1` recording starts at boot; `fpv dvr start|stop` or the DVR tab's buttons start and stop it any time.
- **Getting files without removing the card:** boot the board on a PC (debug mode); the DVR partition is mounted there too. Click **Download** in the DVR tab, or `adb pull /mnt/dvr/rec_0003_01.mp4`.

```sh
fpv dvr status            # state, current file, free space
fpv dvr list              # recordings on the card
fpv dvr delete rec_0003_01.mp4
fpv dvr delete-all        # never deletes the file being recorded
```

VLC plays the H.265 MP4 files directly; the Windows player needs the "HEVC Video Extensions".

### Betaflight blackbox (for Gyroflow)

Set the flight controller's blackbox to serial (`blackbox_device = SERIAL`) and wire its TX to the board's UART4 RX. `bblog` saves each arm's log as `rec_SSSS_NN.bbl`, named like the recording, downloaded with it and cleaned up with it oldest first. `dvr_osd = 0` keeps the OSD out of the recording.

You can check the UART without a flight controller: short UART4 TX to RX (Mini header pins 10–11, Pro pins 6–7) and run `fpv blackbox selftest`. Wiring and Betaflight settings are in [docs/blackbox.md](docs/blackbox.md).

## Extending

Your own programs (detection, control, a third-party OSD…) run as separate processes and plug in through these interfaces, with no change to rkfpv. All are off by default; details in [docs/extending.md](docs/extending.md).

- **Plugin directory:** `/etc/fpv/plugins.d/S<NN>name`, taking `start` / `stop` / `status` like init.d scripts, started and stopped with the video. `fpv plugins` shows their state.
- **Into the image:** `EXTRA_OVERLAY=dir luckfox/mkoverlay.sh` puts your programs and plugin scripts into the image; `push-update.sh` supports it too.
- **NPU:** `KEEP_NPU=1 luckfox/mkoverlay.sh` loads the NPU driver at boot (off by default to save RAM).
- **MAVLink:** `fpv set mav_local_port 14570`; programs on the board send to this local port to reach the flight controller and receive its stream.
- **OSD:** `fpv set osd 1 osd_ext_port 14580`; programs on the board send a line `box X Y W H` / `text X Y text` to draw on the video.
- **Frames:** `fpv set frame_tap 1` puts a small grey copy of the picture in shared memory at `/dev/shm/rkfpv-frame`; see `src/frametap.h` for the format and `ftdump` to test.

## Acknowledgements

This project stands on many open-source projects. Thanks to:

- **[OpenIPC](https://github.com/OpenIPC)**: the idea of IP-camera chips as digital FPV, the `wifibroadcast` script, the integration and patches of the WiFi drivers, the TX power scales and a lot of tuning experience. `files/wfb.sh` is trimmed from OpenIPC's script.
- **[wfb-ng](https://github.com/svpcom/wfb-ng)** (svpcom): the whole radio link: broadcast, FEC, encryption and the telemetry channels.
- **[Luckfox](https://github.com/LuckfoxTECH/luckfox-pico)** and **Rockchip**: the Luckfox Pico SDK, the RKMPI / rkaiq media libraries and samples.
- **Maintainers of the Realtek drivers**: [openipc/realtek-wlan](https://github.com/openipc/realtek-wlan) (RTL8812AU FPV branch), [libc0607](https://github.com/libc0607)'s RTL8812CU/8822CU and RTL8812EU drivers, [svpcom/rtl8812au](https://github.com/svpcom/rtl8812au).
- **PixelPilot** and the other OpenIPC ground station projects: rkfpv's video format stays compatible with them.
- The UI style follows **[Betaflight Configurator](https://github.com/betaflight/betaflight-configurator)**.

## License

This repository's own code is under the [MIT](LICENSE) license. Files adapted from third-party projects, third-party patches, components downloaded at build time and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

If you distribute built firmware images, note that they contain GPL software (the kernel, the WiFi drivers, wfb-ng): you must also provide the matching source code. See THIRD_PARTY_NOTICES.md.
