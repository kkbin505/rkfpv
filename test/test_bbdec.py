#!/usr/bin/env python3
"""bbdec tests: logs written with every Betaflight blackbox encoding and
predictor, decoded by test_bbdec (C), compared value by value.

    test_bbdec.py build-host/test_bbdec

The encoder here follows Betaflight's blackbox_encoding.c (data version 2):
signed/unsigned VB, NEG_14BIT, TAG8_8SVB, TAG2_3S32, TAG8_4S16 (nibble
packed, 16 bit big endian), TAG2_3SVARIABLE, NULL; predictors 0..11 with
int32 wrap-around. Real Betaflight logs are checked separately (bblog's
hardware test), these cover the encodings a given FC config may not use.
"""
import os, random, subprocess, sys, tempfile

M32 = 0xFFFFFFFF


def s32(v):
    v &= M32
    return v - (1 << 32) if v & 0x80000000 else v


class W:
    def __init__(self):
        self.b = bytearray()

    def u8(self, v):
        self.b.append(v & 0xFF)

    def uvb(self, v):
        v &= M32
        while v >= 0x80:
            self.u8(v | 0x80)
            v >>= 7
        self.u8(v)

    def svb(self, v):
        v = s32(v)
        self.uvb(((v << 1) ^ (v >> 31)) & M32)

    def neg14(self, v):
        self.uvb((-s32(v)) & 0x3FFF)

    def tag8_8svb(self, vals):
        if len(vals) == 1:
            self.svb(vals[0])
            return
        h = 0
        for i, v in enumerate(vals):
            if v:
                h |= 1 << i
        self.u8(h)
        for v in vals:
            if v:
                self.svb(v)

    def _bytes3(self, vals):
        sel = 0
        sizes = []
        for v in vals:
            v = s32(v)
            n = 0 if -128 <= v < 128 else 1 if -32768 <= v < 32768 else 2 if -(1 << 23) <= v < (1 << 23) else 3
            sizes.append(n)
        for i, n in enumerate(sizes):
            sel |= n << (2 * i)
        self.u8(0xC0 | sel)
        for v, n in zip(vals, sizes):
            v &= M32
            for k in range(n + 1):
                self.u8(v >> (8 * k))

    def tag2_3s32(self, vals):
        v = [s32(x) for x in vals]
        if all(-2 <= x <= 1 for x in v):
            self.u8(((v[0] & 3) << 4) | ((v[1] & 3) << 2) | (v[2] & 3))
        elif all(-8 <= x <= 7 for x in v):
            self.u8(0x40 | (v[0] & 0xF))
            self.u8(((v[1] & 0xF) << 4) | (v[2] & 0xF))
        elif all(-32 <= x <= 31 for x in v):
            self.u8(0x80 | (v[0] & 0x3F))
            self.u8(v[1] & 0x3F)
            self.u8(v[2] & 0x3F)
        else:
            self._bytes3(v)

    def tag2_3svar(self, vals):
        v = [s32(x) for x in vals]
        if all(-2 <= x <= 1 for x in v):
            self.u8(((v[0] & 3) << 4) | ((v[1] & 3) << 2) | (v[2] & 3))
        elif -16 <= v[0] <= 15 and -16 <= v[1] <= 15 and -8 <= v[2] <= 7:
            self.u8(0x40 | ((v[0] & 0x1F) << 1) | ((v[1] & 0x1F) >> 4))
            self.u8(((v[1] & 0x0F) << 4) | (v[2] & 0x0F))
        elif -128 <= v[0] <= 127 and -64 <= v[1] <= 63 and -64 <= v[2] <= 63:
            self.u8(0x80 | ((v[0] & 0xFF) >> 2))
            self.u8(((v[0] & 0x03) << 6) | ((v[1] & 0x7F) >> 1))
            self.u8(((v[1] & 0x01) << 7) | (v[2] & 0x7F))
        else:
            self._bytes3(v)

    def tag8_4s16(self, vals):
        v = [s32(x) for x in vals]
        sel = 0
        for x in reversed(v):
            sel <<= 2
            if x == 0:
                pass
            elif -8 <= x < 8:
                sel |= 1
            elif -128 <= x < 128:
                sel |= 2
            else:
                sel |= 3
        self.u8(sel)
        nib, buf = 0, 0
        for x in v:
            s = sel & 3
            if s == 1:
                if nib == 0:
                    buf = (x << 4) & 0xF0
                    nib = 1
                else:
                    self.u8(buf | (x & 0x0F))
                    nib = 0
            elif s == 2:
                if nib == 0:
                    self.u8(x)
                else:
                    self.u8(buf | ((x >> 4) & 0x0F))
                    buf = (x << 4) & 0xF0
            elif s == 3:
                if nib == 0:
                    self.u8(x >> 8)
                    self.u8(x)
                else:
                    self.u8(buf | ((x >> 12) & 0x0F))
                    self.u8(x >> 4)
                    buf = (x << 4) & 0xF0
            sel >>= 2
        if nib:
            self.u8(buf)


