#include "src/work.h"

#include "perfguide.dil.h"

#include "dil/runtime/dil_after.h"

#include <chrono>
#include <cstdint>
#include <thread>

namespace
{
using Clock = std::chrono::steady_clock;

// Deliberately expensive: ten thousand rounds of hashing per row, a few
// hundred milliseconds for 2000 rows on a desktop.
int64_t score_all(const std::string& query, int rows)
{
    int64_t total = 0;
    for (int r = 0; r < rows; ++r)
    {
        uint32_t h = 2166136261u ^ (uint32_t)r;
        for (int round = 0; round < 10000; ++round)
            for (char ch : query)
            {
                h ^= (uint8_t)ch;
                h *= 16777619u;
            }
        total += h & 0xff;
    }
    return total;
}

double ms_since(Clock::time_point t0)
{
    return std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
}
}

namespace work
{
void rank_blocking(const std::string& query, int rows)
{
    const auto    t0    = Clock::now();
    const int64_t score = score_all(query, rows);
    ui::Work::set_score((int)score);
    ui::Work::set_ms(ms_since(t0));
}

void rank_async(const std::string& query, int rows)
{
    if (ui::Work::busy())
        return;
    ui::Work::set_busy(true);
    std::thread([query, rows] {
        const auto    t0    = Clock::now();
        const int64_t score = score_all(query, rows);
        const double  ms    = ms_since(t0);
        // Back on the frame thread, at the top of the next frame.
        dil::post([score, ms] {
            ui::Work::set_score((int)score);
            ui::Work::set_ms(ms);
            ui::Work::set_busy(false);
        });
    }).detach();
}
}
