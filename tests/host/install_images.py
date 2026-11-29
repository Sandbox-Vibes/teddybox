"""made-up Toniebox flash images (no box data) for the install tests"""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../tools"))
import make_otadata  # noqa: E402

FLASH_SIZE = 0x800000

SLOT = [0x180000, 0x3A0000, 0x5C0000]


def pt_entry(ptype, sub, off, size, label):
    return struct.pack("<HBBII16sI", 0x50AA, ptype, sub, off, size, label.encode(), 0)


def app(project, version="v1", chip=9, size=0x200, broken=False):
    """a complete app image as the bootloader checks it: one segment holding
    the app description, checksum, appended SHA-256"""
    import hashlib

    seg = bytearray(256)
    struct.pack_into("<I", seg, 0, 0xABCD5432)
    seg[0x10:0x10 + len(version)] = version.encode()
    seg[0x30:0x30 + len(project)] = project.encode()
    hdr = bytearray(24)
    hdr[0] = 0xE9
    hdr[1] = 1
    struct.pack_into("<H", hdr, 12, chip)
    hdr[23] = 1  # hash appended
    img = hdr + struct.pack("<II", 0x3C000020, len(seg)) + seg
    x = 0xEF
    for b in seg:
        x ^= b
    while (len(img) + 1) % 16:
        img.append(0)
    img.append(x)
    img += hashlib.sha256(img).digest()
    if broken:
        img[100] ^= 1
    return bytes(img.ljust(size, b"\0"))


def nvs_page(strings, seq=0, full=False):
    page = bytearray(b"\xff" * 4096)
    struct.pack_into("<II", page, 0, 0xFFFFFFFC if full else 0xFFFFFFFE, seq)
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


def flash(slots, boot, tb_ota=None, table=True, stale=None):
    f = bytearray(b"\xff" * FLASH_SIZE)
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
        f[0xB000:0xC000] = nvs_page(tb_ota, seq=2)
    if stale is not None:
        # an older full page after it with a key left written (cut-off update)
        f[0xC000:0xD000] = nvs_page(stale, seq=1, full=True)
    return bytes(f)


