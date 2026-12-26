#!/bin/bash
# QEMU test: playback start after a failed pipeline start (pipeline_reset.c)
#   mkqstartfail.sh       build
#   mkqstartfail.sh run   build and run
NAME=startfail
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_startfail_test.c"
# the decoder elements belong to ESP-ADF's pipeline
echo '# CONFIG_TEDDYBOX_OWN_PIPELINE is not set' >> "$WORK/sdkconfig.defaults"
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 120 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "SFTEST: (ALL OK|FAILED)" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "SFTEST|already started|Error creating" "$LOG"
grep -aq "SFTEST: ALL OK" "$LOG"
