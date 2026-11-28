// Which slot TeddyBox may go into, from the box's flash backup.
// The same rules as tools/teddybox_install.py (tested against the same cases,
// tests/host/test_install.py): stop whenever anything is unclear.
export const FLASH_SIZE = 0x800000;
export const OTADATA_OFFSET = 0x16f000;
const OTA_SLOTS = 3;
const SECTOR = 0x1000;
const OFW_EU = "toniebox-esp32-eu";
const OFW_PD = "toniebox-esp32-pd";

export class Stop extends Error {}

const u16 = (b, o) => b[o] | (b[o + 1] << 8);
const u32 = (b, o) => (b[o] | (b[o + 1] << 8) | (b[o + 2] << 16) | (b[o + 3] << 24)) >>> 0;
function cstr(b, o, n) {
  let s = "";
  for (let i = o; i < o + n && b[i]; i++) s += String.fromCharCode(b[i]);
  return s;
}

export function partitions(f) {
  const base = [0x9000, 0x8000].find((o) => f[o] === 0xaa && f[o + 1] === 0x50);
  const parts = [];
  if (base === undefined) return parts;
  for (let i = 0; i < 0xc00; i += 32) {
    const o = base + i;
    if (u16(f, o) !== 0x50aa) break;
    parts.push({ type: f[o + 2], sub: f[o + 3], offset: u32(f, o + 4), size: u32(f, o + 8), label: cstr(f, o + 12, 16) });
  }
  return parts;
}

/* {project, version, chip} of an app image, null if there is none */
export function appDesc(img, o = 0) {
  if (img.length < o + 0x120 || img[o] !== 0xe9) return null;
  const d = o + 32;
  if (u32(img, d) !== 0xabcd5432) return null;
  return { project: cstr(img, d + 0x30, 32), version: cstr(img, d + 0x10, 32), chip: u16(img, o + 12) };
}

/* {key: value} of one NVS namespace (integers and strings) */
export function nvsNamespace(f, part, wanted) {
  let nsIndex = null;
  const entries = [];
  for (let p = part.offset; p < part.offset + part.size; p += 4096) {
    const state = u32(f, p);
    if (state !== 0xfffffffe && state !== 0xfffffffc) continue;
    let i = 0;
    while (i < 126) {
      const st = (f[p + 32 + (i >> 2)] >> ((i % 4) * 2)) & 3;
      const e = p + 64 + i * 32;
      const span = Math.max(f[e + 2], 1);
      if (st === 2) {
        const key = cstr(f, e + 8, 16);
        if (f[e] === 0 && f[e + 1] === 0x01 && key === wanted) nsIndex = f[e + 24];
        entries.push({ ns: f[e], type: f[e + 1], key, e, more: e + 32, seq: u32(f, p + 4), idx: i });
        i += span;
      } else i++;
    }
  }
  if (nsIndex === null) return null;
  /* a key written twice (an update cut off before the old entry was erased):
     the one in the newer page counts, as in ESP-IDF */
  entries.sort((a, b) => a.seq - b.seq || a.idx - b.idx);
  const out = {};
  for (const x of entries) {
    if (x.ns !== nsIndex) continue;
    const t = x.type, o = x.e + 24;
    if (t === 0x01) out[x.key] = f[o];
    else if (t === 0x02) out[x.key] = u16(f, o);
    else if (t === 0x04) out[x.key] = u32(f, o);
    else if (t === 0x11) out[x.key] = (f[o] << 24) >> 24;
    else if (t === 0x21) out[x.key] = cstr(f, x.more, u16(f, o));
  }
  return out;
}

/* the otadata entry CRC as the bootloader checks it: binascii.crc32(seq, 0xFFFFFFFF) */
function entryCrc(seq) {
  return crc32([seq & 0xff, (seq >>> 8) & 0xff, (seq >>> 16) & 0xff, seq >>> 24], 0xffffffff);
}
let crcTable = null;
/* zlib/binascii crc32(data, start) */
export function crc32(data, start = 0) {
  if (!crcTable) {
    crcTable = new Uint32Array(256);
    for (let n = 0; n < 256; n++) {
      let c = n;
      for (let k = 0; k < 8; k++) c = c & 1 ? 0xedb88320 ^ (c >>> 1) : c >>> 1;
      crcTable[n] = c >>> 0;
    }
  }
  let c = (start ^ 0xffffffff) >>> 0;
  for (const b of data) c = crcTable[(c ^ b) & 0xff] ^ (c >>> 8);
  return (c ^ 0xffffffff) >>> 0;
}

