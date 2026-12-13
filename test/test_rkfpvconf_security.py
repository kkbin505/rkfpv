#!/usr/bin/env python3
"""Tests the configurator's Host check (DNS rebinding) and static file
confinement (configurator/rkfpvconf.py). The Windows path rules are checked
with ntpath, so they run on any OS.

    python3 -I test/test_rkfpvconf_security.py
"""
import http.client
import ntpath
import os
import posixpath
import sys
import threading

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "configurator"))
import rkfpvconf as fpvconf  # noqa: E402

passed = failed = 0


def check(name, cond, detail=""):
    global passed, failed
    if cond:
        passed += 1
        print("ok  ", name)
    else:
        failed += 1
        print("FAIL", name, detail)


# ---- host_ok ----
for h in ("127.0.0.1", "127.0.0.1:8765", "localhost", "LOCALHOST:8765", "[::1]", "[::1]:8765"):
    check(f"host ok {h}", fpvconf.host_ok(h))
for h in (None, "", "evil.example", "evil.example:8765", "127.0.0.1.evil.example",
          "localhost.evil.example:8765", "127.0.0.1:abc", "127.0.0.1:80:80", "[::1]x",
          "[::1]:", "0.0.0.0:8765", "127.0.0.2", "user@127.0.0.1"):
    check(f"host rejected {h!r}", not fpvconf.host_ok(h))

# ---- static_path, Windows rules ----
WROOT = "C:\\rkfpv\\web"
for p, want in (("/index.html", "C:\\rkfpv\\web\\index.html"),
                ("/icons/a.svg", "C:\\rkfpv\\web\\icons\\a.svg"),
                ("/i18n/../app.js", "C:\\rkfpv\\web\\app.js"),
                ("//server/share/x", "C:\\rkfpv\\web\\server\\share\\x")):   # slashes stripped
    got = fpvconf.static_path(WROOT, p, ntpath)
    check(f"win ok {p}", got == want, got)
for p in ("/C:\\Windows\\win.ini", "/C:/Windows/win.ini", "/D:\\secret.txt",
          "/D:secret.txt", "/\\\\server\\share\\x",
          "/..\\..\\Windows\\win.ini", "/../../Windows/win.ini",
          "/icons\\..\\..\\rkfpv.conf", "/\\Windows\\win.ini", "/C:\\rkfpv\\webx\\a",
          "/", "/."):
    check(f"win rejected {p}", fpvconf.static_path(WROOT, p, ntpath) is None,
          fpvconf.static_path(WROOT, p, ntpath))

# ---- static_path, POSIX rules ----
PROOT = "/opt/rkfpv/web"
check("posix ok", fpvconf.static_path(PROOT, "/app.js", posixpath) == "/opt/rkfpv/web/app.js")
check("posix // stays inside", fpvconf.static_path(PROOT, "//etc/passwd", posixpath) == "/opt/rkfpv/web/etc/passwd")
for p in ("/../../etc/passwd", "/icons/../../x", "/../webx/a", "/a\0b"):
    check(f"posix rejected {p!r}", fpvconf.static_path(PROOT, p, posixpath) is None)

# ---- the real server ----
srv = fpvconf.ThreadingHTTPServer(("127.0.0.1", 0), fpvconf.Handler)
port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()


def req(method, path, host, headers=None, body=None):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=10)
    c.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
    if host is not None:
        c.putheader("Host", host)
    for k, v in (headers or {}).items():
        c.putheader(k, v)
    c.putheader("Content-Length", str(len(body or b"")))
    c.endheaders(body)
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, data


st, body = req("GET", "/", f"127.0.0.1:{port}")
check("GET / on 127.0.0.1", st == 200 and fpvconf.TOKEN.encode() in body, st)
st, body = req("GET", "/", f"localhost:{port}")
check("GET / on localhost", st == 200 and fpvconf.TOKEN.encode() in body, st)
for host in (f"evil.example:{port}", None):
    st, body = req("GET", "/", host)
    check(f"GET / rebinding host {host!r} refused", st == 403 and fpvconf.TOKEN.encode() not in body, st)
    st, _ = req("GET", "/app.js", host)
    check(f"GET /app.js host {host!r} refused", st == 403, st)
    st, _ = req("POST", "/api/cli", host, {"X-Token": fpvconf.TOKEN}, b"{}")
    check(f"POST host {host!r} refused even with token", st == 403, st)
    st, _ = req("GET", "/api/presets", host, {"X-Token": fpvconf.TOKEN})
    check(f"GET api host {host!r} refused even with token", st == 403, st)

# files outside web/ stay unreachable on this OS
here = os.path.abspath(__file__)
for p in ("/" + here, "//" + here.lstrip("/"), "/../configurator/rkfpvconf.py",
          "/../" * 8 + "etc/passwd"):
    st, _ = req("GET", p, f"127.0.0.1:{port}")
    check(f"GET {p} outside web/ is 404", st == 404, st)
st, _ = req("GET", "/app.js", f"127.0.0.1:{port}")
check("GET /app.js ok", st == 200, st)

srv.shutdown()
print(f"{passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
