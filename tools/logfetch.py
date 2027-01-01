#!/usr/bin/env python3
"""Download the SD card log from a TeddyBox (debug build) over the home
network and check it with logcheck.py.

The log is served by the setup page, so the box must be in setup mode:
hold the big ear while switching it on. With --watch the script waits for
that and fetches the log every time the box appears.

    tools/logfetch.py teddybox-5c9c.local            # fetch once
    tools/logfetch.py teddybox-5c9c.local --delete   # fetch, then empty the log on the box
    tools/logfetch.py teddybox-5c9c.local --watch    # wait for setup mode, fetch each time

Files go to ./teddybox-logs/ (or --dir): teddybox_log_<date>.txt and
teddybox_log_<date>.md (the check). Nothing is sent anywhere else.
"""
import argparse
import datetime
import json
import os
import subprocess
import sys
import time
import urllib.error
import urllib.request

HERE = os.path.dirname(os.path.abspath(__file__))


def get(url, timeout=10, data=None):
    req = urllib.request.Request(url, data=data, method="POST" if data is not None else "GET")
    with urllib.request.urlopen(req, timeout=timeout) as r:
        return r.read()


def reachable(host):
    try:
        info = json.loads(get("http://%s/api/log/info" % host, timeout=3))
        return info
    except (urllib.error.URLError, OSError, ValueError):
        return None


def fetch(host, outdir, delete):
    info = reachable(host)
    if info is None:
        print("%s: no setup page (box off, not in setup mode, or a release build without the log)" % host)
        return None
    if not info.get("size"):
        print("%s: the log is empty" % host)
        return None
    data = get("http://%s/api/log" % host, timeout=120)
    os.makedirs(outdir, exist_ok=True)
    stamp = datetime.datetime.now().strftime("%Y-%m-%d_%H%M%S")
    path = os.path.join(outdir, "teddybox_log_%s.txt" % stamp)
    with open(path, "wb") as f:
        f.write(data)
    print("saved %s (%d KB)" % (path, len(data) // 1024))
    if delete:
        if len(data) >= info["size"]:
            try:
                ok = json.loads(get("http://%s/api/log/delete" % host, data=b"")).get("ok")
            except urllib.error.HTTPError as e:  # setup started from afar: needs the small ear
                print("refused by the box (%d)" % e.code)
                ok = False
            print("log on the box %s" % ("emptied" if ok else "NOT emptied"))
        else:
            print("not emptied: received less than the box reported")
    report = path[:-4] + ".md"
    with open(report, "w", encoding="utf-8") as f:
        rc = subprocess.call([sys.executable, os.path.join(HERE, "logcheck.py"), path], stdout=f)
    print("check: %s (%s)" % (report, {0: "no findings", 1: "warnings", 2: "errors"}.get(rc, rc)))
    return path


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("host", help="the box, e.g. teddybox-5c9c.local or its IP")
    ap.add_argument("--dir", default="teddybox-logs")
    ap.add_argument("--delete", action="store_true", help="empty the log on the box after a complete download")
    ap.add_argument("--watch", action="store_true", help="wait for setup mode and fetch every time")
    a = ap.parse_args()
    if not a.watch:
        return 0 if fetch(a.host, a.dir, a.delete) else 1
    print("waiting for %s in setup mode (Ctrl+C to stop)" % a.host)
    seen = False
    while True:
        up = reachable(a.host) is not None
        if up and not seen:
            fetch(a.host, a.dir, a.delete)
        seen = up
        time.sleep(15)


if __name__ == "__main__":
    try:
        sys.exit(main())
    except KeyboardInterrupt:
        sys.exit(0)