function readEntry(f, o) {
  const seq = u32(f, o), crc = u32(f, o + 28);
  return { seq, valid: seq !== 0xffffffff && crc === entryCrc(seq) };
}

export function bootedSlot(f) {
  const v = [0, 1].map((i) => readEntry(f, OTADATA_OFFSET + i * SECTOR)).filter((e) => e.valid).map((e) => e.seq);
  return v.length ? (Math.max(...v) - 1) % OTA_SLOTS : null;
}

/* the 8 KiB otadata that boots `slot`; keeps the newer entry (as make_otadata.py) */
export function makeOtadata(f, slot) {
  const od = f.slice(OTADATA_OFFSET, OTADATA_OFFSET + 2 * SECTOR);
  const e = [0, 1].map((i) => readEntry(od, i * SECTOR));
  let seq = Math.max(0, ...e.filter((x) => x.valid).map((x) => x.seq)) + 1;
  while ((seq - 1) % OTA_SLOTS !== slot) seq++;
  const older = !e[0].valid ? 0 : !e[1].valid ? 1 : e[0].seq < e[1].seq ? 0 : 1;
  const ent = new Uint8Array(SECTOR).fill(0xff);
  const dv = new DataView(ent.buffer);
  dv.setUint32(0, seq, true);
  dv.setUint32(24, 2, true); /* ESP_OTA_IMG_VALID */
  dv.setUint32(28, entryCrc(seq), true);
  od.set(ent, older * SECTOR);
  return od;
}

/* SHA-256 (sync, for checking app images in the backup) */
const K256 = new Uint32Array([
  0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3,
  0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
  0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
  0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
  0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208,
  0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2]);
export function sha256(data) {
  const n = data.length, total = ((n + 9 + 63) >> 6) << 6;
  const m = new Uint8Array(total);
  m.set(data);
  m[n] = 0x80;
  const dv = new DataView(m.buffer);
  dv.setUint32(total - 8, Math.floor(n / 0x20000000), false);
  dv.setUint32(total - 4, (n << 3) >>> 0, false);
  const h = new Uint32Array([0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19]);
  const w = new Uint32Array(64);
  const r = (x, k) => (x >>> k) | (x << (32 - k));
  for (let o = 0; o < total; o += 64) {
    for (let i = 0; i < 16; i++) w[i] = dv.getUint32(o + i * 4, false);
    for (let i = 16; i < 64; i++) {
      const a = w[i - 15], b = w[i - 2];
      w[i] = (w[i - 16] + (r(a, 7) ^ r(a, 18) ^ (a >>> 3)) + w[i - 7] + (r(b, 17) ^ r(b, 19) ^ (b >>> 10))) >>> 0;
    }
    let [a, b, c, d, e, f, g, hh] = h;
    for (let i = 0; i < 64; i++) {
      const t1 = (hh + (r(e, 6) ^ r(e, 11) ^ r(e, 25)) + ((e & f) ^ (~e & g)) + K256[i] + w[i]) >>> 0;
      const t2 = ((r(a, 2) ^ r(a, 13) ^ r(a, 22)) + ((a & b) ^ (a & c) ^ (b & c))) >>> 0;
      hh = g; g = f; f = e; e = (d + t1) >>> 0; d = c; c = b; b = a; a = (t1 + t2) >>> 0;
    }
    h[0] += a; h[1] += b; h[2] += c; h[3] += d; h[4] += e; h[5] += f; h[6] += g; h[7] += hh;
  }
  const out = new Uint8Array(32);
  const ov = new DataView(out.buffer);
  for (let i = 0; i < 8; i++) ov.setUint32(i * 4, h[i], false);
  return out;
}

/* checks an ESP app image as the bootloader does: segments, checksum and the
   appended SHA-256; returns null if it is fine, otherwise the reason */
