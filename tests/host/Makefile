# Host side unit tests, no ESP-IDF needed:  make -C tests/host
MAIN := ../../teddybox/main
DAC := ../../teddybox/components/toniebox/dac3100
CFLAGS := -Wall -Wextra -O1 -I$(MAIN)
# extra flags for every compile, e.g. the sanitizers (make test-asan)
XFLAGS ?=
export XFLAGS
SANFLAGS := -fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer -g

test: test_mqtt_ha_payload test_freshness test_settings test_speaker_eq test_ogg_pos test_backup_zip test_maint_time test_ogg_demux test_rtnl test_sleep_timer test_ear_gestures test_tonie_names test_mdns_min test_charge_model test_discharge_model test_battery_pct test_tls_slot test_tls_write test_taf_verify test_cloud_resume test_cloud_reset test_names_slot test_readahead test_audio_pipe test_pb_pipe test_charger_sound test_tones test_sfx_wifi_store
	./test_charger_sound
	./test_tones
	./test_sfx_wifi_store
	./test_audio_pipe
	./test_pb_pipe
	./test_tls_slot
	./test_names_slot
	./test_readahead
	./test_tls_write
	./test_taf_verify
	./test_cloud_resume
	./test_cloud_reset
	./test_battery_pct
	./test_charge_model
	./test_discharge_model
	python3 -c "import re; s=open('$(MAIN)/discharge_model.c').read(); m=re.findall(r'^static const uint16_t default_mv\[DIS_POINTS\] = \{([0-9, ]+)\};$$', s, re.M); v=[int(x) for x in m[0].split(',')]; assert len(m)==1 and len(v)==11 and v[0]==0 and all(a<b for a,b in zip(v,v[1:])), m; print('base curve line: one line as the export writes it, rising:', v)"
	python3 check_mdns.py
	python3 check_ledman.py
	python3 test_install.py
	python3 ../tools/test_tools.py
	node test_md5.mjs
	python3 check_page_js.py
	node test_setup_version.mjs
	./test_tonie_names
	./test_ear_gestures
	./test_sleep_timer
	./test_rtnl
	./test_backup_zip /tmp/teddybox_test_backup.zip
	./test_maint_time
	./test_ogg_demux
	python3 -c "import zipfile; z=zipfile.ZipFile('/tmp/teddybox_test_backup.zip'); assert z.testzip() is None; assert all(z.read(n)==open('/tmp/teddybox_test_backup.zip.'+n,'rb').read() for n in ('ca.der','client.der','private.der')); print('backup zip opens, files identical')"
	./test_ogg_pos
	./test_speaker_eq
	$(MAKE) -C nfc_sim
	$(MAKE) -C accel_sim
	$(MAKE) -C battery_sim
	$(MAKE) -C dac_sim
	$(MAKE) -C lock_sim
	$(MAKE) -C charge_sim
	$(MAKE) -C box_sim ROUNDS=8
	$(MAKE) -C power_sim CUTS=10
	$(MAKE) -C ota_sim
	$(MAKE) -C setup_sim ROUNDS=10
	$(MAKE) -C reset_sim ROUNDS=30
	$(MAKE) -C guard_sim
	./test_settings
	./test_freshness
	./test_mqtt_ha_payload
	./test_mqtt_ha_payload discovery | python3 -c "import sys,json; [json.loads(l.split('\t')[1]) for l in sys.stdin]; print('discovery JSON ok')"
	./test_mqtt_ha_payload state | python3 check_state.py
	./test_mqtt_ha_payload discovery | python3 check_templates.py
	./test_mqtt_ha_payload lang

test_mdns_min: test_mdns_min.c $(MAIN)/mdns_min.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

# only the functions that store, without the WiFi driver
store_copy.c: $(MAIN)/sfx.c $(MAIN)/wifi.c
	sed -n '/^static esp_err_t sfx_copy/,/^}/p' $(MAIN)/sfx.c > $@
	sed -n '/^static void slot_key/,/^}/p;/^static int read_nvs/,/^}/p;/^esp_err_t wifi_store_credentials/,/^}/p' $(MAIN)/wifi.c >> $@
test_sfx_wifi_store: test_sfx_wifi_store.c store_copy.c
	$(CC) $(XFLAGS) $(CFLAGS) $< -o $@

test_tonie_names: test_tonie_names.c $(MAIN)/tonie_names.c $(MAIN)/safe_file.c
	$(CC) $(XFLAGS) $(CFLAGS) -DTONIE_NAMES_DIR=\"/tmp/tb_names_test\" $^ -o $@

test_ear_gestures: test_ear_gestures.c $(MAIN)/ear_gestures.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