# field name, signed, I predictor, I encoding, P predictor, P encoding, value range
MAIN = [
    ("loopIteration", 0, 0, 1, 6, 9, None),
    ("time", 0, 0, 1, 2, 0, None),
    ("axisP[0]", 1, 0, 0, 1, 7, (-300, 300)),
    ("axisP[1]", 1, 0, 0, 1, 7, (-30000, 30000)),
    ("axisP[2]", 1, 0, 0, 1, 7, (-3, 3)),
    ("axisI[0]", 1, 0, 0, 1, 10, (-20, 20)),
    ("axisI[1]", 1, 0, 0, 1, 10, (-200, 200)),
    ("axisI[2]", 1, 0, 0, 1, 10, (-70000, 70000)),
    ("rcCommand[0]", 1, 0, 0, 1, 8, (-500, 500)),
    ("rcCommand[1]", 1, 0, 0, 1, 8, (-5, 5)),
    ("rcCommand[2]", 1, 0, 0, 1, 8, (-100, 100)),
    ("rcCommand[3]", 0, 4, 1, 1, 8, (1000, 2000)),
    ("vbatLatest", 0, 9, 3, 1, 6, (1300, 1700)),
    ("amperageLatest", 1, 0, 0, 1, 6, (0, 3000)),
    ("rssi", 0, 0, 1, 1, 6, (0, 1023)),
    ("debug[0]", 1, 0, 0, 0, 9, (0, 0)),
    ("gyroADC[0]", 1, 0, 0, 3, 0, (-2000, 2000)),
    ("gyroADC[1]", 1, 0, 0, 3, 0, (-2000, 2000)),
    ("motor[0]", 0, 11, 1, 3, 0, (158, 2047)),
    ("motor[1]", 0, 5, 0, 3, 0, (158, 2047)),
    ("motor[2]", 0, 5, 0, 3, 0, (158, 2047)),
    ("motor[3]", 0, 5, 0, 3, 0, (158, 2047)),
    ("accSmooth[0]", 1, 0, 0, 1, 0, (-4096, 4096)),
    ("accSmooth[1]", 1, 0, 0, 1, 0, (-4096, 4096)),
    ("accSmooth[2]", 1, 0, 0, 1, 0, (-4096, 4096)),
]
SLOW = [("flightModeFlags", 0, 0, 1), ("stateFlags", 0, 0, 1), ("failsafePhase", 0, 0, 7),
        ("rxSignalReceived", 0, 0, 7), ("rxFlightChannelsValid", 0, 0, 7)]
GPS = [("time", 0, 10, 1), ("GPS_numSat", 0, 0, 1), ("GPS_coord[0]", 1, 7, 0), ("GPS_coord[1]", 1, 7, 0),
       ("GPS_altitude", 0, 1, 0)]
HOME = [("GPS_home[0]", 1, 0, 0), ("GPS_home[1]", 1, 0, 0)]

MINTHR, VBATREF, MOTOR_MIN, P_STEP, I_INTERVAL = 1070, 1590, 158, 4, 32
ACC_1G = 2048


def header():
    n = [f[0] for f in MAIN]
    lines = [
        "H Product:Blackbox flight data recorder by Nicholas Sherlock",
        "H Data version:2",
        "H Field I name:" + ",".join(n),
        "H Field I signed:" + ",".join(str(f[1]) for f in MAIN),
        "H Field I predictor:" + ",".join(str(f[2]) for f in MAIN),
        "H Field I encoding:" + ",".join(str(f[3]) for f in MAIN),
        "H Field P predictor:" + ",".join(str(f[4]) for f in MAIN),
        "H Field P encoding:" + ",".join(str(f[5]) for f in MAIN),
    ]
    for t, d in (("S", SLOW), ("G", GPS), ("H", HOME)):
        lines += [f"H Field {t} name:" + ",".join(f[0] for f in d),
                  f"H Field {t} signed:" + ",".join(str(f[1]) for f in d),
                  f"H Field {t} predictor:" + ",".join(str(f[2]) for f in d),
                  f"H Field {t} encoding:" + ",".join(str(f[3]) for f in d)]
    lines += ["H Firmware type:Cleanflight", "H Firmware revision:Betaflight 4.5.1 (77d01ba3b) STM32F411",
              f"H I interval:{I_INTERVAL}", f"H P interval:{P_STEP}", f"H P ratio:{I_INTERVAL // P_STEP}",
              f"H minthrottle:{MINTHR}", f"H vbatref:{VBATREF}", f"H acc_1G:{ACC_1G}", f"H motorOutput:{MOTOR_MIN},2047"]
    return ("\n".join(lines) + "\n").encode()


