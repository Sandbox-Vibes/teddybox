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


def run(browser, name, state, answers, sd=False, say=True, lang="de", dark=False, release=None, press=1):
    """one visit: ticks sd, presses the button, answers the questions with say
    (a list: one after the other); release: ticks the release at the
    manufacturer, the answers of its API (first the POST, then the GETs)"""
    page = browser.new_page(locale=lang, viewport={"width": 390, "height": 860}, color_scheme="dark" if dark else "light", device_scale_factor=2)
    sent, asked, errors = [], [], []
    left = list(answers)
    rel = list(release or [])
    rel_sent = []
    says = list(say) if isinstance(say, list) else None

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
        elif path == "/api/cloudreset":
            if r.method == "POST":
                rel_sent.append(json.loads(r.post_data))
            body = rel.pop(0) if len(rel) > 1 else rel[0]
            if body is None:
                return route.abort()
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
    ticked = page.is_checked("#rsrel")
    if release:
        page.check("#rsrel")
    seen = {"backup": page.is_visible("#rsbk"), "old": page.is_visible("#rsold")}
    if OUT:
        page.locator("#reset").screenshot(path=os.path.join(OUT, f"reset-{name}.png"))
    for _ in range(press):
        page.click("#rsbtn")
        page.wait_for_timeout(300)
        if release:
            page.wait_for_function("!$('rsbtn').disabled||$('save').disabled", timeout=30000)
            page.wait_for_timeout(200)
    seen.update(rel=rel_sent, ticked=ticked, sent=sent, asked=asked, status=page.inner_text("#rsstatus"), save_off=page.is_disabled("#save"),
                again=page.is_enabled("#rsbtn"), text=page.inner_text("#reset"),
                wide=page.evaluate("document.documentElement.scrollWidth>innerWidth"))
    check(name + ": no script error, nothing wider than the screen", not errors and not seen["wide"])
    for e in errors:
        print("    ", e)
    page.close()
    return seen


FREE = {"incomplete": False, "incomplete_sd": False, "backup_on_sd": True, "unlocked": True}
with sync_playwright() as p:
    exe = os.environ.get("CHROME")
    b = p.chromium.launch(executable_path=exe) if exe else p.chromium.launch()
    s = run(b, "locked", dict(FREE, unlocked=False), [])
    check("not released: nothing asked, nothing sent", not s["asked"] and not s["sent"] and "freigeben" in s["status"])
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
    s = run(b, "release", FREE, [{"ok": True}], release=[go, running, done])
    check("release: off until ticked", not s["ticked"])
    check("release: asked for once, then the reset", s["rel"] == [{"release": True}] and len(s["sent"]) == 1)
    check("release: the question says so", len(s["asked"]) == 1 and "Hersteller freigegeben" in s["asked"][0])
    s = run(b, "release-no", FREE, [], release=[go, done], say=False)
    check("release: no to the question, nothing sent", not s["rel"] and not s["sent"])
    for state, http, word in (("no_ca", 0, "CA"), ("no_cert", 0, "Schlüssel"), ("no_conn", 0, "Verbindung"), ("refused", 403, "HTTP 403")):
        s = run(b, "release-" + state, FREE, [], release=[go, {"state": state, "http": http}], say=[True, False])
        check("release " + state + ": says why, nothing deleted", not s["sent"] and word in s["asked"][1] and word in s["status"] and s["again"])
    s = run(b, "release-anyway", FREE, [{"ok": True}], release=[go, {"state": "refused", "http": 500}])
    check("release refused: reset anyway", len(s["asked"]) == 2 and len(s["sent"]) == 1)
    s = run(b, "release-unclear", FREE, [], release=[go, {"state": "no_answer", "http": 0}], say=[True, False])
    check("release without an answer: called unclear", "unklar" in s["asked"][1] and not s["sent"])
    s = run(b, "release-hotspot", FREE, [], release=[{"ok": False, "error": "Hotspot"}], say=[True, False])
    check("release in the hotspot: says so", "Hotspot" in s["asked"][1] and not s["sent"])
    s = run(b, "release-twice", FREE, [{"ok": False, "error": "full"}, {"ok": True}], release=[go, done], press=2)
    check("reset failed after the release: not released again", len(s["rel"]) == 1 and len(s["sent"]) == 2)
    s = run(b, "release-failed", FREE, [{"ok": False, "error": "full"}], release=[go, done])
    check("reset failed after the release: says both", "full" in s["status"] and "freigegeben" in s["status"])
    s = run(b, "release-english", FREE, [{"ok": True}], release=[go, done], lang="en")
    check("release in English", "released at the manufacturer" in s["asked"][0] and "Hersteller" not in s["text"])
    b.close()
print("FAILED" if fails else "ALL OK")
sys.exit(bool(fails))
