#!/usr/bin/env python3
"""bbvibe tests: logs from bbsim with known vibration (-V hz:amp:axis:start:end),
checked against what bbvibe finds: peaks (frequency, axis, strength, when),
the filtered level, the .vibe spectrogram the configurator draws (right
frequency, right time window, right axis), and the warnings.

    test_bbvibe.py build-host/bbvibe build-host/bbsim
"""
import json
import math
import os
import struct
import subprocess
import sys
import tempfile

VIBE, SIM = sys.argv[1], sys.argv[2]
T = tempfile.mkdtemp(prefix="bbvibe-")
fails = 0
total = 0


def check(name, ok, detail=""):
    global fails, total
    total += 1
    print(("ok   " if ok else "FAIL ") + name + ("" if ok else f": {detail}"))
    if not ok:
        fails += 1


def sim(name, *args):
    path = os.path.join(T, name)
    subprocess.run([SIM, "-o", path, "-j", "0", *args], check=True, stdout=subprocess.DEVNULL)
    return path


def vibe(*args):
    r = subprocess.run([VIBE, *args, "-j"], capture_output=True, text=True)
    try:
        return json.loads(r.stdout)
    except ValueError:
        return {"ok": False, "error": r.stdout + r.stderr}


def read_vibe(path):
    b = open(path, "rb").read()
    assert b[:8] == b"RKVIBE1\n"
    n = struct.unpack("<I", b[8:12])[0]
    h = json.loads(b[12:12 + n])
    data = b[12 + n:]
    cols, nch, bins = h["cols"], len(h["channels"]), h["bins"]
    spec = data[:cols * nch * bins]
    level = data[cols * nch * bins:]
    assert len(level) == cols * nch, (len(level), cols * nch)
    span = h["db_max"] - h["db_min"]

    def db(q):
        return None if q == 0 else h["db_min"] + (q - 1) * span / 254

    def cell(t, ch, hz):
        col = round((t - h["t0"]) / h["col_dt"])
        k = round(hz * h["nfft"] / h["fs"])
        return db(spec[(col * nch + ch) * bins + k])

    def lvl(t, ch):
        col = round((t - h["t0"]) / h["col_dt"])
        return db(level[col * nch + ch])

    return h, cell, lvl


def peak(r, axis, hz, tol=4):
    for p in r.get("peaks", []):
        if p["axis"] == axis and abs(p["hz"] - hz) <= tol:
            return p
    return None


# 1. a 60 s flight: 187 Hz on roll from 20 to 40 s (30 deg/s), 60 Hz on pitch
#    all the time (8 deg/s); bbsim's own 97 Hz roll (25) and 131 Hz pitch (18)
a = sim("a.bbl", "-n", "1", "-s", "60", "-r", "1000", "-U", "-V", "187:30:0:20:40", "-V", "60:8:1:0:60")
sync = os.path.join(T, "a.sync")
open(sync, "w").write("log=1 offset_ms=-428.0 video_start_us=1 frame_us=2 fc_time_us=3 loop_iteration=0 "
                      "header_offset_ms=-486.2 baud=1500000\n")
out = os.path.join(T, "a.vibe")
r = vibe(a, "-s", sync, "-o", out)
check("analysis ok", r.get("ok") is True, r.get("error"))
check("logging rate 1000 Hz", abs(r.get("fs", 0) - 1000) < 1, r.get("fs"))
check("length 60 s", abs(r.get("duration_s", 0) - 60) < 0.1, r.get("duration_s"))
check("raw and filtered gyro", r.get("raw") is True and len(r.get("channels", [])) == 6, r.get("channels"))
check("offset from .sync", r.get("offset_ms") == -428.0, r.get("offset_ms"))
p = peak(r, "roll", 187)
check("187 Hz on roll found", p is not None, r.get("peaks"))
if p:
    # on for 20 of the 54 s analysed: the average is 10 log10(20/54) below 20 log10(30)
    want = 20 * math.log10(30) + 10 * math.log10(20 / 54)
    check("187 Hz strength", abs(p["db"] - want) < 2.5, f'{p["db"]} vs {want:.1f}')
    check("187 Hz strongest between 20 and 40 s", 20 <= p["at_s"] <= 40, p["at_s"])
    check("187 Hz a tenth (-20 dB) after the filter", abs(p["db"] - p["filtered_db"] - 20) < 2,
          (p["db"], p["filtered_db"]))
    check("187 Hz narrow", p["narrow"] is True, p)
