#!/bin/sh
# Install rkfpv on a Radxa ZERO 3W (Radxa OS / Debian bookworm). Run on the
# board, as root, from the unpacked package (zero3w/mkpkg.sh on the PC):
#
#   sudo ./install.sh              install or update
#   sudo ./install.sh --rollback   put back what the first install replaced
#
# What it does:
#   - backs up everything it replaces to /userdata/zero3w-backup/ (first
#     install only, so a rollback always returns to the pre-rkfpv state)
#   - /usr/bin: the programs listed in `bins` (fpv, fpv-air, wfb.sh, rkcam,
#     mavbridge, fpvd, ...)
#   - /etc/fpv/defaults, /etc/fpv/version, /etc/fpv/board.conf (board profile)
#   - /etc/rkfpv.conf, /etc/wfb.yaml and /etc/txprofiles.conf only if missing: from the defaults,
#     plus the old test kit's /opt/rkfpv-air/air.conf values when it exists
#   - systemd: rkfpv-link + rkfpv-video + rkfpv-cmd + rkfpv-wifi enabled,
#     the test kit's rkfpv-air.service disabled (kept installed)
#   - /usr/share/fpv/web: the web page (rkfpv-wifi serves it at home and on
#     the hotspot)
#   - UART overlays: UART3-M0 (FC MAVLink, ttyS3) and UART4-M1 (blackbox,
#     ttyS4)
#   - /etc/sudoers.d/rkfpv-fpv: `sudo -n /usr/bin/fpv` without a password,
#     so `adb shell fpv set ...` (configurator) can write the settings
#   - camera drivers and overlays when the package has them (imx462.ko and
#     ov9281.ko for this kernel; overlays not in use are added disabled), and
#     the OV9281's IQ file, made from the IMX462 one (mkiq.py) if missing
set -e
cd "$(dirname "$0")"

BK=/userdata/zero3w-backup
# flight-controller UART for MAVLink: UART3-M0 = header pin 3 (RX), pin 5
# (TX) = /dev/ttyS3, the device name the shared wfb.yaml (serial: ttyS3) uses.
# Blackbox: UART4-M1 = pin 16 (RX), pin 18 (TX) = /dev/ttyS4 (board.conf BB_DEV)
UART_DTBOS="rk3568-uart3-m0.dtbo rk3568-uart4-m1.dtbo"
KVER=$(uname -r)
DTBO=/boot/dtbo
CAMERAS="imx462 imx290 ov9281"
IQ_DIR=/etc/iqfiles
OV9281_IQ=$IQ_DIR/ov9281_RPI-OV9281_default.json
IMX462_IQ=$IQ_DIR/imx462_WS-IMX462-A_default.json
# the OV9281 driver allows 120 fps only when loaded with max_fps=120; rkaiq
# then runs it at the fps setting (60 or 120)
OV9281_OPTS=/etc/modprobe.d/rkfpv-ov9281.conf

die() { echo "install.sh: $*" >&2; exit 1; }
[ "$(id -u)" = 0 ] || die "run as root (sudo)"
grep -qa "ZERO 3" /proc/device-tree/model 2>/dev/null || die "not a Radxa ZERO 3 board ($(tr -d '\0' < /proc/device-tree/model 2>/dev/null))"

UNITS="rkfpv-link.service rkfpv-video.service rkfpv-cmd.service rkfpv-wifi.service"
WEB=/usr/share/fpv/web

if [ "$1" = --rollback ]; then
	[ -f "$BK/manifest" ] || die "no backup in $BK"
	systemctl disable --now rkfpv-video rkfpv-link rkfpv-cmd rkfpv-wifi 2>/dev/null || true
	rm -rf "$WEB"
	while read -r f; do
		if [ -e "$BK/files$f" ]; then cp -a "$BK/files$f" "$f"
		else rm -f "$f"; fi
	done < "$BK/manifest"
	rm -f /etc/systemd/system/rkfpv-link.service /etc/systemd/system/rkfpv-video.service \
		/etc/systemd/system/rkfpv-cmd.service /etc/systemd/system/rkfpv-wifi.service
	[ -f "$BK/adb-user.added" ] && userdel -f shell 2>/dev/null && rm -f "$BK/adb-user.added"
	systemctl daemon-reload
	[ -f "$BK/rkfpv-air.enabled" ] && systemctl enable rkfpv-air
	[ -f "$BK/rkaiq_3A.enabled" ] && systemctl enable rkaiq_3A
	depmod -a
	echo "rolled back from $BK; reboot to finish"
	exit 0
