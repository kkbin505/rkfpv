# rkfpv: steps from zero to a working link

Luckfox Pico Mini A (RV1103, TF-card boot) + SC3336 → rkfpv (H.265) → wfb-ng → ground station.
Status 2026-11-17: 720p30 end to end, 0 lost packets, RSSI −36…−44 dBm on the bench.

```
SC3336 → AIQ/ISP → VI → VENC H.265 → RTP (PT 97) → udp:5600 → wfb_tx → 8812CU ~~~ 8812AU → wfb_rx → udp:5600 → GStreamer
UART3 ↔ mavbridge ↔ wfb ports 16/144 (MAVLink)
```

---

## 1. Host build environment (Debian 13)

```sh
sudo apt install flex bison gawk expect cmake lz4 build-essential git
```

## 2. Luckfox SDK

```sh
cd ~/github
# the SDK commit rkfpv's patches and release images are built on (shallow clone of that commit only)
git init luckfox-pico && cd luckfox-pico
git remote add origin https://github.com/LuckfoxTECH/luckfox-pico
git fetch --depth 1 origin 824b817f889c2cbff1d48fcdb18ab494a68f69d1
git checkout FETCH_HEAD
./build.sh lunch      # RV1103_Luckfox_Pico_Mini, SD card, Buildroot
```

### 2.1 SDK changes (`luckfox/sdk-patches/`)

```sh
../rkfpv/luckfox/apply-sdk-patches.sh   # needs the rkfpv repo (section 3); safe to run again
```

The patches were made on SDK commit `824b817f8`. What they change:

| Patch | Change | Why |
|---|---|---|
| 0001 Mini DTS, `&usbdrd_dwc3` | `dr_mode = "otg"; usb-role-switch; role-switch-default-mode = "peripheral";` | one USB port: device for ADB, host for the WiFi card |
| 0001 Mini DTS | `&uart3 { status = "okay"; }` | MAVLink to the flight controller |
| 0001 Mini DTS | `&uart4 { status = "okay"; }` (UART4_M1: RX GPIO1_C4 = header pin 10, TX GPIO1_C5 = pin 11) | Betaflight serial blackbox (`bblog`, docs/blackbox.md) |
| 0002 Pro/Max DTS | the same three | same |
| 0003 `luckfox_rv1106_linux_defconfig` | `CONFIG_CFG80211`, `WIRELESS`, `WLAN`, `WEXT` on | Realtek monitor-mode drivers need cfg80211 |
| 0003 same | `# CONFIG_USB_MASS_STORAGE is not set` | built-in `g_mass_storage` grabbed the UDC and broke ADB ("dwc3 failed to add gadget") |
| 0004 `drivers/usb/dwc3/drd.c` | `dwc3_role_switch.allow_userspace_control = true;` | otherwise no writable `/sys/class/usb_role/*/role` |
| 0005 `drivers/media/i2c/sc3336.c` | 1152x648 2x2-binning mode, 60 fps | 60 fps link mode |
| 0006 `cif/mipi-csi2.c` | mask the fs/fe mismatch interrupt after 16 in a stream | it fires on every frame in the binning mode; the console prints cost IRQ time |
| 0007 android-tools | adbd reports `rkfpv` | `adb devices -l` showed `model:Nexus_4` |
| 0008 `luckfox_pico_defconfig` (buildroot) | `IW`, `LIBPCAP`, `LIBSODIUM`, `USBUTILS`, `WIRELESS_REGDB`, `HOSTAPD`, `DNSMASQ` | wfb-ng deps, tools, hotspot |
| (script) buildroot `package/libffi/0004-...patch` | declare `open_temp_exec_file` | host-libffi fails with GCC 14. Buildroot is unpacked by the first `./build.sh`: run `apply-sdk-patches.sh` again after that |
| (mkoverlay.sh) BoardConfig | partition table, `overlay-rkfpv` in `RK_POST_OVERLAY`; Pro: oem in rootfs, CMA 48M | done for the board being built, section 5 |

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
3. Otherwise `echo host > /sys/class/usb_role/*/role` → `wfb.sh start` → start rkfpv (log `/userdata/log/rkfpv.log`, the previous run in `rkfpv.prev.log`; `fpv log rkfpv`). A watchdog restarts rkfpv if it exits or stops delivering frames.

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

**rkfpv.conf**: 1280x720@30, H.265 CBR 3500 kbps, GOP 30, stat_time 1, pkt_size 1400, PT 97, slices / intra refresh off, `mirror = 0`, `flip = 0` (camera upright; both 1 for an upside-down mount), `osd = 1`. Bad values are logged and ignored, not fatal.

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

- Air side: `wfb.sh start_remote` (`remote_enabled`, **default false**: the release images use the public OpenIPC key, docs/keys.md; turning it on with that key prints a warning), fpvd `-r 7003:127.0.0.1:7004`.
- Encrypted with the link keys; the GS input is an abstract unix socket, so only programs on that PC can send. With the default key anyone can send, hence off by default.
- Over the air fpvd accepts only `get`, `status`, `log`, `set`, `restart`, `version`, `schema`, `dvr status|start|stop|list`, `blackbox status`, `iq status|list`. Everything else (`mode`, `hotspot`, `reset`, `preview`, `plugins`, `dvr format|delete`, `iq install`, self-tests) is refused over the radio. fpvd runs radio requests with `FPV_ORIGIN=radio`, and `fpv set` then also refuses `channel`, `width`, `link_id`, `remote_enabled`, `telemetry_uplink`, `hotspot_*`, `dvr_min_free`, `dvr_overwrite` and TX power above the default; `get` / `schema` return the hotspot password empty (`files/fpv` `radio_denied`, `SECRET_KEYS`).
- FC uplink (`telemetry_uplink`, default `auto`): with the public default key `wfb.sh` starts `mavbridge -U`, which drops the radio uplink (ground → FC) and keeps the downlink, `-j` and `-q`.
- Radio ports follow OpenIPC's convention (high bit = uplink) and stay clear of video 0, MAVLink 16/144 and the tunnel 32/160.
- `txsweep.py` steps the level (0.5 dB per level on every card), restores the original level at the end or on Ctrl-C, and stops if the link collapses (brown-out).
- The GS card must be able to inject: the 8812AU on the svpcom driver does; check the 8812CU on rtw88 before relying on it.

