# Porting rkfpv to another board

rkfpv runs on the Luckfox boards (RV1103 / RV1106: Mini, Mini B, Pico Pro) and on the Radxa ZERO 3W (RK3566). The rules below keep a new feature from needing a separate port for each board, and keep a new board from needing changes all over the code.

The goal: **each feature is written once; a board supplies only a small, fixed set of pieces.**

## What a board supplies
| Piece | Luckfox | ZERO 3W |
|---|---|---|
| Board profile `boards/<name>.conf` → `/etc/fpv/board.conf` | none (fpv's built-in defaults) | `boards/zero3w.conf` |
| Video program | `rkfpv` (rockit) | `rkcam` (V4L2 + MPP) |
| Service script with the verbs `fpv` calls | `files/S99fpv` | `zero3w/fpv-air` + systemd units |
| Camera driver and IQ file per sensor | `sc3336.ko`, SC3336 IQ | `rk356x/imx462` (IMX462 / IMX290), IQ files |
| Installer | `luckfox/mkoverlay.sh` (image) | `zero3w/install.sh` (package) |

Everything else is shared: `files/fpv`, `files/wfb.sh`, the web configurator, `fpvd`, `dvrhttpd`, the config parser (`src/config.c`), the RTP packetizer (`src/rtp_h265.c`).

## Rules

### 1. Board facts are data in the profile, never in logic
`files/fpv` contains no board names. What differs between boards lives in the profile, a shell file sourced by `fpv`:

| Variable | Meaning |
|---|---|
| `VIDEO_PROC` | name of the video program (`pidof`, SIGHUP, DVR signals) |
| `INIT_PATH` | service script; verbs: `restart-video`, `restart-link`, `restart-all`, `camera-sync`, … |
| `CAPS` | capabilities the board has (rule 2) |
| `VIDEO_MODES` | `name:sensor:size:fps` for each `video_mode` choice |
| `SENSOR_RULES` | cross-checks of sensor / size / fps: `sc3336` or `none` |
| `USE_SUDO` | 1: `fpv` re-runs itself through `sudo -n` (adb shell user is not root) |
| `BOARD_ROWS` | table rows that replace a row (same key) or add one (e.g. `camera`) |

Without a profile, `fpv` uses the Luckfox values. When code needs a new board fact, add a profile variable with the Luckfox value as default, not an `if board = ...`.

### 2. Settings and commands declare the capability they need
The parameter table's last column names a capability: `osd`, `dvr`, `blackbox`, `frame_tap`, `isp`, `iq`, `hotspot`, `telemetry`, `remote`, `pool`, `venc_adv`, `preview`. An empty column means every board.

- A row exists on a board only when the board's `CAPS` lists its capability. Hidden rows are gone from `get`, `set` and `schema`, so the configurator drops them by itself.
- The commands `dvr`, `blackbox`, `iq`, `hotspot`, `preview` and `pool` are refused without their capability, before they touch anything. (`dvr format` must never run its device probing on a board whose storage it doesn't know.)
- **Bringing a feature to a board = implementing it in the board's pieces, then adding the capability to `CAPS`.** No hide lists to maintain.
- A new setting for a new feature gets the feature's capability in the table from the start.

### 3. Features live in a shared core; chip libraries stay in a thin backend
`rkfpv` and `rkcam` are two programs today. They share the config parser (`src/config.c`), the RTP code (`src/rtp_h265.c`) and **the ISP control (`src/isp.c`, rkaiq uapi2)**: the same `isp_*` settings work on the RV1106 (ISP3.2, SDK rkaiq) and the RK3566 (ISP2.1, Radxa OS rkaiq 6.8). Where an ISP generation has its own API (DRC v12 / v10), `isp.c` uses the one that answers at start, never `#ifdef BOARD`. Every video feature still written into `rkfpv` only (OSD, DVR, frame tap, preview) has to be written again for `rkcam`. The target:

```
           shared core                         backend (one per chip family)
  config, reload, stats, RTP, DVR writer,  <-> open camera, get encoded frame,
  OSD drawing (bitmap), frame tap, preview      set encoder params, set ISP value,
                                                grey frame, blend overlay bitmap
```

- New video features are written against the backend interface, not against rockit or MPP directly.
- DVR writes containers itself from encoded frames (not through a vendor muxer); OSD draws into a bitmap the backend blends (rockit RGN on RV1106, RGA on RK3566).
- The split happens when the first video feature moves to the ZERO 3W (likely OSD); until then, keep new rkfpv code in functions that do not call rockit, so they can move.

### 4. Service logic in portable shell; init systems only call it
- Scripts are POSIX `sh` and run under busybox `ash` and `dash`. No bashisms.
- Tool differences go behind helpers (`nap` for `usleep`, `link_up` for `ifconfig`/`ip`, module loading by `insmod` or `modprobe`), as in `files/wfb.sh`.
- Supervisor logic (video restart, link recovery) is meant to be shared: today `S99fpv` and `fpv-air` each carry a copy of the link check. The next change to it moves it into one shared file both source.

### 5. Public interfaces are a contract
What other programs (rkfpv-pro, plugins, ground stations) rely on:
- `fpv` commands and their `--json` output; the parameter table format;
- the `stats:` line in `/userdata/log/rkfpv.log`; `/tmp/*.status` files;
- frame tap (`/dev/shm/rkfpv-frame`), OSD input (`osd_ext_port`), local MAVLink (`mav_local_port`), `/etc/fpv/plugins.d`;
- exit codes of the video program (3 = restart the pipeline).

A board supports an interface fully or lists its capability as missing; never a variant with a different format.

### 6. Shared programs and defaults exist once
- A program for every board goes in `COMMON_PROGS` in the `Makefile`, with its sources (`SRC_<name>`, `DEP_<name>`). One template builds it for armv7 and aarch64. `luckfox/mkoverlay.sh`, `luckfox/push-update.sh` and `zero3w/mkpkg.sh` install what `make print-common-progs` lists; no installer names a shared program.
- Default settings exist only as `files/rkfpv.conf` and `files/wfb.yaml`. A board's differences are `BOARD_DEFAULTS` pairs in its profile; `boards/defaults.sh` applies them with `fpv set` when the package is built. A new setting in the shared files reaches every board.
- Board facts that a shared script needs come from data with the same name on every board where possible: the flight-controller UART is `/dev/ttyS3` on the Mini and on the ZERO 3W (UART3-M0), so `wfb.yaml`'s `serial: ttyS3` needs no board override.

### 7. Every board is a test axis
- `test/test_fpv.sh` runs every check under dash and busybox `sh`, with no profile (Luckfox) and with `boards/zero3w.conf`.
- A new board adds its profile to the tests; a new feature adds its checks for "capability present" and "capability absent".
- `test/test_boards.sh` fails when an installer names a shared program by hand, a profile lacks a variable, a shared setting is missing from a board's defaults, a board's defaults don't parse, or a board keeps its own copy of the defaults.
- `make test` builds the aarch64 programs too when the toolchain is present, so shared code that stops compiling for one board fails the tests.

## Adding a feature
1. Write it in shared code: a `COMMON_PROGS` program, `files/fpv` / `files/wfb.sh`, or a setting in the shared defaults.
2. If a board needs something only it has (a video backend call, a device), put that behind the board's pieces (rule 3) or a profile variable (rule 1).
3. Tag its settings with a capability (rule 2) and add the capability to each board's `CAPS` where it works.
4. `make test`: both boards build, both profiles pass.

## Adding a board
1. `boards/<name>.conf`: video program, service script, capabilities, video modes, rows.
2. Video backend (rule 3); until the core split, a program that reads `/etc/rkfpv.conf` with `src/config.c`, prints the `stats:` line, and reloads the `venc` keys on SIGHUP (see `src/rkcam.c`).
3. Service script with the verbs `fpv` calls; boot integration for the board's init system.
4. Sensor driver and IQ file.
5. Installer that writes `/etc/fpv/board.conf` and `board=<name>` in `/etc/fpv/version`, with a backup and a rollback.
6. Tests: the board's profile in `test/test_fpv.sh`.
