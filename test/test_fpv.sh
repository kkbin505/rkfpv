#!/bin/sh
# Tests for files/fpv against copies of the shipped config files.
#   tests/test_fpv.sh [shell]     (default: run under dash and busybox sh)
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
FPV=$HERE/files/fpv

if [ $# -eq 0 ]; then
	rc=0
	for sh in dash "busybox sh"; do
		command -v ${sh%% *} > /dev/null || continue
		echo "== $sh"
		"$0" "$sh" || rc=1
	done
	# S99fpv: video watchdog, hotspot / link failure paths
	"$HERE/test/test_s99fpv.sh" || rc=1
	exit $rc
fi
SH=$1

T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
fail=0; n=0

setup() {
	rm -rf "$T/root"
	mkdir -p "$T/root/etc/fpv/defaults" "$T/root/userdata/log"
	cp "$HERE/files/rkfpv.conf" "$HERE/files/wfb.yaml" "$T/root/etc/"
	cp "$HERE/files/rkfpv.conf" "$HERE/files/wfb.yaml" "$T/root/etc/fpv/defaults/"
}
fpv() { FPV_ROOT=$T/root $SH "$FPV" "$@"; }
ok() { n=$((n + 1)); echo "ok   $1"; }
bad() { n=$((n + 1)); fail=$((fail + 1)); echo "FAIL $1"; }
check() { # check <name> <expected> <actual>
	[ "$2" = "$3" ] && ok "$1" || bad "$1: expected '$2', got '$3'"
}

setup
check "get bitrate" "bitrate = 3500" "$(fpv get bitrate)"
check "gop default" "gop = auto" "$(fpv get gop)"
fpv set gop 20 > /dev/null; check "gop: a number" "gop = 20" "$(fpv get gop)"
fpv set gop auto > /dev/null; check "gop: back to auto, written to the file" "gop = auto" "$(grep -o '^gop = [a-z0-9]*' "$T/root/etc/rkfpv.conf")"
fpv set gop iq > /dev/null 2>&1 && bad "gop iq accepted" || ok "gop iq rejected"
check "get mcs_index (yaml)" "mcs_index = 2" "$(fpv get mcs_index)"
check "get unset txpower -> auto" "txpower_8812eu = auto" "$(fpv get txpower_8812eu)"
check "get commented max_bitrate -> default" "max_bitrate = 0" "$(fpv get max_bitrate)"
check "get mirror ignores inline comment" "mirror = 0" "$(fpv get mirror)"
check "release defaults: upright camera, OSD on, no remote commands" "flip = 0|osd = 1|remote_enabled = false" \
	"$(fpv get flip osd remote_enabled | tr '\n' '|' | sed 's/|$//')"
check "schema defaults match the files" "0 0 1 false" \
	"$(fpv schema --json | python3 -c 'import json,sys; d={p["key"]:p["default"] for p in json.load(sys.stdin)["params"]}; print(d["mirror"], d["flip"], d["osd"], d["remote_enabled"])')"

# dvr is read when rkfpv starts: `fpv restart` (video) applies it, no reboot
check "dvr applies on a video restart" "video" \
	"$(fpv schema --json | python3 -c 'import json,sys; print([p["apply"] for p in json.load(sys.stdin)["params"] if p["key"]=="dvr"][0])')"

fpv set bitrate 4000 mcs_index 3 > /dev/null
check "set bitrate" "bitrate = 4000" "$(fpv get bitrate)"
check "set mcs_index" "mcs_index = 3" "$(fpv get mcs_index)"
check "only one bitrate line" 1 "$(grep -c '^bitrate' "$T/root/etc/rkfpv.conf")"

fpv set mirror 1 > /dev/null
check "inline comment kept" "mirror = 1                  # mirror + flip = rotate 180° (camera mounted upside down)" \
	"$(grep '^mirror' "$T/root/etc/rkfpv.conf")"

fpv set max_bitrate 4500 > /dev/null
check "uncomment rkfpv key" "max_bitrate = 4500        # VBR only" "$(grep '^max_bitrate' "$T/root/etc/rkfpv.conf")"

fpv set txpower_8812cu 25 > /dev/null
check "uncomment yaml setting, not the prose line" "  txpower_8812cu: 25" "$(grep '^  txpower_8812cu' "$T/root/etc/wfb.yaml")"
check "prose comments untouched" "$(grep '^  # .*[a-z] [a-z]' "$HERE/files/wfb.yaml")" "$(grep '^  # .*[a-z] [a-z]' "$T/root/etc/wfb.yaml")"
check "other cards stay unset" "txpower_8812au = auto" "$(fpv get txpower_8812au)"
fpv set txpower_8812cu auto > /dev/null
check "txpower auto -> commented out" "txpower_8812cu = auto" "$(fpv get txpower_8812cu)"
check "no active txpower line" 0 "$(grep -c '^  txpower' "$T/root/etc/wfb.yaml")"
fpv set txpower_8812eu 64 > /dev/null 2>&1 && bad "txpower 64 accepted" || ok "txpower 64 rejected"

# wfb.sh: per-card key -> iw value, defaults, legacy `txpower` fallback
txp() { # txp <driver> [yaml lines...]  -> mBm wfb.sh would pass to iw
	drv=$1; shift
	printf 'wireless:\n' > "$T/w.yaml"
	for l in "$@"; do printf '  %s\n' "$l" >> "$T/w.yaml"; done
	$SH -c '
		log() { :; }
		iw() { echo "$6"; }
		. /dev/stdin <<"EOS"
'"$(sed -n -e '/^wfb_yaml()/,/^}/p' -e '/^set_txpower()/,/^}/p' "$HERE/files/wfb.sh")"'
EOS
		wfb_dev=wlan0; driver=$1; wfb_yaml "$2"; set_txpower' x "$drv" "$T/w.yaml"
}
check "8812au default 55 -> index"   -5500 "$(txp 88XXau)"
check "8812cu default 40 -> 20 dBm"   2000 "$(txp 88x2cu)"
check "8812eu default 40 -> 20 dBm"   2000 "$(txp 8812eu)"
check "8812au own key"               -6300 "$(txp 88XXau 'txpower_8812au: 63' 'txpower_8812eu: 10')"
check "8812eu own key, not au's"       500 "$(txp 8812eu 'txpower_8812au: 63' 'txpower_8812eu: 10')"
check "8812cu ignores commented key"  2000 "$(txp 88x2cu '# txpower_8812cu: 50')"
check "legacy txpower fallback"       1500 "$(txp 88x2cu 'txpower: 30')"
check "own key beats legacy"          2500 "$(txp 88x2cu 'txpower: 30' 'txpower_8812cu: 50')"

# wfb.sh's parser must still read the edited yaml
fpv set channel 149 stbc 1 > /dev/null
got=$($SH -c '
	. /dev/stdin <<"EOS"
'"$(sed -n '/^wfb_yaml()/,/^}/p' "$HERE/files/wfb.sh")"'
EOS
	wfb_yaml "$1"; echo "$channel $stbc $mcs_index"' x "$T/root/etc/wfb.yaml")
check "wfb.sh parser reads edited yaml" "149 1 3" "$got"

# mavbridge options from wfb.yaml: -j mav_local_port, -q mav_request_hz
mavargs() { # mavargs <yaml> -> the extra options wfb.sh gives mavbridge
	$SH -c '
		. /dev/stdin <<"EOS"
'"$(sed -n -e '/^wfb_yaml()/,/^}/p' -e '/^mav_local()/,/^}/p' "$HERE/files/wfb.sh")"'
EOS
		wfb_yaml "$1"; echo $(mav_local)' x "$1"
}
check "mavbridge options, default yaml" "-q 2" "$(mavargs "$T/root/etc/wfb.yaml")"
grep -v mav_request_hz "$T/root/etc/wfb.yaml" > "$T/old.yaml"
check "mavbridge options, yaml from before the key" "-q 2" "$(mavargs "$T/old.yaml")"
fpv set mav_request_hz 0 mav_local_port 14570 > /dev/null
check "mavbridge options, requests off + local port" "-j 14570" "$(mavargs "$T/root/etc/wfb.yaml")"
fpv set mav_request_hz 5 > /dev/null
check "mavbridge options, both" "-j 14570 -q 5" "$(mavargs "$T/root/etc/wfb.yaml")"
fpv set mav_request_hz 2 mav_local_port 0 > /dev/null

# missing key -> appended under its section
setup
sed -i '/ldpc/d' "$T/root/etc/wfb.yaml"
fpv set ldpc 1 > /dev/null
check "missing yaml key added under section" "broadcast:|  ldpc: 1" \
	"$(grep -A1 '^broadcast:' "$T/root/etc/wfb.yaml" | tr '\n' '|' | sed 's/|$//')"

