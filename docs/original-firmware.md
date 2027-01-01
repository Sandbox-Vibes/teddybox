# Working next to the original firmware

What TeddyBox needs to know about the original firmware to run next to it on
the same box (ESP32-S3, 8 MB flash) and to use the same settings, files and
teddyCloud protocol. Seen on boxes with `toniebox-esp32-eu` v5.235.0 to
v5.237.0. No keys, passwords, network names or device identifiers are
reproduced here.

## Flash layout

| Partition | Offset | Size | Use |
|---|---|---|---|
| phy_init | 0xa000 | 4K | RF calibration |
| nvs | 0xb000 | 16K | settings, WiFi (see below) |
| assets | 0xf000 | 1408K | FAT: certificates of the box and system sounds |
| otadata | 0x16f000 | 8K | boot selection |
| ota_0 | 0x180000 | 2176K | app slot |
| ota_1 | 0x3a0000 | 2176K | app slot |
| ota_2 | 0x5c0000 | 2176K | app slot |
| coredump | 0x7e0000 | 128K | crash dump |

One slot holds the production app (`toniebox-esp32-pd`), one the normal app
(`toniebox-esp32-eu`), one is free. Which is which differs between boxes, see
`TB_OTA` below. The bootloader is the manufacturer's own, settings of our
bootloader build have no effect.

## NVS (namespaces and keys)

- `TB_SETTINGS`: `BAT_CRITICAL` 3600, `BAT_LOW_LEVEL_D` 3670,
  `BAT_LOW_LEVEL_U` 3700 (mV), `LANG_ID`, `FAC_LANG_ID`
- `TB_OTA`: slot roles `EU`, `PD` and `FREE`
- `TB_WIFI`: `INDEX`, `SSID0`, `PW0` and so on (stored networks)

## teddyCloud protocol

- `/v1/time`, `/v1/freshness-check`, `/v2/content/`, `/v1/claim/<ruid>`, and
  RTNL for the live events
- The names in the original app that the teddyCloud patch replaces are
  `prod.de.tbs.toys` and `rtnl.bxcl.de`.
- `/v1/claim/<ruid>` is sent when a figure is placed; teddyCloud marks the
  figure "claimed" and keeps its cloud auth.

## Updates of the original firmware

An update goes into the slot that is free in `TB_OTA`, and `EU` and `FREE`
swap their roles. On a box with TeddyBox in the free slot, it overwrites
TeddyBox. The original firmware marks itself as valid afterwards, so booting
it "on probation" to get back to TeddyBox automatically is not reliable.

## Factory reset of the original firmware

Upside down on the charger, both ears 10 s. It erases the stored WiFi and the
figures' files on the SD card, sets `LANG_ID` back to `FAC_LANG_ID` and
`TB_WIFI/INDEX` to 0. Certificates, battery thresholds and the firmware slots
stay. NVS only marks the WiFi entries as erased: the old bytes stay readable
in a flash dump.

The next start is the slot in `TB_OTA/PD`. If TeddyBox is in that slot, it
starts instead, without stored WiFi and without the figures' files.

## Hardware and audio files

- There are boxes with an LIS3DH and boxes with an MMA8451 accelerometer.
  TeddyBox supports the LIS3DH only.
- The figures' audio files use only the CELT part of Opus.
- The battery is measured on ADC1 channel 8 (GPIO9). TeddyBox uses 6 dB
  attenuation: the range reaches the 4.7 V seen on the station.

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
  replaces the oldest unused one.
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

## SD card

- `content/<dir>/<file>.tmp`: a download goes to a `.tmp` file that is renamed
  when complete, so a partial download never looks like a figure
- `content/00000000` to `00000003`: the system sounds, one folder per language

## Used in TeddyBox

- battery thresholds and language from NVS (read only)
- LIS3DH click configuration (slap) and the system sounds from the assets
- certificates from the assets
- `.tmp` downloads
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
