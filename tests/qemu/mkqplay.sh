#!/bin/bash
# QEMU test of playback.c with our own pipeline, I2S driver and DAC replaced
#   mkqplay.sh       build
#   mkqplay.sh run   build and run
NAME=play
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_play_test.c"
python3 "$T/make_test_taf.py" "$WORK/main/music.ogg.taf" "$QEMU_MEDIA/music.ogg"
mv "$WORK/main/music.ogg.taf" "$WORK/main/music.ogg"
# the same audio with the length teddyCloud announces for a stream
python3 "$T/make_test_taf.py" "$WORK/main/speech.ogg" "$QEMU_MEDIA/music.ogg" 1694498818 2147479551
for f in i2s_new_channel i2s_channel_init_std_mode i2s_channel_register_event_callback i2s_channel_enable \
    i2s_channel_write dac3100_headset_detected dac3100_set_output dac3100_set_mute board_headset_irq ledman_change \
    nfc_get_current_uid cloud_is_enabled cloud_is_ready cloud_content_download; do
    echo "target_link_libraries(\${COMPONENT_LIB} INTERFACE \"-Wl,--wrap=$f\")" >> "$WORK/main/CMakeLists.txt"
done
qemu_build
[ "$1" = run ] || exit 0
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 400 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "PLAYTEST: RESULT" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -aE "PLAYTEST" "$LOG"
grep -aq "PLAYTEST: RESULT OK" "$LOG"
