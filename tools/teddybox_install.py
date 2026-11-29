#!/usr/bin/env python3
"""
First install of TeddyBox, checked against the box's own flash backup.

  teddybox_install.py <backup.bin> <teddybox-vX.Y.Z.bin> [--port PORT] [--write]
  teddybox_install.py <backup.bin> --boot ota_N [--port PORT] [--write]

Reads the backup (esptool.py read_flash 0x0 0x800000 backup.bin), finds
the slot TeddyBox may go into and prints the esptool command for it; with
--write it runs that command after asking. It stops, without writing
anything, if anything is unclear:

  - the partition table is not the expected one (three OTA app slots,
    otadata at 0x16f000, NVS, assets)
  - the slot of the original EU firmware (toniebox-esp32-eu) cannot be
    told for sure, or there is none
  - no single slot is free: a slot is free if it is empty or invalid,
    holds TeddyBox, or is the one NVS TB_OTA/FREE names; never the EU app,
    the PD app, or the slot that boots now (unless that is TeddyBox)
  - the TeddyBox image is not an ESP32-S3 app named teddybox, or does not
    fit the slot

--boot only switches the boot selection to a slot that already holds a
complete TeddyBox or original EU image (checksum and SHA-256 checked in the
backup), e.g. back to TeddyBox after "start original firmware"; no app is
written.

Only the chosen slot and the 8 KiB boot selection (otadata) are written.
Bootloader, partition table, NVS, certificates and the original apps stay
as they are. Back to the original firmware: see README "Install".
"""
import argparse
import os
import shutil
import struct
import subprocess
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import make_otadata  # noqa: E402

PT_OFFSETS = (0x9000, 0x8000)  # the Toniebox: 0x9000
FLASH_SIZE = 0x800000
OTADATA_OFFSET = make_otadata.OTADATA_OFFSET
APP_DESC_MAGIC = 0xABCD5432
IMAGE_MAGIC = 0xE9
CHIP_ESP32S3 = 9
OFW_EU = "toniebox-esp32-eu"
OFW_PD = "toniebox-esp32-pd"


class Stop(Exception):
    pass


def cstr(b):
    return b.split(b"\0", 1)[0].decode("ascii", "replace")


def partitions(flash):
    base = next((o for o in PT_OFFSETS if flash[o:o + 2] == b"\xaa\x50"), None)
    parts = []
    for i in range(0, 0xC00 if base is not None else 0, 32):
        e = flash[base + i:base + i + 32]
        magic, ptype, sub, off, size = struct.unpack_from("<HBBII", e)
        if magic != 0x50AA:
            break
        parts.append({"type": ptype, "sub": sub, "offset": off, "size": size, "label": cstr(e[12:28])})
    return parts


def app_desc(img):
    """(project, version, chip id) of an app image, None if there is none"""
    if len(img) < 0x120 or img[0] != IMAGE_MAGIC:
        return None
    chip = struct.unpack_from("<H", img, 12)[0]
    d = 24 + 8  # image header, first segment header
    if struct.unpack_from("<I", img, d)[0] != APP_DESC_MAGIC:
        return None
    return cstr(img[d + 0x30:d + 0x50]), cstr(img[d + 0x10:d + 0x30]), chip


