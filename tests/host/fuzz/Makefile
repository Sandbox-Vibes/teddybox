# libFuzzer harnesses for the parsers that read data from outside (network,
# SD card). Needs clang. Each target runs FUZZ_SECONDS (default 60) from the
# seeds in corpus/<name> (kept small in git; new finds go to /tmp).
#   make -C tests/host/fuzz            build all
#   make -C tests/host/fuzz run        run all, FUZZ_SECONDS each
#   make -C tests/host/fuzz run-mdns   one of them
# A crash leaves crash-<hash> here: reproduce with ./fuzz_<name> crash-<hash>
MAIN := ../../../teddybox/main
# cJSON comes with ESP-IDF; without it these are left out
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
CJSON := $(IDF)/components/json/cJSON
CC := clang
FLAGS := -g -O1 -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=all -I$(MAIN) -I../stub
FUZZ_SECONDS ?= 60
NAMES := mdns http ha_command freshness ogg tonie_names settings celt taf_read charge nfc $(if $(wildcard $(CJSON)/cJSON.c),portal tc_json)

all: $(addprefix fuzz_,$(NAMES))

fuzz_mdns: fuzz_mdns.c $(MAIN)/mdns_min.c
	$(CC) $(FLAGS) $^ -o $@
fuzz_http: fuzz_http.c $(MAIN)/cloud_http.c
	$(CC) $(FLAGS) $^ -o $@
fuzz_ha_command: fuzz_ha_command.c $(MAIN)/mqtt_ha_payload.c $(MAIN)/discharge_model.c
	$(CC) $(FLAGS) $^ -o $@
fuzz_freshness: fuzz_freshness.c $(MAIN)/freshness.c
	$(CC) $(FLAGS) -Wno-unused-parameter -I$(MAIN)/proto -I$(MAIN)/proto/proto $^ ../stub/freshness_stubs.c $(MAIN)/proto/protobuf-c.c $(MAIN)/proto/proto/toniebox.pb.taf-header.pb-c.c $(MAIN)/proto/proto/toniebox.pb.freshness-check.fc-request.pb-c.c -o $@
fuzz_ogg: fuzz_ogg.c $(MAIN)/ogg_demux.c $(MAIN)/ogg_pos.c
	$(CC) $(FLAGS) $^ -o $@
fuzz_tonie_names: fuzz_tonie_names.c $(MAIN)/tonie_names.c $(MAIN)/safe_file.c
	$(CC) $(FLAGS) -DTONIE_NAMES_DIR=\"/tmp/tb_names_fuzz\" $^ -o $@
fuzz_settings: fuzz_settings.c $(MAIN)/settings.c $(MAIN)/safe_file.c ../../../teddybox/components/toniebox/dac3100/speaker_eq.c
	$(CC) $(FLAGS) -Wno-unused-parameter -I../../../teddybox/components/toniebox/dac3100 -DSETTINGS_INI_PATH='"/tmp/teddybox_fuzz.ini"' $^ -lm -o $@

# a story of charges, discharges and restarts
fuzz_charge: fuzz_charge.c $(addprefix $(MAIN)/,charge_led.c charge_model.c discharge_rec.c discharge_model.c battery_pct.c) $(wildcard stub_charge/*.h)
	$(CC) -Istub_charge -I../lock_sim/stub -I../stub_rtos -I$(MAIN)/proto -I$(MAIN)/proto/proto $(FLAGS) -Wno-format -I../../../teddybox/components/toniebox/dac3100 fuzz_charge.c $(addprefix $(MAIN)/,charge_model.c discharge_model.c battery_pct.c) -o $@

# the vendored libopus with the options of its CMakeLists.txt
O := ../../../teddybox/components/opus_celt
OPUS_SRCS := $(patsubst silk_stubs.c,$(O)/silk_stubs.c,$(patsubst $${OPUS}/%,$(O)/opus/%,$(shell sed -n '/SRCS/,/INCLUDE_DIRS/p' $(O)/CMakeLists.txt | grep -o '[^ ]*[.]c')))
fuzz_celt: fuzz_celt.c $(MAIN)/celt_stream.c $(MAIN)/ogg_demux.c $(OPUS_SRCS)
	$(CC) $(FLAGS) -w -DFIXED_POINT=1 -DOPUS_BUILD=1 -DVAR_ARRAYS=1 -DDISABLE_FLOAT_API=1 -DHAVE_LRINT=1 -DHAVE_LRINTF=1 -include $(O)/opus_rename.h -I../hw_sim/stub -I../stub_rtos $(addprefix -I$(O)/,. opus opus/include opus/celt opus/silk opus/src) $^ -lm -o $@

# the reader of the TAF file, from its header to the chapter functions
taf_read_copy.c: $(MAIN)/playback.c
	sed -n '/^static bool hdr_varint/,/^esp_err_t pb_seek_chapter/p' $< | sed '$$d' > $@
	sed -n '/^esp_err_t pb_seek_chapter/,/^}/p' $< >> $@
fuzz_taf_read: fuzz_taf_read.c taf_read_copy.c $(MAIN)/ogg_pos.c $(MAIN)/proto/protobuf-c.c $(MAIN)/proto/proto/toniebox.pb.taf-header.pb-c.c
	$(CC) $(FLAGS) -fno-sanitize=function,shift -Wno-format -I../stub_rtos -I$(MAIN)/proto -I$(MAIN)/proto/proto $(filter-out taf_read_copy.c,$^) -o $@

# the reader task and the driver of the reader chip
TRF := ../../../teddybox/components/trf7962a
fuzz_nfc: fuzz_nfc.c $(MAIN)/nfc.c $(TRF)/src/trf7962a.c $(TRF)/include/trf7962a.h $(wildcard stub_nfc/*.h stub_nfc/*/*.h)
	cp $(MAIN)/nfc.c nfc_copy.c
	$(CC) -Istub_nfc -I$(TRF)/include -I../nfc_sim/stub $(FLAGS) -w -include esp_timer.h fuzz_nfc.c $(TRF)/src/trf7962a.c -o $@

