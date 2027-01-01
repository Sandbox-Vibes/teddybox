#!/usr/bin/env python3
"""README screenshots with made-up data (no box, no real names or keys):

  docs/images/setup-light.png, setup-dark.png   setup page, its four tabs
  docs/images/plugin.png                        teddyCloud plugin, one box
  docs/images/installer.png                     plugin installer, steps 3-4

The setup page comes straight from teddybox/main/setup.html with its API
answered here. The plugin pages need the local teddyCloud serving the
plugin (PLUGIN_URL, default http://127.0.0.1/plugins/teddybox/); their
teddyCloud API calls are answered here too.

  python3 tests/web/screenshots.py [outdir]
"""
import asyncio
import json
import os
import sys
import time

from PIL import Image
from playwright.async_api import async_playwright

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
sys.path.insert(0, os.path.join(ROOT, "tests/host"))
from install_images import app, flash  # noqa: E402

OUT = sys.argv[1] if len(sys.argv) > 1 else os.path.join(ROOT, "docs/images")
SETUP = open(os.path.join(ROOT, "teddybox/main/setup.html"), encoding="utf-8").read()
PLUGIN_URL = os.environ.get("PLUGIN_URL", "http://127.0.0.1/plugins/teddybox/")
PLUGIN_DIR = os.environ.get("PLUGIN_DIR", "/tmp/tc/data/www/plugins/teddybox")
CHROME = os.environ.get("CHROME", "/usr/bin/google-chrome")
VERSION = os.environ.get("TB_VERSION", "v0.7.5")
BOX = "a1b2c3d43a7f"
W, H = 390, 860

CONFIG = {
    "wifi_ssid": "HomeNet", "cloud_host": "teddycloud.local", "cloud_port": 443, "cloud_host_away": "", "cloud_port_away": 443, "tc_web_port": 80, "ca_custom": True,
    "ca": {"name": "TeddyCloud Root CA", "until": "2045-01-01", "flash": False, "teddycloud": True},
    "boxine_ca": {"name": "Manufacturer CA", "until": "2040-12-31", "flash": True, "teddycloud": False},
    "mqtt_host": "", "mqtt_port": 1883, "mqtt_user": "", "mqtt_pass_set": False,
    "lang_id": 1, "volume_max": 75, "volume_max_hdp": 50, "volume_min_db": -20, "tc_box_settings": True,
    "idle_timeout": 180, "speaker_eq": "tuned", "led_brightness": 2, "slap": 3, "slap_reverse": False,
    "ears_poweroff": True, "text_lang": "en", "tilt": 3, "update_hour": 3, "update_battery": 30,
    "freshness_interval": 60, "decoder": "celt", "cpu_mhz": 160, "download_playing": 64, "readahead": True,
    "rtnl": True, "fw_version": VERSION, "fw_slot": "ota_1", "boxine_fallback": False, "boxine_ca_custom": False,
    "user_agent_original": False, "ap_ssid": "TeddyBox-3A7F", "net_mode": "lan", "update_repo": "Sandbox-Vibes/teddybox",
    "lan_ip": "192.168.10.57", "mdns": "teddybox-3a7f.local", "box_id": BOX,
    "volume_default": 40, "tc_remote": True, "claim": False, "mqtt_topic": "", "ha_discovery_prefix": "homeassistant",
    "timezone": "CET-1CEST,M3.5.0,M10.5.0/3", "mem_log": True,
    "hw": {"sd": True, "sd_mb": 30420, "sd_free_mb": 24580, "sd_cluster_kb": 32, "sd_fs": "FAT32", "dac": True,
           "accel": True, "accel_part": "LIS3DH", "nfc": True},
}
TONIES = {"total_mb": 30420, "free_mb": 24580, "tonies": [
    {"uid": "E00403500EEA5646", "alias": "", "tc_name": "Bedtime Stories – Volume 2", "state": "ok", "size": 31457280,
     "tmp": -1, "audio_id": 1673424674, "chapters": 8, "own": False, "bad": False, "stream": False},
    {"uid": "E0040350112B7C01", "alias": "Grandpa's Songs", "tc_name": "", "state": "ok", "size": 4613734, "tmp": -1,
     "audio_id": 1795436689, "chapters": 1, "own": True, "bad": False, "stream": False},
    {"uid": "E00403501A903DC4", "alias": "", "tc_name": "", "state": "partial", "size": -1, "tmp": 12582912,
     "audio_id": 0, "chapters": 0, "own": False, "bad": False, "stream": False},
], "seen": [{"uid": "E00403500EEA5646", "alias": "Bedtime Stories – Volume 2", "time": 1795900000}]}
SCAN = [{"ssid": "HomeNet", "rssi": -48, "secure": True}, {"ssid": "HomeNet-Guest", "rssi": -60, "secure": True},
        {"ssid": "Neighbour", "rssi": -80, "secure": True}]
