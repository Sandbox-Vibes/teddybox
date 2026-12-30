# firmware updates and power failures, see sim.c
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
C := $(IDF)/components
BOOT := $(C)/bootloader_support
MAIN := ../../../teddybox/main
FLAGS := $(XFLAGS) -g -O1 -Wall -Wno-format -Wno-unused-function -Wno-unused-variable -D_GNU_SOURCE -Istub -I$(MAIN) -I$(C)/app_update/include -I$(BOOT)/include -I$(BOOT)/private_include -I$(C)/esp_app_format/include -I$(C)/esp_bootloader_format/include -idirafter ../stub

ifeq ($(wildcard $(C)/app_update/esp_ota_ops.c),)
test:
	@echo "ota_sim: skipped, needs ESP-IDF (IDF_PATH or ./setup_libs.sh)"
else
test: sim
	./sim $(or $(SEED),1) $(or $(STARTS),1500)
	./sim -all $(or $(STEP),17)
endif

UTIL := bootloader_common_read_otadata index_to_partition log_invalid_app_partition write_otadata check_anti_rollback bootloader_utility_get_selected_boot_partition try_load_partition set_actual_ota_seq bootloader_utility_load_boot_image
LOADER := bootloader_common_ota_select_crc bootloader_common_ota_select_invalid bootloader_common_ota_select_valid bootloader_common_get_active_otadata bootloader_common_select_otadata
boot_copy.c: $(BOOT)/src/bootloader_utility.c $(BOOT)/src/bootloader_common_loader.c
	for f in $(LOADER); do sed -n "/^[a-z].*[ *]$$f(.*)$$/,/^}/p" $(BOOT)/src/bootloader_common_loader.c; done > $@
	for f in $(UTIL); do sed -n "/^[a-z].*[ *]$$f(.*)$$/,/^}/p" $(BOOT)/src/bootloader_utility.c; done >> $@
sim: sim.c bootloader.c boot_copy.c bootloader.h $(MAIN)/ota.c $(MAIN)/bootsel.c $(C)/app_update/esp_ota_ops.c $(wildcard stub/*.h stub/*/*.h)
	$(CC) $(FLAGS) $(filter-out boot_copy.c,$(filter %.c,$^)) -lz -o $@

clean:
	rm -f sim boot_copy.c
.PHONY: test clean