# the setup page's API with the SD card and the heap of box_sim
portal_copy.c: $(MAIN)/setup_portal.c
	sed '/^\/\* answers every DNS A query/,$$d' $< > $@
	echo 'void portal_restarted(void) { reset_requested = false; }' >> $@
	echo 'void portal_home(bool home) { in_home_net = home; }' >> $@
PORTAL_FLAGS := $(FLAGS) -DCJSON_NESTING_LIMIT=16 -fno-sanitize=function,shift -w -D_GNU_SOURCE -Istub_portal -I$(CJSON) -I$(MAIN)/proto -I$(MAIN)/proto/proto -I../../../teddybox/components/toniebox/dac3100 -I../stub_board
fuzz_portal: fuzz_portal.c portal_copy.c $(MAIN)/portal_guard.c $(MAIN)/tonies_portal.c $(MAIN)/tonie_names.c $(MAIN)/safe_file.c $(MAIN)/settings.c $(CJSON)/cJSON.c $(MAIN)/discharge_model.c ../../../teddybox/components/toniebox/dac3100/speaker_eq.c $(MAIN)/proto/protobuf-c.c $(MAIN)/proto/proto/toniebox.pb.taf-header.pb-c.c ../box_sim/sd.c ../box_sim/heap.c $(wildcard stub_portal/*.h)
	@mkdir -p build_portal
	for f in $(filter %.c,$^); do case $$f in fuzz_portal.c|../box_sim/*|*/cJSON.c) i=;; *) i="-include ../box_sim/sim_io.h";; esac; \
	  $(CC) $(PORTAL_FLAGS) $$i -c $$f -o build_portal/$$(basename $$f .c).o || exit 1; done
	$(CC) $(FLAGS) $(patsubst %.c,build_portal/%.o,$(notdir $(filter %.c,$^))) -lm -o $@

# what teddyCloud's web interface answers: commands and names
fuzz_tc_json: fuzz_tc_json.c $(MAIN)/tc_remote.c $(MAIN)/tonie_names_tc.c $(MAIN)/tonie_names.c $(MAIN)/safe_file.c $(CJSON)/cJSON.c
	$(CC) $(FLAGS) -w -D_GNU_SOURCE -DCJSON_NESTING_LIMIT=16 -DTONIE_NAMES_DIR=\"/tmp/tb_names_fuzz\" -Istub_portal -I$(CJSON) -I$(MAIN)/proto -I$(MAIN)/proto/proto fuzz_tc_json.c $(MAIN)/tonie_names.c $(MAIN)/safe_file.c $(MAIN)/mqtt_ha_payload.c $(MAIN)/discharge_model.c $(CJSON)/cJSON.c -lm -o $@

run: all
	@for n in $(NAMES); do $(MAKE) --no-print-directory run-$$n || exit 1; done

run-%: fuzz_%
	@mkdir -p /tmp/fuzz-corpus/$*
	@./fuzz_$* -max_total_time=$(FUZZ_SECONDS) -print_final_stats=1 -max_len=4096 /tmp/fuzz-corpus/$* corpus/$* 2>&1 | grep -E "^(#[0-9]+ +DONE|stat::number_of_executed_units|==[0-9]+==ERROR|SUMMARY|.*runtime error|Done)" || true
	@! ls crash-* leak-* timeout-* oom-* 2>/dev/null | grep -q .

clean:
	rm -f $(addprefix fuzz_,$(NAMES)) taf_read_copy.c portal_copy.c nfc_copy.c
	rm -rf build_portal
