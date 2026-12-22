// Regular expressions for DIL: the `regexp` value, what a string does with one,
// and the pieces dilc's compiled patterns are made of.
//
// A pattern comes in one of two ways:
//
//   - written literally in a .dil (`/[0-9]+/g`, or `RegExp("...", "g")` with
//     both arguments literal): dilc parses it and writes a C++ function that
//     matches exactly that pattern. The device carries no parser for it.
//   - built while running (`RegExp(field.text, "i")`): parsed on the device by
//     dil_regex_parse.cpp and run by dil_regex_run.cpp's interpreter. Only an
//     app built with the REGEX keyword links those, and dilc refuses such a
//     call in one that is not.
//
// Both are the same backtracking machine over code points, in JavaScript's
// syntax, so they answer alike. A lookbehind is matched backwards, as V8 matches
// one: its body's instructions read the character before the position and move
// left (the *B ops), so any pattern may sit inside one.
//
// \p{...} needs Unicode's property tables (dil_regex_props.cpp). dilc links
// them, so a literal pattern carries only the ranges it names; a pattern built
// while running takes \p only in an app that also says REGEX_UNICODE.
//
// dil_regex.cpp holds test/search/match/replace/split, which every regexp goes
// through; it is linked only by an app that uses a regexp at all.

#pragma once

#include "dil/runtime/dil_unicode.h"

#include <stdint.h>

#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace re {

// Flags, from the letters after the closing '/'.
enum : uint8_t
{
    Global    = 1,    // g: match, replace and split take every match
    IgnoreCase = 2,   // i: by Unicode's simple case folding
    Multiline = 4,    // m: ^ and $ also match at line ends
    DotAll    = 8,    // s: '.' also matches a line end
    Unicode   = 16,   // u: accepted; DIL always matches code points
    Sticky    = 32,   // y: a match must start where the search does
};

// One instruction of the backtracking machine.
enum class Op : uint8_t
{
    Char,       // a: the code point (folded under IgnoreCase)
    Any,        // '.': anything but a line end, or anything under DotAll
    Class,      // a: the class index; neg: negated
    Split,      // try a, and on failure b
    Jmp,        // a
    Save,       // a: capture slot (2 * group, 2 * group + 1)
    Bol,        // ^
    Eol,        // $
    WordB,      // \b, or \B when neg
    BackRef,    // a: the group
    Mark,       // a: loop register; remembers where a pass of the loop started
    Progress,   // a: loop register; fails when the pass matched nothing
    Look,       // a: the pc after the matching LookEnd; neg: (?!...) or (?<!...)
    LookEnd,
    Match,
    // Inside a lookbehind: the same tests on the character before the
    // position, which then moves left.
    CharB,      // as Char
    AnyB,       // as Any
    ClassB,     // as Class
    BackRefB,   // as BackRef: the group's text ending at the position
    // A repetition's next pass begins: capture slots [a, b) -- the groups
    // inside the repeated atom -- are unset again, as ECMAScript's
    // RepeatMatcher clears them (/((a)|b)+/ on "ab" leaves group 2 unset).
    Reset,
};

struct Inst
{
    Op      op  = Op::Match;
    bool    neg = false;
    int32_t a   = 0;
    int32_t b   = 0;
};

struct Range
{
    uint32_t lo, hi;
};

struct Program
{
    std::vector<Inst>               code;
    std::vector<std::vector<Range>> classes;
    int                             groups = 1;   // group 0 is the whole match
    int                             regs   = 0;   // loop registers
    uint8_t                         flags  = 0;
    std::vector<std::string>        names;        // per group, "" when unnamed; empty when none is
};

// \p{name} or \p{name=value}: appends the property's ranges, or says why the
// name is none. Set by dil_regex_props.cpp when it is linked (dilc, and an app
// built with REGEX_UNICODE); null otherwise, and the parser then refuses \p.
using PropertyFn = bool (*)(const std::string& name, const std::string& value,
                            std::vector<Range>& out, std::string& error);
extern PropertyFn g_property;
// Sets g_property, from a program that links dil_regex_props.cpp through a
// static library (dilc), where the object's own initializer may be dropped.
void link_properties();

// Parses `pattern` (UTF-8, JavaScript syntax) with `flags` ("gimsuy"). On
// failure returns false and says why in `error`. dilc and the REGEX runtime
// both call this, so a literal and a pattern built while running mean the same.
bool parse(const std::string& pattern, const std::string& flags, Program& out,
           std::string& error);

// Parses just the flags; false on a letter that is none, or one given twice.
bool parse_flags(const std::string& flags, uint8_t& out, std::string& error);

