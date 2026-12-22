// The public suffix list: which names are shared by strangers ("co.uk",
// "github.io") and so may not be given a cookie meant for one site.
//
// Mozilla's list, compiled in: tests/net-http/gen-psl.py turns
// dil/net/psl/public_suffix_list.dat into dil_net_psl_data.inc -- every rule
// in its ASCII spelling, sorted, one per line, raw-DEFLATEd -- and this file
// inflates it with dil::inflate() (the runtime's, under the PNG decoder) the
// first time anything asks, then binary-searches the lines.
//
// Its own translation unit, named only from the cookie jar, so an app without
// cookies carries neither the table nor this.
//
// The algorithm is the list's own (publicsuffix.org/list): a name's suffix is
// the longest rule it matches, where "*.x" matches any one label before x and
// "!y.x" is an exception that makes the suffix "x"; no rule at all means the
// last label. The ICANN and PRIVATE sections are applied alike, as browsers do
// for cookies.

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_inflate.h"

#include <string.h>

#include <algorithm>
#include <mutex>
#include <string>
#include <vector>

namespace dil {
namespace net {
namespace cookies {

namespace {

#include "dil/net/dil_net_psl_data.inc"

struct Table
{
    std::vector<uint8_t>     text;
    std::vector<const char*> starts;   // one per rule, in sorted order
    std::vector<uint32_t>    lengths;
    bool                     tried = false;
    bool                     ready = false;
};

// Namespace scope and a mutex rather than a local static: the build has
// -fno-threadsafe-statics, and the cookie jar asks from pool workers.
Table      g_table;
std::mutex g_table_lock;

const Table* table()
{
    std::lock_guard<std::mutex> lock(g_table_lock);
    if (!g_table.tried)
    {
        g_table.tried = true;
        if (dil::inflate(kPslDeflated, sizeof kPslDeflated, g_table.text, kPslTextSize, kPslTextSize + 1) &&
            g_table.text.size() == kPslTextSize)
        {
            g_table.starts.reserve(kPslRules);
            g_table.lengths.reserve(kPslRules);
            const char* const base = (const char*)g_table.text.data();
            size_t            from = 0;
            for (size_t i = 0; i <= g_table.text.size(); ++i)
            {
                if (i == g_table.text.size() || base[i] == '\n')
                {
                    if (i > from)
                    {
                        g_table.starts.push_back(base + from);
                        g_table.lengths.push_back((uint32_t)(i - from));
                    }
                    from = i + 1;
                }
            }
            g_table.ready = g_table.starts.size() == kPslRules;
        }
    }
    return g_table.ready ? &g_table : nullptr;
}

// Is this exact rule in the list? The lines are sorted bytewise, which is what
// gen-psl.py's sorted() does to ASCII.
bool has_rule(const Table& t, const char* s, size_t n)
{
    size_t lo = 0, hi = t.starts.size();
    while (lo < hi)
    {
        const size_t mid = lo + (hi - lo) / 2;
        const size_t m   = t.lengths[mid];
        int          c   = memcmp(t.starts[mid], s, m < n ? m : n);
        if (c == 0)
            c = m < n ? -1 : m > n ? 1 : 0;
        if (c == 0)
            return true;
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid;
    }
    return false;
}

bool has_rule(const Table& t, const std::string& s) { return has_rule(t, s.data(), s.size()); }

// Lower case, no trailing dot; empty for anything that is not a host name --
// a leading dot, an empty label, or an address.
std::string normalised(const std::string& host)
{
    std::string h = host;
    for (char& c : h)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    if (!h.empty() && h.back() == '.')
        h.pop_back();
    if (h.empty() || h[0] == '.' || h.find("..") != std::string::npos)
        return std::string();
    if (h.find(':') != std::string::npos || h[0] == '[')
        return std::string();
    return h;
}

// How many of the name's last labels are its public suffix, and how many
// labels it has. 0 for a name that is not one.
int suffix_labels(const std::string& h, int& labels)
{
    // The start of each label, from the left.
    std::vector<size_t> at;
    at.push_back(0);
    for (size_t i = 0; i < h.size(); ++i)
        if (h[i] == '.')
            at.push_back(i + 1);
    labels = (int)at.size();

    const Table* t = table();
    if (!t)
        return 1;   // no list: the default rule, which is what curl falls back to

    int best = 0;
    for (int n = 1; n <= labels; ++n)
    {
        const size_t      from = at[(size_t)(labels - n)];
        const std::string s    = h.substr(from);

        // An exception wins over everything, and means "one label less".
        if (has_rule(*t, "!" + s))
            return n - 1;
        if (has_rule(*t, s))
            best = n;
        else if (n >= 2)
        {
            // "*.x" matches this name's last n labels when x is the last n-1.
            const std::string parent = h.substr(at[(size_t)(labels - n + 1)]);
            if (has_rule(*t, "*." + parent))
                best = n;
        }
    }
    return best > 0 ? best : 1;   // the default rule is "*"
}

} // namespace

std::string public_suffix(const std::string& host)
{
    const std::string h = normalised(host);
    if (h.empty())
        return std::string();
    int       labels = 0;
    const int n      = suffix_labels(h, labels);
    size_t    from   = h.size();
    for (int seen = 0; from > 0; --from)
        if (h[from - 1] == '.' && ++seen == n)
            break;
    return h.substr(from);
}

std::string registrable_domain(const std::string& host)
{
    const std::string h = normalised(host);
    if (h.empty())
        return std::string();
    int       labels = 0;
    const int n      = suffix_labels(h, labels);
    if (labels <= n)
        return std::string();   // the name is a suffix: nobody's own
    size_t from = h.size();
    for (int seen = 0; from > 0; --from)
        if (h[from - 1] == '.' && ++seen == n + 1)
            break;
    return h.substr(from);
}

bool is_public_suffix(const std::string& domain)
{
    const std::string h = normalised(domain);
    if (h.empty())
        return false;
    int labels = 0;
    return suffix_labels(h, labels) >= labels;
}

} // namespace cookies
} // namespace net
} // namespace dil
