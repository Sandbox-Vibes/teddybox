#!/bin/bash
# QEMU test of the connection check of the setup page (cloud_check.c).
# Needs a local teddyCloud (cloud access off) on 127.0.0.1:443 and :80.
#   mkqcheck.sh       build
#   mkqcheck.sh run   build and run
NAME=check
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_cloudcheck_test.c"
sed -i 's#"/spiflash/cert/"#"/sdcard/CERT/"#' "$WORK/main/cloud_check.c"
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 240 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw -nic user,model=open_eth > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "CCTEST: (ALL OK|FAILED)" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "CCTEST|Check:" "$LOG"
grep -aq "CCTEST: ALL OK" "$LOG"