# adaptive link
setup
check "link_control default" "link_control = none" "$(fpv get link_control)"
fpv set link_control alink alink_max_bitrate 5000 > /dev/null
check "set link_control (yaml, wireless)" "  link_control: alink" "$(grep '^  link_control' "$T/root/etc/wfb.yaml")"
check "set alink_max_bitrate" "alink_max_bitrate = 5000" "$(fpv get alink_max_bitrate)"
fpv set link_control auto > /dev/null 2>&1 && bad "bad link_control accepted" || ok "bad link_control rejected"
fpv set alink_fallback_ms 50 > /dev/null 2>&1 && bad "alink_fallback_ms 50 accepted" || ok "alink_fallback_ms below 200 rejected"
check "alink keys in Radio group" "5" "$(fpv schema --json | python3 -c 'import json,sys; print(sum(1 for p in json.load(sys.stdin)["params"] if p["group"]=="Radio" and (p["key"].startswith("alink_") or p["key"]=="link_control")))')"

# validation: nothing written on any error
setup
cp "$T/root/etc/rkfpv.conf" "$T/a"; cp "$T/root/etc/wfb.yaml" "$T/b"
fpv set bitrate 4000 mcs_index 9 > /dev/null 2>&1 && bad "out of range accepted" || ok "out of range rejected"
fpv set bitrate abc > /dev/null 2>&1 && bad "non-number accepted" || ok "non-number rejected"
fpv set rc xyz > /dev/null 2>&1 && bad "bad enum accepted" || ok "bad enum rejected"
fpv set nosuch 1 > /dev/null 2>&1 && bad "unknown key accepted" || ok "unknown key rejected"
fpv set fec_k 12 fec_n 12 > /dev/null 2>&1 && bad "fec_n <= fec_k accepted" || ok "fec_n <= fec_k rejected"
fpv set bitrate > /dev/null 2>&1 && bad "odd args accepted" || ok "odd args rejected"
# keys are names, never patterns
fpv set channe. 36 > /dev/null 2>&1 && bad "key 'channe.' accepted" || ok "key 'channe.' rejected"
fpv set '.*' 36 > /dev/null 2>&1 && bad "key '.*' accepted" || ok "key '.*' rejected"
fpv set 'channel|' 36 > /dev/null 2>&1 && bad "key 'channel|' accepted" || ok "key 'channel|' rejected"
fpv get 'bitrat.' > /dev/null 2>&1 && bad "get 'bitrat.' accepted" || ok "get 'bitrat.' rejected"
check "get '.*' is no key" "" "$(fpv get '.*' 2>/dev/null)"
# numbers: too long for test(1), signs, leading zeros
for v in 12345678901234567890 99999999999 1000000000 +5 -5 05 '' ' 5' 5x 0x10; do
	fpv set bitrate "$v" > /dev/null 2>&1 && bad "bitrate '$v' accepted" || ok "bitrate '$v' rejected"
done
fpv set isp_ev -12345678901234567890 > /dev/null 2>&1 && bad "isp_ev -20 digits accepted" || ok "isp_ev -20 digits rejected"
fpv set link_id 16777216 > /dev/null 2>&1 && bad "link_id over max accepted" || ok "link_id over max rejected"
# enums and special words: one whole choice only
for kv in "rc cbr,vbr" "rc ,cbr" "rc cbr," "width 20,40" "isp_wb auto,shade" "telemetry_enabled true,false" "rc cb*"; do
	fpv set $kv > /dev/null 2>&1 && bad "enum '$kv' accepted" || ok "enum '$kv' rejected"
done
for kv in "isp_drc iq+off" "isp_drc off+iq" "isp_drc +iq" "isp_drc iq+" "isp_hlc iq+off" "txpower_8812au auto+" "isp_drc ''"; do
	fpv set $kv > /dev/null 2>&1 && bad "special '$kv' accepted" || ok "special '$kv' rejected"
done
cmp -s "$T/a" "$T/root/etc/rkfpv.conf" && cmp -s "$T/b" "$T/root/etc/wfb.yaml" \
	&& ok "files untouched after errors" || bad "files changed after errors"
check "no junk keys written" "" "$(grep -e 'channe\.' -e '^\.' "$T/root/etc/rkfpv.conf" "$T/root/etc/wfb.yaml")"

# 60 fps mode: sensor, size and fps checked together, as they will be
setup
fpv set sensor 1152x648 > /dev/null 2>&1 && bad "sensor 1152x648 alone accepted" || ok "sensor 1152x648 needs size 1152x648"
fpv set size 1152x648 > /dev/null 2>&1 && bad "size 1152x648 with sensor auto accepted" || ok "size 1152x648 needs the binned sensor"
fpv set fps 60 > /dev/null 2>&1 && bad "fps 60 with sensor auto accepted" || ok "fps 60 needs the binned sensor"
case "$(fpv set fps 60 2>&1)" in *"sensor = 1152x648"*) ok "fps 60: the error says how" ;; *) bad "fps 60 error: $(fpv set fps 60 2>&1)" ;; esac
fpv set sensor 1152x648 size 1152x648 fps 60 > /dev/null && ok "one command switches to 60 fps" || bad "60 fps switch: $(fpv set sensor 1152x648 size 1152x648 fps 60 2>&1)"
check "60 fps stored" "sensor = 1152x648|size = 1152x648|fps = 60" "$(fpv get sensor size fps | tr '\n' '|' | sed 's/|$//')"
fpv set fps 45 > /dev/null && ok "fps change in the binned mode" || bad "fps 45 in the binned mode"
fpv set size 1280x720 > /dev/null 2>&1 && bad "size 1280x720 with the binned sensor accepted" || ok "binned sensor keeps size 1152x648"
fpv set sensor auto > /dev/null 2>&1 && bad "sensor auto with size 1152x648 accepted" || ok "sensor auto alone refused"
fpv set sensor auto size 1280x720 fps 30 > /dev/null && ok "one command switches back to 30 fps" || bad "switch back: $(fpv set sensor auto size 1280x720 fps 30 2>&1)"
check "30 fps stored" "sensor = auto|size = 1280x720|fps = 30" "$(fpv get sensor size fps | tr '\n' '|' | sed 's/|$//')"
fpv set sensor auto size 1920x1080 fps 31 > /dev/null 2>&1 && bad "fps 31 with sensor auto accepted" || ok "fps 31 with sensor auto refused"

# video_mode: one setting for sensor + size + fps (not stored itself)
setup
check "video_mode default" "video_mode = 720p30" "$(fpv get video_mode)"
fpv set video_mode 648p60 > /dev/null && ok "video_mode 648p60 accepted" || bad "video_mode 648p60: $(fpv set video_mode 648p60 2>&1)"
check "648p60 sets all three" "sensor = 1152x648|size = 1152x648|fps = 60|video_mode = 648p60" "$(fpv get sensor size fps video_mode | tr '\n' '|' | sed 's/|$//')"
check "video_mode not written to a file" "" "$(grep -h video_mode "$T/root/etc/rkfpv.conf" "$T/root/etc/wfb.yaml")"
fpv set video_mode 1080p30 > /dev/null && ok "back to the full sensor in one step" || bad "video_mode 1080p30: $(fpv set video_mode 1080p30 2>&1)"
check "1080p30 sets all three" "sensor = auto|size = 1920x1080|fps = 30|video_mode = 1080p30" "$(fpv get sensor size fps video_mode | tr '\n' '|' | sed 's/|$//')"
fpv set fps 25 > /dev/null
check "other combinations read as custom" "video_mode = custom" "$(fpv get video_mode)"
cp "$T/root/etc/rkfpv.conf" "$T/a"
fpv set video_mode custom > /dev/null && ok "video_mode custom accepted" || bad "video_mode custom refused"
cmp -s "$T/a" "$T/root/etc/rkfpv.conf" && ok "video_mode custom changes nothing" || bad "video_mode custom changed the config"
fpv set video_mode 720p60 > /dev/null 2>&1 && bad "video_mode 720p60 accepted" || ok "unknown video_mode refused"
cmp -s "$T/a" "$T/root/etc/rkfpv.conf" && ok "files untouched after a bad video_mode" || bad "bad video_mode changed the config"
fpv set video_mode 648p60 fps 50 > /dev/null && ok "keys after video_mode win" || bad "video_mode + fps: $(fpv set video_mode 648p60 fps 50 2>&1)"
check "fps after video_mode" "fps = 50|video_mode = custom" "$(fpv get fps video_mode | tr '\n' '|' | sed 's/|$//')"
fpv set fps video_mode > /dev/null 2>&1 && bad "value 'video_mode' read as a key" || ok "a value is never read as a key"
r=$(fpv --json set video_mode 720p30)
case "$r" in *'"key":"video_mode","value":"720p30","apply":"video"'*) ok "json result has video_mode" ;; *) bad "json result: $r" ;; esac
case "$(fpv set fps 60 2>&1)" in *"fpv set video_mode 648p60"*) ok "fps 60 error names video_mode" ;; *) bad "fps 60 error: $(fpv set fps 60 2>&1)" ;; esac

