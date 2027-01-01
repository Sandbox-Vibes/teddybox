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
