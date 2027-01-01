#!/bin/sh
# wfb-ng video TX for rkfpv: Luckfox firmware (busybox) and Debian (Radxa
# ZERO 3W: modprobe, NetworkManager, no ifconfig / usleep).
# Trimmed from OpenIPC's /usr/bin/wifibroadcast: no majestic, no cli.
# Derived from OpenIPC (MIT, Copyright (c) 2021 OpenIPC); see THIRD_PARTY_NOTICES.md.
# wfb_tx reads RTP from UDP $video_port (rkfpv sends there) instead of the
# rtp_local unix socket majestic uses.

wfb_key=/etc/drone.key
wfb_cfg=/etc/wfb.yaml
wfb_defaults=/etc/fpv/defaults/wfb.yaml
# the radio: the WiFi card on USB (usb_wlan below). Luckfox: wlan0, the
# only WiFi there is. ZERO 3W: wlan0 is the board's own WiFi (SDIO, used for
# the home network / hotspot) and udev names the card wlx<MAC>.
wfb_dev=wlan0
# the name wfb.sh started the link on (fpv-air's link supervisor, fpv status)
dev_file=/var/run/wfb_dev
ko_dir=/oem/usr/ko
# S99fpv's link supervisor reads these: the video wfb_tx's pid and the
# ifindex of the wlan0 it was started on (a card that dropped off USB and
# came back is a new wlan0, in managed mode, with a new ifindex)
video_pidfile=/var/run/wfb_video.pid
ifindex_file=/var/run/wfb_ifindex
# start/stop hold this lock (a directory: mkdir is atomic, and no fd is
# inherited by the wfb_tx/rx they leave running); the supervisor does not
# check the link while it exists
lock_dir=/var/run/wfb.lock

log() { echo "$1" | logger -s -t wfb; }

# nap <microseconds>: busybox usleep, else sleep with a fraction (Debian)
if command -v usleep > /dev/null 2>&1; then
	nap() { usleep "$1"; }
else
	nap() { sleep "$(($1 / 1000000)).$(printf %06d $(($1 % 1000000)))"; }
fi

# the driver's module: Luckfox images ship <driver>.ko in $ko_dir; Debian
# has it under /lib/modules, the 8812AU one as 88XXau_wfb (svpcom's build)
mod_name() {
	for m in "$1" "${1}_wfb"; do
		grep -q "^$m " /proc/modules && { echo "$m"; return 0; }
	done
	[ -f "$ko_dir/$1.ko" ] && { echo "$1"; return 0; }
	for m in "$1" "${1}_wfb"; do
		modprobe -n "$m" 2> /dev/null && { echo "$m"; return 0; }
	done
	return 1
}
mod_loaded() { grep -Eq "^$1(_wfb)? " /proc/modules; }

# the wireless interface whose device is on USB (never the board's own
# SDIO WiFi); 1 = none (yet)
usb_wlan() {
	for d in /sys/class/net/*; do
		[ -e "$d/phy80211" ] || [ -d "$d/wireless" ] || continue
		case "$(readlink -f "$d/device" 2>/dev/null)" in
			*/usb[0-9]*) echo "${d##*/}"; return 0 ;;
		esac
	done
	return 1
}
# wfb_dev = the card's interface, if it is there. Debian's udev renames it
# (wlan1 -> wlx<MAC>) just after it appears: wait for that first.
pick_dev() {
	command -v udevadm > /dev/null 2>&1 && udevadm settle -t 3 2> /dev/null
	d=$(usb_wlan) || return 1
	wfb_dev=$d
}

link_up() {
	if command -v ifconfig > /dev/null 2>&1; then ifconfig "$wfb_dev" up
	else ip link set "$wfb_dev" up; fi
}
link_down() {
	if command -v ifconfig > /dev/null 2>&1; then ifconfig "$wfb_dev" down
	else ip link set "$wfb_dev" down; fi
}

