#!/bin/bash
# QEMU test of the I2C bus, DAC, accelerometer and SD card drivers with
# nothing connected
#   mkqboard.sh       build
#   mkqboard.sh run   build and run
NAME=board
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_board_test.c"
sed -i 's/REQUIRES toniebox /REQUIRES toniebox tb_i2c /' "$WORK/main/CMakeLists.txt"
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 120 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "BOARDTEST: RESULT|Rebooting" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "BOARDTEST|Guru|Backtrace|assert" "$LOG"
grep -aq "BOARDTEST: RESULT OK" "$LOG"
