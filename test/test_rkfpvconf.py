#!/usr/bin/env python3
"""Tests the PC configurator's request checks (configurator/rkfpvconf.py):
- the Host header must name this server, so a DNS-rebinding page can't read
  the token out of index.html or call the API;
- static files are served only from inside web/ (no "..", absolute, drive or
  symlink paths).

    python3 -I test/test_rkfpvconf.py
"""
import http.client
import os
import sys
import tempfile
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


# --- host_ok ---
for host, port, want in [
    ("127.0.0.1:8765", 8765, True), ("localhost:8765", 8765, True),
    ("LOCALHOST:8765", 8765, True), ("[::1]:8765", 8765, True),
    ("127.0.0.1", 80, True), ("localhost", 80, True),
    ("127.0.0.1", 8765, False), ("127.0.0.1:8766", 8765, False),
    ("evil.example:8765", 8765, False), ("evil.example", 80, False),
    ("127.0.0.1.evil.example:8765", 8765, False), ("localhost.:8765", 8765, False),
    ("127.0.0.1:8765@evil", 8765, False), ("", 8765, False), (None, 8765, False),
]:
    check(f"host_ok({host!r}, {port}) == {want}", fpvconf.host_ok(host, port) == want)

# --- static_path, against a temporary web/ with a symlink out of it ---
with tempfile.TemporaryDirectory() as tmp:
    ui = os.path.join(tmp, "web")
    os.makedirs(os.path.join(ui, "sub"))
    for f in ("index.html", os.path.join("sub", "a.js")):
        open(os.path.join(ui, f), "w").write("x")
    secret = os.path.join(tmp, "secret.txt")
    open(secret, "w").write("secret")
    os.symlink(secret, os.path.join(ui, "link.txt"))
    saved, fpvconf.UI_DIR = fpvconf.UI_DIR, ui
    try:
        real = os.path.realpath(ui)
        check("static: index.html", fpvconf.static_path("/index.html") == os.path.join(real, "index.html"))
        check("static: sub/a.js", fpvconf.static_path("/sub/a.js") == os.path.join(real, "sub", "a.js"))
        for bad in ["/", "/../secret.txt", "/sub/../../secret.txt", "/..", "//" + secret,
                    "/" + secret, "\\\\" + secret, "/link.txt", "/sub", "/missing.js",
                    "/C:/Windows/win.ini", "/index.html\0"]:
            check(f"static: refuses {bad!r}", fpvconf.static_path(bad) is None,
                  repr(fpvconf.static_path(bad)))
    finally:
        fpvconf.UI_DIR = saved

# --- the real server ---
srv = fpvconf.ThreadingHTTPServer(("127.0.0.1", 0), fpvconf.Handler)
port = srv.server_address[1]
threading.Thread(target=srv.serve_forever, daemon=True).start()


def req(method, path, host, headers=None, body=None):
    c = http.client.HTTPConnection("127.0.0.1", port, timeout=5)
    c.putrequest(method, path, skip_host=True)
    if host is not None:
        c.putheader("Host", host)
    for k, v in (headers or {}).items():
        c.putheader(k, v)
    if body is not None:
        c.putheader("Content-Length", str(len(body)))
    c.endheaders(body)
    r = c.getresponse()
    data = r.read()
    c.close()
    return r.status, data


good = f"127.0.0.1:{port}"
st, body = req("GET", "/", good)
check("GET / with our Host: 200 and the token", st == 200 and fpvconf.TOKEN.encode() in body, st)
st, body = req("GET", "/", f"localhost:{port}")
check("GET / as localhost: 200", st == 200, st)
for host in (f"evil.example:{port}", "evil.example", None):
    st, body = req("GET", "/", host)
    check(f"GET / with Host {host!r}: 403, no token", st == 403 and fpvconf.TOKEN.encode() not in body, st)
    st, _ = req("GET", "/api/devices", host, {"X-Token": fpvconf.TOKEN})
    check(f"GET /api/devices with Host {host!r}: 403", st == 403, st)
    st, _ = req("POST", "/api/cli", host, {"X-Token": fpvconf.TOKEN}, b'{"line": "true"}')
    check(f"POST /api/cli with Host {host!r}: 403", st == 403, st)
st, _ = req("POST", "/api/nothing", good, {"X-Token": "wrong"}, b"{}")
check("POST with our Host but a wrong token: 403", st == 403, st)
st, _ = req("POST", "/api/nothing", good, {"X-Token": fpvconf.TOKEN}, b"{}")
check("POST with our Host and the token: passes the checks (404 endpoint)", st == 404, st)
for bad in ("/../configurator/rkfpvconf.py", "//etc/passwd", "/%2e%2e/README.md"):
    st, _ = req("GET", bad, good)
    check(f"GET {bad}: 404", st == 404, st)
srv.shutdown()

print(f"{passed} passed, {failed} failed")
sys.exit(1 if failed else 0)
