// dil_date's machine-zone conversions on a phone, both ways: locale_dtest's
// epoch_conversions cases (1650..3500) and every second across 1970-01-01 local,
// where bionic's 32-bit localtime64_r/mktime64 went wrong (rdil's phone run,
// 2026-12-05). Built and run by run.ps1 beside it.
#include "dil/runtime/dil_date.h"

#include <cstdio>

int main()
{
    int failures = 0, checks = 0;
    struct Ymd { int y, mo, d, h, mi, s; };
    const Ymd cases[] = { { 1650, 0, 1, 12, 0, 0 },  { 1900, 2, 1, 12, 0, 0 },   { 1950, 5, 15, 8, 30, 0 },
                          { 1969, 11, 31, 23, 59, 59 }, { 1970, 0, 1, 0, 0, 0 }, { 2026, 10, 2, 12, 0, 0 },
                          { 2038, 0, 19, 12, 0, 0 },  { 2045, 6, 4, 18, 0, 0 },   { 2100, 1, 28, 12, 0, 0 },
                          { 3500, 3, 3, 12, 0, 0 } };
    for (const Ymd& c : cases)
    {
        const dil::Date d     = dil::date_from_ymd(c.y, c.mo, c.d, c.h, c.mi, c.s, 250);
        const int64_t   utc   = dil::date_to_epoch_ms(d);
        const int64_t   naive = (int64_t)d.days * 86400000LL + d.ms;
        const int64_t   off   = naive - utc;
        const dil::Date back  = dil::date_from_epoch_ms(utc);
        ++checks;
        if (off < -14 * 3600000LL || off > 14 * 3600000LL || !(back == d))
        {
            ++failures;
            std::printf("FAIL %d: offset %lld min, %s\n", c.y, (long long)(off / 60000),
                        back == d ? "came back" : "did not come back as it went");
        }
    }
    // Every second from 23:59:00 on 1969-12-31 to 00:01:00 on 1970-01-01, local.
    for (int s = -60; s <= 60; ++s)
    {
        const dil::Date d    = dil::date_from_ymd(1970, 0, 1, 0, 0, s, 250);
        const dil::Date back = dil::date_from_epoch_ms(dil::date_to_epoch_ms(d));
        ++checks;
        if (!(back == d))
        {
            ++failures;
            if (failures <= 10)
                std::printf("FAIL %s -> %s\n", dil::date_format(d, "yyyy-MM-dd HH:mm:ss.zzz").c_str(),
                            dil::date_format(back, "yyyy-MM-dd HH:mm:ss.zzz").c_str());
        }
    }
    std::printf("the machine's zone: %s; %d checks, %d failed\n", dil::date_local_zone().c_str(), checks, failures);
    return failures ? 1 : 0;
}
