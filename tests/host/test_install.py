#!/usr/bin/env python3
"""tools/teddybox_install.py against made-up flash images (no box data):
the right slot in the layouts seen on boxes, a stop wherever it is unclear."""
import os
import shutil
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools"))
import make_otadata  # noqa: E402
import teddybox_install as ti  # noqa: E402

from install_images import app, flash  # noqa: E402

fails = 0


def check(name, fl, tb, want):
    global fails
    import io
    import contextlib

    with contextlib.redirect_stdout(io.StringIO()):
        try:
            got = ti.plan(fl, tb)[0]
        except ti.Stop as e:
            got = "STOP"
            why = str(e)
    ok = got == want
    js = run_js(fl, tb, got)
    ok = ok and js == str(got)
    fails += not ok
    print("%s %s: %s%s" % ("ok  " if ok else "FAIL", name, "ota_%d" % got if got != "STOP" else "stop",
                           "" if ok else " (want %s, plugin %s)" % (want, js)))


def run_js(fl, tb, slot):
    """the plugin's install_plan.js on the same images; its otadata must equal make_otadata.py's"""
    import subprocess
    import tempfile

    if not shutil.which("node"):
        return str(slot)
    d = tempfile.mkdtemp()
    fp, tp, op = os.path.join(d, "f.bin"), os.path.join(d, "t.bin"), os.path.join(d, "o.bin")
    open(fp, "wb").write(fl)
    open(tp, "wb").write(tb)
    args = ["node", os.path.join(os.path.dirname(os.path.abspath(__file__)), "install_plan_cli.mjs"), fp, tp]
    if slot != "STOP":
        import io
        import contextlib

        with contextlib.redirect_stdout(io.StringIO()):
            sys.argv = ["make_otadata.py", fp, str(slot), op]
            make_otadata.main()
        args.append(op)
    out = subprocess.run(args, capture_output=True, text=True).stdout.strip()
    shutil.rmtree(d)
    return out


PD, EU, OLD_EU = app("toniebox-esp32-pd"), app("toniebox-esp32-eu", "v5.235.0"), app("toniebox-esp32-eu", "v5.226.0")
TB = app("teddybox", "v0.8.0")
roles = {"EU": "ota_2", "PD": "ota_0", "FREE": "ota_1"}

check("original layout, old EU copy in ota_1", flash([PD, OLD_EU, EU], 2, roles), TB, 1)
check("original layout, ota_1 empty", flash([PD, None, EU], 2, roles), TB, 1)
check("no NVS roles, ota_1 empty", flash([PD, None, EU], 2), TB, 1)
check("EU moved to ota_1, NVS says so", flash([PD, EU, OLD_EU], 1, {"EU": "ota_1", "PD": "ota_0", "FREE": "ota_2"}), TB, 2)
check("EU in ota_1, old copy in ota_2, no NVS: unclear", flash([PD, EU, OLD_EU], 1), TB, "STOP")
check("NVS names an EU slot without EU app", flash([PD, None, None], 2, roles), TB, "STOP")
check("two EU copies, neither boots, no NVS", flash([PD, EU, EU], 0), TB, "STOP")
check("TeddyBox installed and booting: again into its slot", flash([PD, app("teddybox", "v0.7.4"), EU], 1, roles), TB, 1)
check("TeddyBox booting in ota_0 after updates: there again", flash([app("teddybox", "v0.7.4"), None, EU], 0, roles), TB, 0)
check("TeddyBox in ota_0 not booting, ota_1 FREE: unclear", flash([app("teddybox", "v0.7.4"), None, EU], 2, roles), TB, "STOP")
check("stale EU entry in an older NVS page: the newer counts", flash([PD, OLD_EU, EU], 2, roles, stale={"EU": "ota_1"}), TB, 1)
tbr = {"EU": "ota_1", "PD": "ota_0", "FREE": "ota_2"}
TB5, TB6 = app("teddybox", "v0.7.4-5"), app("teddybox", "v0.7.4-6")
check("NVS out of date: EU slot holds TeddyBox, EU only in ota_2", flash([TB5, TB6, EU], 1, tbr), TB, 1)
check("NVS out of date, TeddyBox booting in ota_0", flash([TB5, TB6, EU], 0, tbr), TB, 0)
check("NVS out of date, EU in two slots: unclear", flash([EU, TB6, EU], 1, tbr), TB, "STOP")
check("NVS EU slot holds PD app, not TeddyBox: stop", flash([TB5, PD, EU], 0, tbr), TB, "STOP")
check("original firmware started from TeddyBox, two TeddyBox copies", flash([TB5, TB6, EU], 2, tbr), TB, 0)
check("same, NVS FREE names a TeddyBox slot", flash([TB5, TB6, EU], 2, roles), TB, 1)
check("original firmware started, one TeddyBox copy, PD kept", flash([PD, TB6, EU], 2, roles), TB, 1)
check("TeddyBox and an empty slot besides the original: unclear", flash([TB5, None, EU], 2), TB, "STOP")
check("NVS names one slot EU and FREE", flash([PD, EU, None], 1, {"EU": "ota_1", "FREE": "ota_1"}), TB, "STOP")
check("no partition table", flash([PD, None, EU], 2, roles, table=False), TB, "STOP")
check("image for another chip", flash([PD, None, EU], 2, roles), app("teddybox", chip=0), "STOP")
check("not a TeddyBox image", flash([PD, None, EU], 2, roles), app("other"), "STOP")
check("image too big", flash([PD, None, EU], 2, roles), TB + b"\0" * 0x220000, "STOP")
check("backup too short", flash([PD, None, EU], 2, roles)[:0x400000], TB, "STOP")



def check_boot(name, fl, want):
    """boot_choices() and the plugin's bootChoices() on the same image"""
    global fails
    import subprocess
    import tempfile

    try:
        got = " ".join("%d:%s" % (i, why or "ok") for i, _, _, why in ti.boot_choices(fl))
    except ti.Stop:
        got = "STOP"
    js = got
    if shutil.which("node"):
        d = tempfile.mkdtemp()
        fp = os.path.join(d, "f.bin")
        open(fp, "wb").write(fl)
        js = subprocess.run(["node", os.path.join(os.path.dirname(os.path.abspath(__file__)), "boot_choices_cli.mjs"), fp],
                            capture_output=True, text=True).stdout.strip()
        shutil.rmtree(d)
    ok = got == want and js == want
    fails += not ok
    print("%s boot: %s: %s%s" % ("ok  " if ok else "FAIL", name, got, "" if ok else " (want %s, plugin %s)" % (want, js)))


check_boot("after start original firmware", flash([TB5, TB6, EU], 2, tbr), "0:ok 1:ok 2:ok")
check_boot("PD app is not offered, empty slot", flash([PD, None, EU], 2, roles), "0:not offered 1:empty 2:ok")
check_boot("half-written TeddyBox is refused", flash([PD, app("teddybox", broken=True), EU], 2, roles), "0:not offered 1:checksum wrong 2:ok")
check_boot("no partition table", flash([PD, None, EU], 2, roles, table=False), "STOP")
check("damaged TeddyBox file", flash([PD, None, EU], 2, roles), app("teddybox", broken=True), "STOP")

print("install: %s" % ("all tests ok" if not fails else "%d FAILED" % fails))
sys.exit(1 if fails else 0)
