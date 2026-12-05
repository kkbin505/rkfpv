# rkfpv: steps from zero to a working link

Luckfox Pico Mini A (RV1103, TF-card boot) + SC3336 → rkfpv (H.265) → wfb-ng → ground station.
Status 2026-11-17: 720p30 end to end, 0 lost packets, RSSI −36…−44 dBm on the bench.

```
SC3336 → AIQ/ISP → VI → VENC H.265 → RTP (PT 97) → udp:5600 → wfb_tx → 8812CU ~~~ 8812AU → wfb_rx → udp:5600 → GStreamer
UART3 ↔ mavbridge ↔ wfb ports 16/144 (MAVLink)
UART3 ↔ mspbridge → wfb port 16 (Betaflight, fc_protocol msp: MSP polled, sent on as MAVLink)
```

---

## 1. Host build environment (Debian 13)

```sh
sudo apt install flex bison gawk expect cmake lz4 build-essential git
```

## 2. Luckfox SDK

```sh
cd ~/github
git clone --depth 1 https://github.com/LuckfoxTECH/luckfox-pico
cd luckfox-pico
./build.sh lunch      # RV1103_Luckfox_Pico_Mini, SD card, Buildroot
```

### 2.1 SDK edits (local, not upstream)

| File | Change | Why |
|---|---|---|
| Mini DTS, `&usbdrd_dwc3` | `dr_mode = "otg"; usb-role-switch; role-switch-default-mode = "peripheral";` | one USB port: device for ADB, host for the WiFi card |
| Mini DTS | `&uart3 { status = "okay"; }` | MAVLink to the flight controller |
| Mini DTS | `&uart4 { status = "okay"; }` (UART4_M1: TX GPIO1_C4 = header pin 10, RX GPIO1_C5 = pin 11) | Betaflight serial blackbox (`bblog`, docs/blackbox.md) |
| `luckfox_rv1106_linux_defconfig` | `CONFIG_CFG80211`, `WIRELESS`, `WLAN`, `WEXT` on | Realtek monitor-mode drivers need cfg80211 |
| same | `# CONFIG_USB_MASS_STORAGE is not set` | built-in `g_mass_storage` grabbed the UDC and broke ADB ("dwc3 failed to add gadget") |
| `drivers/usb/dwc3/drd.c` | `dwc3_role_switch.allow_userspace_control = true;` | otherwise no writable `/sys/class/usb_role/*/role` |
| `luckfox_pico_defconfig` (buildroot) | `IW`, `LIBPCAP`, `LIBSODIUM`, `USBUTILS`, `WIRELESS_REGDB` | wfb-ng deps + tools |
| buildroot `package/libffi/0004-...patch` | declare `open_temp_exec_file` | host-libffi fails with GCC 14 |
| Mini BoardConfig `RK_POST_OVERLAY` | add `overlay-rkfpv` | our files go into the image |

```sh
./build.sh            # first full build (kernel + buildroot + oem)
```

## 3. rkfpv repo

```sh
git clone https://github.com/kkbin505/rkfpv ~/github/rkfpv
cd ~/github/rkfpv
make                  # build/rkfpv + build/mavbridge (uClibc toolchain, rpath /oem/usr/lib)
make test             # RTP packetizer unit test on the PC
```

## 4. wfb-ng + WiFi drivers for the board

```sh
luckfox/build-deps.sh     # -> luckfox/out/
```

Builds, at pinned versions (same as OpenIPC → ground stations stay compatible):

| Output | Source | For |
|---|---|---|
| `wfb_tx`, `wfb_rx`, `wfb_tx_cmd` | wfb-ng `ae2122c1` | link |
| `88XXau.ko` | openipc/realtek-wlan `rtl8812au_fpv` + 2 patches | RTL8812AU |
| `88x2cu.ko` | libc0607 rtl88x2cu | RTL8812CU / 8822CU |
| `8812eu.ko` | libc0607 rtl88x2eu + cflags patch | RTL8812EU |

Drivers are built through kbuild (`make -C $KSRC M=...`), not the driver's own Makefile.

## 5. Overlay + image

```sh
DRONE_KEY=~/github/openipc/keys/drone.key luckfox/mkoverlay.sh
cd ../luckfox-pico && ./build.sh      # -> output/image/sd_update.img
```

`mkoverlay.sh` also writes `output/image/dvr.img` (64 KB of zeros) for the DVR partition: without it the SDK packer stops with `dvr.img not found`. Run it again after an SDK clean.

