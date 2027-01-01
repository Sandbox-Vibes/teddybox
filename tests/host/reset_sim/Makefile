# the factory reset on ESP-IDF's own NVS and FatFs, see sim.c
MAIN := ../../../teddybox/main
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
# the original firmware reads the NVS with ESP-IDF 5.0.1: NVS_IDF=<that one>
NVS := $(or $(NVS_IDF),$(IDF))/components/nvs_flash
FAT := $(IDF)/components/fatfs/src
SAN := -fsanitize=address,undefined -fno-sanitize-recover=all
INC := -Istub -I$(NVS)/include -I$(IDF)/components/esp_common/include -I$(MAIN)/proto -I$(MAIN)/proto/proto -I../power_sim -I../power_sim/stub -I../box_sim -I$(FAT) -idirafter ../stub
FLAGS := $(XFLAGS) $(SAN) -g -O1 -Wall -Wno-unused-function -D_GNU_SOURCE $(INC)
# as in the firmware
CXXFLAGS := $(XFLAGS) $(SAN) -g -O1 -w -std=gnu++17 -fno-exceptions -fno-rtti -DLINUX_TARGET -DLINUX_HOST_LEGACY_TEST $(INC) -I$(NVS)/private_include -I$(NVS)/src
O := build
NVS_OBJ := $(addprefix $(O)/,$(addsuffix .o,nvs_api nvs_handle_locked nvs_handle_simple nvs_item_hash_list nvs_page nvs_pagemanager nvs_partition nvs_partition_lookup nvs_partition_manager nvs_storage nvs_types $(basename $(notdir $(wildcard $(NVS)/src/nvs_platform.cpp)))))

ifeq ($(and $(wildcard $(FAT)/ff.c),$(wildcard $(NVS)/src/nvs_api.cpp)),)
test:
	@echo "reset_sim: skipped, needs ESP-IDF (IDF_PATH or ./setup_libs.sh)"
else
test: sim
	./sim $(or $(SEED),1) $(or $(ROUNDS),150)
endif

sim: $(O)/sim.o $(O)/factory_reset.o $(O)/fat.o $(O)/ff.o $(O)/ffunicode.o $(NVS_OBJ)
	$(CXX) $(XFLAGS) $(SAN) $^ -lpthread -lz -o $@
$(O)/factory_reset.o: $(MAIN)/factory_reset.c $(MAIN)/factory_reset.h $(wildcard stub/*.h stub/*/*.h)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -I$(MAIN) -include stub/reset_io.h -c $< -o $@
$(O)/sim.o: sim.c $(MAIN)/factory_reset.h $(wildcard stub/*.h)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -I$(MAIN) -c $< -o $@
$(O)/fat.o: ../power_sim/fat.c ../power_sim/fat.h
	@mkdir -p $(O)
	$(CC) $(FLAGS) -c $< -o $@
$(O)/ff.o $(O)/ffunicode.o: $(O)/%.o: $(FAT)/%.c
	@mkdir -p $(O)
	$(CC) $(FLAGS) -w -c $< -o $@
$(O)/%.o: $(NVS)/src/%.cpp
	@mkdir -p $(O)
	$(CXX) $(CXXFLAGS) -c $< -o $@
clean:
	rm -rf sim $(O)
.PHONY: test clean
