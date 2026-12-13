#!/bin/sh
# Collects the corresponding source for a release image into one directory,
# to attach to the GitHub release next to the images (THIRD_PARTY_NOTICES.md,
# docs/release.md). Run after building the images, from a clean checkout of
# the release tag.
#
#   luckfox/release-sources.sh <version> [outdir] [SDK]
#
# Writes <outdir>/rkfpv-<version>-sources/ (default outdir: ./release):
#   rkfpv-<version>.tar.gz            this repo at HEAD (incl. sdk-patches)
#   luckfox-pico-<sdk>-kernel-uboot.tar.xz
#                                     the SDK's kernel and U-Boot trees and
#                                     its board tools (adbd, Buildroot
#                                     inputs, ...), unpatched (apply
#                                     luckfox/sdk-patches/)
#   deps/                             wfb-ng and the Realtek drivers at the
#                                     pinned revisions (luckfox/dl/)
#   buildroot-legal-info.tar          Buildroot `make legal-info`: source and
#                                     license of every package in the image
#   toolchain/                        the SDK toolchain's crosstool-NG
#                                     defconfig and version, plus its source
#                                     tarballs (uClibc-ng, GCC, binutils,
#                                     crosstool-NG, ...) from TOOLCHAIN_SRC=dir
#                                     if given. Nothing is downloaded: without
#                                     them a note says they must be added.
#   SHA256SUMS
set -e

VER=$1
[ -n "$VER" ] || { echo "usage: $0 <version> [outdir] [SDK]" >&2; exit 1; }
HERE=$(cd "$(dirname "$0")/.." && pwd)
OUT=${2:-$HERE/release}
SDK=${3:-${SDK:-$(cd "$HERE/.." && pwd)/luckfox-pico}}
BR=$SDK/sysdrv/source/buildroot/buildroot-2023.02.6
D=$OUT/rkfpv-$VER-sources
TC=$SDK/tools/linux/toolchain/arm-rockchip830-linux-uclibcgnueabihf

[ -z "$(git -C "$HERE" status --porcelain)" ] || { echo "rkfpv has uncommitted changes: the archive would not match the image" >&2; exit 1; }
git -C "$SDK" rev-parse --git-dir > /dev/null 2>&1 || { echo "SDK is not a git checkout: $SDK" >&2; exit 1; }
[ -d "$BR/output/legal-info" ] || { echo "no Buildroot legal-info: run 'make -C $BR legal-info' after the image build" >&2; exit 1; }
for f in "$HERE"/luckfox/dl/*.tar.gz; do [ -e "$f" ] || { echo "no luckfox/dl/*.tar.gz: run luckfox/build-deps.sh" >&2; exit 1; }; done

sdk=$(git -C "$SDK" rev-parse --short=9 HEAD)
[ -e "$D" ] && { echo "exists: $D" >&2; exit 1; }
mkdir -p "$D/deps"

echo "rkfpv $(git -C "$HERE" rev-parse --short=9 HEAD)"
git -C "$HERE" archive --format=tar.gz --prefix="rkfpv-$VER/" -o "$D/rkfpv-$VER.tar.gz" HEAD

echo "luckfox-pico $sdk: kernel, U-Boot, board tools (xz, takes a while)"
git -C "$SDK" archive --format=tar --prefix=luckfox-pico/ HEAD \
	sysdrv/source/kernel sysdrv/source/uboot sysdrv/tools/board |
	xz -T0 -6 > "$D/luckfox-pico-$sdk-kernel-uboot.tar.xz"

echo "wfb-ng and drivers"
cp "$HERE"/luckfox/dl/*.tar.gz "$D/deps/"

echo "Buildroot legal-info"
tar -C "$BR/output" -cf "$D/buildroot-legal-info.tar" legal-info

# The toolchain's libraries (uClibc-ng, libgcc, libstdc++) are in the image,
# so their source belongs here too. The SDK ships the toolchain binary only.
echo "toolchain"
mkdir -p "$D/toolchain"
tc_note=
[ -f "$TC/arm-rockchip830-linux-uclibcgnueabihf_defconfig" ] &&
	cp "$TC/arm-rockchip830-linux-uclibcgnueabihf_defconfig" "$D/toolchain/crosstool-ng.defconfig"
"$TC/bin/arm-rockchip830-linux-uclibcgnueabihf-gcc" -v > "$D/toolchain/gcc-version.txt" 2>&1 || true
n=0
if [ -n "${TOOLCHAIN_SRC:-}" ] && [ -d "$TOOLCHAIN_SRC" ]; then
	for f in "$TOOLCHAIN_SRC"/*.tar.* "$TOOLCHAIN_SRC"/*.tgz; do
		[ -f "$f" ] || continue
		cp "$f" "$D/toolchain/" && n=$((n + 1))
	done
fi
if [ "$n" = 0 ]; then
	tc_note="NOT INCLUDED YET: the toolchain source tarballs (uClibc-ng 1.0.31, GCC 8,
    binutils, crosstool-NG and the other inputs named in
    crosstool-ng.defconfig) must be added to toolchain/ by hand before
    this archive is published."
	echo "NOTE: no toolchain source tarballs (TOOLCHAIN_SRC=dir not set or empty)." >&2
	echo "      Add uClibc-ng 1.0.31, GCC 8, binutils, crosstool-NG and the other" >&2
	echo "      inputs of $D/toolchain/crosstool-ng.defconfig by hand before publishing." >&2
else
	echo "toolchain sources: $n file(s) from $TOOLCHAIN_SRC"
fi

cat > "$D/README.txt" <<EOF
Corresponding source for the rkfpv $VER firmware images.

rkfpv-$VER.tar.gz
    rkfpv at the release tag. Build steps: docs/build-steps.md.
    SDK changes: luckfox/sdk-patches/ (luckfox/apply-sdk-patches.sh).
luckfox-pico-$sdk-kernel-uboot.tar.xz
    Luckfox Pico SDK (https://github.com/LuckfoxTECH/luckfox-pico) commit
    $(git -C "$SDK" rev-parse HEAD), unpatched: Linux kernel,
    U-Boot and sysdrv/tools/board (adbd, Buildroot inputs, ...).
deps/
    wfb-ng and the Realtek WiFi drivers at the revisions the images use;
    their patches are in rkfpv's luckfox/patches/.
buildroot-legal-info.tar
    Buildroot's legal-info: the source and license of every package in the
    root filesystem.
toolchain/
    The SDK toolchain (arm-rockchip830-linux-uclibcgnueabihf, crosstool-NG):
    its defconfig, gcc -v, and the source tarballs of its parts.
    ${tc_note:-Sources included.}
EOF

(cd "$D" && find . -type f ! -name SHA256SUMS | sort | xargs sha256sum > SHA256SUMS)
du -sh "$D"/* "$D"
