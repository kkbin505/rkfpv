#!/usr/bin/env python3
"""bootenv on U-Boot env images: read, change, keep the rest, refuse bad ones.
    test/test_bootenv.py build-host/bootenv
"""
import os, struct, subprocess, sys, tempfile, zlib

BIN = sys.argv[1]
SIZE = 32768
VARS = [
    "blkdevparts=mmcblk1:32K(env),512K@32K(idblock),256K(uboot),32M(boot),256M(userdata),512M(rootfs),-(dvr)",
    "sys_bootargs= root=/dev/mmcblk1p6 rootfstype=ext4 rk_dma_heap_cma=24M",
    "sd_parts=mmcblk0:16K@512(env),512K@32K(idblock),4M(uboot)",
]


def image(vars_):
    data = b"".join(v.encode() + b"\0" for v in vars_) + b"\0"
    data = data.ljust(SIZE - 4, b"\0")
    return struct.pack("<I", zlib.crc32(data) & 0xffffffff) + data


def parse(img):
    assert len(img) == SIZE
    assert struct.unpack("<I", img[:4])[0] == zlib.crc32(img[4:]) & 0xffffffff, "CRC"
    body = img[4:]
    return [v.decode() for v in body[:body.index(b"\0\0")].split(b"\0")]


def run(path, *args, backup=None):
    cmd = [BIN, "-f", path] + (["-b", backup] if backup else []) + list(args)
    p = subprocess.run(cmd, capture_output=True, text=True)
    return p.returncode, p.stdout.strip(), p.stderr.strip()


fails = 0


def check(name, cond):
    global fails
    print(("ok   " if cond else "FAIL ") + name)
    fails += not cond


d = tempfile.mkdtemp()
f = os.path.join(d, "env.img")
bak = os.path.join(d, "env.bak")
orig = image(VARS)
open(f, "wb").write(orig)

rc, out, _ = run(f, "get-arg", "rk_dma_heap_cma")
check("get-arg reads 24M", rc == 0 and out == "24M")
rc, out, _ = run(f, "get-arg", "nothere")
check("get-arg of a missing arg: exit 1, no output", rc == 1 and out == "")

rc, out, _ = run(f, "set-arg", "rk_dma_heap_cma", "8M", backup=bak)
img = open(f, "rb").read()
v = parse(img)
check("set-arg 8M: changed", rc == 0 and out == "changed")
check("sys_bootargs updated in place",
      v[1] == "sys_bootargs= root=/dev/mmcblk1p6 rootfstype=ext4 rk_dma_heap_cma=8M")
check("other variables kept, same order", v[0] == VARS[0] and v[2] == VARS[2] and len(v) == 3)
check("backup holds the old image", open(bak, "rb").read() == orig)
check("get-arg reads 8M", run(f, "get-arg", "rk_dma_heap_cma")[1] == "8M")

before = open(f, "rb").read()
rc, out, _ = run(f, "set-arg", "rk_dma_heap_cma", "8M")
check("same value: unchanged, file untouched", rc == 0 and out == "unchanged" and open(f, "rb").read() == before)

rc, out, _ = run(f, "set-arg", "quiet_arg", "1")
check("missing arg is appended", rc == 0 and parse(open(f, "rb").read())[1].endswith(" rk_dma_heap_cma=8M quiet_arg=1"))

bad = bytearray(open(f, "rb").read()); bad[100] ^= 0xff
open(f, "wb").write(bad)
rc, out, err = run(f, "set-arg", "rk_dma_heap_cma", "24M")
check("bad CRC: refused (exit 2), file untouched", rc == 2 and open(f, "rb").read() == bytes(bad))
check("bad CRC: get-arg refused too", run(f, "get-arg", "rk_dma_heap_cma")[0] == 2)

open(f, "wb").write(orig)
check("bad value refused", run(f, "set-arg", "rk_dma_heap_cma", "8M; reboot")[0] == 1)
check("bad name refused", run(f, "set-arg", "rk dma", "8M")[0] == 1)
check("short file refused", (open(f, "wb").write(orig[:1000]), run(f, "get-arg", "rk_dma_heap_cma")[0])[1] == 3)

open(f, "wb").write(image([VARS[0], VARS[2]]))
check("no sys_bootargs: refused", run(f, "set-arg", "rk_dma_heap_cma", "8M")[0] == 2)

print("bootenv: %s" % ("all passed" if not fails else "%d FAILED" % fails))
sys.exit(1 if fails else 0)
