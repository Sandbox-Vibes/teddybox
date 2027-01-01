#!/bin/bash
# QEMU test of the address for outside (cloud_host_away): name sent, CA
# checked, used while the address at home does not answer, back home again.
#   mkqaway.sh       build
#   mkqaway.sh run   build and run; TC_ADDR = local teddyCloud, cloud access
#                    off (default 127.0.0.1:443); needs port 53/udp, so root
NAME=away
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_away_test.c"
sed -i 's#/spiflash/cert/#/sdcard/CERT/#g' "$WORK/main/cloud.c" "$WORK/main/cloud_check.c"
sed -i 's/^#define AWAY_PROBE_MS .*/#define AWAY_PROBE_MS 5000/' "$WORK/main/cloud_internal.h"
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
GO=$WORK/go
mkfifo "$GO"
python3 "$T/sni_relay.py" tc.away.test "${TC_ADDR:-127.0.0.1:443}" < "$GO" > "$LOG.relay" 2>&1 &
RELAY=$!
exec 9> "$GO"
timeout 240 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw -nic user,model=open_eth > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aq "AWTEST: open home" "$LOG" && [ -z "$opened" ] && opened=1 && echo >&9
    grep -aqE "AWTEST: (ALL OK|FAILED)" "$LOG" && break
    sleep 1
done
kill $PID $RELAY 2>/dev/null
grep -aE "AWTEST|Check:|Cloud:" "$LOG"
cat "$LOG.relay"
grep -aq "AWTEST: ALL OK" "$LOG"
