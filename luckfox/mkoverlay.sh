#!/bin/sh
# Assembles project/cfg/BoardConfig_IPC/overlay/overlay-rkfpv in the Luckfox
# SDK from rkfpv build outputs, and adds it to the board config.
# Run after `make` here and after luckfox/build-deps.sh.
#
#   DRONE_KEY=/path/to/drone.key [BOARD=mini|mini-b|pro] [EXTRA_OVERLAY=dir[:dir...]] \
#       [RKFPV_VERSION=v0.1.0-alpha.1] luckfox/mkoverlay.sh [SDK]
#
#   RKFPV_VERSION: version string in the image (`fpv version`). Default:
#                  `git describe` of this repo (luckfox/version.sh).
#
#   EXTRA_OVERLAY: directories laid over the image root after rkfpv's own
#                  files, e.g. add-on programs and their
#                  etc/fpv/plugins.d/ scripts (docs/extending.md).
#                  Replacing an rkfpv file is allowed but printed.
#   KEEP_NPU=1:    keep loading the NPU driver (rknpu.ko) at boot, for
#                  add-ons that use the NPU (librknnmrt.so is in the
#                  SDK's /oem/usr/lib either way). Off: the driver is not
#                  loaded, as before.
#
#   mini (default): Pico Mini A (or B), RV1103, boots from the TF card,
#                   recordings on the card's "dvr" partition
#   mini-b:         Pico Mini B, RV1103, boots from its 128 MB SPI NAND,
#                   recordings on a TF card in the slot (ext4,
#                   `fpv dvr format --yes`)
#   pro:            Pico Pro/Max, RV1106, boots from SPI NAND, recordings on
#                   a TF card in the slot (ext4, `fpv dvr format --yes`)
#
# The SDK builds one board at a time: `./build.sh lunch` must match BOARD.
#
# The wfb-ng key is never kept in this repo. Default: ../openipc/keys/drone.key
# (OpenIPC's public default pair, which release images use; docs/keys.md).
set -e

HERE=$(cd "$(dirname "$0")/.." && pwd)
SDK=${1:-${SDK:-$(cd "$HERE/.." && pwd)/luckfox-pico}}
BOARD=${BOARD:-mini}
case "$BOARD" in
mini) BOARD_CFG=$SDK/project/cfg/BoardConfig_IPC/BoardConfig-SD_CARD-Buildroot-RV1103_Luckfox_Pico_Mini-IPC.mk ;;
mini-b) BOARD_CFG=$SDK/project/cfg/BoardConfig_IPC/BoardConfig-SPI_NAND-Buildroot-RV1103_Luckfox_Pico_Mini-IPC.mk ;;
pro)  BOARD_CFG=$SDK/project/cfg/BoardConfig_IPC/BoardConfig-SPI_NAND-Buildroot-RV1106_Luckfox_Pico_Pro_Max-IPC.mk ;;
*)    echo "BOARD must be mini, mini-b or pro" >&2; exit 1 ;;
esac
OV=$SDK/project/cfg/BoardConfig_IPC/overlay/overlay-rkfpv
WFB=$HERE/luckfox/out/wfb
KO=$HERE/luckfox/out/88XXau.ko	# all three drivers come from build-deps.sh
KEY=${DRONE_KEY:-$(cd "$HERE/.." && pwd)/openipc/keys/drone.key}

