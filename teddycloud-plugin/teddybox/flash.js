// TeddyBox install wizard: backup, check, write over WebSerial (esptool-js)
import { ESPLoader, Transport } from "./esptool-s3.js";
import { plan, inspect, bootChoices, makeOtadata, otadataSector, Stop, FLASH_SIZE, OTADATA_OFFSET } from "./install_plan.js";
import { md5 } from "./md5.js";

const REPO = "Sandbox-Vibes/teddybox";
const $ = (id) => document.getElementById(id);
const DE = /^de\b/i.test((navigator.languages && navigator.languages[0]) || navigator.language || "");
const DE_TEXT = {
  "Install TeddyBox": "TeddyBox installieren",
  intro: "Im Browser über den Seriell-Adapter: den ganzen Flash sichern, den freien Slot finden, TeddyBox dort hineinschreiben. Bootloader, Partitionstabelle, NVS, Zertifikate und die Original-Firmware bleiben, wie sie sind.",
  "1. Connect the box": "1. Box verbinden",
  connectHint: "Wie beim ESP32-Werkzeug von teddyCloud: Die Box ist offen, ihr serieller Anschluss hängt an einem USB-Seriell-Adapter, der Boot-Jumper ist gesetzt. Box vom Strom trennen, auf Verbinden klicken, den Adapter wählen und gleich danach den Strom anschließen: Die Box startet dann im Download-Modus (LED aus).",
  "Wiring and download mode (teddyCloud wiki)": "Anschluss und Download-Modus (teddyCloud-Wiki)",
  Speed: "Geschwindigkeit", "115200 (slow, if the others fail)": "115200 (langsam, falls die anderen scheitern)",
  "460800 (recommended)": "460800 (empfohlen)", "921600 (fast, not with every adapter)": "921600 (schnell, nicht mit jedem Adapter)",
  "Download from the latest release": "Aus dem neuesten Release herunterladen",
  "The transfer was disturbed ({e}). Connect again with a lower speed (460800 or 115200): disconnect the power, click Connect, connect the power.": "Die Übertragung war gestört ({e}). Mit niedrigerer Geschwindigkeit neu verbinden (460800 oder 115200): Strom trennen, Verbinden klicken, Strom anschließen.", Connect: "Verbinden",
  "2. Back up the flash": "2. Flash sichern",
  backupHint: "Liest alle 8 MB (etwa 3 Minuten bei 460800). Die Sicherung wird auf diesem Rechner gespeichert und an teddyCloud geschickt, das daraus die Zertifikate der Box übernimmt. Gut aufheben: Sie enthält den privaten Schlüssel der Box und die Original-Firmware.",
  "Read and save": "Lesen und speichern", "3. Check": "3. Prüfen",
  checkHint: "Die neueste Version wird von GitHub geholt; geht das im Browser nicht, wähle die teddybox-vX.Y.Z.bin aus dem Release selbst aus.",
  "Choose file": "Datei wählen", "4. Write": "4. Schreiben", "Write TeddyBox": "TeddyBox schreiben", "5. Set up": "5. Einrichten",
  next1: "Adapter abziehen, Boot-Jumper entfernen, Akku wieder anschließen und die Box einschalten.",
  update5: "TeddyBox war schon installiert: Die Einstellungen bleiben auf der SD-Karte, es gibt nichts einzurichten. Die Box startet mit der neuen Version; die Plugin-Übersicht zeigt sie, sobald die Box online ist.",
  next2: "TeddyBox startet ihre Einrichtung: Handy oder Rechner mit dem WLAN „TeddyBox-xxxx“ verbinden und http://192.168.4.1/ öffnen, falls die Seite nicht von selbst aufgeht.",
  next3: "WLAN und teddyCloud eintragen (Adresse, Port 443, Web-Port, CA-Zertifikat certs/server/ca.der) und speichern.",
  next4: "Zurück zur Original-Firmware jederzeit: Box auf den Kopf, beide Ohren 20 s halten, loslassen.",
  Log: "Protokoll", "Failed: {e}": "Fehlgeschlagen: {e}", "Back to the plugin": "Zurück zum Plugin", Licenses: "Lizenzen",
  "Web Serial is missing: use Chrome or Edge on a computer.": "Web Serial fehlt: Chrome oder Edge auf einem Computer verwenden.",
  "Web Serial needs HTTPS: open teddyCloud over https:// (port 443).": "Web Serial braucht HTTPS: teddyCloud über https:// öffnen (Port 443).",
  "Connecting …": "Verbinde …", "Connected: {c}, MAC {m}": "Verbunden: {c}, MAC {m}",
  "This is not an ESP32-S3 ({c}): not a TeddyBox box.": "Das ist kein ESP32-S3 ({c}): keine Box für TeddyBox.",
  "No connection: {e}. Check the wiring and connect the power right after clicking.": "Keine Verbindung: {e}. Anschluss prüfen und den Strom gleich nach dem Klick anschließen.",
  "Reading {p} % …": "Lese {p} % …", "Checking the backup …": "Prüfe die Sicherung …",
  "The backup does not match the flash (MD5), read it again.": "Die Sicherung stimmt nicht mit dem Flash überein (MD5), bitte erneut lesen.",
  "Saved as {f}.": "Gespeichert als {f}.", "teddyCloud: backup stored, certificates taken over.": "teddyCloud: Sicherung abgelegt, Zertifikate übernommen.",
  "teddyCloud: backup stored; it already has certificates for this box and keeps them.": "teddyCloud: Sicherung abgelegt; teddyCloud hat schon Zertifikate dieser Box und behält sie.",
  "teddyCloud: backup stored; certificates: {m}": "teddyCloud: Sicherung abgelegt; Zertifikate: {m}",
  "teddyCloud did not take the backup ({e}); keep the file.": "teddyCloud hat die Sicherung nicht angenommen ({e}); die Datei gut aufheben.",
  "Fetching {v} from GitHub …": "Hole {v} von GitHub …", "GitHub not reachable from the browser: choose the file.": "GitHub ist vom Browser aus nicht erreichbar: bitte die Datei wählen.",
  "Checksum of {f} does not match SHA256SUMS.": "Prüfsumme von {f} passt nicht zu SHA256SUMS.",
  Slot: "Slot", Content: "Inhalt", "empty": "leer", "boots now": "startet jetzt", "original firmware (stays)": "Original-Firmware (bleibt)",
  "TeddyBox {v} goes here": "TeddyBox {v} kommt hierhin",
  "The NVS of the original firmware is out of date (it still names ota_{n} as EU); the slots themselves count.": "Das NVS der Original-Firmware ist veraltet (nennt noch ota_{n} als EU); maßgeblich ist, was in den Slots liegt.",
  "TeddyBox {v} into ota_{s}, the original firmware stays in ota_{e}.": "TeddyBox {v} kommt nach ota_{s}, die Original-Firmware bleibt in ota_{e}.",
  "Stop, nothing will be written: {e}": "Halt, es wird nichts geschrieben: {e}",
  "Write TeddyBox {v} into ota_{s} and switch the boot selection to it?": "TeddyBox {v} nach ota_{s} schreiben und die Bootauswahl darauf umstellen?",
  "Writing {p} % …": "Schreibe {p} % …", "Written and checked. The box restarts.": "Geschrieben und geprüft. Die Box startet neu.",
  "Writing failed: {e}. The boot selection is unchanged unless the log says otherwise; the backup has everything.": "Schreiben fehlgeschlagen: {e}. Die Bootauswahl ist unverändert, außer das Protokoll sagt anderes; die Sicherung enthält alles.",
  "Or only switch the boot slot": "Oder nur den Startslot umschalten",
  bootHint: "Ohne Firmware zu schreiben, z. B. zurück zur TeddyBox nach „Original-Firmware starten“. Geschrieben wird nur die Bootauswahl; angeboten werden vollständige TeddyBox- und Original-Firmware-Images (Prüfsumme und SHA-256 in der Sicherung geprüft).",
  "Switch boot slot": "Startslot umschalten", "original firmware": "Original-Firmware",
  "not bootable: {w}": "nicht startbar: {w}", "PD app, not offered": "PD-App, wird nicht angeboten",
  "Boot ota_{s} ({v}) from now on?": "Ab jetzt ota_{s} ({v}) starten?",
  "Switched: the box now starts ota_{s} ({v}). Disconnect the adapter, remove the boot jumper and switch the box on.": "Umgeschaltet: Die Box startet jetzt ota_{s} ({v}). Adapter abziehen, Boot-Jumper entfernen und die Box einschalten.",
  "Switching failed: {e}. The backup has everything.": "Umschalten fehlgeschlagen: {e}. Die Sicherung enthält alles.",
  "The TeddyBox file is damaged or incomplete; download it again.": "Die TeddyBox-Datei ist beschädigt oder unvollständig; bitte neu herunterladen.",
};
const T = (s, v) => {
  let r = DE ? (DE_TEXT[s] ?? s) : s;
  if (v) for (const k in v) r = r.split("{" + k + "}").join(v[k]);
  return r;
};
function translate() {
  document.documentElement.lang = DE ? "de" : "en";
  if (DE) document.querySelectorAll("[data-t]").forEach((e) => (e.textContent = T(e.dataset.t)));
}
const status = (n, msg, cls) => {
  const e = $("st" + n);
  e.textContent = msg;
  e.className = "status " + (cls || "");
};
function enable(n) {
  $("s" + n).classList.remove("off");
}
function done(n) {
  $("s" + n).classList.add("done");
}
const log = (s) => {
  const p = $("log");
  p.textContent += s + "\n";
  p.scrollTop = p.scrollHeight;
};
const terminal = { clean() {}, writeLine: (d) => log(d), write: (d) => log(d) };

