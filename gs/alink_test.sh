#!/bin/sh
# Adaptive link bench test, ground side: stands in for PixelPilot / OpenIPC
# alink_gs. Sends link scores the way they do (alink_gs message format, in a
# wfb_tun batch to 10.5.0.10:9999) on the tunnel's radio port 160.
#
#   sudo gs/alink_test.sh                 # 1900 x10s, 1400 x10s, 1100 x10s, silence 5s, 1900 x10s
#   sudo gs/alink_test.sh 1500 1500 1200  # one score per second, as given
#
# Run gs_start.sh first. On the air unit: link_control = alink, then watch
#   fpv log rkfpv | grep alink
HERE=$(cd "$(dirname "$0")" && pwd)
KEY=${KEY:-$HERE/../../openipc/keys/gs.key}
TX=$HERE/build/wfb/wfb_tx
PORT=5801

IF=$(grep -o 'wl[a-z0-9]*' /proc/net/dev | while read -r i; do
	[ "$(cat /sys/class/net/"$i"/type)" = 803 ] && echo "$i"; done | head -1)
[ -n "$IF" ] || { echo "no monitor interface: run gs_start.sh first"; exit 1; }

# the real reports (gs/alink_gs.sh) use the same uplink: stop them
"$HERE/alink_gs.sh" stop > /dev/null

# uplink like PixelPilot's: MCS 0, FEC 1/5
"$TX" -K "$KEY" -i 7669206 -p 160 -u $PORT -k 1 -n 5 -M 0 -B 20 "$IF" > /tmp/alink_test_tx.log 2>&1 &
TXPID=$!
trap 'kill $TXPID 2>/dev/null' EXIT INT TERM
sleep 1

[ $# -gt 0 ] && plan="$*" || plan="$(for s in 1900 1400 1100; do yes $s | head -10; done; yes 0 | head -5; yes 1900 | head -10)"
echo "interface $IF, scores: $(echo $plan | tr '\n' ' ')"
python3 -I - $PORT $plan <<'EOF'
import socket, struct, sys, time
port, scores = int(sys.argv[1]), [int(x) for x in sys.argv[2:]]
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)

def csum(b):
    t = sum(struct.unpack('!%dH' % (len(b) // 2), b))
    t = (t >> 16) + (t & 0xffff)
    return ~(t + (t >> 16)) & 0xffff

def batch(score):
    # the SNR that means this score on the air (alink_signal = snr)
    snr = max(1, round((score - 1000) / 30))
    # alink_gs: f"{ts}:{score}:{score}:{fec_rec}:{lost}:{rssi}:{snr}:{ants}:{penalty}:{fec_change}"
    text = f"{int(time.time())}:{score}:{score}:0:0:-60:{snr}:1:0:0".encode()
    pl = struct.pack('!I', len(text)) + text
    udp = struct.pack('!HHHH', 40000, 9999, 8 + len(pl), 0) + pl
    hdr = struct.pack('!BBHHHBBH4s4s', 0x45, 0, 20 + len(udp), 0, 0, 64, 17, 0,
                      bytes([10, 5, 0, 1]), bytes([10, 5, 0, 10]))
    hdr = hdr[:10] + struct.pack('!H', csum(hdr)) + hdr[12:]
    ip = hdr + udp
    return struct.pack('!H', len(ip)) + ip       # wfb_tun framing

for sc in scores:
    print(time.strftime('%T'), 'silence' if sc == 0 else sc, flush=True)
    for _ in range(10):                          # 10 Hz, like the real senders
        if sc:
            s.sendto(batch(sc), ('127.0.0.1', port))
        time.sleep(0.1)
EOF