# lock: wait up to 30 s; a lock left by a process that is gone is taken over
lock() {
	i=0
	while ! mkdir "$lock_dir" 2>/dev/null; do
		p=$(cat "$lock_dir/pid" 2>/dev/null)
		if [ -n "$p" ] && ! kill -0 "$p" 2>/dev/null; then
			rm -rf "$lock_dir"
			continue
		fi
		[ $i -ge 300 ] && { log "lock: $lock_dir held by ${p:-?} for 30 s, going ahead"; break; }
		nap 100000
		i=$((i + 1))
	done
	mkdir -p "$lock_dir"
	echo $$ > "$lock_dir/pid"
}
unlock() { rm -rf "$lock_dir"; }

# wfb_yaml <file>: every "key: value" line -> exported shell variable.
# Plain text only, nothing is evaluated: comments (whole line or after the
# value) and surrounding quotes are dropped, section lines ("wireless:")
# have no value. A key that is not a lowercase shell name is skipped and
# logged (a bad hand edit must not stop the link).
wfb_yaml() {
	[ -e "$1" ] || return 0
	while IFS='=' read -r key value; do
		[ -n "$key" ] || continue
		case "$key" in
			[!a-z_]*|*[!a-z0-9_]*) log "$1: ignored key '$key'"; continue ;;
		esac
		export "$key=$value"
	done <<EOF
$(awk '
	function trim(s) { sub(/^[ \t]+/, "", s); sub(/[ \t\r]+$/, "", s); return s }
	/^[ \t]*#/ { next }
	{
		i = index($0, ":")
		if (!i) next
		k = trim(substr($0, 1, i - 1))
		v = substr($0, i + 1)
		sub(/^[ \t]*#.*$/, "", v); sub(/[ \t]+#.*$/, "", v)
		v = trim(v)
		if (v ~ /^".*"$/ || v ~ /^\047.*\047$/) v = substr(v, 2, length(v) - 2)
		if (v != "") print k "=" v
	}' "$1")
EOF
}

# shipped defaults first, then the user's file: a key missing from
# /etc/wfb.yaml (hand edit, cut-short write) gets its default, like
# `fpv get` shows it, instead of an empty wfb_tx argument
wfb_config() {
	wfb_yaml "$wfb_defaults"
	wfb_yaml "$wfb_cfg"
}

# USB IDs -> driver. 88XXau as OpenIPC; the 88x2cu / 8812eu lists are the
# Realtek default IDs from those drivers' usb_intf.c tables.
detect_driver() {
	for card in $(lsusb | awk '{print $6}' | sort -u); do
		case "$card" in
			0bda:8812|0bda:881a|0b05:17d2|2357:0101|2604:0012)
				driver=88XXau ;;		# RTL8812AU / 8811AU
			0bda:c812|0bda:c82c|0bda:c82e|0bda:d820|0bda:d82b)
				driver=88x2cu ;;		# RTL8812CU / 8822CU
			0bda:a81a|0bda:a82a|0bda:e822)
				driver=8812eu ;;		# RTL8812EU / 8822EU
		esac
	done
}

load_modules() {
	# the adapter needs a moment to enumerate after the switch to host mode
	# (polled every 0.2 s, up to 10 s)
	i=0
	while [ $i -lt 50 ]; do
		detect_driver
		[ -n "$driver" ] && break
		nap 200000
		i=$((i + 1))
	done
	if [ -z "$driver" ]; then
		log "no supported WiFi adapter (8812AU/8812CU/8822CU/8812EU) detected (is USB in host mode?)"
		return 1
	fi
	log "adapter driver: $driver"
	pick_dev && return 0
	# driver already loaded (the card dropped off USB and came back): it
	# binds the card again by itself, only wait for wlan0
	if mod_loaded "$driver"; then
		wait_dev && return 0
		log "$wfb_dev did not appear"
		return 1
	fi
	# module options as OpenIPC passes them: power-by-rate and the regulatory
	# power limit tables off for the newer drivers, 88XXau left at defaults
	# (88XXau has no MaxTxBufLen parameter)
	opts=""
	[ "$driver" != 88XXau ] && opts="rtw_tx_pwr_by_rate=0 rtw_tx_pwr_lmt_enable=0 MaxTxBufLen=32"
	if [ -f "$ko_dir/$driver.ko" ]; then
		insmod "$ko_dir/$driver.ko" $opts || return 1
	else
		m=$(mod_name "$driver") || { log "no module for $driver"; return 1; }
		modprobe "$m" $opts || return 1
	fi
	wait_dev && return 0
	log "$wfb_dev did not appear"
	return 1
}

