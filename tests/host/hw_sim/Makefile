# drivers of our own against models of ESP-IDF's: the I2C bus (tb_i2c.c) with
# lis3dh.c on it, the SD card mount (sdcard.c)
C := ../../../teddybox/components
BOARD := $(C)/toniebox/toniebox_esp32_v1.6.C
FLAGS := $(XFLAGS) -O1 -Wall -Wextra -Wno-unused-parameter -Istub -I../stub_rtos

test: test_i2c test_sdcard
	./test_i2c
	./test_sdcard

test_i2c: test_i2c.c $(C)/tb_i2c/tb_i2c.c $(C)/tb_i2c/tb_i2c.h $(C)/lis3dh/src/lis3dh.c
	$(CC) $(FLAGS) -I$(C)/tb_i2c -I$(C)/lis3dh/include test_i2c.c $(C)/tb_i2c/tb_i2c.c $(C)/lis3dh/src/lis3dh.c -lpthread -o $@

test_sdcard: test_sdcard.c $(BOARD)/sdcard.c $(BOARD)/sdcard.h $(BOARD)/board_def.h
	$(CC) $(FLAGS) -I$(BOARD) test_sdcard.c $(BOARD)/sdcard.c -lpthread -o $@

clean:
	rm -f test_i2c test_sdcard

.PHONY: test clean
