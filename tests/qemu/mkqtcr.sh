#!/bin/bash
# QEMU test of the remote control through teddyCloud (tc_remote.c).
# Needs a local teddyCloud (cloud access off) with its web API on 127.0.0.1:80.
#   mkqtcr.sh       build
#   mkqtcr.sh run   build and run
NAME=tcr
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_tcremote_test.c"
sed -i 's#/spiflash/cert/#/sdcard/CERT/#g' "$WORK/main/cloud.c"
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 150 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw -nic user,model=open_eth > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "TCRTEST: (ALL OK|FAILED)" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "TCRTEST|TC-Remote|Remote:" "$LOG"
grep -aq "TCRTEST: ALL OK" "$LOG"
