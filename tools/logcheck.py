#!/usr/bin/env python3
"""Check a TeddyBox log (the SD card log of the debug build) and print a
report in Markdown, ready for a test report issue.

    tools/logcheck.py teddybox_log.txt [more logs ...] [--json]

Exit code: 0 no findings, 1 warnings only, 2 errors.

The report never repeats WiFi names, passwords or IP addresses: quoted
lines are redacted (see redact()).
"""
import argparse
import datetime
import json
import re
import sys
from collections import Counter, defaultdict

# esp_reset_reason_t
RESET = {1: "power on", 2: "external", 3: "software", 4: "panic", 5: "interrupt watchdog",
         6: "task watchdog", 7: "other watchdog", 8: "deep sleep", 9: "brownout", 10: "SDIO",
         11: "USB", 12: "JTAG", 13: "eFuse", 14: "power glitch", 15: "CPU lockup"}
BAD_RESET = {4, 5, 6, 7, 9, 14, 15}

HEAP_WARN = 4096
HEAP_ERR = 1024
STACK_WARN = 512

SEG_RE = re.compile(r"^--- (\d{4}-\d\d-\d\d \d\d:\d\d:\d\d), (\d+) ms since start")
BOOT_RE = re.compile(r"=== TeddyBox (\S+) start, reset reason (\d+) ===")
LINE_RE = re.compile(r"([IWE]) \((\d+)\) ([^:]+?): (.*)")
MIN_RE = re.compile(r"MEM: [^:]+: free (\d+) \(min (\d+)\) largest (\d+)")
STACK_RE = re.compile(r"((?:\[TB\] )?[A-Za-z_][\w ]*?) (\d+)(?:,|$)")
IP_RE = re.compile(r"\b\d{1,3}(?:\.\d{1,3}){3}\b")


def redact(line):
    """WiFi names and addresses never leave the box's log."""
    line = IP_RE.sub("x.x.x.x", line)
    if re.search(r"WiFi|wifi|Setup|SSID|ssid|Slot \d|home network", line):
        line = re.sub(r"'[^']*'", "'…'", line)
    line = re.sub(r"https?://\S+", "https://…", line)
    line = line.strip()
    return line if len(line) <= 160 else line[:157] + "…"


class Session:
    """One start of the box, from '=== TeddyBox ... start' to the next."""

    def __init__(self, version, reason, wall):
        self.version = version
        self.reason = reason
        self.wall = wall
        self.wake = ""
        self.last_power_off = ""
        self.heap_min = None
        self.heap_min_line = ""
        self.largest_min = None
        self.last_ms = 0
        self.start_ms = 0  # uptime at the banner: a wake that showed the
        # charging light for hours counts from where the firmware started
        self.power_off = False
        self.findings = []  # (level, text, line)
        self.c = Counter()
        self.nfc_uids = Counter()
        self.stack_min = {}
        # set at the power off / restart lines: what follows until the next
        # start (charging light lines of the next wake) is not runtime
        self.closed = False

    def add(self, level, text, line=""):
        self.findings.append((level, text, redact(line)))


