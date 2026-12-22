// Step 3 of docs/TESTING.md: code that waits on something else. The Converter
// asks a rates::Source; the test hands it a fake one that answers later, the
// way a server would, through dil::after -- and then turns the loop with
// TRY_COMPARE / dil::test::wait_until until the answer has arrived.

#include "dil/runtime/dil_after.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_loop.h"
#include "dil/test/dil_test_spy.h"

#include "rates.h"

#include <map>
#include <string>
#include <vector>

namespace {

// The fake: a table of rates, an answer after `delay_ms`, and a record of
// what it was asked. Nothing here knows about HTTP.
class FakeSource : public rates::Source
{
public:
    std::map<std::string, double> table{ { "EUR", 0.9 }, { "JPY", 150.0 } };
    int                           delay_ms = 20;
    std::vector<std::string>      asked;

    void fetch(const std::string& code, std::function<void(bool, double)> done) override
    {
        asked.push_back(code);
        const auto it = table.find(code);
        const bool ok = it != table.end();
        const double rate = ok ? it->second : 0.0;
        dil::after(delay_ms, [done, ok, rate] { done(ok, rate); });
    }
};

// A signal the Spy can watch: what Converter::on_done is plugged into. Any
// type with connect(callable) -> id and disconnect(id) will do.
struct TextSignal
{
    std::map<int, std::function<void(const std::string&)>> slots;
    int next = 0;
    int connect(std::function<void(const std::string&)> f)
    {
        slots[++next] = std::move(f);
        return next;
    }
    void disconnect(int id) { slots.erase(id); }
    void emit(const std::string& s)
    {
        for (auto& kv : slots)
            kv.second(s);
    }
};

} // namespace

DIL_TEST(Rates, converts_once_the_answer_arrives)
{
    FakeSource       source;
    rates::Converter conv(source);
    conv.convert(1000, "EUR");

    VERIFY(conv.busy());       // asked, not answered: the answer is 20 ms away
    COMPARE(conv.text(), "");
    TRY_COMPARE(conv.text(), "9.00 EUR");   // pumps dil::after until it holds (5 s cap)
    VERIFY(!conv.busy());
    COMPARE(source.asked, (std::vector<std::string>{ "EUR" }));
}

DIL_TEST(Rates, a_second_conversion_uses_the_cache)
{
    FakeSource       source;
    rates::Converter conv(source);
    conv.convert(1000, "JPY");
    VERIFY(dil::test::wait_until([&] { return !conv.busy(); }, 1000));
    conv.convert(200, "JPY");
    COMPARE(conv.text(), "300.00 JPY");   // at once: no fetch, no wait
    COMPARE(conv.fetches(), 1);
}

DIL_TEST(Rates, an_unknown_currency_says_so)
{
    FakeSource       source;
    rates::Converter conv(source);
    conv.convert(1000, "XYZ");
    TRY_COMPARE(conv.text(), "no rate for XYZ");
    VERIFY(!conv.busy());
}

DIL_TEST(Rates, on_done_fires_once_per_conversion)
{
    FakeSource       source;
    rates::Converter conv(source);
    TextSignal       done;
    conv.on_done = [&](const std::string& s) { done.emit(s); };

    dil::test::Spy<std::string> spy(done);
    conv.convert(500, "EUR");
    COMPARE(spy.count(), 0);
    VERIFY(spy.wait(1000));   // pumps until the next emission
    COMPARE(spy.count(), 1);
    COMPARE(std::get<0>(spy.at(0)), "4.50 EUR");
}
