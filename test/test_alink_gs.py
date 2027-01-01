#!/usr/bin/env python3
"""gs/alink_gs.py: wfb_rx statistics -> alink reports, and the wfb_tun
batch around them (what the air unit's alink_tun_next() / alink_parse() read)."""
import os, struct, sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, '..', 'gs'))
import alink_gs as g

ok = bad = 0


def check(name, cond):
    global ok, bad
    if cond:
        ok += 1
    else:
        bad += 1
        print('FAIL', name)


st = {'ts': None, 'ants': {}}
lines = [
    '1000\tPKT\t0:0:0:0:0:0:0:0:0:0:0',                       # first: no rate yet
    '1200\tRX_ANT\t5805:2:20\t1\t193:-60:-55:-50:20:24:28',
    '1200\tRX_ANT\t5805:2:20\t0\t190:-70:-65:-60:15:18:22',
    '1200\tRX_ANT\t5805:2:20\t2\t0:0:0:0:0:0:0',               # no packets on it
    '1200\tPKT\t400:500000:0:1:400:400:6:2:0:390:480000',     # 200 ms
    '1400\tPKT\t0:0:0:0:0:0:0:0:0:0:0',                       # nothing came
    'garbage line',
    '9000\tPKT\t1:1:0:0:1:1:0:0:0:1:1',                       # 7.6 s gap: no rate
]
out = [g.parse(l, st) for l in lines]
check('first PKT gives nothing', out[0] is None)
r = out[4]
check('report at PKT', r is not None)
check('best antenna SNR', r['snr'] == 24 and r['rssi'] == -55 and r['ants'] == 2)
check('counts', r['fec_rec'] == 6 and r['lost'] == 2 and r['new_lost'] == 2 and r['interval_ms'] == 200)
e = out[5]
check('no packets: SNR 0', e is not None and e['snr'] == 0 and e['ants'] == 0 and e['new_lost'] == 0)
check('loss stays for a second', e['lost'] == 2 and e['fec_rec'] == 6)
check('garbage ignored', out[6] is None)
check('gap: no rate', out[7] is None)

m = g.message(r, 'ab12')
f = m.rstrip('\n').split(':')
check('11 fields', len(f) == 11)
check('score from SNR', f[1] == f[2] == str(1000 + 30 * 24))
check('fields', f[3:8] == ['6', '2', '-55', '24', '2'] and f[10] == 'ab12')
check('no SNR: score 1000', g.message(e, '').split(':')[1] == '1000')
check('score capped', g.message(dict(r, snr=50), '').split(':')[1] == '2000')

b = g.batch(m.encode())
n = struct.unpack('!H', b[:2])[0]
ip = b[2:]
check('batch length', n == len(ip))
check('ipv4 udp', ip[0] == 0x45 and ip[9] == 17 and ip[16:20] == bytes([10, 5, 0, 10]))
check('ip checksum', g.csum(ip[:20]) == 0)
check('dport 9999', struct.unpack('!H', ip[22:24])[0] == 9999)
pl = ip[28:]
check('length-prefixed text', struct.unpack('!I', pl[:4])[0] == len(pl) - 4 and pl[4:] == m.encode())

# gs/alink_run.py's parsing
import alink_run as run

gl = run.parse_ground('12:00:01 1797831038:1720:1720:3:2:-60:24:2:0:0:abcd')
check('ground line', gl == {'fec_rec': 3, 'lost': 2, 'rssi': -60, 'snr': 24, 'ants': 2})
check('ground junk', run.parse_ground('Traceback (most recent call last):') is None)
st = run.parse_status({'ok': True, 'kbps': '3790',
                       'radio': 'stbc=1 ldpc=1 short_gi=0 bandwidth=20 mcs_index=3 vht_mode=0 vht_nss=1 ',
                       'fec': 'k=8 n=16 '})
check('status', st == {'mcs': 3, 'fec_k': 8, 'fec_n': 16, 'kbps': 3790})
check('status empty', run.parse_status({'ok': True})['mcs'] is None)
log = ('rkfpv: start\n'
       'alink: start (snr 16 dB, lost 0, fec 0, score 1480) -> 1360-1599: mcs 2 long gi, fec 8/16, 3800 kbps\n'
       'stats: 30.0 fps\n'
       'alink: lost (snr 24 dB, lost 3, fec 9, score 1720) -> 1360-1599: mcs 2 long gi, fec 8/16, 3800 kbps\n'
       'alink: fallback (snr 0 dB, lost 0, fec 0, score 1000) -> 999-999: mcs 1 long gi, fec 8/16, 2500 kbps (no reports from the ground: fallback)\n')
sw = run.air_switches(log)
check('switches', [x[0] for x in sw] == ['start', 'lost', 'fallback'] and sw[1] == ('lost', 24, 3, 9, 1720, 2))
check('new lines', run.new_lines('a\nb\nc', 'b\nc\nd\ne') == ['d', 'e'])
check('new lines, nothing new', run.new_lines('a\nb\nc', 'a\nb\nc') == [])
check('new lines, log rotated', run.new_lines('x\ny', 'd\ne') == ['d', 'e'])
rows = [{'mcs': 2, 'lost': 0, 'snr': 18}, {'mcs': 2, 'lost': 4, 'snr': 16},
        {'mcs': 3, 'lost': 0, 'snr': 24}, {'mcs': None, 'lost': None, 'snr': None}]
sm = run.summary(rows, 3)
check('summary', len(sm) == 2 and 'MCS 2:    6 s' in sm[0] and '17.0' in sm[0] and '1 of 2' in sm[0])

print('alink_gs: %d/%d ok' % (ok, ok + bad))
sys.exit(1 if bad else 0)