test_discharge_model: test_discharge_model.c $(MAIN)/discharge_model.c $(MAIN)/discharge_model.h
	$(CC) $(XFLAGS) $(CFLAGS) test_discharge_model.c $(MAIN)/discharge_model.c -o $@

test_tones: test_tones.c $(MAIN)/tones.c $(MAIN)/tones.h
	$(CC) $(XFLAGS) $(CFLAGS) test_tones.c $(MAIN)/tones.c -o $@

test_charger_sound: test_charger_sound.c $(MAIN)/charger_sound.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

test_battery_pct: test_battery_pct.c $(MAIN)/battery_pct.c $(MAIN)/battery_pct.h
	$(CC) $(XFLAGS) $(CFLAGS) test_battery_pct.c $(MAIN)/battery_pct.c -o $@

test_charge_model: test_charge_model.c $(MAIN)/charge_model.c $(MAIN)/charge_model.h
	$(CC) $(XFLAGS) $(CFLAGS) test_charge_model.c $(MAIN)/charge_model.c -o $@

test_sleep_timer: test_sleep_timer.c $(MAIN)/sleep_timer.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

# one TLS connection at a time, FreeRTOS semaphores on pthreads
test_names_slot: test_names_slot.c $(MAIN)/tonie_names_tc.c $(MAIN)/tls_slot.c
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Istub_names -Istub_rtos -Istub -I$(MAIN) -I$(MAIN)/proto -I$(MAIN)/proto/proto $^ -lpthread -o $@

# the task around it on pthreads: random starts, stops and errors
PB_PIPE := $(MAIN)/pb_pipe_own.c $(MAIN)/audio_pipe.c
PB_PIPE_FLAGS := -Wall -Wextra -Wno-unused-parameter -O1 -g -Istub_board -Istub_pipe -Istub_rtos -Ihw_sim/stub -I../../teddybox/components/toniebox/toniebox_esp32_v1.6.C -I$(MAIN)
test_pb_pipe: test_pb_pipe.c $(PB_PIPE) $(MAIN)/audio_pipe.h $(MAIN)/pb_pipe.h
	$(CC) $(XFLAGS) $(PB_PIPE_FLAGS) test_pb_pipe.c $(PB_PIPE) -lpthread -o $@
# the same with ThreadSanitizer
test-tsan: test_pb_pipe.c $(PB_PIPE)
	$(CC) -fsanitize=thread $(PB_PIPE_FLAGS) $^ -lpthread -o test_pb_pipe_tsan
	TSAN_OPTIONS=halt_on_error=1 ./test_pb_pipe_tsan 4000 2

test_audio_pipe: test_audio_pipe.c $(MAIN)/audio_pipe.c $(MAIN)/audio_pipe.h
	$(CC) $(XFLAGS) $(CFLAGS) -Wno-unused-parameter test_audio_pipe.c $(MAIN)/audio_pipe.c -o $@

test_readahead: test_readahead.c $(MAIN)/readahead.c
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Istub_names -Istub_rtos -Istub -I$(MAIN) -Wl,--wrap=free $^ -lpthread -o $@

test_tls_slot: test_tls_slot.c $(MAIN)/tls_slot.c $(MAIN)/tls_slot.h
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Istub_rtos -I$(MAIN) test_tls_slot.c $(MAIN)/tls_slot.c -lpthread -o $@

# the file check with FreeRTOS tasks as pthreads, ten times faster
test_taf_verify: test_taf_verify.c $(MAIN)/taf_verify.c $(MAIN)/taf_verify.h
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -D_GNU_SOURCE -DSTUB_TICK_US=100 -Istub_rtos -I$(MAIN) test_taf_verify.c $(MAIN)/taf_verify.c -lpthread -o $@

# the automatic resume of a download, with the box's clock simulated
test_cloud_reset: test_cloud_reset.c $(MAIN)/cloud_reset.c $(MAIN)/cloud_http.c $(MAIN)/cloud_internal.h
	$(CC) $(XFLAGS) -Wall -Wextra -Wno-unused-parameter -O1 -D_GNU_SOURCE -DSTUB_TICK_US=0 -Istub_rtos -I$(MAIN) test_cloud_reset.c $(MAIN)/cloud_reset.c $(MAIN)/cloud_http.c -lpthread -o $@

test_cloud_resume: test_cloud_resume.c $(MAIN)/cloud_resume.c $(MAIN)/cloud_internal.h
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -D_GNU_SOURCE -DSTUB_TICK_US=0 -Istub_rtos -I$(MAIN) test_cloud_resume.c $(MAIN)/cloud_resume.c -lpthread -o $@

# a stalled connection is given up instead of keeping the TLS slot
test_tls_write: test_tls_write.c $(MAIN)/tls_write.c $(MAIN)/tls_write.h
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Istub_rtos -I$(MAIN) test_tls_write.c $(MAIN)/tls_write.c -o $@

