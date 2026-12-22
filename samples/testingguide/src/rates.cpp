#include "rates.h"

#include "split.h"

#include <cmath>

namespace rates {

void Converter::convert(int64_t cents, const std::string& code)
{
    const auto hit = cache_.find(code);
    if (hit != cache_.end())
    {
        finish(cents, code, hit->second);
        return;
    }
    busy_ = true;
    ++fetches_;
    source_.fetch(code, [this, cents, code](bool ok, double rate) {
        busy_ = false;
        if (!ok || !(rate > 0.0))
        {
            text_ = "no rate for " + code;
            if (on_done)
                on_done(text_);
            return;
        }
        cache_[code] = rate;
        finish(cents, code, rate);
    });
}

void Converter::finish(int64_t cents, const std::string& code, double rate)
{
    const int64_t converted = (int64_t)std::llround((double)cents * rate);
    text_ = split::format_cents(converted) + " " + code;
    if (on_done)
        on_done(text_);
}

} // namespace rates