def parse(paths):
    sessions = []
    cur = None
    pre = []  # lines before the first start line of a file (end of an earlier session)
    wall = ""
    seg = None  # [datetime of the last '---' line, its "ms since start"(, True once a start followed)]
    last_ms = None
    for path in paths:
        with open(path, encoding="utf-8", errors="replace") as f:
            for raw in f:
                line = raw.rstrip("\n")
                m = SEG_RE.match(line)
                if m:
                    wall = m.group(1)
                    # the stamp's own milliseconds: the line after it can be cut
                    # ("... bytes of log lost") and the next full one hours later
                    # (log 6: a start estimated 16 h late)
                    seg = [datetime.datetime.strptime(wall, "%Y-%m-%d %H:%M:%S"), int(m.group(2))]
                    continue
                lm = LINE_RE.search(line)
                if lm:
                    last_ms = int(lm.group(2))
                m = BOOT_RE.search(line)
                if m:
                    # the '---' stamps come once a minute: estimate the start's
                    # time from the log milliseconds since the last stamp
                    when = wall
                    if seg and len(seg) > 2:
                        # no stamp since the last start: the box wrote these
                        # without the time (e.g. charging wakes); order only
                        when = "after " + wall
                    elif seg and seg[1] is not None and last_ms is not None and last_ms >= seg[1]:
                        when = (seg[0] + datetime.timedelta(milliseconds=last_ms - seg[1])).strftime("%Y-%m-%d %H:%M:%S")
                    if seg and len(seg) == 2:
                        seg.append(True)
                    cur = Session(m.group(1), int(m.group(2)), when)
                    cur.start_ms = cur.last_ms = last_ms or 0
                    # wake cause and last power off are logged before the banner
                    for p in pre[-40:]:
                        if "Wake cause:" in p:
                            cur.wake = p.split("Wake cause:", 1)[1].strip()
                        if "Last power off:" in p:
                            cur.last_power_off = p.split("Last power off:", 1)[1].strip()
                    pre = []
                    sessions.append(cur)
                    continue
                if cur is None or _is_boot_preamble(line):
                    pre.append(line)
                    continue
                check_line(cur, line)
    return sessions


def _is_boot_preamble(line):
    m = LINE_RE.search(line)
    return bool(m and m.group(3) in ("MEM", "[TB]") and
                ("MEM: boot:" in line or "Wake cause:" in line or "Wake:" in line or "Last power off" in line))


def check_line(s, line):
    m = LINE_RE.search(line)
    if not m:
        if "Guru Meditation" in line or "abort() was called" in line or line.startswith("Backtrace:"):
            s.add("error", "crash in the live log", line)
        return
    lvl, ms, tag, msg = m.group(1), int(m.group(2)), m.group(3), m.group(4)
    if not s.closed:
        s.last_ms = max(s.last_ms, ms)
    if ("Maint: Next update" in line or "Restarting into setup mode" in line or
            "Settings saved, restarting" in line or "Switching to the original firmware" in line):
        s.closed = True
    if lvl == "E" and not tag.startswith("TB-ESP32"):
        s.c["E:" + tag] += 1

    mm = MIN_RE.search(line)
    if mm and "boot:" not in line:
        mn, largest = int(mm.group(2)), int(mm.group(3))
        if s.heap_min is None or mn < s.heap_min:
            s.heap_min, s.heap_min_line = mn, line
        if s.largest_min is None or largest < s.largest_min:
            s.largest_min = largest
    if "stack unused:" in msg:
        # long stack lines are cut by the SD log and the next line follows
        # on the same line ("... [TB] Playback 15I (9374936) [PB]: Set target
        # chapter 1"): only up to where the next log line starts
        tail = re.split(r"[IWEDV] \(\d+\)", msg.split("stack unused:", 1)[1])[0]
        cut = tail != msg.split("stack unused:", 1)[1]
        pairs = STACK_RE.findall(tail)
        if cut and pairs:
            pairs = pairs[:-1]  # the last number may be cut off too
        for name, val in pairs:
            name = name.strip()
            v = int(val)
            if name and (name not in s.stack_min or v < s.stack_min[name]):
                s.stack_min[name] = v

    if re.search(r"alloc\(\d+ bytes\) failed", msg):
        s.c["alloc failed"] += 1
        s.add("error", "memory allocation failed", line)
    mt = re.search(r"returned \[?(-0x[0-9A-Fa-f]+)", msg)
    if mt:
        s.c["TLS " + mt.group(1)] += 1
    if "Power off requested" in msg:
        s.power_off = True
        s.c["power off"] += 1
    if "Tag entered:" in msg:
        s.c["nfc read"] += 1
        s.nfc_uids[msg.split("Tag entered:", 1)[1].strip()] += 1
    if "Tag disappeared" in msg:
        s.c["nfc removed"] += 1
    if "Rx failed" in msg:
        # beta.4: at most one line in 10 s, with a count
        n = re.search(r"\((\d+) since the last line\)", msg)
        s.c["nfc rx failed"] += int(n.group(1)) if n else 1
    if "Answers collide" in msg:
        s.c["nfc collision"] += 1
    if "Could not read tag memory" in msg:
        s.c["nfc read error"] += 1
    if "Audio gap near" in msg:
        s.c["audio gap"] += 1
        lat = [int(x) for x in re.findall(r"longest (\d+) ms", msg)]
        if lat and max(lat) >= 500:
            s.add("warn", "audio gap of %d ms" % max(lat), line)
    if "DAC overflow" in msg:
        s.c["dac overflow"] += 1
    if "HTTP 206" in msg:
        s.c["download resumed"] += 1
    if "[CDL] End transfer" in msg:
        mt = re.search(r"(\d+)/(\d+) received", msg)
        if mt and mt.group(1) == mt.group(2):
            s.c["download complete"] += 1
        else:
            s.c["download interrupted"] += 1
    if "Connection lost at" in msg:
        s.c["download connection lost"] += 1
    if "Audio hash OK" in msg:
        s.c["hash ok"] += 1
    if "Audio hash MISMATCH" in msg:
        s.add("error", "damaged TAF file", line)
    if "Pipeline did not start" in msg or "Error creating task" in msg:
        s.add("error", "playback could not start", line)
    if "unmount FAILED" in msg:
        s.add("error", "SD card not unmounted at power off", line)
    if "Playback still running after" in msg:
        s.add("warn", "playback did not stop in time at power off", line)
    if "Voltage drop while playing" in msg:
        s.c["sag measured"] += 1
    if re.search(r"Battery: .* -> (low|critical)", line) or "Low at start" in msg:
        s.c["battery low/critical"] += 1
    if "RTC memory corrupted" in msg:
        s.c["rtc reinit"] += 1
    if "WiFi: IP Address" in line:
        s.c["wifi connected"] += 1
    if "Disconnected" in msg and "WiFi" in tag:
        s.c["wifi lost"] += 1
    if "Last crash" in msg:
        s.add("error", "crash recorded", line)
    if "task_wdt" in line or "Task watchdog" in line:
        s.add("error", "task watchdog", line)