let loader = null, transport = null, mac = "", backup = null, tb = null, tbName = "", thePlan = null;

async function connect() {
  status(1, T("Connecting …"));
  $("connect").disabled = true;
  try {
    if (transport) await transport.disconnect().catch(() => {});
    const port = await navigator.serial.requestPort();
    transport = new Transport(port, false);
    loader = new ESPLoader({ transport, baudrate: +$("baud").value, romBaudrate: 115200, terminal });
    const chip = await loader.main("default_reset");
    if (!/ESP32-S3/i.test(chip)) {
      status(1, T("This is not an ESP32-S3 ({c}): not a TeddyBox box.", { c: chip }), "err");
      $("connect").disabled = false;
      return;
    }
    mac = (await loader.chip.readMac(loader)).toLowerCase();
    status(1, T("Connected: {c}, MAC {m}", { c: chip, m: mac }), "ok");
    done(1);
    enable(2);
    $("backup").disabled = false;
  } catch (e) {
    log(String(e && e.stack || e));
    status(1, T("No connection: {e}. Check the wiring and connect the power right after clicking.", { e: e.message || e }), "err");
  }
  $("connect").disabled = false;
}

function save(data, name) {
  const a = document.createElement("a");
  a.href = URL.createObjectURL(new Blob([data], { type: "application/octet-stream" }));
  a.download = name;
  document.body.append(a);
  a.click();
  setTimeout(() => (URL.revokeObjectURL(a.href), a.remove()), 5000);
}

