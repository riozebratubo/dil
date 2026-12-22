#pragma once

// Converting a total into another currency: the part of Splitter that would
// talk to a server. The server is behind `Source`, an interface of the app's
// own, so a test hands the Converter a fake one and never touches the network
// (docs/TESTING.md, "Things the app talks to"). The app's real Source would be
// a few lines over a .req request; the Converter does not know or care.

#include <cstdint>
#include <functional>
#include <map>
#include <string>

namespace rates {

class Source
{
public:
    virtual ~Source() = default;

    // Asks for how many units of `code` one unit of the bill's currency buys.
    // `done` is called later, on the frame thread, exactly once.
    virtual void fetch(const std::string& code, std::function<void(bool ok, double rate)> done) = 0;
};

class Converter
{
public:
    explicit Converter(Source& source) : source_(source) {}

    // Starts converting; on_done gets "12.34 EUR" or an error text. A code
    // asked for before answers from the cache, without asking the Source.
    void convert(int64_t cents, const std::string& code);

    bool               busy() const { return busy_; }
    const std::string& text() const { return text_; }
    int                fetches() const { return fetches_; }

    std::function<void(const std::string&)> on_done;

private:
    void finish(int64_t cents, const std::string& code, double rate);

    Source&                       source_;
    std::map<std::string, double> cache_;
    bool                          busy_    = false;
    int                           fetches_ = 0;
    std::string                   text_;
};

} // namespace rates