p = peak(r, "pitch", 60)
check("60 Hz on pitch found", p is not None and abs(p["db"] - 20 * math.log10(8)) < 2.5, p)
p = peak(r, "roll", 97)
check("97 Hz on roll (bbsim's own), 25 deg/s", p is not None and abs(p["db"] - 20 * math.log10(25)) < 2, p)
check("131 Hz on pitch (bbsim's own)", peak(r, "pitch", 131) is not None, r.get("peaks"))
check("nothing found on yaw", peak(r, "yaw", 187, tol=500) is None, r.get("peaks"))
check("motor / prop hint", any("props" in h for h in r.get("hints", [])), r.get("hints"))
check("PID hint (97 Hz is not filtered in bbsim)", any("PID loop" in h for h in r.get("hints", [])), r.get("hints"))
check("no warnings at 1 kHz", r.get("warnings") == [], r.get("warnings"))

# 2. the .vibe spectrogram: right frequency, time window and axis
h, cell, lvl = read_vibe(out)
check(".vibe columns cover 60 s", abs(h["cols"] * h["col_dt"] - 60) < 0.5, (h["cols"], h["col_dt"]))
ch = {(c["axis"], c["raw"]): i for i, c in enumerate(h["channels"])}
on, off = cell(30, ch[("roll", True)], 187), cell(50, ch[("roll", True)], 187)
check("spectrogram: 187 Hz on roll at 30 s", on is not None and abs(on - 20 * math.log10(30)) < 2, on)
check("spectrogram: quiet at 187 Hz at 50 s", off is not None and off < on - 25, (on, off))
check("spectrogram: before 20 s quiet too", cell(10, ch[("roll", True)], 187) < on - 25)
check("spectrogram: pitch quiet at 187 Hz", cell(30, ch[("pitch", True)], 187) < on - 25)
check("spectrogram: filtered roll 20 dB lower",
      abs(on - cell(30, ch[("roll", False)], 187) - 20) < 2.5, cell(30, ch[("roll", False)], 187))
check("spectrogram: 60 Hz on pitch all along",
      all(abs(cell(t, ch[("pitch", True)], 60) - 20 * math.log10(8)) < 3 for t in (5, 30, 55)))
lon, loff = lvl(30, ch[("roll", True)]), lvl(50, ch[("roll", True)])
want = 10 * math.log10((30 ** 2 + 25 ** 2) / 1)   # 187 Hz + 97 Hz in the band, as one sine
check("band level with 187 + 97 Hz", abs(lon - want) < 2, (lon, want))
check("band level after 40 s: 97 Hz only", abs(loff - 20 * math.log10(25)) < 2, loff)

# 3. read back: the same analysis without decoding again
c = subprocess.run([VIBE, "-r", out], capture_output=True, text=True)
try:
    rc = json.loads(c.stdout)
except ValueError:
    rc = {}
check("-r reads it back", rc.get("cached") is True and rc.get("peaks") == r.get("peaks"), c.stdout[:200])

# 4. 250 Hz logging: 187 Hz folds down to 63 Hz, and bbvibe says so
s = sim("slow.bbl", "-n", "1", "-s", "20", "-r", "250", "-V", "187:30:0:0:20")
r = vibe(s)
check("250 Hz: warning", any("too slowly" in w for w in r.get("warnings", [])), r.get("warnings"))
check("250 Hz: the folded peak at 63 Hz", peak(r, "roll", 63) is not None, r.get("peaks"))

# 5. only gyroADC (no -U): raw false, a hint to log the unfiltered gyro
s = sim("filt.bbl", "-n", "1", "-s", "20", "-r", "1000", "-V", "187:30:0:0:20")
r = vibe(s)
check("gyroADC only: analysed", r.get("ok") is True and r.get("raw") is False and len(r["channels"]) == 3, r)
check("gyroADC only: hint", any("gyroUnfilt" in h for h in r.get("hints", [])), r.get("hints"))
check("gyroADC only: 187 Hz found", peak(r, "roll", 187) is not None and peak(r, "roll", 187)["filtered_db"] is None)

# 6. two logs in one file (and junk before each), the last one cut
s = os.path.join(T, "two.bbl")
subprocess.run([SIM, "-o", s, "-n", "2", "-s", "10", "-r", "1000", "-c", "-V", "250:20:1:0:100"],
               check=True, stdout=subprocess.DEVNULL)
r1, r2, r3 = vibe(s), vibe(s, "-l", "2"), vibe(s, "-l", "3")
check("two logs: first", r1.get("logs") == 2 and r1.get("log") == 1, r1)
check("two logs: second (cut, no log end)", r2.get("ok") is True and peak(r2, "pitch", 250) is not None, r2)
check("two logs: no third", r3.get("ok") is False and "2 log(s)" in r3.get("error", ""), r3)

# 7. what isn't a usable log
junk = os.path.join(T, "junk.bbl")
open(junk, "wb").write(os.urandom(5000))
check("random bytes refused", vibe(junk).get("ok") is False)
check("missing file refused", vibe(os.path.join(T, "none.bbl")).get("ok") is False)
short = sim("short.bbl", "-n", "1", "-s", "1", "-r", "100")
check("too short refused", "too short" in vibe(short).get("error", ""), vibe(short))

print(f"{total - fails}/{total} passed")
sys.exit(1 if fails else 0)