# the card's interface within 5 s
wait_dev() {
	i=0
	while [ $i -lt 25 ]; do
		pick_dev && return 0
		nap 200000
		i=$((i + 1))
	done
	return 1
}

# TX power. Each adapter has its own key (txpower_8812au / _8812cu /
# _8812eu), OpenIPC scale 1-63 (~0.5 dB per step); the old shared `txpower`
# key is still read as a fallback. Unset -> a default per card, measured on the
# bench: 8812CU tops out at level 40 (20 dBm); the 8812AU distorts above 50
# (MCS 4 lost 0 % at 45, 48 % at 55), so 40 / 45 (OpenIPC: 20 for both). 8812EU stays
# at 40 (20 dBm): 54 (27 dBm) only with a heatsink, airflow and a BEC.
#   88XXau (OpenIPC fork): negative mBm = raw power index -> level x -100
#   88x2cu / 8812eu:       target power in mBm           -> level x 50 (level/2 dBm)
set_txpower() {
	case "$driver" in
		88XXau) key=txpower_8812au; def=45 ;;
		88x2cu) key=txpower_8812cu; def=40 ;;
		8812eu) key=txpower_8812eu; def=40 ;;
		*) log "txpower: unknown driver '$driver'"; return 1 ;;
	esac
	eval "level=\${$key:-\$txpower}"
	[ -n "$level" ] || level=$def
	case "$level" in *[!0-9]*|????*) log "txpower: '$level' is not a level, using $def"; level=$def ;; esac
	[ "$driver" = 88XXau ] && mbm=$((level * -100)) || mbm=$((level * 50))
	log "txpower: $key=$level -> iw $mbm"
	iw dev "$wfb_dev" set txpower fixed "$mbm"
}

# A channel the driver refuses leaves the card on its previous channel (the
# hotspot's, or the driver's default): never transmit there.
load_interface() {
	# NetworkManager (Debian) would take the card back into managed mode
	command -v nmcli > /dev/null 2>&1 && nmcli dev set "$wfb_dev" managed no 2> /dev/null
	link_up || { log "$wfb_dev: cannot bring it up"; return 1; }
	if ! iw "$wfb_dev" set monitor none; then
		# some drivers change the type only while the interface is down
		link_down; iw "$wfb_dev" set monitor none || log "$wfb_dev: monitor mode flags not set"
		link_up || { log "$wfb_dev: cannot bring it up"; return 1; }
	fi
	[ "$width" = "40" ] && ht=HT40+ || ht=HT20
	if ! iw "$wfb_dev" set channel "$channel" "$ht"; then
		log "ERROR: $wfb_dev refused channel '$channel' $ht: link not started (check channel / width in /etc/wfb.yaml)"
		return 1
	fi
	# after the channel, as OpenIPC does (the first channel of a boot is
	# set in the driver's own domain, every later one in 00)
	iw reg set 00
	set_txpower
}

