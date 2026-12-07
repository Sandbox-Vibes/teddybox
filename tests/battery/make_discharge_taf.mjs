// Builds a long TAF for a battery discharge test with the box's own encoder
// (teddybox/main/www/taf_worker.js) under Node. Content: speech-like
// "story" (voiced + noise, syllables, pauses) and synthetic music, at the
// loudness of typical tonies; chapters of 10 minutes.
//   node tests/battery/make_discharge_taf.mjs out.taf [hours, default 12]
// Upload: setup page, Tonies, "Tonie bespielen" (a TAF goes up as it is).
import fs from 'fs';
import vm from 'vm';
const WWW = new URL('../../teddybox/main/www/', import.meta.url).pathname;
const out = process.argv[2], hours = +process.argv[3] || 12;
const CH_MIN = 10, SR = 48000;

let done = null, chapterDone = null, ready = null;
const ctx = {
  console, Math, Date, Uint8Array, Uint32Array, Int32Array, Float32Array, DataView, ArrayBuffer, TextEncoder, Blob, Error, String, Number,
  WebAssembly, setTimeout, location: { search: '' }, performance,
  postMessage(m) {
    if (m.type === 'ready') ready();
    else if (m.type === 'chapter') chapterDone();
    else if (m.type === 'done') done(m);
    else if (m.type === 'error') { console.error('worker error', m.message); process.exit(1); }
  },
};
ctx.self = ctx;
ctx.self.location = { search: '' };
ctx.importScripts = (f) => vm.runInContext(fs.readFileSync(WWW + f.split('?')[0], 'utf8'), ctx, { filename: f });
// opusenc.js (emscripten) looks for the wasm next to it or inline; give it node-ish helpers
ctx.require = (await import('module')).createRequire(WWW + 'opusenc.js');
ctx.__dirname = WWW; ctx.process = process; ctx.Buffer = Buffer;
vm.createContext(ctx);
const readyP = new Promise(r => ready = r);
vm.runInContext(fs.readFileSync(WWW + 'taf_worker.js', 'utf8'), ctx, { filename: 'taf_worker.js' });
await readyP;
const send = (d) => ctx.self.onmessage({ data: d });

// ---------- signal ----------
let seed = 12345;
const rnd = () => ((seed = (seed * 1103515245 + 12345) >>> 0) / 4294967296);
function biquadBP(f0, q) { // RBJ band-pass
  const w = 2 * Math.PI * f0 / SR, a = Math.sin(w) / (2 * q), c = Math.cos(w), a0 = 1 + a;
  return { b0: a / a0, b2: -a / a0, a1: -2 * c / a0, a2: (1 - a) / a0, x1: 0, x2: 0, y1: 0, y2: 0 };
}
function bq(f, x) { const y = f.b0 * x + f.b2 * f.x2 - f.a1 * f.y1 - f.a2 * f.y2; f.x2 = f.x1; f.x1 = x; f.y2 = f.y1; f.y1 = y; return y; }

function story(buf) {
  // voiced: harmonics of a gliding pitch through two "formants"; unvoiced: noise band; syllables 4-6/s
  const F1 = biquadBP(600, 2), F2 = biquadBP(1700, 3), FN = biquadBP(3000, 1.2);
  let ph = 0, i = 0;
  while (i < buf.length) {
    // a sentence: 6-20 syllables, then a pause
    const syl = 6 + Math.floor(rnd() * 14), base = 140 + rnd() * 90;
    for (let s = 0; s < syl && i < buf.length; s++) {
      const len = Math.floor(SR * (0.12 + rnd() * 0.16)), voiced = rnd() < 0.75, f = base * (0.85 + rnd() * 0.35);
      for (let k = 0; k < len && i < buf.length; k++, i++) {
        const env = Math.sin(Math.PI * k / len) ** 1.5;
        let x = 0;
        if (voiced) { ph += f / SR; ph -= Math.floor(ph); x = (2 * ph - 1) * 0.8; x = bq(F1, x) * 1.2 + bq(F2, x) * 0.8; }
        else x = bq(FN, rnd() * 2 - 1) * 0.6;
        buf[i] = x * env;
      }
      i += Math.floor(SR * rnd() * 0.05); // tiny gap between syllables
    }
    i += Math.floor(SR * (0.3 + rnd() * 0.9)); // sentence pause
  }
}