Overlay contents:
- `/usr/bin/rkfpv`, `mavbridge`, `wfb_tx`, `wfb_rx`, `wfb_tx_cmd`, `wfb.sh`
- `/etc/init.d/S99fpv`, `/etc/rkfpv.conf`, `/etc/wfb.yaml`, `/etc/drone.key`
- `/oem/usr/ko/{88XXau,88x2cu,8812eu}.ko`

The key is copied in at build time and never committed (`*.key` in `.gitignore`).

## 6. Flash the TF card

```sh
lsblk                                   # find the card, e.g. /dev/sdc — double check!
sudo dd if=output/image/sd_update.img of=/dev/sdc bs=4M conv=fsync status=progress
sync
```

## 7. Boot logic (`S99fpv`)

1. `/userdata/fpv.off` → do nothing. `/userdata/fpv.force` → always FPV.
2. Wait up to 10 s for a PC: UDC state `default|addressed|configured` → stay **device** (ADB works, FPV off).
3. Otherwise `echo host > /sys/class/usb_role/*/role` → `wfb.sh start` → start rkfpv (log `/var/log/rkfpv.log`).

`wfb.sh` detects the adapter by USB ID, loads the right driver
(non-88XXau get `rtw_tx_pwr_by_rate=0 rtw_tx_pwr_lmt_enable=0 MaxTxBufLen=32`),
sets monitor mode, starts `wfb_tx -u 5600`, telemetry `wfb_tx -p 16` / `wfb_rx -p 144`, and mavbridge on `/dev/ttyS3`.

Back to ADB from FPV mode: `echo device > /sys/class/usb_role/*/role`.

### 7.1 USB cable: plug and play (debug mode)

No WiFi card at boot (or `/userdata/fpv.off`) → `back_to_device`, then `usb_net_start`:

- RNDIS MS OS descriptor written while the gadget is unbound (`compatible_id RNDIS`, `sub_compatible_id 5162001`, `os_desc/use 1`): Windows 10/11 binds its own RNDIS driver, no .inf.
- usb0 = **10.0.0.1/24** (same as the hotspot; the two never run at once). The stock 172.32.0.70 is flushed; `S99usb0config` (172.32.0.93, gadget restart on unplug) is stubbed by `mkoverlay.sh`.
- dnsmasq, DHCP only: 10.0.0.10–.50, `--port=0` (no DNS), no router / DNS options, so the PC's own internet is untouched.
- `dvrhttpd -w /usr/share/fpv/web` on 10.0.0.1:80: the configurator (`build_site.py --board`), `/api/fpv`, `/live`, recordings. adbd keeps running.
- Live view on that page: no WebCodecs on plain http, so H.265 → fMP4 → MSE (`web/mp4mux.js`).
- macOS has no RNDIS driver: NCM later. A home network on 10.0.0.x clashes (the page says so).

## 8. Debugging that was needed

| Symptom | Cause | Fix |
|---|---|---|
| rkfpv: libs not found at boot | librockit lives in `/oem/usr/lib`, uClibc only searches `/lib`, `/usr/lib` | `-Wl,-rpath,/oem/usr/lib` + source `RkEnv.sh` |
| No ADB | built-in `g_mass_storage` bind failed (-22) | disable `CONFIG_USB_MASS_STORAGE` |
| "no USB role switch found" | role file not writable | `allow_userspace_control` in drd.c |
| Switched to host while Windows was enumerating | checked only `configured`, too quickly | 10 s window, accept `default/addressed` |
| rkfpv SIGSEGV ~3.5 s into streaming | pack read with `u32Offset` | read packs like rkipc (`Handle2VirAddr`, `u32Len`), crash handler logs stage |
| GS shows no video | RTP PT 96 | PT 97 (what majestic uses for H.265) |
| Upside-down image | camera mount | `mirror = 1`, `flip = 1` |
| Serial EIO | flaky CP210x | replug; udev rule `MODE=0666` |
| Debug mode: "no usb0" although usb0 is up | after the host round trip `/sys/class/net/usb0` points at the old gadget device (dangling link) | test with `ip link show usb0` |
| Mini: root 100% full, `adb push` deletes the target ("No space left") | SDK writes root as an ext4 only ~2 MB bigger than its files; its grow step in `S20linkmount` compares `/dev/root` with `/dev/mmcblk1p6` and never runs | `S99fpv` `root_grow`: `resize2fs` in the background at boot (no-op once grown) |

Serial console: `/dev/ttyUSB0`, 115200, login `root` / `luckfox`.

## 9. Parameters in use

