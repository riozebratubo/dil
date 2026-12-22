// Pass-2 fix probe (dilc review pass 2, 2026-10-18): the '%' empty-segment
// scheme, end to end over the real runtime (dil/runtime/dil_navigator.cpp +
// nav_parse_segment in dil_navigator.h). The builders and the matcher below
// are copied from what dilc now generates for diff_nav_empty_holes.nav
// (out-diff\nav-fixed\diff_nav_empty_holes.nav.cpp), so a pass here says the
// encoder and the decoder agree.
//
// Build (x64 developer prompt, or after vcvars64):
//   cl /nologo /std:c++17 /EHsc /W4 /Gy /O1 /I. ^
//      tests\regress\compiler-1018-p2\diff_nav_roundtrip_probe.cpp ^
//      dil\runtime\dil_navigator.cpp ^
//      /Febuild\p2fix-nav\diff_nav_roundtrip_probe.exe ^
//      /Fobuild\p2fix-nav\ /link /OPT:REF
#include "dil/runtime/dil_navigator.h"

#include <cstdio>
#include <string>
#include <vector>

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_nav.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_settings.h"
#include "dil/runtime/dil_window.h"

// Stubs for the frame-side runtime dil_navigator.cpp links against; the link
// helpers this probe drives never reach them.
namespace dil {
const Item* input::last_press_root() { return nullptr; }
void overlay::set_back_key(bool (*)(const Ctx&), int) {}
bool overlay::ask_screen_back_of(const Item*) { return false; }
void relayout(Item*) {}
void want_next_frame() {}
Instance* resolve(HandleRef) { return nullptr; }
void destroy(HandleRef) {}
int stack_index_of(void*, const Item*) { return -1; }
Item* stack_top(void*) { return nullptr; }
void stack_watch(void*, void (*)(void*)) {}
void stack_unwatch(void*) {}
Item* stack_leaving(void*) { return nullptr; }
bool stack_shown(void*) { return false; }
bool stack_back(void*, const Ctx&) { return false; }
void Popup::close() {}
WindowState& window_of(const Item*)
{
    static WindowState w{};
    return w;
}
std::string settings::get_string(const char*, const std::string& def) { return def; }
void settings::set_string(const char*, const std::string&) {}
} // namespace dil

static int fails = 0;
#define CHECK(cond)                                           \
    do                                                        \
    {                                                         \
        if (!(cond))                                          \
        {                                                     \
            ++fails;                                          \
            std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
        }                                                     \
    } while (0)

// routes Nav (diff_nav_empty_holes.nav):
//   route lead(x: string)            -> P path "{x}/end"
//   route pair(x: string, y: string) -> P path "a/{x}/{y}"
//   route book(t: string)            -> P path "book/{t}"
//   route settings()                 -> P path "settings"

// <route>Url(), as generated (LINKS "myapp:").
static std::string leadUrl(const std::string& x)
{
    std::string p_;
    {
        const std::string s_ = dil::nav_text(x);
        p_ += s_.empty() ? std::string("%") : s_;
    }
    p_ += '/';
    p_ += "end";
    return dil::nav_link("myapp:", p_);
}
static std::string pairUrl(const std::string& x, const std::string& y)
{
    std::string p_;
    p_ += "a";
    p_ += '/';
    {
        const std::string s_ = dil::nav_text(x);
        p_ += s_.empty() ? std::string("%") : s_;
    }
    p_ += '/';
    {
        const std::string s_ = dil::nav_text(y);
        p_ += s_.empty() ? std::string("%") : s_;
    }
    return dil::nav_link("myapp:", p_);
}
static std::string bookUrl(const std::string& t)
{
    std::string p_;
    p_ += "book";
    p_ += '/';
    {
        const std::string s_ = dil::nav_text(t);
        p_ += s_.empty() ? std::string("%") : s_;
    }
    return dil::nav_link("myapp:", p_);
}

