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
| `CAMERA_MAX` | `camera:WxH[@fps]` for each `camera` choice that reads less than the largest `size` (the ISP does not scale up) or not every `fps`; empty = no check |
| `USE_SUDO` | 1: `fpv` re-runs itself through `sudo -n` (adb shell user is not root) |
| `BOARD_ROWS` | table rows that replace a row (same key) or add one (e.g. `camera`) |
| `DVR_STORAGE` | `part`: recordings on a partition or card of their own (`fpv dvr format`); `dir`: a directory on the system disk (ZERO 3W), nothing to format |
| `BB_DEV` | the blackbox UART (`bblog -d`); default `/dev/ttyS4` |
| `HOTSPOT` | `button`: the BOOT button turns the link's card into the hotspot (S99fpv, Luckfox); `wifi`: the board's own WiFi runs it next to the link (`fpv-air wifi-run`, `/tmp/hotspot.status`) |
| `PREVIEW_ALWAYS` | 1: the video program serves the wired preview whenever it runs; `preview on/off` start nothing |

Without a profile, `fpv` uses the Luckfox values. When code needs a new board fact, add a profile variable with the Luckfox value as default, not an `if board = ...`.

### 2. Settings and commands declare the capability they need
The parameter table's last column names a capability: `osd`, `dvr`, `blackbox`, `frame_tap`, `isp`, `iq`, `hotspot`, `telemetry`, `remote`, `pool`, `venc_adv`, `preview`, `dvr_enc` (the recording's own encoder: `dvr_size` and its settings). An empty column means every board.

- A row exists on a board only when the board's `CAPS` lists its capability. Hidden rows are gone from `get`, `set` and `schema`, so the configurator drops them by itself.
- The commands `dvr`, `blackbox`, `iq`, `hotspot`, `preview` and `pool` are refused without their capability, before they touch anything. (`dvr format` must never run its device probing on a board whose storage it doesn't know.)
- **Bringing a feature to a board = implementing it in the board's pieces, then adding the capability to `CAPS`.** No hide lists to maintain.
- A new setting for a new feature gets the feature's capability in the table from the start.

### 3. Features live in a shared core; chip libraries stay in a thin backend
`rkfpv` (Luckfox) and `rkcam` (ZERO 3W) are thin backends around the same video code. `VIDEO_SHARED` in the `Makefile` lists it once, and both programs are built from that list:

| Shared (`VIDEO_SHARED`) | Luckfox backend (`rkfpv`) | ZERO 3W backend (`rkcam`) |
|---|---|---|
| `config.c` settings and reload, `rtp_h265.c` RTP | `main.c`: rockit VI / VENC | `rkcam.c`: V4L2 / MPP |
| `isp.c` ISP controls (rkaiq uapi2) | SDK rkaiq (ISP3.2) | Radxa OS rkaiq 6.8 (ISP2.1) |
| `osd.c` drawing, `osd_layout.c` what goes where, `osd_run.c` telemetry / shapes / redraw timing, `osd_ext.c`, `telem.c` | `osd_rgn.c`: rockit region, 2 bits per pixel | `osd_mpp.c`: MPP encoder OSD, 8-bit palette |
| `frametap.c` frame tap writer (`/dev/shm/rkfpv-frame`) | its own thread pulls a VI frame | the capture buffer's Y plane, before encoding |
| `dvr.c` recording (ring, segments, card space), `dvr_run.c` its control loop (start / stop signals, status file, arm / disarm), `preview.c` wired preview | `dvr_rkmuxer.c`: librkmuxer; a second encoder on the ISP main path (`dvr_size`) | `dvr_lavf.c`: FFmpeg's libavformat; records the radio stream |

- **A backend only supplies the chip calls.** For the OSD that is an `osd_backend_t`: give a canvas (`begin`), show it (`commit`). Everything drawn is the same on every board; `test/test_osd` checks that the 8-bit canvas gives the same picture as the 2-bit one, pixel for pixel.
- **Where an ISP generation has its own API** (DRC v12 / v10), the shared code uses the one that answers at start, never `#ifdef BOARD`.
- **New video features are written in shared files**, added to `VIDEO_SHARED`, and need at most a small backend hook. The DVR shows the pattern: the backend makes the `dvr_t` with its container writer (`dvr_writer`), pushes encoded frames and requests an IDR when `dvr_want_idr()` asks; everything else is `dvr_run.c`.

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
