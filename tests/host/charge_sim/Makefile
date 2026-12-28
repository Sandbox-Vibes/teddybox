# "full" from the battery voltage (#127) with the real charge_led.c
MAIN := ../../../teddybox/main

test: sim
	./sim

sim: sim.c $(MAIN)/charge_led.c $(MAIN)/charge_model.c $(wildcard $(MAIN)/charge_*.h ../lock_sim/stub/*.h)
	$(CC) $(XFLAGS) -g -O1 -Wall -Wno-format -I../lock_sim/stub -I$(MAIN) -I../../../teddybox/components/toniebox/dac3100 -idirafter ../stub sim.c $(MAIN)/charge_model.c -lm -o $@

clean:
	rm -f sim
.PHONY: test clean
