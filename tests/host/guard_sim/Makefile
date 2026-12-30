# who may do what on the setup page: test_guard.c (portal_guard.c, the release
# by the small ear in backup.c) and test_save.c (the stored MQTT password);
# test_wifi.c: when WPS runs (wifi.c)
MAIN := ../../../teddybox/main
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
CJSON := $(IDF)/components/json/cJSON
FLAGS := $(XFLAGS) -g -O1 -w -D_GNU_SOURCE -DCJSON_NESTING_LIMIT=16 -I. -I$(MAIN) -I../stub -I../fuzz/stub_portal -I../fuzz -I../stub_board -I$(CJSON) -I$(MAIN)/proto -I$(MAIN)/proto/proto -I../../../teddybox/components/toniebox/dac3100
SRC := portal_copy.c $(addprefix $(MAIN)/,portal_guard.c tonies_portal.c tonie_names.c safe_file.c settings.c discharge_model.c proto/protobuf-c.c proto/proto/toniebox.pb.taf-header.pb-c.c) ../../../teddybox/components/toniebox/dac3100/speaker_eq.c

ifeq ($(wildcard $(CJSON)/cJSON.c),)
test: test_guard test_wifi
	./test_guard
	./test_wifi
	@echo "guard_sim/test_save: skipped, needs ESP-IDF (IDF_PATH or ./setup_libs.sh)"
else
test: test_guard test_wifi test_save
	./test_guard
	./test_wifi
	./test_save
endif

# from the release to its answers
backup_copy.c: $(MAIN)/backup.c
	sed -n '/^#define UNLOCK_/p; /^static int64_t wait_until/,/^static esp_err_t refuse/{/^static esp_err_t refuse/!p}' $< > $@
test_guard: test_guard.c backup_copy.c $(MAIN)/portal_guard.c
	$(CC) $(FLAGS) $< -o $@
# the event handlers only
wifi_copy.c: $(MAIN)/wifi.c
	sed -n '/^static esp_wps_config_t/,/^static void slot_key/{/^static void slot_key/!p}' $< > $@
test_wifi: test_wifi.c wifi_copy.c
	$(CC) $(XFLAGS) -g -O1 -w -I. $< -o $@
portal_copy.c: $(MAIN)/setup_portal.c
	$(MAKE) -C ../fuzz portal_copy.c
	cp ../fuzz/portal_copy.c $@
test_save: test_save.c $(SRC) ../fuzz/fuzz_portal.c ../box_sim/sd.c ../box_sim/heap.c
	@mkdir -p build_guard
	for f in $(SRC); do $(CC) $(FLAGS) -include ../box_sim/sim_io.h -c $$f -o build_guard/$$(basename $$f .c).o || exit 1; done
	$(CC) $(FLAGS) test_save.c ../box_sim/sd.c ../box_sim/heap.c $(CJSON)/cJSON.c build_guard/*.o -lm -o $@
clean:
	rm -rf test_guard test_wifi wifi_copy.c test_save backup_copy.c portal_copy.c build_guard
.PHONY: test clean