# ground-station commands with the public default key: allowed, with a warning
setup
printf 'drone' > "$T/root/etc/drone.key"
warn() { fpv set remote_enabled true --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["warning"])'; }
case "$(warn)" in *"public default key"*) bad "warning with a personal key" ;; *) ok "no key warning with a personal key" ;; esac
# the real default key is not in this repo: a copy of fpv that takes this
# file's md5 for the default one (fpv compares only the md5)
FPVK=$T/fpv-key; sed "s/^OPENIPC_KEY_MD5=.*/OPENIPC_KEY_MD5=$(md5sum < "$T/root/etc/drone.key" | cut -d' ' -f1)/" "$FPV" > "$FPVK"
grep -q '^OPENIPC_KEY_MD5=24767056dc165963fe6db7794aee12cd$' "$FPV" && ok "fpv knows the default key's md5" || bad "default key md5 in fpv"
out=$(FPV_ROOT=$T/root $SH "$FPVK" set remote_enabled true --json)
case "$out" in *'"ok":true'*"This board uses the public default key: anyone in range can send it commands. Install your own key first (docs/keys.md)."*) ok "remote_enabled with the default key: set, with the warning" ;;
	*) bad "default key warning: $out" ;; esac
check "remote_enabled stored" "remote_enabled = true" "$(fpv get remote_enabled)"
case "$(FPV_ROOT=$T/root $SH "$FPVK" set remote_enabled true)" in *"public default key"*) ok "warning in text output" ;; *) bad "text warning" ;; esac
case "$(FPV_ROOT=$T/root $SH "$FPVK" set remote_enabled false --json)" in *"public default key"*) bad "warning when turning off" ;; *) ok "no warning when turning off" ;; esac

# only changed files are rewritten
setup
ls -i "$T/root/etc/wfb.yaml" > "$T/ino"
fpv set bitrate 4000 > /dev/null
check "wfb.yaml not rewritten for an rkfpv.conf key" "$(cat "$T/ino")" "$(ls -i "$T/root/etc/wfb.yaml")"
ls -i "$T/root/etc/rkfpv.conf" > "$T/ino"
fpv set bitrate 4000 > /dev/null
check "rkfpv.conf not rewritten for the same value" "$(cat "$T/ino")" "$(ls -i "$T/root/etc/rkfpv.conf")"
fpv reset > /dev/null
ls -i "$T/root/etc/wfb.yaml" > "$T/ino"
fpv reset > /dev/null
check "reset leaves unchanged files" "$(cat "$T/ino")" "$(ls -i "$T/root/etc/wfb.yaml")"
check "reset: no temp files" "" "$(ls "$T/root/etc" | grep -e '\.tmp$' -e 'conf\.' -e 'yaml\.')"
check "no temp files left" "" "$(ls "$T/root/etc" | grep -v -e '^rkfpv.conf$' -e '^wfb.yaml$' -e '^fpv$')"

# JSON output parses
for c in "get" "get bitrate" "schema" "status" "version" "set bitrate 3000" "log rkfpv" "mode" "set bitrate 99999"; do
	out=$(fpv $c --json 2>/dev/null)
	echo "$out" | python3 -m json.tool > /dev/null 2>&1 && ok "json: $c" || bad "json: $c -> $out"
done
check "json error flag" "False" "$(fpv set bitrate 99999 --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["ok"])')"
check "schema has every key" 87 "$(fpv schema --json | python3 -c 'import json,sys; print(len(json.load(sys.stdin)["params"]))')"

# logs with quotes / tabs / backslashes
printf 'stats: 30.0 fps, 3512 kbps, "x"\tq\\z\n' > "$T/root/userdata/log/rkfpv.log"
check "json log text" 'stats: 30.0 fps, 3512 kbps, "x" q\z' \
	"$(fpv log rkfpv --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["text"].strip())')"
check "status parses stats" "30.0 3512" \
	"$(fpv status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["fps"], d["kbps"])')"

# DVR
setup
mkdir -p "$T/root/mnt/dvr" "$T/root/tmp"
D="$T/root/mnt/dvr"
head -c 3000 /dev/zero > "$D/rec_0001_00.mp4"
head -c 2000 /dev/zero > "$D/rec_0001_01.mp4"
head -c 1000 /dev/zero > "$D/rec_0002_00.ts"
head -c 500 /dev/zero > "$D/rec_0001_01.bbl"
touch "$D/notes.txt"
check "dvr list newest first, blackbox logs too" "rec_0002_00.ts rec_0001_01.mp4 rec_0001_01.bbl rec_0001_00.mp4" \
	"$(fpv dvr list --json | python3 -c 'import json,sys; print(" ".join(f["name"] for f in json.load(sys.stdin)["files"]))')"
check "dvr list sizes" "1000" "$(fpv dvr list --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["files"][0]["size"])')"
fpv dvr delete ../../etc/rkfpv.conf > /dev/null 2>&1 && bad "path delete accepted" || ok "path delete rejected"
fpv dvr delete notes.txt > /dev/null 2>&1 && bad "non-recording delete accepted" || ok "non-recording delete rejected"
[ -f "$T/root/etc/rkfpv.conf" ] && [ -f "$D/notes.txt" ] && ok "other files untouched" || bad "other files touched"
fpv dvr delete rec_0001_00.mp4 > /dev/null && [ ! -e "$D/rec_0001_00.mp4" ] && ok "dvr delete" || bad "dvr delete"
fpv dvr delete rec_0009_00.mp4 > /dev/null 2>&1 && bad "missing file delete ok" || ok "missing file delete fails"
fpv dvr delete rec_0001_01.bbl > /dev/null && [ ! -e "$D/rec_0001_01.bbl" ] && ok "blackbox log delete" || bad "blackbox log delete"
fpv dvr delete rec_0001_01.bbl.txt > /dev/null 2>&1 && bad "bad .bbl name accepted" || ok "bad .bbl name rejected"
fpv dvr delete-all > /dev/null
check "delete-all keeps non-recordings" "notes.txt" "$(ls "$D")"
fpv dvr start > /dev/null 2>&1 && bad "start without FPV accepted" || ok "start refused when FPV is off"
check "dvr status off" "stopped" "$(fpv dvr status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["state"])')"
fpv set dvr_segment 300 dvr_format ts dvr_overwrite 0 > /dev/null
check "dvr settings written" "dvr_segment = 300|dvr_overwrite = 0|dvr_format = ts" \
	"$(grep -E '^dvr_(segment|overwrite|format)' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//' | tr '\n' '|' | sed 's/|$//')"
fpv set dvr_format mkv > /dev/null 2>&1 && bad "bad dvr_format accepted" || ok "bad dvr_format rejected"
fpv set dvr_segment 5 > /dev/null 2>&1 && bad "dvr_segment 5 accepted" || ok "dvr_segment below 10 rejected"

# firmware version (/etc/fpv/version from mkoverlay.sh / push-update.sh)
check "version without file" "unknown" "$(fpv version --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["version"])')"
mkdir -p "$T/root/etc/fpv"
printf 'version=v0.1.0-alpha.1\nbuilt=2026-12-02\nrkfpv_commit=abc123456\nsdk_commit=824b817f8\nboard=mini\n' > "$T/root/etc/fpv/version"
check "version text" "rkfpv v0.1.0-alpha.1 (mini), built 2026-12-02" "$(fpv version | head -1)"
check "version json" "v0.1.0-alpha.1 mini abc123456 824b817f8" \
	"$(fpv version --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["version"], d["board"], d["rkfpv_commit"], d["sdk_commit"])')"
check "status has version" "v0.1.0-alpha.1" "$(fpv status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["version"])')"
check "status text version" "version:   v0.1.0-alpha.1" "$(fpv status | grep '^version:')"
echo installed=push-update >> "$T/root/etc/fpv/version"
check "version: installed=push-update" "installed=push-update" "$(fpv version | grep '^installed=')"
check "version json: installed" "push-update" "$(fpv version --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["installed"])')"
rm -f "$T/root/etc/fpv/version"

# Betaflight blackbox (bblog): settings, status, selftest guards
fpv set blackbox 1 blackbox_baud 2000000 dvr_osd 0 > /dev/null
check "blackbox settings written" "dvr_osd = 0|blackbox = 1|blackbox_baud = 2000000" \
	"$(grep -E '^(dvr_osd|blackbox|blackbox_baud) ' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//' | tr '\n' '|' | sed 's/|$//')"
fpv set blackbox_baud 250000 > /dev/null 2>&1 && bad "blackbox_baud 250000 accepted" || ok "blackbox_baud not in the list rejected"
fpv set blackbox_baud 500000 > /dev/null && ok "blackbox_baud 500000 accepted" || bad "blackbox_baud 500000 rejected"
fpv set blackbox_baud 2000000 > /dev/null
fpv set dvr_trigger arm dvr_arm_tail 10 > /dev/null
check "arm trigger settings written" "dvr_trigger = arm|dvr_arm_tail = 10" \
	"$(grep -E '^(dvr_trigger|dvr_arm_tail) ' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//' | tr '\n' '|' | sed 's/|$//')"
