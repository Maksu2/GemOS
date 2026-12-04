#ifndef RTC_H
#define RTC_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
  uint16_t year;
  uint8_t month, day, hour, minute, second;
} rtc_date_t;

typedef enum { RTC_UNSET, RTC_HARDWARE, RTC_SESSION } rtc_source_t;

void rtc_set_century_register(uint8_t reg);
rtc_source_t rtc_read(rtc_date_t *date);
rtc_source_t rtc_set(const rtc_date_t *date);
unsigned rtc_max_year(void);

#endif
