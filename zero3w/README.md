# rkfpv on the Radxa ZERO 3W (RK3566)

The same `fpv` command, settings files and configurator as on the Luckfox boards, on a Radxa ZERO 3W running Radxa OS (Debian bookworm). The camera is an IMX462 or IMX290 module (2-lane, Raspberry Pi style) through the RK3566 ISP. The radio is wfb-ng with an RTL8812AU or RTL8812CU on the USB host port.

**Status: first port.**
- Supported: video, radio, camera mode, mirror/flip, status, MAVLink telemetry, the image controls (`isp_*`: white balance, exposure limits, metering, saturation, DRC, noise reduction, ...), the OSD and the frame tap (`frame_tap`: a grey copy of the picture in `/dev/shm/rkfpv-frame` for programs on the board, same format as on the Mini, see `docs/extending.md`).
- Also: DVR (the radio stream, on the system disk), IQ files (`fpv iq`), the blackbox, the hotspot and web page, and add-on programs (`/etc/fpv/plugins.d`); see below.
- Not on this board yet: a second encoder for the recording (`dvr_size`). Its capability is missing from `CAPS` in `boards/zero3w.conf`, so `fpv` hides those settings and the configurator shows only what works.

## How it fits together
| Luckfox (Mini, Pico Pro) | ZERO 3W |
|---|---|
| `rkfpv` (rockit) | `rkcam`: V4L2 rkisp mainpath → MPP H.265, zero copy → RTP |
| ISP inside rkfpv (rkaiq uapi) | ISP inside rkcam: the same `src/isp.c`, linked against Radxa OS's rkaiq 6.8; `rkaiq_3A_server` only as a fallback |
| `S99fpv` (busybox init) | `fpv-air` + `rkfpv-link.service` + `rkfpv-video.service` |
| `wfb.sh`, `fpv` | the same files; `fpv` reads the board profile `/etc/fpv/board.conf` (`boards/zero3w.conf`, see `docs/porting.md`) |

- **`rkcam`** reads `/etc/rkfpv.conf` with rkfpv's parser.
  - `SIGHUP` applies `rc`, `bitrate`, `max_bitrate` and `gop` live; `fpv set` sends it.
  - It writes rkfpv's `stats:` line to `/userdata/log/rkfpv.log`, which is what `fpv status` reads.
  - If no frame arrives for 10 s, it exits 3 and systemd restarts the pipeline.
- **The encoder clock** is fixed at its maximum, 400 MHz, when the video starts (`fpv-air`). The kernel's own choice, 297 MHz, costs about 1.7 ms per frame at 720p120.
- **The sensor** always reads its full picture: 1920×1080 on the IMX462 and IMX290, 1280×720 on the OV9281. The ISP scales that picture down to `size`, so 720p keeps the whole field of view. The IMX462 and IMX290 have no binning.
- **`camera`** (`imx462`, `imx290` or `ov9281`) selects the device-tree overlay and so the IQ file (`/etc/iqfiles/imx462_*`, `imx290_*` or `ov9281_*`).
  - `fpv set camera imx290` enables `radxa-zero3-imx290.dtbo` and disables the other overlays.
  - **OV9281** (mono, global shutter, `rk356x/ov9281/`): 720p only, because the ISP does not scale up. `fpv set` refuses a 1080p `size` with it, so switch with `fpv set video_mode 720p60 camera ov9281`. Up to 120 fps (`video_mode 720p120`, OV9281 only): the installer loads its driver with `max_fps=120` (`/etc/modprobe.d/rkfpv-ov9281.conf`, from the next boot) and rkaiq runs it at the `fps` setting. At 120 fps the longest exposure is about 8 ms. The picture is grey: its IQ file has every colour step off, and the `isp_*` colour controls do nothing.
  - It also updates `/boot/extlinux/extlinux.conf`, keeping a backup in `.fpv-bak`. The change takes effect at the next boot.
- **Link supervisor:** `rkfpv-link.service` brings the radio up and restarts it when the WiFi card drops off USB, the same checks as S99fpv.
- **`fpv mode debug`** (`/userdata/fpv.off`) keeps both services from starting at boot.