// What a matcher runs against: the subject as code points, where to start,
// and where the captures go (2 * groups ints, -1 for unset).
struct Ctx
{
    const uint32_t* s     = nullptr;
    int             n     = 0;
    int             start = 0;
    int*            caps  = nullptr;
    const Program*  prog  = nullptr;   // the interpreter's; a compiled matcher has none
    long            steps = 0;         // what is left of the step budget
};

// A matcher: tries a match starting exactly at c.start. On success the whole
// match is caps[0]..caps[1].
using MatchFn = bool (*)(Ctx& c);

// The interpreter, in dil_regex_run.cpp (REGEX only).
bool interpret(Ctx& c);

// A match that runs longer than this many steps is given up as no match:
// what keeps a pattern such as (a+)+b from freezing the frame on a long input.
constexpr long kStepBudget = 4000000;

// The backtracking stack a compiled matcher and the interpreter share.
struct Frame
{
    int32_t kind;    // 0: a branch to (pc, pos); 1: restore caps[i]; 2: restore regs[i]
    int32_t pc;      // or i
    int32_t pos;     // or the old value
};

// What a pass of the machine undoes as it backs up: a branch to resume, a
// capture to put back, or a loop register to put back.
struct Backtrack
{
    int*               caps;
    int*               regs;
    std::vector<Frame> st;

    Backtrack(int* c, int* r) : caps(c), regs(r) {}

    void branch(int pc, int pos) { st.push_back(Frame{ 0, pc, pos }); }
    void save(int i, int pos)
    {
        st.push_back(Frame{ 1, i, caps[i] });
        caps[i] = pos;
    }
    // caps[i] was `old` before something this stack did not record changed
    // it -- a lookaround's own pass: backing up past here puts it back.
    void keep(int i, int old) { st.push_back(Frame{ 1, i, old }); }
    void mark(int r, int pos)
    {
        st.push_back(Frame{ 2, r, regs[r] });
        regs[r] = pos;
    }
    // Backs up to the last branch: false when there is none left.
    bool fail(int& pc, int& pos)
    {
        while (!st.empty())
        {
            const Frame f = st.back();
            st.pop_back();
            if (f.kind == 1)
                caps[f.pc] = f.pos;
            else if (f.kind == 2)
                regs[f.pc] = f.pos;
            else
            {
                pc  = f.pc;
                pos = f.pos;
                return true;
            }
        }
        return false;
    }
};

// A back reference to group `g` at `pos`: advances pos past it, or false.
// A group that took no part matches the empty string, as in JavaScript.
// Under the i flag the two texts compare by canon() (`unicode`: the u flag).
bool backref(const Ctx& c, int g, int& pos, bool icase, bool unicode = false);
// ...inside a lookbehind: the group's text ending at `pos`, which moves left.
bool backref_back(const Ctx& c, int g, int& pos, bool icase, bool unicode = false);

// ^ and $ and \b at `pos`.
inline bool at_bol(const Ctx& c, int pos, bool multiline);
inline bool at_eol(const Ctx& c, int pos, bool multiline);
// `iu`: the pattern has both the i and the u flag, under which JavaScript's
// word characters take in U+017F and U+212A too (their folds are 's' and 'k').
inline bool at_word_boundary(const Ctx& c, int pos, bool iu = false);

// JavaScript's \w, \d and \s, and a line end, as the compiled code tests them.
inline bool word(uint32_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '_';
}
inline bool word(uint32_t c, bool iu)
{
    return word(c) || (iu && (c == 0x017F || c == 0x212A));
}
inline bool line_end(uint32_t c)
{
    return c == '\n' || c == '\r' || c == 0x2028 || c == 0x2029;
}
inline bool at_bol(const Ctx& c, int pos, bool multiline)
{
    return pos == 0 || (multiline && line_end(c.s[pos - 1]));
}
inline bool at_eol(const Ctx& c, int pos, bool multiline)
{
    return pos == c.n || (multiline && line_end(c.s[pos]));
}
inline bool at_word_boundary(const Ctx& c, int pos, bool iu)
{
    const bool before = pos > 0 && word(c.s[pos - 1], iu);
    const bool after  = pos < c.n && word(c.s[pos], iu);
    return before != after;
}

// JavaScript's Canonicalize: what a character is compared as under the i flag.
// With u, its simple case folding. Without, its upper case -- unless that is
// several characters (U+00DF), or ASCII from a character that is not (U+017F
// 's', U+0131 'I'), or the character is past the BMP (JavaScript compares those
// a UTF-16 unit at a time, and a surrogate has no case): then itself. So /s/i
// does not match U+017F, /k/i not U+212A, /ß/i not U+1E9E; with u they do.
// Inline: dilc links the parser and not dil_regex.cpp, an app's compiled
// regexps the other way round, and both close classes and compare by it.
inline uint32_t canon(uint32_t c, bool unicode)
{
    if (unicode)
        return uni::fold(c);
    if (c < 0x80)
        return c >= 'a' && c <= 'z' ? c - 32 : c;
    if (c > 0xFFFF || uni::upper_expands(c))
        return c;
    const uint32_t u = uni::simple_upper(c);
    return u < 0x80 ? c : u;
}

