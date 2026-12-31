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
5 s is the WiFi setup / offline mode. The 3 s event fits the search for new
content and settings that the manufacturer describes, see "What the
manufacturer documents".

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
- Ear press sounds come from the DAC's beep generator, 20 ms each: 500 Hz
  down, 800 Hz up, twice 300 Hz at the lowest step, twice 1000 Hz at the
  highest.
- **Tones for chapter and winding** (`sfx.c`, called in `sd_task.c`), also
  from the beep generator, over the running story:

  | Action | Tones |
  |---|---|
  | next chapter | 587 Hz, then 784 Hz, 85 ms each, the second 155 ms after the first (rising) |
  | previous chapter | 587 Hz, then 440 Hz, same timing (falling) |
  | wind forward, each step | 784, 831, 880, 932 Hz, 100 ms each (rising) |
  | wind back, each step | 932, 880, 831, 784 Hz, 100 ms each (falling) |

  A step is 40 KB of the file. No tone when the figure is not in a state to
  jump. The time between two steps was not read, nor were the tones compared
  by ear. TeddyBox plays none of them so far.
- **Charger sound** (same in v5.235.0): not a file but two tones from the
  beep generator, rising: 587 Hz (D5) for 95 ms, then 880 Hz (A5) for
  1470 ms, started 100 ms after the first. The first tone is constant, the
  second fades out: the beep level is lowered in single steps down to the
  minimum over its length. Played when the charger is connected, after the
  input was stable for 1000 ms; no sound when it is removed. In one state of
  the main task (not identified) it is put off until later. Not compared by
  ear or with a recording yet (#112).
- I2S: master, BCLK GPIO 11, WS 12, data 10, no MCLK, 2 DMA descriptors of
  320 frames, set up at 16 kHz first.
- The buffer between player and I2S holds at most 18432 bytes, about 96 ms at
  48 kHz stereo. A decode step of more than 30 ms is logged.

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

## What the manufacturer documents (2026-12-31)

From the public help center, the product pages and the printed guide
(sources at the end), about the first Toniebox. The manufacturer's words,
not measured by us unless it says so. The help center does not tell the
CC3200 and ESP32 boxes apart.

**Speaker**

| | |
|---|---|
| Type | full-range |
| Power, nominal / music | 3 W / 5 W |
| Impedance | 4 ohm |
| Range (-10 dB) | 180 Hz to 15 kHz |
| Sensitivity | 80 +/- 3 dB (1 W / 1 m) |
| Resonance | 220 Hz +/- 20 % (176 to 264 Hz) |

What follows from it (calculated, not tried):

- The high-pass of the speaker EQ is at 150 Hz, below the stated range. A
  higher one, about 180 Hz, could be compared by ear (#92).
- A bass boost makes little sense below about 180 Hz, the speaker is already
  10 dB down there.
- The amplifier runs from the battery. At 3.6 V a full sine into 4 ohm is at
  most 1.6 W without losses (3.6 V squared / 8 ohm), so clean playback stays
  below the 3 W. The limit is the supply, and the cone travel in the bass.
- A replacement speaker should have 4 ohm. With 8 ohm it gets half the power.

**Power supply and battery**

| | Input | Output to the box |
|---|---|---|
| mains station (EU) | 100 to 240 V, 0.5 A | 9 V, 1.5 A |
| USB station | 5 V, 1.5 A at least, 2.3 A at most | 8.3 V, 1.2 A |

- So the USB station does not pass 5 V on to the box, it raises it to 8.3 V.
- NiMH battery, up to 7 h of playing, about 3 h to charge from empty, up to
  5 h for the very first charge. Our measurements: 11 to 11.7 h, and 85 to
  90 min for the fast phase.
- The box should be used at +5 to +35 degrees C.

**Codewords** of the first Toniebox. The second one has its own set (frog,
rabbit, dog and others), do not mix them up.

| Codeword | System sound | Meaning |
|---|---|---|
| koala | `0A` | offline mode is on |
| turtle | `11` | no known WiFi found, for a figure that has to be downloaded |
| groundhog | `12` | rare: new figure, try again after 15 minutes; or a WiFi/router problem during the setup |
| hedgehog | `14` | connection problem between the box and the WiFi or router |
| ant | `15` | connected to the WiFi, but no stable way to the internet |
| meerkat | `16` | the manufacturer's cloud is down for maintenance |
| owl | `17` | connection problem, not specific |
| elephant | `18` | the WiFi password was probably changed |
| squirrel | not identified | creative figure, but the box is in no household |

Hedgehog is not described as a memory or SD card error, and no codeword is
(#96, #217).

**Operation**

- **One ear held 3 s, no figure on the box:** looks for new content and
  settings. Tone, LED blinks blue, second tone and green when done.
- **Offline mode:** without a figure hold both ears about 5 s until the tone
  and the blue blinking, let go, then hold one ear about 3 s: white LED and
  a message. Off again with both ears (green LED and a message), or by a
  restart.
- **Slap in the last chapter** goes on with the first one, slap back in the
  first chapter goes to the last. TeddyBox stops at both ends. Skipping and
  winding only work once the figure is downloaded completely.
- **WiFi:** 2.4 GHz only, WPA or WPA2, no WEP, no WPA2 Enterprise, no login
  pages. Up to six networks, the strongest known one is used. A seventh
  replaces the oldest unused one. (The NVS has seven slots, see above.)
- Switches off after 10 minutes without use. Memory: 8 GB.
- Connects to the cloud at the first setup, at every start, for an unknown
  figure and for the search with the ear. The privacy policy names usage
  data such as playing time, skipping, volume, headphones, charger and
  battery state.

Sources: [speaker](https://support.tonies.com/hc/de/articles/29036544804882),
[mains station](https://tonies.com/de-de/ausruestung/toniebox-ladestation/),
[USB station](https://tonies.com/de-de/ausruestung/usb-ladestation/),
[chapters](https://support.tonies.com/hc/de/articles/29036580563602),
[offline mode](https://support.tonies.com/hc/de/articles/29036416576402),
[networks](https://support.tonies.com/hc/de/articles/29036566777874),
[hedgehog](https://support.tonies.com/hc/de/articles/29036485292690)
(the other codewords are in the same help center),
[privacy policy](https://tonies.com/de-de/privacy-policy/), section 7,
[guide of 2018](https://cdn.shopify.com/s/files/1/0690/1977/files/Tonies_Manual.pdf).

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
(registers 5/6/7/8/11/12/13/14 = 0x96, 0x20, 0, 0, 0x84, 0x86, 1, 0), so at
48 kHz it runs the chip outside the data sheet limits itself. The spurs were
only recorded with TeddyBox, not with the original. No reason to go back.