export function verifyImage(f, o = 0, size = f.length - o) {
  if (size < 24 + 8 || f[o] !== 0xe9) return "no app image";
  const segs = f[o + 1];
  if (segs < 1 || segs > 16) return "bad segment count";
  let p = o + 24, x = 0xef;
  for (let i = 0; i < segs; i++) {
    if (p + 8 > o + size) return "cut off";
    const len = f[p + 4] | (f[p + 5] << 8) | (f[p + 6] << 16) | (f[p + 7] << 24);
    p += 8;
    if (len < 0 || p + len > o + size) return "cut off";
    for (let k = p; k < p + len; k++) x ^= f[k];
    p += len;
  }
  while ((p - o + 1) % 16) p++;
  if (p >= o + size) return "cut off";
  if (f[p] !== x) return "checksum wrong";
  p++;
  if (f[o + 23] === 1) {
    if (p + 32 > o + size) return "cut off";
    const want = f.subarray(p, p + 32), got = sha256(f.subarray(o, p));
    if (got.some((b, i) => b !== want[i])) return "SHA-256 wrong";
  }
  return null;
}

/* slots the box may boot without writing an app: complete TeddyBox or
   original EU images (not the PD app); [{slot, project, version, ok, why, boot}] */
export function bootChoices(f) {
  const parts = partitions(f);
  const slots = parts.filter((p) => p.type === 0 && p.sub >= 0x10 && p.sub <= 0x12).sort((a, b) => a.sub - b.sub);
  if (slots.length !== 3) throw new Stop("unexpected partition table: not three OTA app slots ota_0..ota_2");
  const boot = bootedSlot(f);
  return slots.map((s, i) => {
    const d = appDesc(f, s.offset);
    const kind = d && (d.project === "teddybox" || d.project === OFW_EU);
    const why = !d ? "empty" : !kind ? "not offered" : verifyImage(f, s.offset, s.size);
    return { slot: i, project: d ? d.project : "", version: d ? d.version : "", ok: !why, why, boot: i === boot };
  });
}

/* only the otadata sector that changes ({data, address}): an interrupted
   write keeps the other, still valid entry, so the box boots as before */
export function otadataSector(f, od) {
  for (const i of [0, 1]) {
    const a = od.subarray(i * SECTOR, (i + 1) * SECTOR), o = OTADATA_OFFSET + i * SECTOR;
    if (a.some((x, k) => x !== f[o + k])) return { data: a.slice(), address: o };
  }
  return { data: od.subarray(0, SECTOR).slice(), address: OTADATA_OFFSET };
}

function slotOf(value, slots) {
  if (typeof value === "number") {
    if (value >= 0 && value < slots.length) return value;
    const i = slots.findIndex((s) => s.offset === value);
    return i >= 0 ? i : null;
  }
  const v = String(value).trim().toLowerCase();
  const i = slots.findIndex((s, n) => [s.label.toLowerCase(), "ota_" + n, String(n), "0x" + s.offset.toString(16)].includes(v));
  return i >= 0 ? i : null;
}

/* what the backup holds, without any decision (shown also when plan() stops):
   {slots: [{label, offset, project, version}], boot, roles} */
export function inspect(f) {
  const parts = partitions(f);
  const slots = parts.filter((p) => p.type === 0 && p.sub >= 0x10 && p.sub <= 0x12).sort((a, b) => a.sub - b.sub);
  const nvs = parts.filter((p) => p.type === 1 && p.sub === 2);
  const tbota = nvs.length ? nvsNamespace(f, nvs[0], "TB_OTA") || {} : {};
  const roles = {};
  for (const k of ["EU", "PD", "FREE"]) if (k in tbota) roles[k] = tbota[k];
  return {
    slots: slots.map((s) => {
      const d = appDesc(f, s.offset);
      return { label: s.label, offset: s.offset, project: d ? d.project : "", version: d ? d.version : "" };
    }),
    boot: f.length === FLASH_SIZE ? bootedSlot(f) : null,
    roles,
  };
}