**rkfpv.conf**: 1280x720@30, H.265 CBR 3500 kbps, GOP 30, stat_time 1, pkt_size 1400, PT 97, slices / intra refresh off, mirror+flip.

**wfb.yaml**: channel 161, 20 MHz, MCS 2, FEC 8/12, no STBC/LDPC, link_id 7669206, txpower = driver default (unset); telemetry ttyS3 @ 115200, FEC 1/2.

## 10. Bench ground station (Linux laptop + RTL8812AU or RTL8812CU)

- RTL8812AU: the OpenIPC `rtl8812au_fpv` driver hangs nl80211 on kernel 6.12 → use svpcom `rtl8812au` v5.2.20 (module `88XXau_wfb`).
- RTL8812CU / 8822CU: the kernel's own `rtw88_8822cu` driver (loads on plug-in) does monitor-mode receive; nothing to build except `wfb_rx`. Tested on 6.12 with a 0bda:c812 card: ~490 pkt/s, RSSI −24/−32 dBm, video clean.
- `gs_start.sh` picks `cu` when an `rtw88_8822cu` interface is present, else `au`; `sudo ADAPTER=au|cu gs/gs_start.sh` overrides.

```sh
gs/build.sh                          # once: driver + host wfb_rx into gs/build/
sudo gs/gs_start.sh [channel]        # load driver, monitor mode (verified, retried), start wfb_rx
gs/stats.sh                          # live: pkts, lost, fec, bad, Mbps, RSSI/SNR per antenna
gs/view.sh                           # GStreamer viewer, run as normal user (not root)
sudo pkill wfb_rx; sudo rmmod 88XXau_wfb   # stop (au; for cu only pkill)
```

### Settings over the link (no tunnel)

`fpv` commands reach the air unit over wfb-ng itself, so the ground station
can change settings while the WiFi card occupies the board's USB port:

```
gs/fpv_air.py -> unix @rkfpv_cmd -> wfb_tx -p 145 ==air==> wfb_rx -p 145 -> fpvd (127.0.0.1:7003)
gs/fpv_air.py <- udp 127.0.0.1:7002 <- wfb_rx -p 17 <==air== wfb_tx -p 17 <- fpvd reply (7004)
```

```sh
sudo gs/gs_remote.sh                 # after gs_start.sh: GS wfb_tx -p 145 + wfb_rx -p 17
gs/fpv_air.py status                 # any fpv command, JSON reply
gs/fpv_air.py set txpower_8812cu 40
gs/txsweep.py                        # TX power sweep: RSSI per level, ceiling, heat fade
sudo gs/gs_remote.sh stop
```

- Air side: `wfb.sh start_remote` (`remote_enabled`, default true), fpvd `-r 7003:127.0.0.1:7004`.
- Encrypted with the link keys; the GS input is an abstract unix socket, so only programs on that PC can send.
- Over the air fpvd refuses `mode`, `hotspot`, `reset`, `preview` and `plugins` (they take the link down with no way back).
- Radio ports follow OpenIPC's convention (high bit = uplink) and stay clear of video 0, MAVLink 16/144 and the tunnel 32/160.
- `txsweep.py` steps the level (0.5 dB per level on every card), restores the original level at the end or on Ctrl-C, and stops if the link collapses (brown-out).
- The GS card must be able to inject: the 8812AU on the svpcom driver does; check the 8812CU on rtw88 before relying on it.

Viewer pipeline: `udpsrc :5600 (payload=97) → rtpjitterbuffer latency=30 → rtph265depay → h265parse → avdec_h265 → xvimagesink sync=false`.

Result: 1280x720 @ 30 fps, 0 lost, a few FEC recoveries/s, SNR 23–26 dB.

## 11. Open items

1. Check whether panning still tears (try `slice_bytes = 1300`, `intra_refresh`).
2. OOM at boot kills the telemetry `wfb_rx` (~2 MB free) → trim services (dhcpcd, ntpd, telnet…).
3. Reflash: card still has the old S99fpv.
4. Push the repo.
5. Move SDK edits into Mini-only files / fork luckfox-pico.
6. Later: wfb_tun + SSH over the link, WiFi hot-plug re-detect, 8812CU TX power tuning.

## 12. Settings tool: `fpv` CLI + PC configurator