## Flight controller (MAVLink)
- **Wiring:** FC TX → header **pin 3** (UART3 RX), FC RX → **pin 5** (UART3 TX), GND → pin 6. 3.3 V levels.
- **Device:** `/dev/ttyS3`, the same name as on the Mini. The installer enables the `rk3568-uart3-m0` overlay; it takes effect at the next boot.
- **ArduPilot:** on that FC serial port `SERIALn_PROTOCOL 2` (MAVLink2) and `SERIALn_BAUD 115` (115200, `fpv set baud` must match).
- **What runs:** `mavbridge` and the telemetry wfb ports, started by the shared `wfb.sh` exactly as on the Mini. `mav_local_port` gives programs on the board (rkfpv-pro) their own MAVLink port.

## OSD
- The same OSD as on the Mini: flight mode, armed time, battery, link quality, uplink, video size and fps, SoC temperature, crosshair, and boxes or text from other programs (`osd_ext_port`). The drawing, the layout and the MAVLink handling are the same files as rkfpv's.
- The encoder blends it while it encodes (MPP encoder OSD, VEPU540), so the camera picture stays zero copy. `fpv set osd_layout ...` moves elements live; `osd`, `osd_ext_port` apply on `fpv restart video`.
- It needs telemetry (`telemetry_enabled true`, an FC on pins 3/5): `mavbridge` copies the FC's MAVLink to the OSD on udp 14560. Without an FC it shows "NO FC DATA", like the Mini.
- If the encoder refuses the OSD, rkcam logs it and runs the video without it.

## Image controls (rkaiq inside rkcam)
- rkcam starts rkaiq itself with the IQ files in `/etc/iqfiles`, before the stream, like rkfpv on the Mini. `rkaiq_3A_server` is disabled at boot (the installer does that; `--rollback` enables it again).
- The `isp_*` settings are the Mini's: `fpv set isp_wb daylight` locks white balance, `isp_exp_max`, `isp_metering`, `isp_saturation`, ... apply live (SIGHUP). Their defaults come from the shared `files/rkfpv.conf`, so the ZERO 3W starts with the Mini's FPV choices (bottom metering, highlight comp 50, noise reduction off); `iq` keeps the IQ file's value.
- Mirror / flip go through rkaiq (it also fixes the Bayer order).
- **Fallback:** if rkaiq does not start in rkcam (exit code 4, e.g. a broken IQ file), `fpv-air` marks `/run/rkfpv-isp-server` and the next start runs `rkaiq_3A_server` as before, with rkcam `-n` (no `isp_*` controls) until the next boot. `fpv log fpv` says so.
- `fpv status` shows the current exposure and gain in the stats line.

