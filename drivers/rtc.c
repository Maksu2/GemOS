#include "rtc.h"
#include "pit.h"
#include "../kernel/include/irq.h"
#include <io.h>

#define CMOS_ADDR 0x70
#define CMOS_DATA 0x71
#define UIP 0x80
#define SET 0x80
#define BINARY 0x04
#define HOUR_24 0x02

static const uint8_t fields[] = {0, 2, 4, 7, 8, 9};
static uint8_t century_register;
static rtc_date_t session;
static uint32_t session_tick;
static bool session_active;

void rtc_set_century_register(uint8_t reg) {
  if (reg >= 0x10 && reg <= 0x7f) {
    century_register = reg;
  }
}

unsigned rtc_max_year(void) { return century_register ? 2099 : 2069; }

/* The index/data pair belongs to the GUI task; IRQ handlers need no RTC. */
static uint8_t cmos_read(uint8_t reg) {
  outb(CMOS_ADDR, reg);
  return inb(CMOS_DATA);
}

static void cmos_write(uint8_t reg, uint8_t value) {
  outb(CMOS_ADDR, reg);
  outb(CMOS_DATA, value);
}

static unsigned days_in_month(unsigned year, unsigned month) {
  static const uint8_t days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  return days[month - 1] + (month == 2 && year % 4 == 0 &&
                            (year % 100 != 0 || year % 400 == 0));
}

static bool valid(const rtc_date_t *d) {
  return d->year >= 2000 && d->year <= rtc_max_year() && d->month >= 1 &&
         d->month <= 12 && d->day >= 1 && d->day <= days_in_month(d->year, d->month) &&
         d->hour < 24 && d->minute < 60 && d->second < 60;
}

static uint8_t unpack(uint8_t value, uint8_t mode) {
  if (mode & BINARY) {
    return value;
  }
  unsigned lo = value & 15, hi = value >> 4;
  return lo <= 9 && hi <= 9 ? hi * 10 + lo : 0xff;
}

static uint8_t pack(uint8_t value, uint8_t mode) {
  return mode & BINARY ? value : ((value / 10) << 4) | (value % 10);
}

/* Read one coherent snapshot. During a CMOS update, seconds/date can
 * change while reading. Always retry a partial or frozen sample. */
static bool read_hardware(rtc_date_t *out) {
  uint8_t value[sizeof(fields)], mode = 0, century = 0;
  bool complete = false;
  for (unsigned attempt = 0; attempt < 600; ++attempt) {
    if (!(cmos_read(0x0d) & 0x80)) {
      return false;
    }
    if (cmos_read(0x0a) & UIP) {
      continue;
    }
    mode = cmos_read(0x0b);
    if (mode & SET) {
      return false;
    }
    for (unsigned i = 0; i < sizeof(fields); ++i) {
      value[i] = cmos_read(fields[i]);
    }
    if (century_register) {
      century = cmos_read(century_register);
    }
    if (!(cmos_read(0x0a) & UIP) && cmos_read(0) == value[0] &&
        cmos_read(0x0b) == mode) {
      complete = true;
      break;
    }
  }
  if (!complete || (century_register && unpack(century, mode) != 20)) {
    return false;
  }
  uint8_t hour = unpack(value[2] & 0x7f, mode);
  if (!(mode & HOUR_24)) {
    if (!hour || hour > 12) {
      return false;
    }
    hour = (hour % 12) + ((value[2] & 0x80) ? 12 : 0);
  } else if (value[2] & 0x80) {
    return false;
  }
  uint8_t year = unpack(value[5], mode);
  if (year > 99) {
    return false;
  }
  *out = (rtc_date_t){2000U + year, unpack(value[4], mode), unpack(value[3], mode),
                      hour, unpack(value[1], mode), unpack(value[0], mode)};
  return valid(out);
}

static void session_advance(void) {
  uint32_t now = (uint32_t)timer_get_ticks();
  uint32_t elapsed = (now - session_tick) / 1000U;
  if (!elapsed) {
    return;
  }
  session_tick += elapsed * 1000U;
  uint32_t sec = session.hour * 3600U + session.minute * 60U + session.second + elapsed;
  session.hour = (sec / 3600U) % 24U;
  session.minute = (sec / 60U) % 60U;
  session.second = sec % 60U;
  for (uint32_t days = sec / 86400U; days; --days) {
    if (++session.day > days_in_month(session.year, session.month)) {
      session.day = 1;
      if (++session.month > 12) {
        session.month = 1;
        ++session.year;
      }
    }
  }
}

rtc_source_t rtc_read(rtc_date_t *date) {
  if (!session_active && read_hardware(date)) {
    return RTC_HARDWARE;
  }
  if (session_active) {
    session_advance();
    *date = session;
    return RTC_SESSION;
  }
  return RTC_UNSET;
}

rtc_source_t rtc_set(const rtc_date_t *date) {
  if (!valid(date)) {
    return RTC_UNSET;
  }
  /* Saturday (7) was the first day of 2000. RTC expects Sunday = 1. */
  uint32_t weekday = 6 + date->day - 1;
  for (unsigned year = 2000; year < date->year; ++year) {
    weekday += 337 + days_in_month(year, 2);
  }
  for (unsigned month = 1; month < date->month; ++month) {
    weekday += days_in_month(date->year, month);
  }
  bool ready = false;
  for (unsigned attempt = 0; attempt < 600; ++attempt) {
    if (!(cmos_read(0x0a) & UIP)) {
      ready = true;
      break;
    }
  }
  if (ready) {
    uint32_t flags = irq_save();
    /* Freeze updates while all clock registers are being written. */
    uint8_t mode = cmos_read(0x0b);
    uint8_t hour = date->hour;
    uint8_t pm = 0;
    if (!(mode & HOUR_24)) {
      pm = hour >= 12 ? 0x80 : 0;
      hour = hour % 12 ? hour % 12 : 12;
    }
    cmos_write(0x0b, mode | SET);
    cmos_write(0, pack(date->second, mode));
    cmos_write(2, pack(date->minute, mode));
    cmos_write(4, pack(hour, mode) | pm);
    cmos_write(6, pack(weekday % 7 + 1, mode));
    cmos_write(7, pack(date->day, mode));
    cmos_write(8, pack(date->month, mode));
    cmos_write(9, pack(date->year % 100, mode));
    if (century_register) {
      cmos_write(century_register, pack(date->year / 100, mode));
    }
    cmos_write(0x0b, mode & ~SET);
    irq_restore(flags);
    rtc_date_t readback;
    if (read_hardware(&readback) && readback.year == date->year &&
        readback.month == date->month && readback.day == date->day &&
        readback.hour == date->hour && readback.minute == date->minute &&
        (readback.second == date->second || readback.second == date->second + 1U)) {
      session_active = false;
      return RTC_HARDWARE;
    }
  }
  session = *date;
  session_tick = (uint32_t)timer_get_ticks();
  session_active = true;
  return RTC_SESSION;
}
