// Compile-time facts the accessor ladders rest on.
//
// Built by e0-probe.ps1 with MSVC (cl /std:c++17) and the NDK's clang
// (-fsyntax-only). Every fact is a static_assert, so "it compiled" is the answer;
// the program also prints them when MSVC's build is run.
//
//  1. A private field reads as absent in the field lambda's trailing decltype
//     (access checking is part of substitution) -- on both compilers.
//  2. So does a private setter (Profile::setIsUnpacked is private).
//  3. setter_arg<> of setTimeStop(unsigned long) is unsigned long, which
//     read_value<> reads as an integer.
//  4. The camel spelling can be pasted only from a token dilc passes: `set_##x`
//     works from the member token, `set##X` needs X spelled by dilc.
//  5. Every candidate can be detected on its own (is_invocable on each lambda),
//     which is what a "two setters" static_assert needs, beside the Rank ladder.

#include "dil/sql/dil_sql_qry.h"

#include <stdio.h>

#include <string>
#include <type_traits>

namespace probe {

class Profile
{
    int           id = 0;
    unsigned long timeStop = 0;
    bool          isUnpacked = false;
    void          setIsUnpacked(bool v) { isUnpacked = v; }

public:
    int  getId() const { return id; }
    void setId(int v) { id = v; }
    int  getTimeStop() const { return (int)timeStop; }
    void setTimeStop(unsigned long v) { timeStop = v; }
};

struct TwoSetters
{
    int  x = 0;
    void set_x(int v) { x = v; }
    void setX(int v) { x = v; }
};

} // namespace probe

namespace M = ::dil::sql::qry::map;

#define FIELD_L(name_) [](auto& o__) -> decltype((o__.name_), void()) {}
#define SETTER_L(tok_) [](auto& o__) -> decltype(&std::remove_reference_t<decltype(o__)>::tok_, void()) {}

// 1. private field
inline auto fieldid_l = FIELD_L(id);
using FieldId = decltype(fieldid_l);
static_assert(!std::is_invocable_v<FieldId, probe::Profile&>, "a private field must read as absent");

// 2. private setter
inline auto setunpacked_l = SETTER_L(setIsUnpacked);
using SetUnpacked = decltype(setunpacked_l);
static_assert(!std::is_invocable_v<SetUnpacked, probe::Profile&>, "a private setter must read as absent");
inline auto setid_l = SETTER_L(setId);
using SetId = decltype(setid_l);
static_assert(std::is_invocable_v<SetId, probe::Profile&>, "a public setter is seen");

// 3. setter_arg of an unsigned long parameter
static_assert(std::is_same_v<M::setter_arg<decltype(&probe::Profile::setTimeStop)>::type, unsigned long>,
              "setter_arg keeps the parameter's type");
static_assert(M::readable<unsigned long>::value, "an unsigned long is read as an integer");

// 4. pasting from a second token
#define CAMEL_SETTER(snake_, Camel_) SETTER_L(set##Camel_)
inline auto settimestop_l = CAMEL_SETTER(time_stop, TimeStop);
using SetTimeStop = decltype(settimestop_l);
static_assert(std::is_invocable_v<SetTimeStop, probe::Profile&>, "set##TimeStop finds setTimeStop");

// 5. each candidate detected on its own
inline auto s1_l = SETTER_L(set_x);
using S1 = decltype(s1_l);
inline auto s2_l = SETTER_L(setX);
using S2 = decltype(s2_l);
static_assert(std::is_invocable_v<S1, probe::TwoSetters&> && std::is_invocable_v<S2, probe::TwoSetters&>,
              "both setters are seen, so the two-setter case can be told");

int main()
{
    printf("E0 probe: private field absent, private setter absent, setter_arg(unsigned long) ok,\n"
           "          camel token pasted from a second macro argument, candidates detectable alone\n");
    return 0;
}
