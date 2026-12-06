#!/usr/bin/env python3
"""Every LED state the firmware asks for must exist.

ledman_change("x") looks "x" up in the mapping of the current system state
(ledman.c stateMappings) and then in the patterns (states[]); a name that is
in neither shows nothing at all ("failed" mapped to a missing "blink red"
did that for a long time). Checks all mappings and all ledman_change()
calls in teddybox/main."""
import glob
import os
import re
import sys

MAIN = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../teddybox/main")
src = open(os.path.join(MAIN, "ledman.c")).read()
patterns = set(re.findall(r'\.name = "([^"]+)"', src))
maps = src[src.index("stateMappings"):]
pairs = re.findall(r'\{"([^"]+)", "([^"]+)"\}', maps)
requested = {a for a, _ in pairs}
macros = dict(re.findall(r'#define (\w+) "([^"]+)"', "".join(open(f).read() for f in glob.glob(os.path.join(MAIN, "*.h")))))
fails = []
for a, b in pairs:
    if b not in patterns:
        fails.append("mapping %s -> %s: no such pattern" % (a, b))
for f in glob.glob(os.path.join(MAIN, "*.c")):
    for m in re.finditer(r'ledman_change\(("([^"]+)"|(\w+))\)', open(f).read()):
        name = m.group(2) or macros.get(m.group(3))
        if name is None:
            continue  # a variable: not checkable here
        if name not in requested and name not in patterns:
            fails.append("%s: ledman_change(\"%s\") shows nothing" % (os.path.basename(f), name))
for x in fails:
    print("FAIL", x)
print("ledman: %d patterns, %d mappings, %s" % (len(patterns), len(pairs), "all ok" if not fails else "%d FAILED" % len(fails)))
sys.exit(1 if fails else 0)