# MAVLink over wfb-ng, same radio ports as OpenIPC so ground stations need
# no change: downlink radio port 16 (FC -> GS), uplink radio port 144.
#   UART3 -> mavbridge -> udp:14551 -> wfb_tx -p 16
#   wfb_rx -p 144 -> udp:14550 -> mavbridge -> UART3
# -j: MAVLink for programs on the board (mav_local_port, 0 = off)
# -q: ask the FC for the OSD messages it does not send unasked
#     (mav_request_hz, default 2 also for a wfb.yaml from before the key)
mav_local() {
	case "${mav_local_port:-0}" in
	''|0|*[!0-9]*) ;;
	*) echo "-j $mav_local_port" ;;
	esac
	hz=${mav_request_hz-2}
	case "$hz" in
	''|0|*[!0-9]*) ;;
	*) echo "-q $hz" ;;
	esac
}

start_telemetry() {
	[ "$telemetry_enabled" = "true" ] || return 0
	: "${serial:=ttyS3}" "${baud:=115200}" "${tun_index:=1}"
	log "telemetry: /dev/$serial @ $baud$(mav_local | sed -e 's/^-j /, local MAVLink port /' -e 's/^-q \(.*\)/, OSD requests \1 Hz/' | tr '\n' ' ' | sed 's/ $//')"
	# -R: libpcap's default 2 MB capture ring is resident memory; the uplink
	# carries a few hundred bytes/s, 128 KB is plenty (VmRSS 4.4 -> 2.8 MB)
	# uplink stats once a second -> /tmp/wfb_uplink.status (rkfpv OSD):
	#   RX_ANT  <freq:mcs:bw> <ant> <count:rssi_min:rssi_avg:rssi_max:snr_min:snr_avg:snr_max>
	#   PKT     all:bytes:dec_err:session:data:uniq:fec_rec:lost:bad:out:out_bytes
	wfb_rx -K "$wfb_key" -i "$link_id" -p 144 -R 131072 -u 14550 -l 1000 "$wfb_dev" 2>/dev/null | awk '
		$2 == "RX_ANT" { split($5, a, ":"); if (!n || a[3] > best) best = a[3]; n++ }
		$2 == "PKT" {
			split($3, p, ":")
			f = "/tmp/wfb_uplink.status"
			printf "rssi=%s uniq=%d lost=%d\n", (n ? best : "none"), p[6], p[8] > f
			close(f)
			n = 0
		}' &
	wfb_tx -K "$wfb_key" -M "$tun_index" -B "$width" -k 1 -n 2 \
		-S "$stbc" -L "$ldpc" -i "$link_id" -p 16 -u 14551 "$wfb_dev" > /dev/null 2>&1 &
	# -c: a copy of the FC stream for rkfpv's OSD (UDP 14560)
	start_mavbridge
}

# detached (start-stop-daemon -b, like rkfpv): started from `adb shell fpv
# preview on`, a plain `&` child dies when that adb shell exits, and the
# OSD loses the FC a moment later
start_mavbridge() {
	start-stop-daemon -S -q -b -x /usr/bin/mavbridge -- -d /dev/"$serial" -b "$baud" \
		-o 127.0.0.1:14551 -i 14550 -a 15 -m 1000 -t 30 -c 127.0.0.1:14560 $(mav_local)
}

# fpv commands from the ground station (gs/fpv_air.py) without a tunnel:
#   wfb_rx -p 145 -> udp 127.0.0.1:7003 -> fpvd -r 7003:127.0.0.1:7004
#   fpvd reply -> udp 7004 -> wfb_tx -p 17
# Same MCS / small FEC as the telemetry link; fpvd resends nothing itself,
# the ground client repeats a request id until every chunk has arrived.
start_remote() {
	[ "${remote_enabled:-false}" = "true" ] || return 0
	: "${tun_index:=1}"
	log "remote: fpv commands on radio ports 145 (up) / 17 (down)"
	wfb_rx -K "$wfb_key" -i "$link_id" -p 145 -R 131072 -c 127.0.0.1 -u 7003 \
		"$wfb_dev" > /dev/null 2>&1 &
	wfb_tx -K "$wfb_key" -M "$tun_index" -B "$width" -k 1 -n 2 \
		-S "$stbc" -L "$ldpc" -i "$link_id" -p 17 -u 7004 "$wfb_dev" > /dev/null 2>&1 &
}

