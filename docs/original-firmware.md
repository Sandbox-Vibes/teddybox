# What the original firmware tells us

Findings from the flash dump of one box (ESP32-S3, 8 MB flash), original
firmware `toniebox-esp32-eu` v5.235.0 built with ESP-IDF v5.0.1. No keys,
passwords, network names or device identifiers are reproduced here.

The original firmware has almost no readable log texts (its own logger), so
constants like buffer sizes or timings cannot be read from strings. Some of
them were read from the disassembly, see "Read from the disassembly".

## Flash layout

| Partition | Offset | Size | Content in the dump |
|---|---|---|---|
| phy_init | 0xa000 | 4K | RF calibration |
| nvs | 0xb000 | 16K | settings, WiFi (see below) |
| assets | 0xf000 | 1408K | FAT: `CERT/` (ca, client, private .der), `FW/sfx.bin` (system sounds, 882 KB), `WWW/` (setup page, the directory entry is damaged in this dump) |
| otadata | 0x16f000 | 8K | |
| ota_0 | 0x180000 | 2176K | `toniebox-esp32-pd` v5.235.0 (production firmware, see below) |
| ota_1 | 0x3a0000 | 2176K | `toniebox-esp32-eu` v5.235.0 |
| ota_2 | 0x5c0000 | 2176K | `toniebox-esp32-eu` v5.235.0 (identical to ota_1) |
| coredump | 0x7e0000 | 128K | empty: the original never crashed on this box |

The bootloader is the manufacturer's own (IDF 5.0.1); settings of our bootloader build
have no effect.

## NVS (namespaces and keys)

- `TB_META`: `VERSION`, `FACTORY_RESET`, `FIRST_BOOT_EU`, `SLEEP_ACTIVE`,
  `HW_REVISION` (6 byte blob, all zero on this box), `CHECKRIDE_PD`
- `TB_SETTINGS`: `BAT_CRITICAL` 3600, `BAT_LOW_LEVEL_D` 3670,
  `BAT_LOW_LEVEL_U` 3700 (mV), `LANG_ID`, `FAC_LANG_ID`, `REGION` "EU"
- `TB_OTA`: slot roles `EU` = ota_2, `PD` = ota_0, `HWTEST` = ota_0,
  `FREE` = ota_1, plus SHA1s and timestamps (`PD_TIME`, `WEB_HTML_TIME`,
  `SFX_TIME`)
- `TB_FILES`: `KEY_TIME`, `CERT_TIME`
- `TB_WIFI`: `INDEX`, `SSID0/1`, `PW0/1` (two stored networks)
- `nvs.net80211`: IDF WiFi driver data

The original writes `SLEEP_ACTIVE` to NVS on every sleep/wake (dozens of
erased entries); TeddyBox avoids NVS writes.

## The production firmware (`toniebox-esp32-pd`, ota_0)

Factory firmware: registers the box and writes figures (`/v1/pd/register`,
`/v1/pd/tagging`, `/v1/pd/tagging/secret`, `/v1/pd/content/`,
`/v1/pd/pass`, `/v1/certificate`, host `fcs.tbs.toys`), hardware test mode
(`HWTEST`, `MSG_TEST_MODE`), uses `ISO15693_WriteSingleBlock`. Not useful
for TeddyBox and never to be contacted. On a box running TeddyBox in ota_0
it is overwritten; the dump is then the only copy.

Internal message names (only readable in the pd build):
`MSG_INIT`, `MSG_BATTERY_LOW`, `MSG_POWER_NEAR_EMPTY`,
`MSG_ENTER/EXIT_LOW_BATTERY_MODE`, `MSG_ENTER/EXIT_OFFLINE_MODE`,
`MSG_CHARGER_REMOVED_POWER_EMPTY/OK`, `MSG_DOWNLOAD_FINISHED`,
`MSG_AP_MODE_EXIT`, `MSG_PULSE_BRIGHTNESS`, `MSG_LONG_ERROR`,
`LEDSTATE_MAT_RECONNECTING`, `MAT_BATTERY_LOW/OK`; "SD task has been stuck
for more than %lu ms".

## Structure of the original (`toniebox-esp32-eu`)

Source files named in the binary:

- tasks: `main`, `tb_task`, `tb_task_coop`, `tb_supervisor`, `hmi_task`
  (ears), `led_task`, `nfc_task`, `sd_task`, `dl_task`, `rtnl_task`