fpv set dvr_trigger land > /dev/null 2>&1 && bad "dvr_trigger land accepted" || ok "bad dvr_trigger rejected"
fpv set dvr_arm_tail 61 > /dev/null 2>&1 && bad "dvr_arm_tail 61 accepted" || ok "dvr_arm_tail above 60 rejected"
check "blackbox status: enabled, not running" "True 2000000 stopped" \
	"$(fpv blackbox status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["enabled"], d["baud"], d["state"])')"
check "fpv status has blackbox" "stopped" \
	"$(fpv status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["blackbox"])')"
fpv blackbox selftest 1234 > /dev/null 2>&1 && bad "selftest odd baud accepted" || ok "selftest odd baud rejected"

# local MAVLink port (mavbridge -j), in wfb.yaml under telemetry:
check "mav_local_port default off" "0" "$(fpv get mav_local_port | sed 's/^[^=]*= *//')"
fpv set mav_local_port 14570 > /dev/null
check "mav_local_port written under telemetry" "telemetry:|  mav_local_port: 14570" \
	"$(grep -E '^telemetry:|mav_local_port:' "$T/root/etc/wfb.yaml" | grep -v '#' | tr '\n' '|' | sed 's/|$//')"
fpv set mav_local_port 70000 > /dev/null 2>&1 && bad "mav_local_port 70000 accepted" || ok "mav_local_port out of range rejected"
fpv set mav_local_port 0 > /dev/null
check "mav_request_hz default 2" "2" "$(fpv get mav_request_hz | sed 's/^[^=]*= *//')"
fpv set mav_request_hz 21 > /dev/null 2>&1 && bad "mav_request_hz 21 accepted" || ok "mav_request_hz out of range rejected"
fpv blackbox selftest -r x > /dev/null 2>&1 && bad "selftest bad rate accepted" || ok "selftest bad rate rejected"
for r in 251 1000 99999999999999999999 -1 007; do
	case "$(fpv blackbox selftest -r $r 2>&1)" in *"0..250"*) ok "selftest rate $r rejected" ;; *) bad "selftest rate $r: $(fpv blackbox selftest -r $r 2>&1)" ;; esac
done
check "selftest without UART4" "no /dev/ttyS4" \
	"$(fpv blackbox selftest 2>&1 | sed -n 's/.*\(no \/dev\/ttyS4\).*/\1/p')"
fpv blackbox nope > /dev/null 2>&1 && bad "blackbox bad subcommand accepted" || ok "blackbox bad subcommand rejected"
rm -rf "$T/root/mnt" "$T/root/tmp"
check "no partition -> no-card" "no-card" "$(fpv dvr status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["state"])')"

# DVR card discovery and format (fake sysfs, fake mkfs/mount in PATH)
setup
B="$T/root/sys/class/block"
dstate() { fpv dvr status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["state"])'; }
# Mini: boot card mmcblk1, partition named dvr
mkdir -p "$B/mmcblk1/mmcblk1p6" "$B/mmcblk1/mmcblk1p7" "$B/mmcblk1p6" "$B/mmcblk1p7" "$T/root/proc"
printf 'DEVNAME=mmcblk1p6\nPARTNAME=rootfs\n' > "$B/mmcblk1p6/uevent"
printf 'DEVNAME=mmcblk1p7\nPARTNAME=dvr\n' > "$B/mmcblk1p7/uevent"
echo "console=ttyFIQ0 root=/dev/mmcblk1p6 rootwait" > "$T/root/proc/cmdline"
check "mini: dvr partition" "/dev/mmcblk1p7 part other" "$(fpv dvr device)"
rm -rf "$B/mmcblk1p7" "$B/mmcblk1/mmcblk1p7"
check "mini without dvr partition: boot card never picked" "" "$(fpv dvr device)"
# Pro: NAND boot (ubi), TF card mmcblk0 with one partition
rm -rf "$B"; mkdir -p "$B/mmcblk0/mmcblk0p1" "$B/mmcblk0p1" "$B/mtdblock3" "$T/root/dev"
echo "console=ttyFIQ0 ubi.mtd=5 root=ubi0:rootfs rootfstype=ubifs" > "$T/root/proc/cmdline"
printf 'Luckfox Pico Pro Max\000' > "$T/root/proc/device-tree/model" 2>/dev/null || { mkdir -p "$T/root/proc/device-tree"; printf 'Luckfox Pico Pro Max\000' > "$T/root/proc/device-tree/model"; }
check "pro: TF card first partition" "/dev/mmcblk0p1 card other" "$(fpv dvr device)"
head -c 4096 /dev/zero > "$T/root/dev/mmcblk0p1"          # FAT or blank: not ext4
check "pro: new card is unformatted" "unformatted" "$(dstate)"
check "status board + unformatted" "Luckfox Pico Pro Max unformatted" \
	"$(fpv status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["board"], d["dvr_state"])')"
mkdir -p "$T/bin"
for c in mkfs.ext4 mount umount; do
	printf '#!/bin/sh\necho "%s $*" >> "%s/cmds"\n' "$c" "$T" > "$T/bin/$c"; chmod +x "$T/bin/$c"
done
fpvp() { PATH=$T/bin:$PATH fpv "$@"; }
fpvp dvr format > /dev/null 2>&1 && bad "format without --yes accepted" || ok "format needs --yes"
[ ! -e "$T/cmds" ] && ok "nothing run without --yes" || bad "commands ran without --yes"
fpvp dvr format --yes > /dev/null && grep -q "^mkfs.ext4 -F -q -L dvr -m 0 $T/root/dev/mmcblk0p1\$" "$T/cmds" \
	&& grep -q "^mount -t ext4 .* $T/root/dev/mmcblk0p1 $T/root/mnt/dvr\$" "$T/cmds" \
	&& ok "format: mkfs + mount on the TF card" || bad "format: $(cat "$T/cmds" 2>/dev/null)"
rm -rf "$B/mmcblk0" "$B/mmcblk0p1"
fpvp dvr format --yes > /dev/null 2>&1 && bad "format without a card accepted" || ok "format refuses with no card"
check "pro: no card -> no-card" "no-card" "$(rm -rf "$T/root/mnt"; dstate)"

# OSD layout
setup
check "osd_layout default" "osd_layout = mode:1:25:44,armed:1:25:81,rec:1:457:44,timer:1:908:44,temp:1:898:81,battery:1:25:919,mah:1:25:883,video:1:833:847,uplink:1:833:883,lq:1:908:919,cross:1:500:500,alink:1:25:8,txdrop:1:215:8" "$(fpv get osd_layout)"
fpv set osd_layout "timer:0:10:20,lq:1:0:1000" > /dev/null && ok "osd_layout partial set" || bad "osd_layout partial set"
check "osd_layout written" "osd_layout = timer:0:10:20,lq:1:0:1000" "$(grep '^osd_layout' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//')"
for v in "timer:1:10:20,,lq:1:0:1000" ",timer:1:10:20" "timer:1:10:20," "timer:2:1:1" "timer:1:1001:1" "nope:1:1:1" "timer:1:1" "timer:1:1:1;x" "TIMER:1:1:1" "timer:1:01:1x"; do
	fpv set osd_layout "$v" > /dev/null 2>&1 && bad "osd_layout '$v' accepted" || ok "osd_layout '$v' rejected"
done
check "rejects leave the file" "osd_layout = timer:0:10:20,lq:1:0:1000" "$(grep '^osd_layout' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//')"

# ISP settings: words and ranges
setup
fpv set isp_exp_max 4 isp_nr_temporal iq isp_blc off isp_antiflicker 60 isp_wb shade > /dev/null
check "isp values stored" "isp_exp_max = 4|isp_nr_temporal = iq|isp_blc = off|isp_antiflicker = 60|isp_wb = shade" \
	"$(fpv get isp_exp_max isp_nr_temporal isp_blc isp_antiflicker isp_wb | tr '\n' '|' | sed 's/|$//')"
check "rkfpv.conf keeps the word iq" "isp_nr_temporal = iq" "$(grep '^isp_nr_temporal' "$T/root/etc/rkfpv.conf" | sed 's/ *#.*//')"
fpv set isp_exp_max 34 > /dev/null 2>&1 && bad "isp_exp_max 34 accepted" || ok "isp_exp_max 34 rejected"
fpv set isp_exp_max off > /dev/null 2>&1 && bad "off accepted where not allowed" || ok "off only where allowed"
fpv set isp_sharpness auto > /dev/null 2>&1 && bad "auto accepted on an iq key" || ok "auto only on auto keys"
fpv set txpower_8812cu iq > /dev/null 2>&1 && bad "iq accepted on txpower" || ok "iq only on iq keys"
fpv set isp_antiflicker 55 > /dev/null 2>&1 && bad "antiflicker 55 accepted" || ok "antiflicker 55 rejected"
fpv set isp_ev -30 isp_ae_strategy highlight isp_drc 50 isp_gamma 22 > /dev/null
check "outdoor exposure values stored" "isp_ev = -30|isp_ae_strategy = highlight|isp_drc = 50|isp_gamma = 22" \
	"$(fpv get isp_ev isp_ae_strategy isp_drc isp_gamma | tr '\n' '|' | sed 's/|$//')"
