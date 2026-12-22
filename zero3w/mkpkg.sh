#!/bin/sh
# Build the Radxa ZERO 3W package on the PC:
#
#   zero3w/mkpkg.sh [KDIR]
#
# -> build-z3w/rkfpv-zero3w.tar.gz with the programs (make zero3w), scripts,
# default settings, systemd units, the camera overlays and, when KDIR (the
# board kernel's headers or build tree) is given, imx462.ko for that kernel.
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
cp files/fpv files/wfb.sh zero3w/fpv-air "$P/"
echo "$BINS fpv wfb.sh fpv-air" > "$P/bins"
cp zero3w/install.sh zero3w/rkfpv-link.service zero3w/rkfpv-video.service zero3w/rkfpv-cmd.service "$P/"
cp boards/zero3w.conf "$P/board.conf"
# defaults: the shared files + the profile's BOARD_DEFAULTS
boards/defaults.sh boards/zero3w.conf "$P"

for o in imx462 imx290; do
	dtc -@ -q -I dts -O dtb -o "$P/radxa-zero3-$o.dtbo" rk356x/imx462/radxa-zero3-$o.dts
done
if [ -n "$KDIR" ]; then
	K=build-z3w/kmod
	rm -rf "$K"; mkdir -p "$K"
	cp rk356x/imx462/imx462.c rk356x/imx462/Makefile "$K/"
	make -C "$KDIR" M="$PWD/$K" ARCH=arm64 CROSS_COMPILE="${Z3W_CROSS:-$(make -s -f Makefile --eval 'p: ; @echo $(Z3W_CROSS)' p)}" modules
	cp "$K/imx462.ko" "$P/"
fi

{
	echo "version=$(git describe --always --dirty 2>/dev/null || echo unknown)"
	echo "built=$(date '+%F %T')"
	echo "rkfpv_commit=$(git rev-parse --short HEAD 2>/dev/null)"
} > "$P/VERSION"
tar czf "$P.tar.gz" -C build-z3w rkfpv-zero3w
echo "package: $P.tar.gz"
ls -la "$P"