async function toTeddyCloud(data, id) {
  /* the same names as teddyCloud's own ESP32 tool: data/firmware/ESP32_<mac>.bin */
  const fd = new FormData();
  fd.append("file", new Blob([data]), "ESP32_" + id);
  const r = await fetch("/api/esp32/uploadFirmware", { method: "POST", body: fd, credentials: "same-origin" });
  const name = (await r.text()).trim();
  if (!r.ok) throw new Error("HTTP " + r.status + " " + name.slice(0, 80));
  const x = await fetch("/api/esp32/extractCerts?filename=" + encodeURIComponent(name), { method: "POST", credentials: "same-origin" });
  const msg = (await x.text()).trim();
  return x.ok ? "" : msg.slice(0, 160) || "HTTP " + x.status;
}

async function readBackup() {
  $("backup").disabled = true;
  $("p2").hidden = false;
  try {
    const data = await loader.readFlash(0, FLASH_SIZE, (_, got, total) => {
      const p = Math.floor((got * 100) / total);
      $("p2").value = p;
      status(2, T("Reading {p} % …", { p }));
    });
    status(2, T("Checking the backup …"));
    const boxMd5 = await loader.flashMd5sum(0, FLASH_SIZE);
    if (boxMd5 !== md5(data)) {
      status(2, T("The backup does not match the flash (MD5), read it again."), "err");
      $("backup").disabled = false;
      return;
    }
    backup = data;
    const id = mac.replace(/:/g, "");
    const file = "toniebox-" + id + "-backup.bin";
    save(data, file);
    let msg = T("Saved as {f}.", { f: file });
    try {
      const certs = await toTeddyCloud(data, id);
      msg += " " + (certs ? (/already exists/i.test(certs) ? T("teddyCloud: backup stored; it already has certificates for this box and keeps them.") : T("teddyCloud: backup stored; certificates: {m}", { m: certs })) : T("teddyCloud: backup stored, certificates taken over."));
      if (certs) log("teddyCloud extractCerts: " + certs);
    } catch (e) {
      msg += " " + T("teddyCloud did not take the backup ({e}); keep the file.", { e: e.message });
    }
    status(2, msg, "ok");
    done(2);
    enable(3);
    showBootChoices();
    await fetchRelease();
  } catch (e) {
    log(String(e && e.stack || e));
    /* seen at 921600 with an FT232R adapter: "Serial data stream stopped" */
    status(2, T("The transfer was disturbed ({e}). Connect again with a lower speed (460800 or 115200): disconnect the power, click Connect, connect the power.", { e: e.message || e }), "err");
    const sel = $("baud");
    if (sel.selectedIndex < sel.options.length - 1 && +sel.value > 115200) sel.value = +sel.value > 460800 ? "460800" : "115200";
    $("backup").disabled = false;
  }
}

