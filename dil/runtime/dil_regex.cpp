// What every regexp goes through, compiled or built while running: finding a
// match, and a string's test/search/match/replace/split. See dil_regex.h.

#include "dil/runtime/dil_regex.h"
#include "dil/runtime/dil_unicode.h"

namespace dil {
namespace re {

bool same_canon(uint32_t c, uint32_t canonical, bool unicode)
{
    return c == canonical || canon(c, unicode) == canonical;
}

bool in_ranges(const Range* r, int count, uint32_t c, bool icase, bool unicode)
{
    // A class's ranges are sorted and apart (the parser's add_class()), so the
    // one that could hold x is found by halves: \p{L} is some 650 ranges and
    // \W under i a few thousand, every one of them tried for every character
    // before (review 2026-11-21b A1).
    auto in = [&](uint32_t x) {
        int lo = 0, hi = count;   // the first range starting past x
        while (lo < hi)
        {
            const int mid = lo + (hi - lo) / 2;
            if (r[mid].lo <= x)
                lo = mid + 1;
            else
                hi = mid;
        }
        return lo > 0 && x <= r[lo - 1].hi;
    };
    if (in(c))
        return true;
    if (!icase)
        return false;
    const uint32_t k = canon(c, unicode);
    return k != c && in(k);
}

namespace {

bool same_text(uint32_t x, uint32_t y, bool icase, bool unicode)
{
    return x == y || (icase && canon(x, unicode) == canon(y, unicode));
}

} // namespace

bool backref(const Ctx& c, int g, int& pos, bool icase, bool unicode)
{
    const int a = c.caps[2 * g], b = c.caps[2 * g + 1];
    if (a < 0 || b < 0)
        return true;
    const int len = b - a;
    if (pos + len > c.n)
        return false;
    for (int k = 0; k < len; ++k)
        if (!same_text(c.s[a + k], c.s[pos + k], icase, unicode))
            return false;
    pos += len;
    return true;
}

bool backref_back(const Ctx& c, int g, int& pos, bool icase, bool unicode)
{
    const int a = c.caps[2 * g], b = c.caps[2 * g + 1];
    if (a < 0 || b < 0)
        return true;
    const int len = b - a;
    if (pos - len < 0)
        return false;
    for (int k = 0; k < len; ++k)
        if (!same_text(c.s[a + k], c.s[pos - len + k], icase, unicode))
            return false;
    pos -= len;
    return true;
}

} // namespace re

std::string RegexMatch::group(const std::string& name) const
{
    if (names)
        for (size_t g = 0; g < names->size() && g < captures.size(); ++g)
            if ((*names)[g] == name)
                return captures[g];
    return std::string();
}

namespace {

// The subject as code points, and each one's byte offset (one more at the end).
struct Subject
{
    std::vector<uint32_t> cps;
    std::vector<size_t>   bytes;