/* the plan: {slot, offset, size, euSlot, slots, boot, roles, tb}; throws Stop */
export function plan(f, tb) {
  if (f.length !== FLASH_SIZE) throw new Stop(`the backup has ${f.length} bytes, expected 8 MB`);
  const parts = partitions(f);
  const slots = parts.filter((p) => p.type === 0 && p.sub >= 0x10 && p.sub <= 0x12).sort((a, b) => a.sub - b.sub);
  const otadata = parts.filter((p) => p.type === 1 && p.sub === 0);
  const nvs = parts.filter((p) => p.type === 1 && p.sub === 2);
  if (slots.length !== 3 || slots.map((s) => s.sub).join() !== "16,17,18") throw new Stop("unexpected partition table: not three OTA app slots ota_0..ota_2");
  if (!otadata.length || otadata[0].offset !== OTADATA_OFFSET) throw new Stop("unexpected partition table: otadata is not at 0x16f000");
  if (!nvs.length) throw new Stop("unexpected partition table: no NVS partition");

  const descs = slots.map((s) => appDesc(f, s.offset));
  const boot = bootedSlot(f);
  const tbota = nvsNamespace(f, nvs[0], "TB_OTA") || {};
  const roles = {};
  for (const k of ["EU", "PD", "FREE"]) if (k in tbota) roles[k] = tbota[k];

  const eu = descs.map((d, i) => (d && d.project === OFW_EU ? i : -1)).filter((i) => i >= 0);
  const euNvs = "EU" in roles ? slotOf(roles.EU, slots) : null;
  let euSlot;
  let stale = false;
  if (euNvs !== null && !eu.includes(euNvs) && eu.length === 1 && descs[euNvs] && descs[euNvs].project === "teddybox") {
    // TeddyBox was written over the slot NVS still calls EU; the original firmware is in exactly one other slot
    stale = true;
    euSlot = eu[0];
  } else if (euNvs !== null) {
    if (!eu.includes(euNvs)) throw new Stop(`NVS names ota_${euNvs} as the EU app, but it does not hold ${OFW_EU}`);
    euSlot = euNvs;
  } else if (eu.length === 1) euSlot = eu[0];
  else if (eu.includes(boot)) euSlot = boot;
  else throw new Stop(`cannot tell for sure which slot holds the original EU firmware (${eu.map((i) => "ota_" + i).join(", ") || "none found"})`);

  const freeNvs = "FREE" in roles && !stale ? slotOf(roles.FREE, slots) : null;
  if (freeNvs !== null && freeNvs === euSlot) throw new Stop(`NVS names ota_${euSlot} both as the EU app and as free`);
  let cand = [];
  descs.forEach((d, i) => {
    if (i === euSlot) return;
    if (i === boot && !(d && d.project === "teddybox")) return;
    if (d && d.project === OFW_PD) return;
    if (!d || d.project === "teddybox" || i === freeNvs) cand.push(i);
  });
  if (cand.includes(boot) && descs[boot] && descs[boot].project === "teddybox") cand = [boot];
  if (cand.length > 1 && cand.every((i) => descs[i] && descs[i].project === "teddybox")) {
    // only TeddyBox copies left besides the original (e.g. after "start original firmware"): any of them is safe
    cand = cand.includes(freeNvs) ? [freeNvs] : cand.slice(0, 1);
  }
  if (cand.length !== 1) throw new Stop(`no single slot that is safe to write (candidates: ${cand.map((i) => "ota_" + i).join(", ") || "none"})`);
  const slot = cand[0];

  const d = appDesc(tb, 0);
  if (!d || d.project !== "teddybox") throw new Stop("the TeddyBox file is not a TeddyBox app image");
  const bad = verifyImage(tb);
  if (bad) throw new Stop(`the TeddyBox file is damaged or incomplete (${bad}); download it again`);
  if (d.chip !== 9) throw new Stop(`the TeddyBox file is not built for the ESP32-S3 (chip id ${d.chip})`);
  if (tb.length > slots[slot].size) throw new Stop(`the TeddyBox file (${tb.length >> 10} KB) does not fit ota_${slot} (${slots[slot].size >> 10} KB)`);
  return { slot, offset: slots[slot].offset, size: slots[slot].size, euSlot, boot, roles, staleNvs: stale, descs, tb: d };
}
