# the setup mode as a whole, see sim.c
MAIN := ../../../teddybox/main
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
CJSON := $(IDF)/components/json/cJSON
FW := portal_copy.c $(addprefix $(MAIN)/,portal_guard.c fw_fetch.c ota.c tls_slot.c tonies_portal.c tonie_names.c safe_file.c settings.c discharge_model.c proto/protobuf-c.c proto/proto/toniebox.pb.taf-header.pb-c.c) ../../../teddybox/components/toniebox/dac3100/speaker_eq.c
SIM := sim.c ../box_sim/sd.c ../box_sim/heap.c ../box_sim/rtos.c $(CJSON)/cJSON.c
FLAGS := $(XFLAGS) -g -O1 -w -D_GNU_SOURCE -DSETUP_SIM -DCJSON_NESTING_LIMIT=16 -Istub -I../stub_board -I../fuzz/stub_portal -I$(CJSON) -I$(MAIN) -I$(MAIN)/proto -I$(MAIN)/proto/proto -I../../../teddybox/components/toniebox/dac3100 -idirafter ../fuzz/stub_tls -idirafter ../stub

ifeq ($(wildcard $(CJSON)/cJSON.c),)
test:
	@echo "setup_sim: skipped, needs ESP-IDF (IDF_PATH or ./setup_libs.sh)"
else
test: sim
	./sim $(or $(SEED),1) $(or $(ROUNDS),25)
endif

# without the DNS and mDNS answers and the search for the home network
portal_copy.c: $(MAIN)/setup_portal.c
	sed '/^\/\* answers every DNS A query/,/^void setup_portal_run/{/^void setup_portal_run/!d}' $< > $@
# not "build": make would find that of ../box_sim
O := build_setup
OBJS := $(addprefix $(O)/,$(notdir $(FW:.c=.o) $(SIM:.c=.o)))
VPATH := $(sort $(dir $(FW) $(SIM)))
HDR := $(wildcard stub/*.h stub/*/*.h ../fuzz/stub_portal/*.h ../box_sim/*.h $(MAIN)/*.h) ../fuzz/fuzz_portal.c
sim: $(OBJS)
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
$(addprefix $(O)/,$(notdir $(SIM:.c=.o))): $(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -c $< -o $@
# the probation after an update: ../ota_sim
$(O)/ota.o: FLAGS += -Dota_confirm_running=ota_confirm_not_here
$(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -include ../box_sim/sim_io.h -c $< -o $@
clean:
	rm -rf sim portal_copy.c $(O)
.PHONY: test clean