async function sha256hex(data) {
  const h = new Uint8Array(await crypto.subtle.digest("SHA-256", data));
  return [...h].map((b) => b.toString(16).padStart(2, "0")).join("");
}

async function fetchRelease() {
  try {
    const rel = await (await fetch("https://api.github.com/repos/" + REPO + "/releases/latest")).json();
    const asset = (rel.assets || []).find((a) => /^teddybox-v.*\.bin$/.test(a.name));
    const sums = (rel.assets || []).find((a) => a.name === "SHA256SUMS");
    if (!asset) throw new Error("no .bin in the release");
    status(3, T("Fetching {v} from GitHub …", { v: rel.tag_name }));
    const get = async (a) => {
      const r = await fetch(a.url, { headers: { Accept: "application/octet-stream" } });
      if (!r.ok) throw new Error("HTTP " + r.status);
      return new Uint8Array(await r.arrayBuffer());
    };
    const bin = await get(asset);
    if (sums) {
      const text = new TextDecoder().decode(await get(sums));
      const line = text.split("\n").find((l) => l.trim().endsWith(asset.name));
      if (!line || line.split(/\s+/)[0] !== (await sha256hex(bin))) throw new Error(T("Checksum of {f} does not match SHA256SUMS.", { f: asset.name }));
    }
    useFirmware(bin, asset.name);
  } catch (e) {
    log("GitHub: " + (e.message || e));
    status(3, T("GitHub not reachable from the browser: choose the file."), "warn");
    $("tbpick").hidden = false;
    $("tbrel").hidden = false;
  }
}

