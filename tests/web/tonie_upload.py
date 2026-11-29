#!/usr/bin/env python3
"""Setup page, Tonies tab: the one file field takes a TAF file or audio files.

  - a TAF file is uploaded as it is (same bytes arrive)
  - two WAV files become one TAF (converted in the browser with the box's
    encoder, taf_worker.js + opusenc.js), uploaded once, 2 chapters
  - TAF and audio together are refused, nothing is uploaded
  - choosing audio after a TAF replaces the TAF

Chrome via Playwright, the box API answered here.
"""
import asyncio
import io
import json
import math
import os
import struct
import sys
import wave

from playwright.async_api import async_playwright

HERE = os.path.dirname(os.path.abspath(__file__))
MAIN = os.path.join(HERE, "../../teddybox/main")
PAGE = open(os.path.join(MAIN, "setup.html"), encoding="utf-8").read()
WWW = os.path.join(MAIN, "www")
TAF = open(os.path.join(HERE, "sample_browser.taf"), "rb").read()
UID = "E00403500EEA5646"
CHROME = os.environ.get("CHROME", "/usr/bin/google-chrome")


def wav(seconds, freq):
    b = io.BytesIO()
    with wave.open(b, "wb") as w:
        w.setnchannels(1)
        w.setsampwidth(2)
        w.setframerate(48000)
        w.writeframes(b"".join(struct.pack("<h", int(8000 * math.sin(2 * math.pi * freq * i / 48000)))
                               for i in range(int(48000 * seconds))))
    return b.getvalue()


fails = 0


def check(what, ok):
    global fails
    print(("OK   " if ok else "FAIL ") + what)
    fails += not ok


async def main():
    uploads = []
    config = {"net_mode": "lan", "fw_version": "test", "hw": {}}
    tonies = {"total_mb": 1000, "free_mb": 900, "tonies": [], "seen": [{"uid": UID, "alias": "Test", "time": 1}]}

    async def route(r):
        u = r.request.url
        path = u.split("box.test", 1)[1].split("?")[0] if "box.test" in u else ""
        if path == "/":
            return await r.fulfill(body=PAGE, content_type="text/html")
        if path in ("/taf_worker.js", "/opusenc.js"):
            return await r.fulfill(body=open(os.path.join(WWW, path[1:]), "rb").read(), content_type="text/javascript")
        if path == "/api/tonie/upload":
            body = r.request.post_data_buffer or b""
            uploads.append(body)
            return await r.fulfill(body=json.dumps({"ok": True, "chapters": 2 if body[:4] != TAF[:4] or len(body) != len(TAF) else 1}),
                                   content_type="application/json")
        table = {"/api/config": config, "/api/tonies": tonies}
        if path in table:
            return await r.fulfill(body=json.dumps(table[path]), content_type="application/json")
        return await r.fulfill(status=404, body="")

    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path=CHROME, args=["--no-sandbox"])
        pg = await (await b.new_context(locale="de-DE")).new_page()
        errs = []
        pg.on("pageerror", lambda e: errs.append(str(e)))
        await pg.route("**/*", route)
        await pg.goto("http://box.test/#tonies")
        await pg.wait_for_timeout(800)
        await pg.fill("#tnuid", UID)

        a = {"name": "a.wav", "mimeType": "audio/wav", "buffer": wav(1.0, 440)}
        c = {"name": "b.wav", "mimeType": "audio/wav", "buffer": wav(0.5, 660)}
        t = {"name": "tonie.taf", "mimeType": "application/octet-stream", "buffer": TAF}

        await pg.set_input_files("#tnfile", [t, a])
        check("TAF and audio together are refused", "allein" in await pg.text_content("#tnstatus")
              and await pg.locator("#aulist li").count() == 0)

        await pg.set_input_files("#tnfile", [t])
        check("TAF alone: one entry, button 'Hochladen'", await pg.locator("#aulist li").count() == 1
              and (await pg.text_content("#tnbtn")).strip() == "Hochladen")
        await pg.click("#tnbtn")
        await pg.wait_for_function("document.getElementById('tnstatus').className.includes('ok')", timeout=10000)
        check("TAF uploaded byte for byte", len(uploads) == 1 and uploads[0] == TAF)

        await pg.set_input_files("#tnfile", [t])
        await pg.set_input_files("#tnfile", [c, a])
        names = await pg.eval_on_selector_all("#aulist .n", "l=>l.map(x=>x.firstChild.textContent)")
        check("audio after a TAF replaces it, sorted by name (%s)" % names, names == ["a.wav", "b.wav"]
              and "Umwandeln" in await pg.text_content("#tnbtn"))
        await pg.click("#tnbtn")
        await pg.wait_for_function("document.getElementById('tnstatus').className.match(/ok|err/)", timeout=60000)
        st = await pg.text_content("#tnstatus")
        up = uploads[-1] if len(uploads) == 2 else b""
        # TAF: 4-byte big-endian header length, protobuf header, 4096-byte pages of Ogg
        hl = struct.unpack(">I", up[:4])[0] if len(up) > 8 else 0
        check("audio converted and uploaded once as TAF (%s, %d bytes)" % (st, len(up)),
              len(uploads) == 2 and 0 < hl < 4096 and up[4096:4100] == b"OggS")
        check("list empty afterwards", await pg.locator("#aulist li").count() == 0)
        check("no script errors", not errs)
        await b.close()
    print("tonie_upload: %s" % ("all ok" if not fails else "%d FAILED" % fails))
    sys.exit(1 if fails else 0)


asyncio.run(main())