- Board: `fpv get | set k v … | schema | status | log | restart | mode | reset` (add `--json`). The parameter table in `files/fpv` is the single list of settings.
- Logs now persist in `/userdata/log` (`rkfpv.log`, `rkfpv.prev.log`, `fpv.log`) so they survive the reboot into ADB mode.
- PC: `python3 configurator/rkfpvconf.py` → Betaflight-style UI in the browser, talks to the board via `adb shell fpv … --json`.
- Before reflashing: `adb push files/fpv /usr/bin/` (or the UI's *Install / update on board*).
- Tests: `test/test_fpv.sh` (dash + busybox sh), part of `make test`.

## 13. DVR (recording to the TF card)

- rkfpv records the same H.265 stream it transmits, through the SDK's `librkmuxer`. The file is fragmented MP4 (default) or TS, on the `dvr` partition mounted at `/mnt/dvr`.
- New partition table (set by `luckfox/mkoverlay.sh`): `…,256M(userdata),512M(rootfs),-(dvr)`. **Reflash needed.** First boot formats the DVR partition as ext4.
- Settings: `dvr`, `dvr_segment` (600 s), `dvr_min_free` (300 MB), `dvr_overwrite`, `dvr_format`. Control: `fpv dvr status|start|stop|list|delete|delete-all`.
- Download without removing the card: boot with the PC on USB (debug mode), then use the configurator's DVR tab or `adb pull /mnt/dvr/<file>`.

## 14. Image (ISP) settings and IQ files

- `isp_*` settings call rkaiq at runtime (exposure cap, gain cap, AE delay/damping, NR, BLC/HLC, colour, sharpness, WB, dehaze, anti-flicker). `iq` = the IQ file's value; spatial and temporal NR default to **off**.
- IQ files: stock `/oem/usr/share/iqfiles` is read-only; edits live in `/userdata/iq` (`fpv iq copy-stock|install|history|rollback`, `iq_dir`). Uploads are validated, md5-checked and swapped atomically; the last 5 versions are kept. A custom IQ that fails, or two starts in a row without a frame, falls back to stock.

## 15. Hotspot mode (wireless-settings branch)

- Button: the board's BOOT button. It pulls SARADC channel 0 to GND (`in_voltage0_raw` 1023 released, ~10 pressed); the stock DTS already enables the ADC, no DTS change. (BOOT held at power-up = maskrom, so it is only read after boot.)
- SDK edit: buildroot defconfig `BR2_PACKAGE_HOSTAPD=y`, `BR2_PACKAGE_DNSMASQ=y`.
- fpvd reads the ADC every 200 ms; held 2 s it toggles: `S99fpv hotspot-off` if `/tmp/mode.status` is `hotspot`, else `hotspot-on`. One action per press; ignored while the mode is unset or `switching`.
- hotspot-on:
  - stop rkfpv and wfb
  - `wfb.sh adapter`
  - wlan0 managed, 10.0.0.1/24
  - hostapd (WPA2, settings from `wfb.yaml` `hotspot:`)
  - dnsmasq DHCP 10.0.0.10–.50
  - `dvrhttpd` on port 80 (with `-w`: the full configurator at `/`, the light recordings page at `/recordings` for the captive-portal popup)
  - `fc_protocol: msp` and `msp_tcp_port` ≠ 0: `wfb.sh msp-forward` starts `mspbridge -l 5761` (pidfile `/var/run/mspbridge-hs.pid`): Betaflight Configurator (desktop app) → manual port `tcp://10.0.0.1:5761`. One client at a time; while it is connected `mspbridge` stops polling and passes bytes raw (MSP and the CLI tab). It also keeps the preview OSD fed.
- hotspot-off restarts wfb and rkfpv.
- Tests: `test_switch.py` (fake ADC file), `test_dvrhttpd.py`, fpv str-type cases.

### 15.1 Betaflight over MSP (`mspbridge`)

- `fpv set fc_protocol msp`; in Betaflight's Ports tab set the UART wired to the board's UART3 to **MSP** (115200, or what `baud` says), not to a telemetry protocol.
- `mspbridge` polls at 5 Hz (MSP v1): `MSP_BOXIDS` once (again after the FC was gone), `MSP_STATUS_EX` (falls back to `MSP_STATUS` on old firmware), `MSP_ANALOG`, `MSP_BATTERY_STATE` (every round until it answers, then every 5th). Layouts from Betaflight 4.5 `src/main/msp/msp.c`.
- It sends what rkfpv's OSD reads from a MAVLink FC (`src/telem.c`), one datagram per round, to wfb_tx `-p 16` and rkfpv (UDP 14560): HEARTBEAT (armed; ACRO / STABILIZE for angle and horizon / RTL for GPS rescue, as Betaflight's own MAVLink telemetry numbers them; failsafe = CRITICAL), SYS_STATUS (V, A, remaining % from `mAh / capacity`), BATTERY_STATUS (mAh), RC_CHANNELS_RAW (RSSI 0–1023 → 0–254). No reply for 3 s: nothing is sent (OSD: NO FC DATA).
- The ground station's uplink (`wfb_rx -p 144`) still runs for the uplink RSSI on the OSD; what arrives there is dropped (the FC speaks no MAVLink).
- Tests: `test/test_mspbridge.py` (host, pty; `mspsim` plays Betaflight, the output is also decoded by `telem.c`), `test/msp_hil.sh` on a board through its real UARTs: `MSP_WIRING=loop` (each UART TX → own RX; `mspsim` relays every byte through ttyS3 one way and ttyS4 the other) or `cross` (TX3 → RX4, TX4 → RX3), at 115200 / 230400 / 921600 baud.