let bootPick = null;
function showBootChoices() {
  const box = $("bootlist");
  bootPick = null;
  $("bootbtn").disabled = true;
  let ch;
  try {
    ch = bootChoices(backup);
  } catch (e) {
    $("bootsel").hidden = true;
    return;
  }
  $("bootsel").hidden = false;
  box.innerHTML = "";
  for (const c of ch) {
    const l = document.createElement("label");
    const name = !c.project ? T("empty") : c.project === "teddybox" ? "TeddyBox " + c.version : c.project.startsWith("toniebox-esp32-eu") ? T("original firmware") + " " + c.version : c.project + " " + c.version;
    const note = c.boot ? " (" + T("boots now") + ")" : !c.ok && c.why === "not offered" ? " – " + T("PD app, not offered") : !c.ok && c.why !== "empty" ? " – " + T("not bootable: {w}", { w: c.why }) : "";
    const r = document.createElement("input");
    r.type = "radio";
    r.name = "bootslot";
    r.disabled = !c.ok || c.boot;
    r.onchange = () => {
      bootPick = c;
      $("bootbtn").disabled = !loader;
    };
    l.className = r.disabled ? "no" : "";
    l.append(r, " ", Object.assign(document.createElement("span"), { className: "mono", textContent: "ota_" + c.slot }), " " + name + note);
    box.append(l);
  }
  log("boot choices: " + ch.map((c) => "ota_" + c.slot + "=" + (c.ok ? "ok" : c.why) + (c.boot ? "(boots)" : "")).join(", "));
}

async function switchBoot() {
  const c = bootPick;
  const v = c && (c.project === "teddybox" ? "TeddyBox " + c.version : T("original firmware") + " " + c.version);
  if (!c || !confirm(T("Boot ota_{s} ({v}) from now on?", { s: c.slot, v }))) return;
  $("bootbtn").disabled = true;
  try {
    const od = makeOtadata(backup, c.slot);
    await loader.writeFlash({
      fileArray: [otadataSector(backup, od)],
      flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true,
      reportProgress: () => {},
      calculateMD5Hash: (img) => md5(img),
    });
    backup.set(od, OTADATA_OFFSET); /* the backup in memory now matches the box */
    status("b", T("Switched: the box now starts ota_{s} ({v}). Disconnect the adapter, remove the boot jumper and switch the box on.", { s: c.slot, v }), "ok");
    log("boot selection switched to ota_" + c.slot);
    showBootChoices();
    if (tb) useFirmware(tb, tbName);
    await loader.after("hard_reset").catch(() => {});
  } catch (e) {
    log(String(e && e.stack || e));
    status("b", T("Switching failed: {e}. The backup has everything.", { e: e.message || e }), "err");
    $("bootbtn").disabled = false;
  }
}

function slotNum(v) {
  const m = String(v).match(/(\d+)\s*$/);
  return m ? m[1] : v;
}

