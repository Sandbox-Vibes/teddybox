#!/usr/bin/env python3
"""tools/teddybox_install.py against made-up flash images (no box data):
the right slot in the layouts seen on boxes, a stop wherever it is unclear."""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools"))
import make_otadata  # noqa: E402
import teddybox_install as ti  # noqa: E402

SLOT = [0x180000, 0x3A0000, 0x5C0000]
fails = 0


def pt_entry(ptype, sub, off, size, label):
    return struct.pack("<HBBII16sI", 0x50AA, ptype, sub, off, size, label.encode(), 0)


def app(project, version="v1", chip=9, size=0x200):
    img = bytearray(size)
    img[0] = 0xE9
    img[1] = 1
    struct.pack_into("<H", img, 12, chip)
    d = 32
    struct.pack_into("<I", img, d, 0xABCD5432)
    img[d + 0x10:d + 0x10 + len(version)] = version.encode()
    img[d + 0x30:d + 0x30 + len(project)] = project.encode()
    return bytes(img)


def nvs_page(strings):
    page = bytearray(b"\xff" * 4096)
    struct.pack_into("<I", page, 0, 0xFFFFFFFE)
    bitmap = bytearray(b"\xff" * 32)
    slot = [0]

    def put(entry, n=1):
        for k in range(n):
            i = slot[0] + k
            bitmap[i // 4] &= ~(1 << ((i % 4) * 2)) & 0xFF  # 11 -> 10: written
        page[64 + slot[0] * 32:64 + (slot[0] + n) * 32] = entry
        slot[0] += n

    put(struct.pack("<BBBBI16sB7s", 0, 0x01, 1, 0xFF, 0, b"TB_OTA", 1, b"\xff" * 7))
    for key, val in strings.items():
        data = val.encode() + b"\0"
        span = 1 + (len(data) + 31) // 32
        e = struct.pack("<BBBBI16sHHI", 1, 0x21, span, 0xFF, 0, key.encode(), len(data), 0xFFFF, 0)
        put(e + data.ljust((span - 1) * 32, b"\xff"), span)
    page[32:64] = bitmap
    return bytes(page)


def flash(slots, boot, tb_ota=None, table=True):
    f = bytearray(b"\xff" * ti.FLASH_SIZE)
    if table:
        pt = pt_entry(1, 2, 0xB000, 0x5000, "nvs") + pt_entry(1, 0, 0x16F000, 0x2000, "otadata")
        for i, off in enumerate(SLOT):
            pt += pt_entry(0, 0x10 + i, off, 0x220000, "ota_%d" % i)
        pt += pt_entry(1, 0x81, 0x7E0000 - 0x1A0000, 0x1A0000, "assets")
        f[0x9000:0x9000 + len(pt)] = pt
    for i, img in enumerate(slots):
        if img:
            f[SLOT[i]:SLOT[i] + len(img)] = img
    if boot is not None:
        f[0x16F000:0x16F000 + 0x1000] = make_otadata.make_entry(boot + 1)
    if tb_ota is not None:
        f[0xB000:0xC000] = nvs_page(tb_ota)
    return bytes(f)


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
    fails += not ok
    print("%s %s: %s%s" % ("ok  " if ok else "FAIL", name, "ota_%d" % got if got != "STOP" else "stop", "" if ok else " (want %s)" % want))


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
check("NVS names one slot EU and FREE", flash([PD, EU, None], 1, {"EU": "ota_1", "FREE": "ota_1"}), TB, "STOP")
check("no partition table", flash([PD, None, EU], 2, roles, table=False), TB, "STOP")
check("image for another chip", flash([PD, None, EU], 2, roles), app("teddybox", chip=0), "STOP")
check("not a TeddyBox image", flash([PD, None, EU], 2, roles), app("other"), "STOP")
check("image too big", flash([PD, None, EU], 2, roles), TB + b"\0" * 0x220000, "STOP")
check("backup too short", flash([PD, None, EU], 2, roles)[:0x400000], TB, "STOP")

print("install: %s" % ("all tests ok" if not fails else "%d FAILED" % fails))
sys.exit(1 if fails else 0)