- buffers: `dl2sd_double_buffer` (download → SD), `sd2pl_double_buffer`
  (SD → player), `pl2iis_double_buffer` (player → I2S). SD access runs in its
  own task, decoupled from decoding by double buffers.
- audio: `CO3100.c` (DAC3100), `pcm_handler.c`, `sfx.c`, and a bundled
  libopus with **only the CELT part** (`celt/*.c` + `src/opus_decoder.c`, no
  SILK): the figures' audio files are CELT only.
- sensors: `mems.c` with **`LIS3DH.c` and `MMA8451.c`**: there are box
  variants with an MMA8451 accelerometer (TeddyBox supports LIS3DH only).
- NFC: `trf7962a.c`, `iso15693.c`, `nxp_icode_slix.c`
- network: `net.c`, `netman.c`, `wifi.c`, `tbs.c`, `ota_tbs.c`,
  `http_client.c`, `tcpclient.c`; setup hotspot name `Toniebox-%02X%02X`,
  setup page `/assets/www/index.html` with `/toniebox.js`

## Cloud requests of the original

`/v1/time`, `/v1/freshness-check`, `/v1/content/`, `/v2/content/`,
`/v1/claim/`, `/v1/log`, `/v1/ota/%d?cv=%lu`, header `X-Toniebox: %s`;
hosts `prod.de.tbs.toys`, `rtnl.bxcl.de` (RTNL live log). teddyCloud
implements all of them (`handleCloudClaim`, `handleCloudLog`, RTNL decoding).

`/v1/claim/<ruid>` is sent when a figure is placed; teddyCloud marks the figure
"claimed" and keeps its cloud auth. TeddyBox did not send it before.