function useFirmware(bin, name) {
  tb = bin;
  tbName = name;
  const box = $("plan");
  try {
    thePlan = plan(backup, tb);
    const p = thePlan;
    const rows = p.descs.map((d, i) => {
      let what = d ? d.project + " " + d.version : T("empty");
      if (i === p.euSlot) what += " – " + T("original firmware (stays)");
      if (i === p.boot) what += " (" + T("boots now") + ")";
      if (i === p.slot) what = "<b>" + T("TeddyBox {v} goes here", { v: p.tb.version }) + "</b> (" + what + ")";
      return "<tr><td class=\"mono\">ota_" + i + "</td><td>" + what + "</td></tr>";
    });
    box.innerHTML = "<table><tr><th>" + T("Slot") + "</th><th>" + T("Content") + "</th></tr>" + rows.join("") + "</table>" +
      (p.staleNvs ? "<p class=\"small\">" + T("The NVS of the original firmware is out of date (it still names ota_{n} as EU); the slots themselves count.", { n: slotNum(p.roles.EU) }) + "</p>" : "");
    if (p.staleNvs) log("NVS TB_OTA out of date (EU=" + p.roles.EU + "), original firmware found in ota_" + p.euSlot);
    status(3, T("TeddyBox {v} into ota_{s}, the original firmware stays in ota_{e}.", { v: p.tb.version, s: p.slot, e: p.euSlot }), "ok");
    done(3);
    enable(4);
    $("write").disabled = false;
  } catch (e) {
    thePlan = null;
    if (!(e instanceof Stop)) log(String(e && e.stack || e));
    /* what was found, so the stop can be understood (no keys or WiFi data in it) */
    const i = inspect(backup);
    const rows = i.slots.map((s, n) => "<tr><td class=\"mono\">" + s.label + "</td><td>" + (s.project ? s.project + " " + s.version : T("empty")) + (n === i.boot ? " (" + T("boots now") + ")" : "") + "</td></tr>");
    const roles = Object.entries(i.roles).map(([k, v]) => k + "=" + v).join(", ") || "–";
    box.innerHTML = "<table><tr><th>" + T("Slot") + "</th><th>" + T("Content") + "</th></tr>" + rows.join("") + "</table><p class=\"small mono\">NVS TB_OTA: " + roles + "</p>";
    log("slots: " + i.slots.map((s) => s.label + "=" + (s.project ? s.project + " " + s.version : "empty")).join(", ") + "; boots ota_" + i.boot + "; NVS TB_OTA: " + roles);
    status(3, T("Stop, nothing will be written: {e}", { e: e.message }), "err");
  }
}

async function write() {
  const p = thePlan;
  if (!p || !confirm(T("Write TeddyBox {v} into ota_{s} and switch the boot selection to it?", { v: p.tb.version, s: p.slot }))) return;
  $("write").disabled = true;
  $("p4").hidden = false;
  try {
    const otadata = otadataSector(backup, makeOtadata(backup, p.slot));
    /* first the app, then the boot selection: an interrupted write leaves
       the old selection, which boots the old app */
    const total = tb.length + otadata.data.length;
    let before = 0;
    for (const [data, address] of [[tb, p.offset], [otadata.data, otadata.address]]) {
      await loader.writeFlash({
        fileArray: [{ data, address }],
        flashMode: "keep", flashFreq: "keep", flashSize: "keep", eraseAll: false, compress: true,
        reportProgress: (_, w) => {
          const pc = Math.floor(((before + w) * 100) / total);
          $("p4").value = pc;
          status(4, T("Writing {p} % …", { p: pc }));
        },
        calculateMD5Hash: (img) => md5(img),
      });
      before += data.length;
    }
    status(4, T("Written and checked. The box restarts."), "ok");
    done(4);
    const again = thePlan.descs[thePlan.boot] && thePlan.descs[thePlan.boot].project === "teddybox";
    $("update5").hidden = !again;
    $("new5").hidden = again;
    enable(5);
    await loader.after("hard_reset").catch(() => {});
  } catch (e) {
    log(String(e && e.stack || e));
    status(4, T("Writing failed: {e}. The boot selection is unchanged unless the log says otherwise; the backup has everything.", { e: e.message || e }), "err");
    $("write").disabled = false;
  }
}

function init() {
  translate();
  if (new URLSearchParams(location.search).has("test")) {
    /* tests/web/flash_ui.py: steps 3 and 4 without a box */
    window.teddyboxTest = { setBackup: (b) => ((backup = b), enable(3), showBootChoices()), useFirmware };
  }
  const req = $("req");
  if (!("serial" in navigator)) {
    req.hidden = false;
    req.textContent = window.isSecureContext ? T("Web Serial is missing: use Chrome or Edge on a computer.") : T("Web Serial needs HTTPS: open teddyCloud over https:// (port 443).");
    $("connect").disabled = true;
  }
  $("connect").onclick = connect;
  $("backup").onclick = readBackup;
  $("tbpick").onclick = () => $("tbfile").click();
  $("tbfile").onchange = async () => {
    const f = $("tbfile").files[0];
    if (f) useFirmware(new Uint8Array(await f.arrayBuffer()), f.name);
  };
  $("write").onclick = write;
  $("bootbtn").onclick = switchBoot;
}
init();