## 16. Luckfox Pico Pro (RV1106G2, 128 MB, SPI NAND boot, TF card for recordings)

Same programs and overlay as the Mini; rkfpv, wfb, fpvd, mavbridge and the WiFi drivers are not board specific (same media libs, kernel config and toolchain). What differs:

| | Mini | Pro |
|---|---|---|
| SDK board (`./build.sh lunch`) | `RV1103_Luckfox_Pico_Mini`, SD card | `RV1106_Luckfox_Pico_Pro_Max`, SPI_NAND |
| Overlay | `luckfox/mkoverlay.sh` | `BOARD=pro luckfox/mkoverlay.sh` |
| System | TF card | onboard 256 MB SPI NAND (ubifs) |
| Recordings | TF card partition `dvr`, formatted on first boot | TF card in the slot, ext4, **never formatted automatically**: `fpv dvr format --yes` or the configurator's *Format card* button |
| CMA | 24M of 64 MB | 48M of 128 MB |
| Image | `output/image/sd_update.img` | `output/image/update.img` |
| Update without reflashing | edit the card on a PC | `luckfox/push-update.sh` (adb) |

SDK edits for the Pro (local, like the Mini's):

| File | Change |
|---|---|
| `rv1106g-luckfox-pico-pro-max.dts` `&usbdrd_dwc3` | `dr_mode = "otg"; usb-role-switch; role-switch-default-mode = "peripheral";` (same as the Mini) |
| same, `&uart3` | `status = "okay"` — UART3_M1: TX GPIO1_D0, RX GPIO1_D1 (other header pins than on the Mini: check the Pro pinout) |
| same, `&uart4` | `status = "okay"` — UART4_M1: TX GPIO1_C4 = header pin 7, RX GPIO1_C5 = pin 6 (blackbox, docs/blackbox.md) |
| Pro_Max SPI_NAND BoardConfig (by `mkoverlay.sh`) | no separate oem partition (`RK_BUILD_APP_TO_OEM_PARTITION` off; the SDK would empty `rootfs/oem` and drop our drivers), table `…4M(boot),10M(userdata),240M(rootfs)`, CMA 48M, no SDIO WiFi stack, `overlay-rkfpv` |

Build (the SDK builds one board at a time; keep the Mini's `sd_update.img` first):

```sh
cd ~/github/luckfox-pico
./build.sh lunch            # RV1106_Luckfox_Pico_Pro_Max, SPI_NAND, Buildroot
./build.sh clean && ./build.sh kernel
cd ~/github/rkfpv && make && luckfox/build-deps.sh      # drivers against this kernel
DRONE_KEY=... BOARD=pro luckfox/mkoverlay.sh
cd ../luckfox-pico && ./build.sh                        # -> output/image/update.img
```

Flash (first time): Windows, Luckfox **SocToolKit**: hold BOOT while plugging USB (maskrom), choose RV1106, load `update.img`, download. Linux alternative: `tools/linux/Linux_Upgrade_Tool` (`upgrade_tool uf update.img`, needs root and its udev rules).

Later updates: `make && luckfox/push-update.sh`, then reboot. Settings and the key stay.

TF card: put it in **before power-on** (the SDK's sdmmc node is non-removable, a card inserted later is not seen). A new card is FAT32: `fpv dvr status` says `unformatted` until `fpv dvr format --yes`. The card the system boots from is never picked (on the Mini only its `dvr` partition is).

To check on the first boot: BOOT button on SARADC channel 0 like the Mini (`cat /sys/bus/iio/devices/iio:device0/in_voltage0_raw`: ~1023 released, ~10 pressed); `fpv status` shows `board: Luckfox Pico Pro Max`.