def finish(sessions):
    for i, s in enumerate(sessions):
        if s.reason in BAD_RESET:
            s.add("error", "reset reason %d (%s)" % (s.reason, RESET.get(s.reason, "?")))
        if s.heap_min is not None:
            if s.heap_min < HEAP_ERR:
                s.add("error", "heap minimum %d bytes" % s.heap_min, s.heap_min_line)
            elif s.heap_min < HEAP_WARN:
                s.add("warn", "heap minimum %d bytes" % s.heap_min, s.heap_min_line)
        for name, v in s.stack_min.items():
            if v < STACK_WARN:
                s.add("warn", "stack of %s: %d bytes unused" % (name, v))
        # a power off is clean when the next start says so
        if s.power_off and i + 1 < len(sessions):
            nxt = sessions[i + 1]
            if nxt.last_power_off and "unmounted" not in nxt.last_power_off:
                s.add("error", "power off not clean: " + nxt.last_power_off)
            elif "unmounted" in nxt.last_power_off:
                s.c["power off clean"] += 1
        tls = sum(v for k, v in s.c.items() if k.startswith("TLS "))
        if tls:
            s.add("warn", "%d TLS connection(s) failed (%s)" % (
                tls, ", ".join("%s ×%d" % (k[4:], v) for k, v in s.c.items() if k.startswith("TLS "))))


def verdict(sessions):
    lv = {f[0] for s in sessions for f in s.findings}
    return "error" if "error" in lv else "warn" if "warn" in lv else "ok"


