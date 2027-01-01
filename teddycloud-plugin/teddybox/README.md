# TeddyBox plugin for teddyCloud

A page in teddyCloud's web interface to control boxes running TeddyBox,
also without Home Assistant, and an installer for new boxes. Per box:

- **Now playing**: figure, chapter, progress; previous/next chapter, stop,
  volume, sleep timer; battery, charger, headphones, WiFi signal
- **Settings**: LED brightness, sound (EQ), maximum volume for speaker and
  headphones, lowest volume step, switch-off time, slap, tilt, both ears
  switch off. Applied on the box at once (the switch-off time
  from its next start) and saved in its `teddybox.ini`.
- **Box**: address and setup page link, free memory, start time and reason,
  firmware slot, last nightly update; switch off, setup mode, original
  firmware
- **Crash log**: shown when the box has one; copy or delete it
- whether the firmware is the latest release on GitHub

![The plugin with one box](../../docs/images/plugin.png)

## Installer (`flash.html`)

"Open the installer" opens a page that installs TeddyBox from the browser,
over a USB serial adapter (Web Serial: Chrome or Edge on a computer, and
teddyCloud opened over https, port 443). The box has to be open and in
download mode, as for teddyCloud's own ESP32 tool.

1. Connect: an ESP32-S3 only.
2. Backup: all 8 MB are read and checked against the MD5 the box computes,
   saved on the computer (`toniebox-<mac>-backup.bin`) and uploaded to
   teddyCloud as `ESP32_<mac>`, which takes over the box's certificates
   from it (`/api/esp32/uploadFirmware`, `/api/esp32/extractCerts`, as
   teddyCloud's own tool).
3. Check: the latest release from GitHub (SHA-256 against `SHA256SUMS`), or
   the `.bin` chosen by hand (browsers often may not fetch it from GitHub;
   the page then links the release). The file must be a complete image
   (checksum and SHA-256). The slot is found with the same rules as
   `tools/teddybox_install.py` (`install_plan.js`, tested with the same
   cases); anything unclear stops here, with the slots and NVS roles in the
   log. If NVS `TB_OTA` still names a slot as the EU app that TeddyBox was
   written over, and exactly one other slot holds the original firmware,
   the slots count, not the NVS.
4. Write: the app into that slot, then the boot selection, each checked
   with MD5. Of the two boot selection entries only the older one is
   rewritten, so an interrupted write leaves the box booting as before.
   Bootloader, partition table, NVS, certificates and the original firmware
   are not written.
5. Set up: on the box's setup page, as after any install (nothing to do if
   TeddyBox was installed already: its settings stay on the SD card).

**Only switch the boot slot**: after the backup, step 3 also lists the
slots that hold a complete TeddyBox or original firmware image (checked in
the backup as the bootloader does) and switches the boot selection to one
of them, without writing a firmware; e.g. back to TeddyBox after "start
original firmware". The PD app is not offered.

![The installer after the backup, steps 3 and 4](../../docs/images/installer.png)

esptool-js 0.7.1 (Apache-2.0) is bundled with the ESP32-S3 stub only
(`esptool-s3.js`, with pako and atob-lite, see `THIRD_PARTY_LICENSES.txt`).
Backup and writing over Web Serial have been tried on a box (FT232R
adapter: 460800 for reading, 921600 failed there; writing worked at both).
The first install on a box with the original firmware only, and the boot
slot switch, have only been tested with made-up images.

## How it works

teddyCloud needs nothing new. The box and the page exchange files in
teddyCloud's library, folder `teddybox/<box MAC>/`:

| File | Written by | |
|---|---|---|
| `status.json` | box | state, settings, diagnostics, last command done; at start, every 30 s, on changes, and with `"online": false` before the box goes to sleep |
| `cmd.json` | page | commands with increasing ids; the box polls it every 5 s while it is awake (10 s while a figure plays, paused during downloads) and runs each command once (the last id is kept in its NVS). Commands older than 10 minutes are skipped when the box wakes up, settings are always applied |
| `crash.txt` | box | the end of `tb_crash.txt`, when there is one |

## Requirements

- TeddyBox v0.7.5 or newer with teddyCloud as backend
- teddyCloud's web port entered on the box's setup page (`tc_web_port`,
  usually 80), as for the figure names
- teddyCloud's web interface without login: the box cannot log in. Tried with
  teddyCloud v0.7.1 and its login switched on: this page opens after signing
  in, but the box gets 401 for `status.json`, `cmd.json` and the figure names.
  The page then shows "no contact" and commands stay in `cmd.json`. For
  access from outside use a VPN, or a login in a reverse proxy that the box
  does not go through.
- the box must be known to teddyCloud (teddyCloud lists it under "Tonieboxes")

On the box: `tc_remote = 0` in `teddybox.ini` switches it off.

## Install

Copy the folder `teddybox` into teddyCloud's plugin folder (`plugins` in
teddyCloud's web directory, e.g. `data/www/plugins/teddybox/` in the Docker
volume) and reload the web interface. teddyCloud lists it under "Tonieboxes".

## Limits

- A sleeping box only gets commands after it wakes up.
- teddyCloud quirks worked around: its multipart upload writes an empty
  file when a received chunk ends right after the part header (the box sends
  each upload in one piece); and a `/content/` request on a keep-alive
  connection right after `/api/fileIndexV2` got a figure's content JSON and
  created `TEDDYBOX/xxxxxxxx.json` in the content folder (so the page finds
  boxes through `/api/getBoxes`).
- The update hint needs internet access in the browser (GitHub API).

Based on the teddyCloud plugin template (theme adapter) by b1u3n4z9u1.