def write_fields(w, encs, raw):
    i = 0
    while i < len(raw):
        e = encs[i]
        if e == 0:
            w.svb(raw[i]); i += 1
        elif e == 1:
            w.uvb(raw[i]); i += 1
        elif e == 3:
            w.neg14(raw[i]); i += 1
        elif e == 9:
            i += 1
        elif e == 6:
            j = i
            while j < len(raw) and j - i < 8 and encs[j] == 6:
                j += 1
            w.tag8_8svb(raw[i:j]); i = j
        elif e == 7:
            w.tag2_3s32(raw[i:i + 3]); i += 3
        elif e == 10:
            w.tag2_3svar(raw[i:i + 3]); i += 3
        elif e == 8:
            w.tag8_4s16(raw[i:i + 4]); i += 4


def predict(pred, signed, i, cur, prev, prev2, home_k=None, home=None, last_time=0):
    if pred == 0: return 0
    if pred == 1: return prev[i] if prev else 0
    if pred == 2: return (2 * prev[i] - prev2[i]) if prev else 0
    if pred == 3:
        if not prev: return 0
        if signed:
            s = s32(prev[i] + prev2[i])
            return int(s / 2)          # C: truncation toward zero
        return ((prev[i] + prev2[i]) & M32) // 2
    if pred == 4: return MINTHR
    if pred == 5: return cur[18]
    if pred == 6: return P_STEP + (prev[i] if prev else 0)
    if pred == 7: return home[home_k] if home else 0
    if pred == 8: return 1500
    if pred == 9: return VBATREF
    if pred == 10: return last_time
    if pred == 11: return MOTOR_MIN
    raise ValueError(pred)