fi

# what goes to /usr/bin: listed by mkpkg.sh (every board's programs + rkcam
# + the scripts), so a new shared program needs no change here
[ -f bins ] || die "package incomplete: bins missing"
BINS=$(cat bins)
for f in $BINS rkfpv.conf wfb.yaml txprofiles.conf board.conf $UNITS; do [ -f "$f" ] || die "package incomplete: $f missing"; done

# 1. backup (first install only)
targets=
for b in $BINS; do targets="$targets /usr/bin/$b"; done
targets="$targets /etc/rkfpv.conf /etc/wfb.yaml /etc/txprofiles.conf /etc/fpv/version /etc/fpv/board.conf /etc/fpv/defaults/rkfpv.conf
	/etc/fpv/defaults/wfb.yaml /etc/sudoers.d/rkfpv-fpv /boot/extlinux/extlinux.conf
	/etc/systemd/system/rkfpv-link.service /etc/systemd/system/rkfpv-video.service
	$OV9281_IQ $OV9281_OPTS"
for u in $UART_DTBOS; do
	targets="$targets $DTBO/$u $DTBO/$u.disabled"
done
for o in $CAMERAS; do
	targets="$targets $DTBO/radxa-zero3-$o.dtbo $DTBO/radxa-zero3-$o.dtbo.disabled"
done
for m in imx462 ov9281; do
	targets="$targets /lib/modules/$KVER/extra/$m.ko /lib/modules/$KVER/updates/$m.ko"
done
if [ ! -f "$BK/manifest" ]; then
	mkdir -p "$BK/files"
	for f in $targets; do
		echo "$f" >> "$BK/manifest"
		[ -e "$f" ] && { mkdir -p "$BK/files$(dirname "$f")"; cp -a "$f" "$BK/files$f"; }
	done
	systemctl is-enabled -q rkfpv-air 2>/dev/null && touch "$BK/rkfpv-air.enabled"
	systemctl is-enabled -q rkaiq_3A 2>/dev/null && touch "$BK/rkaiq_3A.enabled"
	echo "backup: $BK (rollback: sudo sh $BK/install.sh --rollback)"
fi
# the rollback works without the package; refreshed on every install, so it
# also undoes what a newer installer added (the backup itself stays the first)
cp "./$(basename "$0")" "$BK/install.sh.tmp" && mv -f "$BK/install.sh.tmp" "$BK/install.sh"

# 2. programs and defaults
systemctl stop rkfpv-video rkfpv-link 2>/dev/null || true
systemctl stop rkfpv-air 2>/dev/null || true
for b in $BINS; do install -m 755 "$b" /usr/bin/; done
mkdir -p /etc/fpv/defaults /etc/fpv/plugins.d /userdata/log
install -m 644 rkfpv.conf wfb.yaml /etc/fpv/defaults/
# the board profile: what fpv offers on this board
install -m 644 board.conf /etc/fpv/board.conf
# the web page: replaced as a whole (no files left from an older version)
if [ -d web ]; then
	rm -rf "$WEB.new" && mkdir -p "$WEB.new" && cp -r web/. "$WEB.new/" &&
		rm -rf "$WEB" && mv "$WEB.new" "$WEB"
fi
{
	grep -E '^(version|built|rkfpv_commit)=' VERSION 2>/dev/null || true
	echo "board=zero3w"
	echo "installed=zero3w-install $(date '+%F %T')"
} > /etc/fpv/version