The EU firmware has no request for the account: nothing for household,
registration, pairing or reset. The setup page only takes WiFi (network list as
`{"security":..,"name":..}`, form fields `__SL_P_US*` in the style of the
CC3200 SimpleLink page). The box is linked to a household between the Tonies
app and the cloud, not by the box (issue #172).

The **production firmware** (`toniebox-esp32-pd`) does have one:
`POST /v1/cloud-reset`. The path is in v5.235.0 in our dump and in none of the
EU versions there. thib3113 recorded it after a factory reset (#172, 31 Dec
2026, one run): empty body, answer `200 {}`, then `/v1/ota/5`, `2`, `6` and
`3`, the last one with the EU firmware, which the box installed and started.
After that the box could be linked to another household. Whether the
`cloud-reset` alone is enough was not tested. TeddyBox does not send it.

## v5.236.0 and self-updates (second dump, 2026-12)

A second dump (patched for teddyCloud, no TeddyBox installed)
shows the original firmware after an update of its own:

- ota_0 `toniebox-esp32-pd` v5.235.0, ota_1 `toniebox-esp32-eu`
  **v5.236.0**, ota_2 `toniebox-esp32-eu` v5.235.0; all built with
  ESP-IDF v5.0.1. Same cloud paths in both EU versions.
- The update went into the slot that was free before: NVS now has
  `TB_OTA/EU = ota_1`, `FREE = ota_2`. On a box with TeddyBox in the free
  slot, an update of the original firmware overwrites TeddyBox.
- The newest otadata entry (seq 0x11, ota_1) is `VALID`. Only the running
  app writes that state, so the original firmware confirms itself after an
  update (its binary contains the state names `PENDING_VERIFY`,
  `UNDEFINED`). When it does that is not known; booting it "on probation"
  to get back to TeddyBox automatically is therefore not reliable.
- `FACTORY_RESET` in `TB_META` only appears in the PD app, not in the EU
  app: it is a production flag, not the factory reset by ear gesture. For
  what that reset changes, see "Factory reset" below.
- `HW_REVISION` is not all zero in this dump.

## Read from the disassembly (v5.236.0, 2026-12-23)

Static reading of `toniebox-esp32-eu` v5.236.0 from an unpatched dump;
nothing here was measured or tried on the box.

**Ears and position (`hmi_task.c`)**, the times are in the code:

| Condition | Result in the code |
|---|---|
| one ear held 3 s | an event of its own, once per press |
| both ears held 5 s, box not upside down | one event |
| both ears held 10 s, box upside down | one of two events, chosen by the level of an input |

The two 10 s events were followed: without the charger it is a restart, on
the charger the factory reset (next section). Interpretation, not followed:
5 s is the WiFi setup / offline mode. The meaning of the 3 s event is not
known.

**Factory reset** (upside down, on the charger, both ears 10 s), in this order:

1. The boot slot is set to the one named by `TB_OTA/PD` (`ota_0` as
   delivered, the production firmware). If that fails, the reset stops here.
2. `TB_WIFI`: `SSID0`-`SSID6` and `PW0`-`PW6` are erased, `INDEX` is set to 0.
3. SD card: everything in `content/` is deleted, except folders whose name is
   a hex number from `00000000` to `00000003` (the languages of the system
   sounds), then everything in `trashcan/`. This ends after 10 minutes at
   the latest.
4. The settings kept in RTC memory (volume and others) are cleared.
5. `TB_META/FIRST_BOOT_EU` is set to 1, then the box switches off.

The reset routine does not touch the region and the battery thresholds in
`TB_SETTINGS`, the certificates in the assets partition, the firmware slots
themselves, or other folders on the SD card. The message to the server comes
afterwards, from the production firmware (`POST /v1/cloud-reset`, see "Cloud
requests of the original").

The next start is therefore the production firmware, not the EU firmware.
What it does then was not followed in the code. Recorded once by thib3113
(#172): it reports the reset to `prod.de.tbs.toys`, then loads the EU firmware,
which starts next. The host `fcs.tbs.toys`, which it also knows, did not appear
there. With TeddyBox in the slot
`TB_OTA/PD` points to, TeddyBox would start instead, without stored WiFi and
without the figures' files.

Measured on a box with v5.237.0 (issue #172, NVS and `otadata` before and
after the reset; the box had only the original firmware):

- `TB_SETTINGS/LANG_ID` went back to the value of `FAC_LANG_ID`. This was not
  seen in the disassembly of v5.236.0.
- `TB_META/FIRST_BOOT_EU` went from 0 to 1 and `TB_WIFI/INDEX` from 1 to 0,
  as in the steps above. The stored network is marked as erased (step 2); the
  old bytes stay readable in a flash dump.
- One `otadata` entry went from seq 0x1b to 0x1e, which selects `ota_2`. On that box
  the production firmware is in `ota_2` (`TB_OTA/PD`), which fits step 1.

**Audio (`CO3100.c`, `pcm_handler.c`, `pl_task.c`)**

- DAC clock registers: see "DAC3100 clocks" below. Processing block PRB_P25.
- The 16 volume steps for speaker and headphones are identical to
  `vol_table_spk` and `vol_table_hp` in `dac3100.c`.
- Speaker and headphones each have their own current step and their own
  maximum step. An ear press changes only the output in use, switching the
  output applies the stored step of the new one. Both start at step 8 (0 to
  15) and are kept in RTC memory during sleep. TeddyBox has one volume for
  both so far (#197).
- **Tones of the beep generator** (`sfx.c`, `CO3100.c`), not files. "after"
  counts from the start of the tone before; the level follows the volume:

  | When | Tones | TeddyBox |
  |---|---|---|
  | ear, louder | 800 Hz 20 ms | same |
  | ear, already loudest | 1000 Hz 20 ms, again after 50 ms | same |
  | ear, quieter | 500 Hz 20 ms | same |
  | ear, already quietest | 300 Hz 20 ms, again after 50 ms | same |
  | next chapter | 587 Hz 85 ms, after 155 ms 784 Hz 85 ms | same |
  | previous chapter | 587 Hz 85 ms, after 155 ms 440 Hz 85 ms | same |
  | wind forward, each step of 40 KB | 784, 831, 880, 932 Hz, 100 ms each | same, each step of 20 KB |
  | wind back, each step | 932, 880, 831, 784 Hz, 100 ms each | same |
  | charger connected (stable for 1 s) | 587 Hz 95 ms, after 100 ms 880 Hz 1470 ms fading out | same |
  | download of the playing figure complete [interpretation] | 659 Hz 40 ms, after 150 ms 523 Hz 1050 ms fading out | same |
  | long gesture accepted, before a restart and in some other states [interpretation] | 880 Hz 70 ms, after 180 ms 440 Hz 1200 ms fading out | for restart and original firmware |
  | no use found | 831, 587, 784, 554, 740, 523 Hz, 130 ms each, 250 ms apart | none |

  The winding tones are three volume steps quieter than the others. A fading
  tone has its level lowered in single steps to the minimum over its length.
  "Interpretation": the tones are read in the code, what they stand for is
  concluded from the state they are started in. The charger sound is put off
  in one state of the main task (not identified). Pitch and length were not
  compared with a recording of an original box.
- "Previous chapter" more than 10 s after the last jump goes to the start of
  the current chapter, only then to the one before (`sd_task.c`; the unit is
  concluded). TeddyBox always goes to the one before.
- **The original plays at 16 kHz.** I2S is set up at 16 kHz and no call that
  changes the rate was found; the Opus decoder is created with 16000 Hz and
  asked for 320 samples per 20 ms packet. So nothing above 8 kHz is played.
  TeddyBox decodes and plays at 48 kHz.
- I2S: master, BCLK GPIO 11, WS 12, data 10, no MCLK, 2 DMA descriptors of
  320 frames.
- The buffer between player and I2S holds at most 18432 bytes, 288 ms at
  16 kHz stereo. A decode step of more than 30 ms is logged.

**Battery measurement** (read 2026-12-29):

- ADC1 channel 8 (GPIO9), attenuation 2.5 dB, default width (12 bit). The
  curve fitting calibration is created with the same attenuation and width.
- Calibrated pin voltage x 4032 / 1000, as the mean of 16 readings; a second
  function converts a single reading. This is the only ADC channel the app
  sets up, so the charger is not measured through the ADC.
- TeddyBox: same channel and practically the same factor (4.030), but 6 dB.
  Setting and calibration also match each other, for the battery (6 dB) and
  the charger (12 dB). The ESP32-S3 data sheet gives an error after
  calibration of 6 mV up to 1100 mV at the pin for 2.5 dB and 10 mV up to
  1600 mV for 6 dB, that is 24 and 40 mV at the battery. 1100 mV at the pin
  are 4.43 V at the battery; on the station it reaches 4.7 V, which only the
  6 dB range covers. The two ranges were not compared on a box.

**Not looked at:** sleep times, NFC polling, WiFi retries, the charging
logic, the charger sound of a box that is off, and the steps of a
self-update.

## SD card layout of the original

- `content/<dir>/<file>.tmp`: downloads go to a `.tmp` file that is renamed
  when complete, so a partial download never looks like a figure
- `trashcan/`: removed content
- `badblock`: list of bad SD blocks
- `update/sfx.bin`: system sounds update from the SD card
- `PM1.LOG`, `PM2.LOG`: logs of the original firmware

## Used in TeddyBox

- battery thresholds and language from NVS (read only)
- LIS3DH click configuration (slap) and the system sounds from the assets
- certificates from the assets
- `.tmp` downloads (since this analysis)
- `/v1/claim` implemented but off by default (`claim = 1`): teddyCloud
  forwards claims to the manufacturer cloud when its cloud access is on, which
  would report every placed figure; Home Assistant shows the figure anyway
- SD read-ahead in an own task (`main/readahead.c`, 8 blocks), after SD hangs right after a long download interrupted the sound (2026-11)
- CELT-only decoder (`decoder = celt`, default since 2026-11 after a listening test on the box; since v0.7.8-beta.2 in our own audio pipeline, ESP-ADF's decoder only in a build with `sdkconfig.adf-pipeline`). With CELT the box runs at 160 MHz by default (33.8 % of one core while downloading)

## DAC3100 clocks (2026-11-21)

The register values taken over from RvX_TLV320DAC3100 (PLL R=6, J=32, NDAC 4,
MDAC 6, DOSR 256 with BCLK as PLL input) gave the right sample rate but ran
the PLL at 295 MHz, DAC_CLK at 74 MHz and DAC_MOD_CLK at 12.3 MHz, far above
the TLV320DAC3100 data sheet limits (110 / 49.152 / 6.758 MHz). A recorded
test tone file showed strong spurs below high tones (12.5 kHz -> 10.3 kHz,
16 kHz -> 6.8 kHz, 6.3-10 kHz with a spur 2.4 kHz below) while the decoded
PCM was clean. Now R=2, J=32, NDAC 2, MDAC 8, DOSR 128 (98.3 / 49.152 / 6.144
MHz at 48 kHz).

The original firmware (v5.236.0, `CO3100.c`) writes exactly the former values
(registers 5/6/7/8/11/12/13/14 = 0x96, 0x20, 0, 0, 0x84, 0x86, 1, 0). They fit
there: the original plays at 16 kHz (see above), so its PLL runs at 98.3 MHz,
DAC_CLK at 24.6 and DAC_MOD_CLK at 4.1 MHz, all within the limits. Only at
TeddyBox's 48 kHz were they too high. (Until 31 Dec 2026 this section said the
original exceeds the limits itself; that assumed 48 kHz.)

