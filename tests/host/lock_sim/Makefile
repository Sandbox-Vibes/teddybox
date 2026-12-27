# lock after a critical shutdown (#173) with the real charge_led.c
MAIN := ../../../teddybox/main

test: sim
	./sim

sim: sim.c $(MAIN)/charge_led.c $(MAIN)/charge_model.c $(wildcard $(MAIN)/charge_*.h stub/*.h)
	$(CC) $(XFLAGS) -g -O1 -Wall -Wno-format -Istub -I$(MAIN) -I../../../teddybox/components/toniebox/dac3100 -idirafter ../stub sim.c $(MAIN)/charge_model.c -o $@

clean:
	rm -f sim
.PHONY: test clean
