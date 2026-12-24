#!/usr/bin/env python3
"""tools/logcheck.py and tools/logfetch.py against a synthetic log and a
fake box (local HTTP server). Run: python3 tests/tools/test_tools.py"""
import http.server
import json
import os
import subprocess
import sys
import tempfile
import threading

ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
TOOLS = os.path.join(ROOT, "tools")

LOG = """--- 2026-12-15 18:00:00, 700 ms since start
I (473) [TB]: Wake cause: power on / reset
=== TeddyBox v0.7.7-beta.7 start, reset reason 3 ===
I (1075) WiFi: Slot 1: 'MyHomeNet'
I (3985) WiFi: IP Address: 192.168.1.50
I (1225) [NFC]: Tag entered: E00403500EEA5646
I (5000) MEM: playback running: free 40000 (min 35000) largest 31744
E (8136) Dynamic Impl: alloc(4437 bytes) failed
E (8141) esp-tls-mbedtls: mbedtls_ssl_handshake returned -0x2700
I (9000) MEM: after TLS: free 12788 (min 900) largest 1664
W (12096) [PB]: Audio gap near 8:24: decoder late 0 x (longest 0 ms), output late 1 x (longest 630 ms); at the first: i2s blocked
I (20000) Cloud: [CDL] HTTP 206 received, partial content
I (30000) Cloud: [CDL] End transfer, 100/100 received
I (40000) [TB]: Power off requested
--- 2026-12-15 18:05:00, 900 ms since start
I (491) [TB]: Wake cause: wake line
I (491) [TB]: Last power off: SD card unmounted
=== TeddyBox v0.7.7-beta.7 start, reset reason 8 ===
I (1406) [NFC]: Tag entered: E00403500EEA50F3
I (5000) MEM: status: free 60000 (min 50000) largest 31744
I (9000) [TB]: Power off requested
--- 2026-12-15 18:10:00, 900 ms since start
I (491) [TB]: Wake cause: wake line
I (491) [TB]: Last power off: SD card unmount FAILED
=== TeddyBox v0.7.7-beta.7 start, reset reason 4 ===
"""

# a nightly wake that then showed the charging light for 21 h; the stamp is
# followed by a cut line; a stack line cut and joined with the next line
LOG2 = """--- 2026-12-16 22:26:02, 924 ms since start
I (485) [TB]: Wake cause: timer (nightly update)
=== TeddyBox v0.7.7-beta.7 start, reset reason 8 ===
I (1260) [TB]: Nightly update
I (7940) Maint: Next update 17.12. 22:14
--- 2026-12-17 20:08:09, 77981760 ms since start
--- about 2621 bytes of log lost (RAM buffer full or little stack in the logging task)
Charge: Charging 468 min: battery 4682 mV, station 4986 mV
I (18736485) Charge: Charging 486 min: battery 4682 mV, station 4984 mV
I (77981485) Charge: Charged for 1487 min
I (77981485) [TB]: Wake cause: timer (nightly update)
=== TeddyBox v0.7.7-beta.7 start, reset reason 8 ===
I (77990000) MEM: stack unused: main 1688, IDLE0 752, [TB] Playback 15I (77991000) [PB]: Set target chapter 1
I (77991430) [TB]: Restarting into setup mode (Home Assistant)
"""

fails = 0


def check(what, ok):
    global fails
    print("  %s %s" % ("ok  " if ok else "FAIL", what))
    fails += not ok


def run(*args):
    p = subprocess.run([sys.executable] + list(args), capture_output=True, text=True)
    return p.returncode, p.stdout


with tempfile.TemporaryDirectory() as tmp:
    log = os.path.join(tmp, "log.txt")
    with open(log, "w") as f:
        f.write(LOG)

    rc, out = run(os.path.join(TOOLS, "logcheck.py"), log)
    check("errors give exit code 2", rc == 2)
    check("three starts", "3 start(s)" in out)
    check("allocation failure reported", "memory allocation failed" in out)
    check("heap minimum below 1 KB is an error", "heap minimum 900 bytes" in out)
    check("TLS failure counted", "-0x2700 ×1" in out)
    check("long audio gap reported", "audio gap of 630 ms" in out)
    check("unclean power off reported", "power off not clean: SD card unmount FAILED" in out)
    check("clean power off counted", "| 2 / 1 |" in out)
    check("panic reset reported", "reset reason 4 (panic)" in out)
    check("NFC reads per figure", "2 / 0 (2 figure(s))" in out)
    check("download counters", "| 1 / 0 / 1 |" in out)
    check("no WiFi name in the report", "MyHomeNet" not in out)
    check("no IP address in the report", "192.168" not in out)

    rc, out = run(os.path.join(TOOLS, "logcheck.py"), "--json", log)
    j = json.loads(out)
    check("JSON verdict", j["verdict"] == "error" and len(j["sessions"]) == 3)

    clean = os.path.join(tmp, "clean.txt")
    with open(clean, "w") as f:
        f.write("=== TeddyBox v0.7.7 start, reset reason 3 ===\nI (5000) MEM: status: free 60000 (min 50000) largest 31744\n")
    rc, out = run(os.path.join(TOOLS, "logcheck.py"), clean)
    check("clean log gives exit code 0", rc == 0 and "no findings" in out)

    log2 = os.path.join(tmp, "log2.txt")
    with open(log2, "w") as f:
        f.write(LOG2)
    rc, out = run(os.path.join(TOOLS, "logcheck.py"), log2)
    check("start time from the stamp's own ms (cut line after it)", "| 2026-12-17 20:08:09 |" in out)
    check("runtime stops at the power off line", "| 7 s |" in out)
    check("runtime counted from the start, not from the wake", "| 9 s |" in out)
    check("cut stack line: no bogus stack finding", "Set target chapter" not in out and "Playback: 15" not in out)

    # a fake box with the setup page's log API
    state = {"log": LOG.encode(), "deleted": False}

    class Box(http.server.BaseHTTPRequestHandler):
        def log_message(self, *a):
            pass

        def do_GET(self):
            if self.path == "/api/log/info":
                body = json.dumps({"size": len(state["log"]), "writing": True}).encode()
            elif self.path == "/api/log":
                body = state["log"]
            else:
                self.send_error(404)
                return
            self.send_response(200)
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            if self.path == "/api/log/delete":
                state["deleted"] = True
                state["log"] = b""
                self.send_response(200)
                self.end_headers()
                self.wfile.write(b'{"ok":true}')

    srv = http.server.HTTPServer(("127.0.0.1", 0), Box)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    host = "127.0.0.1:%d" % srv.server_port
    outdir = os.path.join(tmp, "logs")
    rc, out = run(os.path.join(TOOLS, "logfetch.py"), host, "--dir", outdir, "--delete")
    files = sorted(os.listdir(outdir)) if os.path.isdir(outdir) else []
    check("fetch saves the log and the check", rc == 0 and len(files) == 2)
    check("fetched log is complete", files and open(os.path.join(outdir, files[1]), "rb").read() == LOG.encode())
    check("log on the box emptied after the download", state["deleted"])
    check("check written next to it", files and "Log check" in open(os.path.join(outdir, files[0])).read())
    rc, out = run(os.path.join(TOOLS, "logfetch.py"), host, "--dir", outdir)
    check("empty log: nothing saved", rc == 1 and "empty" in out)
    srv.shutdown()
    rc, out = run(os.path.join(TOOLS, "logfetch.py"), "127.0.0.1:1", "--dir", outdir)
    check("box not reachable: clear message", rc == 1 and "no setup page" in out)

print("FAILED" if fails else "all ok")
sys.exit(1 if fails else 0)
