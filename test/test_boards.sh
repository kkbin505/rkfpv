#!/bin/sh
# Guards for "write once, runs on every board" (docs/porting.md): fails when
# a board would fall behind the shared code without anyone noticing.
#   test/test_boards.sh
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
cd "$HERE"
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0; n=0
ok() { n=$((n + 1)); echo "ok   $1"; }
bad() { n=$((n + 1)); fail=$((fail + 1)); echo "FAIL $1"; }

keys() {	# <rkfpv|wfb> <file>: setting names, commented-out ones too
	if [ "$1" = rkfpv ]; then
		sed -n 's/^[# ]*\([a-z][a-z0-9_]*\) *=.*/\1/p' "$2"
	else
		sed -n 's/^ *#* *\([a-z][a-z0-9_]*\): *[^ ].*/\1/p' "$2"
	fi | sort -u
}

COMMON=$(make -s print-common-progs)
[ -n "$COMMON" ] && ok "Makefile lists the programs of every board: $COMMON" || bad "make print-common-progs is empty"

# 1. every installer takes the program list from the Makefile, and names
#    none of the shared programs itself (a hand list falls behind)
for f in luckfox/mkoverlay.sh luckfox/push-update.sh zero3w/mkpkg.sh; do
	grep -q 'print-common-progs' "$f" && ok "$f uses the Makefile's list" || bad "$f does not use make print-common-progs"
	for p in $COMMON; do
		if grep -v '^[[:space:]]*#' "$f" | grep -qw "$p"; then bad "$f names $p by hand"; fi
	done
done

# 2. every board profile is complete and gives valid defaults
for prof in boards/*.conf; do
	b=$(basename "$prof" .conf)
	( set -e; . "./$prof"
	  for v in VIDEO_PROC INIT_PATH VIDEO_MODES SENSOR_RULES; do
		eval "[ -n \"\${$v:-}\" ]" || { echo "$v"; exit 1; }
	  done ) > "$T/miss" 2>&1 && ok "$b: profile complete" || bad "$b: profile lacks $(cat "$T/miss")"

	if boards/defaults.sh "$prof" "$T/$b" > "$T/err" 2>&1; then
		ok "$b: BOARD_DEFAULTS accepted by fpv"
	else
		bad "$b: defaults: $(cat "$T/err")"; continue
	fi
	# every shared setting reaches the board's defaults
	for kind in rkfpv wfb; do
		f=rkfpv.conf; [ $kind = wfb ] && f=wfb.yaml
		miss=$(keys $kind "files/$f" | while read -r k; do
			keys $kind "$T/$b/$f" | grep -qx "$k" || printf '%s ' "$k"
		done)
		[ -z "$miss" ] && ok "$b: every shared $f setting is in its defaults" || bad "$b: $f lacks $miss"
	done
	# the video program's parser accepts the board's defaults
	if [ -x build-host/test_config ]; then
		build-host/test_config "$T/$b/rkfpv.conf" > "$T/cfg" 2>&1 && ok "$b: config parser accepts rkfpv.conf" ||
			bad "$b: config parser: $(tail -3 "$T/cfg")"
	fi
	# every video mode of the profile can be set (a mode only some cameras
	# can run, CAMERA_MAX: together with one of those cameras)
	mkdir -p "$T/r$b/etc/fpv" "$T/r$b/tmp"
	cp "$T/$b/rkfpv.conf" "$T/$b/wfb.yaml" "$T/r$b/etc/"
	modes=$(. "./$prof"; for m in $VIDEO_MODES; do echo "${m%%:*}"; done)
	cams=$(. "./$prof"; for c in $CAMERA_MAX; do echo "${c%%:*}"; done)
	bset() { FPV_ROOT=$T/r$b FPV_BOARD_CONF=$HERE/$prof FPV_INIT=/bin/true sh files/fpv set "$@" > /dev/null 2>&1; }
	for m in $modes; do
		set_ok=0
		bset video_mode "$m" && set_ok=1
		for c in $cams; do
			[ $set_ok = 1 ] && break
			bset video_mode "$m" camera "$c" && set_ok=1
		done
		[ $set_ok = 1 ] &&
			[ "$(FPV_ROOT=$T/r$b FPV_BOARD_CONF=$HERE/$prof sh files/fpv get video_mode 2>/dev/null)" = "video_mode = $m" ] ||
			bad "$b: video_mode $m"
	done
	ok "$b: video modes $(echo $modes)"
done

# 3. no board keeps its own copy of the shared defaults
copies=$(find . -path ./build -prune -o -path ./build-z3w -prune -o -path ./build-host -prune -o \
	\( -name rkfpv.conf -o -name wfb.yaml \) -print | grep -v -e '^./files/' | sort)
[ -z "$copies" ] && ok "no board copies of rkfpv.conf / wfb.yaml" || bad "copies of the shared defaults: $copies"

echo "$((n - fail))/$n passed"
[ $fail -eq 0 ]
