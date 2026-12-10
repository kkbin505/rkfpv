# rkfpv on the Radxa ZERO 3W (RK3566)

The same `fpv` command, settings files and configurator as on the Luckfox boards, on a Radxa ZERO 3W running Radxa OS (Debian bookworm). The camera is an IMX462 or IMX290 module (2-lane, Raspberry Pi style) through the RK3566 ISP. The radio is wfb-ng with an RTL8812AU or RTL8812CU on the USB host port.

**Status: first port.**
- Supported: video, radio, camera mode, mirror/flip and status.
- Not on this board yet: OSD, DVR, blackbox, frame tap, hotspot, ISP controls (exposure and white balance come from the IQ file through `rkaiq_3A_server`), and MAVLink telemetry.
- Their capabilities are missing from `CAPS` in `boards/zero3w.conf`, so `fpv` hides those settings and refuses their commands, and the configurator shows only what works.

## How it fits together
| Luckfox (Mini, Pico Pro) | ZERO 3W |
|---|---|
| `rkfpv` (rockit) | `rkcam`: V4L2 rkisp mainpath → MPP H.265, zero copy → RTP |
| ISP inside rkfpv (rkaiq uapi) | `rkaiq_3A_server` (Radxa OS service) |
| `S99fpv` (busybox init) | `fpv-air` + `rkfpv-link.service` + `rkfpv-video.service` |
| `wfb.sh`, `fpv` | the same files; `fpv` reads the board profile `/etc/fpv/board.conf` (`boards/zero3w.conf`, see `docs/porting.md`) |

- **`rkcam`** reads `/etc/rkfpv.conf` with rkfpv's parser.
  - `SIGHUP` applies `rc`, `bitrate`, `max_bitrate` and `gop` live; `fpv set` sends it.
  - It writes rkfpv's `stats:` line to `/userdata/log/rkfpv.log`, which is what `fpv status` reads.
  - If no frame arrives for 10 s, it exits 3 and systemd restarts the pipeline.
- **The sensor** always reads the full 1920×1080. The ISP scales that picture to `size`, so 720p keeps the whole field of view. The IMX462 and IMX290 have no binning.
- **`camera`** (`imx462` or `imx290`) selects the device-tree overlay and so the IQ file (`/etc/iqfiles/imx462_*` or `imx290_*`).
  - `fpv set camera imx290` enables `radxa-zero3-imx290.dtbo` and disables the other overlay.
  - It also updates `/boot/extlinux/extlinux.conf`, keeping a backup in `.fpv-bak`. The change takes effect at the next boot.
- **Link supervisor:** `rkfpv-link.service` brings the radio up and restarts it when the WiFi card drops off USB, the same checks as S99fpv.
- **`fpv mode debug`** (`/userdata/fpv.off`) keeps both services from starting at boot.

## Build (PC)
```sh
zero3w/mkpkg.sh [KDIR]     # -> build-z3w/rkfpv-zero3w.tar.gz
```

What it needs:
- **An aarch64 cross compiler** and **Rockchip MPP headers and library.** The default is an OpenIPC `sbc-groundstations` Buildroot output for `radxa_zero3`, set with `Z3W_OUT`.
- **A Debian bookworm arm64 sysroot** (`Z3W_SYSROOT`). With a newer glibc, the binaries won't start on Radxa OS: they would need `GLIBC_2.38`.
- **`KDIR`** (optional): the board kernel's headers. With it, the package also carries `imx462.ko`, the driver for both sensors.

## Install (board)
```sh
adb push build-z3w/rkfpv-zero3w.tar.gz /tmp/
# on the board, as root:
tar xzf /tmp/rkfpv-zero3w.tar.gz -C /tmp && sh /tmp/rkfpv-zero3w/install.sh
```

What the installer does:
- **Backup first.** Everything it replaces goes to `/userdata/zero3w-backup/`, on the first install only. To roll back: `sudo sh /userdata/zero3w-backup/install.sh --rollback`.
- **Settings.** It keeps existing `/etc/rkfpv.conf` and `/etc/wfb.yaml`. On a first install it takes the values from the old test kit's `/opt/rkfpv-air/air.conf`.
- **Old kit service.** `rkfpv-air.service` is disabled but stays installed.
- **sudo rule.** `/etc/sudoers.d/rkfpv-fpv` lets `fpv` run as root without a password. adb's shell user is not root, and `fpv` validates every value before writing.
