# power failures on ESP-IDF's own FatFs, see README "Tests"
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
FAT := $(IDF)/components/fatfs/src
MAIN := ../../../teddybox/main
DAC := ../../../teddybox/components/toniebox/dac3100
BOX := ../box_sim
FLAGS := $(XFLAGS) -g -O1 -Wall -Wno-format -Wno-unused-function -D_GNU_SOURCE -I. -Istub -I$(BOX) -I$(BOX)/stub -I$(FAT) -I$(MAIN) -I$(DAC) -I../stub_board -I../stub_pipe -I../stub_rtos -I$(MAIN)/proto -I$(MAIN)/proto/proto -I$(DAC)/../toniebox_esp32_v1.6.C -I../hw_sim/stub -idirafter ../stub
O := build
VPATH := $(BOX) $(FAT) $(MAIN) $(DAC) $(MAIN)/proto $(MAIN)/proto/proto
FATFS := ff.o ffunicode.o

ifeq ($(wildcard $(FAT)/ff.c),)
test:
	@echo "power_sim: skipped, needs ESP-IDF (IDF_PATH or ./setup_libs.sh)"
else
test: test_replace box
	# a cut ends the save in the middle, its memory stays
	ASAN_OPTIONS=detect_leaks=0 ./test_replace
	./box $(or $(SEED),1) $(or $(CUTS),20)
endif

test_replace: $(addprefix $(O)/,test_replace.o fat.o $(FATFS) fw_settings.o fw_safe_file.o fw_tonie_names.o fw_speaker_eq.o)
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
# the firmware of box_sim with the card of fat.c
FW := playback tones pb_pipe_own audio_pipe readahead taf_verify mempeak ogg_pos cloud cloud_download cloud_resume cloud_claim cloud_http cloud_time tls_slot tls_write tls_connect protobuf-c toniebox.pb.taf-header.pb-c
box: $(addprefix $(O)/,box.o fat.o heap.o rtos.o $(FATFS) $(FW:%=fw_%.o))
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
$(O)/box.o: $(BOX)/sim.c
$(O)/fw_%.o: %.c $(wildcard *.h stub/*.h $(BOX)/*.h $(MAIN)/*.h)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -include sim_io.h -c $< -o $@
$(O)/%.o: %.c $(wildcard *.h stub/*.h $(BOX)/*.h $(MAIN)/*.h)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -c $< -o $@

clean:
	rm -rf test_replace box $(O)
.PHONY: test clean
