#!/bin/bash
# QEMU test of our own audio pipeline (pb_pipe_own.c), I2S driver replaced
#   mkqpipe.sh       build
#   mkqpipe.sh run   build and run
NAME=pipe
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_pipe_test.c"
echo 'CONFIG_TEDDYBOX_OWN_PIPELINE=y' >> "$WORK/sdkconfig.defaults"
for f in new_channel channel_init_std_mode channel_register_event_callback channel_enable channel_write; do
    echo "target_link_libraries(\${COMPONENT_LIB} INTERFACE \"-Wl,--wrap=i2s_$f\")" >> "$WORK/main/CMakeLists.txt"
done
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 180 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "PIPETEST: RESULT" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "PIPETEST" "$LOG"
grep -aq "PIPETEST: RESULT OK" "$LOG"
