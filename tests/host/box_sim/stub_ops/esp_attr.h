#pragma once
/* the RTC memory: days.c keeps it over the deep sleep */
#define RTC_NOINIT_ATTR __attribute__((section("rtc_noinit")))
#define RTC_DATA_ATTR
#define IRAM_ATTR
#define EXT_RAM_BSS_ATTR
