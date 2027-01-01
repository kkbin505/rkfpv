#!/bin/sh
# Build the Radxa ZERO 3W package on the PC:
#
#   zero3w/mkpkg.sh [KDIR]
#
# -> build-z3w/rkfpv-zero3w.tar.gz with the programs (make zero3w), scripts,
# default settings, systemd units, the web page, the camera overlays, the OV9281 IQ maker
# and, when KDIR (the board kernel's headers or build tree) is given,
# imx462.ko and ov9281.ko for that kernel.
# Make variables (Z3W_OUT, Z3W_SYSROOT, ...) pass through the environment.
#
# On the board:
#   adb push build-z3w/rkfpv-zero3w.tar.gz /tmp/
#   tar xzf /tmp/rkfpv-zero3w.tar.gz -C /tmp && sudo sh /tmp/rkfpv-zero3w/install.sh
set -e
cd "$(dirname "$0")/.."
KDIR=$1
P=build-z3w/rkfpv-zero3w

make zero3w
rm -rf "$P"
mkdir -p "$P"
# programs: every board's (Makefile COMMON_PROGS) + rkcam, and the shared
# scripts; `bins` tells install.sh what goes to /usr/bin
BINS="rkcam $(make -s print-common-progs)"
for b in $BINS; do cp "build-z3w/$b" "$P/"; done
cp files/fpv files/wfb.sh files/fpv-plugins zero3w/fpv-air "$P/"
echo "$BINS fpv wfb.sh fpv-plugins fpv-air" > "$P/bins"
cp zero3w/install.sh zero3w/rkfpv-link.service zero3w/rkfpv-video.service zero3w/rkfpv-cmd.service \
	zero3w/rkfpv-wifi.service "$P/"
# the web configurator's own files: http://<board>/ works offline
python3 configurator/build_site.py --board "$P/web" > /dev/null
cp boards/zero3w.conf "$P/board.conf"
cp zero3w/txprofiles.conf "$P/txprofiles.conf"
# defaults: the shared files + the profile's BOARD_DEFAULTS
boards/defaults.sh boards/zero3w.conf "$P"

# camera:driver directory, one overlay radxa-zero3-<camera>.dts each
for c in imx462:imx462 imx290:imx462 ov9281:ov9281; do
	dtc -@ -q -I dts -O dtb -o "$P/radxa-zero3-${c%:*}.dtbo" "rk356x/${c#*:}/radxa-zero3-${c%:*}.dts"
done
cp rk356x/ov9281/mkiq.py "$P/"
if [ -n "$KDIR" ]; then
	cross=${Z3W_CROSS:-$(make -s -f Makefile --eval 'p: ; @echo $(Z3W_CROSS)' p)}
	for m in imx462 ov9281; do
		K=build-z3w/kmod-$m
		rm -rf "$K"; mkdir -p "$K"
		cp rk356x/$m/$m.c rk356x/$m/Makefile "$K/"
		make -C "$KDIR" M="$PWD/$K" ARCH=arm64 CROSS_COMPILE="$cross" modules
		cp "$K/$m.ko" "$P/"
	done
fi

{
	echo "version=$(git describe --always --dirty 2>/dev/null || echo unknown)"
	echo "built=$(date '+%F %T')"
	echo "rkfpv_commit=$(git rev-parse --short HEAD 2>/dev/null)"
} > "$P/VERSION"
tar czf "$P.tar.gz" -C build-z3w rkfpv-zero3w
echo "package: $P.tar.gz"
ls -la "$P"
