# QEMU tests

Firmware variants that replace `app_main()` with a test (`qemu_*_test.c`) and
run in Espressif's QEMU (`qemu-system-xtensa -machine esp32s3`). Each
`mk*.sh` copies `teddybox/` to `$WORK_BASE/teddybox-qemu-<name>`, applies
`qemu_variant.py` (test entry point, Open Ethernet for networking, embedded
media), builds it, patches out the ADC calibration QEMU does not have
(`qemu_patch.py`) and writes a flash image with the test app at 0x3a0000.

| script | test | needs |
|---|---|---|
| `mkqcodec.sh` | CELT and ESP-ADF decoder, seek; CELT bit exact against `celt_host_reference.c` (host libopus build with `OPUS_FAST_INT64=0`) | |
| `mkqstream.sh` | teddyCloud streams: detection, no `Range` for a left-over stream, no resume, `.tmp` deleted, transfer end recorded; a complete file with an odd length is kept as a figure; a server that pauses for 5 s (nothing lost) and one that goes silent (figure taken off: ends at once) | `fake_stream_server.py 4444 <server cert> <server key>` running (the local teddyCloud's server certificate, so the box trusts it) |
| `mkqresume.sh` | automatic resume after lost connections, abort while waiting | as `mkqdl.sh`, plus `cut_proxy.py 4443 127.0.0.1 443 50000` running (cuts every connection after 50 KB) |
| `mkqdl.sh` | downloads: abort, resume, `.tmp` handling, migration | a local teddyCloud with cloud access off, client certificate in the assets FAT under `CERT/` |
| `mkqofw.sh` | teddyCloud patch of the original firmware: names, checksum, SHA-256, CA; undo byte for byte, also after an interrupted run (`run` builds and runs) | the original firmware in a slot of the base image, CA and client certificate under `CERT/` |
| `mkqreset.sh` | factory reset: files, tokens, settings and networks gone (the password also from the flash), the original's values back, with and without the SD card, stack of its task (`run` builds and runs) | |
| `mkqcloudreset.sh` | message to teddyCloud before a factory reset: sent once, at home or to the address for outside, nothing sent with a CA that is not teddyCloud's, refused, unanswered, stack and heap (`run` builds and runs) | starts `fake_teddycloud.py` on 127.0.0.1, ports 443, 8443 and 4443 free |
| `mkqaway.sh` | address away from home (`cloud_host_away`): server name sent, certificate for another name accepted, one of another CA refused, used while nothing answers at home, back home again, heap (`run` builds and runs) | as `mkqdl.sh`, `TC_ADDR` of the local teddyCloud, root for `sni_relay.py` (DNS on port 53) |
| `mkqtcr.sh` | remote control through teddyCloud: status.json, crash.txt, commands from cmd.json once and in id order, old commands skipped, last status before power off (`run` builds and runs) | as `mkqdl.sh`, teddyCloud web API on 127.0.0.1:80 |
| `mkqra.sh` | read-ahead: SD hangs, seek, growing file, ending during a hang | |
| `mkqstartfail.sh` | playback start after a failed pipeline start (no RAM for the decoder task): the old reset left the pipeline dead, `pipeline_reset.c` makes the next run decode again (`run` builds and runs) | |
| `mkqplay.sh` | `playback.c`: play and play-with-token right after each other (figure on the box at power on), also while a TLS handshake holds the memory gate, taken off and put back; a figure to its end, three times; played while it downloads; a live stream that stalls, ends, is requested again and is taken off (`run` builds and runs) | |
| `mkqpipe.sh` | the audio pipeline with a replaced I2S driver: PCM bit exact against `celt_host_reference.c` (plus 20480 zeros), 300 stops at random moments, second start, stack and heap (`run` builds and runs) | |
| `mkqtcset.sh` | box settings from teddyCloud: baseline, change taken over, box change stays (`run` drives teddyCloud's web API) | as `mkqdl.sh`, teddyCloud web API on 127.0.0.1:80 |
| `mkqtonies.sh` | Figures tab: list, upload (good, damaged, too short, made in the browser), protection, delete; TAF encoder files served gzip; crash log view/delete (`run` drives it with curl through a port forward) | |
| `mkqguard.sh` | who may do what on the setup page: other host names and web pages refused, firmware and changes after a start from afar only with the small ear, stack of the web server (`run` drives it with curl through a port forward) | |
| `mkqmaint.sh` | nightly update report: a run that did not end normally is reported with its step, a normal end keeps its result, a changed hour is planned again, German texts with `text_language = de` (`run` starts QEMU) | — |
| `mkqnames.sh` | figure names from teddyCloud's web API, no name where it has none, own name wins, waits while memory is short, stack use of lookup and fetch (`run` adds a custom figure to the local teddyCloud and restores it) | teddyCloud web API on 127.0.0.1:80 (`TC_DIR`, default `/tmp/tc`) |
| `mkqcrash.sh` | crash dump: crash on purpose, restart, summary logged and written once to `tb_crash.txt` | |
| `mkqv.sh` | SHA-1 check of TAF files, rename to `.bad` | `TAF=` a small TAF file (< 300 KB) |
| `mkqrtnl.sh` | RTNL events reach teddyCloud (`run` reads teddyCloud's `/api/sse`) | as `mkqdl.sh`, teddyCloud web API on 127.0.0.1:80 |
| `mkqtw.sh` | task watchdog: a task that stops checking in restarts the box, the reason names it | |

Environment:

- `QEMU_BASE_IMAGE`: an 8 MB flash image with bootloader, partition table,
  NVS and the assets FAT (the app slot is overwritten). Build it from your own
  box or from a fresh `idf.py build` plus an assets image; it is only copied.
  Do not commit or share an image made from a real box: NVS and the assets
  hold WiFi credentials and the box certificate with its private key.
- `QEMU_MEDIA`: a directory with `jingle.ogg`, `music.ogg`, `speech.ogg`
  (Ogg Opus, e.g. encoded by teddyCloud) and `tc_ca.der` (CA of the test
  teddyCloud); they are embedded into every variant.
- `IDF_EXPORT` (default `$IDF_PATH/export.sh`), `WORK_BASE` (default `/tmp`).

Example:

```sh
export QEMU_BASE_IMAGE=~/qemu/base.bin QEMU_MEDIA=~/qemu/media
tests/qemu/mkqra.sh
qemu-system-xtensa -nographic -machine esp32s3 -drive file=/tmp/teddybox-qemu-ra.bin,if=mtd,format=raw
```

Every test ends with a line `RESULT OK` or `RESULT FAIL (n failed)`.
