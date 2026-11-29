# TeddyBox plugin for teddyCloud

A page in teddyCloud's web interface to control boxes running TeddyBox,
also without Home Assistant. Per box:

- **Now playing**: tonie, chapter, progress; previous/next chapter, stop,
  volume, sleep timer; battery, charger, headphones, WiFi signal
- **Settings**: LED brightness, sound (EQ), maximum volume for speaker and
  headphones, lowest volume step, switch-off time, slap, tilt, both ears
  switch off. Applied on the box at once and saved in its `teddybox.ini`.
- **Box**: address and setup page link, free memory, start time and reason,
  firmware slot, last nightly update; switch off, setup mode, original
  firmware
- **Crash log**: shown when the box has one; copy or delete it
- whether the firmware is the latest release on GitHub

## How it works

teddyCloud needs nothing new. The box and the page exchange files in
teddyCloud's library, folder `teddybox/<box MAC>/`:

| File | Written by | |
|---|---|---|
| `status.json` | box | state, settings, diagnostics, last command done; at start, every 30 s, on changes, and with `"online": false` before the box goes to sleep |
| `cmd.json` | page | commands with increasing ids; the box polls it every 5 s while it is awake (10 s while a tonie plays, paused during downloads) and runs each command once (the last id is kept in its NVS). Commands older than 10 minutes are skipped when the box wakes up, settings are always applied |
| `crash.txt` | box | the end of `tb_crash.txt`, when there is one |

## Requirements

- TeddyBox v0.7.5 or newer with teddyCloud as backend
- teddyCloud's web port entered on the box's setup page (`tc_web_port`,
  usually 80), as for the tonie names
- teddyCloud's web interface without login: the box cannot log in
- the box must be known to teddyCloud (it is listed under Tonieboxes)

On the box: `tc_remote = 0` in `teddybox.ini` switches it off.

## Install

Copy the folder `teddybox` into teddyCloud's plugin folder (`plugins` in
teddyCloud's web directory, e.g. `data/www/plugins/teddybox/` in the Docker
volume) and reload the web interface. teddyCloud lists it under Tonieboxes.

## Limits

- A sleeping box only gets commands after it wakes up.
- teddyCloud quirks worked around: its multipart upload writes an empty
  file when a received chunk ends right after the part header (the box sends
  each upload in one piece); and a `/content/` request on a keep-alive
  connection right after `/api/fileIndexV2` got a tonie's content JSON and
  created `TEDDYBOX/xxxxxxxx.json` in the content folder (so the page finds
  boxes through `/api/getBoxes`).
- The update hint needs internet access in the browser (GitHub API).

Based on the teddyCloud plugin template (theme adapter) by b1u3n4z9u1.