fpv set isp_ev -101 > /dev/null 2>&1 && bad "isp_ev -101 accepted" || ok "isp_ev -101 rejected"
fpv set isp_ev 1-2 > /dev/null 2>&1 && bad "isp_ev 1-2 accepted" || ok "isp_ev 1-2 rejected"
fpv set isp_ev -- > /dev/null 2>&1 && bad "isp_ev -- accepted" || ok "isp_ev -- rejected"
fpv set bitrate -500 > /dev/null 2>&1 && bad "bitrate -500 accepted" || ok "negative bitrate rejected"
fpv set isp_gamma off > /dev/null 2>&1 && bad "isp_gamma off accepted" || ok "off not allowed on isp_gamma"
fpv set isp_ev iq isp_ae_strategy iq isp_drc iq isp_gamma iq > /dev/null
check "metering default" "isp_metering = bottom_strong|isp_hlc = 50" "$(fpv get isp_metering isp_hlc | tr '\n' '|' | sed 's/|$//')"
fpv set isp_metering average > /dev/null
check "metering stored" "isp_metering = average" "$(fpv get isp_metering)"
fpv set isp_metering top > /dev/null 2>&1 && bad "metering top accepted" || ok "metering top rejected"
check "metering on the Image tab" "Exposure" "$(fpv schema --json | python3 -c 'import json,sys; print(next(p for p in json.load(sys.stdin)["params"] if p["key"]=="isp_metering")["group"])')"
check "schema specials" "iq off" "$(fpv schema --json | python3 -c 'import json,sys; print(" ".join(next(p for p in json.load(sys.stdin)["params"] if p["key"]=="isp_nr_spatial")["specials"]))')"
check "schema base type" "int" "$(fpv schema --json | python3 -c 'import json,sys; print(next(p for p in json.load(sys.stdin)["params"] if p["key"]=="isp_nr_spatial")["type"])')"

# IQ files: stock never written, verified install, history, rollback
setup
S="$T/root/oem/usr/share/iqfiles"; C="$T/root/userdata/iq"
mkdir -p "$S"
printf 'stock\r\nno-newline' > "$S/sc3336_T.json"
cp "$S/sc3336_T.json" "$T/stock.orig"
fpv iq copy-stock > /dev/null
cmp -s "$S/sc3336_T.json" "$C/sc3336_T.json" && ok "copy-stock byte-identical (CRLF kept)" || bad "copy-stock changed bytes"
printf 'mine' > "$C/sc3336_T.json"
fpv iq copy-stock > /dev/null
check "copy-stock never overwrites an edit" "mine" "$(cat "$C/sc3336_T.json")"
for i in 1 2 3 4 5 6 7; do
	printf "v$i" > "$C/sc3336_T.json.new"
	fpv iq install sc3336_T.json "$(md5sum "$C/sc3336_T.json.new" | cut -d' ' -f1)" > /dev/null
done
check "install puts the new file in place" "v7" "$(cat "$C/sc3336_T.json")"
check "history keeps the last 5" "3 4 5 6 7" "$(ls "$C/history" | sed 's/.*\.//' | sort -n | tr '\n' ' ' | sed 's/ $//')"
printf 'corrupt' > "$C/sc3336_T.json.new"
fpv iq install sc3336_T.json 00000000000000000000000000000000 > /dev/null 2>&1 && bad "bad md5 accepted" || ok "bad md5 rejected"
check "bad upload leaves the active file" "v7" "$(cat "$C/sc3336_T.json")"
[ ! -e "$C/sc3336_T.json.new" ] && ok "bad upload removed" || bad "bad upload left behind"
cp "$C/history/sc3336_T.json.5" "$T/v5"
fpv iq rollback sc3336_T.json 5 > /dev/null
cmp -s "$T/v5" "$C/sc3336_T.json" && ok "rollback restores byte-identical" || bad "rollback content"
fpv iq rollback sc3336_T.json > /dev/null
check "rollback without a version = previous" "v7" "$(cat "$C/sc3336_T.json")"
echo 2 > "$C/.tries"
printf 'v8' > "$C/sc3336_T.json.new"
fpv iq install sc3336_T.json "$(md5sum "$C/sc3336_T.json.new" | cut -d' ' -f1)" > /dev/null
[ ! -e "$C/.tries" ] && ok "install clears rkfpv's IQ failure count" || bad "install left .tries"
echo 2 > "$C/.tries"
fpv iq rollback sc3336_T.json > /dev/null
[ ! -e "$C/.tries" ] && ok "rollback clears rkfpv's IQ failure count" || bad "rollback left .tries"
fpv iq install ../x.json 0123456789abcdef0123456789abcdef > /dev/null 2>&1 && bad "path name accepted" || ok "path name rejected"
fpv iq install other.json 0123456789abcdef0123456789abcdef > /dev/null 2>&1 && bad "non-stock name accepted" || ok "non-stock name rejected"
cmp -s "$T/stock.orig" "$S/sc3336_T.json" && ok "stock file never changed" || bad "stock file changed"
check "iq status lists both" "sc3336_T.json sc3336_T.json" \
	"$(fpv iq status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["stock"][0]["name"], d["custom"][0]["name"])')"

# hotspot settings (str type)
setup
fpv set hotspot_ssid rkfpv-1a2b hotspot_pass Secret_12.ab hotspot_channel 149 > /dev/null
check "hotspot settings stored" "hotspot_ssid = rkfpv-1a2b|hotspot_pass = Secret_12.ab|hotspot_channel = 149" \
	"$(fpv get hotspot_ssid hotspot_pass hotspot_channel | tr '\n' '|' | sed 's/|$//')"
check "stored under hotspot: in wfb.yaml" "hotspot:|  hotspot_pass: Secret_12.ab|  hotspot_ssid: rkfpv-1a2b" \
	"$(grep -A2 '^hotspot:' "$T/root/etc/wfb.yaml" | tr '\n' '|' | sed 's/|$//')"
for bad in "has space" 'x;reboot' 'a$b' "q'q" ''; do
	fpv set hotspot_ssid "$bad" > /dev/null 2>&1 && bad "ssid '$bad' accepted" || ok "ssid '$bad' rejected"
done
fpv set hotspot_pass short1 > /dev/null 2>&1 && bad "7-char password accepted" || ok "password under 8 rejected"
fpv set hotspot_ssid "$(printf 'a%.0s' $(seq 33))" > /dev/null 2>&1 && bad "33-char ssid accepted" || ok "ssid over 32 rejected"
fpv set hotspot_channel 13 > /dev/null 2>&1 && bad "channel 13 accepted" || ok "channel 13 rejected"
check "schema str pattern" "str 1 32" "$(fpv schema --json | python3 -c 'import json,sys; p=next(x for x in json.load(sys.stdin)["params"] if x["key"]=="hotspot_ssid"); print(p["type"], p["min"], p["max"])')"
mkdir -p "$T/root/tmp"; echo "switch=closed mode_request=hotspot" > "$T/root/tmp/switch.status"; echo hotspot > "$T/root/tmp/mode.status"
check "hotspot status" "closed hotspot rkfpv-1a2b" \
	"$(fpv hotspot status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["switch"], d["mode"], d["ssid"])')"

