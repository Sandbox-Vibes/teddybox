#!/bin/bash
# QEMU decoder test: PCM bit exact against the same libopus on the PC
# (celt_host_reference.c), also after a jump into the middle of the stream
#   mkqcodec.sh       build
#   mkqcodec.sh run   build and run
NAME=codec
. "$(dirname "$0")/common.sh"
# from the end of the headers (2 pages) to the first page after the middle
read -r FROM TO < <(python3 -I - "$QEMU_MEDIA/music.ogg" <<'P'
import sys
d = open(sys.argv[1], 'rb').read()
second = d.index(b'OggS', 4)
print(d.index(b'OggS', second + 4), d.index(b'OggS', len(d) // 2))
P
)
qemu_prepare /dev/null
sed -e "s/JUMP_FROM/$FROM/; s/JUMP_TO/$TO/" "$T/qemu_codec_test.c" > "$WORK/main/qemu_mem_test.c"
qemu_build
[ "$1" = run ] || exit 0

# the reference calculates like the 32 bit chip
O=$WORK/components/opus_celt
sed -i 's/#define OPUS_FAST_INT64 1/#define OPUS_FAST_INT64 0/' "$O/opus/celt/arch.h"
SRCS=$(sed -n '/SRCS/,/INCLUDE_DIRS/p' "$O/CMakeLists.txt" | grep -o '[^ ]*\.c' | sed "s#\${OPUS}#$O/opus#; s#^silk_stubs#$O/silk_stubs#")
gcc -w -O2 -DFIXED_POINT=1 -DOPUS_BUILD=1 -DVAR_ARRAYS=1 -DDISABLE_FLOAT_API=1 -DHAVE_LRINT=1 -DHAVE_LRINTF=1 \
    -include "$O/opus_rename.h" -I"$O"/opus/{include,celt,silk,src} -I"$O/opus" -I"$REPO/teddybox/main" \
    $SRCS "$REPO/teddybox/main/ogg_demux.c" "$T/celt_host_reference.c" -lm -o "$WORK/celt_reference"

LOG=$WORK_BASE/teddybox-qemu-$NAME.log
QEMU=${QEMU:-qemu-system-xtensa}
timeout 300 "$QEMU" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw > "$LOG" 2>&1 &
PID=$!
while kill -0 $PID 2>/dev/null; do
    grep -aqE "CODECTEST: done|Rebooting" "$LOG" && break
    sleep 1
done
kill $PID 2>/dev/null
grep -a "CODECTEST" "$LOG"
FAILED=0
check() { # name in the log, arguments for the reference
    local want
    want=$("$WORK/celt_reference" "${@:2}")
    grep -aqF "CODECTEST: $1: $want," "$LOG" || { FAILED=$((FAILED + 1)); echo "$1: expected $want"; }
}
check "jingle" "$QEMU_MEDIA/jingle.ogg"
check "music" "$QEMU_MEDIA/music.ogg"
check "music, odd pieces" "$QEMU_MEDIA/music.ogg"
check "seek" "$QEMU_MEDIA/music.ogg" "$FROM" "$TO"
[ $FAILED = 0 ] && echo "RESULT OK" || { echo "RESULT FAIL ($FAILED failed)"; exit 1; }