def report(sessions, out):
    total = Counter()
    uids = Counter()
    for s in sessions:
        total.update(s.c)
        uids.update(s.nfc_uids)
    v = verdict(sessions)
    icon = {"ok": "✅ no findings", "warn": "⚠️ warnings", "error": "❌ errors"}[v]
    w = out.write
    w("## Log check: %s\n\n" % icon)
    versions = sorted({s.version for s in sessions})
    w("%d start(s), version(s): %s\n\n" % (len(sessions), ", ".join("`%s`" % x for x in versions)))

    w("| Start | Version | Wake | Reset | Runtime | Heap min | Largest min | Findings |\n")
    w("|---|---|---|---|---|---|---|---|\n")
    for s in sessions:
        nf = len([f for f in s.findings if f[0] != "info"])
        w("| %s | %s | %s | %s | %d s | %s | %s | %s |\n" % (
            s.wall or "?", s.version, s.wake or "?", RESET.get(s.reason, s.reason), (s.last_ms - s.start_ms) // 1000,
            s.heap_min if s.heap_min is not None else "–",
            s.largest_min if s.largest_min is not None else "–",
            nf or ""))
    w("\n")

    found = []
    for s in sessions:
        groups = {}
        for lvl, text, line in s.findings:
            g = groups.setdefault((lvl, text), [0, line])
            g[0] += 1
        found += [(s, k, v) for k, v in groups.items()]
    if found:
        w("### Findings\n\n")
        for s, (lvl, text), (n, line) in found:
            w("- %s **%s**%s (start %s)%s\n" % ("❌" if lvl == "error" else "⚠️", text,
                                                 " ×%d" % n if n > 1 else "", s.wall or "?",
                                                 "\n  `%s`" % line if line else ""))
        w("\n")

    w("### Counters\n\n")
    rows = [
        ("Power offs / clean (next start: SD card unmounted)", "%d / %d" % (
            total["power off"], total["power off clean"])),
        ("NFC reads / removals", "%d / %d (%d figure(s))" % (total["nfc read"], total["nfc removed"], len(uids))),
        ("NFC Rx failed / read errors / collisions", "%d / %d / %d" % (
            total["nfc rx failed"], total["nfc read error"], total["nfc collision"])),
        ("Downloads complete / interrupted / resumed (206)", "%d / %d / %d" % (
            total["download complete"], total["download interrupted"], total["download resumed"])),
        ("Download connection lost", total["download connection lost"]),
        ("Audio hash OK", total["hash ok"]),
        ("Audio gaps / DAC overflow", "%d / %d" % (total["audio gap"], total["dac overflow"])),
        ("Allocation failures", total["alloc failed"]),
        ("WiFi connected / lost", "%d / %d" % (total["wifi connected"], total["wifi lost"])),
        ("Battery low/critical events", total["battery low/critical"]),
    ]
    w("| | |\n|---|---|\n")
    for k, val in rows:
        w("| %s | %s |\n" % (k, val))
    errs = sorted(((k[2:], v) for k, v in total.items() if k.startswith("E:")), key=lambda x: -x[1])
    if errs:
        w("\nError lines by tag: %s\n" % ", ".join("%s ×%d" % e for e in errs[:10]))
    if uids:
        w("\nNFC reads per figure: %s\n" % ", ".join("…%s ×%d" % (u.replace(" ", "")[-4:], n)
                                                   for u, n in uids.most_common()))
    return v


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("logs", nargs="+")
    ap.add_argument("--json", action="store_true", help="machine-readable output")
    a = ap.parse_args()
    sessions = parse(a.logs)
    finish(sessions)
    if a.json:
        json.dump({"verdict": verdict(sessions), "sessions": [{
            "start": s.wall, "version": s.version, "reset": s.reason, "wake": s.wake,
            "runtime_s": (s.last_ms - s.start_ms) // 1000, "heap_min": s.heap_min, "largest_min": s.largest_min,
            "findings": [{"level": f[0], "text": f[1], "line": f[2]} for f in s.findings],
            "counters": dict(s.c)} for s in sessions]}, sys.stdout, indent=1, ensure_ascii=False)
        print()
        v = verdict(sessions)
    else:
        v = report(sessions, sys.stdout)
    return {"ok": 0, "warn": 1, "error": 2}[v]


if __name__ == "__main__":
    sys.exit(main())
