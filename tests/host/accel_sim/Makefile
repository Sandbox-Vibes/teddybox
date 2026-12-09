MAIN = ../../../teddybox/main
# accel.c is copied next to the stubs: its own folder would win for "playback.h" & co.
test: sim
	./sim
sim: sim.c $(MAIN)/accel.c $(MAIN)/accel.h
	cp $(MAIN)/accel.c accel_copy.c
	cp $(MAIN)/accel.h stub/accel.h
	$(CC) $(XFLAGS) -O1 -w -Istub -include stdbool.h sim.c accel_copy.c -lm -Wl,--unresolved-symbols=ignore-all -o $@
clean:
	rm -f sim accel_copy.c stub/accel.h
