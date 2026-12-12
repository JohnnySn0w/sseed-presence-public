#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "muse_rtc_time.h"

static void round_trip(void)
{
    const muse_rtc_fields_t want = {
        .year = 2026, .month = 11, .day = 4,
        .hour = 22, .minute = 17, .second = 59,
    };
    uint8_t regs[7];
    muse_rtc_encode(regs, &want);
    assert(regs[0] == 0x59);
    assert(regs[1] == 0x17);
    assert(regs[2] == 0x22);
    assert(regs[3] == 0x04);
    assert(regs[5] == 0x11);
    assert(regs[6] == 0x26);

    muse_rtc_fields_t got = {0};
    assert(muse_rtc_decode(regs, &got));
    assert(!memcmp(&want, &got, sizeof(want)));
}

static void rejects_bad_clock(void)
{
    muse_rtc_fields_t out;
    uint8_t stopped[7] = {0x80, 0, 0, 1, 0, 1, 0x26};
    assert(!muse_rtc_decode(stopped, &out));

    uint8_t bad_day[7] = {0, 0, 0, 0x29, 0, 0x02, 0x25};
    assert(!muse_rtc_decode(bad_day, &out));

    uint8_t leap_day[7] = {0, 0, 0, 0x29, 0, 0x02, 0x24};
    assert(muse_rtc_decode(leap_day, &out));

    uint8_t bad_bcd[7] = {0, 0x0a, 0, 1, 0, 1, 0x26};
    assert(!muse_rtc_decode(bad_bcd, &out));
}

static void parses_iso_utc(void)
{
    muse_rtc_fields_t got;
    assert(muse_rtc_parse_iso("2026-11-04T22:17:59Z", &got));
    assert(got.year == 2026 && got.month == 11 && got.day == 4);
    assert(got.hour == 22 && got.minute == 17 && got.second == 59);
    assert(muse_rtc_epoch(&got) == 1793830679);
    assert(!muse_rtc_parse_iso("2025-02-29T00:00:00Z", &got));
    assert(!muse_rtc_parse_iso("2026-11-04 22:17:59", &got));
    assert(!muse_rtc_parse_iso("2126-11-04T22:17:59Z", &got));
}

int main(void)
{
    round_trip();
    rejects_bad_clock();
    parses_iso_utc();
    puts("rtc time: ok");
    return 0;
}
