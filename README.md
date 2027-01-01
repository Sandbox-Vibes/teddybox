# TeddyBox

Custom firmware for the ESP32-S3 based Toniebox, for use with
[teddyCloud](https://github.com/toniebox-reverse-engineering/teddycloud).
It runs in the OTA slots next to the original firmware (`toniebox-esp32-eu`),
which is never touched and can be booted again at any time: box upside down,
hold both ears for 20 seconds, let go (or a button on the setup page).

In this README a *figure* is one of the NFC figures (or other NFC tags) that
are placed on the box to play their audio content.

Built with ESP-IDF 5.5 and ESP-ADF 2.8. Tested on one box (ESP32-S3, 8 MB
flash, LIS3DH accelerometer) against teddyCloud; other board revisions, see
"Other board revisions and SD cards".

> **Unofficial project.** TeddyBox is not affiliated with, endorsed or
> supported by tonies GmbH & Co. KG (formerly Boxine). See "Disclaimer"
> below.

## Which box do I have?

TeddyBox runs **only on the ESP32 based Toniebox** (the fourth generation,
ESP32-S3). The older boxes use a Texas Instruments chip and can not run it.
Check before you buy or open a box:

1. **MAC address.** Newer boxes have it printed on the box; once a box is
   on your WiFi it also shows in your router (and in teddyCloud). Look up its
   first half (e.g. on
   [macvendors.com](https://macvendors.com/)):
   - **Espressif** → ESP32 box: TeddyBox works.
   - **Texas Instruments** → CC3200 or CC3235 box: not supported.
   - **No MAC printed** → most likely an old CC3200 box (the first boxes
     had none).
2. **Packaging / place of production:** boxes made in China (from about
   2024) are likely ESP32 based. Only a hint: the manufacturer still builds boxes with
   the older chips and reuses older boards, so a new box can have an old chip.

| Chip | Generation | Firmware options |
|---|---|---|
| ESP32-S3 | v4 | **TeddyBox**, or the original firmware with teddyCloud |
| CC3235 (TI) | v3 | original firmware with teddyCloud; no custom firmware |
| CC3200 (TI) | v1/v2 | [HackieboxNG bootloader](https://tonies-wiki.revvox.de/docs/custom-firmware/cc3200/hackieboxng-bl/) and the [Hackiebox custom firmware](https://tonies-wiki.revvox.de/docs/custom-firmware/cc3200/hackiebox-cfw) (proof of concept), or the original firmware with teddyCloud |

teddyCloud itself works with all three; see the
[community wiki](https://tonies-wiki.revvox.de/docs/faq/) for how to
identify a box and the setup guides for each chip.

> [!WARNING]
> **Back up the whole flash before the first install** (`esptool.py read_flash
> 0x0 0x800000 backup.bin`, or step 2 of the browser installer, see "Install").
> It holds the box's own certificate and key (`client.der`, `private.der`),
> which exist nowhere else: without them neither teddyCloud nor the manufacturer
> cloud accept the box. Keep it safe and never share it, it contains the
> private key.

## Releases, tests and ideas

Stable releases have gone through a full test cycle on real hardware
([docs/TESTPLAN.md](docs/TESTPLAN.md)); betas are marked as pre-releases and
are for testers. How ideas, PRs, betas and releases follow each other:
[docs/RELEASE.md](docs/RELEASE.md). Ideas and test reports are welcome as
issues (templates "Idea", "Test report").

## TeddyBox compared with the original firmware

| | Original firmware (`toniebox-esp32-eu` v5.235) | TeddyBox |
|---|---|---|
| Content source | manufacturer cloud, or teddyCloud with a patched CA | teddyCloud only; manufacturer cloud as optional fallback (`boxine_fallback`, off) |
| Talks to the manufacturer | yes: content, time, claim, log upload (`/v1/log`), firmware checks (`/v1/ota`), live log (`rtnl.bxcl.de`) | no (teddyCloud may, if its own cloud access is on) |
| Telemetry, logs to the cloud | yes | none |
| New figure, never played before | loaded from the manufacturer cloud | loaded through teddyCloud, which needs cloud access for it; a hint sound if that fails |
| Figure placed is reported (claim) | always | off by default (`claim = 1`) |
| Freshness check (new episodes, changed content) | yes | yes, same protocol |
| Downloads | to `.tmp`, renamed when complete | the same; plus SHA-1 check of every file against its header, damaged files are downloaded again |
| Nightly content update | — | optional, at a set hour, on the charger or from 30 % battery (adjustable) |
| Opus decoder | libopus, CELT only | the same (libopus 1.5.2, CELT only, fixed point), in our own audio pipeline |
| SD card hangs during playback | own SD task with double buffers | own read-ahead task, 32 KB (about 2.7 s) |
| Setup | manufacturer's app, hotspot `Toniebox-XXXX` | own setup page, hotspot `TeddyBox-XXXX` (big ear while switching on); WiFi of the original is used as is |
| Settings | manufacturer's app / cloud | setup page, `teddybox.ini` on the SD card, Home Assistant; max volume (speaker/headphones), LED and slap also from teddyCloud |
| Live events (RTNL: figure, playback, volume, ears, slap, tilt, charger) | to the manufacturer (`rtnl.bxcl.de`), or to teddyCloud with a patched CA | to teddyCloud only (`rtnl`, on) |
| Home Assistant | — (only what teddyCloud derives from the box) | MQTT discovery: playback, figure, chapters, progress, volume, battery, settings, diagnostics, buttons |
| Playback rate | 16 kHz, so nothing above 8 kHz | 48 kHz |
| Speaker sound | flat | three profiles in the DAC's own filters: flat, low cut, tuned (measured, default) |
| Volume, ears, slap, tilt, headphones, LEDs | yes | yes (volume steps and slap configuration taken from the original; lowest step adjustable down to silent); one volume for speaker and headphones, the original keeps one for each (#197) |
| Sound when put on the charger | two rising tones | the same tones, while the box is on |
| Tones for ears, chapters, winding | yes | the same tones |
| System sounds | yes | the same sounds, read from the box's assets |
| Firmware updates | from the manufacturer, automatically | online from GitHub releases or uploaded, on the setup page, A/B with rollback |
| Back to the other firmware | — | upside down, both ears 20 s, let go; setup page; Home Assistant; back to TeddyBox: boot slot switch in the plugin's installer |
| Remote control | manufacturer's app | Home Assistant, or the teddyCloud plugin (no Home Assistant needed) |
| Gestures | ears, slap, tilt; upside down both ears 10 s: restart | the same, plus as Hackiebox CFW: both ears briefly = off, upside-down slap = start over; see "Gestures" |
| Sleep timer | — (the newer box generation / app only) | small ear held 2 s (30 min) or Home Assistant; quieter at the end, then off |
| Certificate / flash backup | — | on the setup page (needs a press on the box) |
| Factory reset | upside down on the charger, both ears 10 s; ends in its production firmware | on the setup page, SD card only if wanted; TeddyBox stays (not tested on a box yet) |
| Own content without a server | — | TAF upload or audio files converted in the browser, per figure on the setup page, protected from updates |
| Figure names | in the app | from teddyCloud or own names: setup page and Home Assistant |
| Crash diagnostics | crash logs to the manufacturer | `tb_crash.txt` on the SD card, shown on the setup page; task watchdog |
| Tags | figures (ICODE SLIX/SLIX2 with privacy mode) | the same, plus ISO 15693 tags without privacy mode (self-made figures) |
| MMA8451 accelerometer (some boxes) | yes | no, LIS3DH only (detected and named; no tilt/slap, ear gestures work upright, updates not rolled back for it) |
| manufacturer's app pairing | yes | no |

## What works

- Playback of the figures' audio content (TAF files) from the SD card, seeking, chapters
- NFC (TRF7962A): figures (NXP ICODE SLIX/SLIX2, privacy mode unlocked with
  the figures' privacy passwords) and other ISO 15693 tags without privacy mode
  (self-made figures; content by UID from teddyCloud or uploaded). NFC
  stickers and cards after ISO 14443 (NTAG, MIFARE) cannot be read by the
  chip.
- Two tags at once (a second figure next to the playing one, a tag lying next
  to the box; their answers collide): the playing figure keeps playing. A tag
  that was there together with it starts only after it was taken off once,
  so a tag lying next to the box never starts by itself; a figure swapped for
  another one starts right away as before (`tests/host/nfc_sim`, `sim2`).
- Ears for volume, headphone detection, LEDs, accelerometer (slap and tilt
  for chapters)
- **WiFi from the original firmware**: networks stored by the manufacturer's app
  (NVS `TB_WIFI`, `SSID0..6`/`PW0..6`) are used directly, newest first.
  WPS push button only on a box without any stored network, credentials are
  stored in the same format. Known networks that are away are tried again
  every 30 s; a new router is entered on the setup page.
- **System sounds from the box itself**: `fw/sfx.bin` of the assets partition
  holds all 25 voice lines (startup jingle, low battery, ...). On boot they
  are copied once to `/CONTENT/<lang>/<id>` on the SD card. Files that
  already exist are never overwritten, so custom sounds can be placed there.
- **Language and battery thresholds from the original settings**
  (NVS `TB_SETTINGS`: `LANG_ID`/`FAC_LANG_ID`, `BAT_CRITICAL`, `BAT_LOW_LEVEL_D/U`)
- **Battery monitoring** (GPIO9, 100k/33k divider) and charger detection
  (GPIO8, 100k/100k), on the measured (loaded) voltage, read every 2 s and
  smoothed:
  - **low** below `BAT_LOW_LEVEL_D` (3.67 V) for 60 s: warning sound, once
    per discharge, as soon as no story plays or waits for its download; ok again above
    `BAT_LOW_LEVEL_U` (3.70 V)
  - **critical** below `BAT_CRITICAL` (3.60 V) for 30 s: announcement, then
    the box switches off and **stays locked until it was on the station for
    about 5 minutes** (also after the power was away): switched on earlier,
    the LED blinks red 3 times and the box sleeps again, without a sound,
    WiFi, setup page or nightly update. A battery at least 0.3 V above
    `BAT_CRITICAL` (another pack, charged elsewhere) ends the lock at once.
    Not shown in Home Assistant, the box is offline then
  - never while on the charger. The confirmation times keep the short dip
    when a figure starts (amplifier, WiFi, download; ~100 mV for half a
    minute) from counting as low
- **Charging light while switched off** (`charge_led`, setup page Box →
  "Charging light while switched off", **off by default, still being tested**): on the charging
  station the LED lights dimmed orange (steady); dimmed green once the
  battery voltage shows the end of the charge (below) or, if that is not
  seen, the learned time for a full charge has passed (at least 30 min).
  The level itself cannot be read there: the reading is lifted by the charger
  and flat for hours, so the box counts time from the level it had before (last reading off the
  station). The time of a full charge starts at 2 h and stays between 1 and
  3 h (the battery is NiMH; smart plugs showed a charge from empty at full
  power for about 1.5 h, then trickle) and is learned (NVS `TB_CHG`): 30 min
  after a charge the level reached and the time on the station correct it
  (a charge that ended full, or that stood on the station at least the
  learned time, can only shorten it); "Reset battery curve" forgets it
  too. A stored time outside 1–3 h (480 or 240 min from older firmware)
  counts as not learned.
  "Full" is also seen from the battery voltage while the box sleeps on the
  station: NiMH peaks at the end of the fast charge and then falls a little
  (-dV). Three readings in a row 8 to 40 mV below the peak of this charge,
  after at least 30 minutes, count as full (about 13 min after the end of the
  fast phase in the measured charges). The light turns green then, the charge
  counts as full, and a charge from 50 % or less sets the learned time half
  way to the time it took. Readings while the box runs on the station (setup
  mode too) vary with the load and are not used; after the contact was lost
  or the supply got weaker the search starts over. This does not depend on
  how fast the supply charges, the learned time does: a weak USB port may
  take longer. So only a charge seen full from the voltage is a sure one, the
  discharge after a charge that is full by the time alone is not used for the
  battery curve. Measured with the mains station only, the USB station is
  still to be tested. Simulation of whole charges: `tests/host/charge_sim`.
  The charge itself is noted with the light off too: the box wakes every 5
  minutes on the station in deep sleep and notes start and end there; it is
  also noted at every start (after a restart from the setup page too) and
  while the setup page is open. Back on the station within 2 minutes (box
  lifted, contact lost) the same charge goes on. If the
  end is not seen in the voltage, a charge counts as full when the time for
  it has passed and it lasted at least 30 minutes. Instead of
  deep sleep the box stays awake with WiFi, audio and SD card off. Open
  question: after one night with the (then pulsing) light the battery was
  only half full (3.86 V instead of 4.05 V after a night in deep sleep).
  Possibly the changing load looked like the end of charge to the NiMH
  charger (-dV), so the light is steady now; until a comparison shows it
  charges as fully, it stays off by default. An ear starts the box, taking
  it off the station puts it to sleep. Off: deep sleep on the station as
  before, checking every 5 minutes. Host test
  `tests/host/test_charge_model.c`.
- Content download from teddyCloud (`/v2/content`, resume via `Range`),
  tag password read from the tag and sent as `Authorization: BD <hex>`;
  playback starts after a few blocks while the rest downloads
- **Freshness check**, **nightly update**, **Home Assistant**, **firmware
  updates**: see below

## Setup page

On the first boot (no `teddybox.ini` on the SD card yet), when the big ear
is held for 3 seconds while switching on, or with the Home Assistant button
"Start setup", the box says the installation announcement and blinks
blue/green.

- **In the home network** (WiFi already set up): the box first connects to
  the stored network (up to 20 s). The page is then at
  `http://teddybox-xxxx.local/` (mDNS; `xxxx` as in the box's host name in
  the router) or at the box's IP; the device page in Home Assistant links to
  it ("Visit", it answers only in setup mode). Phone or PC stay in the home
  network and keep their internet.
- **Hotspot as the fallback** (no WiFi set up, or not reachable): WiFi
  `TeddyBox-XXXX` (no password, only while setup runs). Phones show the
  setup page automatically, otherwise open `http://192.168.4.1/`.

The page has no password: while setup runs, anyone in the home network (or
in range of the hotspot) can open it. What needs a press of the **small ear**
at the box (the page asks for it, 60 s to press, then 10 minutes valid, only
for the phone or PC that asked):

- always: installing a firmware, downloading the backup, patching the
  original firmware, the factory reset
- every change, if setup mode was started from Home Assistant or teddyCloud
  and not with the ear at the box; looking and "Check connection" are free

Other web pages open in the same browser cannot use the setup page: requests
from another page are refused, and it answers only to the box's IP address
and its own name (`teddybox-xxxx`, also with `.local`, `.lan`, `.home`,
`.internal`, `.localdomain`, `.home.arpa`, `.fritz.box`, `.speedport.ip`);
another name leads to the IP address. The stored MQTT password is only sent
to the server it was entered for: a new MQTT server or port needs the
password again. The hotspot is open: what is typed there, the WiFi password
included, can be read by somebody in range at that moment. In the home
network it is protected by its WiFi.

Setup mode ends after 15 minutes without use. To leave
setup mode without saving, press both ears briefly (let go within 2 s): the
box switches off. Off the charger it also switches off when the battery
reaches the critical level.

Four tabs:

![Setup page: tabs Connection, Box, Figures and System](docs/images/setup-light.png)

<details><summary>Dark mode (follows the phone or PC setting)</summary>

![Setup page in dark mode](docs/images/setup-dark.png)

</details>

- **Connection**: WiFi (with network scan); teddyCloud (address, port, web
  port, CA upload as DER or PEM, connection check, and the switches for the
  plugin's remote control, taking over teddyCloud's box settings, reporting
  placed figures, RTNL events); Home Assistant (MQTT, topic and discovery
  prefix folded away); manufacturer cloud fallback and user agent, folded
  away
- **Box**: volume (max. speaker and headphones, volume at the first start,
  lowest step), sound, LED and gestures, power off time, languages
- **Figures**: the content files of the figures on the SD card; "Put content on a figure" takes a TAF
  file (uploaded as it is) or audio files (converted in the browser, one
  chapter each), see below; updates (nightly update, battery, freshness
  check, time zone, download speed while playing)
- **System**: firmware update, backup, hardware (see "Other board revisions
  and SD cards"), crash log (see "Crash dumps"), original firmware for
  teddyCloud (patch), diagnostics (decoder, CPU clock, read-ahead, memory
  lines in the log, folded away), start the original firmware, factory reset

"Save and restart" is on every tab and saves the settings of all tabs.

**Check connection** (Connection tab, teddyCloud) checks, with the address and
port entered (not saved yet) and the CA in use:

- the box certificate and key in flash (`client.der`, `private.der`): both
  there and readable, the key belongs to the certificate; name and validity
- the CA: readable, and whether it is teddyCloud's ("TeddyCloud Root CA")
- only when the page is opened in the home network: name lookup, TLS
  handshake with that CA and the box certificate (wrong CA, wrong port such
  as the web port, server refuses the box are told apart), `GET /v1/time`

In the hotspot the box is not in the home network, so only the first two
are checked; the connection shows in the log after the next start. Saving
asks first if the check found errors, or (home network) if the teddyCloud
address changed and was not checked. QEMU test `tests/qemu/mkqcheck.sh`.

The page is in German when the browser prefers German, otherwise in
English. Texts that come from the box itself (error messages, Home
Assistant names, the nightly update result) follow `text_language`
(English by default, see "Configuration").

Saving writes `teddybox.ini`, stores the WiFi in
the original firmware's format and restarts. Unused for 15 minutes, the box
switches off; it also switches off when the battery reads below the critical
level three times in a row (checked every 10 s, not on the charger), so a
forgotten setup mode can not run the battery flat. Cloud, MQTT and NFC do not
run in setup mode.

### Figures (setup page)

Lists every figure on the SD card with its state (complete, incomplete
download, damaged, new version waiting, stream), size, chapters and audio
id, and whether the file came from teddyCloud or was uploaded. For each:

- **Upload file** / **Replace file**: a finished TAF file (from teddyCloud, TonieToolbox,
  teddy …) for this figure. The box checks the header, that the length fits
  and the SHA-1 of the audio data before it replaces anything; a damaged or
  incomplete file is refused and the old one stays.
- **Protect from teddyCloud / Remove protection**: a protected file
  (`<file>.own` next to it; every upload is protected) is not reported in
  the freshness check and not touched by the nightly update, so teddyCloud
  never replaces it.
- **Delete**: the file and its leftovers (`.tmp`, `.old`, `.bad`).
- **Give a name / Rename**: an own name shown instead of the UID (named
  figures first, sorted by name). Kept in `tb_alias.txt` on the SD card
  (`UID=name` per line), also after deleting the file. Without an own name
  the name from teddyCloud is shown (badge "Name from teddyCloud").

Names from teddyCloud: while teddyCloud is the backend in use, the box asks
its web interface (`http://<cloud_host>:<tc_web_port>/api/getTagInfo`,
plain HTTP, port 80 by default, field "Web port" on the setup page) for
series and episode of each figure from teddyCloud's `tonies.json` (or
`tonies.custom.json`): the figure on the box first, then the others on the
card one every 2 s, each once per start (while a figure downloads and
plays, or while a TLS connection is open, memory is too short for the
request: the box then asks again 30 s later). They are kept in `tb_names.txt`
and also go to Home Assistant as "Figure name". If teddyCloud's web
interface needs a login, no names are fetched (log line once). Only the
default content folder of teddyCloud is asked (no per-box overlay). QEMU
test `tests/qemu/mkqnames.sh run`.

A figure that is not on the card yet: pick it from "recently placed" (the
last 8 tags placed on the box, kept in NVS) or type its UID. A large figure
can take a few minutes over the hotspot. QEMU test
`tests/qemu/mkqtonies.sh run`.

**Audio files to a figure**: the same field as for a TAF file ("Put
content on a figure", one field for both). A single `.taf` is uploaded as it is;
otherwise choose MP3, M4A, WAV, OGG, Opus, FLAC … (whatever the browser can
decode), each file becomes a chapter (sorted by name, order can be
changed). A TAF together with audio files is refused (a TAF already is a
whole figure). Browser test `tests/web/tonie_upload.py`. The conversion runs in
the browser, the box only gets the finished TAF through the normal upload
(checked and protected like any upload). Works in hotspot mode too, no
internet needed:

- The browser decodes each file (Web Audio, resampled to 48 kHz) and hands
  it to a Web Worker (`main/www/taf_worker.js`) with libopus as WebAssembly
  (`main/www/opusenc.js` from [opus-recorder](https://github.com/chris-rudmin/opus-recorder)
  8.0.5, MIT; libopus 1.3.1, BSD). WebCodecs or `crypto.subtle` would need
  HTTPS, the setup page is plain HTTP; SHA-1 is computed in the worker.
- Opus like original figures: CELT only (the box decodes nothing else),
  60 ms frames, 48 kHz stereo, 96 kbit/s VBR.
- TAF layout: 4 KB protobuf header (SHA-1, length, audio id = current time,
  chapter pages), OpusHead and OpusTags filling the first 4 KB of the
  stream, then Ogg pages of exactly 4096 bytes with whole packets (the gap
  filled with Opus padding in the packets), each chapter on a new page.
- Served from flash gzip compressed (encoder 180 KB, worker 5 KB; the setup
  page itself is gzip compressed too, about 35 KB instead of 118 KB), cached
  by the browser per firmware version. The page keeps the box awake during
  long conversions.
- Speed: about 50 times real time on a PC (one hour in about a minute),
  slower on phones. A long single file is decoded completely into memory
  (about 1.4 GB for 60 minutes): on phones better in chapters.
- Tests: `tests/web/run.sh` (encodes test signals in Chrome, checks the
  layout, decodes with the box's own CELT decoder and Ogg demuxer, checks
  frequencies and levels, also short chapters and 5 minutes in one), and
  `tests/qemu/mkqtonies.sh run` (box serves encoder and worker, accepts a
  TAF made in the browser).

### Backup (setup page)

The setup page offers a backup of what is unique to the box:

- `toniebox-<mac>-certs.zip`: `ca.der`, `client.der`, `private.der` (the
  names teddyCloud expects)
- `toniebox-<mac>-flash.bin`: the whole flash (bootloader, original
  firmware, NVS with WiFi data, certificates); restore with
  `esptool.py --chip esp32s3 write_flash 0x0 toniebox-<mac>-flash.bin`
- optionally both onto the SD card (`teddybox_backup/<mac>/`)

The setup hotspot is open, so the backup is only released after the small
ear is pressed on the box (60 s to press it, then 10 minutes valid). The
files contain the private key of the box.

### Original firmware for teddyCloud (setup page)

TeddyBox itself needs no patch: its teddyCloud CA can be on the SD card and
the host is in `teddybox.ini`. The original firmware in its slot only works
with teddyCloud if the box is patched, as teddyCloud's ESP32 patch does it.
The System tab can do that on the box:

- teddyCloud's CA (the one in `ca_path`) replaces `/spiflash/cert/ca.der`;
  the original CA is saved first as `/sdcard/teddybox/boxine-ca.der`
  (also used by the manufacturer-cloud fallback from then on). Nothing is copied if the
  CA in flash already is teddyCloud's.
- In the original app, `prod.de.tbs.toys` and `rtnl.bxcl.de` are replaced by
  the address entered (zero padded). Up to 12 characters both are replaced;
  with 13 to 16 characters only `prod.de.tbs.toys`, and the original's live
  log keeps trying `rtnl.bxcl.de` (it fails there, teddyCloud's CA). The
  original firmware connects to port 443 only, so teddyCloud must listen
  there; the address must be resolvable by the box's DNS (or an IP).
- The image checksum and SHA-256 are computed anew and the image is
  verified. Every changed position is stored in NVS; "Undo" writes the
  original names back (byte for byte the image from before, also after an
  interrupted run) and the original CA back into flash. If TeddyBox took its
  teddyCloud CA from flash, it is moved to `/sdcard/teddybox/ca.der` first.
- Released like the backup (small ear). Back up the flash image first: a
  power loss while a sector is rewritten can leave the original firmware
  unbootable until the image is restored.

The original firmware with the patch has been checked in QEMU (image
verifies, undo restores it byte for byte), not yet run against teddyCloud
on a box.

### Factory reset (setup page)

For passing the box on, at the end of the System tab. TeddyBox stays
installed and starts in setup mode afterwards. The page asks for the small
ear first; **not tested on a box yet**, only on the PC and in QEMU.

| | reset | with "Also empty the SD card" |
|---|---|---|
| WiFi networks (also those of the original firmware) | deleted | deleted |
| `teddybox.ini` (teddyCloud's addresses, also the one for outside, Home Assistant login), teddyCloud's CA on the SD card, tokens (`TOKENS/`) | deleted | deleted |
| logs, crash log and core dump, learned battery curve, last figure and position | deleted | deleted |
| original firmware | factory language, first start, a patch for teddyCloud (see above) undone | the same |
| figures, own content, figure names, backups, any other file | **stay** | deleted |
| system sounds (`CONTENT/00000000` to `00000003`), `update/` | stay | stay |
| box certificate and key, both firmwares, boot slot, region, battery thresholds | stay | stay |

- Erased WiFi passwords and settings are also overwritten in the NVS, where
  they could otherwise be read from a flash dump. Files on the SD card are
  only deleted: special programs can recover parts of them. To rule that
  out, pass the box on with another card.
- A flash backup on the card (`teddybox_backup/`) holds the private key and
  WiFi passwords. The page points it out before the card is emptied: it may
  be the only copy.
- With "Tell teddyCloud first" (off by default, offered if a teddyCloud is
  set) the box reports the reset to teddyCloud before anything is deleted,
  and to nobody else. teddyCloud passes it on to the manufacturer only if
  that is switched on there (off by default); the box is not told. If
  teddyCloud cannot be reached, the page asks whether to reset anyway.
- If the patch of the original firmware cannot be undone, nothing is deleted
  and the page asks whether to go on without that. While teddyCloud's CA is
  in flash, the original one stays on the card (`teddybox/boxine-ca.der`).
- The page only notes the reset and restarts; the work is done early in that
  start (LED blue/orange). If the power fails, the next start does it again,
  up to five times. What could not be deleted (a damaged card) is reported
  on the page in setup mode, which then opens again until the box is set up.
- The box stays in the manufacturer's account of the previous owner: only
  they can remove it there, in the app.

The original firmware's own reset is different: it also deletes the figures,
switches to its production firmware and ends TeddyBox's turn (see
`docs/original-firmware.md`).

## Configuration: `teddybox.ini` on the SD card

Written by the setup page; all keys are optional.

| Key | Default | |
|---|---|---|
| `cloud_host`, `cloud_port` | empty, 443 | teddyCloud; the cloud stays off while `cloud_host` is empty |
| `cloud_host_away`, `cloud_port_away` | empty, 443 | the same teddyCloud as it is reached from the internet, only used while `cloud_host` does not answer, see "Figures from teddyCloud away from home" |
| `tc_web_port` | 80 | teddyCloud's web interface (plain HTTP) for the figure names, 0 = do not ask |
| `ca_path` | `/spiflash/cert/ca.der` | CA of teddyCloud (`certs/server/ca.der`); the CA in flash only works if it was replaced by the teddyCloud patch, otherwise put it on the SD card |
| `cloud_enabled` | on with a host | `0` forces the cloud off |
| `boxine_fallback`, `boxine_host` | 0, `prod.de.tbs.toys` | see below |
| `boxine_ca` | `/spiflash/cert/ca.der` | CA of the manufacturer cloud for the fallback; on a box patched for teddyCloud the original one on the SD card, see below |
| `user_agent_original` | 0 | see below |
| `mqtt_host`, `mqtt_port`, `mqtt_user`, `mqtt_pass` | empty, 1883 | Home Assistant; off while `mqtt_host` is empty |
| `mqtt_topic`, `ha_discovery_prefix` | `teddybox/<mac>`, `homeassistant` | |
| `lang_id` | from NVS | system sounds: 0=EN-GB 1=DE 2=EN-US 3=FR |
| `volume_max`, `volume_default` | 100, 50 | percent |
| `volume_max_hdp` | 100 | percent, with headphones plugged in |
| `volume_min_db` | -20 | lowest volume step in dB (speaker and headphones): -20 as the original, down to -40 (lower is taken as -40), -64 = lowest step silent, the others as the original; the steps up to the middle one (50 %) are spread evenly down to it, the upper ones stay. Setup page: Box, "Lowest step" |
| `tc_box_settings` | 1 | take over the box settings changed in teddyCloud (max. volume, LED, slap, as for the original firmware), see below; independent of the TeddyBox plugin |
| `tc_remote` | 1 | remote control through the teddyCloud plugin: status, commands, crash log (needs `tc_web_port`), see "teddyCloud plugin" |
| `tc_log`, `tc_firmware` | 0, 0 | reserved: whole log to teddyCloud, firmware updates from teddyCloud (not implemented yet) |
| `idle_timeout` | 60 | seconds until power off, 10 or more; read at the start, so a change from the plugin counts from the next start |
| `speaker_eq` | `full` | `off`, `lowcut`, `full`, see Audio |
| `led_brightness` | 3 | 0 (off) to 3 |
| `charge_led` | 0 | charging light while switched off on the station, see "What works" |
| `battery_test` | 0 | battery test mode, debug build only, see "Power" |
| `slap`, `slap_reverse` | 3, 0 | slap on the side for next/previous chapter: 0 off, 1 firm to 5 light |
| `tilt` | 3 | tilt for chapter/seek: 0 off, 1 far to 5 a little |
| `update_hour` | 3 | nightly update, -1 off |
| `update_battery` | 30 | nightly update without the charger from this battery charge (10–100 %), -1 only on the charger |
| `freshness_interval` | 60 | minutes between freshness checks (15-720), see below |
| `timezone` | `CET-1CEST,M3.5.0,M10.5.0/3` | POSIX TZ |
| `claim` | 0 | report placed figures to teddyCloud |
| `decoder` | `celt` | `adf` only in a build with ESP-ADF's pipeline, otherwise `celt` is used |
| `cpu_mhz` | 160 | 160 or 240 |
| `download_playing` | 0 | KiB/s while a figure plays, 0 = unlimited |
| `readahead` | 1 | 0 only for diagnosis |
| `ears_poweroff` | 1 | both ears pressed briefly switch the box off |
| `text_language` | en | language of texts from the box: Home Assistant entity names and values, nightly update result, error messages on the setup page; `en` or `de` (setup page: Box tab) |
| `rtnl` | 1 | box events to teddyCloud, see below |
| `mem_log` | 1 | memory lines in the serial log |

The cloud is off by default on purpose: the box certificate would otherwise
be used against the manufacturer cloud by a non-original firmware.

### Optional: manufacturer-cloud fallback and original user agent

Both are off by default and can be switched on in the setup page
(Connection tab, "Manufacturer cloud") or in `teddybox.ini`.

- With `boxine_fallback`, the box tries teddyCloud first and uses the manufacturer cloud
  only if teddyCloud does not answer; every 5 minutes it checks whether
  teddyCloud is back. Without `cloud_host` the manufacturer cloud is the only
  backend. Connections to the manufacturer cloud send SNI and verify the server name, like the
  original firmware.
  An answer without the time (an error page of a proxy, another server on
  that port) counts as no answer.
- The CA for these connections is `boxine_ca`, by default
  `/spiflash/cert/ca.der` in the assets partition. That file is the manufacturer's
  original CA only on a box that was not patched for teddyCloud; the patch
  replaces it with teddyCloud's.
  - Box not patched: when the fallback is switched on (setup page or
    `teddybox.ini`, checked at every start), the box copies the CA from flash
    to `/sdcard/teddybox/boxine-ca.der` and sets `boxine_ca` to it, so a later
    teddyCloud patch of the flash does not break the fallback.
  - Box patched: upload the original CA on the setup page (same place);
    teddyCloud keeps it as `certs/client/ca.der` (or
    `certs/client/<mac>/ca.der`). It is stored in the same file.
  - If the configured CA is teddyCloud's ("TeddyCloud Root CA", or the same
    file as for teddyCloud), the box logs an error at start and leaves the
    fallback off.
- The manufacturer-cloud fallback has only been tested against a local server, never
  against the real manufacturer cloud.
- Behind the manufacturer cloud the box has no figure names, no box settings from
  teddyCloud, no RTNL events and no claim; content goes to the SD card only,
  not into teddyCloud's library.
- Tags that are not original figures are never asked for at the manufacturer, by the
  same rules as teddyCloud (`cloud.markCustomTagByUid` / `ByPass`): the UID
  does not start with `E0:04:03`, or the token read from the tag is all
  zeros. Such a tag gets no download from the manufacturer (error sound, as for an
  unknown figure), and the freshness check sent to the manufacturer leaves it out
  (also figures without a token saved on the SD card).
- teddyCloud passes the box's user agent on to the manufacturer. Without
  `user_agent_original`, the manufacturer therefore sees `toniebox-esp32-teddybox/...`
  whenever teddyCloud fetches content for TeddyBox.
- The user agent is not the only difference: TLS handshake (mbedTLS 3.6 from
  IDF 5.5 instead of the original's IDF 5.0, TLS 1.2 only) and behaviour (no
  log upload, no firmware checks) differ as well. If the manufacturer blocks the box
  certificate, the manufacturer cloud stops working for the original firmware and
  teddyCloud too.

## teddyCloud

TeddyBox uses the same protocol as the original firmware: `GET /v1/time`,
`GET /v2/content/<rUID>` with `Authorization: BD <tag memory>` and `Range`
for resuming. teddyCloud identifies it as an ESP32 box by the user agent
`toniebox-esp32-teddybox/<version>`. Requirements:

- `cloud_host` set to teddyCloud
- teddyCloud's CA (`certs/server/ca.der`) reachable via `ca_path`
- the box certificates known to teddyCloud (`certs/client/<mac>/`), as for
  the original firmware

A figure that teddyCloud does not have yet can only be loaded if teddyCloud
may fetch it from the manufacturer cloud (`cloud.enabled` and content v2 in
teddyCloud). Otherwise teddyCloud closes the connection without an answer;
the box logs that and plays the original's network error sound. Placing the
figure again loads it once teddyCloud has it.

### Figures from teddyCloud away from home

The box only needs teddyCloud's box port (443) for content, time and the
freshness check, and identifies itself there with its certificate. Tried with
teddyCloud v0.7.1 on a PC, with requests like the box's, not with a box over
the internet:

- **VPN (recommended):** a router with a VPN into the home network at the
  other place, e.g. a travel router. The box itself has no VPN. `cloud_host`
  stays the address at home and nothing is open to the internet.
- **Port forwarding:** only the box port, never the web ports 80 and 8443.
  The public name or address goes into `cloud_host_away`, see below.
- **Tailscale Funnel:** Tailscale runs on the computer that runs teddyCloud,
  the router needs no open port. `tailscale funnel --bg --tcp=10000
  tcp://localhost:443` passes the connection on untouched, so the box
  certificate still reaches teddyCloud. The name `<computer>.<tailnet>.ts.net`
  goes into `cloud_host_away`, 10000 into `cloud_port_away`. Port 10000
  outside (Funnel allows 443, 8443 and 10000) avoids that Tailscale and
  teddyCloud both want port 443 of the computer. Tried on a real box:
  in a phone's hotspot it loaded and played figures through Funnel at about
  105 KiB/s (at home 235 to 317), playing needs about 12 KB/s. For
  such a test switch WiFi off on the phone, or the hotspot may lead into the
  home network and the box uses the address at home.

With port forwarding and Funnel, teddyCloud can be reached from the internet:

- Let the box connect to teddyCloud once at home, then switch "Allow new
  boxes" off **and save**: while it is on, unknown boxes are accepted and get
  content.
- With `security_mit.lockAccess` on (default), one request of a known internet
  scanner locks teddyCloud for the box too, until its restart.

**Address away from home** (setup page, Connection tab, or `cloud_host_away`
and `cloud_port_away` in `teddybox.ini`; empty = off). `cloud_host` stays the
address at home. The box always tries that one first and uses the other only if
nothing answers there within 2 seconds, or something that is not teddyCloud.

- If the name has several IPv4 addresses, as Tailscale Funnel's entry servers,
  the box tries up to three, 5 seconds each, and stays with the one that works.
- The box sends the address as the server name (SNI), which Funnel and other
  TLS relays need (without this setting it sends none to teddyCloud).
  teddyCloud's certificate is issued to another name, so the name is not
  checked, but the certificate must be signed by teddyCloud's CA (`ca_path`) as
  at home. A proxy that ends TLS itself does not work. IPv4 only.
- While the box uses this address it tries the one at home every minute, as
  long as nothing plays, and both again after every new WiFi connection.
- Figures, the freshness check, box settings from teddyCloud and claims work.
  Figure names, the plugin and live events do not: the web port is only used
  after teddyCloud was verified at the address at home.
- If a download fails at home because teddyCloud restarts, the box may use this
  address for about a minute.
- The manufacturer-cloud fallback, if switched on, comes after both.

Figures loaded at home play from the SD card anywhere, without teddyCloud.

### Freshness check

After boot (as soon as teddyCloud is reachable), every hour
(`freshness_interval`, 15 to 720 minutes) and after a figure was removed (at
most every 15 minutes), always only while nothing plays, the box
sends UID and `audio_id` of every figure on the SD card to
`POST /v1/freshness-check`. teddyCloud answers with the figures that have new
content: a newer version in its library, a newer version in the manufacturer cloud
(if cloud access is enabled in teddyCloud) or live content. Those
files are renamed to `<file>.old`; the next time the figure is placed (or in
the nightly update) the new version is downloaded. If that fails, the `.old`
version is played instead. `.old` files are removed once the new version is
complete. A figure that is playing during the check is handled next time.
Up to 128 figures per check.

With a figure on the box at power on, it plays at once (the file on the card)
and the check waits until the figure is removed and the hash check of its file
is done, which can take a minute or more for a large file. Placing a figure
again before that postpones it further. To fetch changed content right away:
switch the box on without a figure, wait about 15 seconds, then place it.

The answer also carries the box settings from teddyCloud (*Settings →
box*, per box in the overlay; with "override cloud" off the values from
the manufacturer's app). TeddyBox takes over the ones that **changed there** since
the last check, so a setting changed on the box itself (setup page, INI,
Home Assistant) stays until it is changed in teddyCloud again. The first
check only stores the values. `tc_box_settings = 0` ignores
them.

| teddyCloud | TeddyBox |
|---|---|
| max volume speaker / headphones 0–3 | `volume_max` / `volume_max_hdp` 25 / 50 / 75 / 100 % |
| LED on / off / dimmed | `led_brightness` 3 / 0 / 1 |
| slap off / on | `slap` 0 / the previous level (3 if it was off) |
| slap direction "back on the left" | `slap_reverse` |

Log: `TCSET: Applying <n> box setting(s) changed in teddyCloud`. QEMU test
`tests/qemu/mkqtcset.sh run`.

### Claim (figure placed)

Like the original box, TeddyBox can report a placed figure to teddyCloud with
`GET /v1/claim/<rUID>` and the figure's token (5 s after placing). teddyCloud
shows it as the box's last figure and marks it as claimed. It is never sent
to the manufacturer-cloud fallback; but teddyCloud itself forwards claims to the manufacturer cloud
if its cloud access and "Forward claim" are enabled, so every placed
figure would reach the manufacturer. Therefore it is off by default; `claim = 1` turns
it on. Home Assistant shows the current figure anyway.

### Live events (RTNL)

Like the original firmware, TeddyBox sends box events over RTNL (4 byte
length + protobuf `TonieRtnlRPC`, on teddyCloud's API port with the box
certificate). teddyCloud shows them live in its web interface and passes
them to its own MQTT / Home Assistant integration; it does not forward them
to the manufacturer. Sent: figure placed and removed, audio id, playback starting /
started / stopped, volume (level and dB as the original), ears, slap
(knock), tilt chapter, charger on/off, and the firmware version
(`TeddyBox <version>`) after connecting. Only while teddyCloud is the
backend in use, never to the manufacturer-cloud fallback; events while it is not
reachable are dropped. The connection is closed after a minute without
events, and at once when a download or another request needs its memory
(see "one TLS connection at a time" below). It opens at the earliest 8 s
after a figure was placed; the events of that time are kept (up to the
length of the queue) and sent then. `rtnl = 0` switches it off.

teddyCloud reads the figure UID with a sign-extension bug: a UID whose lower
half is `0x80000000` or more shows up with `FFFFFFFF` in front in its event
view (the same happens with the original box).

QEMU test `tests/qemu/mkqrtnl.sh run` (checks teddyCloud's `/api/sse`).

## Downloads

- As in the original firmware, a download is written to `<file>.tmp` and only
  renamed to the final content file when it is complete and valid, so a partial
  download never looks like a figure. An interrupted download continues from
  the `.tmp` the next time. Tested in QEMU against teddyCloud
  (`tests/qemu/qemu_dl_test.c`).
- Full speed also while a figure plays (about 300 KiB/s; the decoder then
  needs about 40 % of one core at 160 MHz). `download_playing = <KiB/s>`
  limits it.
- **Hash check** (`main/taf_verify.c`): after each download and once per start
  for every figure played, a background task compares the SHA-1 of the audio
  data with the one in the TAF header (`Verify: Audio hash OK` / `MISMATCH`,
  about 30 s for 30 MB). It does not read the card next to the playback:
  a check asked for while a figure plays (the latest one) starts when the
  playback ends, and a figure placed during a check pauses it the same way
  (every burst of SD timeouts in #89 began with a check next to the
  playback); power off stops it. It also waits (at most 15 s) for an open
  connection to teddyCloud to end. A damaged file is renamed to `<file>.bad`
  and downloaded again next time (`tests/qemu/qemu_verify_test.c`).
- A failed download (teddyCloud unreachable or without the content) plays
  the original's network error sound. A figure that needs a download first
  waits up to 30 s for WiFi and teddyCloud (right after power on they need
  a few seconds) instead of failing at once; taken off meanwhile, nothing
  happens.
- The start jingle plays to the end, as on the original: a figure on the box
  at power on (or placed during the jingle) starts after it, at most 10 s
  later.

## Nightly update

Once a day at `update_hour` (local time, `timezone`; default 3 o'clock plus
0-29 minutes) the box wakes from deep sleep by timer, without sound or LED
and without reading NFC. It waits for the freshness check against teddyCloud
and then downloads every figure that has a new version (`<file>.old`) or an
unfinished download, one after another.

- On the charger always, on battery from `update_battery` (default 30 %,
  resting voltage; setup page: Figures tab, "Without the charger"), or with
  `update_battery = -1` only on the charger.
- A pressed ear stops it and starts the box normally; a download without
  progress for 2 minutes, low battery or 45 minutes in total stop it, the
  rest continues the next night or when the figure is placed.
- Downloading without the figure on the box needs its token. It is stored when
  a figure is placed (`/sdcard/TOKENS/<dir>/<file>`, same names as in
  `CONTENT`, 32 bytes, only written when it changes). Figures without a
  stored token are skipped. **The tokens give access to the figure's content in
  the cloud: whoever has the SD card has them.** Delete the `TOKENS` folder to
  remove them.
- At most 32 figures per night, the rest follows in the next nights.
- Planned when the box goes to sleep, at least one hour after the last run.
  Changing `update_hour` (setup page) plans it again for the new hour.
- Needs a valid clock (set from teddyCloud on every connection; kept in deep
  sleep, lost when the battery is removed: then the next normal start plans
  it again).
- The clock in deep sleep runs on the internal RC oscillator and drifts
  (seen: about 1 %, 9 minutes fast after 14 hours). At the first time sync
  after a sleep of 2 hours or more the box measures the drift
  (`Maint: Clock: … drift <n> ppm`), averages it with the previous value and
  keeps it in NVS. With it the clock is corrected at every wake and the
  sleep timer is lengthened or shortened, so the run starts on time and its
  result carries the right time. Values beyond 5 % are ignored.
- The result (also "skipped (battery x %)") is kept in NVS, so it survives
  power loss and flashing. After a run the box waits up to 30 s for MQTT, so
  Home Assistant gets it right away (diagnostic sensor "Last nightly
  update"). Every start logs
  `Maint: Nightly update: last <date>: <result>, next planned <date>`.
- The run notes the step it is in (`Maint: Step: …`). If it does not end
  normally (hangs, crash, power loss), the next start reports it as its
  result: "interrupted at: <step>" or "<result>, then: <step>". If the
  run is still going 50 minutes after it started (45 minutes plus 5 for
  sending the result), a guard notes "hung at: <step>" and switches the box
  off, silently, as after a normal run.

## teddyCloud plugin: remote control without Home Assistant

![The teddyCloud plugin with one box](docs/images/plugin.png)

`teddycloud-plugin/teddybox/` is a page for teddyCloud's web interface that
controls the boxes like Home Assistant does: what plays, previous/next
chapter, stop, volume, sleep timer, battery; LED, sound, maximum volume,
lowest step, switch-off time, slap and tilt; switch off, setup mode,
original firmware; the crash log. It also has an installer for new boxes
(backup, slot check and writing over Web Serial in the browser, or only
switching the boot slot, see "Install"). Copy the
folder into teddyCloud's `plugins` folder; details in its README.

The box and the page exchange files in teddyCloud's library
(`teddybox/<mac>/`), over teddyCloud's web port (`tc_web_port`, plain HTTP,
as for the figure names):

- The box writes `status.json` at start, every 30 s, on changes and before it
  goes to sleep, and uploads the end of `tb_crash.txt` as `crash.txt`. When
  teddyCloud refuses it (login, no space, folder deleted), the box creates its
  folder again and tries every 30 s.
- It polls `cmd.json` every 5 s while it is awake (10 s while a figure plays)
  and runs each command once (the last id is kept in NVS). Like the RTNL
  connection it waits during downloads, TLS handshakes, the check of a new
  file and the first 8 s after a figure was placed, the tight spots for the
  RAM. Its buffers (about 9 KB with the
  task) only exist while it is on. Commands older than 10 minutes are skipped
  when the box wakes up, settings are always applied.
- On by default once teddyCloud and its web port are set; `tc_remote = 0`
  switches it off. Needs teddyCloud's web interface without login: with the
  login of teddyCloud v0.7.1 (off by default) the page works after signing
  in, but the box is refused (401), so no status, commands or figure names.
  Playback and the other box requests on port 443 are not affected, Home
  Assistant does not need the web interface.

## Home Assistant

With `mqtt_host` set, the box registers itself via MQTT discovery as device
"TeddyBox" (`<id>` = `teddybox_<mac>`, 39 entities, one more in the debug build). The names below
are the English ones; with `text_language = de` Home Assistant gets them in German.

| Entities | |
|---|---|
| Status, Figure, Chapter, Chapters total | playing / idle, UID of the current figure, chapter |
| Figure name | name of the current figure: own name from the setup page, else teddyCloud's ("series – episode"), else the UID |
| Audio ID | of the content playing (hex, as in the log and in teddyCloud), diagnostic |
| Progress, Chapter progress, Played, Total duration | progress in % and minutes (from the Ogg granule positions), at most every 10 s. While a figure plays as it downloads, its length is unknown (progress by position in the file, no total duration); once the download is complete the duration is read from the file and shown |
| Download | % of a running download |
| Volume | number, limited by `volume_max` |
| Battery (estimated), Battery voltage, Charging, Battery low | charge estimated from the voltage (learned NiMH curve, smoothed, unknown while charging). The amplifier load is meant to be added back while playing; at the moment the box mostly measures a drop of 0 mV, so it is not (#108), see "Power" |
| Headphones, WiFi signal | |
| LED brightness, Slap (sensitivity), Slap reversed, Tilt (sensitivity), Speaker sound | settings, applied at once and saved to the INI |
| Stop, Next/Previous chapter, Power off | buttons |
| Charging light (switched off) | setting, see "Charging light while switched off" under "What works" |
| Battery test mode | setting, debug build only, see "Power" |
| Start original firmware | button, disabled by default in Home Assistant |
| Start setup | button: restarts into setup mode (in the home network, see "Setup page") |
| Sleep timer | number in minutes (0 off, up to 240), shows the minutes left; see "Sleep timer" |
| Diagnostics | free memory (now and minimum since start), start time, reason of the last start, firmware slot, last nightly update, battery curve (discharges learned), last discharge |

Topics: `teddybox/<mac>/state` and `/diag` (JSON),
`teddybox/<mac>/availability` (`online`/`offline`, also as last will) and
`teddybox/<mac>/cmd/<command>`. Commands that come with the retain flag
(stored on the broker) are ignored and deleted there: they would be repeated
at every start and override the settings. The box powers off when idle
(`idle_timeout`), Home Assistant then shows it as unavailable.

## Gestures

Aligned with the original firmware and the Hackiebox CFW, so parents with
several boxes use the same gestures:

| Gesture | Effect | as |
|---|---|---|
| ear briefly | volume up / down | original |
| slap on the side | next / previous chapter | original |
| tilt (out of the upright position) | wind forward / back while tilted; a box put down at an angle (bed, cushion) does not wind (`tests/host/accel_sim`) | original |
| both ears pressed, let go within 2 s | power off (figure position kept); `ears_poweroff = 0` or setup page switches it off. In setup mode it always works and leaves it without saving | Hackiebox CFW |
| slap upside down, either side | start the figure over | Hackiebox CFW (original: one chapter) |
| upside down, both ears 10 s, let go | restart (falling tone at 10 s) | original |
| upside down, both ears 20 s, let go | original firmware (LED blinks blue, falling tone) | TeddyBox only |
| small ear alone 2 s | sleep timer 30 min on / off | TeddyBox only |
| big ear while switching on | setup page | TeddyBox only |

The long gestures act when the ears are **let go**, not while held: the
firmware that starts next must not see both ears held upside down (in the
original that is restart, on the charger factory reset). Held 30 s, or the
box turned upright while holding: nothing. Without a working accelerometer
the long gestures also work upright. The original firmware's "both ears
5 s" (WiFi setup / offline mode) does nothing in TeddyBox. The gestures with both
ears run outside the main loop (in the I/O task with the accelerometer and
the battery), so restart and the switch to the original firmware also work
when the main loop hangs: the main loop is asked first, to end a download and
unmount the SD card, and has 3 s to begin with it and 30 s to finish. An ear
during the nightly update unmounts the card before the restart as well.

## LED

Colours as on the original firmware where it has the same state (orange =
battery low or an error, red = WiFi problem); brightness: `led_brightness`.

| LED | Meaning | Original firmware |
|---|---|---|
| white → blue → violet → green | starting | similar |
| green | ready, or a figure plays | green: ready, WiFi connected |
| blue/green, fast | figure placed, being checked or loaded | blue blinking fast: download |
| blue/green, slow | plays while the rest still downloads | – |
| orange | battery low: right from the start if the battery is below `BAT_LOW_LEVEL_D` at rest when the box is switched on, otherwise after 60 s below it (see "Power") | orange: battery low |
| red | battery empty: during the announcement, until the box switches off | red: battery empty |
| red, 3 blinks, then off | switched on with an empty battery: charge it for 5 minutes first | – |
| blue/orange | as the two above, battery low | – |
| orange blinking | the figure cannot be played (no content, download failed, not enough memory) | orange blinking: error |
| red pulsing slowly (idle) | no WiFi for more than 30 s; figures on the SD card still play (green) | red blinking: WiFi problem |
| blue/green, slow (setup) | setup page / setup mode | blue pulsing: connection mode; green blinking: not set up |
| blue blinking | ears held for power off / original firmware, backup | – |
| dim orange (switched off, on the station) | charging, see "Charging light while switched off" under "What works" | – |
| dim green (switched off, on the station) | learned charging time passed | – |
| fading out | power off | – |

`tests/host/check_ledman.py` checks that every LED state the firmware asks
for exists (a missing one shows nothing at all).

## Sleep timer

Hold the **small ear alone for 2 seconds**: the sleep timer starts with 30
minutes (long high beep); the volume step of the press is taken back. The
same again switches it off (long low beep). From Home Assistant the number
"Sleep timer" sets any time from 5 to 240 minutes (0 = off) and shows the
minutes left. Over the last third of the time (1 to 10 minutes) the volume
goes down to nothing, then the box stops and switches off. The volume
itself stays as it was; the ears and Home Assistant still change it during
the fade. The timer is not kept when the box switches off before.

## Audio

Output and volume work as in the original firmware:

- speaker: both channels mixed to mono (the class-D amplifier only gets the
  left DAC), driver gain 6 dB
- headphones: stereo, the speaker is powered down while they are plugged in
  (and the other way round)
- 16 volume steps per output, speaker -20 dB to +2.5 dB, headphones -20 dB
  to -2 dB; each ear press moves one step. The percent values in Home
  Assistant and in the settings map onto these steps.
- different from the original: one volume for both outputs. The original
  keeps one for the speaker and one for the headphones; here only the maximum
  is separate (`volume_max`, `volume_max_hdp`), and a volume above the maximum
  of the output in use is lowered for good (#197).
- `volume_min_db` (setup page: Box, "Lowest step"): the lowest step down to
  -40 dB; the steps up to the middle one are spread evenly down to it, the
  middle (the usual default volume) and everything above stay as in the
  original. Lower values made everything up to 25 % inaudible on the box and
  are taken as -40. `-64`: only the lowest step is silent (both DAC channels
  muted), all others as in the original.
- **DAC clocks within the data sheet**: PLL 98.3 MHz, DAC_CLK 49.152 MHz,
  DAC_MOD_CLK 6.144 MHz, DOSR 128. The values taken over earlier from
  RvX_TLV320DAC3100 ran the PLL at 295 MHz and the DAC far above its limits:
  high tones came out as strong spurs below them, nothing above 10 kHz
  reached the speaker. See `docs/original-firmware.md`.
- **Tones as on the original firmware** (`main/tones.c`), from the DAC's beep
  generator at the current volume, also over a running story: louder, quieter
  (20 ms), twice at the end of the range; next and previous chapter (slap,
  tilt); each step of winding; a figure's download is complete while it plays;
  restart gesture accepted. Only for what is done on the box, not for Home
  Assistant's buttons. Before, the ear tones lasted 7 instead of 20 ms and
  came once at the end of the range. The two tones of the sleep timer are
  TeddyBox's own.
- **Charger sound**: put on the charger while it is on, the box plays the
  original firmware's two tones (587 Hz for 95 ms, then 880 Hz for 1.5 s,
  fading out) from the DAC's beep generator, at the current volume, also over
  a running story. The charger must be there for 1 s, so a box wobbling on
  the station does not repeat it. An ear beep ends it. No sound when it is
  taken off, when it is switched on while on the charger, or while it is off.
- **Speaker EQ** in the DAC's own biquads (no CPU load), headphones stay
  flat. `speaker_eq` in the INI, on the setup page and in Home Assistant:
  - `full` (default, "Optimized"): 4th order Butterworth high-pass at 150 Hz,
    -5 dB at 470 Hz (Q 1.4), -3 dB at 1.65 kHz (Q 1.8), -3 dB at 6.3 kHz (Q 3)
  - `lowcut` ("Bass cut only", on the setup page "Bass cut"): only the high-pass
  - `off` ("Like original"): flat, as the original firmware

  The cuts come from phone measurements with third-octave test tones and pink
  noise (2026-11-21, see `speaker_eq.h`): flat, the box has +4 to +5 dB at
  400-500 Hz (closed foam cube), +3.5 dB at 1.6 kHz and +2.6 dB at 6.3 kHz.
  With `full` it is within about ±4 dB from 250 Hz to 16 kHz; measured with
  pink noise the EQ matches the computed curve within about 0.3 dB. The EQ
  only cuts, so it cannot clip. After writing, the coefficients are read back
  from the DAC (`DAC3100: EQ: full (coefficients checked)`).
- tests: `tests/host/test_speaker_eq.c` (response from the rounded 16 bit
  coefficients), `tests/host/dac_sim` (register model incl. clocks)

## Playback

### Opus decoder and CPU clock

libopus 1.5.2, fixed point, only the CELT part, like the original firmware's
decoder (`components/opus_celt`, symbols prefixed with `tb_` because ESP-ADF
links its own libopus), with an own Ogg demuxer (`main/ogg_demux.c`). The
figures' audio files are CELT only (also teddyCloud's encodes); a SILK/hybrid
packet (low bitrate speech) is skipped with a log line. ESP-ADF's decoder for
them (`decoder = adf`) is only in a build with ESP-ADF's pipeline, see below.

- The decoder runs on core 1. ESP-ADF's default, core 0, shares the
  core with WiFi, lwIP, esp_timer and the I2S output, and the decoder at the
  highest priority delayed the output there: small clicks, mostly at 160 MHz.
- `cpu_mhz = 160` (default) or `240`: fixed clock via power management (no
  light sleep). CELT at 160 MHz: about 32 % of one core, about 40 % while
  downloading.
- RAM while decoding music: about 60 KB instead of 126 KB with ESP-ADF. On
  the box (v0.7.0) while playing and downloading at the same time: about
  50-60 KB free, largest block 17-28 KB (before v0.7.0: 8-15 KB free,
  largest block 7.5-11 KB).
- A packet of 60 ms is decoded and passed on in its three frames of 20 ms
  (`main/celt_stream.c`, both pipelines): the PCM buffer takes 3.8 instead of
  11.5 KB. Checked on the PC against libopus, bit exact; first test
  on a box passed (25 Dec 2026, own pipeline).
- The task that decodes (18 KB stack, 11 KB used) is created once at power on
  and stays: a heap cut up by downloads and TLS handshakes cannot stop a
  start. With ESP-ADF's pipeline it is created for every playback.
  If the start fails anyway, the box tries again and then gives up cleanly
  (LED "failed", `Pipeline did not start`) instead of looking as if it
  played.
- Output is bit exact with the libopus reference (32 bit multiply path, as
  on every 32 bit CPU): `tests/qemu/qemu_codec_test.c` and
  `celt_host_reference.c`.

### Audio pipeline

One task of our own reads the figure, decodes it and writes to the I2S DMA
(#115). Up to v0.7.8-beta.1 ESP-ADF's audio pipeline did this with two tasks
and a ring buffer.

- `main/pb_pipe.h` is what `playback.c` uses, `pb_pipe_own.c` implements it.
  The sequence (start, end, stop, errors) is in `audio_pipe.c` without
  ESP-IDF, tested by `tests/host/test_audio_pipe.c`.
- About 14 KB less RAM while playing (calculated: no I2S task and copy buffer
  7 KB, PCM in frames of 20 ms 7.5 KB, no `esp_periph` task 4 KB, DMA 4 KB
  larger), firmware 129 KB smaller. PCM buffer 107 ms, as much as with
  ESP-ADF.
- The SD card is mounted once at the start by a short-lived task. A card that
  is not ready then gets one more try, not one every second.
- On a box (25 Dec 2026, debug builds, 12 and 9 min): chapters, seeking,
  figure changes, playing while downloading, 12 headphone changes and 5
  starts with the figure on the box, no crash and no allocation failure, heap
  minimum 21-27 KB. Still seen: a gap of 15-25 ms while the SD card writes a
  download slowly (up to 80 ms with ESP-ADF).
- In QEMU (`tests/qemu/mkqplay.sh`, `mkqpipe.sh`): PCM bit exact, figure
  played to its end and started again, played while it downloads, live stream
  that stalls, ends and is requested again.
- On a box with v0.7.8-beta.2 (25 Dec 2026, debug build, 66 min, 240 MHz): a
  figure to its end, 36 min in one go, resume after power off, no crash and
  no gap, heap minimum 15-23 KB. At 160 MHz: live stream (3 min) and figure
  changes without a gap. Not on a box yet: release build.
- The DAC and the board files still use ESP-ADF.
- ESP-ADF's pipeline is still there to compare: `idf.py -D
  SDKCONFIG=build-adf/sdkconfig -D
  SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.adf-pipeline" -B build-adf
  build` (`pb_pipe_adf.c`, with `decoder = adf` at 240 MHz and at most 96
  KiB/s for downloads while playing).

### Resume position

- Taking a figure off keeps its position (also through deep sleep, in RTC
  memory); put on again, it continues there. Played to the end, it starts
  from the beginning next time.
- An update can move this memory (seen from beta.2 to beta.5 of v0.7.8):
  then the position and the volume are reset once, the volume to its default.
- The position belongs to the content (audio ID of the file): a new episode
  on the same figure starts from the beginning. A download that continues an
  unfinished `.tmp` of the same content keeps the position; any other
  download starts from the beginning instead of waiting for blocks far into
  the file.

### SD card hangs and read-ahead

Some SD cards stop answering for about 1 s now and then (`sdmmc ... 0x107`),
often right after a long download.

- **Read-ahead** (`main/readahead.c`, like the original's separate SD task):
  an own task reads the next 8 blocks (32 KiB, about 2.7 s of audio, kept
  in a pool between figures) of a figure, so a hanging card does not interrupt
  the sound. During a TLS handshake (about 1 s) it gives 4 of them back, the
  handshake needs the memory. At the end of a
  figure the log shows `Read-ahead: <n> blocks from the buffer, <m> read
  directly`. QEMU test `tests/qemu/qemu_ra_test.c` (simulated hangs, seek, a
  file that grows while it is read, ending while the task hangs).
  `readahead = 0` switches it off for diagnosis.
- Playback reopens and retries failed reads. While the figure is still
  downloading it waits up to 3 s for data instead of treating it as the end.
- Downloads are written in 4 KiB blocks aligned to the file offset. A failed
  write reopens the file and retries up to 4 times. `received` only counts
  data that reached the card, so a resume continues at the right place.
  If the card gives up during a write, it may have kept only what was synced
  last: the next attempt looks at the file and continues at its end.
- The 3 s are per attempt: as long as the download runs, the playback asks
  again and goes on once the data is there.
- **While a figure waits for its download** (the saved position can be far
  into the file) the box does not count as idle: it does not switch off, and
  the low battery warning waits. Slaps change the chapter while waiting, a
  chapter that is already there starts at once. A figure taken off ends the
  wait at once; its download goes on for 3 s, so if the reader only lost the
  tag for a moment, nothing is aborted.
- An unfinished `.tmp` whose length no longer fits what teddyCloud offers
  (new content on the figure) is downloaded from the start instead of being
  continued. New content of exactly the same length is only noticed by the
  hash check.
- A download that loses its connection midway is resumed automatically
  with `Range` while the figure stays on the box and keeps playing what is
  there: up to 6 attempts after 2, 4, 8, 15, 30 and 30 s, counted again
  after every attempt that brought data. Without WiFi (router restart) no
  attempt is counted: the download waits up to 10 minutes for the WiFi and
  then goes on. The manufacturer's CDN sometimes drops
  connections that teddyCloud passes through slowly (teddycloud#585). If a
  server ignores the `Range`, the part already on the card is skipped
  instead of overwritten. Log: `[CDL] Connection lost at <x> of <y> bytes,
  resuming in <n> s (attempt <k> of 6)`. QEMU test `tests/qemu/mkqresume.sh`.
- **teddyCloud streams** (web radio and other live sources) are recognised by
  their length, which teddyCloud makes no multiple of 4096
  (`encode.stream_max_size`). A stream always plays from its start, is never
  resumed with `Range` (teddyCloud cannot continue a stream, teddycloud#606,
  #608), not resumed automatically after a lost connection, and its `.tmp`
  is deleted when it ends, so streams do not fill the card and the nightly
  update does not try to complete them (it also deletes left-over stream
  files). Log: `[CDL] teddyCloud stream (up to <n> bytes): not resumed, not
  kept`. A file that still arrives **completely** is no stream, even with
  such a length (some real figures end with a short page): it is kept like
  any figure (`[CDL] Complete file with a length that is no multiple of 4096:
  kept, no stream`). QEMU test `tests/qemu/mkqstream.sh`.
- A stream that **ends by itself** (teddyCloud closed the connection: a
  live channel was switched (teddycloud#617), teddyCloud restarted, or
  `stream_max_size` was reached) is requested again after 1 s while its
  figure stays on the box, so endless streams keep playing. If it ends three
  times in a row before 64 KB arrived, the box gives up with the network
  error sound. Log: `Stream ended after <n> bytes, figure still there`.
  Not when the transfer had ended more than 20 s before the playback did:
  teddyCloud encodes files and playlists faster than real time, a radio
  only in real time, so this was finite content played to its end
  (`Stream played to the end …: not requested again`).

### Full SD card

TeddyBox never deletes a figure to make room, and a download does not check
the free space first. Read in the code, not tried on a box:

- Hardly any space left: after several attempts the network error sound
  plays, although the network is fine (the log says `Connection lost` too).
  If the freshness check had parked a previous version (`.old`), that one is
  played instead.
- Space for the beginning only: the figure plays up to where the card was
  full and stops without a sound. The part stays as `.tmp`; the nightly
  update tries it again and does not get further either.
- Figures that are complete on the card play as before.
- Setup page: an upload that does not fit is refused. Settings are written to
  a new file first, so the old `teddybox.ini` stays if that fails.

The tab Figures on the setup page shows the free space; delete figures there
to make room. Making room automatically is an idea (#199).

### Diagnostics in the log

- `Decoder <adf|celt> at <MHz> MHz: <x> % CPU (of one core)` after 10 s of a
  figure, then every 30 s
- `[PB]: Audio: ...`: the output did not get its 192000 B/s over 5 s
- `Audio gap near m:ss: decoder late n x (longest x ms), output late n x
  (longest x ms)`: a 5 ms monitor; decoder late = PCM buffer empty, output
  late = I2S standing still with data waiting (the first one in a window adds
  the state of the `i2s` and `dec` tasks and what ran on each core)
- `Ogg: ... dropped`: packets the decoder had to drop
- `SD write ... ms/s`, `SD read at ... failed, reopening`, `Waited ... for the
  download's file lock`, `Playback caught up with the download`

## Power

- The NFC reader's RF field (70-130 mA while on) is only switched on for the
  moments a tag is queried: every 250 ms without a figure, every 500 ms with
  one. A figure returns to privacy mode without field, so each check unlocks
  it again with the password that worked before. Simulated with a virtual
  figure (`tests/host/nfc_sim`): field on about 4 % of the time instead of
  65-100 %, figure removal noticed after about 0.7 s.
- Tags of other makers without the NXP commands and without privacy mode
  (self-made figures) are found too: every second search also sends a plain
  INVENTORY (`./sim plain` in the simulation). The original firmware needs a
  patch for such tags (hackiebox_cfw_ng OFW patches).
- Peripheral power and SD card power are held off during deep sleep
  (digital pads would lose their level otherwise).
- On the charger the box sleeps with the ears as wake source and checks every
  5 minutes whether it was taken off. "On the charger" is the wake line held
  low or the station's 5 V rail (GPIO8) present: while charging the wake line
  is not always held low and moved now and then, which woke the box every
  few minutes. A wake by the wake line with no ear pressed while the line is
  low or the station is there sends the box back to sleep at once.
- After a wake from deep sleep the HA sensor "Reason of the last start"
  names the wake source and the line, ear and charger state right after
  it (`wake from deep sleep: wake line; then line high, ear none, charger yes`).
- Idle power off after 60 s by default (`idle_timeout`).
- **The battery** is NiMH: 3 cells, 3.6 V nominal, 2000 mAh. That shapes
  everything below: the voltage curve is flat in the middle and depends on
  the load (high internal resistance), the voltage stays raised for a while
  after charging (so a short charge reads far too full), the battery loses
  charge on its own over days, and NiMH chargers usually end a charge on a
  small voltage drop (-dV) rather than at a fixed voltage. A charge from
  empty took about 1.5 h at full current on a smart plug, then trickle.
- **Battery percent** (Home Assistant, plugin, charging light) comes from a
  curve rest voltage → percent. Until the box learned its own, it is a base
  curve measured on a box: the mean of seven full discharges played through
  to critical (volume 7 to 100 %, 8.8–12.1 h), from the Home Assistant
  voltage against the time left; the runs lay within 10–20 mV of each other,
  and the percent is off by 3 points on average against them:
  3.661 V = 10 %, 3.695 V = 20 %, 3.764 V = 50 %, 3.843 V = 80 %. The box learns
  the curve of its battery (`discharge_rec.c`, `discharge_model.c`, host
  test `tests/host/test_discharge_model.c`). The percent shown is smoothed
  (`battery_pct.c`, `tests/host/test_battery_pct.c`): an average over about
  2 minutes that only falls while discharging, rising only when the average
  stays 3 points higher for 5 minutes; the raw value jumped by 8–9 points
  within 10 minutes (30 mV of jitter under load, flat middle of the curve).
  The first 90 s after power on follow the raw value both ways: the start
  load (startup sound, WiFi, figure) reads up to 30 points low for ~30 s.
  The first 45 s therefore show the value from before the sleep or the
  restart, unless the box was charged in between.
  For an hour after a charge that did not count as full, the percent is
  capped by what the charge can have added (start level + charged time's
  share of a full charge): a NiMH battery shows a raised voltage after
  charging, so 15 minutes on the station from empty otherwise read as 85 %.
  The level noted when the box comes off the station is already capped, so
  the next charge does not start from a too high level.
  The learning:
  - a discharge starts when a full charge ends (its end was seen in the
    battery voltage, see the charging light; the time alone is not enough);
  - while awake it adds up running time every 2 s, playing counting more than
    idle (100 / 60 units per second, rough shares of the current), deep sleep
    almost nothing (1); it averages the rest voltage over 2 minutes and
    notes a point every 15 mV the average drops (at most 48, RTC memory).
    Noting the raw reading the first time it was 15 mV lower, as before,
    took the downward dips of its noise: replayed on seven real discharges
    that learned the curve 15 mV too low on average, with the averages
    0.1 mV;
  - reaching `BAT_CRITICAL` gives the whole curve: the voltage at 90, 80 …
    10 % of the running time, and the "capacity" in these units. Each
    discharge moves the curve an eighth of the way. It was half, then a
    quarter, but the learned curve ended up 10–20 mV below what the same
    discharges showed (percent 6 points high on average): the learning was
    biased by the way points were noted (see above, fixed). It stays weak
    until a box has confirmed the fix. Curves learned before were dropped
    once (NVS key `curve2`);
  - back on the charger earlier gives the upper part, once a complete one
    gave the capacity (a 32nd of the way);
  - stored in NVS (`TB_DIS`), the setup page shows it (System, Hardware,
    "Battery curve"), the log names the points;
  - **export** (System, Hardware, "Export battery curve", also
    `GET /api/battery_curve`): the voltage at each 10 % next to the base
    curve, and the line `static const uint16_t default_mv[DIS_POINTS] = {…};`
    that replaces the base curve in `discharge_model.c` (the only place it is
    defined; a host test checks the line is there once and rising). A curve
    learned on real boxes can so become the base for every box, which then
    keeps learning on top of it;
  - **reset** ("Reset battery curve", `POST /api/battery_curve/reset`),
    e.g. after a new battery: back to the base curve.

  Test file for a full discharge: `node tests/battery/make_discharge_taf.mjs
  out.taf [hours]` makes a 12 h TAF (72 chapters of 10 min, speech-like
  story and music at the loudness of the original figures' content, about -18 dBFS RMS) with the
  box's own encoder; upload it to a spare tag on the setup page.

  **Battery test with a switchable plug** (the station on a smart plug,
  Home Assistant), **debug build only**:
  `idf.py -D SDKCONFIG=build-debug/sdkconfig -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.debug" -B build-debug build`
  (`CONFIG_TEDDYBOX_BATTERY_TEST`; the normal build has none of it: no
  option, no switch, a switch left in Home Assistant by a debug build is
  removed). `battery_test` (setup page System, Diagnostics,
  "Battery test mode", or the Home Assistant switch of the same name) makes the
  box check the station every 60 s while it sleeps on it; when the station
  has lost its power the box starts by itself and plays the figure on it from
  the start. `tests/battery/home_assistant_battery_test.yaml` is a Home
  Assistant package that runs the cycles: plug on for 5 h, plug off, the box
  plays until it switches off at critical, plug on again. Every second charge
  runs with the charging light on, so the learned discharges show whether it
  changes how full the battery gets. Results: the sensor "Battery curve (discharges learned)" (its
  attributes hold the curve and the last discharge), the plug's power history
  for the charging. Switch battery_test off afterwards: a box that loses the
  station power would otherwise start by itself.

  Cost: about 300 bytes RTC memory, a few additions every 2 s, one NVS write
  per learned discharge. It learns only from discharges that start full;
  a box that mostly stands on the station learns slowly.

## Debug build

`idf.py -D SDKCONFIG=build-debug/sdkconfig -D SDKCONFIG_DEFAULTS="sdkconfig.defaults;sdkconfig.debug" -B build-debug build`
builds a firmware with the options of `sdkconfig.debug` (menu "TeddyBox" in
`idf.py menuconfig`); the release build has none of them:

- `CONFIG_TEDDYBOX_SD_LOG`: the whole log (what the serial port shows) also
  goes to `tb_log.txt` on the SD card, so no serial adapter is needed. Lines
  are collected in a 4.5 KB RAM buffer and appended every 5 s by a low
  priority task (5 KB stack: FATFS and the SD driver need about 3.5 KB), before
  power off and on a restart too (a crash loses the last seconds, the crash
  dump has the rest); a line with the clock time once a minute. At 4 MB the
  file becomes `tb_log.old.txt`. Setup page, System: size, download (both
  files), delete. About 11 KB RAM.
- `CONFIG_TEDDYBOX_BATTERY_TEST`: battery test mode, see "Power".
- `CONFIG_TEDDYBOX_DAC_CLIP_LOG`: once a second during playback the DAC3100
  overflow flags (page 0 reg 39) are read; a clip is logged with volume step,
  output and figure, then a summary per minute. Shows whether the loudest
  volume steps clip loud content (#93).

Two scripts read that log without a serial adapter (Python 3, no extra
packages); the box has to be in setup mode in the home network:

- `tools/logfetch.py <box>.local` downloads `tb_log.txt` into
  `./teddybox-logs/` and runs the check; `--delete` empties the log on the
  box afterwards (setup mode started with the ear at the box), `--watch` waits for setup mode and fetches every time the
  box appears.
- `tools/logcheck.py <log> [...]` prints a Markdown report for a test report
  issue: sessions and versions, crashes and resets, power offs without an
  unmounted SD card, memory minima, audio gaps, TLS failures. Exit code 0 (no
  findings), 1 (warnings), 2 (errors). WiFi names, passwords and IP addresses
  are left out of the report.

## Crash dumps

On a crash (exception, watchdog) the box writes a core dump to the
`coredump` partition (0x7e0000, 128 KB, already in the original partition
table) and restarts. At the next start the summary is logged
(`CRASH: Last crash (this firmware …): task …, PC …, backtrace …`) and,
once per crash, appended to `tb_crash.txt` on the SD card. The setup page
shows that file in the System tab (copy, delete), so the SD card can stay in
the box. Decode it with
the `.elf` of the same version (release files):

```sh
xtensa-esp32s3-elf-addr2line -pfiaC -e teddybox-vX.Y.Z.elf 0x4200aafa 0x42025b2a
```

or read the full dump with esptool (`read_flash 0x7e0000 0x20000 core.bin`)
and `idf.py coredump-info --core core.bin --core-format raw`. A dump holds
RAM contents (possibly WiFi data and keys): share the decoded backtrace, not
the dump. QEMU test `tests/qemu/mkqcrash.sh`.

## Network traffic

Without `boxine_fallback` the box only talks to what is configured:
teddyCloud (`cloud_host`) and the MQTT broker (`mqtt_host`), plus WiFi,
DHCP, ARP and DNS lookups for those host names in the local network. No
time servers (the time comes from teddyCloud), no telemetry. It shows up
in the router as `teddybox-xxxx`. Inbound, nothing listens in normal mode.
teddyCloud's box port is TLS with the box certificate. MQTT (with its user
and password) and teddyCloud's web port (figure names, plugin) are not
encrypted: use them in a network you trust.

In setup mode in the home network the box also serves the setup page,
answers mDNS for `teddybox-xxxx.local`, and on "Install vX.Y.Z" downloads
that release from github.com. The page in the browser asks api.github.com
for the latest release (from the browser, not the box). Checked with a packet capture in QEMU (Ethernet instead of
WiFi). Note that teddyCloud itself contacts the manufacturer cloud if its
`cloud.enabled` is on.

## Watchdog

Besides the ESP-IDF watchdogs (interrupts, idle tasks) TeddyBox watches its
own tasks: main loop and NFC must check in within 30 s, playback within
90 s, the cloud task within 120 s (a download in progress checks in with
every block). If one hangs, the box restarts instead of staying silent;
Home Assistant shows "Reason of the last start: crash: playback stuck for
91 s" and so on. A connection that sends nothing for a minute is given up
(the download is then resumed). QEMU test `tests/qemu/mkqtw.sh`.

## Other board revisions and SD cards

TeddyBox has been run on one box only (board `toniebox_esp32_v1.6.C`,
LIS3DH accelerometer, the box's original SD card). Other revisions may
differ; at every start the log shows what answers (`I2C checks`, SD card
size and speed from the SD driver), and the setup page lists it (System,
"Hardware"):

- **SD card**: size, free space, FAT type and cluster size.
- **DAC3100** (audio) and **TRF7962A** (NFC): found or missing.
- **Accelerometer**: only the LIS3DH at I2C address 0x19 is supported. If
  instead an MMA8451 (0x1C/0x1D) or a LIS3DH at 0x18 answers, or none, the
  log and the page name it: no tilt, slap or upside-down gestures; the ear
  gestures (also back to the original firmware) work upright. Such a board
  does not count as broken in the check after an update, so updates are not
  rolled back for it; an accelerometer that answers but does not work still
  is a reason to roll back.

Please report a box that differs as an issue, with the start of the log.

SD cards: some cards stop answering for up to about 1 s now and then,
mostly while a download writes (`sdmmc ... 0x107` in the log). Read-ahead
bridges that (see "SD card hangs and read-ahead"); if it still stutters:

- use a brand card (Class 10 / U1 or A1), not the cheapest no-name one;
- when formatting a card anew: FAT32 with 32 KB clusters (fewer FAT updates
  per download; the setup page shows the cluster size). exFAT does not
  work: TeddyBox is built without it, so cards over 32 GB have to be
  formatted as FAT32 with another tool;
- copy the whole content of the old card over, including `CONTENT`, the
  `teddybox` folder and `teddybox.ini`.

## Flash layout

The partition table is not changed. TeddyBox goes into the free slot first;
the first firmware update (with consent on the setup page) takes the slot of
the PD app, after that TeddyBox alternates between ota_0 and ota_1:

| Slot   | Address  | Original firmware            | TeddyBox installed | after the first update |
|--------|----------|------------------------------|--------------------|------------------------|
| ota_0  | 0x180000 | `toniebox-esp32-pd` (factory/fallback) | unchanged | **TeddyBox** (A/B) |
| ota_1  | 0x3a0000 | free (`TB_OTA/FREE`, may hold an old copy of the EU app) | **TeddyBox** | **TeddyBox** (A/B) |
| ota_2  | 0x5c0000 | `toniebox-esp32-eu`          | unchanged          | unchanged              |

Check your own layout first (`tools/make_otadata.py` prints the current
slots, NVS `TB_OTA` lists `EU`, `PD`, `FREE`; the boot log shows them as
`BootSel:` lines). The EU app is never touched, so the box can always go
back to the original firmware (both ears). The PD app only takes over when
the EU app is missing or invalid and then demands an update ("Codewort
Murmeltier"); without it there is no such fallback, but TeddyBox stays
bootable. Keep the flash dump: it contains the PD app if you want it back.

## Install (into the free slot)

Make a full backup first and keep it safe (it contains the box certificate
and the original firmware):

```sh
esptool.py -b 460800 read_flash 0x0 0x800000 backup.bin
python3 tools/teddybox_install.py backup.bin teddybox-vX.Y.Z.bin
```

Or in the browser: the installer of the teddyCloud plugin (`flash.html`,
Chrome or Edge, teddyCloud over https) does the backup, the same check and
the writing over Web Serial, see the plugin's README.

<details><summary>The installer in the browser</summary>

![Plugin installer: slots after the backup, boot slot switch, write](docs/images/installer.png)

</details>

`teddybox_install.py` reads the backup and finds the slot TeddyBox may go
into: which slot holds the original EU firmware (app headers, NVS
`TB_OTA`, the slot that boots now) and which one is free. Which slot that
is differs between boxes: after updates of the original firmware, the EU
app can sit in ota_1 instead of ota_2. It writes `otadata_teddybox.bin`
(boot selection for that slot) next to the backup and prints the esptool
command; `--write` (and `--port`) runs it after asking. It stops without
writing anything if the layout is unexpected, the free slot is not
certain or the TeddyBox file is not a complete image (checksum, SHA-256).
NVS `TB_OTA` can be out of date on a box that already ran TeddyBox (it
still names the slot TeddyBox went into as the EU app); then, if exactly one
other slot holds the original firmware, the slots count.

Only the free slot and the 8 KiB boot selection are written. Bootloader,
partition table, NVS, certificates and both original apps stay as they are.
Never flash a bootloader, a partition table or an `ota_data_initial.bin`.

The manual way, only if you checked your layout (see "Flash layout"; here
ota_1 free):

```sh
python3 tools/make_otadata.py backup.bin 1 otadata_teddybox.bin
esptool.py -b 921600 write_flash 0x3a0000 teddybox-vX.Y.Z.bin 0x16f000 otadata_teddybox.bin
```

Back to the original firmware: the button "Start original firmware" on
the setup page or in Home Assistant, or on the box: **upside down**, both
ears held **20 s** (falling tone at 10 s, LED blinks blue and the tone again at 20 s), **let
go** (see "Gestures"). Or with esptool:

```sh
dd if=backup.bin of=otadata_original.bin bs=4096 skip=367 count=2
esptool.py write_flash 0x16f000 otadata_original.bin
```

Back to TeddyBox after that, without writing the firmware again: in the
plugin's installer, after the backup, "Or only switch the boot slot", or

```sh
esptool.py -b 460800 read_flash 0x0 0x800000 backup.bin
python3 tools/teddybox_install.py backup.bin --boot ota_0   # the slot TeddyBox is in
```

Both only offer slots that hold a complete TeddyBox or original EU image
(checksum and SHA-256 checked in the backup) and write only the boot
selection.

**The original firmware can overwrite TeddyBox.** While it runs with
internet access, the original firmware looks for updates. It writes an
update into the slot it lists as free in NVS (`TB_OTA/FREE`), boots it and
confirms it itself, so the bootloader does not go back to TeddyBox. TeddyBox
never changes `TB_OTA`, and the installer puts TeddyBox into exactly that
free slot, so on a box with TeddyBox the update usually lands on TeddyBox.
Seen in a flash dump: v5.236.0 went into the slot that was free before, and
`TB_OTA` swapped `EU` and `FREE`. If you only need the original firmware for
a moment, keep the box offline. If it has to go online, keep your backup and
expect to install TeddyBox again afterwards. Make a new backup first: the
installer then finds the new layout.

**Passing a TeddyBox on** needs neither the original firmware nor a factory
reset: the tonies account is not stored on the box, and TeddyBox does not
use one. The new owner sets their own WiFi, and their teddyCloud if they use
one, on the setup page. The previous owner can remove the box from their
household in the Tonies app or on my.tonies.com. TeddyBox itself cannot join
a household. Not tested yet: whether the manufacturer cloud (`boxine_fallback`)
still delivers content to a box without a household (issue #172).

## Firmware updates

Updates of TeddyBox itself are installed on the setup page (System tab,
section "Firmware"). Outside setup mode the box has no port for updates;
setup mode is started at the box (big ear while switching on) or with the
"Start setup" button in Home Assistant.

- **Online update**: when setup mode runs in the home network, the page asks
  GitHub (api.github.com) for the latest release of
  `Sandbox-Vibes/teddybox` and offers "Install vX.Y.Z" if it is newer. On a
  development build newer than the release (`vX.Y.Z-n-g<hash>`) it offers
  "Back to vX.Y.Z" as a secondary button that asks first. The
  box then downloads `teddybox-vX.Y.Z.bin` of that release itself over
  HTTPS (certificate check with the common CA bundle), compares it with the
  release's `SHA256SUMS` and installs it like an upload. Only release tags
  like `v1.2.3` of that repository are accepted, the page cannot make the
  box load anything else. In hotspot mode (no internet) only the upload is
  offered.
- **Upload**: choose a `teddybox-*.bin` from a release (or your own build).
- Both need the small ear at the box. The files are not signed: only install
  what you got from the release page or built yourself.

- The image is checked before anything is written: ESP32-S3 image with
  project name `teddybox` (original firmware apps are refused), fits the slot,
  SHA-256 verified at the end.
- The first update needs the slot of the PD app (stock layout: PD,
  TeddyBox, EU app); the page asks before using it. After that TeddyBox
  alternates between the two slots, the EU app is never touched.
- Rollback: the original bootloader supports it. A new version boots "on
  probation", checks SD card, DAC, accelerometer and NFC chip and confirms
  itself after running 10 seconds (or once the setup page is up, or when it
  is switched off normally before that). If it crashes, restarts or a check
  fails before that, the bootloader starts the previous version again. While
  on probation the box never goes straight back to sleep after a wake (e.g.
  put on the charger): that would count as a restart and roll it back.
- Switching to the original firmware (both ears) marks it valid right away,
  so it does not fall back to TeddyBox after its first restart.

Tested in QEMU with the original bootloader from a flash dump: refused
images, PD consent, update, rollback of an unconfirmed version, alternating
updates, switch to the original firmware.

## Build

Built and tested on Linux with ESP-IDF v5.5.6 (supported by Espressif until
January 2028) and ESP-ADF v2.8 (only its components and esp-adf-libs; ADF's
own esp-idf copy is not used).

```sh
./setup_libs.sh            # clones esp-idf v5.5.6 and esp-adf v2.8
. ./env_vars.sh
cd teddybox && idf.py build
```

Without access to components.espressif.com (the IDF component manager),
`./setup_libs.sh offline` fetches the three registry components ESP-ADF needs
(jsmn, nghttp, zlib) from GitHub; `env_vars.sh` then sets
`IDF_EXTRA_COMPONENTS` and turns the component manager off.

Notes on the IDF 5 port:

- `components/audio_stream` is a slim copy of ADF's: only the I2S and raw
  streams (the original pulls in esp-sr on the ESP32-S3).
- The project only builds what `main` needs (`set(COMPONENTS main)`).
- ESP-ADF headers still use the old FreeRTOS type names, hence
  `CONFIG_FREERTOS_ENABLE_BACKWARD_COMPATIBILITY`.
- TRF7962A direct commands need an extra SPI clock; the ESP32-S3 cannot send
  a single extra bit, so it sends two (`trf7962a_command`). At start the
  driver checks that a direct command (software init) has an effect.
- Release build (`-O2`); TLS handshakes in QEMU about 20 % faster than -Og.
- Small TCP window (5.7 KB) and few WiFi RX buffers. A 23 KB window with 32
  dynamic RX buffers let the free heap fall to 8 KB on the box during a
  download.
- WiFi, lwIP, heap and FreeRTOS functions stay in flash, not IRAM: about
  70 KiB more heap at start (330 instead of 260 KiB).
- Task watchdog panics (reboot) if an idle task is starved for 5 s.
- Memory while a figure plays and downloads is the tight spot (8-15 KB free
  before). The big buffers are taken once and kept: the cloud task's
  request, receive, header and SD write buffers (7.7 KB, at the first
  request), the read-ahead blocks (pool of 8 x 4 KB) and the CELT decoder
  buffers (about 25 KB, from the first figure on). Ears, accelerometer and
  battery share one task (`[TB] io`, 50 ms tick, 3.5 KB stack) instead of
  three (8.5 KB).
- One TLS connection at a time (`main/tls_slot.c`), from the handshake to the
  close: cloud requests, downloads, RTNL, the connection check of the setup
  page and the online update take turns. The connection check (after 10 s)
  and the online update (after 30 s) go ahead anyway. RTNL gives way within
  100 ms. A connection on which nothing can be sent for 5 s is given up
  (`main/tls_write.c`). In the first 8 s after a figure was placed or its
  playback began, only downloads and the time request may connect. The
  figure names (plain HTTP) take their turn in the same way, and the
  discovery messages for Home Assistant wait up to 15 s for the start to
  settle.
- Task stacks are sized from the box's own measurements (`MEM: stack
  unused` in the log, every 30 s while playing), each with at least 1 KB
  left: decoder 18 KB, NFC 4.5 KB, mqtt_ha 5 KB, RTNL 4 KB, read-ahead
  3 KB, esp_timer 2.5 KB.

## Tests

```sh
make -C tests/host             # host unit tests, no ESP-IDF needed
make -C tests/host test-asan   # the same with AddressSanitizer and UBSan
make -C tests/host test-tsan   # audio pipeline: random starts, stops, errors (ThreadSanitizer)
make -C tests/host/fuzz run    # libFuzzer, 60 s per parser (needs clang)
```

Run the host tests outside the ESP-IDF environment (its `env` sets a cross
compiler): `env -i HOME=$HOME PATH=/usr/local/bin:/usr/bin:/bin make -C tests/host test`.

The fuzzers (`tests/host/fuzz/`) cover the parsers that read data from
outside: mDNS, HTTP responses, Home Assistant commands, the freshness check,
Ogg pages, the figure names file and `teddybox.ini`, as well as the decoder
(`celt`) and the reading of a figure's file while it plays, with chapters,
a running download and SD card errors (`taf_read`). With ESP-IDF at hand
also the whole API of the setup page (`portal`) and what teddyCloud's web
interface answers (`tc_json`). Each runs
`FUZZ_SECONDS` (default 60) from a small seed corpus (`corpus/<name>`, made
up data, no figure audio); one alone with `run-mdns` etc. A crash leaves
`crash-<hash>` there (reproduce with `./fuzz_<name> crash-<hash>`) and fails
the run. PRs that touch a parser run them (`docs/TESTPLAN.md`, L0).
`fuzz_charge` is no parser: it plays random stories of charges, discharges,
restarts and power losses with the real charging and battery code.
`fuzz_nfc` runs the reader task and the driver of the reader chip against a
simulated chip: noise, collisions, cut answers and no memory for a transfer.

`tests/host/box_sim` runs the playback and the whole cloud code together,
50 times faster than on the box: figures are placed, swapped and taken off
while the WiFi drops, teddyCloud answers strangely, the SD card fails and
the memory runs out. After every such storm a figure has to play completely
with the right data, without a lost block of memory or a file renamed while
it is open. `./sim <seed> <rounds> [w|s|m|n]` runs more of it, a failure
prints the last log lines and can be repeated with its seed (nearly: the
threads are real).

`./ops <seed> <starts> [w|s|m|q|h|-]` in the same folder adds the hands: the
main loop, the figure reader, the accelerometer and the DAC driver run too.
Ears, slaps, tilts, headphones, one or two figures, the sleep timer and Home
Assistant act in random order and at the same time, also while the box
switches off, which it does in all twelve ways it knows. With ESP-IDF at hand
its MQTT client is connected to a server that disappears, hangs, sends
rubbish or has stored commands (`q`), and the remote control, the figure names
and the RTNL events run against a copy of teddyCloud's web interface that is
gone, wants a login, cuts its answers or loses them (`h`, `web.c`): no command
may be carried out twice, no RTNL frame may be wrong. In between the box must obey at once,
play the right figure, be silent without one, show the right state in Home
Assistant, switch off in time with the card unmounted and nothing else, and
go on where it stopped. `make -C tests/host test-oom` lets every single place
that asks for memory get none, once or for 20 s: afterwards everything has to
work by itself. `make -C tests/host/box_sim mosquitto MOSQUITTO=<path>` runs
all Home Assistant commands, once, twice and stored (`retain`), against a real
mosquitto that is restarted in between.

Both `./sim -cases` and `./ops -cases` play single stories step by step, one
for each bug fixed there: a long wait for a download, a tag lost for a second,
changed content, an ear gesture during a download, a warning at the wrong
moment, or a card unmounted while the crash log is being sent.

`tests/host/lock_sim` puts an empty box on the station, takes it off, tries to
start it and takes its battery out in random order: it must not start after
less than about 5 minutes of charging, and always after that.

`tests/host/setup_sim` does the same as `ops` for the setup mode (needs ESP-IDF's
cJSON): a browser asks for everything in any order, next to an online update,
and leaves by saving, both ears, an empty battery or by going away. Only one
update may write, none may be cut off by a restart, and what the page reports
as saved or installed has to be there afterwards.

`tests/host/guard_sim` checks who may do what on the setup page (other web
pages and host names, the small ear, the MQTT password) and when WPS runs.

`make test-days` (`SEED=`, `DAYS=`; not part of `make test`, a day takes 10 to
60 seconds) lets that box live for weeks: used by day, asleep or awake on the
charger, the nightly update, new episodes at teddyCloud, hours without WiFi.
It checks that new versions are noticed in time, that the update runs once a
night at its hour (also when the clocks change) and that nothing gets lost.
`./days <seed> <days> <uptime>` starts after that many days of uptime, for the
counters that turn over after 25 to 248 days.

`tests/host/power_sim` takes the power away after any sector written, on
ESP-IDF's own FatFs (needs `IDF_PATH` or `./setup_libs.sh`, else skipped):
at every point of saving the settings and the figure names, and at random
points of downloads and playback (`./box <seed> <cuts>`). Afterwards the
card must be sound, and the old or the new state there completely.

`tests/host/ota_sim` does the same to firmware updates, with ESP-IDF's own
update code and the bootloader's choice of the slot: the power goes away at
every single flash access of an update and of the start after it
(`./sim -all`), and in random stories with good, damaged and crashing
versions and the way to the original firmware and back (`./sim <seed>
<starts>`). The box always has to start a complete version that worked or was
just installed, and the original firmware must not change by a byte.

`tests/host/reset_sim` runs the factory reset on ESP-IDF's own NVS and FatFs
(needs `IDF_PATH`, else skipped): random cards and settings, the power goes
away again and again. Afterwards everything that has to go must be gone, also
from the erased parts of the NVS, and the rest unchanged (`./sim <seed>
<rounds>`; `./sim -nvs <file>` with the 16 KB NVS partition of a box, which is
only read). `NVS_IDF=` takes the NVS of another ESP-IDF, such as the 5.0.1 of
the original firmware. The page's side of it: `tests/web/reset_ui.py`.

QEMU tests (decoder, downloads, read-ahead, hash check, setup and figures
pages, nightly update, a playback start after a failed pipeline start, ...):
see `tests/qemu/README.md`. The TAF encoder of
the setup page: `tests/web/run.sh` (Chrome via Playwright, decoded with the
box's own decoder).
The small ear on the setup page: `tests/web/ear_ui.py`.
The plugin's installer page: `tests/web/flash_ui.py`; the Figures upload
field (TAF or audio): `tests/web/tonie_upload.py`. The screenshots in
`docs/images/` (made-up data, no box needed): `tests/web/screenshots.py`;
both need the plugin served by a local teddyCloud.

## Background

`docs/original-firmware.md` describes what TeddyBox needs to run next to the
original firmware (flash layout, NVS, teddyCloud protocol, SD card) and what
it uses of it.

## Disclaimer

TeddyBox is an independent, unofficial hobby project. It is not affiliated
with, endorsed, sponsored or supported by tonies GmbH & Co. KG (formerly
Boxine). "Toniebox", "Tonie", "tonies" and related names and logos are
trademarks of tonies GmbH & Co. KG; all rights to them, to the original
firmware and to the tonie content remain with tonies GmbH & Co. KG and the
respective rights holders. The names are used here only to describe what the
firmware works with; apart from that, this README uses neutral terms ("the
box", "figure").

This repository contains no original firmware, no audio content of tonies
and no keys or certificates of any box. The system sounds and the
certificates are read at runtime from the user's own box.

Installing custom firmware is at your own risk: it may void the warranty
and can make the box unusable until the original firmware is restored.
Make the backup first (setup page or esptool). Only use content you are
entitled to use.

## License

The work of this fork is MIT or CC0-1.0, at your choice; upstream TeddyBox
and the bundled third-party code keep their own licenses. See `LICENSE` and
`LICENSES.md`.