def nvs_namespace(flash, part, wanted):
    """{key: value} of one NVS namespace (u8..i64 and strings), from active and full pages"""
    data = flash[part["offset"]:part["offset"] + part["size"]]
    ns_index, entries = None, []
    for p in range(0, len(data), 4096):
        page = data[p:p + 4096]
        state = struct.unpack_from("<I", page, 0)[0]
        if state not in (0xFFFFFFFE, 0xFFFFFFFC):  # active, full
            continue
        bitmap = page[32:64]
        i = 0
        while i < 126:
            st = (bitmap[i // 4] >> ((i % 4) * 2)) & 3
            e = page[64 + i * 32:64 + (i + 1) * 32]
            ns, typ, span = e[0], e[1], max(e[2], 1)
            if st == 2:  # written
                key = cstr(e[8:24])
                if ns == 0 and typ == 0x01 and key == wanted:
                    ns_index = e[24]
                entries.append((struct.unpack_from("<I", page, 4)[0], i, ns, typ, key, e, page[64 + (i + 1) * 32:64 + (i + span) * 32]))
                i += span
            else:
                i += 1
    out = {}
    if ns_index is None:
        return None
    ints = {0x01: "<B", 0x11: "<b", 0x02: "<H", 0x12: "<h", 0x04: "<I", 0x14: "<i", 0x08: "<Q", 0x18: "<q"}
    # a key written twice (an update cut off before the old entry was
    # erased): the one in the newer page counts, as in ESP-IDF
    entries.sort(key=lambda x: (x[0], x[1]))
    for _, _, ns, typ, key, e, more in entries:
        if ns != ns_index:
            continue
        if typ in ints:
            out[key] = struct.unpack_from(ints[typ], e, 24)[0]
        elif typ == 0x21:  # string
            size = struct.unpack_from("<H", e, 24)[0]
            out[key] = cstr(more[:size])
    return out


def booted_slot(flash):
    entries = [make_otadata.read_entry(flash[OTADATA_OFFSET + i * 0x1000:OTADATA_OFFSET + (i + 1) * 0x1000]) for i in range(2)]
    valid = [seq for seq, _, ok in entries if ok]
    return (max(valid) - 1) % make_otadata.OTA_SLOTS if valid else None


def slot_of(value, slots):
    """NVS slot names: "ota_1", 1, or a partition address"""
    if isinstance(value, int):
        if value in range(len(slots)):
            return value
        for i, s in enumerate(slots):
            if s["offset"] == value:
                return i
        return None
    v = str(value).strip().lower()
    for i, s in enumerate(slots):
        if v in (s["label"].lower(), "ota_%d" % i, str(i), "0x%x" % s["offset"]):
            return i
    return None


def verify_image(b, o=0, size=None):
    """None if the ESP app image at o is complete (segments, checksum, appended
    SHA-256, as the bootloader checks it), otherwise the reason"""
    import hashlib

    size = len(b) - o if size is None else size
    end = o + size
    if size < 32 or b[o] != 0xE9:
        return "no app image"
    segs = b[o + 1]
    if not 1 <= segs <= 16:
        return "bad segment count"
    p, x = o + 24, 0xEF
    for _ in range(segs):
        if p + 8 > end:
            return "cut off"
        n = struct.unpack_from("<I", b, p + 4)[0]
        p += 8
        if p + n > end:
            return "cut off"
        for c in b[p:p + n]:
            x ^= c
        p += n
    while (p - o + 1) % 16:
        p += 1
    if p >= end:
        return "cut off"
    if b[p] != x:
        return "checksum wrong"
    p += 1
    if b[o + 23] == 1:
        if p + 32 > end:
            return "cut off"
        if hashlib.sha256(b[o:p]).digest() != b[p:p + 32]:
            return "SHA-256 wrong"
    return None


def boot_choices(flash):
    """[(slot, project, version, reason or None)] for slots that may be booted
    without writing an app: complete TeddyBox or original EU images"""
    slots = sorted([p for p in partitions(flash) if p["type"] == 0 and 0x10 <= p["sub"] <= 0x12], key=lambda p: p["sub"])
    if len(slots) != 3:
        raise Stop("unexpected partition table: not three OTA app slots ota_0..ota_2")
    out = []
    for i, s in enumerate(slots):
        d = app_desc(flash[s["offset"]:s["offset"] + 0x200])
        why = "empty" if not d else "not offered" if d[0] not in ("teddybox", OFW_EU) else verify_image(flash, s["offset"], s["size"])
        out.append((i, d[0] if d else "", d[1] if d else "", why))
    return out


def plan(flash, tb):
    if len(flash) != FLASH_SIZE:
        raise Stop("the backup has %d bytes, expected 8 MB (esptool.py read_flash 0x0 0x800000 backup.bin)" % len(flash))
    parts = partitions(flash)
    slots = sorted([p for p in parts if p["type"] == 0 and 0x10 <= p["sub"] <= 0x12], key=lambda p: p["sub"])
    otadata = [p for p in parts if p["type"] == 1 and p["sub"] == 0]
    nvs = [p for p in parts if p["type"] == 1 and p["sub"] == 2]
    if len(slots) != 3 or [p["sub"] for p in slots] != [0x10, 0x11, 0x12]:
        raise Stop("unexpected partition table: not three OTA app slots ota_0..ota_2")
    if not otadata or otadata[0]["offset"] != OTADATA_OFFSET:
        raise Stop("unexpected partition table: otadata is not at 0x%x" % OTADATA_OFFSET)
    if not nvs:
        raise Stop("unexpected partition table: no NVS partition")

    print("Slots in the backup:")
    descs = []
    for i, s in enumerate(slots):
        d = app_desc(flash[s["offset"]:s["offset"] + 0x200])
        descs.append(d)
        print("  ota_%d @0x%06x (%d KB): %s" % (i, s["offset"], s["size"] // 1024, "%s %s" % (d[0], d[1]) if d else "empty/invalid"))
    boot = booted_slot(flash)
    print("  boots now: %s" % ("ota_%d" % boot if boot is not None else "unknown (factory/none)"))

    tbota = nvs_namespace(flash, nvs[0], "TB_OTA") or {}
    roles = {k: tbota[k] for k in ("EU", "PD", "FREE") if k in tbota}
    print("  NVS TB_OTA: %s" % (", ".join("%s=%s" % kv for kv in roles.items()) or "not found"))

    eu = [i for i, d in enumerate(descs) if d and d[0] == OFW_EU]
    eu_nvs = slot_of(roles["EU"], slots) if "EU" in roles else None
    stale = False
    if eu_nvs is not None and eu_nvs not in eu and len(eu) == 1 and descs[eu_nvs] and descs[eu_nvs][0] == "teddybox":
        # TeddyBox was written over the slot NVS still calls EU; the original firmware is in exactly one other slot
        print("  NVS is out of date (ota_%d holds TeddyBox); the original EU firmware is in ota_%d" % (eu_nvs, eu[0]))
        stale = True
        eu_slot = eu[0]
    elif eu_nvs is not None:
        if eu_nvs not in eu:
            raise Stop("NVS names ota_%d as the EU app, but it does not hold %s" % (eu_nvs, OFW_EU))
        eu_slot = eu_nvs
    elif len(eu) == 1:
        eu_slot = eu[0]
    elif boot in eu:
        eu_slot = boot
    else:
        raise Stop("cannot tell for sure which slot holds the original EU firmware (%s)" % (", ".join("ota_%d" % i for i in eu) or "none found"))

    free_nvs = slot_of(roles["FREE"], slots) if "FREE" in roles and not stale else None
    if free_nvs is not None and free_nvs == eu_slot:
        raise Stop("NVS names ota_%d both as the EU app and as free" % eu_slot)
    candidates = []
    for i, d in enumerate(descs):
        if i == eu_slot:
            continue
        if i == boot and not (d and d[0] == "teddybox"):
            continue  # what boots now, unless it is TeddyBox (installed again)
        if d and d[0] == OFW_PD:
            continue  # the PD app only with consent, on the setup page
        if d is None or d[0] == "teddybox" or i == free_nvs:
            candidates.append(i)
    if boot in candidates and descs[boot] and descs[boot][0] == "teddybox":
        candidates = [boot]  # installed again over the TeddyBox that runs now
    if len(candidates) > 1 and all(descs[i] and descs[i][0] == "teddybox" for i in candidates):
        # only TeddyBox copies left besides the original (e.g. after "start original firmware"): any of them is safe
        candidates = [free_nvs] if free_nvs in candidates else candidates[:1]
    if len(candidates) != 1:
        raise Stop("no single slot that is safe to write (candidates: %s)" % (", ".join("ota_%d" % i for i in candidates) or "none"))
    target = candidates[0]

    d = app_desc(tb[:0x200])
    if not d or d[0] != "teddybox":
        raise Stop("the TeddyBox file is not a TeddyBox app image")
    bad = verify_image(tb)
    if bad:
        raise Stop("the TeddyBox file is damaged or incomplete (%s); download it again" % bad)
    if d[2] != CHIP_ESP32S3:
        raise Stop("the TeddyBox file is not built for the ESP32-S3 (chip id %d)" % d[2])
    if len(tb) > slots[target]["size"]:
        raise Stop("the TeddyBox file (%d KB) does not fit ota_%d (%d KB)" % (len(tb) // 1024, target, slots[target]["size"] // 1024))
    print("TeddyBox %s goes into ota_%d @0x%06x; the original EU firmware stays in ota_%d." % (d[1], target, slots[target]["offset"], eu_slot))
    return target, slots[target]["offset"]


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("backup")
    ap.add_argument("teddybox", nargs="?")
    ap.add_argument("--boot", metavar="ota_N", help="only switch the boot selection to this slot")
    ap.add_argument("--port", help="serial port for esptool")
    ap.add_argument("--write", action="store_true", help="run esptool after asking")
    a = ap.parse_args()
    if bool(a.teddybox) == bool(a.boot):
        ap.error("give either the TeddyBox file or --boot ota_N")
    flash = open(a.backup, "rb").read()
    esptool = shutil.which("esptool.py") or shutil.which("esptool") or "esptool.py"
    out = os.path.join(os.path.dirname(os.path.abspath(a.backup)), "otadata_teddybox.bin")
    if a.boot:
        try:
            if len(flash) != FLASH_SIZE:
                raise Stop("the backup has %d bytes, expected 8 MB" % len(flash))
            choices = boot_choices(flash)
            boot = booted_slot(flash)
            print("Slots in the backup:")
            for i, proj, ver, why in choices:
                print("  ota_%d: %s%s%s" % (i, "%s %s" % (proj, ver) if proj else "empty", " (boots now)" if i == boot else "",
                                           "" if not why else " - not bootable here: %s" % why))
            m = __import__("re").fullmatch(r"(?:ota_)?([0-2])", a.boot.strip().lower())
            slot = int(m.group(1)) if m else None
            if slot is None:
                raise Stop("unknown slot %s (ota_0, ota_1 or ota_2)" % a.boot)
            if choices[slot][3]:
                raise Stop("ota_%d cannot be booted: %s" % (slot, choices[slot][3]))
        except Stop as e:
            sys.exit("STOP, nothing written: %s" % e)
        sys.argv = ["make_otadata.py", a.backup, str(slot), out]
        make_otadata.main()
        cmd = [esptool] + (["--port", a.port] if a.port else []) + ["--chip", "esp32s3", "-b", "460800", "write_flash",
                                                                    "0x%x" % OTADATA_OFFSET, out]
        print("\nCommand (boot selection only):\n  " + " ".join(cmd))
        if not a.write:
            print("(run it yourself, or start this script again with --write)")
            return
        if input("Write now? Type yes: ").strip().lower() != "yes":
            sys.exit("nothing written")
        sys.exit(subprocess.call(cmd))
    tb = open(a.teddybox, "rb").read()
    try:
        slot, offset = plan(flash, tb)
    except Stop as e:
        sys.exit("STOP, nothing written: %s" % e)

    sys.argv = ["make_otadata.py", a.backup, str(slot), out]
    make_otadata.main()
    cmd = [esptool] + (["--port", a.port] if a.port else []) + ["--chip", "esp32s3", "-b", "460800", "write_flash",
                                                                "0x%x" % offset, a.teddybox, "0x%x" % OTADATA_OFFSET, out]
    print("\nCommand:\n  " + " ".join(cmd))
    if not a.write:
        print("(run it yourself, or start this script again with --write)")
        return
    if input("Write now? Type yes: ").strip().lower() != "yes":
        sys.exit("nothing written")
    sys.exit(subprocess.call(cmd))


if __name__ == "__main__":
    main()