# every preset in configurator/presets must be accepted by fpv as a whole
for f in "$HERE"/configurator/presets/*.json; do
	setup
	pairs=$(python3 -c 'import json,sys; v=json.load(open(sys.argv[1]))["values"]; print(" ".join(f"{k} {x}" for k,x in v.items()))' "$f")
	fpv set $pairs > /dev/null 2>&1 && ok "preset $(basename "$f")" || bad "preset $(basename "$f"): $(fpv set $pairs 2>&1)"
done
setup

# mode + reset
fpv mode debug > /dev/null; [ -e "$T/root/userdata/fpv.off" ] && ok "mode debug" || bad "mode debug"
fpv mode auto > /dev/null; [ ! -e "$T/root/userdata/fpv.off" ] && ok "mode auto" || bad "mode auto"
# not writable (adb's shell user without root): an error, not "boot mode: auto"
chmod a-w "$T/root/userdata"
if [ -w "$T/root/userdata" ]; then ok "mode unwritable (skipped: running as root)"
elif fpv mode debug > /dev/null 2>&1; then bad "mode debug succeeds without write access"
else ok "mode debug fails without write access"; fi
chmod u+w "$T/root/userdata"
fpv set bitrate 5000 > /dev/null; fpv reset > /dev/null
check "reset" "bitrate = 3500" "$(fpv get bitrate)"

# wired preview: only in debug mode, runs S99fpv preview-on/off
setup
mkdir -p "$T/root/tmp" "$T/root/etc/init.d"
printf '#!/bin/sh\necho "$1" >> %s/init.log\n' "$T" > "$T/root/etc/init.d/S99fpv"
chmod 755 "$T/root/etc/init.d/S99fpv"
rm -f "$T/init.log"
echo fpv > "$T/root/tmp/mode.status"
fpv preview on > /dev/null 2>&1 && bad "preview refused in FPV mode" || ok "preview refused in FPV mode"
[ ! -e "$T/init.log" ] && ok "refused preview ran nothing" || bad "refused preview ran nothing"
echo debug > "$T/root/tmp/mode.status"
fpv preview on > /dev/null && fpv preview off > /dev/null
check "preview on/off in debug mode" "preview-on|preview-off" "$(tr '\n' '|' < "$T/init.log" | sed 's/|$//')"
check "preview status json" '{"ok":true,"running":false,"port":5602,"mode":"debug"}' "$(fpv preview status --json)"
# hotspot mode: live view for the web configurator
rm -f "$T/init.log"
echo hotspot > "$T/root/tmp/mode.status"
fpv preview on > /dev/null && fpv preview off > /dev/null
check "preview on/off in hotspot mode" "preview-on|preview-off" "$(tr '\n' '|' < "$T/init.log" | sed 's/|$//')"
check "status mode in hotspot mode" "hotspot" "$(fpv status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["mode"])')"
sed -i 's/^preview_port = .*/preview_port = 0/' "$T/root/etc/rkfpv.conf"
fpv preview on > /dev/null 2>&1 && bad "preview_port 0 refused" || ok "preview_port 0 refused"

# full disk: cp writes part of the file and fails (ENOSPC), or claims
# success with a short copy. set must refuse and keep both configs whole.
setup
mkdir -p "$T/bin"
for mode in fail short; do
	printf '#!/bin/sh\nhead -c 100 "$1" > "$2"\n[ %s = short ]\n' "$mode" > "$T/bin/cp"
	chmod +x "$T/bin/cp"
	r=$(PATH=$T/bin:$PATH fpv set hotspot_ssid test-net 2>&1)
	case "$r" in *"disk full"*) ok "full disk ($mode): set refused" ;; *) bad "full disk ($mode): set said '$r'" ;; esac
	cmp -s "$HERE/files/wfb.yaml" "$T/root/etc/wfb.yaml" && ok "full disk ($mode): wfb.yaml untouched" || bad "full disk ($mode): wfb.yaml changed"
	cmp -s "$HERE/files/rkfpv.conf" "$T/root/etc/rkfpv.conf" && ok "full disk ($mode): rkfpv.conf untouched" || bad "full disk ($mode): rkfpv.conf changed"
	check "full disk ($mode): no temp files left" "" "$(ls "$T/root/etc" | grep -e '\.new$' -e 'conf\.' -e 'yaml\.')"
done
rm -f "${T:?}/bin/cp"

# video memory pool (mem_pool): a boot env image and a fake /proc/cmdline
BE=$HERE/build-host/bootenv
if [ -x "$BE" ]; then
	setup
	mkdir -p "$T/root/proc" "$T/root/tmp"
	cmdline() { echo "console=ttyFIQ0 root=/dev/mmcblk1p6 rk_dma_heap_cma=$1" > "$T/root/proc/cmdline"; }
	cmdline 24M
	python3 -c 'import zlib,struct,sys; d=b"blkdevparts=mmcblk1:32K(env)\0sys_bootargs= root=/dev/mmcblk1p6 rootfstype=ext4 rk_dma_heap_cma=24M\0\0".ljust(32764,b"\0"); sys.stdout.buffer.write(struct.pack("<I",zlib.crc32(d))+d)' > "$T/env.img"
	pf() { ( export FPV_BOOTENV="$BE" FPV_ENV_FILE="$T/env.img"; fpv "$@" ); }
	envv() { "$BE" -f "$T/env.img" get-arg rk_dma_heap_cma; }
	pj() { pf pool status --json | python3 -c "import json,sys; print(json.load(sys.stdin)['$1'])"; }
	check "mem_pool default auto" "mem_pool = auto" "$(pf get mem_pool)"
	check "720p30 needs 14 MB" "14" "$(pj needed_mb)"
	r=$(pf set video_mode 648p60 --json)
	check "648p60: boot env 8M" "8M" "$(envv)"
	check "648p60 on a 24M boot: reboot frees 16 MB" "True" "$(echo "$r" | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["reboot_needed"] and "give 16 MB more RAM" in d["warning"])')"
	[ -s "$T/root/userdata/bootenv.bak" ] && ok "old env saved before writing" || bad "no bootenv.bak"
	check "648p60 fits a 24M boot: no fallback" "" "$(pf pool fallback)"
	cmdline 8M
	r=$(pf set video_mode 1296p30 2>&1)
	check "1296p30: boot env 24M" "24M" "$(envv)"
	case "$r" in *"needs 24 MB"*"power-cycle to use it"*"648p60"*) ok "1296p30 on an 8M boot: power-cycle note" ;; *) bad "1296p30 note: $r" ;; esac
	check "1296p30 on an 8M boot: runs 648p60" "-s sensor=1152x648 -s size=1152x648 -s fps=60 -s frame_tap=0 -s dvr_size=link|648p60" "$(pf pool fallback | tr '\n' '|' | sed 's/|$//')"
	cmdline 14M
	pf set video_mode 1080p30 > /dev/null
	check "1080p30 on a 14M boot: runs 720p30" "720p30" "$(pf pool fallback | sed -n 2p)"
	check "1080p30: boot env 20M" "20M" "$(envv)"
	pf set video_mode 648p60 frame_tap 1 > /dev/null
	check "648p60 + frame tap: 10M" "10M" "$(envv)"
	pf set video_mode 720p30 frame_tap 0 dvr 1 dvr_size 1920x1080 > /dev/null
	check "720p30 + second DVR encoder: 24M" "24M" "$(envv)"
	pf set dvr_size link > /dev/null
	check "back to link DVR: 14M" "14M" "$(envv)"
	pf set mem_pool 24 > /dev/null
	check "mem_pool 24: fixed 24M" "24M" "$(envv)"
	check "mem_pool 24: needed still 14" "14" "$(pj needed_mb)"
	pf set mem_pool auto > /dev/null
	check "mem_pool auto again: 14M" "14M" "$(envv)"
	pf set mem_pool 12 > /dev/null 2>&1 && bad "mem_pool 12 refused" || ok "mem_pool 12 refused"
	# no changeable env (Pico Pro, or tests without FPV_ENV_FILE): set still works
	r=$(fpv set video_mode 648p60 2>&1) && ok "set without a boot env works" || bad "set without a boot env: $r"
	case "$r" in *"could not update"*) bad "no-env warning shown: $r" ;; *) ok "no warning without a boot env" ;; esac
	cp "$T/env.img" "$T/env.bad" && printf 'X' | dd of="$T/env.bad" bs=1 seek=40 conv=notrunc 2>/dev/null
	r=$( ( export FPV_BOOTENV="$BE" FPV_ENV_FILE="$T/env.bad"; fpv set video_mode 1296p30 2>&1 ) )
	case "$r" in *"could not update the boot env"*) ok "damaged env: warning, not written" ;; *) bad "damaged env: $r" ;; esac
else
	echo "skip mem_pool tests: no $BE (make build-host/bootenv)"
fi