OFWPATCH = {"ofw_found": True, "ofw_valid": True, "names_api": 1, "names_rtnl": 1, "patched": False,
            "host": "teddycloud.local", "flash_ca_teddycloud": False, "boxine_ca_saved": True, "port_ok": True,
            "suggest": "teddycloud.local", "unlocked": False}
CHECK = {"running": False, "items": [
    {"k": "certs", "st": "ok", "c": "certs_ok", "a": [BOX.upper(), "2049-11-30"], "msg": ""},
    {"k": "ca", "st": "ok", "c": "ca_ok", "a": ["TeddyCloud Root CA", "/sdcard/teddybox/ca.der"], "msg": ""},
    {"k": "net", "st": "ok", "c": "net_ok", "a": ["", ""], "msg": ""},
    {"k": "dns", "st": "ok", "c": "dns_ok", "a": ["teddycloud.local", "192.168.10.20"], "msg": ""},
    {"k": "tls", "st": "ok", "c": "tls_ok", "a": ["teddycloud.local:443", ""], "msg": ""},
    {"k": "time", "st": "ok", "c": "time_ok", "a": ["2026-11-29 10:12", ""], "msg": ""}]}
RELEASE = {"tag_name": VERSION, "html_url": "https://github.com/Sandbox-Vibes/teddybox/releases/tag/" + VERSION}


def status_json():
    now = int(time.time())
    return {"v": 1, "id": BOX, "fw": VERSION, "ts": now, "uptime": 5400, "online": True, "ip": "192.168.10.57",
            "interval": 30, "poll": 5, "cmd_done": 0, "crash": False,
            "state": {"status": "playing", "tonie": "E00403500EEA5646", "tonie_name": "Bedtime Stories – Volume 2",
                      "audio_id": 1673424674, "chapter": 3, "chapters": 8, "volume": 50, "battery_mv": 4020,
                      "battery": 68, "battery_state": "ok", "charging": False, "headphones": False, "rssi": -52,
                      "speaker_eq": "Optimized", "led": 2, "slap": 3, "tilt": 3, "slap_reverse": False, "progress": 34,
                      "chapter_progress": 61, "position": "10.2", "duration": "30.1", "download": None,
                      "sleep_timer": 0},
            "diag": {"free_kb": 61, "min_free_kb": 24, "boot": time.strftime("%Y-%m-%dT%H:%M:%S+00:00", time.gmtime(now - 5400)),
                     "reset": "power on", "slot": "ota_1", "update": "03:12: everything up to date"},
            "settings": {"volume_max": 75, "volume_max_hdp": 50, "volume_min_db": -20, "speaker_eq": 2, "led": 2,
                         "slap": 3, "tilt": 3, "slap_reverse": 0, "idle_timeout": 180, "ears_poweroff": 1,
                         "tc_log": 0, "tc_firmware": 0}}


def js(route, body, status=200):
    return route.fulfill(status=status, content_type="application/json", body=json.dumps(body))


async def setup_route(route):
    u = route.request.url
    path = u.split("box.test", 1)[1].split("?")[0] if "box.test" in u else ""
    if "api.github.com" in u:
        return await js(route, RELEASE)
    if path in ("/", ""):
        return await route.fulfill(body=SETUP, content_type="text/html")
    table = {"/api/config": CONFIG, "/api/tonies": TONIES, "/api/scan": SCAN, "/api/ofwpatch": OFWPATCH,
             "/api/backup/status": {"unlocked": False, "waiting": False, "flash_size": 8388608}}
    if path in table:
        return await js(route, table[path])
    if path == "/api/cloudcheck":
        return await js(route, CHECK)
    if path == "/api/crashlog":
        return await route.fulfill(body="", content_type="text/plain")
    return await route.fulfill(status=404, body="")


async def setup_shots(b, dark):
    shots = []
    for tab in ("net", "box", "tonies", "sys"):
        ctx = await b.new_context(locale="en-US", viewport={"width": W, "height": H}, device_scale_factor=2,
                                  color_scheme="dark" if dark else "light")
        pg = await ctx.new_page()
        await pg.route("**/*", setup_route)
        await pg.goto("http://box.test/")
        await pg.wait_for_timeout(900)
        await pg.click('.tabs button[data-tab="%s"]' % tab)
        await pg.wait_for_timeout(700)
        p = "/tmp/shot_%s.png" % tab
        await pg.screenshot(path=p)
        shots.append(p)
        await ctx.close()
    return shots


