# dac3100.c against a register model, checked against the original firmware's values
DAC := ../../../teddybox/components/toniebox/dac3100
I2C := ../../../teddybox/components/tb_i2c

test: test_dac
	./test_dac

test_dac: test_dac.c $(DAC)/dac3100.c $(DAC)/dac3100.h $(DAC)/speaker_eq.c $(I2C)/tb_i2c.h
	$(CC) $(XFLAGS) -O1 -Wall -Wno-unused-function -Wno-unused-variable -Istub -I$(DAC) -I$(I2C) -include stubs.h test_dac.c $(DAC)/dac3100.c $(DAC)/speaker_eq.c -lm -lpthread -o $@

clean:
	rm -f test_dac