test_rtnl: test_rtnl.c $(MAIN)/rtnl_encode.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

test_mqtt_ha_payload: test_mqtt_ha_payload.c $(MAIN)/mqtt_ha_payload.c $(MAIN)/discharge_model.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

# freshness.c with ESP-IDF headers replaced by small stubs
test_freshness: test_freshness.c $(MAIN)/freshness.c
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Wno-unused-parameter -Istub -I$(MAIN) -I$(MAIN)/proto -I$(MAIN)/proto/proto $^ stub/freshness_stubs.c $(MAIN)/proto/protobuf-c.c $(MAIN)/proto/proto/toniebox.pb.taf-header.pb-c.c $(MAIN)/proto/proto/toniebox.pb.freshness-check.fc-request.pb-c.c -o $@

test_settings: test_settings.c $(MAIN)/settings.c $(MAIN)/safe_file.c $(DAC)/speaker_eq.c
	$(CC) $(XFLAGS) -Wall -Wextra -O1 -Wno-unused-parameter -Istub -I$(MAIN) -I$(DAC) -DSETTINGS_INI_PATH='"/tmp/teddybox_test.ini"' $^ -lm -o $@

# certificate backup ZIP, checked with python's zipfile
test_ogg_demux: test_ogg_demux.c $(MAIN)/ogg_demux.c
	$(CC) $(XFLAGS) $(CFLAGS) -o $@ $^

maint_time_only.c: $(MAIN)/maint.c gen_maint_time.sh
	./gen_maint_time.sh $< $@

test_maint_time: test_maint_time.c maint_time_only.c
	$(CC) $(XFLAGS) $(CFLAGS) -include stdbool.h -o $@ $^

test_backup_zip: test_backup_zip.c $(MAIN)/backup_zip.c
	$(CC) $(XFLAGS) $(CFLAGS) -Istub $^ -lz -o $@

# answer of /v1/time through the real HTTP parser
test_cloud_time: test_cloud_time.c $(MAIN)/cloud_time.c $(MAIN)/cloud_http.c
	$(CC) $(XFLAGS) $(CFLAGS) -Istub $^ -o $@
test: run_test_cloud_time
run_test_cloud_time: test_cloud_time
	./test_cloud_time

test_ogg_pos: test_ogg_pos.c $(MAIN)/ogg_pos.c
	$(CC) $(XFLAGS) $(CFLAGS) $^ -o $@

# EQ response computed from the quantized DAC coefficients
test_speaker_eq: test_speaker_eq.c $(DAC)/speaker_eq.c
	$(CC) $(XFLAGS) $(CFLAGS) -I$(DAC) $^ -lm -o $@

# all host tests again with AddressSanitizer and UndefinedBehaviorSanitizer:
# any out of bounds access, use after free, leak, overflow or misaligned access
# stops the test with a report
# weeks of the box in minutes, see box_sim/days.c
test-days:
	$(MAKE) -C box_sim days
	cd box_sim && ./days $(or $(SEED),1) $(or $(DAYS),7)

# no memory at any single place, see box_sim/ops.c, in 4 parts next to each other
test-oom:
	$(MAKE) -C box_sim ops
	cd box_sim && for i in 1 2 3 4; do ./ops -oom $$i/4 & p="$$p $$!"; done; for i in $$p; do wait $$i || e=1; done; exit $$e

test-asan:
	$(MAKE) clean
	ASAN_OPTIONS=detect_leaks=1 UBSAN_OPTIONS=print_stacktrace=1 $(MAKE) test XFLAGS="$(SANFLAGS)"
	$(MAKE) clean

clean:
	$(MAKE) -C nfc_sim clean
	$(MAKE) -C accel_sim clean
	$(MAKE) -C battery_sim clean
	$(MAKE) -C dac_sim clean
	$(MAKE) -C lock_sim clean
	$(MAKE) -C charge_sim clean
	$(MAKE) -C box_sim clean
	$(MAKE) -C power_sim clean
	$(MAKE) -C ota_sim clean
	$(MAKE) -C setup_sim clean
	$(MAKE) -C guard_sim clean
	$(MAKE) -C reset_sim clean
	rm -f store_copy.c test_sfx_wifi_store test_cloud_time test_charger_sound test_tones test_mdns_min test_battery_pct test_discharge_model test_charge_model test_tonie_names test_ear_gestures test_sleep_timer test_rtnl test_mqtt_ha_payload test_freshness test_settings test_speaker_eq test_ogg_pos test_backup_zip test_maint_time test_ogg_demux test_tls_slot test_tls_write test_taf_verify test_cloud_resume test_cloud_reset test_names_slot test_readahead test_audio_pipe test_pb_pipe test_pb_pipe_tsan