def make_log(rng, frames=600, corrupt_at=()):
    """returns (bytes, expected lines)"""
    w = W()
    w.b += header()
    exp = []
    prev = prev2 = None
    it, t = 0, 5_000_000
    vals = [0] * len(MAIN)
    home = None
    gps_prev = None
    k = 0
    corrupt_at = set(corrupt_at)
    skip_until_i = False
    while k < frames:
        it += P_STEP
        t += rng.randint(900, 1100)
        is_i = (it // P_STEP) % (I_INTERVAL // P_STEP) == 0 or prev is None
        cur = []
        for i, f in enumerate(MAIN):
            if f[0] == "loopIteration":
                v = it
            elif f[0] == "time":
                v = t
            elif f[6] == (0, 0):
                v = 0
            else:
                lo, hi = f[6]
                # mostly small steps, sometimes jumps (all encoding branches)
                v = vals[i] + rng.randint(-3, 3) if rng.random() < 0.7 else rng.randint(lo, hi)
                v = max(lo, min(hi, v))
            cur.append(v)
        vals = cur
        if is_i:
            raw = [s32(v - predict(MAIN[i][2], MAIN[i][1], i, cur, None, None)) for i, v in enumerate(cur)]
            w.u8(ord("I"))
            write_fields(w, [f[3] for f in MAIN], raw)
            prev, prev2 = cur, cur
            skip_until_i = False
        else:
            # P loopIteration (INC) is implied: the encoder's iteration must match it
            raw = [s32(v - predict(MAIN[i][4], MAIN[i][1], i, cur, prev, prev2)) for i, v in enumerate(cur)]
            w.u8(ord("P"))
            write_fields(w, [f[5] for f in MAIN], raw)
            prev2, prev = prev, cur
        if not skip_until_i:
            exp.append(("I" if is_i else "P") + "," + ",".join(str(s32(v)) for v in cur))
        last_time = t
        if k in corrupt_at:
            w.b += bytes([0xFF, 0x13, 0x37])       # garbage: decoder must resync at an I frame
            skip_until_i = True
            if exp:
                exp.pop()                           # the frame before the garbage fails its next-byte check
        if k % 50 == 7:
            s = [rng.choice([0, 1, 2, 4, 1 << 11]), rng.randint(0, 1000), rng.randint(-2, 1),
                 rng.randint(-8, 7), rng.randint(-100000, 100000)]
            w.u8(ord("S"))
            write_fields(w, [f[3] for f in SLOW], s)
            if not skip_until_i:
                exp.append("S," + ",".join(str(s32(v)) for v in s))
        if k == 20:
            home = [rng.randint(-900000000, 900000000), rng.randint(-1800000000, 1800000000)]
            w.u8(ord("H"))
            write_fields(w, [f[3] for f in HOME], home)
            exp.append("H," + ",".join(map(str, home)))
        if home and k % 40 == 21:
            g = [t, rng.randint(0, 20), home[0] + rng.randint(-5000, 5000), home[1] + rng.randint(-5000, 5000),
                 rng.randint(0, 3000)]
            raw = []
            for i, f in enumerate(GPS):
                p = predict(f[2], f[1], i, g, gps_prev, gps_prev, home_k=0 if i == 2 else 1, home=home,
                            last_time=last_time)
                raw.append(s32(g[i] - p))
            w.u8(ord("G"))
            write_fields(w, [f[3] for f in GPS], raw)
            exp.append("G," + ",".join(str(s32(v)) for v in g))
            gps_prev = g
        if k % 97 == 3:                              # events the decoder must skip
            w.u8(ord("E")); w.u8(0); w.uvb(t)                      # sync beep
            w.u8(ord("E")); w.u8(13); w.u8(5); w.svb(-12)          # inflight adjustment, int
            w.u8(ord("E")); w.u8(13); w.u8(0x85); w.b += b"\x00\x00\x80\x3f"   # float
            w.u8(ord("E")); w.u8(30); w.uvb(3); w.uvb(1)           # flight mode
        k += 1
    w.u8(ord("E")); w.u8(255); w.b += b"End of log\x00"
    return bytes(w.b), exp


def run(dec, data, seed):
    with tempfile.NamedTemporaryFile(suffix=".bbl", delete=False) as f:
        f.write(data)
        path = f.name
    try:
        out = subprocess.run([dec, path, str(seed)], capture_output=True, text=True, check=True).stdout
    finally:
        os.unlink(path)
    lines = out.strip().split("\n")
    return lines[:-1], lines[-1]


def main():
    dec = sys.argv[1]
    fails = 0

    def check(name, ok, detail=""):
        nonlocal fails
        print(("ok   " if ok else "FAIL ") + name + ("" if ok else ": " + detail))
        fails += 0 if ok else 1

    for seed in (1, 2, 3):
        rng = random.Random(seed)
        data, exp = make_log(rng)
        for chunk_seed in (0, seed * 11):
            got, end = run(dec, data, chunk_seed)
            bad = next((i for i, (a, b) in enumerate(zip(got, exp)) if a != b), None)
            check(f"log {seed} chunks {chunk_seed}: every frame decoded exactly",
                  got == exp, f"{len(got)} vs {len(exp)} lines, first diff at {bad}: "
                  f"{got[bad] if bad is not None else ''} != {exp[bad] if bad is not None else ''}")
            check(f"log {seed} chunks {chunk_seed}: clean end", "corrupt=0" in end and "ended=1" in end
                  and "unsupported=-" in end, end)

    # values the OSD reads
    rng = random.Random(9)
    data, exp = make_log(rng, frames=300)
    got, end = run(dec, data, 5)
    last = [l for l in exp if l[0] in "IP"][-1].split(",")[1:]
    vb, amps, rssi = int(last[12]), int(last[13]), int(last[14])
    check("volts / amps / rssi from the last frame",
          f"volts={vb / 100:.2f}" in end and f"amps={amps / 100:.2f}" in end and f" rssi={rssi}" in end, end)
    slow = [l for l in exp if l[0] == "S"][-1].split(",")
    check("flight mode flags from the last S frame", f"modes={int(slow[1])}" in end, end)
    check("mAh integrated", "mah=0.0" not in end, end)

    # garbage in the stream: resync at the next I frame, nothing wrong decoded
    rng = random.Random(4)
    data, exp = make_log(rng, frames=400, corrupt_at=(50, 200))
    got, end = run(dec, data, 3)
    gotset = set(got)
    wrong = [l for l in got if l not in set(exp)]
    check("corrupt bytes: no frame decoded wrongly", not wrong, f"{len(wrong)} wrong, e.g. {wrong[:1]}")
    check("corrupt bytes: counted", "corrupt=0" not in end, end)
    check("corrupt bytes: frames after the resync decoded",
          sum(1 for l in exp if l in gotset) > len(exp) * 0.8, f"{len(gotset)} of {len(exp)}")

    # a log with an encoding we don't know: stops, says why, no wrong values
    bad = header().replace(b"H Field P encoding:9,0", b"H Field P encoding:9,5")
    data = bad + b"I" + bytes(40)
    got, end = run(dec, data, 0)
    check("unknown encoding: reported, nothing decoded", not got and "unknown field encoding" in end, end)

    print(f"{'all bbdec tests passed' if not fails else str(fails) + ' bbdec tests FAILED'}")
    return 1 if fails else 0


if __name__ == "__main__":
    sys.exit(main())