need() { [ -e "$1" ] || { echo "missing: $1" >&2; exit 1; }; }
# S99luckfoxconfigload / S99luckfoxcustomoverlay: bash scripts that dump the
# device tree to text in /tmp (RAM) and run dtc while rkfpv is starting; the
# board hung there at boot. Pins come from our DTS, so they have nothing to do.
# S99usb0config: puts 172.32.0.93 on usb0 and restarts the gadget on unplug;
# S99fpv gives usb0 10.0.0.1 with DHCP instead (debug mode).
# S50sshd: no root login over the network in a release image (ADB on USB
# stays; TCP 5555 is closed by files/iptables.conf).
TRIM_SERVICES="S49ntp S50telnet S50sshd S41dhcpcd S99python S99hciinit S60micinit S99_auto_reboot S80dnsmasq S99luckfoxconfigload S99luckfoxcustomoverlay S99usb0config"
TRIM_MODULES="rknpu snd-soc-rv1106 motor rve imx415 os04a10 sc4336 sc530ai gc2053 sc200ai sc401ai sc450ai techpoint mis5001 mia1321"
if [ "${KEEP_NPU:-0}" = 1 ]; then
	TRIM_MODULES=$(echo " $TRIM_MODULES " | sed 's/ rknpu / /; s/^ //; s/ $//')
fi
need "$HERE/build/rkfpv"
need "$HERE/build/mavbridge"
need "$HERE/build/fpvd"
need "$HERE/build/dvrhttpd"
need "$HERE/build/bblog"
need "$HERE/build/bbsend"
need "$HERE/build/ftdump"
need "$KEY"
need "$WFB/wfb_tx"
need "$WFB/wfb_rx"
need "$KO"
# check the extra directories before anything is changed
IFS_OLD=$IFS; IFS=:
for x in ${EXTRA_OVERLAY:-}; do
	[ -d "$x" ] || { echo "EXTRA_OVERLAY: not a directory: $x" >&2; exit 1; }
done
IFS=$IFS_OLD

rm -rf "$OV"
install -d "$OV/usr/bin" "$OV/etc/init.d" "$OV/etc/fpv/plugins.d" "$OV/oem/usr/ko" "$OV/mnt/dvr"

install -m 755 "$HERE/build/rkfpv" "$HERE/build/mavbridge" "$HERE/build/fpvd" "$HERE/build/dvrhttpd" "$HERE/build/bblog" "$HERE/build/bbsend" "$HERE/build/ftdump" "$OV/usr/bin/"
install -m 755 "$HERE/files/wfb.sh" "$HERE/files/fpv" "$HERE/files/fpv-plugins" "$OV/usr/bin/"
install -m 755 "$WFB/wfb_tx" "$WFB/wfb_rx" "$OV/usr/bin/"
[ -e "$WFB/wfb_tx_cmd" ] && install -m 755 "$WFB/wfb_tx_cmd" "$OV/usr/bin/"
# The SDK's udev rule 61-sd-cards-auto-mount mounts every ext4/vfat SD
# partition at /mnt/sdcard at boot, before S99fpv: the recording card then
# sits there too and /mnt/dvr inherits that mount's options (no
# errors=remount-ro). S99fpv mounts the card. The SDK's eudev reads rules only
# from /lib/udev/rules.d (its /etc path is the build host's), so the overlay
# replaces the file there with one that holds only a comment.
install -d "$OV/lib/udev/rules.d"
printf '# disabled by rkfpv: S99fpv mounts the recording card at /mnt/dvr (luckfox/mkoverlay.sh)\n' > "$OV/lib/udev/rules.d/61-sd-cards-auto-mount.rules"
install -m 755 "$HERE/files/S21appinit" "$HERE/files/S99fpv" "$OV/etc/init.d/"
install -m 644 "$HERE/files/rkfpv.conf" "$HERE/files/wfb.yaml" "$HERE/files/motd" "$HERE/files/iptables.conf" "$OV/etc/"
# pristine copies for `fpv reset`
install -d "$OV/etc/fpv/defaults"
install -m 644 "$HERE/files/rkfpv.conf" "$HERE/files/wfb.yaml" "$OV/etc/fpv/defaults/"
# 0600 here, but the SDK's copy (rsync --chmod=u=rwX,go=rX in
# project/build.sh post_overlay) makes it 0644 and its static mkfs tools
# keep the build user as owner: S99fpv's secure_files fixes both at boot
install -m 600 "$KEY" "$OV/etc/drone.key"
# say which key went in: an image with a personal key must not be published
OPENIPC_KEY_MD5=24767056dc165963fe6db7794aee12cd	# OpenIPC's default drone.key (docs/keys.md)
if [ "$(md5sum < "$KEY" | cut -d' ' -f1)" = "$OPENIPC_KEY_MD5" ]; then
	echo "wfb key: OpenIPC default ($KEY)"
