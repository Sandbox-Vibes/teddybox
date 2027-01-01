// TeddyBox plugin for teddyCloud: remote control of boxes with the TeddyBox firmware
(function () {
  "use strict";

  const PLUGIN_VERSION = "0.3.0";
  const REPO = "Sandbox-Vibes/teddybox";
  const DIR = "teddybox";
  const POLL_MS = 4000;
  const $ = (id) => document.getElementById(id);

  /* German if the browser prefers German, else English (like the box's setup page) */
  const DE = /^de\b/i.test((navigator.languages && navigator.languages[0]) || navigator.language || "");
  const DE_TEXT = {
    intro: "Fernsteuerung für Boxen mit der TeddyBox-Firmware: was läuft, Lautstärke, Einstellungen und Absturzprotokoll, ohne Home Assistant.",
    Reload: "Neu laden", "Loading …": "Lade …", "How it works": "So funktioniert es",
    howHint: "Box und Seite tauschen Dateien in der Bibliothek von teddyCloud aus (Ordner teddybox/<Box>): Die Box schreibt etwa alle 30 Sekunden ihren Status und schaut alle 5 Sekunden nach Befehlen, solange sie wach ist. Eine schlafende Box führt Befehle nach dem Aufwachen aus (Einstellungen immer, andere Befehle nur innerhalb von 10 Minuten). Braucht TeddyBox ab v0.7.5, den Web-Port von teddyCloud auf der Einrichtungsseite der Box und die Weboberfläche von teddyCloud ohne Anmeldung. Auf der Box abschaltbar mit tc_remote = 0 in der teddybox.ini.",
    "Now playing": "Wiedergabe", "◀ Chapter": "◀ Kapitel", "Chapter ▶": "Kapitel ▶", Stop: "Stopp",
    Volume: "Lautstärke", "Sleep timer": "Schlaf-Timer", off: "aus", Settings: "Einstellungen",
    "LED brightness": "LED-Helligkeit", Sound: "Klang", Optimized: "Optimiert", "Bass cut only": "Nur Tiefenfilter", "Like original": "Wie Original",
    "Max. volume speaker": "Max. Lautstärke Lautsprecher", "Max. volume headphones": "Max. Lautstärke Kopfhörer",
    "Lowest step": "Leiseste Stufe", "−20 dB (as original)": "−20 dB (wie Original)", "lowest step silent": "unterste Stufe stumm",
    "Switch off when idle": "Ausschalten ohne Wiedergabe nach", Slap: "Klapsen", Tilt: "Kippen", "Slap reversed": "Klapsen umgekehrt",
    "Both ears switch off": "Beide Ohren schalten aus", Box: "Box", "Switch off": "Ausschalten", "Setup mode": "Einrichtungsmodus",
    "Original firmware": "Original-Firmware", "Crash log": "Absturzprotokoll", present: "vorhanden", Copy: "Kopieren", Delete: "Löschen",
    crashHint: "Version, Task und Adressen, keine Zugangsdaten. Entschlüsseln mit der .elf desselben Releases (README, Crash dumps).",
    "Install TeddyBox on a box": "TeddyBox auf eine Box installieren", "Open the installer": "Installation öffnen",
    installHint: "Sichern, prüfen und schreiben über den Seriell-Adapter, in Chrome oder Edge mit teddyCloud über https. Die Box muss dafür geöffnet werden, wie beim ESP32-Patch von teddyCloud.",
    Releases: "Versionen", disclaimer: "Inoffizielles Projekt, nicht mit tonies GmbH & Co. KG verbunden.",
    "Switch the box off?": "Box ausschalten?", "Restart the box into setup mode?": "Box im Einrichtungsmodus neu starten?",
    "Start the original firmware? Back to TeddyBox as described in the README.": "Original-Firmware starten? Zurück zu TeddyBox wie im README beschrieben.",
    "Delete the crash log on the box?": "Absturzprotokoll auf der Box löschen?",
    "Latest release: {v}": "Neueste Version: {v}", "Latest release unknown (no internet?)": "Neueste Version unbekannt (kein Internet?)",
    "up to date": "aktuell", "update: {v}": "Update: {v}", "development build": "Entwicklungsstand",
    online: "online", "asleep since {t}": "schläft seit {t}", "no contact since {t}": "kein Kontakt seit {t}",
    "{n} s ago": "vor {n} s", "{n} min ago": "vor {n} min", "{n} h ago": "vor {n} h", "{n} days ago": "vor {n} Tagen",
    "No figure on the box.": "Keine Figur auf der Box.", "Chapter {c} of {n}": "Kapitel {c} von {n}", "(no name)": "(ohne Namen)",
    "download {p} %": "Download {p} %", "Battery {p} %": "Akku {p} %", "Battery {v} V": "Akku {v} V", charging: "lädt", headphones: "Kopfhörer",
    "WiFi {r} dBm": "WLAN {r} dBm", "Battery low": "Akku schwach",
    "Waiting for the box …": "Warte auf die Box …", "Sent, the box does it when it wakes up.": "Gesendet, die Box führt es nach dem Aufwachen aus.",
    "Failed: {e}": "Fehlgeschlagen: {e}", "teddyCloud asks for a login (API access denied).": "teddyCloud verlangt eine Anmeldung (Zugriff auf die API verweigert).",
    noBoxes: "Noch keine Box gefunden. Eine TeddyBox ab v0.7.5 meldet sich hier, sobald sie mit teddyCloud verbunden ist; auf ihrer Einrichtungsseite muss der Web-Port von teddyCloud eingetragen sein (meist 80).",
    "Address": "Adresse", "Audio ID": "Audio-ID", "setup page (setup mode only)": "Einrichtungsseite (nur im Einrichtungsmodus)", "Free memory": "Freier Speicher",
    "Started": "Gestartet", "Last start": "Letzter Start", "Firmware slot": "Firmware-Slot", "Nightly update": "Nächtliche Aktualisierung",
    "{f} KB (lowest {m} KB)": "{f} KB (niedrigster {m} KB)", Copied: "Kopiert",
  };
  /* longer texts by key; the short ones are their own English text */
  const EN_TEXT = {
    noBoxes: "No box found yet. A TeddyBox from v0.7.5 shows up here once it is connected to teddyCloud; teddyCloud's web port must be entered on its setup page (usually 80).",
  };
  function T(s, v) {
    let r = DE ? (DE_TEXT[s] ?? s) : (EN_TEXT[s] ?? s);
    if (v) for (const k in v) r = r.split("{" + k + "}").join(v[k]);
    return r;
  }
  function translate(root) {
    /* the page is written in English; data-t keys of long texts are not English */
    if (DE) root.querySelectorAll("[data-t]").forEach((e) => (e.textContent = T(e.dataset.t)));
  }
  function setStatus(el, msg, cls) {
    el.textContent = msg;
    el.className = el.className.replace(/\b(ok|err)\b/g, "").trim() + (cls ? " " + cls : "");
  }
  function esc(s) {
    return String(s).replace(/[&<>"]/g, (c) => ({ "&": "&amp;", "<": "&lt;", ">": "&gt;", '"': "&quot;" }[c]));
  }

  /* teddyCloud API (same origin) */
  async function api(path, opts) {
    const r = await fetch(path, Object.assign({ credentials: "same-origin", cache: "no-store" }, opts || {}));
    if (r.status === 401 || r.status === 403) throw new Error(T("teddyCloud asks for a login (API access denied)."));
    return r;
  }
  const lib = (id, name) => "/content/" + DIR + "/" + id + "/" + name + "?special=library&t=" + Date.now();
  async function readJson(id, name) {
    const r = await api(lib(id, name));
    if (!r.ok) return null;
    try {
      return await r.json();
    } catch (e) {
      return null;
    }
  }
  async function writeFile(id, name, text) {
    const fd = new FormData();
    fd.append("file", new Blob([text], { type: "application/json" }), name);
    const r = await api("/api/fileUpload?special=library&path=" + encodeURIComponent(DIR + "/" + id), { method: "POST", body: fd });
    if (!r.ok) throw new Error("HTTP " + r.status);
  }

  /* versions: "v0.5.0", "v0.5.0-3-g48239dd" (3 commits after v0.5.0) */
  function parseVer(s) {
    const m = /v?(\d+)\.(\d+)\.(\d+)(?:-(\d+)-g[0-9a-f]+)?/.exec(s || "");
    return m ? { n: [+m[1], +m[2], +m[3]], ahead: +(m[4] || 0) } : null;
  }
  function cmpVer(a, b) {
    for (let i = 0; i < 3; i++) if (a.n[i] !== b.n[i]) return a.n[i] - b.n[i];
    return 0;
  }
  function ago(ts) {
    const s = Math.max(0, Date.now() / 1000 - ts);
    if (s < 90) return T("{n} s ago", { n: Math.round(s) });
    if (s < 3600) return T("{n} min ago", { n: Math.round(s / 60) });
    if (s < 86400) return T("{n} h ago", { n: Math.round(s / 3600) });
    return T("{n} days ago", { n: Math.round(s / 86400) });
  }
  /* "12.3" from the box: minutes with tenths */
  function mmss(m) {
    if (m == null) return "";
    const t = Math.round(parseFloat(m) * 60);
    return Math.floor(t / 60) + ":" + String(t % 60).padStart(2, "0");
  }

  let latest = null;
  async function loadLatest() {
    try {
      const r = await fetch("https://api.github.com/repos/" + REPO + "/releases/latest");
      if (!r.ok) throw new Error();
      const j = await r.json();
      latest = { tag: j.tag_name, url: j.html_url };
      $("latest").innerHTML = esc(T("Latest release: {v}", { v: j.tag_name })) + ' · <a href="' + esc(j.html_url) + '" target="_blank" rel="noopener">GitHub</a>';
    } catch (e) {
      latest = null;
      $("latest").textContent = T("Latest release unknown (no internet?)");
    }
  }

  /* ---- commands: cmd.json in the box's folder ---- */
  const boxes = {}; /* id -> {el, st, pending, queue, touched} */
  function send(id, cmd) {
    const b = boxes[id];
    b.queue = (b.queue || Promise.resolve()).then(async () => {
      const done = (b.st && b.st.cmd_done) || 0;
      const cur = (await readJson(id, "cmd.json")) || {};
      const keep = (Array.isArray(cur.cmds) ? cur.cmds : []).filter((c) => c && c.id > done).slice(-30);
      const last = keep.reduce((m, c) => Math.max(m, c.id), done);
      const entry = Object.assign({ id: Math.max(Date.now(), last + 1), ts: Math.floor(Date.now() / 1000) }, cmd);
      keep.push(entry);
      await writeFile(id, "cmd.json", JSON.stringify({ v: 1, cmds: keep }));
      b.pending = entry.id;
      render(id);
    }).catch((e) => setStatus(b.el.querySelector(".b-pending"), T("Failed: {e}", { e: e.message }), "err"));
    return b.queue;
  }

  /* ---- rendering ---- */
  function onlineState(st) {
    const age = Date.now() / 1000 - (st.ts || 0);
    if (st.online && age < (st.interval || 30) * 2.5) return { cls: "ok", text: T("online"), live: true };
    if (st.online) return { cls: "warn", text: T("no contact since {t}", { t: ago(st.ts) }), live: false };
    return { cls: "off", text: T("asleep since {t}", { t: ago(st.ts) }), live: false };
  }
  function setVal(el, v, id) {
    /* leave what the user is just changing alone */
    if (document.activeElement === el || (boxes[id].touched[el.dataset.set || el.className] || 0) > Date.now() - 8000) return;
    if (el.type === "checkbox") el.checked = !!v;
    else {
      const s = String(v);
      if (el.tagName === "SELECT" && ![...el.options].some((o) => o.value === s)) el.add(new Option(/^volume_max/.test(el.dataset.set || "") ? s + " %" : s, s));
      el.value = s;
    }
  }
  function percentOptions(sel) {
    if (sel.options.length) return;
    /* as the setup page: 10 to 100 % in steps of 5 */
    for (let p = 10; p <= 100; p += 5) sel.add(new Option(p + " %", String(p)));
  }

  function render(id) {
    const b = boxes[id], st = b.st, el = b.el;
    if (!st) return;
    const s = st.state || {}, cfg = st.settings || {}, d = st.diag || {};
    el.querySelector(".b-name").textContent = b.name || "TeddyBox " + id.slice(-4).toUpperCase();
    el.querySelector(".b-id").textContent = id;
    const on = onlineState(st);
    const tag = el.querySelector(".b-online");
    tag.className = "tag b-online " + on.cls;
    tag.textContent = on.text;
    el.classList.toggle("stale", !on.live);

    let fw = "TeddyBox <span class=\"mono\">" + esc(st.fw || "?") + "</span>";
    const mine = parseVer(st.fw), rel = latest && parseVer(latest.tag);
    if (mine && rel) {
      const c = cmpVer(mine, rel);
      if (c < 0) fw += ' <span class="tag warn">' + esc(T("update: {v}", { v: latest.tag })) + "</span>";
      else if (c === 0 && !mine.ahead) fw += ' <span class="tag ok">' + esc(T("up to date")) + "</span>";
      else fw += ' <span class="tag">' + esc(T("development build")) + "</span>";
    }
    el.querySelector(".b-fw").innerHTML = fw;

    const pend = el.querySelector(".b-pending");
    if (b.pending && b.pending > (st.cmd_done || 0)) setStatus(pend, on.live ? T("Waiting for the box …") : T("Sent, the box does it when it wakes up."));
    else if (!/\berr\b/.test(pend.className)) setStatus(pend, "");

    /* playback */
    const playing = s.status === "playing" && s.tonie;
    el.querySelector(".b-tonie").innerHTML = playing
      ? "<b>" + esc(s.tonie_name || T("(no name)")) + "</b>" + (s.chapters > 1 ? "<br><span class=\"small\">" + esc(T("Chapter {c} of {n}", { c: s.chapter, n: s.chapters })) + "</span>" : "")
      : '<span class="muted">' + esc(T("No figure on the box.")) + "</span>";
    const prog = el.querySelector(".b-prog");
    prog.hidden = !playing || s.progress == null;
    prog.value = s.progress || 0;
    const parts = [];
    if (playing && s.position != null) parts.push(mmss(s.position) + (s.duration != null ? " / " + mmss(s.duration) : ""));
    if (s.download != null && s.download < 100) parts.push(T("download {p} %", { p: s.download }));
    el.querySelector(".b-time").textContent = parts.join(" · ");
    el.querySelectorAll("[data-cmd=prev],[data-cmd=next],[data-cmd=stop]").forEach((x) => (x.disabled = !playing));

    const vol = el.querySelector(".b-vol");
    const vmax = s.headphones ? cfg.volume_max_hdp : cfg.volume_max;
    vol.max = vmax || 100;
    setVal(vol, s.volume, id);
    el.querySelector(".b-volv").textContent = (vol.matches(":active") ? vol.value : s.volume) + " %";
    setVal(el.querySelector(".b-sleep"), s.sleep_timer || 0, id);

    const bat = [];
    if (s.battery >= 0) bat.push(T("Battery {p} %", { p: s.battery }));
    else if (s.battery_mv) bat.push(T("Battery {v} V", { v: (s.battery_mv / 1000).toFixed(2) }));
    if (s.charging) bat.push(T("charging"));
    if (s.battery_state === "low" || s.battery_state === "critical") bat.push(T("Battery low"));
    if (s.headphones) bat.push(T("headphones"));
    if (s.rssi) bat.push(T("WiFi {r} dBm", { r: s.rssi }));
    el.querySelector(".b-bat").textContent = bat.join(" · ");

    /* settings */
    el.querySelectorAll("[data-set]").forEach((x) => {
      if (x.dataset.set === "volume_max" || x.dataset.set === "volume_max_hdp") percentOptions(x);
      if (cfg[x.dataset.set] !== undefined) setVal(x, cfg[x.dataset.set], id);
    });

    /* box details */
    const rows = [];
    if (st.ip) rows.push([T("Address"), '<span class="mono">' + esc(st.ip) + '</span> · <a href="http://' + esc(st.ip) + '/" target="_blank" rel="noopener">' + esc(T("setup page (setup mode only)")) + "</a>"]);
    if (s.audio_id) rows.push([T("Audio ID"), '<span class="mono">' + esc(s.audio_id) + "</span>"]);
    rows.push([T("Free memory"), esc(T("{f} KB (lowest {m} KB)", { f: d.free_kb, m: d.min_free_kb }))]);
    if (d.boot) rows.push([T("Started"), esc(new Date(d.boot).toLocaleString(DE ? "de-DE" : "en-GB"))]);
    if (d.reset) rows.push([T("Last start"), esc(d.reset)]);
    if (d.slot) rows.push([T("Firmware slot"), '<span class="mono">' + esc(d.slot) + "</span>"]);
    if (d.update) rows.push([T("Nightly update"), esc(d.update)]);
    el.querySelector(".b-diag").innerHTML = rows.map((r) => "<tr><th>" + esc(r[0]) + "</th><td>" + r[1] + "</td></tr>").join("");

    /* crash log */
    const cb = el.querySelector(".b-crashbox");
    cb.hidden = !st.crash;
    if (st.crash && cb.open && !b.crashLoaded) loadCrash(id);
  }

  async function loadCrash(id) {
    const b = boxes[id];
    b.crashLoaded = true;
    const r = await api(lib(id, "crash.txt")).catch(() => null);
    b.el.querySelector(".b-crash").textContent = r && r.ok ? (await r.text()).trim() : "";
  }

  function bind(id) {
    const b = boxes[id], el = b.el;
    const touch = (k) => (b.touched[k] = Date.now());
    el.querySelectorAll("[data-cmd]").forEach((x) =>
      x.addEventListener("click", () => {
        if (x.dataset.confirm && !confirm(T(x.dataset.confirm))) return;
        send(id, { cmd: x.dataset.cmd });
        if (x.dataset.cmd === "crash_clear") el.querySelector(".b-crash").textContent = "";
      })
    );
    const vol = el.querySelector(".b-vol");
    vol.addEventListener("input", () => {
      touch("b-vol");
      el.querySelector(".b-volv").textContent = vol.value + " %";
    });
    vol.addEventListener("change", () => {
      touch("b-vol");
      send(id, { cmd: "volume", value: +vol.value });
    });
    const sl = el.querySelector(".b-sleep");
    sl.addEventListener("change", () => {
      touch("b-sleep");
      send(id, { cmd: "sleep_timer", value: +sl.value });
    });
    el.querySelectorAll("[data-set]").forEach((x) =>
      x.addEventListener("change", () => {
        touch(x.dataset.set);
        send(id, { cmd: "set", key: x.dataset.set, value: x.type === "checkbox" ? (x.checked ? 1 : 0) : +x.value });
      })
    );
    el.querySelector(".b-crashbox").addEventListener("toggle", (e) => {
      if (e.target.open) loadCrash(id);
    });
    el.querySelector("[data-copy]").addEventListener("click", async (e) => {
      try {
        await navigator.clipboard.writeText(el.querySelector(".b-crash").textContent);
        e.target.textContent = T("Copied");
        setTimeout(() => (e.target.textContent = T("Copy")), 1500);
      } catch (_) {}
    });
  }

  async function refresh() {
    /* the boxes teddyCloud knows (their ID is the MAC, as the folder name).
       Not /api/fileIndexV2: on the same keep-alive connection, teddyCloud
       answered the next /content/ request with a tonie's content JSON and
       created TEDDYBOX/xxxxxxxx.json in its content folder (Nov 2026) */
    let ids;
    try {
      await loadNames();
      ids = known;
    } catch (e) {
      $("boxes").innerHTML = '<p class="status err">' + esc(T("Failed: {e}", { e: e.message })) + "</p>";
      return;
    }
    const list = $("boxes");
    const found = [];
    for (const id of ids) {
      const st = await readJson(id, "status.json").catch(() => null);
      if (!st || st.v !== 1) continue;
      found.push(id);
      if (!boxes[id]) {
        const el = $("tpl-box").content.firstElementChild.cloneNode(true);
        translate(el);
        boxes[id] = { el, touched: {}, name: names[id] };
        bind(id);
      }
      const b = boxes[id];
      if (!st.crash) b.crashLoaded = false;
      b.st = st;
      render(id);
    }
    found.sort((a, b) => (boxes[b].st.ts || 0) - (boxes[a].st.ts || 0));
    if (!found.length) {
      list.innerHTML = '<p class="card muted">' + esc(T("noBoxes")) + "</p>";
      return;
    }
    if (list.querySelector("p.card, p.muted")) list.innerHTML = "";
    found.forEach((id) => list.append(boxes[id].el));
  }

  let names = {}, known = [], namesAt = 0;
  async function loadNames() {
    if (Date.now() - namesAt < 60000) return;
    const r = await api("/api/getBoxes");
    if (!r.ok) throw new Error("HTTP " + r.status);
    const j = await r.json();
    known = [];
    for (const b of j.boxes || []) {
      const id = String(b.ID || b.commonName || "").toLowerCase();
      if (!/^[0-9a-f]{12}$/.test(id)) continue;
      known.push(id);
      if (b.boxName && !/^teddyCloud Box /.test(b.boxName)) names[id] = b.boxName;
      if (boxes[id]) boxes[id].name = names[id];
    }
    namesAt = Date.now();
  }

  async function init() {
    translate(document);
    document.documentElement.lang = DE ? "de" : "en";
    $("pluginVersion").textContent = "(v" + PLUGIN_VERSION + ")";
    $("reload").onclick = async () => {
      namesAt = 0;
      await loadLatest();
      await refresh();
    };
    await loadLatest();
    await refresh();
    setInterval(() => {
      if (!document.hidden) refresh();
    }, POLL_MS);
  }
  if (document.readyState !== "loading") init();
  else document.addEventListener("DOMContentLoaded", init);
})();