# 3. settings: keep the user's; a first install takes the test kit's values
fresh=0
[ -f /etc/rkfpv.conf ] || { cp rkfpv.conf /etc/rkfpv.conf; fresh=1; }
[ -f /etc/wfb.yaml ] || { cp wfb.yaml /etc/wfb.yaml; fresh=1; }
# the adaptive link's table: yours stays, like the settings
[ -f /etc/txprofiles.conf ] || install -m 644 txprofiles.conf /etc/txprofiles.conf
if [ $fresh = 1 ] && [ -f /opt/rkfpv-air/air.conf ]; then
	echo "taking the settings of /opt/rkfpv-air/air.conf"
	A=$(sh -c '. /opt/rkfpv-air/air.conf; set -- \
		channel "$CHANNEL" width "$WIDTH" mcs_index "$MCS" fec_k "$FEC_K" fec_n "$FEC_N" \
		stbc "$STBC" ldpc "$LDPC" link_id "$LINK_ID" bitrate "$BITRATE" gop "$GOP" \
		txpower_8812au "$TXPOWER_8812AU" txpower_8812cu "$TXPOWER_8812CU" \
		size "${WIDTH_PX}x$HEIGHT_PX" fps "$FPS" pkt_size "$RTP_MTU"
		[ "$ROTATE" = 180 ] && set -- "$@" mirror 1 flip 1
		while [ $# -ge 2 ]; do
			case "$2" in ""|x) ;; *) printf "%s %s " "$1" "$2" ;; esac
			shift 2
		done')
	# one key at a time: a value fpv refuses is reported and skipped
	set -- $A
	while [ $# -ge 2 ]; do
		FPV_INIT=/bin/true /usr/bin/fpv set "$1" "$2" > /dev/null 2>&1 ||
			echo "  $1 = $2: not taken ($(FPV_INIT=/bin/true /usr/bin/fpv set "$1" "$2" 2>&1 | tail -1))"
		shift 2
	done
fi

# 4. sudo rule for fpv (adb's shell user is not root)
# adbd runs the shell as uid 2000, which Radxa OS has no account for, and
# sudo refuses a user missing from passwd: give it one (no login, no home)
if ! getent passwd 2000 > /dev/null; then
	getent group 2000 > /dev/null || groupadd -r -g 2000 shell
	useradd -r -u 2000 -g 2000 -M -d /nonexistent -s /usr/sbin/nologin -c "adb shell (rkfpv)" shell 2>/dev/null &&
		touch "$BK/adb-user.added" || echo "warning: no account for adb's uid 2000: fpv from adb runs without root"
fi
printf '# rkfpv: adb shell / configurator run `fpv` as root (it validates every value)\nALL ALL=(root) NOPASSWD: /usr/bin/fpv\n' > /etc/sudoers.d/rkfpv-fpv.tmp
chmod 440 /etc/sudoers.d/rkfpv-fpv.tmp
if visudo -cf /etc/sudoers.d/rkfpv-fpv.tmp > /dev/null; then
	mv -f /etc/sudoers.d/rkfpv-fpv.tmp /etc/sudoers.d/rkfpv-fpv
else
	rm -f /etc/sudoers.d/rkfpv-fpv.tmp; echo "warning: sudo rule not installed"
fi

# 5. camera drivers and overlays (only what the package carries)
for m in imx462 ov9281; do
	[ -f $m.ko ] || continue
	if modinfo -F vermagic $m.ko | grep -q "^$KVER "; then
		d=/lib/modules/$KVER/extra
		[ -f /lib/modules/$KVER/updates/$m.ko ] && d=/lib/modules/$KVER/updates
		mkdir -p "$d"
		install -m 644 $m.ko "$d/"
		depmod -a
		echo "camera driver: $d/$m.ko"
	else
		echo "warning: $m.ko is not for kernel $KVER: driver not updated"
	fi
done
for o in $CAMERAS; do
	[ -f radxa-zero3-$o.dtbo ] || continue
	if [ -f $DTBO/radxa-zero3-$o.dtbo ]; then
		install -m 644 radxa-zero3-$o.dtbo $DTBO/
	else
		# a new overlay stays disabled until `fpv set camera` picks it
		install -m 644 radxa-zero3-$o.dtbo $DTBO/radxa-zero3-$o.dtbo.disabled
	fi
done
if [ -f ov9281.ko ]; then
	want="options ov9281 max_fps=120"
	if [ "$(cat $OV9281_OPTS 2>/dev/null)" != "$want" ]; then
		echo "$want" > $OV9281_OPTS
		echo "camera driver: OV9281 up to 120 fps ($OV9281_OPTS) from the next boot"
	fi
fi
# the OV9281 IQ file (mono: colour steps off) is derived from the IMX462 one,
# which Radxa OS does not ship under that name: made once, then left alone
if [ -f mkiq.py ] && [ ! -f $OV9281_IQ ]; then
	if [ -f $IMX462_IQ ] && command -v python3 > /dev/null; then
		python3 mkiq.py $IMX462_IQ $OV9281_IQ.tmp && mv -f $OV9281_IQ.tmp $OV9281_IQ &&
			echo "OV9281 IQ file: $OV9281_IQ" || { rm -f $OV9281_IQ.tmp; echo "warning: OV9281 IQ file not made"; }
	else
		echo "warning: no $IMX462_IQ (or python3): no OV9281 IQ file; rkaiq cannot run camera ov9281"
	fi
fi

# 5b. kernel command line, and the UART overlays (FC MAVLink, blackbox): Radxa
# OS ships them disabled
EXT=/boot/extlinux/extlinux.conf
# The camera driver is a module and loads at ~20 s; at ~13 s the ISP stops
# waiting for unready cameras (rkisp_clr_unready_dev) and the sensor is then
# never linked. Re-binding D-PHY + ISP to pick it up is a use-after-free on
# this kernel (the D-PHY's remove() leaves its async notifier registered:
# oops in rockchip_csi2_dphy_probe on the next bind). Skipping that one
# initcall makes the ISP wait, and it completes when the sensor loads.
CAM_BOOT=initcall_blacklist=rkisp_clr_unready_dev
if grep -q "^[[:space:]]*append " "$EXT" 2>/dev/null; then
	if grep "^[[:space:]]*append " "$EXT" | grep -qv "$CAM_BOOT"; then
		sed "/^[[:space:]]*append / { /$CAM_BOOT/! s#append #append $CAM_BOOT # }" "$EXT" > "$EXT.tmp" && mv "$EXT.tmp" "$EXT"
		sync
		echo "camera: ISP waits for the camera driver ($CAM_BOOT) from the next boot"
	fi
else
	echo "warning: no append line in $EXT: camera may not attach (add $CAM_BOOT to the kernel command line)"
fi
# uart_overlay <dtbo> <tty> <what>: enable a UART overlay like rsetup does
# (rename) and add it to every fdtoverlays line
uart_overlay() {
	if grep -q "console=$2" /proc/cmdline; then
		echo "warning: $2 is the console here: $1 not enabled ($3)"
	elif grep -q "$1" "$EXT" 2>/dev/null; then
		echo "$3: $1 already enabled"
	elif [ ! -f "$DTBO/$1" ] && [ ! -f "$DTBO/$1.disabled" ]; then
		echo "warning: no $DTBO/$1: no UART for $3 (enable it in rsetup)"
	elif ! grep -q "^[[:space:]]*fdtoverlays" "$EXT" 2>/dev/null; then
		echo "warning: no fdtoverlays line in $EXT: enable $1 in rsetup ($3)"
	else
		[ -f "$DTBO/$1" ] || mv "$DTBO/$1.disabled" "$DTBO/$1"
		sed "/^[[:space:]]*fdtoverlays/ s#\$# /boot/dtbo/$1#" "$EXT" > "$EXT.tmp" && mv "$EXT.tmp" "$EXT"
		sync
		echo "$3: $1 enabled (/dev/$2) from the next boot"
	fi
}
uart_overlay rk3568-uart3-m0.dtbo ttyS3 "FC UART (pin 3 RX, pin 5 TX)"
uart_overlay rk3568-uart4-m1.dtbo ttyS4 "blackbox UART (pin 16 RX, pin 18 TX)"

# 6. services
install -m 644 $UNITS /etc/systemd/system/
systemctl daemon-reload
systemctl disable rkfpv-air 2>/dev/null || true
# rkaiq runs inside rkcam now; the server only as fpv-air's fallback (started
# by hand then), so not at boot
systemctl disable rkaiq_3A 2>/dev/null || true
systemctl stop rkaiq_3A 2>/dev/null || true
systemctl enable rkfpv-link rkfpv-video rkfpv-cmd rkfpv-wifi
systemctl start rkfpv-link rkfpv-video
systemctl restart rkfpv-cmd rkfpv-wifi
command -v nmcli > /dev/null || echo "warning: no NetworkManager (nmcli): no hotspot and no web page on WiFi"
command -v dnsmasq > /dev/null || echo "warning: no dnsmasq: hotspot clients get no address"

echo
echo "installed. Check: fpv status / fpv log fpv / journalctl -u rkfpv-video"
echo "rollback: sudo sh $BK/install.sh --rollback"
