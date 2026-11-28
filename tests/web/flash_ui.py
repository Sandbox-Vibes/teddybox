"""Installer page (teddycloud-plugin/teddybox/flash.html) in Chrome, without a
box: loads without errors, steps 3 and 4 with a made-up backup (test hook
?test). Needs a web server for the plugin folder: PLUGIN_URL (default the
local teddyCloud, http://127.0.0.1/plugins/teddybox/)."""
import asyncio
import os
import sys

from playwright.async_api import async_playwright

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "../host"))
from install_images import app, flash  # noqa: E402

URL = os.environ.get("PLUGIN_URL", "http://127.0.0.1/plugins/teddybox/")
# the made-up images go next to the page (same origin): PLUGIN_DIR is the
# plugin folder that web server serves
DIR = os.environ.get("PLUGIN_DIR", "/tmp/tc/data/www/plugins/teddybox")
bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print(("OK   " if ok else "FAIL ") + what)


async def main():
    backup = flash([app("toniebox-esp32-pd"), app("toniebox-esp32-eu", "v5.226.0"), app("toniebox-esp32-eu", "v5.235.0")], 2,
                   {"EU": "ota_2", "PD": "ota_0", "FREE": "ota_1"})
    moved = flash([app("toniebox-esp32-pd"), app("toniebox-esp32-eu", "v5.235.0"), app("toniebox-esp32-eu", "v5.226.0")], 1)
    stale = flash([app("teddybox", "v0.7.4-5"), app("teddybox", "v0.7.4-6"), app("toniebox-esp32-eu", "v5.235.0")], 1,
                  {"EU": "ota_1", "PD": "ota_0", "FREE": "ota_2"})
    ofw = flash([app("teddybox", "v0.7.4-5"), app("teddybox", "v0.7.4-6", broken=True), app("toniebox-esp32-eu", "v5.235.0")], 2,
                {"EU": "ota_1", "PD": "ota_0", "FREE": "ota_2"})
    tb = app("teddybox", "v0.8.0", size=0x1000)
    for name, data in (("test_ofw.bin", ofw), ("test_backup.bin", backup), ("test_moved.bin", moved), ("test_stale.bin", stale), ("test_tb.bin", tb)):
        open(os.path.join(DIR, name), "wb").write(data)
    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path="/usr/bin/google-chrome", args=["--no-sandbox"])
        for lang in ("en-US", "de-DE"):
            pg = await (await b.new_context(locale=lang)).new_page()
            errs = []
            pg.on("pageerror", lambda e: errs.append(str(e)))
            await pg.route("https://**", lambda r: r.abort())
            await pg.goto(URL + "flash.html?test")
            await pg.wait_for_timeout(800)
            check(lang + " page loads, Web Serial there (secure context)", not errs and await pg.evaluate("'serial' in navigator"))
            await pg.evaluate("""async()=>{const g=async n=>new Uint8Array(await (await fetch(n)).arrayBuffer());
                window.teddyboxTest.setBackup(await g('test_backup.bin'));window.teddyboxTest.useFirmware(await g('test_tb.bin'),'tb.bin')}""")
            st3 = await pg.text_content("#st3")
            check(lang + " plan: ota_1 (" + st3 + ")", "ota_1" in st3 and "ota_2" in st3 and not await pg.is_disabled("#write"))
            check(lang + " slot table", "toniebox-esp32-eu v5.235.0" in await pg.inner_text("#plan"))
            await pg.evaluate("""async()=>{const g=async n=>new Uint8Array(await (await fetch(n)).arrayBuffer());
                window.teddyboxTest.setBackup(await g('test_moved.bin'));window.teddyboxTest.useFirmware(await g('test_tb.bin'),'tb.bin')}""")
            st3 = await pg.text_content("#st3")
            check(lang + " EU in ota_1 without NVS: stop (" + st3[:60] + ")", "err" in await pg.get_attribute("#st3", "class"))
            await pg.evaluate("""async()=>{const g=async n=>new Uint8Array(await (await fetch(n)).arrayBuffer());
                window.teddyboxTest.setBackup(await g('test_stale.bin'));window.teddyboxTest.useFirmware(await g('test_tb.bin'),'tb.bin')}""")
            st3 = await pg.text_content("#st3")
            note = await pg.inner_text("#plan")
            check(lang + " NVS out of date: ota_1, note (" + st3[:60] + ")", "ota_1" in st3 and "ota_2" in st3
                  and not await pg.is_disabled("#write") and ("out of date" in note or "veraltet" in note))
            await pg.evaluate("""async()=>{const g=async n=>new Uint8Array(await (await fetch(n)).arrayBuffer());
                window.teddyboxTest.setBackup(await g('test_ofw.bin'))}""")
            radios = await pg.eval_on_selector_all("#bootlist input", "l=>l.map(r=>r.disabled)")
            txt = await pg.inner_text("#bootlist")
            check(lang + " boot chooser: ota_0 offered, damaged ota_1 and booted ota_2 not (" + str(radios) + ")",
                  not await pg.is_hidden("#bootsel") and radios == [False, True, True] and "checksum wrong" in txt)
            await pg.check("#bootlist input >> nth=0")
            check(lang + " boot button needs a connection", await pg.is_disabled("#bootbtn"))
            check(lang + " no errors", not errs)
            if errs:
                print(errs)
        await b.close()
    for name in ("test_ofw.bin", "test_backup.bin", "test_moved.bin", "test_stale.bin", "test_tb.bin"):
        os.remove(os.path.join(DIR, name))
    print("flash_ui: " + ("all ok" if not bad else "%d FAILED" % bad))
    sys.exit(1 if bad else 0)


asyncio.run(main())