// The case-insensitive tests: a character against a canonical one, and a
// class's ranges against a character. A class compiled under i is closed over
// canon() when it is made (closed_class()), so the test is the character or its
// canonical form being in it -- JavaScript's "some member has the same canon".
bool same_canon(uint32_t c, uint32_t canonical, bool unicode);
bool in_ranges(const Range* r, int count, uint32_t c, bool icase, bool unicode);

} // namespace re

// The `regexp` value. Copying one shares its program -- and its lastIndex, as
// JavaScript's regexp is one object however many names it has.
struct Regex
{
    std::string source;   // the pattern as written
    std::string flags;    // the flag letters as written
    bool        valid = false;
    std::string error;    // why it is not valid

    re::MatchFn                                     fn     = nullptr;
    std::shared_ptr<const re::Program>              prog;             // the interpreter's
    int                                             groups = 1;
    uint8_t                                         bits   = 0;       // re::Global...
    std::shared_ptr<const std::vector<std::string>> names;            // per group; null when none is named

    // JavaScript's lastIndex: where test() and exec() start under g or y, moved
    // by them. Made with the value when it has g or y (so its copies share it);
    // otherwise on first use, since nothing reads it then but the app.
    mutable std::shared_ptr<int> last;
    int& last_index() const
    {
        if (!last)
            last = std::make_shared<int>(0);
        return *last;
    }
};

// What exec() and matchAll() give: JavaScript's match array, typed. `index` is
// where the match starts in code points, -1 for none; `captures` is the match
// and each group ("" for one that took no part), as `m[0]`, `m[1]`... read it.
struct RegexMatch
{
    int                                             index = -1;
    std::string                                     input;
    std::vector<std::string>                        captures;
    std::shared_ptr<const std::vector<std::string>> names;

    explicit operator bool() const { return index >= 0; }
    // A group by its name: "" when the pattern names none so.
    std::string group(const std::string& name) const;
};

inline bool operator==(const RegexMatch& a, const RegexMatch& b)
{
    return a.index == b.index && a.input == b.input && a.captures == b.captures;
}
inline bool operator!=(const RegexMatch& a, const RegexMatch& b)
{
    return !(a == b);
}

inline bool operator==(const Regex& a, const Regex& b)
{
    return a.source == b.source && a.flags == b.flags;
}
inline bool operator!=(const Regex& a, const Regex& b)
{
    return !(a == b);
}

// A compiled literal's regexp: what dilc writes for `/.../flags`. `names` is the
// groups' names ("" for an unnamed one), or null when the pattern names none.
Regex regex_compiled(const char* source, const char* flags, re::MatchFn fn, int groups,
                     uint8_t bits, const char* const* names = nullptr);

// A literal with g or y, evaluated: JavaScript makes a new regexp object each
// time, so its lastIndex starts at 0 -- a copy of the compiled value with a
// lastIndex of its own.
Regex regex_fresh(const Regex& re);

// RegExp(pattern, flags) built while running (dil_regex_run.cpp, REGEX only).
Regex regex_runtime(const std::string& pattern, const std::string& flags);

// re.test(s): whether it matches anywhere -- from lastIndex, and moving it,
// under g or y.
bool regex_test(const Regex& re, const std::string& s);

// re.exec(s): the first match (from lastIndex under g or y, moving it), or one
// whose index is -1.
RegexMatch regex_exec(const Regex& re, const std::string& s);

// s.matchAll(re): every match, each with its groups. JavaScript refuses a regexp
// without g; here that is an empty list. re's lastIndex is not moved.
std::vector<RegexMatch> regex_match_all(const std::string& s, const Regex& re);

// s.search(re): where the first match starts, in code points, or -1.
int regex_search(const std::string& s, const Regex& re);

// s.match(re): without g, the match and its groups ("" for a group that took
// no part) -- exec()'s, so y starts at lastIndex; with g, every match.
// Nothing matched is an empty list.
std::vector<std::string> regex_match(const std::string& s, const Regex& re);

// s.replace(re, with): the first match, or every one under g, replaced by
// `with`, which takes $1..$99, $<name>, $&, $`, $' and $$. replaceAll() takes
// every match whatever the flags.
std::string regex_replace(const std::string& s, const Regex& re, const std::string& with,
                          bool all);

// s.split(re, limit): split at every match, with the groups of each match
// between the pieces, as JavaScript does.
std::vector<std::string> regex_split(const std::string& s, const Regex& re, int limit = -1);

} // namespace dil
