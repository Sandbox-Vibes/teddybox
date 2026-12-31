#!/bin/bash
# QEMU test of the requests TeddyBox sends to the manufacturer cloud itself:
# release of the box, claim, box settings (qemu_release_test.c). Runs against
# fake_manufacturer.py on 127.0.0.1:443 with certificates made here.
#   mkqrelease.sh       build
#   mkqrelease.sh run   build and run
NAME=release
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_release_test.c"
sed -i 's#/spiflash/cert/#/sdcard/CERT/#g' "$WORK/main/cloud.c"
C=$WORK/certs
mkdir "$C"
ca() { # <file> <name>
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 30 -subj "/CN=$2" -keyout "$C/$1.key" -out "$C/$1.pem" 2>/dev/null
}
signed() { # <file> <name> <extension>
    openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -subj "/CN=$2" -keyout "$C/$1.key" -out "$C/$1.csr" 2>/dev/null
    openssl x509 -req -in "$C/$1.csr" -CA "$C/manufacturer.pem" -CAkey "$C/manufacturer.key" -CAcreateserial -days 30 \
        -extfile <(echo "$3") -out "$C/$1.pem" 2>/dev/null
}
ca manufacturer "Test Manufacturer CA"
ca teddycloud "TeddyCloud Root CA"
signed server 10.0.2.2 "subjectAltName=IP:10.0.2.2"
signed wrong other.example "subjectAltName=DNS:other.example"
signed client a1b2c3d43a7f "extendedKeyUsage=clientAuth"
for n in manufacturer teddycloud client; do openssl x509 -in "$C/$n.pem" -outform DER -out "$C/$n.der"; done
openssl pkey -in "$C/client.key" -outform DER -out "$C/private.der"
python3 - "$C" > "$WORK/main/test_certs.h" <<'EOF'
import sys
for n in ("manufacturer", "teddycloud", "client", "private"):
    d = open(f"{sys.argv[1]}/{n}.der", "rb").read()
    print(f"static const unsigned char {n}_der[] = {{{','.join(map(str, d))}}};\nstatic const unsigned int {n}_der_len = {len(d)};")
EOF
qemu_build
[ "$1" = run ] || exit 0
python3 "$T/fake_manufacturer.py" 443 "$C" "$WORK/server.log" &
SRV=$!
LOG=$WORK/run.log
timeout "${QEMU_SECONDS:-240}" "${QEMU:-qemu-system-xtensa}" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw -nic user,model=open_eth > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null && ! grep -aqE "RESULT|abort\(\)|Guru" "$LOG"; do sleep 1; done
kill $PID $SRV 2>/dev/null
grep -aE "RELTEST|Release:|Claim|TCSET|RESULT|Guru|abort" "$LOG" || true
python3 - "$WORK/server.log" <<'EOF'
import json, sys
log = [json.loads(l) for l in open(sys.argv[1])]
fails = 0
def check(what, ok):
    global fails
    print("server:", "OK  " if ok else "FAIL", what)
    fails += not ok
rel = [l for l in log if l["step"] != "cloud"]
check("four connections for the releases, in order", [l["step"] for l in rel] == ["ok", "refuse", "wrong name", "silent"])
first = rel[0]
check("POST /v1/cloud-reset without a body", first.get("line") == "POST /v1/cloud-reset HTTP/1.1" and first["body"] == 0)
check("headers: " + ", ".join(first["headers"]), set(first["headers"]) == {"Host", "Content-Length", "X-Toniebox", "User-Agent", "Connection"})
check("the box certificate", first["client"] == "a1b2c3d43a7f")
check("the server with the wrong name got no request", "line" not in rel[2])
lines = [l.get("line", "") for l in log if l["step"] == "cloud"]
claims = [l for l in lines if "claim" in l]
check("one claim, the allowed one: %s" % claims, claims == ["GET /v1/claim/03000000500304E0 HTTP/1.1"])
check("no release from the cloud task", not any("cloud-reset" in l for l in lines))
known = ("/v1/time", "/v1/claim/")
check("nothing else asked", all(any(k in l for k in known) for l in lines))
sys.exit(fails)
EOF
grep -aq "RESULT OK" "$LOG"
