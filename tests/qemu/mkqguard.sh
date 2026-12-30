#!/bin/bash
# QEMU test of who may do what on the setup page. mkqguard.sh run: build, start
# QEMU with port 18081 forwarded to the box's port 80, drive it with curl.
NAME=guard
QEMU_NET=1
. "$(dirname "$0")/common.sh"
qemu_prepare "$T/qemu_guard_test.c"
qemu_build
[ "$1" = run ] || exit 0
set +e
LOG=$WORK_BASE/teddybox-qemu-$NAME.log
timeout 300 "${QEMU:-qemu-system-xtensa}" -nographic -machine esp32s3 -drive file="$OUT",if=mtd,format=raw \
    -nic user,model=open_eth,hostfwd=tcp:127.0.0.1:18081-:80 > "$LOG" 2>&1 &
PID=$!
for i in $(seq 90); do grep -aq "GDTEST: READY" "$LOG" && break; sleep 1; done
B=http://127.0.0.1:18081
fail=0
t() { if eval "$2"; then echo "OK   $1"; else echo "FAIL $1: ${R:0:200}"; fail=1; fi; }
c() { R=$(curl -s -m 60 -w ' %{http_code} %{redirect_url}' "$@"); }
c "$B/api/config"
t "settings readable" '[[ "$R" == *"\"remote\":false"*" 200 " ]]'
c "$B/api/config" -H "Host: teddybox-ab12.local"
t "own name" '[[ "$R" == *" 200 " ]]'
c "$B/api/config" -H "Host: evil.example"
t "other host name refused" '[[ "$R" == *"\"ok\":false"*" 403 " ]]'
c "$B/" -H "Host: evil.example" -o /dev/null
t "page under another name: to the IP address" '[[ "$R" == *" 302 http://10.0.2.15/" ]]'
c "$B/" -o /dev/null
t "page itself" '[[ "$R" == *" 200 " ]]'
c "$B/api/ca/delete?for=boxine" -X POST -H "Origin: http://evil.example"
t "other web page refused" '[[ "$R" == *" 403 " ]]'
c "$B/api/ca/delete?for=boxine" -X POST -H "Origin: $B"
t "own page accepted" '[[ "$R" == *" 200 " ]]'
dd if=/dev/zero of="$WORK_BASE/guard.bin" bs=1k count=1500 status=none
c "$B/api/firmware" --data-binary @"$WORK_BASE/guard.bin" -H "Expect:"
t "firmware without the ear refused, answer arrives after 1.5 MB" '[[ "$R" == *"\"needs_ear\":true"*" 403 " ]]'
c "$B/api/firmware/fetch?tag=v0.7.7" -X POST
t "online update without the ear refused" '[[ "$R" == *"\"needs_ear\":true"*" 403 " ]]'
c "$B/backup/flash.bin"
t "backup without the ear refused" '[[ "$R" == *" 403 " ]]'
c "$B/test/remote"; c "$B/api/config"
t "started from afar: readable, page knows" '[[ "$R" == *"\"remote\":true"*" 200 " ]]'
c "$B/api/save" --data-binary '{"wifi_ssid":"x"}'
t "started from afar: saving refused" '[[ "$R" == *"\"needs_ear\":true"*" 403 " ]]'
c "$B/test/ear"; c "$B/api/ca/delete?for=boxine" -X POST
t "with the ear: accepted" '[[ "$R" == *" 200 " ]]'
c "$B/api/firmware" --data-binary @"$WORK_BASE/guard.bin" -H "Expect:"
t "with the ear: firmware looked at (and is none)" '[[ "$R" == *"\"ok\":false"* && "$R" != *needs_ear* ]]'
c "$B/api/backup/status"
t "status: released" '[[ "$R" == *"\"unlocked\":true"* ]]'
c "$B/test/stack"
t "stack of the web server: 2 KB left ($R)" '[ "${R%% *}" -gt 2000 ]'
t "no crash" '! grep -aq "Guru\|abort()\|Backtrace" "$LOG"'
kill $PID 2>/dev/null
[ $fail = 0 ] && echo "RESULT OK" || echo "RESULT FAIL"
exit $fail