# preview on a PC (debug mode, no radio): only the FC copy for rkfpv's OSD
start_osd_telemetry() {
	[ "$telemetry_enabled" = "true" ] || return 0
	: "${serial:=ttyS3}" "${baud:=115200}"
	killall -q mavbridge
	n=0; while pidof mavbridge > /dev/null && [ $n -lt 20 ]; do nap 100000; n=$((n + 1)); done
	start_mavbridge
}

# Adaptive link: the ground station (PixelPilot, OpenIPC alink_gs) sends its
# link score to 10.5.0.10:9999 through the wfb tunnel, radio port 160 like
# OpenIPC. No wfb_tun here: rkfpv takes the tunnel batches on udp 5800 and
# picks out the UDP packets for port 9999 itself (alink.h).
start_alink() {
	[ "$link_control" = "alink" ] || return 0
	log "adaptive link: tunnel radio port 160 -> udp 5800 (rkfpv)"
	wfb_rx -K "$wfb_key" -i "$link_id" -p 160 -R 131072 -u 5800 "$wfb_dev" > /dev/null 2>&1 &
}

start() {
	wfb_config
	: "${video_port:=5600}"
	load_modules || return 1
	load_interface || return 1
	stop
	# rkfpv / rkcam: file gone = adaptive link switched off (alink_run.h).
	# Before wfb_tx starts, or they still change its MCS
	if [ "$link_control" = "alink" ]; then : > /tmp/alink.on; else rm -f /tmp/alink.on; fi
	log "wfb_tx: ch $channel ${width}MHz mcs $mcs_index fec $fec_k/$fec_n udp $video_port"
	wfb_tx -K "$wfb_key" -M "$mcs_index" -B "$width" -k "$fec_k" -n "$fec_n" \
		-S "$stbc" -L "$ldpc" -i "$link_id" -u "$video_port" \
		-C 8000 -J 10 -E 5000 "$wfb_dev" > /dev/null 2>&1 &
	echo $! > "$video_pidfile"
	cat /sys/class/net/"$wfb_dev"/ifindex > "$ifindex_file" 2>/dev/null
	echo "$wfb_dev" > "$dev_file"
	start_telemetry
	start_remote
	start_alink
}

stop() {
	killall -q mavbridge wfb_tx wfb_rx
	rm -f /tmp/wfb_uplink.status "$video_pidfile" "$ifindex_file"
}

# detect [seconds]: is a supported adapter on the bus? (S99fpv's boot test)
detect() {
	n=$(( ${1:-3} * 5 )); i=0
	while [ $i -lt $n ]; do
		detect_driver
		[ -n "$driver" ] && { echo "$driver"; return 0; }
		nap 200000
		i=$((i + 1))
	done
	return 1
}

# driver of the adapter that is already up (for `txpower`)
loaded_driver() {
	for m in 88XXau 88x2cu 8812eu; do
		mod_loaded "$m" && { driver=$m; return 0; }
	done
	return 1
}

# the card's name for every command (txpower, stop, ...): a card that is
# already up keeps its name
d=$(usb_wlan) && wfb_dev=$d

case "$1" in
	start|stop)
		lock
		"$1"; rc=$?
		unlock
		exit $rc ;;
	detect) detect "$2" ;;
	adapter)
		# hotspot mode: only detect the card and load its driver
		load_modules ;;
	txpower)
		# re-apply TX power from wfb.yaml while the link runs (fpv set)
		wfb_config
		loaded_driver || { log "txpower: no adapter driver loaded"; exit 1; }
		set_txpower ;;
	osd-telemetry)
		wfb_config
		start_osd_telemetry ;;
	*) echo "Usage: $0 {start|stop|detect [seconds]|adapter|txpower|osd-telemetry}"; exit 1 ;;
esac
