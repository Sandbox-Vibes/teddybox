# Board support for the Toniebox (ESP32-S3 v1.6.C): pins, SD card, LED,
# DAC3100 and speaker EQ
idf_component_register(SRCS toniebox_esp32_v1.6.C/led.c
                            toniebox_esp32_v1.6.C/board.c
                            toniebox_esp32_v1.6.C/sdcard.c
                            dac3100/dac3100.c
                            dac3100/speaker_eq.c
                       INCLUDE_DIRS toniebox_esp32_v1.6.C dac3100
                       REQUIRES lis3dh trf7962a esp_driver_gpio esp_driver_spi
                       PRIV_REQUIRES tb_i2c esp_adc fatfs esp_driver_sdmmc sdmmc esp_driver_ledc)