    explicit Subject(const std::string& s)
    {
        cps.reserve(s.size());
        bytes.reserve(s.size() + 1);
        for (size_t i = 0; i < s.size();)
        {
            bytes.push_back(i);
            cps.push_back(uni::decode(s, i));
        }
        bytes.push_back(s.size());
    }
    int n() const { return (int)cps.size(); }
};

// The first match starting at `from` or later (or exactly there, when sticky,
// unless `scan`: split() ignores the sticky flag, as JavaScript's does).
// caps holds its groups; false when there is none.
bool find(const Regex& re, const Subject& sub, int from, std::vector<int>& caps, long& steps,
          bool scan = false)
{
    if (!re.valid || !re.fn)
        return false;
    caps.assign((size_t)(2 * re.groups), -1);
    re::Ctx c;
    c.s     = sub.cps.data();
    c.n     = sub.n();
    c.caps  = caps.data();
    c.prog  = re.prog.get();
    c.steps = steps;
    const int last = (re.bits & re::Sticky) && !scan ? from : sub.n();
    for (int start = from; start <= last; ++start)
    {
        for (int& v : caps)
            v = -1;
        c.start = start;
        if (re.fn(c))
        {
            // The budget is for one search: the next one -- replace(), split()
            // and matchAll() look again from here -- starts with all of it. A
            // budget shared by the whole loop gave up part-way through a long
            // input (1.6 MB of "ab  ") and left the rest as it was.
            steps = re::kStepBudget;
            return true;
        }
        if (c.steps < 0)
            break;
    }
    steps = c.steps;
    return false;
}

std::string group(const std::string& s, const Subject& sub, const std::vector<int>& caps, int g)
{
    const int a = caps[(size_t)(2 * g)], b = caps[(size_t)(2 * g + 1)];
    if (a < 0 || b < 0)
        return std::string();
    return s.substr(sub.bytes[(size_t)a], sub.bytes[(size_t)b] - sub.bytes[(size_t)a]);
}

// JavaScript's RegExpBuiltinExec: the first match, from lastIndex under g or y
// (and only there under y), with lastIndex moved past it -- or put back to 0 when
// there is none.
bool builtin_exec(const Regex& re, const Subject& sub, std::vector<int>& caps)
{
    const bool stateful = (re.bits & (re::Global | re::Sticky)) != 0;
    int        from     = 0;
    if (stateful)
    {
        int& li = re.last_index();
        if (li < 0)
            li = 0;
        if (li > sub.n())
        {
            li = 0;
            return false;
        }
        from = li;
    }
    long       steps = re::kStepBudget;
    const bool ok    = find(re, sub, from, caps, steps);
    if (stateful)
        re.last_index() = ok ? caps[1] : 0;
    return ok;
}

RegexMatch make_match(const Regex& re, const std::string& s, const Subject& sub,
                      const std::vector<int>& caps, bool found)
{
    RegexMatch m;
    m.input = s;
    m.names = re.names;
    m.captures.resize((size_t)(re.groups > 0 ? re.groups : 1));
    if (!found)
        return m;
    m.index = caps[0];
    for (int g = 0; g < re.groups; ++g)
        m.captures[(size_t)g] = group(s, sub, caps, g);
    return m;
}

// A replacement, with $1..$99, $<name>, $&, $`, $' and $$.
void expand(std::string& out, const std::string& with, const std::string& s, const Subject& sub,
            const std::vector<int>& caps, int groups, const std::vector<std::string>* names)
{
    for (size_t i = 0; i < with.size(); ++i)
    {
        if (with[i] != '$' || i + 1 >= with.size())
        {
            out += with[i];
            continue;
        }
        const char n = with[i + 1];
        if (n == '$')  { out += '$'; ++i; continue; }
        // $<name>: a named group's text; "" for a name the pattern does not
        // have. In a pattern that names no group it is the text as it is.
        if (n == '<' && names)
        {
            const size_t close = with.find('>', i + 2);
            if (close != std::string::npos)
            {
                const std::string name = with.substr(i + 2, close - i - 2);
                for (size_t g = 0; g < names->size() && (int)g < groups; ++g)
                    if ((*names)[g] == name)
                    {
                        out += group(s, sub, caps, (int)g);
                        break;
                    }
                i = close;
                continue;
            }
        }
        if (n == '&')  { out += group(s, sub, caps, 0); ++i; continue; }
        if (n == '`')  { out.append(s, 0, sub.bytes[(size_t)caps[0]]); ++i; continue; }
        if (n == '\'') { out.append(s, sub.bytes[(size_t)caps[1]], std::string::npos); ++i; continue; }
        if (n >= '0' && n <= '9')
        {
            // Two digits when they name a group, else one, else the text as it is.
            int g = n - '0';
            size_t used = 1;
            if (i + 2 < with.size() && with[i + 2] >= '0' && with[i + 2] <= '9')
            {
                const int two = g * 10 + (with[i + 2] - '0');
                if (two >= 1 && two < groups)
                {
                    g    = two;
                    used = 2;
                }
            }
            if (g >= 1 && g < groups)
            {
                out += group(s, sub, caps, g);
                i += used;
                continue;
            }
        }
        out += '$';
    }
}

} // namespace

Regex regex_compiled(const char* source, const char* flags, re::MatchFn fn, int groups,
                     uint8_t bits, const char* const* names)
{
    Regex r;
    r.source = source;
    r.flags  = flags;
    r.valid  = true;
    r.fn     = fn;
    r.groups = groups;
    r.bits   = bits;
    if (names)
        r.names = std::make_shared<const std::vector<std::string>>(names, names + groups);
    if (bits & (re::Global | re::Sticky))
        r.last = std::make_shared<int>(0);
    return r;
}

Regex regex_fresh(const Regex& re)
{
    Regex r = re;
    r.last  = std::make_shared<int>(0);
    return r;
}

bool regex_test(const Regex& re, const std::string& s)
{
    const Subject    sub(s);
    std::vector<int> caps;
    return builtin_exec(re, sub, caps);
}

RegexMatch regex_exec(const Regex& re, const std::string& s)
{
    const Subject    sub(s);
    std::vector<int> caps;
    const bool       found = builtin_exec(re, sub, caps);
    return make_match(re, s, sub, caps, found);
}

std::vector<RegexMatch> regex_match_all(const std::string& s, const Regex& re)
{
    std::vector<RegexMatch> out;
    if (!(re.bits & re::Global))
        return out;
    const Subject    sub(s);
    std::vector<int> caps;
    long             steps = re::kStepBudget;
    // A copy of the regexp is what JavaScript iterates: it starts where re's
    // lastIndex is, and re's own is left alone.
    int from = re.last ? *re.last : 0;
    if (from < 0)
        from = 0;
    while (from <= sub.n() && find(re, sub, from, caps, steps))
    {
        out.push_back(make_match(re, s, sub, caps, true));
        from = caps[1] > caps[0] ? caps[1] : caps[1] + 1;
    }
    return out;
}

int regex_search(const std::string& s, const Regex& re)
{
    // JavaScript searches from 0 and gives lastIndex back as it was.
    const Subject    sub(s);
    std::vector<int> caps;
    long             steps = re::kStepBudget;
    return find(re, sub, 0, caps, steps) ? caps[0] : -1;
}

std::vector<std::string> regex_match(const std::string& s, const Regex& re)
{
    const Subject            sub(s);
    std::vector<int>         caps;
    std::vector<std::string> out;
    long                     steps = re::kStepBudget;
    if (!(re.bits & re::Global))
    {
        if (builtin_exec(re, sub, caps))
            for (int g = 0; g < re.groups; ++g)
                out.push_back(group(s, sub, caps, g));
        return out;
    }
    for (int from = 0; from <= sub.n() && find(re, sub, from, caps, steps);)
    {
        out.push_back(group(s, sub, caps, 0));
        from = caps[1] > caps[0] ? caps[1] : caps[1] + 1;
    }
    if (re.last)
        *re.last = 0;   // the exec that found nothing more put it back
    return out;
}

std::string regex_replace(const std::string& s, const Regex& re, const std::string& with, bool all)
{
    const Subject    sub(s);
    std::vector<int> caps;
    std::string      out;
    long             steps = re::kStepBudget;
    const bool       g     = (re.bits & re::Global) != 0;
    all                    = all || g;
    int copied             = 0;   // code points of s already in out
    // One replacement is exec()'s match: under y it starts at lastIndex, and
    // moves it.
    if (!all)
    {
        if (builtin_exec(re, sub, caps))
        {
            out.append(s, 0, sub.bytes[(size_t)caps[0]]);
            expand(out, with, s, sub, caps, re.groups, re.names.get());
            out.append(s, sub.bytes[(size_t)caps[1]], std::string::npos);
            return out;
        }
        return s;
    }
    for (int from = 0; from <= sub.n() && find(re, sub, from, caps, steps);)
    {
        out.append(s, sub.bytes[(size_t)copied], sub.bytes[(size_t)caps[0]] - sub.bytes[(size_t)copied]);
        expand(out, with, s, sub, caps, re.groups, re.names.get());
        copied = caps[1];
        if (caps[1] > caps[0])
            from = caps[1];
        else
        {
            // An empty match: keep the character after it and move on.
            if (caps[1] < sub.n())
                out.append(s, sub.bytes[(size_t)caps[1]],
                           sub.bytes[(size_t)caps[1] + 1] - sub.bytes[(size_t)caps[1]]);
            copied = caps[1] + 1;
            from   = caps[1] + 1;
        }
    }
    if (copied <= sub.n())
        out.append(s, sub.bytes[(size_t)copied], std::string::npos);
    if (g && re.last)
        *re.last = 0;   // a global replace starts and ends at 0
    return out;
}

std::vector<std::string> regex_split(const std::string& s, const Regex& re, int limit)
{
    std::vector<std::string> out;
    if (limit == 0)
        return out;
    const size_t     most = limit < 0 ? (size_t)-1 : (size_t)limit;
    const Subject    sub(s);
    std::vector<int> caps;
    long             steps = re::kStepBudget;
    if (sub.n() == 0)
    {
        if (!find(re, sub, 0, caps, steps))
            out.push_back(s);
        return out;
    }
    // JavaScript's SplitMatcher loop: p is where the current piece starts, q
    // where the next match is looked for. A match ending where the piece
    // starts (an empty one there) splits nothing and moves q on by one.
    int p = 0, q = 0;
    while (q < sub.n())
    {
        if (!find(re, sub, q, caps, steps, true) || caps[0] >= sub.n())
            break;
        const int start = caps[0], e = caps[1];
        if (e == p)
        {
            q = start + 1;
            continue;
        }
        out.push_back(s.substr(sub.bytes[(size_t)p], sub.bytes[(size_t)start] - sub.bytes[(size_t)p]));
        if (out.size() >= most)
            return out;
        for (int g = 1; g < re.groups; ++g)
        {
            out.push_back(group(s, sub, caps, g));
            if (out.size() >= most)
                return out;
        }
        p = e;
        q = p;
    }
    out.push_back(s.substr(sub.bytes[(size_t)p]));
    return out;
}

} // namespace dil
