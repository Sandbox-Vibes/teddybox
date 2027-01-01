# Test plan

**Rule: a change is done when it has passed its test on real hardware, not
when the code builds or the PR is merged.** Every release candidate goes
through the same tests below; the results are written down as a test report
(issue template "Test report").

## Test levels

| Level | When | What | Who |
|---|---|---|---|
| **L0 automated** | every PR, before it is reviewed | host tests (`make -C tests/host test`, and `make -C tests/host test-asan` with AddressSanitizer/UBSan), QEMU tests (`tests/qemu`), web tests (`tests/web`), release **and** debug build compile; a PR that changes a parser (`mdns_min.c`, `cloud_http.c`, `mqtt_ha_payload.c` commands, `freshness.c`, `ogg_demux.c`/`ogg_pos.c`, `tonie_names.c`, `settings.c`) or the figure reader (`nfc.c`, `trf7962a.c`: `run-nfc`): its fuzzer for a few minutes (`make -C tests/host/fuzz run-<name>`, needs clang) | author |
| **L1 PR on hardware** | every feature PR before merge; bug fixes are tested in the beta instead (RELEASE.md, rule 3), risky ones alone like a feature | the PR **alone** on top of the current base (stable or the beta being prepared), its "How to test" section plus the smoke test S1–S6; changes to power, sleep, NFC, playback or network: at least 2 days of daily use | maintainer, ideally one more tester |
| **L2 release candidate** | after the feature freeze, on the beta | the full plan T01–T15, including the 72 h run with the **release build**; tests passed on an earlier beta of the cycle count if their area was not touched since; a test the hardware does not allow may be taken over from the last stable release if its code is unchanged (RELEASE.md) | maintainer + beta testers |

Notes:

- **One feature at a time.** A feature PR is tested on its own, so a failure
  points at one change. Bug fixes are collected in the beta; its report
  names them, so a failure there still points at a short list. A PR that builds on another one is tested only after that one
  has passed L1 (its test build then contains both, the report names both).
- **Release build for the verdict, debug build for diagnosis.** The debug
  build (`sdkconfig.debug`: SD card log, battery test mode) costs RAM and
  changes timing. Stability (T15) is judged on the release build; the debug
  build is used to find the cause of a failure.
- A failed test is an issue (`bug`, and `release-blocker` if it blocks the
  release), with the report linked.

## Smoke test (S1–S6, every L1 test)

| ID | Steps | Pass |
|---|---|---|
| S1 | Install the build (setup page, System, Firmware) | box restarts into the new version, setup page shows it, no crash log entry |
| S2 | Place 3 different figures one after the other | each plays within 3 s |
| S3 | Ears: volume up/down, skip chapter | works, no stutter |
| S4 | Leave it idle until it powers off, wake it with an ear | powers off after `idle_timeout`, starts again, the figure continues |
| S5 | Home Assistant | entities update, one command (volume) works |
| S6 | Setup page, System | crash log empty, free heap in the usual range |

## Full plan (L2)