function music(buf) {
  // chords (soft saw, low-passed) + melody (sine with vibrato) + soft kick, 100 bpm
  const chords = [[220, 277.2, 329.6], [196, 246.9, 293.7], [174.6, 220, 261.6], [196, 246.9, 293.7]];
  const beat = Math.floor(SR * 60 / 100), scale = [440, 493.9, 554.4, 587.3, 659.3, 740, 830.6, 880];
  const ph = [0, 0, 0]; let lp = 0, mph = 0, note = 440;
  for (let i = 0; i < buf.length; i++) {
    const b = Math.floor(i / beat), ch = chords[Math.floor(b / 4) % 4];
    let x = 0;
    for (let k = 0; k < 3; k++) { ph[k] += ch[k] / SR; ph[k] -= Math.floor(ph[k]); x += 2 * ph[k] - 1; }
    lp += 0.06 * (x / 3 - lp);
    if (i % (beat / 2 | 0) === 0) note = scale[Math.floor(rnd() * scale.length)];
    mph += note * (1 + 0.004 * Math.sin(2 * Math.PI * 5 * i / SR)) / SR; mph -= Math.floor(mph);
    const nb = (i % (beat / 2 | 0)) / (beat / 2), menv = Math.exp(-3 * nb);
    const kb = (i % beat) / SR, kick = Math.sin(2 * Math.PI * 55 * kb) * Math.exp(-kb * 18);
    buf[i] = lp * 0.9 + Math.sin(2 * Math.PI * mph) * 0.5 * menv + kick * 0.6;
  }
}

function normalize(buf, dbfs) {
  let s = 0, n = 0;
  for (let i = 0; i < buf.length; i++) if (Math.abs(buf[i]) > 1e-4) { s += buf[i] * buf[i]; n++; }
  const g = Math.pow(10, dbfs / 20) / Math.sqrt(s / Math.max(n, 1));
  for (let i = 0; i < buf.length; i++) { let y = buf[i] * g; buf[i] = y > 0.95 ? 0.95 : y < -0.95 ? -0.95 : y; }
}

send({ cmd: 'start', bitrate: 96000, audioId: 0x7E57BA77 });
const n = CH_MIN * 60 * SR, chapters = Math.round(hours * 60 / CH_MIN);
const t0 = Date.now();
let rms = [];
for (let c = 0; c < chapters; c++) {
  const buf = new Float32Array(n);
  if (c % 4 === 3) { music(buf); normalize(buf, -14); }
  else {
    // story with a 20 s music jingle at the start
    const j = 20 * SR;
    music(buf.subarray(0, j)); normalize(buf.subarray(0, j), -14);
    const st = buf.subarray(j + SR);
    story(st); normalize(st, -18);
  }
  let s = 0; for (let i = 0; i < n; i++) s += buf[i] * buf[i]; rms.push(10 * Math.log10(s / n));
  const p = new Promise(r => chapterDone = r);
  send({ cmd: 'chapter', l: buf, r: buf });
  await p;
  process.stdout.write(`chapter ${c + 1}/${chapters} (${rms[c].toFixed(1)} dBFS RMS), ${((Date.now() - t0) / 1000).toFixed(0)} s\n`);
}
const dp = new Promise(r => done = r);
send({ cmd: 'finish' });
const m = await dp;
const ws = fs.createWriteStream(out);
for await (const chunk of m.blob.stream()) ws.write(chunk);
await new Promise(r => ws.end(r));
console.log(`done: ${m.chapters} chapters, ${(m.bytes / 1048576).toFixed(0)} MB, ${(m.seconds / 3600).toFixed(2)} h, mean ${(rms.reduce((a, b) => a + b) / rms.length).toFixed(1)} dBFS RMS`);
