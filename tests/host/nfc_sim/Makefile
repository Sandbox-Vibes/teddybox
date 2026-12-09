# NFC duty cycle simulation: nfc.c against a simulated Tonie (privacy mode, loses
# power when the field is off) on a virtual clock. make -C tests/host/nfc_sim
MAIN := ../../../teddybox/main

test: sim sim2
	./sim
	./sim plain
	@echo "  several tags at once (#82):"
	./sim2 1
	./sim2 2
	./sim2 3
	./sim2 4
	./sim2 5

# nfc.c is copied at every build (not kept in git) so that its includes
# resolve to the stubs, not to main/
sim: sim.c $(MAIN)/nfc.c $(MAIN)/nfc.h
	cp $(MAIN)/nfc.c nfc_copy.c
	cp $(MAIN)/nfc.h stub/nfc.h
	$(CC) $(XFLAGS) -O1 -w -Istub -include stdbool.h sim.c nfc_copy.c -o $@

sim2: sim2.c $(MAIN)/nfc.c $(MAIN)/nfc.h
	cp $(MAIN)/nfc.c nfc_copy.c
	cp $(MAIN)/nfc.h stub/nfc.h
	$(CC) $(XFLAGS) -O1 -w -Istub -include stdbool.h sim2.c nfc_copy.c -o $@

clean:
	rm -f sim sim2 nfc_copy.c stub/nfc.h
