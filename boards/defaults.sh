#!/bin/sh
# boards/defaults.sh <profile> <outdir>
#
# A board's default settings: the shared files/rkfpv.conf and files/wfb.yaml
# with the profile's BOARD_DEFAULTS ("key value ...") applied by `fpv set`,
# so they are validated like any setting. Writes <outdir>/rkfpv.conf and
# <outdir>/wfb.yaml. A board never keeps its own copy of the defaults: a
# setting added to the shared files reaches every board (docs/porting.md).
set -e
HERE=$(cd "$(dirname "$0")/.." && pwd)
PROFILE=$1 OUT=$2
[ -f "$PROFILE" ] && [ -n "$OUT" ] || { echo "usage: boards/defaults.sh <profile> <outdir>" >&2; exit 2; }
PROFILE=$(cd "$(dirname "$PROFILE")" && pwd)/$(basename "$PROFILE")

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
mkdir -p "$T/etc/fpv" "$T/tmp"
cp "$HERE/files/rkfpv.conf" "$HERE/files/wfb.yaml" "$T/etc/"
BOARD_DEFAULTS=
. "$PROFILE"
if [ -n "$BOARD_DEFAULTS" ]; then
	FPV_ROOT=$T FPV_BOARD_CONF=$PROFILE FPV_INIT=/bin/true \
		sh "$HERE/files/fpv" set $BOARD_DEFAULTS > "$T/set.log" 2>&1 ||
		{ echo "boards/defaults.sh: BOARD_DEFAULTS refused:" >&2; cat "$T/set.log" >&2; exit 1; }
fi
mkdir -p "$OUT"
cp "$T/etc/rkfpv.conf" "$T/etc/wfb.yaml" "$OUT/"
