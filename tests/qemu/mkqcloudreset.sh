#!/bin/bash
# QEMU test of the message to teddyCloud before a factory reset
# (cloud_reset.c, qemu_cloudreset_test.c), against fake_teddycloud.py on
# 127.0.0.1 with certificates made here.
#   mkqcloudreset.sh       build
#   mkqcloudreset.sh run   build and run
NAME=cloudreset
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_cloudreset_test.c"
sed -i 's#/spiflash/cert/#/sdcard/CERT/#g' "$WORK/main/cloud.c"
C=$WORK/certs
mkdir "$C"
ca() { # <file> <name>
    openssl req -x509 -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -days 30 -subj "/CN=$2" -keyout "$C/$1.key" -out "$C/$1.pem" 2>/dev/null
}
signed() { # <file> <name> <ca>
    openssl req -newkey ec -pkeyopt ec_paramgen_curve:prime256v1 -nodes -subj "/CN=$2" -keyout "$C/$1.key" -out "$C/$1.csr" 2>/dev/null
    openssl x509 -req -in "$C/$1.csr" -CA "$C/$3.pem" -CAkey "$C/$3.key" -CAcreateserial -days 30 -out "$C/$1.pem" 2>/dev/null
}
ca teddycloud "TeddyCloud Root CA"
ca another "Another CA"
signed server "TeddyCloud Server" teddycloud
signed other "TeddyCloud Server" another
ca client "b'aabbccddeeff'"
for n in teddycloud another client; do openssl x509 -in "$C/$n.pem" -outform DER -out "$C/$n.der"; done
openssl pkey -in "$C/client.key" -outform DER -out "$C/private.der"
python3 - "$C" > "$WORK/main/test_certs.h" <<'EOF'
import sys
for n in ("teddycloud", "another", "client", "private"):
    d = open(f"{sys.argv[1]}/{n}.der", "rb").read()
    print(f"static const unsigned char {n}_der[] = {{{','.join(map(str, d))}}};\nstatic const unsigned int {n}_der_len = {len(d)};")
EOF
qemu_build
[ "$1" = run ] || exit 0
python3 "$T/fake_teddycloud.py" "$C" "$WORK/server.log" &
SRV=$!
LOG=$WORK/run.log
timeout "${QEMU_SECONDS:-240}" "${QEMU:-qemu-system-xtensa}" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw -nic user,model=open_eth > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null && ! grep -aqE "RESULT|abort\(\)|Guru" "$LOG"; do sleep 1; done
kill $PID $SRV 2>/dev/null
grep -aE "CRTEST|CloudReset:|RESULT|Guru|abort" "$LOG" || true
python3 - "$WORK/server.log" <<'EOF'
import json, sys
log = [json.loads(l) for l in open(sys.argv[1])]
fails = 0
def check(what, ok):
    global fails
    print("server:", "OK  " if ok else "FAIL", what)
    fails += not ok
got = [l for l in log if "line" in l]
check("the requests: %s" % [(l["port"], l["step"]) for l in got], [(l["port"], l["step"]) for l in got] ==
      [(443, "ok"), (443, "refuse"), (443, "silent"), (443, "ok"), (8443, "ok"), (8443, "ok")])
check("another server never got one (only the probe and a handshake)", len([l for l in log if l["port"] == 4443]) == 2)
check("POST /v1/cloud-reset without a body", all(l["line"] == "POST /v1/cloud-reset HTTP/1.1" and l["body"] == 0 for l in got))
check("its headers", all(set(l["headers"]) == {"Host", "Content-Length", "X-Toniebox", "User-Agent", "Connection"} for l in got))
check("the box certificate", all(l["client"] == "b'aabbccddeeff'" for l in got))
sys.exit(fails)
EOF
grep -aq "RESULT OK" "$LOG"