else
	echo "wfb key: YOUR OWN key ($KEY): do not publish this image (docs/keys.md)"
fi
# firmware version for `fpv version` / `fpv status` (RKFPV_VERSION=... for a release)
{ "$HERE/luckfox/version.sh" "$SDK"; echo "board=$BOARD"; } > "$OV/etc/fpv/version"
chmod 644 "$OV/etc/fpv/version"
sed 's/^/  /' "$OV/etc/fpv/version"
install -m 644 "$HERE"/luckfox/out/*.ko "$OV/oem/usr/ko/"
# SC3336 IQ file with 1152x648 lens-shading entries (sensor = 1152x648, 60 fps;
# without them AE runs to full exposure). The overlay copy replaces the SDK's.
IQ_NAME=sc3336_CMK-OT2119-PC1_30IRC-F16.json
IQ_SRC=$SDK/media/isp/release_camera_engine_rkaiq_rv1106_arm-rockchip830-linux-uclibcgnueabihf/isp_iqfiles/$IQ_NAME
need "$IQ_SRC"
install -d "$OV/oem/usr/share/iqfiles"
python3 "$HERE/luckfox/iq-add-binned-lsc.py" "$IQ_SRC" "$OV/oem/usr/share/iqfiles/$IQ_NAME"
grep -q '"1152x648"' "$OV/oem/usr/share/iqfiles/$IQ_NAME" || { echo "IQ: 1152x648 LSC not added" >&2; exit 1; }
# GC2093 IQ file with lens-shading entries for the 1280x720 crop (720p120)
IQ_NAME=gc2093_SIDA209300461_60IRC_F20.json
IQ_SRC=$(dirname "$IQ_SRC")/$IQ_NAME
need "$IQ_SRC"
python3 "$HERE/luckfox/iq-add-crop-lsc.py" "$IQ_SRC" "$OV/oem/usr/share/iqfiles/$IQ_NAME"
grep -q '"1280x720"' "$OV/oem/usr/share/iqfiles/$IQ_NAME" || { echo "IQ: 1280x720 LSC not added" >&2; exit 1; }
# the web configurator, served by dvrhttpd at http://10.0.0.1/ (USB cable,
# hotspot): the UI that matches this firmware, also without internet
python3 "$HERE/configurator/build_site.py" --board "$OV/usr/share/fpv/web"

# ---- RAM: the Mini has 64 MB, 24 MB of it CMA for video, ~2 MB free in FPV.
# Stock services an air unit does not need (no internet, usb0 has a static
# address, no Bluetooth/mic/python). The overlay replaces each with a stub.
for s in $TRIM_SERVICES; do
	printf '#!/bin/sh\n# disabled by rkfpv to save RAM (luckfox/mkoverlay.sh TRIM_SERVICES)\nexit 0\n' > "$OV/etc/init.d/$s"
	chmod 755 "$OV/etc/init.d/$s"
done
# Kernel modules nobody uses here: NPU, audio, motor, RVE and the other
# camera sensors. Same script as the SDK's, minus those insmod lines.
INSMOD=$SDK/sysdrv/drv_ko/insmod_ko.sh
need "$INSMOD"
pat=$(echo $TRIM_MODULES | sed 's/ /\\|/g')
sed "/^__insmod \($pat\)\.ko/d" "$INSMOD" > "$OV/oem/usr/ko/insmod_ko.sh"
chmod 755 "$OV/oem/usr/ko/insmod_ko.sh"
for m in $TRIM_MODULES; do
	grep -q "^__insmod $m\.ko" "$OV/oem/usr/ko/insmod_ko.sh" && { echo "insmod trim failed: $m" >&2; exit 1; }
done
for m in sc3336 gc2093; do	# gc2093: sdk-patches/0010
	grep -q "^__insmod $m\.ko" "$OV/oem/usr/ko/insmod_ko.sh" || { echo "$m is not loaded at boot (luckfox/apply-sdk-patches.sh)" >&2; exit 1; }
done
if [ "${KEEP_NPU:-0}" = 1 ]; then
	grep -q '^__insmod rknpu\.ko' "$OV/oem/usr/ko/insmod_ko.sh" || { echo "KEEP_NPU=1 but rknpu.ko is not loaded" >&2; exit 1; }
	echo "NPU driver kept (KEEP_NPU=1)"
fi

if [ "$BOARD" = mini ]; then
	# DVR partition: fixed-size rootfs, the rest of the TF card for recordings
	# (formatted on first boot by S99fpv). Changes the card layout: reflash.
	if grep -q '256M(userdata),-(rootfs)"' "$BOARD_CFG"; then
		sed -i 's/256M(userdata),-(rootfs)"/256M(userdata),512M(rootfs),-(dvr)"/' "$BOARD_CFG"
	fi
	grep -q '^export RK_PARTITION_CMD_IN_ENV=.*512M(rootfs),-(dvr)"' "$BOARD_CFG" || { echo "no dvr partition in the table" >&2; exit 1; }
	# The SDK packer (lf_blkenvpackage) wants an image for every partition. The
	# dvr one is 64 KB of zeros: it keeps sd_update.img small (the partition
	# grows to the end of the card) and clears any old filesystem header there,
	# so S99fpv formats it on first boot.
	install -d "$SDK/output/image"
	head -c 65536 /dev/zero > "$SDK/output/image/dvr.img"
elif [ "$BOARD" = mini-b ]; then
	# Mini B on SPI NAND (128 MB): oem merged into rootfs as on the Pro (the
	# SDK would empty rootfs/oem and drop our drivers); its 30M oem goes to
	# rootfs, and userdata grows from 6M (916 KB usable on UBIFS: too small
	# for custom IQ files of 370-620 KB with their history):
	# ...4M(boot),16M(userdata),106M(rootfs). No SDIO WiFi stack.
	# CMA stays 24M (64 MB RAM, as the Mini A). Recordings: TF card slot.
	sed -i \
		-e 's/^export RK_BUILD_APP_TO_OEM_PARTITION=y/# rkfpv: oem merged into rootfs\n# export RK_BUILD_APP_TO_OEM_PARTITION=y/' \
		-e 's/4M(boot),30M(oem),6M(userdata),85M(rootfs)"/4M(boot),16M(userdata),106M(rootfs)"/' \
		-e 's/4M(boot),6M(userdata),116M(rootfs)"/4M(boot),16M(userdata),106M(rootfs)"/' \
		-e 's/^export RK_PARTITION_FS_TYPE_CFG=rootfs@IGNORE@ubifs,oem@\/oem@ubifs,userdata@\/userdata@ubifs/export RK_PARTITION_FS_TYPE_CFG=rootfs@IGNORE@ubifs,userdata@\/userdata@ubifs/' \
		-e 's/^export RK_ENABLE_WIFI=y/# export RK_ENABLE_WIFI=y/' \
		-e 's/ overlay-luckfox-buildroot-webbee//' \
		-e 's/ overlay-luckfox-wifibt-firmware"/"/' \
		"$BOARD_CFG"
	grep -q '^export RK_BUILD_APP_TO_OEM_PARTITION=y' "$BOARD_CFG" && { echo "oem partition still on" >&2; exit 1; }
	grep -q '(oem)' "$BOARD_CFG" && { echo "oem partition still in the table" >&2; exit 1; }
	grep -q '^export RK_PARTITION_CMD_IN_ENV=.*4M(boot),16M(userdata),106M(rootfs)"' "$BOARD_CFG" || { echo "partition table not 16M(userdata),106M(rootfs)" >&2; exit 1; }
	grep -E '^export (RK_PARTITION_FS_TYPE_CFG|RK_BOOTARGS_CMA_SIZE)' "$BOARD_CFG"
else
	# Pro on SPI NAND (256 MB):
	# - no separate oem partition: the SDK packs a separate oem image from
	#   its own staging dir and empties rootfs/oem, which would drop our
	#   /oem/usr/ko drivers and insmod_ko.sh. Merged, the layout is the
	#   Mini's (oem inside rootfs).
	# - CMA 48M of 128 MB: link 720p + a 1080p DVR encoder, ~75 MB for Linux
	# - no SDIO WiFi/BT stack (that is for the onboard-module variant; our
	#   WiFi card is on USB)
	# Recordings go to the TF card slot, nothing to partition here.
	sed -i \
		-e 's/^export RK_BUILD_APP_TO_OEM_PARTITION=y/# rkfpv: oem merged into rootfs\n# export RK_BUILD_APP_TO_OEM_PARTITION=y/' \
		-e 's/4M(boot),30M(oem),10M(userdata),210M(rootfs)"/4M(boot),10M(userdata),240M(rootfs)"/' \
		-e 's/^export RK_PARTITION_FS_TYPE_CFG=rootfs@IGNORE@ubifs,oem@\/oem@ubifs,userdata@\/userdata@ubifs/export RK_PARTITION_FS_TYPE_CFG=rootfs@IGNORE@ubifs,userdata@\/userdata@ubifs/' \
		-e 's/^export RK_BOOTARGS_CMA_SIZE="66M"/export RK_BOOTARGS_CMA_SIZE="48M"/' \
		-e 's/^export RK_ENABLE_WIFI=y/# export RK_ENABLE_WIFI=y/' \
		-e 's/ overlay-luckfox-wifibt-firmware"/"/' \
		"$BOARD_CFG"
	grep -q '^export RK_BUILD_APP_TO_OEM_PARTITION=y' "$BOARD_CFG" && { echo "oem partition still on" >&2; exit 1; }
	grep -q '(oem)' "$BOARD_CFG" && { echo "oem partition still in the table" >&2; exit 1; }
	grep -q '^export RK_BOOTARGS_CMA_SIZE="48M"' "$BOARD_CFG" || { echo "CMA is not 48M" >&2; exit 1; }
	grep -E '^export (RK_PARTITION_CMD_IN_ENV|RK_PARTITION_FS_TYPE_CFG|RK_BOOTARGS_CMA_SIZE)' "$BOARD_CFG"
fi
grep '^export RK_PARTITION_CMD_IN_ENV' "$BOARD_CFG"

# add-on files last, so they can also replace a stub or a config above
IFS=:
for x in ${EXTRA_OVERLAY:-}; do
	IFS=$IFS_OLD
	(cd "$x" && find . ! -type d) | sed 's|^\./||' | while read -r f; do
		if [ -e "$OV/$f" ]; then echo "EXTRA_OVERLAY: $x replaces /$f" >&2; fi
	done
	# files and symlinks only (modes kept): copying the add-on's directories
	# would put their modes on the image's own /, /etc, /usr/bin ...
	# directories tar has to create: 755 like the rest, whatever the umask
	(cd "$x" && find . ! -type d -print0 | tar --null -T - -cf -) | (umask 022; tar -C "$OV" -xpf -)
	echo "extra overlay: $x ($(cd "$x" && find . ! -type d | wc -l) files)"
	IFS=:
done
IFS=$IFS_OLD

# hook the overlay into the board config once
if ! grep -q 'overlay-rkfpv' "$BOARD_CFG"; then
	sed -i 's/^export RK_POST_OVERLAY="\(.*\)"/export RK_POST_OVERLAY="\1 overlay-rkfpv"/' "$BOARD_CFG"
fi
grep '^export RK_POST_OVERLAY' "$BOARD_CFG"
echo "overlay ready ($BOARD): $OV"
find "$OV" -type f | sed "s|$OV||" | sort