Viewer pipeline: `udpsrc :5600 (payload=97) → rtpjitterbuffer latency=30 → rtph265depay → h265parse → avdec_h265 → xvimagesink sync=false`.

Result: 1280x720 @ 30 fps, 0 lost, a few FEC recoveries/s, SNR 23–26 dB.

## 11. Open items

Tracked as GitHub issues; the alpha's known issues are in the release notes (docs/release-notes-v0.1.0-alpha.1.md). Still open from the bring-up:

1. Keyframe request from the ground station after packet loss (PixelPilot freezes up to ~1 s).
2. Adaptive link (MCS / bitrate following the link quality).
3. 8812CU: 5 GHz hotspot (issue #16), TX power tuning.
4. WiFi card hot-plug re-detect.

## 12. Settings tool: `fpv` CLI + PC configurator

- Board: `fpv get | set k v … | schema | status | log | restart | mode | reset` (add `--json`). The parameter table in `files/fpv` is the single list of settings.
- Logs persist in `/userdata/log` (`rkfpv.log`, `rkfpv.prev.log`, `fpv.log`) so they survive the reboot into ADB mode.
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

## 15. Hotspot mode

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
- hotspot-off restarts wfb and rkfpv.
- Tests: `test_switch.py` (fake ADC file), `test_dvrhttpd.py`, fpv str-type cases.

## 16. Luckfox Pico Mini B and Pico Pro (SPI NAND boot, TF card for recordings)

Same programs and overlay as the Mini A; rkfpv, wfb, fpvd, mavbridge and the WiFi drivers are not board specific (same media libs, kernel config and toolchain). What differs:

| | Mini A | Mini B | Pro / Max |
|---|---|---|---|
| SDK board (`./build.sh lunch`) | `RV1103_Luckfox_Pico_Mini`, SD card | `RV1103_Luckfox_Pico_Mini`, SPI_NAND | `RV1106_Luckfox_Pico_Pro_Max`, SPI_NAND |
| Overlay | `luckfox/mkoverlay.sh` (`BOARD=mini`) | `BOARD=mini-b luckfox/mkoverlay.sh` | `BOARD=pro luckfox/mkoverlay.sh` |
| System | TF card | onboard 128 MB SPI NAND (ubifs): rootfs 106 MB, userdata 16 MB | onboard 256 MB SPI NAND (ubifs) |
| Recordings | TF card partition `dvr`, formatted on first boot | TF card in the slot, ext4, **never formatted automatically**: `fpv dvr format --yes` or the configurator's *Format card* button | same as Mini B |
| CMA | 24M of 64 MB | 24M of 64 MB | 48M of 128 MB |
| Image | `output/image/sd_update.img` | `output/image/update.img` | `output/image/update.img` |
| Update without reflashing | edit the card on a PC | `luckfox/push-update.sh` (adb) | `luckfox/push-update.sh` (adb) |

**Mini B boot order:** a bootable TF card in the slot takes priority over the NAND. The Mini A card image therefore also runs on a Mini B; for recordings on a NAND-installed Mini B use a card with no system on it.

SDK changes for the Pro (DTS: `luckfox/sdk-patches/0002`, section 2.1):

| File | Change |
|---|---|
| `rv1106g-luckfox-pico-pro-max.dts` `&usbdrd_dwc3` | `dr_mode = "otg"; usb-role-switch; role-switch-default-mode = "peripheral";` (same as the Mini) |
| same, `&uart3` | `status = "okay"` — UART3_M1: TX GPIO1_D0, RX GPIO1_D1 (other header pins than on the Mini: check the Pro pinout) |
| same, `&uart4` | `status = "okay"` — UART4_M1: RX GPIO1_C4 = header pin 7, TX GPIO1_C5 = pin 6 (blackbox, docs/blackbox.md) |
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

Flash (first time): Windows, Luckfox **SocToolKit**: hold BOOT while plugging USB (maskrom), choose RV1106 (Pro) or RV1103 (Mini B), load `update.img`, download. Linux alternative: `tools/linux/Linux_Upgrade_Tool` (`upgrade_tool uf update.img`, needs root and its udev rules).

Later updates: `make && luckfox/push-update.sh`, then reboot. Settings and the key stay.

TF card: put it in **before power-on** (the SDK's sdmmc node is non-removable, a card inserted later is not seen; the Mini B's device tree has the same `non-removable`, not yet verified on the board). A new card is FAT32: `fpv dvr status` says `unformatted` until `fpv dvr format --yes`. The card the system boots from is never picked (on the Mini only its `dvr` partition is).

To check on the first boot: BOOT button on SARADC channel 0 like the Mini (`cat /sys/bus/iio/devices/iio:device0/in_voltage0_raw`: ~1023 released, ~10 pressed); `fpv status` shows `board: Luckfox Pico Pro Max`.
