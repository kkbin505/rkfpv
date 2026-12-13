#!/usr/bin/env python3
"""Run an `fpv` command on the air unit over the wfb-ng link.

    gs/fpv_air.py status
    gs/fpv_air.py get txpower_8812eu
    gs/fpv_air.py set txpower_8812eu 40

Needs gs/gs_start.sh and gs/gs_remote.sh running (sudo), and
remote_enabled = true on the air unit (off by default; install your own key first, docs/keys.md). Prints fpv's JSON;
exit status 1 when the board answers ok:false, 2 when it does not answer.
mode, hotspot, reset, preview and plugins are refused over the air.
"""
import json
import os
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "configurator"))
from rkfpvconf import FpvdWfb, TransportError  # noqa: E402


def main():
    if len(sys.argv) < 2 or sys.argv[1] in ("-h", "--help"):
        print(__doc__.strip())
        return 0
    try:
        r = FpvdWfb().fpv(sys.argv[1:])
    except TransportError as e:
        print(f"fpv_air: {e}", file=sys.stderr)
        return 2
    print(json.dumps(r, indent=1, ensure_ascii=False))
    return 0 if r.get("ok") else 1


if __name__ == "__main__":
    sys.exit(main())
