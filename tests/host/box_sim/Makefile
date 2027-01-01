# the box's playback and cloud code as a whole on the PC, see sim.c
MAIN := ../../../teddybox/main
TB := ../../../teddybox/components/toniebox
FW := $(addprefix $(MAIN)/,playback.c tones.c pb_pipe_own.c audio_pipe.c readahead.c taf_verify.c mempeak.c ogg_pos.c cloud.c cloud_download.c cloud_resume.c cloud_claim.c cloud_http.c cloud_time.c tls_slot.c tls_write.c tls_connect.c proto/protobuf-c.c proto/proto/toniebox.pb.taf-header.pb-c.c)
SIM := sim.c sd.c heap.c rtos.c
FLAGS := $(XFLAGS) -g -O1 -Wall -Wno-format -Wno-unused-function -Wno-unused-but-set-variable -D_GNU_SOURCE -Istub -I../stub_board -I../stub_pipe -I../stub_rtos/ -I$(MAIN) -I$(MAIN)/proto -I$(MAIN)/proto/proto -I$(TB)/dac3100 -I$(TB)/toniebox_esp32_v1.6.C -I../hw_sim/stub -idirafter ../stub
HDR := $(wildcard *.h stub/*.h stub/*/*.h $(MAIN)/*.h ../stub_board/*.h ../stub_board/*/*.h)
SEED ?= 1
ROUNDS ?= 20

test: sim ops
	./sim -cases
	./sim -away
	./sim -entries
	./sim $(SEED) $(ROUNDS)
	./ops -cases
	./ops $(SEED) $(or $(STARTS),6)

# only the firmware's files see the card and the heap of sd.c
O := build
OBJS := $(addprefix $(O)/,$(notdir $(FW:.c=.o) $(SIM:.c=.o)))
VPATH := $(sort $(dir $(FW)))
sim: $(OBJS)
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
$(O)/sim.o $(O)/sd.o $(O)/heap.o $(O)/rtos.o: $(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -c $< -o $@
$(O)/%.o: %.c $(HDR)
	@mkdir -p $(O)
	$(CC) $(FLAGS) -include sim_io.h -c $< -o $@

# weeks of the box: with the freshness check and the nightly update, days.c
DAYS_FW := $(FW) $(addprefix $(MAIN)/,freshness.c maint.c proto/proto/toniebox.pb.freshness-check.fc-request.pb-c.c)
D := build_days
VPATH += $(sort $(dir $(DAYS_FW)))
days: $(addprefix $(D)/,$(notdir $(DAYS_FW:.c=.o)) days.o sd.o heap.o rtos.o)
	$(CC) $(XFLAGS) $^ -lpthread -lm -o $@
$(D)/days.o: sim.c
$(D)/days.o $(D)/sd.o $(D)/heap.o $(D)/rtos.o: $(D)/%.o: %.c $(HDR) $(wildcard stub_days/*.h)
	@mkdir -p $(D)
	$(CC) -DSIM_DAYS -Istub_days $(FLAGS) -c $< -o $@
$(D)/%.o: %.c $(HDR) $(wildcard stub_days/*.h)
	@mkdir -p $(D)
	$(CC) -DSIM_DAYS -Istub_days $(FLAGS) -include sim_io.h -c $< -o $@

# the whole operation: main loop, NFC, ears, accelerometer, DAC, ops.c
I2C := ../../../teddybox/components
OPS_FW := $(FW) $(addprefix $(MAIN)/,main.c nfc.c accel.c ear_gestures.c sleep_timer.c charger_sound.c) $(TB)/dac3100/dac3100.c $(TB)/dac3100/speaker_eq.c
P := build_ops
OPS_FLAGS := -DSIM_OPS -D_rtc_noinit_start=__start_rtc_noinit -D_rtc_noinit_end=__stop_rtc_noinit -Istub_ops -I$(I2C)/lis3dh/include -I$(I2C)/trf7962a/include 
OPS_SIM := ops.o sd.o heap.o rtos.o
IDF := $(or $(IDF_PATH),$(wildcard ../../../esp-idf))
MQTT := $(IDF)/components/mqtt/esp-mqtt
ifneq ($(wildcard $(MQTT)/mqtt_client.c),)
OPS_FW += $(addprefix $(MAIN)/,mqtt_ha.c mqtt_ha_payload.c box_state.c battery_pct.c discharge_model.c) $(MQTT)/mqtt_client.c $(addprefix $(MQTT)/lib/,mqtt_msg.c mqtt_outbox.c platform_esp32_idf.c)
OPS_FW += $(addprefix $(MAIN)/,tc_remote.c rtnl.c rtnl_encode.c tonie_names.c tonie_names_tc.c safe_file.c) $(IDF)/components/json/cJSON/cJSON.c
OPS_SIM += broker.o web.o
OPS_LINK := -Wl,--wrap=box_cmd_exec
OPS_FLAGS := -DSIM_MQTT -DESP_PLATFORM -Istub_web -Istub_mqtt $(OPS_FLAGS) -I$(IDF)/components/json/cJSON -idirafter $(MQTT)/include -idirafter $(MQTT)/lib/include -idirafter $(IDF)/components/tcp_transport/include
endif
VPATH += $(sort $(dir $(OPS_FW)))
ops: $(addprefix $(P)/,$(notdir $(OPS_FW:.c=.o)) $(OPS_SIM))
	$(CC) $(XFLAGS) $(OPS_LINK) $^ -lpthread -lm -o $@
$(P)/ops.o: sim.c
$(P)/broker.o: broker_real.c
$(addprefix $(P)/,$(OPS_SIM)): $(P)/%.o: %.c $(HDR) $(wildcard stub_ops/*.h stub_ops/*/*.h stub_mqtt/*.h stub_mqtt/*/*.h stub_web/*.h)
	@mkdir -p $(P)
	$(CC) $(OPS_FLAGS) $(FLAGS) -c $< -o $@
$(P)/%.o: %.c $(HDR) $(wildcard stub_ops/*.h stub_ops/*/*.h stub_mqtt/*.h stub_mqtt/*/*.h stub_web/*.h)
	@mkdir -p $(P)
	$(CC) $(OPS_FLAGS) $(FLAGS) -include sim_io.h -c $< -o $@

# with a real MQTT server, all commands in all ways:
# make mosquitto MOSQUITTO=/usr/sbin/mosquitto
mosquitto:
	$(MAKE) ops_mosquitto P=build_mosquitto XFLAGS="$(XFLAGS) -DSIM_MOSQUITTO"
	MOSQUITTO=$(or $(MOSQUITTO),/usr/sbin/mosquitto) ./ops_mosquitto -mqtt
	MOSQUITTO=$(or $(MOSQUITTO),/usr/sbin/mosquitto) ./ops_mosquitto $(or $(SEED),1) $(or $(STARTS),10) wq
ops_mosquitto: $(addprefix $(P)/,$(notdir $(OPS_FW:.c=.o)) $(OPS_SIM))
	$(CC) $(XFLAGS) $(OPS_LINK) $^ -lpthread -lm -o $@

clean:
	rm -rf sim days ops ops_mosquitto $(O) $(D) $(P) build_mosquitto

.PHONY: test clean mosquitto
