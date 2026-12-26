# the box's playback and cloud code as a whole on the PC, see sim.c
MAIN := ../../../teddybox/main
TB := ../../../teddybox/components/toniebox
FW := $(addprefix $(MAIN)/,playback.c pb_pipe_own.c audio_pipe.c readahead.c taf_verify.c mempeak.c ogg_pos.c cloud.c cloud_download.c cloud_resume.c cloud_claim.c cloud_http.c tls_slot.c tls_write.c proto/protobuf-c.c proto/proto/toniebox.pb.taf-header.pb-c.c)
SIM := sim.c sd.c rtos.c
FLAGS := $(XFLAGS) -g -O1 -Wall -Wno-format -Wno-unused-function -Wno-unused-but-set-variable -D_GNU_SOURCE -Istub -I../stub_pipe -I../stub_rtos/ -I$(MAIN) -I$(MAIN)/proto -I$(MAIN)/proto/proto -I$(TB)/dac3100 -I$(TB)/toniebox_esp32_v1.6.C -I../hw_sim/stub -idirafter ../stub
HDR := $(wildcard *.h stub/*.h stub/*/*.h $(MAIN)/*.h)
SEED ?= 1
ROUNDS ?= 20

test: sim
	./sim $(SEED) $(ROUNDS)

# only the firmware's files see the card and the heap of sd.c
O := build
OBJS := $(addprefix $(O)/,$(notdir $(FW:.c=.o) $(SIM:.c=.o)))
VPATH := $(sort $(dir $(FW)))
sim: $(OBJS)
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
$(O)/sim.o $(O)/sd.o $(O)/rtos.o: $(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -c $< -o $@
$(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -include sim_io.h -c $< -o $@

clean:
	rm -rf sim $(O)

.PHONY: test clean
