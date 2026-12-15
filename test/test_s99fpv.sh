#!/bin/sh
# Tests for parts of files/S99fpv on a PC: the video watchdog
# (video_supervise), the rkfpv.log cap and the way back from a hotspot
# or a link that does not come up. The functions are cut out of S99fpv;
# everything that touches hardware is a stub that logs what it was asked.
#   test/test_s99fpv.sh [shell]     (default: dash and busybox sh)
set -u
HERE=$(cd "$(dirname "$0")/.." && pwd)
S99=$HERE/files/S99fpv

if [ $# -eq 0 ]; then
	rc=0
	for sh in dash "busybox sh"; do
		command -v ${sh%% *} > /dev/null || continue
		echo "== $sh"
		"$0" "$sh" || rc=1
	done
	exit $rc
fi
SH=$1

T=$(mktemp -d)
trap 'kill $(cat "$T/sup.pid" 2>/dev/null) 2>/dev/null; rm -rf "$T"' EXIT
fail=0; n=0
ok() { n=$((n + 1)); echo "ok   $1"; }
bad() { n=$((n + 1)); fail=$((fail + 1)); echo "FAIL $1"; }
check() { [ "$2" = "$3" ] && ok "$1" || bad "$1: expected '$2', got '$3'"; }

fn() { for f in "$@"; do sed -n "/^$f() {/,/^}/p" "$S99"; done; }

# ---- video watchdog --------------------------------------------------------
# fake rkfpv: counts its starts, prints a line, exits with $RK_RC after $RK_T s
cat > "$T/rkfpv" <<EOF
#!/bin/sh
echo start >> "$T/starts"
echo "rkfpv \$*"
[ "\$3" = -p ] && echo \$\$ > "\$4"
sleep \${RK_T:-0}
exit \${RK_RC:-3}
EOF
chmod +x "$T/rkfpv"
mkdir -p "$T/log"
fn alive cap_rkfpv_log video_supervise > "$T/sup.sh"
# sup <seconds to run> [rkfpv options]: the watchdog in the background
sup() {
	secs=$1; shift
	rm -f "$T/starts" "$T/log/fpv.log"
	$SH -c '
		log() { echo "$1" >> "$LOGDIR/fpv.log"; }
		LOGDIR=$1; PIDFILE=$2; RKFPV=$3; RKFPV_LOG_MAX=${RKFPV_LOG_MAX:-524288}; shift 3
		. "$LOGDIR/../sup.sh"
		video_supervise "$@"' x "$T/log" "$T/rk.pid" "$T/rkfpv" "$@" > /dev/null 2>&1 &
	echo $! > "$T/sup.pid"
	sleep "$secs"
}
starts() { wc -l < "$T/starts" 2>/dev/null | tr -d ' '; }

export RK_T=0.3 RK_RC=3; sup 2.5 -s dvr=0
s=$(starts)
[ "${s:-0}" -ge 2 ] && [ "${s:-0}" -le 3 ] && ok "rkfpv restarted after it exits ($s starts in 2.5 s)" || bad "restart: $s starts in 2.5 s"
grep -q 'rkfpv exited (code 3), restarting in 1 s (1)' "$T/log/fpv.log" && ok "restart logged with the exit code" || bad "restart log: $(cat "$T/log/fpv.log")"
grep -q "^rkfpv -c /etc/rkfpv.conf -p $T/rk.pid -s dvr=0\$" "$T/log/rkfpv.log" && ok "options passed to rkfpv" || bad "options: $(tail -1 "$T/log/rkfpv.log")"
[ "$(cat "$T/rk.pid")" -gt 0 ] 2>/dev/null && ok "pid file written" || bad "pid file"
# an intended stop: the loop is killed first, then rkfpv; nothing restarts
kill "$(cat "$T/sup.pid")"; kill "$(cat "$T/rk.pid")" 2>/dev/null
s=$(starts); sleep 1.5
check "no restart after the watchdog is stopped" "$s" "$(starts)"

# back-off: failing fast, 1 s growing to 5 s; more than 5 restarts within
# a minute -> wait 30 s (1+2+3+4+5 s of delays, plus up to 1 s poll each)
export RK_T=0 RK_RC=1; sup 22
check "back-off after 5 restarts within a minute" 6 "$(starts)"
check "delay grows 1 s to 5 s" "1 2 3 4 5" "$(sed -n 's/.*restarting in \([0-9]\) s.*/\1/p' "$T/log/fpv.log" | tr '\n' ' ' | sed 's/ $//')"
grep -q 'more than 5 restarts within a minute: next try in 30 s' "$T/log/fpv.log" && ok "back-off logged" || bad "back-off log: $(cat "$T/log/fpv.log")"
kill "$(cat "$T/sup.pid")"

# exit code 0: a deliberate stop, not restarted
export RK_T=0 RK_RC=0; sup 1.5
check "exit code 0 not restarted" 1 "$(starts)"
kill -0 "$(cat "$T/sup.pid")" 2>/dev/null && bad "watchdog still running after exit 0" || ok "watchdog ends after exit 0"

# rkfpv.log over the cap: emptied, start and end kept in rkfpv.log.1
{ echo FIRSTLINE; head -c 5000 /dev/zero | tr '\0' x; echo; echo LASTLINE; } > "$T/log/rkfpv.log"
export RKFPV_LOG_MAX=1000; sup 1; unset RKFPV_LOG_MAX
grep -q FIRSTLINE "$T/log/rkfpv.log.1" && grep -q LASTLINE "$T/log/rkfpv.log.1" && ok "log cap keeps start and end" || bad "log cap .1"
check "log cap empties rkfpv.log" "rkfpv -c /etc/rkfpv.conf -p $T/rk.pid" "$(cat "$T/log/rkfpv.log")"

# alive(): a zombie is gone
check "alive: zombie is gone" "gone" "$($SH -c "$(fn alive)"'
	sleep 0.1 & p=$!; sleep 0.5
	alive $p && echo alive || echo gone')"

# ---- hotspot / link failure paths -----------------------------------------
# stubs: every action is a line in $T/acts; wfb.sh's answers from $WFB_<cmd>
cat > "$T/stubs.sh" <<'EOF'
acts=$T/acts
log() { echo "log: $1" >> "$acts"; }
wfb() { echo "wfb.sh $1" >> "$acts"; eval "rc=\${WFB_$1:-0}"; return $rc; }
stop_video() { echo stop_video >> "$acts"; }
start_video() { echo start_video >> "$acts"; }
back_to_device() { echo back_to_device >> "$acts"; }
usb_net_start() { echo usb_net_start >> "$acts"; }
usb_net_stop() { echo usb_net_stop >> "$acts"; }
hotspot_stop_services() { :; }
hotspot_defaults() { :; }
hostapd_start() { echo hostapd_start >> "$acts"; return ${HOSTAPD_RC:-0}; }
fpv_val() { echo x; }
set_mode() { echo "$1" > "$MODE_STATUS"; echo "mode $1" >> "$acts"; }
EOF
fn debug_fallback link_up hotspot_restore hotspot_on hotspot_off | sed 's|/usr/bin/wfb.sh|wfb|g' > "$T/hs.sh"
mkdir -p "$T/bin"
for c in ip iw dnsmasq start-stop-daemon; do printf '#!/bin/sh\nexit 0\n' > "$T/bin/$c"; chmod +x "$T/bin/$c"; done
# run <mode before> <function>: the actions, one per line, joined by |
run() {
	rm -f "$T/acts"
	echo "$1" > "$T/mode"
	PATH=$T/bin:$PATH T=$T MODE_STATUS=$T/mode USB_ROLE=$T/role WLAN=wlan0 HS_ADDR=10.0.0.1 $SH -c '
		. "$T/stubs.sh"; . "$T/hs.sh"; '"$2" > /dev/null 2>&1
	grep -v '^log:' "$T/acts" | tr '\n' '|' | sed 's/|$//'
}
: > "$T/role"

check "hotspot: no card from FPV -> link and video back" \
	"mode switching|stop_video|wfb.sh stop|wfb.sh adapter|wfb.sh start|start_video|mode fpv" \
	"$(WFB_adapter=1 run fpv hotspot_on)"
check "hotspot: no card, link fails too -> debug mode with ADB" \
	"mode switching|stop_video|wfb.sh stop|wfb.sh adapter|wfb.sh start|stop_video|wfb.sh stop|mode debug|back_to_device|usb_net_start" \
	"$(WFB_adapter=1 WFB_start=1 run fpv hotspot_on)"
check "hotspot: channel refused -> link and video back" \
	"mode switching|stop_video|wfb.sh stop|wfb.sh adapter|hostapd_start|wfb.sh start|start_video|mode fpv" \
	"$(HOSTAPD_RC=1 run fpv hotspot_on)"
check "hotspot from fpv.off, no card -> back to the PC side" \
	"mode switching|stop_video|wfb.sh stop|usb_net_stop|wfb.sh adapter|mode off|back_to_device|usb_net_start" \
	"$(WFB_adapter=1 run off hotspot_on)"
check "hotspot ignored in debug mode" "" "$(run debug hotspot_on)"
check "hotspot on" "mode switching|stop_video|wfb.sh stop|wfb.sh adapter|hostapd_start|mode hotspot" "$(run fpv hotspot_on)"
check "hotspot off, link fails -> debug mode" \
	"mode switching|stop_video|wfb.sh start|stop_video|wfb.sh stop|mode debug|back_to_device|usb_net_start" \
	"$(WFB_start=1 run hotspot hotspot_off)"

# ---- blackbox: bblog runs without a card too (OSD telemetry only) ----------
mkdir -p "$T/bb"
printf '#!/bin/sh\nexit 0\n' > "$T/bb/bblog"
printf '#!/bin/sh\nexit ${CARD:-1}\n' > "$T/bb/mountpoint"
printf '#!/bin/sh\nexit 1\n' > "$T/bb/pidof"
printf '#!/bin/sh\necho "ssd $*" >> "$T/bbacts"\n' > "$T/bb/start-stop-daemon"
chmod +x "$T/bb/"*
fn start_blackbox | sed -e "s|/usr/bin/bblog|$T/bb/bblog|g" -e 's|\[ ! -c /dev/ttyS4 \]|[ -n "${NO_UART:-}" ]|' > "$T/bb.sh"
# bb VARS...: what start_blackbox did: the bblog command, or the log line
bb() {
	rm -f "$T/bbacts"
	env "$@" PATH=$T/bb:$PATH T=$T DVR_DIR=/mnt/dvr PIDFILE=/var/run/rkfpv.pid LOGDIR=/userdata/log $SH -c '
		fpv_val() { eval "echo \${V_$1:-}"; }
		log() { echo "log: $*" >> "$T/bbacts"; }
		. "$T/bb.sh"; start_blackbox' > /dev/null 2>&1
	sed -n 's/^ssd .*exec [^ ]*bblog \(.*\) >> .*/bblog \1/p; s/^log: //p' "$T/bbacts" 2>/dev/null | tr '\n' '|' | sed 's/|$//'
}
check "blackbox off: nothing" "" "$(bb V_blackbox=0)"
check "blackbox with a card: saved to it, OSD from the log" \
	"bblog -d /dev/ttyS4 -b 1500000 -o /mnt/dvr -P /var/run/rkfpv.pid -T 14560|blackbox: logging /dev/ttyS4 @ 1500000 to /mnt/dvr" \
	"$(bb V_blackbox=1 V_blackbox_baud=1500000 V_blackbox_osd=1 CARD=0)"
check "blackbox without a card: runs, saves nothing, OSD from the log" \
	"bblog -d /dev/ttyS4 -b 921600 -o - -P /var/run/rkfpv.pid -T 14560|blackbox: /dev/ttyS4 @ 921600, no recording card: logs not saved, OSD telemetry only" \
	"$(bb V_blackbox=1 V_blackbox_baud=921600 V_blackbox_osd=1 CARD=1)"
check "blackbox without a card and blackbox_osd = 0: not started" \
	"blackbox: no recording card and blackbox_osd = 0, not started" \
	"$(bb V_blackbox=1 V_blackbox_osd=0 CARD=1)"
check "blackbox without UART4: not started" \
	"blackbox: no /dev/ttyS4 (UART4 off in the device tree), not started" \
	"$(bb V_blackbox=1 V_blackbox_osd=1 CARD=1 NO_UART=1)"

echo "$((n - fail))/$n passed"
[ $fail -eq 0 ]