# ---- Radxa ZERO 3W: board profile boards/zero3w.conf as /etc/fpv/board.conf
setup
mkdir -p "$T/root/tmp"
"$HERE/boards/defaults.sh" "$HERE/boards/zero3w.conf" "$T/root/etc"
cp "$T/root/etc/rkfpv.conf" "$T/root/etc/wfb.yaml" "$T/root/etc/fpv/defaults/"
echo board=zero3w > "$T/root/etc/fpv/version"
cp "$HERE/boards/zero3w.conf" "$T/root/etc/fpv/board.conf"
: > "$T/init.log"
printf '#!/bin/sh\necho "$*" >> "%s/init.log"\n' "$T" > "$T/init"; chmod +x "$T/init"
zf() { FPV_ROOT=$T/root FPV_INIT=$T/init $SH "$FPV" "$@" 2>/dev/null; }
zkeys=$(zf schema --json | python3 -c 'import json,sys; print(" ".join(p["key"] for p in json.load(sys.stdin)["params"]))')
check "zero3w: schema keys" "size sensor fps rc bitrate max_bitrate gop stat_time slice_bytes intra_refresh pkt_size pt video_mode mirror flip frame_tap frame_tap_fps frame_tap_scale channel width txpower_8812au txpower_8812cu txpower_8812eu mcs_index stbc ldpc fec_k fec_n link_id link_control alink_max_bitrate alink_fallback_ms alink_keyframe alink_signal tx_backoff telemetry_enabled remote_enabled baud mav_local_port mav_request_hz isp_brightness isp_contrast isp_saturation isp_hue isp_sharpness isp_wb isp_exp_max isp_gain_max isp_antiflicker isp_metering isp_ae_delay isp_ae_damp isp_blc isp_hlc isp_ev isp_ae_strategy isp_drc isp_gamma isp_nr_spatial isp_nr_temporal isp_dehaze iq_dir hotspot_ssid hotspot_pass hotspot_channel hotspot_country osd osd_ext_port osd_ext_ttl_ms osd_layout dvr dvr_usb dvr_trigger dvr_arm_tail dvr_segment dvr_min_free dvr_overwrite dvr_format blackbox blackbox_baud blackbox_osd camera hotspot_mode" "$zkeys"
check "zero3w: OSD on by default, layout settable" "osd = 1|osd_layout = timer:0:10:20" "$(zf set osd_layout timer:0:10:20 > /dev/null; zf get osd osd_layout | tr '\n' '|' | sed 's/|$//')"
check "zero3w: white balance can be locked" "isp_wb = daylight" "$(zf set isp_wb daylight > /dev/null; zf get isp_wb)"
check "zero3w: telemetry on by default" "telemetry_enabled = true|baud = 115200" "$(zf get telemetry_enabled baud | tr '\n' '|' | sed 's/|$//')"
check "zero3w: defaults 720p60" "video_mode = 720p60|gop = auto|camera = imx462" "$(zf get video_mode gop camera | tr '\n' '|' | sed 's/|$//')"
zf set video_mode 1080p30 > /dev/null
check "zero3w: 1080p30 sets size and fps" "sensor = auto|size = 1920x1080|fps = 30|video_mode = 1080p30" \
	"$(zf get sensor size fps video_mode | tr '\n' '|' | sed 's/|$//')"
zf set video_mode 720p60 > /dev/null
check "zero3w: 60 fps without binning" "size = 1280x720|fps = 60" "$(zf get size fps | tr '\n' '|' | sed 's/|$//')"
zf set video_mode 648p60 > /dev/null && bad "zero3w: 648p60 accepted" || ok "zero3w: SC3336 modes refused"
zf set size 1152x648 > /dev/null && bad "zero3w: 1152x648 accepted" || ok "zero3w: SC3336 sizes refused"
zf set fps 61 > /dev/null && bad "zero3w: fps 61 accepted" || ok "zero3w: fps above 60 refused"
zf get mem_pool > /dev/null && bad "zero3w: mem_pool visible" || ok "zero3w: hidden keys are unknown"
zf set mem_pool 1 > /dev/null && bad "zero3w: mem_pool settable" || ok "zero3w: hidden keys cannot be set"
# blackbox: bblog on UART4-M1 (header pin 16), started by fpv-air with rkcam
check "zero3w: blackbox settable" "blackbox = 1" "$(zf set blackbox 1 > /dev/null; zf get blackbox)"
case "$(zf blackbox status)" in *"/dev/ttyS4 @ 1500000"*) ok "zero3w: blackbox on ttyS4 (BB_DEV)" ;; *) bad "zero3w: blackbox status: $(zf blackbox status)" ;; esac
zf set blackbox 0 > /dev/null
# hotspot: the board's own WiFi (fpv-air wifi-run, /tmp/hotspot.status)
check "zero3w: hotspot_mode default auto" "hotspot_mode = auto" "$(zf get hotspot_mode)"
zf set hotspot_mode on > /dev/null
check "zero3w: hotspot_mode under hotspot: in wfb.yaml" "hotspot:|  hotspot_mode: on" "$(grep -A1 '^hotspot:' "$T/root/etc/wfb.yaml" | tr '\n' '|' | sed 's/|$//')"
zf set hotspot_mode always > /dev/null && bad "zero3w: hotspot_mode always accepted" || ok "zero3w: hotspot_mode always refused"
zf set hotspot_mode auto > /dev/null
zf hotspot status > /dev/null && ok "zero3w: hotspot status without rkfpv-wifi" || bad "zero3w: hotspot status fails without its status file"
echo "state=on why=- armed=0 clients=2 address=10.0.0.1" > "$T/root/tmp/hotspot.status"
check "zero3w: hotspot status (json)" "on auto 2 10.0.0.1 none" "$(zf hotspot status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["state"], d["hotspot_mode"], d["clients"], d["address"], d["switch"])')"
echo "state=off why=armed armed=1 clients=0 address=" > "$T/root/tmp/hotspot.status"
case "$(zf hotspot status)" in *"off (armed)"*) ok "zero3w: hotspot status says why it is off" ;; *) bad "zero3w: hotspot status: $(zf hotspot status)" ;; esac
rm -f "$T/root/tmp/hotspot.status"
zf get dvr_size > /dev/null && bad "zero3w: dvr_size visible" || ok "zero3w: no second encoder: dvr_size hidden"
check "zero3w: dvr settable, min_free for the system disk" "dvr = 1|dvr_min_free = 2000" \
	"$(zf set dvr 1 > /dev/null; zf get dvr dvr_min_free | tr '\n' '|' | sed 's/|$//')"
check "zero3w: dvr without /mnt/dvr: no-card" "no-card" "$(zf dvr status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["state"])')"
mkdir -p "$T/root/mnt/dvr"
check "zero3w: dvr directory: stopped" "stopped" "$(zf dvr status --json | python3 -c 'import json,sys; print(json.load(sys.stdin)["state"])')"
r=$(FPV_ROOT=$T/root FPV_INIT=$T/init $SH "$FPV" dvr format --yes 2>&1) && bad "zero3w: dvr format ran" ||
	case "$r" in *"system disk"*) ok "zero3w: dvr format refused (a directory)" ;; *) bad "zero3w: dvr format: $r" ;; esac
r=$(FPV_ROOT=$T/root FPV_INIT=$T/init $SH "$FPV" preview on 2>&1) && bad "zero3w: preview on without video" ||
	case "$r" in *"not running"*) ok "zero3w: preview on needs the video" ;; *) bad "zero3w: preview on: $r" ;; esac
check "zero3w: preview on starts nothing" "" "$(cat "$T/init.log")"
check "zero3w: iq_dir default = Radxa OS stock" "iq_dir = /etc/iqfiles" "$(zf get iq_dir)"
mkdir -p "$T/root/etc/iqfiles"
for f in imx462_WS-IMX462-A_default.json imx290_x.json ov9281_RPI-OV9281_default.json ov5647_OKDO-5MP_default.json gc2053_default_JX8006.json; do echo '{}' > "$T/root/etc/iqfiles/$f"; done
zf iq copy-stock > /dev/null
check "zero3w: iq copy-stock copies only this board's cameras" "imx290_x.json imx462_WS-IMX462-A_default.json ov9281_RPI-OV9281_default.json" "$(ls "$T/root/userdata/iq" | grep json | tr '\n' ' ' | sed 's/ $//')"
zf set iq_dir /userdata/iq > /dev/null && ok "zero3w: iq_dir custom settable" || bad "zero3w: iq_dir /userdata/iq refused"
zf set iq_dir /oem/usr/share/iqfiles > /dev/null && bad "zero3w: Luckfox IQ path accepted" || ok "zero3w: Luckfox IQ path refused"
for c in "pool status"; do
	zf $c > /dev/null && bad "zero3w: '$c' runs" || ok "zero3w: '$c' refused"