def combine(paths, out, bg):
    ims = [Image.open(p) for p in paths]
    gap = 40
    w = sum(i.width for i in ims) + gap * (len(ims) + 1)
    h = max(i.height for i in ims) + gap * 2
    c = Image.new("RGB", (w, h), bg)
    x = gap
    for i in ims:
        c.paste(i, (x, gap))
        x += i.width + gap
    c = c.resize((w // 2, h // 2), Image.LANCZOS)
    c.save(out, optimize=True)
    print("wrote", out, c.size)


async def plugin_route(route):
    u = route.request.url
    if "api.github.com" in u:
        return await js(route, RELEASE)
    if "/api/getBoxes" in u:
        return await js(route, {"boxes": [{"ID": BOX.upper(), "commonName": BOX.upper(), "boxName": "Kids' room"}]})
    if "/content/teddybox/" in u:
        if "/status.json" in u:
            return await js(route, status_json())
        if "/cmd.json" in u:
            return await js(route, {"v": 1, "cmds": []})
        return await route.fulfill(status=404, body="")
    if "/api/fileUpload" in u:
        return await js(route, {})
    return await route.continue_()


async def plugin_shots(b):
    ctx = await b.new_context(locale="en-US", viewport={"width": 1000, "height": 900}, device_scale_factor=2)
    pg = await ctx.new_page()
    await pg.route("**/*", plugin_route)
    await pg.goto(PLUGIN_URL + "index.html")
    await pg.wait_for_timeout(2500)
    await pg.screenshot(path=os.path.join("/tmp", "plugin_full.png"), full_page=True)
    img = Image.open("/tmp/plugin_full.png")
    img = img.crop((0, 0, img.width, min(img.height, 2 * 1500)))
    img = img.resize((img.width // 2, img.height // 2), Image.LANCZOS)
    img.save(os.path.join(OUT, "plugin.png"), optimize=True)
    print("wrote plugin.png", img.size)
    await ctx.close()

    # installer: steps 3 and 4 with a made-up backup (TeddyBox in ota_1 booting, original in ota_2)
    data = {"shot_backup.bin": flash([app("toniebox-esp32-pd", "v5.235.0"), app("teddybox", "v0.7.4"),
                                      app("toniebox-esp32-eu", "v5.235.0")], 1, {"EU": "ota_2", "PD": "ota_0", "FREE": "ota_1"}),
            "shot_tb.bin": app("teddybox", VERSION, size=0x1000)}
    for n, d in data.items():
        open(os.path.join(PLUGIN_DIR, n), "wb").write(d)
    try:
        ctx = await b.new_context(locale="en-US", viewport={"width": 900, "height": 900}, device_scale_factor=2)
        pg = await ctx.new_page()
        await pg.route("https://**", lambda r: r.abort())
        await pg.goto(PLUGIN_URL + "flash.html?test")
        await pg.wait_for_timeout(800)
        await pg.evaluate("""async()=>{const g=async n=>new Uint8Array(await (await fetch(n)).arrayBuffer());
            document.getElementById('s2').classList.remove('off');document.getElementById('s2').classList.add('done');
            document.getElementById('st2').textContent='Saved as toniebox-%s-backup.bin. teddyCloud: backup stored, certificates taken over.';
            document.getElementById('st2').className='status ok';
            document.getElementById('st1').textContent='Connected: ESP32-S3 (QFN56) (revision v0.2), MAC a1:b2:c3:d4:3a:7f';
            document.getElementById('st1').className='status ok';document.getElementById('s1').classList.add('done');
            window.teddyboxTest.setBackup(await g('shot_backup.bin'));
            window.teddyboxTest.useFirmware(await g('shot_tb.bin'),'teddybox-%s.bin')}""" % (BOX, VERSION))
        await pg.wait_for_timeout(400)
        await pg.screenshot(path="/tmp/installer_full.png", full_page=True)
        img = Image.open("/tmp/installer_full.png")
        img = img.resize((img.width // 2, img.height // 2), Image.LANCZOS)
        img.save(os.path.join(OUT, "installer.png"), optimize=True)
        print("wrote installer.png", img.size)
        await ctx.close()
    finally:
        for n in data:
            os.remove(os.path.join(PLUGIN_DIR, n))


async def main():
    os.makedirs(OUT, exist_ok=True)
    async with async_playwright() as p:
        b = await p.chromium.launch(executable_path=CHROME, args=["--no-sandbox"])
        combine(await setup_shots(b, False), os.path.join(OUT, "setup-light.png"), (240, 234, 224))
        combine(await setup_shots(b, True), os.path.join(OUT, "setup-dark.png"), (16, 18, 24))
        if "--setup-only" not in sys.argv:
            await plugin_shots(b)
        await b.close()


asyncio.run(main())