// open(url), as generated: which route matched and its arguments.
struct Match
{
    std::string route;   // "" for no match
    std::string a0, a1;
};
static Match open_url(const std::string& url)
{
    Match m;
    static const char* const kLinks_[] = { "myapp:" };
    std::string rest_;
    if (!dil::nav_strip_link(url, kLinks_, 1, rest_))
        return m;
    std::vector<std::string> seg_;
    dil::nav_split(rest_, '/', seg_);
    // lead: "{x}/end"
    if (seg_.size() == 2 && seg_[1] == "end")
    {
        std::string a0_{};
        bool ok_ = true;
        ok_ = ok_ && dil::nav_parse_segment(seg_[0], a0_);
        if (ok_)
        {
            m.route = "lead";
            m.a0    = a0_;
            return m;
        }
    }
    // pair: "a/{x}/{y}"
    if (seg_.size() == 3 && seg_[0] == "a")
    {
        std::string a0_{};
        std::string a1_{};
        bool ok_ = true;
        ok_ = ok_ && dil::nav_parse_segment(seg_[1], a0_);
        ok_ = ok_ && dil::nav_parse_segment(seg_[2], a1_);
        if (ok_)
        {
            m.route = "pair";
            m.a0    = a0_;
            m.a1    = a1_;
            return m;
        }
    }
    // book: "book/{t}"
    if (seg_.size() == 2 && seg_[0] == "book")
    {
        std::string a0_{};
        bool ok_ = true;
        ok_ = ok_ && dil::nav_parse_segment(seg_[1], a0_);
        if (ok_)
        {
            m.route = "book";
            m.a0    = a0_;
            return m;
        }
    }
    // settings: "settings"
    if (seg_.size() == 1 && seg_[0] == "settings")
    {
        m.route = "settings";
        return m;
    }
    return m;
}

int main()
{
    // Empty FIRST segment (E8): "{x}/end" with x = "".
    CHECK(leadUrl("") == "myapp://%/end");
    Match m = open_url(leadUrl(""));
    CHECK(m.route == "lead" && m.a0 == "");

    // Double-empty tail: "a/{x}/{y}" with x = y = "".
    CHECK(pairUrl("", "") == "myapp://a/%/%");
    m = open_url(pairUrl("", ""));
    CHECK(m.route == "pair" && m.a0 == "" && m.a1 == "");

    // Mid-path empty beside a value.
    CHECK(pairUrl("", "q") == "myapp://a/%/q");
    m = open_url(pairUrl("", "q"));
    CHECK(m.route == "pair" && m.a0 == "" && m.a1 == "q");

    // Empty tail: "book/{t}" with t = "".
    CHECK(bookUrl("") == "myapp://book/%");
    m = open_url(bookUrl(""));
    CHECK(m.route == "book" && m.a0 == "");

    // The pass-1 regression: a plain trailing slash on a literal route still
    // opens it (the unconditional empty-segment append is gone).
    CHECK(open_url("myapp:settings/").route == "settings");
    CHECK(open_url("myapp://settings/").route == "settings");
    CHECK(open_url("myapp://settings").route == "settings");

    // A value that IS "%" goes hex-escaped and comes back itself.
    CHECK(bookUrl("%") == "myapp://book/%25");
    m = open_url(bookUrl("%"));
    CHECK(m.route == "book" && m.a0 == "%");

    // A value that is "/" never splits the path.
    CHECK(bookUrl("/") == "myapp://book/%2F");
    m = open_url(bookUrl("/"));
    CHECK(m.route == "book" && m.a0 == "/");

    // A plain trailing slash on a holed route is an absent segment, not an
    // empty value: the link for x = "" is book/%, not book/.
    CHECK(open_url("myapp://book/").route == "");

    // A bad escape still refuses the segment.
    CHECK(open_url("myapp://book/x%2").route == "");

    // Non-empty values are untouched by the scheme.
    CHECK(bookUrl("war and peace") == "myapp://book/war%20and%20peace");
    m = open_url(bookUrl("war and peace"));
    CHECK(m.route == "book" && m.a0 == "war and peace");

    if (fails == 0)
        std::printf("diff_nav_roundtrip_probe: all checks passed\n");
    return fails;
}
