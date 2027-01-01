#!/usr/bin/env python3
"""The factory reset on the setup page, with the box's API answered here:
what is asked before, what is sent, and what the page says afterwards.

  python3 tests/web/reset_ui.py [folder for screenshots]
"""
import json
import os
import sys

from playwright.sync_api import sync_playwright

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
SETUP = open(os.path.join(ROOT, "teddybox/main/setup.html"), encoding="utf-8").read()
OUT = sys.argv[1] if len(sys.argv) > 1 else None
CONFIG = {"wifi_ssid": "HomeNet", "text_lang": "de", "ap_ssid": "TeddyBox-3A7F", "box_id": "a1b2c3d43a7f", "hw": {},
          "fw_version": "v0.7.8", "lang_id": 1, "update_repo": ""}
fails = 0


def check(what, ok):
    global fails
    print("ok  " if ok else "FAIL", what)
    fails += not ok


def run(browser, name, state, answers, sd=False, say=True, lang="de", dark=False, tell=None, press=1, ear=True):
    """one visit: ticks sd, presses the button, answers the questions with say
    (a list: one after the other); tell: ticks the message to teddyCloud, the
    answers of its API (first the POST, then the GETs); ear: False: nobody
    presses it"""
    page = browser.new_page(locale=lang, viewport={"width": 390, "height": 860}, color_scheme="dark" if dark else "light", device_scale_factor=2)
    sent, asked, errors = [], [], []
    left = list(answers)
    told, calls = [], []
    tells = list(tell or [])
    says = list(say) if isinstance(say, list) else None
    ears = {"unlocked": ear == "before", "waiting": False}

    def api(route):
        r = route.request
        path = r.url.split("box.test")[1].split("?")[0].split("#")[0]
        if path == "/":
            return route.fulfill(body=SETUP, content_type="text/html; charset=utf-8")
        body = {}
        if path == "/api/config":
            body = dict(CONFIG, text_lang=lang)
        elif path == "/api/reset":
            body = state
            if r.method == "POST":
                sent.append(json.loads(r.post_data))
                body = left.pop(0)
                if body is None:
                    return route.abort()
                calls.append("reset")
        elif path == "/api/cloudreset":
            if r.method == "POST":
                told.append(json.loads(r.post_data))
                calls.append("tell")
            body = tells.pop(0) if len(tells) > 1 else tells[0]
            if body is None:
                return route.abort()
        elif path.startswith("/api/backup/"):
            if path.endswith("unlock"):
                calls.append("ear")
                ears.update(unlocked=bool(ear), waiting=bool(ear))
            body = dict(ears, other=False, flash_size=8388608)
        elif path == "/api/scan":
            body = []
        elif path == "/api/crashlog":
            return route.fulfill(body="")
        return route.fulfill(body=json.dumps(body), content_type="application/json")

    page.route("**/*", api)
    page.on("dialog", lambda d: (asked.append(d.message), d.accept() if (says.pop(0) if says else say) else d.dismiss()))
    page.on("pageerror", lambda e: errors.append(str(e)))
    page.goto("http://box.test/#sys")
    page.wait_for_function("cfg&&cfg.ap_ssid")
    page.evaluate("showTab('sys')")
    page.wait_for_timeout(200)
    if sd:
        page.check("#rssd")
    offered, ticked = page.is_visible("#rstc"), page.is_checked("#rstc")
    if tell:
        page.check("#rstc")
    seen = {"backup": page.is_visible("#rsbk"), "old": page.is_visible("#rsold")}
    if OUT:
        page.locator("#reset").screenshot(path=os.path.join(OUT, f"reset-{name}.png"))
    for _ in range(press):
        page.click("#rsbtn")
        page.wait_for_timeout(300)
        page.wait_for_function("!$('rsbtn').disabled||$('save').disabled", timeout=30000)
        page.wait_for_timeout(200)
    seen.update(told=told, calls=calls, offered=offered, ticked=ticked, sent=sent, asked=asked, status=page.inner_text("#rsstatus"), save_off=page.is_disabled("#save"),
                again=page.is_enabled("#rsbtn"), text=page.inner_text("#reset"),
                wide=page.evaluate("document.documentElement.scrollWidth>innerWidth"))
    check(name + ": no script error, nothing wider than the screen", not errors and not seen["wide"])
    for e in errors:
        print("    ", e)
    page.close()
    return seen