done
zf set video_mode 1080p30 > /dev/null
zf set camera ov9281 > /dev/null && bad "zero3w: ov9281 with 1080p accepted" || ok "zero3w: ov9281 refused while size is 1080p"
check "zero3w: refused camera not saved" "camera = imx462" "$(zf get camera)"
zf set video_mode 720p60 camera ov9281 > /dev/null && ok "zero3w: ov9281 with 720p60 in one set" || bad "zero3w: video_mode 720p60 camera ov9281 refused"
check "zero3w: ov9281 720p60" "camera = ov9281|video_mode = 720p60" "$(zf get camera video_mode | tr '\n' '|' | sed 's/|$//')"
zf set video_mode 1080p60 > /dev/null && bad "zero3w: 1080p60 accepted with ov9281" || ok "zero3w: 1080p refused with ov9281"
zf set size 1920x1080 > /dev/null && bad "zero3w: size 1920x1080 accepted with ov9281" || ok "zero3w: size above 1280x720 refused with ov9281"
zf set video_mode 720p30 > /dev/null && ok "zero3w: 720p30 with ov9281" || bad "zero3w: 720p30 refused with ov9281"
zf set video_mode 720p120 > /dev/null && ok "zero3w: 720p120 with ov9281" || bad "zero3w: 720p120 refused with ov9281"
check "zero3w: 720p120 sets size and fps" "size = 1280x720|fps = 120|video_mode = 720p120" "$(zf get size fps video_mode | tr '\n' '|' | sed 's/|$//')"
zf set camera imx462 > /dev/null && bad "zero3w: imx462 accepted at 120 fps" || ok "zero3w: imx462 refused while fps is 120"
check "zero3w: refused camera at 120 fps not saved" "camera = ov9281" "$(zf get camera)"
msg=$(FPV_ROOT=$T/root FPV_INIT=$T/init $SH "$FPV" set camera imx462 2>&1)
case "$msg" in *"up to 60 fps"*) ok "zero3w: says the camera's fps limit" ;; *) bad "zero3w: fps refusal: $msg" ;; esac
zf set fps 121 > /dev/null && bad "zero3w: fps 121 accepted" || ok "zero3w: fps above 120 refused"
zf set video_mode 720p60 > /dev/null
zf set camera imx462 video_mode 720p60 > /dev/null
zf set video_mode 1080p30 > /dev/null && ok "zero3w: imx462 1080p again" || bad "zero3w: imx462 1080p refused"
zf set video_mode 720p60 > /dev/null
: > "$T/init.log"
r=$(zf set camera imx290)
check "zero3w: camera -> camera-sync" "camera-sync" "$(cat "$T/init.log")"
case "$r" in *"reboot to use"*) ok "zero3w: camera asks for a reboot" ;; *) bad "zero3w: camera note: $r" ;; esac
zf set camera ov5647 > /dev/null && bad "zero3w: unknown camera accepted" || ok "zero3w: unknown camera refused"
mkdir -p "$T/root/proc"
printf '88XXau_wfb 2318336 0 - Live 0x0000000000000000\n' > "$T/root/proc/modules"
check "zero3w: 88XXau_wfb module = 8812AU" "88XXau txpower_8812au" \
	"$(zf status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["driver"], d["txpower_key"])')"
echo 'stats: 60.0 fps, 3497 kbps, max frame 41230 B, 420 pkt/s, send errors 0 | latency avg 21.3 max 27.9 ms' > "$T/root/userdata/log/rkfpv.log"
check "zero3w: status reads rkcam stats" "60.0 3497" \
	"$(zf status --json | python3 -c 'import json,sys; d=json.load(sys.stdin); print(d["fps"], d["kbps"])')"
check "zero3w: status names rkcam" 1 "$(zf status | grep -c '^rkcam:')"
check "zero3w: status has a dvr line" 1 "$(zf status | grep -c '^dvr:')"
# a capability added to the profile brings its settings and command with it
sed 's/^CAPS=.*/CAPS="osd dvr"/' "$HERE/boards/zero3w.conf" > "$T/caps.conf"
zc() { FPV_BOARD_CONF=$T/caps.conf FPV_ROOT=$T/root FPV_INIT=$T/init $SH "$FPV" "$@" 2>/dev/null; }
check "capability osd: its rows appear" "osd osd_ext_port osd_ext_ttl_ms osd_layout" \
	"$(zc schema --json | python3 -c 'import json,sys; print(" ".join(p["key"] for p in json.load(sys.stdin)["params"] if p["key"].startswith("osd")))')"
zc set osd 0 > /dev/null && ok "capability osd: settable" || bad "capability osd: set refused"
zc get isp_wb > /dev/null && bad "capability isp absent: isp_wb visible" || ok "other capabilities stay hidden"
zc dvr status > /dev/null && ok "capability dvr: command runs" || bad "capability dvr: command refused"
zc blackbox status > /dev/null && bad "capability blackbox absent: command runs" || ok "command without its capability refused"
check "no profile = Luckfox: 87 keys" 87 "$(FPV_BOARD_CONF=/dev/null FPV_ROOT=$T/root $SH "$FPV" schema --json 2>/dev/null | python3 -c 'import json,sys; print(len(json.load(sys.stdin)["params"]))')"

# fpv-air video-run: the encoder at its full clock (then no camera here: exit 3)
AR=$T/airroot; VD=$AR/sys/class/devfreq/fdf40000.rkvenc
mkdir -p "$VD" "$AR/bin"; echo venc_ondemand > "$VD/governor"; echo 400000000 > "$VD/max_freq"
printf '#!/bin/sh\nexit 0\n' > "$AR/bin/systemctl"; cp "$AR/bin/systemctl" "$AR/bin/media-ctl"; chmod +x "$AR/bin/"*
PATH=$AR/bin:$PATH FPV_ROOT=$AR FPV_CMD=/bin/true $SH "$HERE/zero3w/fpv-air" video-run > /dev/null 2>&1
check "zero3w: encoder clock fixed at video start" "performance 1" "$(cat "$VD/governor") $(grep -c 'encoder clock fixed at 400 MHz' "$AR/userdata/log/fpv.log")"
rm -rf "$AR/sys"
PATH=$AR/bin:$PATH FPV_ROOT=$AR FPV_CMD=/bin/true $SH "$HERE/zero3w/fpv-air" video-run > /dev/null 2>&1
check "zero3w: no clock control: the video start goes on" 1 "$(grep -c 'no encoder clock control' "$AR/userdata/log/fpv.log")"
# fpv-air camera-sync: overlay files and extlinux.conf
A=$HERE/zero3w/fpv-air
mkdir -p "$T/root/boot/dtbo" "$T/root/boot/extlinux"
touch "$T/root/boot/dtbo/radxa-zero3-imx462.dtbo" "$T/root/boot/dtbo/radxa-zero3-imx290.dtbo.disabled"
printf 'label l0\n\tfdtoverlays /boot/dtbo/radxa-zero3-imx462.dtbo /boot/dtbo/x.dtbo\nlabel l1\n\tfdtoverlays /boot/dtbo/radxa-zero3-imx462.dtbo\n' > "$T/root/boot/extlinux/extlinux.conf"
cp "$T/root/boot/extlinux/extlinux.conf" "$T/ext.orig"
printf '#!/bin/sh\nFPV_ROOT=%s/root exec %s %s "$@"\n' "$T" "$SH" "$FPV" > "$T/fpvz"; chmod +x "$T/fpvz"
air() { FPV_ROOT=$T/root FPV_CMD="$T/fpvz" $SH "$A" "$@" 2> /dev/null; }
air camera-sync && ok "camera-sync imx290 runs" || bad "camera-sync imx290 failed"
check "camera-sync: overlays swapped" "radxa-zero3-imx290.dtbo radxa-zero3-imx462.dtbo.disabled" "$(ls "$T/root/boot/dtbo" | tr '\n' ' ' | sed 's/ $//')"
check "camera-sync: every boot entry" 2 "$(grep -c 'radxa-zero3-imx290.dtbo' "$T/root/boot/extlinux/extlinux.conf")"
check "camera-sync: other overlays kept" 1 "$(grep -c 'x.dtbo' "$T/root/boot/extlinux/extlinux.conf")"
check "camera-sync: backup" "$(cat "$T/ext.orig")" "$(cat "$T/root/boot/extlinux/extlinux.conf.fpv-bak")"
zf set camera imx462 > /dev/null
air camera-sync
check "camera-sync back to imx462" "$(cat "$T/ext.orig")" "$(cat "$T/root/boot/extlinux/extlinux.conf")"
touch "$T/root/boot/dtbo/radxa-zero3-ov9281.dtbo.disabled"
zf set camera ov9281 > /dev/null
air camera-sync && ok "camera-sync ov9281 runs" || bad "camera-sync ov9281 failed"
check "camera-sync: ov9281 overlay on, others off" "radxa-zero3-imx290.dtbo.disabled radxa-zero3-imx462.dtbo.disabled radxa-zero3-ov9281.dtbo" "$(ls "$T/root/boot/dtbo" | tr '\n' ' ' | sed 's/ $//')"
check "camera-sync: ov9281 in every boot entry" 2 "$(grep -c 'radxa-zero3-ov9281.dtbo' "$T/root/boot/extlinux/extlinux.conf")"
zf set camera imx462 > /dev/null
air camera-sync
check "camera-sync from ov9281 back to imx462" "$(cat "$T/ext.orig")" "$(cat "$T/root/boot/extlinux/extlinux.conf")"
printf 'label l0\n\tfdtoverlays /boot/dtbo/other.dtbo\n' > "$T/root/boot/extlinux/extlinux.conf"
air camera-sync && bad "camera-sync on a foreign extlinux.conf" || ok "camera-sync leaves a foreign extlinux.conf alone"
check "foreign extlinux.conf unchanged" "	fdtoverlays /boot/dtbo/other.dtbo" "$(sed -n 2p "$T/root/boot/extlinux/extlinux.conf")"

echo "$((n - fail))/$n passed"
[ $fail -eq 0 ]