| ID | Area | Steps | Pass |
|---|---|---|---|
| T01 | Install | Fresh install with the web flasher on a box with the original firmware (backup first) | first start confirms the firmware, original firmware still bootable |
| T02 | Original firmware | Switch to the original firmware (setup page / Home Assistant) and back (boot slot chooser in the flasher) | both start, figures and settings unchanged |
| T02a | Factory reset (from the version that has it) | Flash backup on a PC first. Setup page, System: (1) reset without the SD card; (2) set the box up again, take its power away (battery unplugged) while the LED changes between blue and orange, then switch on; (3) on a card that may be emptied: reset with the SD card and with "Tell teddyCloud first", once with teddyCloud switched off (answer no), then with it running; then start the original firmware | (1) hotspot opens, WiFi and settings gone, figures play after the setup; (2) the reset is done again to its end; (3) without teddyCloud the page asks before anything is deleted, with it the page says that teddyCloud has been told; only the system sounds are left; the original firmware starts, in its factory language, and asks for its setup |
| T03 | Update | Update from the previous stable to the candidate over the setup page | new version runs and is confirmed; settings kept |
| T04 | Interrupted update | Switch the WiFi off (or the router) during the download of an update | the box keeps running the old version, no broken slot |
| T05 | NFC | All available figures (ideally 20 different, incl. custom tags), together at least 60 placements, each figure at least 3 times; then one figure 50 times; once a second tag next to the figure. With fewer than 20 figures the report says how many | no missed or wrong read |
| T06a | Tones | Each ear, also at the loudest and quietest step; slap and tilt for next and previous chapter; wind both ways for 5 s (a step every second until the box is upright again); a new figure until its download is complete; upside down with both ears 10 s; the same on headphones. If possible next to a box with the original firmware | one short tone, two at the end of the range; rising for next, falling for previous; four quiet ones per step; the story goes on without a gap |
| T06 | Playback | Long figure: skip forward/back, pause by removing, put back; headphones in/out | position kept, volume limits correct, no stutter |
| T07 | Download | New figure from teddyCloud; interrupt the download (remove figure / WiFi off), resume; while it downloads skip to a late chapter and wait longer than `idle_timeout`; restart by ears during a download | complete file, plays, checksum ok; the box stays on while it waits; log after the restart: `SD card unmounted` |
| T08 | Sleep | 20 sleep/wake cycles (idle power off, ears to wake), at least 5 with a figure on it | every wake works, no restart loops |
| T09 | Charging | Switched off on the station for a full charge; Home Assistant "Charging". Put on the station while it is on, idle and with a story | charges, LED as documented, state correct; charger sound once each time, the story goes on |
| T09a | Full (-dV) | Charge from empty, switched off, each once: mains station, USB station on a strong adapter (1.5 A or more), USB station on a weak port; smart plug with power reading; debug build. Then switch on and fetch the log | `Full after N min` at most 20 min after the plug's power falls, never before; without that line `full by the time only`. The voltages of the charge are in the log (`Charge voltages`) |
| T10 | Battery | Run until low battery and shutdown (or use a run from the battery test) | warning once, clean shutdown at critical; switched on without charging: 3 red blinks, off again; starts after 5 min on the station |
| T11 | WiFi | Restart the router while the box is on; take the box out of range for 5 min; press WPS on another router meanwhile | reconnects by itself, never to the other router; offline LED; SD figures keep playing |
| T12 | Home Assistant | Restart Home Assistant / the MQTT broker | entities come back, commands work |
| T13 | Setup page | Change and save settings in every tab; restart the box | values kept, `teddybox.ini` valid |
| T13a | Setup page, small ear | Upload a firmware and cancel, then without pressing, then with the small ear; start setup from Home Assistant and save a setting; meanwhile ask for the release with a second phone; change the MQTT server without the password | nothing is installed or saved without the ear; the second phone is told that another device waits; the password is asked for again |
| T14 | Crash log | After all tests | `tb_crash.txt` empty (or every entry explained in an issue) |
| T15 | **72 h run, release build** | Box in normal use for 72 h: a few hours of playback per day, idle, sleep, charging. Record in Home Assistant: reset reason and boot time (restarts), minimum free heap, availability (WiFi drops) | no unexplained restart, minimum free heap does not keep falling, every WiFi drop recovered, no NFC failure noticed |

What T15 can not count yet (no counters in the firmware): WiFi drops and NFC
read errors. Take them from the Home Assistant availability history and
from what was noticed; for details use the debug build's SD log afterwards.

## Test report

Use the issue template **"Test report"**. It asks for:
firmware version and build (release/debug), hardware revision (setup page,
System, Hardware), test level and PR(s), tests done, run time and restarts
with reasons, minimum free heap, WiFi drops, NFC errors, problems found,
known limitations, verdict.
