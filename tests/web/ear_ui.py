"""The setup page asks for the small ear (setup.html, made-up box, no hardware):
before a firmware is installed, and before every change if the setup was started
from afar. Needs Playwright with Chromium. CHROME: another browser."""
import asyncio
import json
import os
import sys

from playwright.async_api import async_playwright

PAGE = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "../../teddybox/main/setup.html"), encoding="utf-8").read()
SHOT = os.environ.get("SHOT")
bad = 0


def check(what, ok):
    global bad
    bad += not ok
    print(("OK   " if ok else "FAIL ") + what)


class Box:
    def __init__(self, remote):
        self.remote, self.unlocked, self.polls, self.press_after, self.other, self.posts = remote, False, None, None, False, []

    async def route(self, route):
        r = route.request
        path = r.url.split("box.test", 1)[1].split("?")[0] if "box.test" in r.url else ""

        async def js(o, status=200):
            await route.fulfill(status=status, content_type="application/json", body=json.dumps(o))
        if path == "/":
            return await route.fulfill(body=PAGE, content_type="text/html")
        if path == "/api/config":
            return await js({"wifi_ssid": "home", "net_mode": "ap", "remote": self.remote, "fw_version": "v0.7.8", "mqtt_pass_set": True, "mqtt_host": "ha.local"})
        if path == "/api/backup/unlock":
            self.polls = 0
            return await js({})
        if path == "/api/backup/status":
            waiting = self.polls is not None and not self.other
            if waiting:
                self.polls += 1
                if self.press_after is None:
                    waiting = self.polls < 200
                elif self.press_after == 0:
                    waiting = self.polls < 3
                elif self.polls > self.press_after:
                    self.unlocked, self.polls, waiting = True, None, False
            return await js({"unlocked": self.unlocked, "waiting": waiting, "other": self.other, "flash_size": 8388608})
        if r.method == "POST":
            self.posts.append(path)
            return await js({"ok": True, "chapters": 1})
        return await route.fulfill(status=404, body="")


async def main():
    async with async_playwright() as p:
        b = await p.chromium.launch(**({"executable_path": os.environ["CHROME"]} if "CHROME" in os.environ else {}))

        async def open_page(remote, lang="de-DE"):
            box = Box(remote)
            ctx = await b.new_context(locale=lang, viewport={"width": 390, "height": 844}, device_scale_factor=2)
            pg = await ctx.new_page()
            pg.on("pageerror", lambda e: check("page error: %s" % e, False))
            pg.on("dialog", lambda d: asyncio.ensure_future(d.accept()))
            await pg.route("**/*", box.route)
            await pg.goto("http://box.test/")
            await pg.wait_for_timeout(500)
            return box, pg

        async def upload(pg):
            await pg.click('.tabs button[data-tab="sys"]')
            await pg.set_input_files("#fwfile", {"name": "teddybox.bin", "mimeType": "application/octet-stream", "buffer": b"\xe9" * 100})
            await pg.click("#fwbtn")
            await pg.wait_for_timeout(400)

        # started with the ear: only the firmware asks
        box, pg = await open_page(False)
        check("no note when started at the box", not await pg.is_visible("#remotenote"))
        await upload(pg)
        check("firmware: the page asks for the ear, nothing sent yet", await pg.is_visible("#earbox") and not box.posts)
        await pg.click("#earcancel")
        await pg.wait_for_timeout(1000)
        check("cancelled: nothing sent, button usable", not box.posts and not await pg.is_visible("#earbox") and await pg.is_enabled("#fwbtn"))
        box.press_after, box.polls = 0, None
        await upload(pg)
        await pg.wait_for_timeout(3000)
        check("nobody presses: nothing sent", not box.posts and "Kein Ohr" in await pg.text_content("#fwstatus"))
        box.other, box.polls = True, None
        await upload(pg)
        await pg.wait_for_timeout(500)
        check("another device waits: said so", not box.posts and "anderes Gerät" in await pg.text_content("#fwstatus"))
        box.other, box.press_after, box.polls = False, 2, None
        await upload(pg)
        await pg.wait_for_timeout(3000)
        check("ear pressed: firmware sent once", box.posts == ["/api/firmware"] and not await pg.is_visible("#earbox"))

        box, pg = await open_page(False)
        await pg.click("#save")
        await pg.wait_for_timeout(500)
        check("saving does not ask", box.posts == ["/api/save"])

        # started from afar
        for lang in ("de-DE", "en-US"):
            box, pg = await open_page(True, lang)
            note = await pg.text_content("#remotenote")
            check("%s: note" % lang, await pg.is_visible("#remotenote") and ("aus der Ferne" if lang[0] == "d" else "from afar") in note)
            box.press_after = 3
            await pg.click("#save")
            await pg.wait_for_timeout(900)
            check("%s: saving asks" % lang, await pg.is_visible("#earbox") and not box.posts)
            title = await pg.text_content("#eartitle")
            check("%s: translated" % lang, ("kleine Ohr" if lang[0] == "d" else "small ear") in title)
            if SHOT:
                await pg.screenshot(path=SHOT + lang[:2] + ".png")
            await pg.wait_for_timeout(3000)
            check("%s: then saved" % lang, box.posts == ["/api/save"])
        await b.close()
    print("%d failed" % bad)
    return bad


sys.exit(1 if asyncio.run(main()) else 0)
