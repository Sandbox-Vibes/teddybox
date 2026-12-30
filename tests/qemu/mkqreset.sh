#!/bin/bash
# QEMU test of the factory reset (factory_reset.c) with the real FAT, NVS and
# FreeRTOS: files, settings and networks gone, the original's values back,
# stack of its task. Power failures: tests/host/reset_sim
#   mkqreset.sh       build
#   mkqreset.sh run   build and run
NAME=reset
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_reset_test.c"
qemu_build
if [ "$1" = run ]; then
    timeout "${QEMU_SECONDS:-120}" "${QEMU:-qemu-system-xtensa}" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw | tee "$WORK/run.log" | grep -a "RESETTEST\|Reset:\|RESULT"
fi