FREE = {"incomplete": False, "incomplete_sd": False, "backup_on_sd": True, "teddycloud": True}
with sync_playwright() as p:
    exe = os.environ.get("CHROME")
    b = p.chromium.launch(executable_path=exe) if exe else p.chromium.launch()
    s = run(b, "no-ear", FREE, [], ear=False)
    check("nobody presses the ear: nothing sent", s["calls"] == ["ear"] and "Kein Ohr" in s["status"] and s["again"])
    s = run(b, "released", FREE, [{"ok": True}], ear="before")
    check("released before: not asked for the ear again", s["calls"] == ["reset"])
    s = run(b, "plain", FREE, [{"ok": True}])
    check("without the card: sd is false, one question", s["sent"] == [{"sd": False, "force": False}] and len(s["asked"]) == 1)
    check("the question does not speak of the card, no backup note", "SD" not in s["asked"][0] and not s["backup"])
    check("says what happens next, saving is off", "TeddyBox-3A7F" in s["status"] and s["save_off"])
    s = run(b, "sd", FREE, [{"ok": True}], sd=True)
    check("with the card: sd is true, the question names it", s["sent"] == [{"sd": True, "force": False}] and "ALLE Figuren" in s["asked"][0])
    check("the backup on the card is pointed out", s["backup"])
    s = run(b, "refused", FREE, [], sd=True, say=False)
    check("no: nothing sent", s["sent"] == [] and s["again"])
    bad = {"ok": False, "patch": True, "error": "No kept CA"}
    s = run(b, "patch", FREE, [bad, {"ok": True}])
    check("patch not undone: asked again, then forced", [x["force"] for x in s["sent"]] == [False, True] and "No kept CA" in s["asked"][1])
    s = run(b, "failed", FREE, [{"ok": False, "error": "full"}])
    check("error: shown, can be tried again", "full" in s["status"] and s["again"] and not s["save_off"] and len(s["sent"]) == 1)
    s = run(b, "gone", FREE, [None])
    check("no answer: said so", s["again"] and s["status"] != "")
    s = run(b, "english", dict(FREE, incomplete=True), [{"ok": True}], sd=True, lang="en", dark=True)
    check("incomplete one is shown", s["old"])
    check("English", s["text"].startswith("Factory reset") and "SD card" in s["asked"][0] and not any(w in s["text"] for w in ("Werks", "löscht", "Karte")))
    go, running, done = {"ok": True}, {"state": "running", "http": 0}, {"state": "ok", "http": 200}
    s = run(b, "no-teddycloud", dict(FREE, teddycloud=False), [{"ok": True}])
    check("no teddyCloud set: not offered", not s["offered"] and not s["told"])
    s = run(b, "tell", FREE, [{"ok": True}], tell=[go, running, done])
    check("tell: offered, off until ticked", s["offered"] and not s["ticked"])
    check("tell: the ear, teddyCloud once, then the reset", s["calls"] == ["ear", "tell", "reset"] and s["told"] == [{"send": True}])
    check("tell: promises nothing at the manufacturer", "teddyCloud weiß Bescheid" in s["status"] and "Hersteller" not in s["status"])
    s = run(b, "tell-no", FREE, [], tell=[go, done], say=False)
    check("tell: no to the question, nothing sent", not s["told"] and not s["sent"])
    for state, http, word in (("no_host", 0, "Adresse"), ("no_ca", 0, "CA"), ("no_cert", 0, "Schlüssel"), ("no_conn", 0, "Verbindung"), ("refused", 502, "HTTP 502"), ("no_answer", 0, "nicht geantwortet")):
        s = run(b, "tell-" + state, FREE, [], tell=[go, {"state": state, "http": http}], say=[True, False])
        check("tell " + state + ": says why, nothing deleted", not s["sent"] and word in s["asked"][1] and "nichts gelöscht" in s["status"] and s["again"])
        s = run(b, "tell-anyway-" + state, FREE, [{"ok": True}], tell=[go, {"state": state, "http": http}])
        check("tell " + state + ": reset anyway", len(s["asked"]) == 2 and len(s["sent"]) == 1 and "Bescheid" not in s["status"])
    s = run(b, "tell-hotspot", FREE, [{"ok": True}], tell=[{"ok": False, "error": "Hotspot"}])
    check("tell in the hotspot: says so, reset anyway", "Hotspot" in s["asked"][1] and len(s["sent"]) == 1)
    s = run(b, "tell-gone", FREE, [{"ok": True}], tell=[None])
    check("tell, the box does not answer: reset anyway", "Keine Antwort der Box" in s["asked"][1] and len(s["sent"]) == 1)
    s = run(b, "tell-twice", FREE, [{"ok": False, "error": "full"}, {"ok": True}], tell=[go, done], press=2)
    check("reset failed after the message: not sent again", len(s["told"]) == 1 and len(s["sent"]) == 2)
    s = run(b, "tell-english", FREE, [{"ok": True}], tell=[go, done], lang="en")
    check("tell in English", "Tell teddyCloud first" in s["text"] and "has been told" in s["status"] and "Hersteller" not in s["text"])
    b.close()
print("FAILED" if fails else "ALL OK")
sys.exit(bool(fails))
