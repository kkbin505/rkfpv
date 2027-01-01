# Ground side of the adaptive link: wfb_rx statistics -> alink reports.
# Run by gs/alink_gs.sh (python3 -I alink_gs.py --send PORT LOG | --dry LOG).
import os, random, socket, string, struct, sys, time

SNR_SCALE = 30          # same as the air unit's alink_snr_score()
STALE_S = 1.5           # no statistics this long: stop reporting


def parse(line, st):
    """Feeds one wfb_rx log line; returns a report dict at each PKT line."""
    f = line.rstrip('\n').split('\t')
    if len(f) < 3:
        return None
    try:
        ts = int(f[0])
    except ValueError:
        return None
    if f[1] == 'RX_ANT' and len(f) >= 5:
        # count:rssi_min:rssi_avg:rssi_max:snr_min:snr_avg:snr_max
        a = f[4].split(':')
        if len(a) >= 7 and int(a[0]) > 0:
            st['ants'][f[3]] = (int(a[2]), int(a[5]))
        return None
    if f[1] != 'PKT':
        return None
    # all:bytes:dec_err:session:data:uniq:fec_rec:lost:bad:out:out_bytes
    p = [int(x) for x in f[2].split(':')]
    dt = (ts - st['ts']) if st['ts'] is not None else 0
    st['ts'] = ts
    ants, st['ants'] = st['ants'], {}
    if not 100 <= dt <= 5000:          # first line, or a gap: no rate yet
        return None
    # counts over the last second, like PixelPilot: a loss shows in the
    # reports of a whole second, so a lost report does not hide it
    st['win'] = [w for w in st.get('win', []) if ts - w[0] < 1000] + [(ts, p[6], p[7])]
    snr = max((s for _, s in ants.values()), default=0)
    rssi = max((r for r, _ in ants.values()), default=-101)
    return {
        'snr': snr, 'rssi': rssi, 'ants': len(ants),
        'fec_rec': sum(w[1] for w in st['win']), 'lost': sum(w[2] for w in st['win']),
        'new_lost': p[7],
        'interval_ms': dt,
    }


def message(r, idr):
    score = min(2000, max(1000, 1000 + SNR_SCALE * r['snr'])) if r['snr'] > 0 else 1000
    # ts:score:score:fec_rec:lost:rssi:snr:ants:penalty:fec_change:idr
    return '%d:%d:%d:%d:%d:%d:%d:%d:0:0:%s\n' % (
        int(time.time()), score, score, r['fec_rec'], r['lost'], r['rssi'],
        r['snr'], r['ants'], idr)


def csum(b):
    t = sum(struct.unpack('!%dH' % (len(b) // 2), b))
    t = (t >> 16) + (t & 0xffff)
    return ~(t + (t >> 16)) & 0xffff


def batch(text):
    """One wfb_tun batch: a UDP packet 10.5.0.1 -> 10.5.0.10:9999."""
    pl = struct.pack('!I', len(text)) + text
    udp = struct.pack('!HHHH', 40000, 9999, 8 + len(pl), 0) + pl   # no UDP checksum
    hdr = struct.pack('!BBHHHBBH4s4s', 0x45, 0, 20 + len(udp), 0, 0, 64, 17, 0,
                      bytes([10, 5, 0, 1]), bytes([10, 5, 0, 10]))
    hdr = hdr[:10] + struct.pack('!H', csum(hdr)) + hdr[12:]
    ip = hdr + udp
    return struct.pack('!H', len(ip)) + ip


def new_idr():
    return ''.join(random.choice(string.ascii_lowercase + string.digits) for _ in range(4))


def dry(path):
    st = {'ts': None, 'ants': {}}
    with open(path, errors='replace') as fp:
        for line in fp:
            r = parse(line, st)
            if r:
                sys.stdout.write(message(r, 'idr!' if r['lost'] else ''))


def send(port, path):
    s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
    st = {'ts': None, 'ants': {}}
    fp = open(path, errors='replace')
    fp.seek(0, os.SEEK_END)
    ino = os.fstat(fp.fileno()).st_ino
    last, last_at, idr, next_send, shown = None, 0.0, '', 0.0, 0.0
    buf = ''
    while True:
        chunk = fp.read()
        if chunk:
            buf += chunk
            while '\n' in buf:
                line, buf = buf.split('\n', 1)
                r = parse(line, st)
                if r:
                    if r['new_lost']:
                        idr = new_idr()
                    last, last_at = r, time.monotonic()
        else:
            try:                        # gs_start.sh restarted: new log file
                if os.stat(path).st_ino != ino:
                    fp.close()
                    fp = open(path, errors='replace')
                    ino = os.fstat(fp.fileno()).st_ino
                    st = {'ts': None, 'ants': {}}
                    buf = ''
                    continue
            except OSError:
                pass
        now = time.monotonic()
        if now >= next_send:
            next_send = now + 0.1
            if last and now - last_at < STALE_S:
                text = message(last, idr)
                s.sendto(batch(text.encode()), ('127.0.0.1', port))
                if now - shown >= 1:
                    shown = now
                    print(time.strftime('%T'), text.strip(), flush=True)
        time.sleep(0.02)


if __name__ == '__main__':
    if len(sys.argv) == 3 and sys.argv[1] == '--dry':
        try:
            dry(sys.argv[2])
        except BrokenPipeError:         # | head
            sys.stderr.close()
    elif len(sys.argv) == 4 and sys.argv[1] == '--send':
        send(int(sys.argv[2]), sys.argv[3])
    else:
        sys.exit('usage: alink_gs.py --dry LOG | --send PORT LOG')