## WiFi: home network, hotspot, web page
The board's own WiFi (`wlan0`, AIC8800 on SDIO) is separate from the link's USB card (`wlx<MAC>`; `wfb.sh` finds the card by its USB path, never `wlan0`). `rkfpv-wifi.service` (`fpv-air wifi-run`) runs it, with `hotspot_mode`:
- **auto** (default): at home the board joins a network NetworkManager knows (set it up once with `nmcli dev wifi connect ...`) and the web configurator is at `http://<board address>/`. With no known network for 45 s it opens the hotspot (`hotspot_ssid` / `hotspot_pass`, WPA2, made on first boot; `fpv hotspot status` shows them): `http://10.0.0.1/`.
- **on**: always the hotspot. **off**: never.
- Never while the flight controller is armed: rkcam writes the MAVLink arm state to `/tmp/fc.status`; the hotspot closes at arm and opens again at disarm. Telemetry lost: it stays as it was. No MAVLink at all: never armed.
- DHCP only on the hotspot (Radxa OS's own dnsmasq has port 53): phones keep their mobile data, and do not pop up the page by themselves; open `http://10.0.0.1/`.
- On the home network anyone on that network can open the page and change settings, as with the USB cable. Use `hotspot_mode on` where that matters.

## Blackbox
`bblog` reads the Betaflight serial blackbox on UART4-M1: header **pin 16 = RX** (to the FC's TX), pin 18 = TX (only for `fpv blackbox selftest`: wire 18 to 16). `/dev/ttyS4` as on the Mini (`BB_DEV` in `boards/zero3w.conf`); the installer enables the `rk3568-uart4-m1` overlay (next boot). With `blackbox = 1` it starts with rkcam and saves `rec_*.bbl` next to the recordings in `/mnt/dvr`.

## Add-on programs
`/etc/fpv/plugins.d/S<NN><name>` scripts (see `files/fpv-plugins`) start after the video and stop before it (`rkfpv-video.service` ExecStartPost / ExecStop), with `FPV_MODE=fpv`.

## Build (PC)
```sh
zero3w/mkpkg.sh [KDIR]     # -> build-z3w/rkfpv-zero3w.tar.gz
```

What it needs:
- **An aarch64 cross compiler** and **Rockchip MPP headers and library.** The default is an OpenIPC `sbc-groundstations` Buildroot output for `radxa_zero3`, set with `Z3W_OUT`.
- **A Debian bookworm arm64 sysroot** (`Z3W_SYSROOT`). With a newer glibc, the binaries won't start on Radxa OS: they would need `GLIBC_2.38`.
- **FFmpeg's libavformat, libavcodec and libavutil** (the DVR writes its files with them) in the sysroot: the headers from `libavformat-dev` (`usr/include/aarch64-linux-gnu/libav*`) and the `.so` files from the board (`adb pull /usr/lib/aarch64-linux-gnu/libavformat.so.59` and the same for `libavcodec.so.59`, `libavutil.so.57`, with `libavformat.so` links to them in `usr/lib/aarch64-linux-gnu/`). Radxa OS has them installed.
- **Radxa OS's rkaiq** (`Z3W_RKAIQ`): `usr/include/rkaiq/` and `usr/lib/librkaiq.so` from the `camera-engine-rkaiq` package (6.8.0-rk3568). Copy them from a board (`adb pull /usr/include/rkaiq`, `adb pull /usr/lib/librkaiq.so`) or from the image (`debugfs -R "rdump /usr/include/rkaiq <dir>/usr/include"`).
- **`KDIR`** (optional): the board kernel's headers. With it, the package also carries `imx462.ko` (IMX462 and IMX290) and `ov9281.ko`.

## Install (board)
```sh
adb push build-z3w/rkfpv-zero3w.tar.gz /tmp/
# on the board, as root:
tar xzf /tmp/rkfpv-zero3w.tar.gz -C /tmp && sh /tmp/rkfpv-zero3w/install.sh
```

What the installer does:
- **Backup first.** Everything it replaces goes to `/userdata/zero3w-backup/`, on the first install only. To roll back: `sudo sh /userdata/zero3w-backup/install.sh --rollback`.
- **Settings.** It keeps existing `/etc/rkfpv.conf` and `/etc/wfb.yaml`. On a first install it takes the values from the old test kit's `/opt/rkfpv-air/air.conf`. The package's defaults are the shared files plus `BOARD_DEFAULTS` from `boards/zero3w.conf`.
- **Adaptive link.** `fpv set link_control alink` + `fpv restart link`: MCS, FEC and bitrate follow the ground station's reports, the same code as the Mini (`src/alink.c`, `src/alink_run.c`). The table is `/etc/txprofiles.conf` (`zero3w/txprofiles.conf`, FEC 8/12); an installed one is kept. With `intra_refresh` on, keyframe requests are ignored: the rolling refresh repairs the picture. `tx_backoff` (on by default, also without the adaptive link) lowers the bitrate while the WiFi driver drops packets (`tx_dropped`). The OSD shows what is in effect (`MCS5 5.0M 8/12`, element `alink`) and the share of the video lost before it is sent (`DROP 0%`, element `txdrop`).
- **FC UART.** It enables UART3-M0 (pins 3/5) for telemetry, unless that UART is the console.
- **Cameras.** It installs the drivers the package carries and all three overlays; the ones not in use stay `.disabled` until `fpv set camera` picks one. If there is no OV9281 IQ file, it makes `/etc/iqfiles/ov9281_RPI-OV9281_default.json` from the IMX462 one (`mkiq.py`).
- **Old kit service.** `rkfpv-air.service` is disabled but stays installed.
- **Camera at boot.** It adds `initcall_blacklist=rkisp_clr_unready_dev` to the kernel command line in `extlinux.conf`.
  - The camera driver is a module that loads about 20 s into boot. Without this option the ISP stops waiting for cameras at about 13 s and the sensor is never linked.
  - The old kit picked the sensor up by re-binding the D-PHY and the ISP. On this kernel that is a use-after-free: the D-PHY's `remove()` leaves its async notifier registered, and the next bind can oops in `rockchip_csi2_dphy_probe`. `fpv-air` no longer re-binds anything.
- **sudo rule.** `/etc/sudoers.d/rkfpv-fpv` lets `fpv` run as root without a password. adb's shell user is not root, and `fpv` validates every value before writing.
  - adbd runs the shell as uid 2000, which Radxa OS has no account for, and sudo refuses a user it can't find. The installer adds a no-login account `shell` for it; `--rollback` removes it.
  - Root under adb keeps only setuid/setgid (adbd's capability bounding set), so `fpv` changes services through systemd, which has full rights.
