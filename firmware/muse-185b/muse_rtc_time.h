#pragma once

#include <stdbool.h>
#include <stdint.h>
#include <string.h>

typedef struct {
    int year;
    int month;
    int day;
    int hour;
    int minute;
    int second;
} muse_rtc_fields_t;

static inline bool muse_rtc_leap(int year)
{
    return year % 4 == 0 && (year % 100 != 0 || year % 400 == 0);
}

static inline bool muse_rtc_fields_valid(const muse_rtc_fields_t *f)
{
    static const uint8_t month_days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (!f || f->year < 2000 || f->year > 2099 || f->month < 1 || f->month > 12 ||
        f->hour < 0 || f->hour > 23 || f->minute < 0 || f->minute > 59 ||
        f->second < 0 || f->second > 59) {
        return false;
    }
    int last = month_days[f->month - 1] + (f->month == 2 && muse_rtc_leap(f->year));
    return f->day >= 1 && f->day <= last;
}

static inline uint8_t muse_rtc_bcd(int value)
{
    return (uint8_t)(((value / 10) << 4) | value % 10);
}

static inline int muse_rtc_unbcd(uint8_t value)
{
    return (value >> 4) * 10 + (value & 0x0f);
}

static inline bool muse_rtc_bcd_valid(uint8_t value)
{
    return (value & 0x0f) <= 9 && ((value >> 4) & 0x0f) <= 9;
}

/* PCF85063 weekday register: 0 = Sunday, 6 = Saturday. */
static inline int muse_rtc_weekday(const muse_rtc_fields_t *f)
{
    static const uint8_t offset[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = f->year - (f->month < 3);
    return (y + y / 4 - y / 100 + y / 400 + offset[f->month - 1] + f->day) % 7;
}

/* Seven bytes beginning at PCF85063 register 0x04 (seconds through years). */
static inline void muse_rtc_encode(uint8_t regs[7], const muse_rtc_fields_t *f)
{
    regs[0] = muse_rtc_bcd(f->second);
    regs[1] = muse_rtc_bcd(f->minute);
    regs[2] = muse_rtc_bcd(f->hour);
    regs[3] = muse_rtc_bcd(f->day);
    regs[4] = (uint8_t)muse_rtc_weekday(f);
    regs[5] = muse_rtc_bcd(f->month);
    regs[6] = muse_rtc_bcd(f->year - 2000);
}

static inline bool muse_rtc_decode(const uint8_t regs[7], muse_rtc_fields_t *out)
{
    if (!regs || !out || (regs[0] & 0x80)) return false;  /* oscillator-stop flag */
    if (!muse_rtc_bcd_valid(regs[0] & 0x7f) || !muse_rtc_bcd_valid(regs[1] & 0x7f) ||
        !muse_rtc_bcd_valid(regs[2] & 0x3f) || !muse_rtc_bcd_valid(regs[3] & 0x3f) ||
        !muse_rtc_bcd_valid(regs[5] & 0x1f) || !muse_rtc_bcd_valid(regs[6])) return false;
    muse_rtc_fields_t f = {
        .year = 2000 + muse_rtc_unbcd(regs[6] & 0xff),
        .month = muse_rtc_unbcd(regs[5] & 0x1f),
        .day = muse_rtc_unbcd(regs[3] & 0x3f),
        .hour = muse_rtc_unbcd(regs[2] & 0x3f),
        .minute = muse_rtc_unbcd(regs[1] & 0x7f),
        .second = muse_rtc_unbcd(regs[0] & 0x7f),
    };
    if (!muse_rtc_fields_valid(&f)) return false;
    *out = f;
    return true;
}

static inline bool muse_rtc_digit(char c)
{
    return c >= '0' && c <= '9';
}

static inline int muse_rtc_dec2(const char *p)
{
    return (p[0] - '0') * 10 + p[1] - '0';
}

static inline bool muse_rtc_parse_iso(const char *text, muse_rtc_fields_t *out)
{
    if (!text || !out || strlen(text) != 20 || text[4] != '-' || text[7] != '-' ||
        text[10] != 'T' || text[13] != ':' || text[16] != ':' || text[19] != 'Z') {
        return false;
    }
    static const uint8_t digits[] = {0, 1, 2, 3, 5, 6, 8, 9, 11, 12, 14, 15, 17, 18};
    for (size_t i = 0; i < sizeof(digits); i++) if (!muse_rtc_digit(text[digits[i]])) return false;
    muse_rtc_fields_t f = {
        .year = muse_rtc_dec2(text) * 100 + muse_rtc_dec2(text + 2),
        .month = muse_rtc_dec2(text + 5),
        .day = muse_rtc_dec2(text + 8),
        .hour = muse_rtc_dec2(text + 11),
        .minute = muse_rtc_dec2(text + 14),
        .second = muse_rtc_dec2(text + 17),
    };
    if (!muse_rtc_fields_valid(&f)) return false;
    *out = f;
    return true;
}

static inline int64_t muse_rtc_epoch(const muse_rtc_fields_t *f)
{
    if (!muse_rtc_fields_valid(f)) return -1;
    static const uint16_t days_before_month[] = {
        0, 31, 59, 90, 120, 151, 181, 212, 243, 273, 304, 334,
    };
    int64_t days = 0;
    for (int y = 1970; y < f->year; y++) days += 365 + muse_rtc_leap(y);
    days += days_before_month[f->month - 1];
    if (f->month > 2 && muse_rtc_leap(f->year)) days++;
    days += f->day - 1;
    return ((days * 24 + f->hour) * 60 + f->minute) * 60 + f->second;
}
