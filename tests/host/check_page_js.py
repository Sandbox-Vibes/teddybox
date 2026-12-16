"""The scripts of the setup page and the plugin pages must parse: a single
unescaped quote in a translation (e.g. "manufacturer's" in a '...' string)
stops the whole page script, so the page shows no data and no tab works."""
import os, re, subprocess, sys, tempfile

ROOT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "../..")
pages = ["teddybox/main/setup.html", "teddycloud-plugin/teddybox/index.html", "teddycloud-plugin/teddybox/flash.html"]
scripts = ["teddycloud-plugin/teddybox/script.js", "teddycloud-plugin/teddybox/flash.js"]
fails = 0
for rel in pages + scripts:
    path = os.path.join(ROOT, rel)
    if not os.path.exists(path):
        continue
    src = open(path, encoding="utf-8").read()
    if rel.endswith(".html"):
        src = "\n".join(re.findall(r"<script(?![^>]*\bsrc=)[^>]*>(.*?)</script>", src, re.S))
    with tempfile.NamedTemporaryFile("w", suffix=".js", delete=False, encoding="utf-8") as f:
        f.write(src)
    r = subprocess.run(["node", "--check", f.name], capture_output=True, text=True)
    os.unlink(f.name)
    ok = r.returncode == 0
    fails += not ok
    print("%s %s" % ("ok  " if ok else "FAIL", rel))
    if not ok:
        print(r.stderr.strip().splitlines()[-1] if r.stderr.strip() else "")
sys.exit(1 if fails else 0)
