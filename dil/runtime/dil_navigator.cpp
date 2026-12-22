// DIL - a Navigator's back stack, links and persisted lines. See dil_navigator.h.
#include "dil/runtime/dil_navigator.h"

#include <stdio.h>
#include <algorithm>
#include <stdlib.h>
#include <string.h>

#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_nav.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_window.h"
#include "dil/runtime/dil_settings.h"

namespace dil {

//-----------------------------------------------------------------------------
// Links and persisted lines
//-----------------------------------------------------------------------------

namespace {

char lower(char c)
{
    return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
}

// `s` starts with the link prefix `p`: ignoring case through its scheme and
// host, which are case-blind, and exactly from the path on, which is not
// ("https://host/App" is not "https://host/app"; review 2026-11-22b). A
// prefix that is only a scheme ("myapp:") is case-blind throughout.
bool starts_link(const std::string& s, const char* p)
{
    size_t blind = strlen(p);
    if (const char* sep = strstr(p, "://"))
        if (const char* slash = strchr(sep + 3, '/'))
            blind = (size_t)(slash - p);
    for (size_t i = 0; p[i]; ++i)
    {
        if (i >= s.size())
            return false;
        if (i < blind ? lower(s[i]) != lower(p[i]) : s[i] != p[i])
            return false;
    }
    return true;
}

// "myapp:" or "https:" at the front: letters, digits, + - . then ':'.
bool has_scheme(const std::string& s)
{
    for (size_t i = 0; i < s.size(); ++i)
    {
        const char c = s[i];
        if (c == ':')
            return i > 0;
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (i > 0 && ((c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.'));
        if (!ok)
            return false;
    }
    return false;
}

void trim_slashes(std::string& s)
{
    size_t a = 0, b = s.size();
    while (a < b && s[a] == '/')
        ++a;
    while (b > a && s[b - 1] == '/')
        --b;
    s = s.substr(a, b - a);
}

int hex_digit(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

} // namespace

bool nav_strip_link(const std::string& url, const char* const* prefixes, int n, std::string& rest)
{
    std::string u = url;
    const size_t cut = u.find_first_of("?#");
    if (cut != std::string::npos)
        u.erase(cut);

    for (int i = 0; i < n; ++i)
    {
        const char*  p   = prefixes[i];
        const size_t len = strlen(p);
        if (len == 0 || !starts_link(u, p))
            continue;
        if (p[len - 1] == ':')
        {
            // A scheme of the app's own: what follows, past an optional "//".
            std::string r = u.substr(len);
            if (r.compare(0, 2, "//") == 0)
                r.erase(0, 2);
            trim_slashes(r);
            rest = r;
            return true;
        }
        // https://host/prefix: the next character ends the prefix or is a '/'.
        if (u.size() > len && u[len] != '/' && p[len - 1] != '/')
            continue;
        std::string r = u.substr(len);
        trim_slashes(r);
        rest = r;
        return true;
    }
    if (has_scheme(u))
        return false;
    trim_slashes(u);
    rest = u;
    return true;
}

void nav_split(const std::string& path, char sep, std::vector<std::string>& out)
{
    out.clear();
    size_t at = 0;
    for (;;)
    {
        const size_t next = path.find(sep, at);
        if (next == std::string::npos)
        {
            out.push_back(path.substr(at));
            return;
        }
        out.push_back(path.substr(at, next - at));
        at = next + 1;
    }
}

bool nav_parse(const std::string& s, int& v)
{
    if (s.empty() || s.size() > 11)
        return false;
    size_t i   = 0;
    bool   neg = false;
    // A sign either way, as a real takes one (plain_real): "+5" read as a
    // real and failed as an int (review 2026-11-22b).
    if (s[0] == '-' || s[0] == '+')
    {
        neg = s[0] == '-';
        i   = 1;
    }
    if (i == s.size())
        return false;
    long long n = 0;
    for (; i < s.size(); ++i)
    {
        if (s[i] < '0' || s[i] > '9')
            return false;
        n = n * 10 + (s[i] - '0');
    }
    if (neg)
        n = -n;
    if (n < -2147483648LL || n > 2147483647LL)
        return false;
    v = (int)n;
    return true;
}

namespace {

// A real as a link or a persisted line writes it, read strictly: an optional
// sign, digits with an optional fraction, an optional exponent -- and finite.
// strtod alone took "nan", "inf", hex and leading spaces, so a deep link from
// outside could hand a page NaN (review 2026-11-02g).
bool plain_real(const std::string& s, double& out)
{
    size_t i = 0;
    if (i < s.size() && (s[i] == '-' || s[i] == '+'))
        ++i;
    size_t digits = 0;
    while (i < s.size() && s[i] >= '0' && s[i] <= '9')
        ++i, ++digits;
    if (i < s.size() && s[i] == '.')
    {
        ++i;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            ++i, ++digits;
    }
    if (digits == 0)
        return false;
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E'))
    {
        ++i;
        if (i < s.size() && (s[i] == '-' || s[i] == '+'))
            ++i;
        size_t exp = 0;
        while (i < s.size() && s[i] >= '0' && s[i] <= '9')
            ++i, ++exp;
        if (exp == 0)
            return false;
    }
    if (i != s.size())
        return false;
    const double d = strtod(s.c_str(), nullptr);
    if (!(d - d == 0.0))   // inf or nan: out of range
        return false;
    out = d;
    return true;
}

} // namespace

bool nav_parse(const std::string& s, float& v)
{
    double d = 0.0;
    if (!plain_real(s, d) || d > 3.4028234663852886e38 || d < -3.4028234663852886e38)
        return false;
    v = (float)d;
    return true;
}

bool nav_parse(const std::string& s, double& v)
{
    return plain_real(s, v);
}

bool nav_parse(const std::string& s, bool& v)
{
    if (s == "true" || s == "1")
    {
        v = true;
        return true;
    }
    if (s == "false" || s == "0")
    {
        v = false;
        return true;
    }
    return false;
}

bool nav_parse(const std::string& s, Color& v)
{
    std::string h = s;
    if (h.size() > 3 && h.compare(0, 3, "%23") == 0)
        h.erase(0, 3);
    else if (!h.empty() && h[0] == '#')
        h.erase(0, 1);
    if (h.size() != 6 && h.size() != 8)
        return false;
    uint32_t x = 0;
    for (char c : h)
    {
        const int d = hex_digit(c);
        if (d < 0)
            return false;
        x = (x << 4) | (uint32_t)d;
    }
    const uint32_t rgba = h.size() == 6 ? (x << 8) | 0xFFu : x;
    v = Color::rgba((uint8_t)(rgba >> 24), (uint8_t)(rgba >> 16), (uint8_t)(rgba >> 8), (uint8_t)rgba);
    return true;
}

bool nav_parse(const std::string& s, std::string& v)
{
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] != '%')
        {
            out += s[i];
            continue;
        }
        if (i + 2 >= s.size())
            return false;   // a '%' needs two hex digits after it
        const int a = hex_digit(s[i + 1]);
        const int b = hex_digit(s[i + 2]);
        if (a < 0 || b < 0)
            return false;
        out += (char)(a * 16 + b);
        i += 2;
    }
    v = out;
    return true;
}

bool nav_parse(const std::string& s, std::vector<int>& v)
{
    v.clear();
    if (s.empty())
        return true;
    std::vector<std::string> parts;
    nav_split(s, ',', parts);
    for (const std::string& p : parts)
    {
        int x = 0;
        if (!nav_parse(p, x))
            return false;
        v.push_back(x);
    }
    return true;
}

bool nav_parse(const std::string& s, std::vector<std::string>& v)
{
    v.clear();
    if (s.empty())
        return true;
    std::vector<std::string> parts;
    nav_split(s, ',', parts);
    for (const std::string& p : parts)
    {
        // A bare '%' stands for an empty element (nav_text writes it): ""
        // alone had to mean the empty LIST, so {""} round-tripped to {}
        // (dilc review 2026-10-18). A real '%' is always hex-escaped.
        if (p == "%")
        {
            v.push_back(std::string());
            continue;
        }
        std::string x;
        if (!nav_parse(p, x))
            return false;
        v.push_back(x);
    }
    return true;
}

std::string nav_text(int v)
{
    return std::to_string(v);
}

std::string nav_text(float v)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%.9g", (double)v);
    return buf;
}

// The fewest digits that read back as the same double.
std::string nav_text(double v)
{
    char buf[40];
    for (int digits = 15; digits <= 17; ++digits)
    {
        snprintf(buf, sizeof buf, "%.*g", digits, v);
        if (strtod(buf, nullptr) == v)
            break;
    }
    return buf;
}

std::string nav_text(bool v)
{
    return v ? "true" : "false";
}

std::string nav_text(Color v)
{
    const uint32_t p = v.u32();   // 0xAABBGGRR
    char buf[16];
    snprintf(buf, sizeof buf, "%02x%02x%02x%02x", (unsigned)(p & 0xFF), (unsigned)((p >> 8) & 0xFF),
             (unsigned)((p >> 16) & 0xFF), (unsigned)(p >> 24));
    return buf;
}

std::string nav_text(const std::string& v)
{
    static const char kHex[] = "0123456789ABCDEF";
    std::string out;
    out.reserve(v.size());
    for (unsigned char c : v)
    {
        const bool plain = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
                           c == '-' || c == '.' || c == '_' || c == '~';
        if (plain)
        {
            out += (char)c;
        }
        else
        {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 15];
        }
    }
    return out;
}

std::string nav_text(const std::vector<int>& v)
{
    std::string out;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (i)
            out += ',';
        out += std::to_string(v[i]);
    }
    return out;
}

std::string nav_text(const std::vector<std::string>& v)
{
    std::string out;
    for (size_t i = 0; i < v.size(); ++i)
    {
        if (i)
            out += ',';
        // An empty element as a bare '%' (see nav_parse above).
        out += v[i].empty() ? std::string("%") : nav_text(v[i]);
    }
    return out;
}

std::string nav_link(const char* prefix, const std::string& path)
{
    if (!prefix || !*prefix)
        return path;
    const size_t len = strlen(prefix);
    if (prefix[len - 1] == ':')
        return std::string(prefix) + "//" + path;
    if (prefix[len - 1] == '/')
        return std::string(prefix) + path;
    return std::string(prefix) + "/" + path;
}


//-----------------------------------------------------------------------------
// A path's query part
//-----------------------------------------------------------------------------

void nav_query_of(const std::string& url, NavQueryItems& out)
{
    out.clear();
    const size_t q = url.find('?');
    if (q == std::string::npos)
        return;
    size_t end = url.find('#', q);
    if (end == std::string::npos)
        end = url.size();
    const std::string body = url.substr(q + 1, end - q - 1);
    std::vector<std::string> items;
    nav_split(body, '&', items);
    for (const std::string& it : items)
    {
        if (it.empty())
            continue;
        const size_t eq  = it.find('=');
        std::string  key = eq == std::string::npos ? it : it.substr(0, eq);
        std::string  dk;
        if (!nav_parse(key, dk))
            dk = key;
        out.push_back({ dk, eq == std::string::npos ? std::string() : it.substr(eq + 1) });
    }
}

std::string nav_query_key(const std::string& key)
{
    // A key keeps its dots (a struct's fields); the rest is a string's encoding.
    std::string o;
    size_t      a = 0;
    while (a <= key.size())
    {
        size_t dot = key.find('.', a);
        if (dot == std::string::npos)
            dot = key.size();
        if (a)
            o += '.';
        o += nav_text(key.substr(a, dot - a));
        a = dot + 1;
        if (dot == key.size())
            break;
    }
    return o;
}

//-----------------------------------------------------------------------------
// The Navigator
//-----------------------------------------------------------------------------

namespace {

struct Entry
{
    int         route = 0;
    Item*       page  = nullptr;
    int         k     = 0;          // which managed stack it is on
    HandleRef   made;               // the page's handle when the Navigator created it
    std::string line;               // its persisted form
    Popup*      popup = nullptr;    // a popup route's (k is -1): open while it is up
};

struct Nav
{
    void*              owner = nullptr;
    void             (*poke)(void*) = nullptr;
    const char*        table = "";
    std::vector<void*> stacks;
    bool               persist = false;
    bool               ready   = false;
    void             (*publish)(int, int) = nullptr;
    std::vector<Entry> entries;   // oldest first
    int                current = -1;
    int                depth   = -1;
    std::string        saved;     // what was persisted last, to write only a change
    const Item*        item = nullptr;   // where it is written: its window
};

// The windows Nav.in(window) has named: each its token, a number never given
// out twice. Kept by the window's root, which a window made later can be put
// at once one is gone: so a window that has gone is forgotten (the next time
// one is named), and a token for it -- a route held until its stacks are
// built -- serves no window rather than whichever came to live where it was.
// It was the root's index in a list that only grew.
struct WindowToken
{
    int         token;
    const Item* root;
};
std::vector<WindowToken>& window_tokens()
{
    static std::vector<WindowToken> v;
    return v;
}
int g_next_window_token = 0;

bool window_root_live(const Item* root)
{
    if (root == main_window().root)
        return true;
    for (int i = 0; const WindowState* w = window_at(i); ++i)
        if (w->root == root)
            return true;
    return false;
}

std::vector<Nav>& navs()
{
    static std::vector<Nav> v;
    return v;
}

Nav* find_nav(void* owner)
{
    for (Nav& n : navs())
        if (n.owner == owner)
            return &n;
    return nullptr;
}

Nav& nav_for(void* owner)
{
    if (Nav* n = find_nav(owner))
        return *n;
    navs().push_back(Nav{});
    navs().back().owner = owner;
    return navs().back();
}

// Every StackView change reaches each Navigator's control, which runs
// navigator_changed() in its handler -- inside the frame, with a Ctx.
void heard(void* owner)
{
    if (Nav* n = find_nav(owner))
        if (n->poke)
            n->poke(owner);
}

std::string state_key(const Nav& n)
{
    return std::string("dil.nav.") + n.table;
}

#if defined(__ANDROID__)
// Android keeps a persisting Navigator's text in the activity's saved state:
// a task the system killed comes back where it was; one the user swiped away
// starts fresh. One block per table: "@Nav\n<lines>\n".
std::string save_all()
{
    std::string out;
    for (const Nav& n : navs())
        if (n.persist && n.ready)
        {
            out += '@';
            out += n.table;
            out += '\n';
            out += n.saved;
            if (!n.saved.empty() && n.saved.back() != '\n')
                out += '\n';
        }
    return out;
}

std::string restored_for(const char* table)
{
    std::vector<std::string> lines;
    nav_split(settings::restored_state(), '\n', lines);
    const std::string head = std::string("@") + table;
    std::string       out;
    bool              in = false;
    for (const std::string& l : lines)
    {
        if (!l.empty() && l[0] == '@')
        {
            in = l == head;
            continue;
        }
        if (in && !l.empty())
        {
            out += l;
            out += '\n';
        }
    }
    return out;
}
#endif

void write_persisted(Nav& n)
{
    if (!n.persist || !n.ready)
        return;
    std::string text;
    for (const Entry& e : n.entries)
    {
        text += e.line;
        text += '\n';
    }
    if (text == n.saved)
        return;
    n.saved = text;
#if defined(__ANDROID__)
    settings::set_state_saver(&save_all);
#else
    settings::set_string(state_key(n).c_str(), text);
#endif
}

bool shown_k(const Nav& n, int k)
{
    return k >= 0 && k < (int)n.stacks.size() && stack_shown(n.stacks[(size_t)k]);
}

// A popup route's page is an instance the Navigator made (`made`), and the
// Popup lives in it: once that instance is gone -- the box it was made in
// went, and took it along -- the Popup* is not asked anything (review
// 2026-11-05d: it was, from Back and from every navigator_changed()).
bool popup_alive(const Entry& e)
{
    return e.popup && valid(e.made);
}

bool entry_shown(const Nav& n, const Entry& e)
{
    return e.popup ? popup_alive(e) && e.popup->opened() : shown_k(n, e.k);
}

// The newest entry on a stack that is shown (or a popup that is open), or -1.
int newest_shown(const Nav& n)
{
    for (size_t i = n.entries.size(); i-- > 0;)
        if (entry_shown(n, n.entries[i]))
            return (int)i;
    return -1;
}

// The window a Navigator is in: its WindowState's root, null for the app's own.
const Item* window_root_of(const Nav& n)
{
    return n.item ? window_of(n.item).root : nullptr;
}

// Whether `n` is its table's active Navigator: the only one, or the one in the
// window last pressed in, or -- when no Navigator of the table is there -- the
// main window's.
bool is_active(const Nav& n)
{
    int same = 0;
    for (const Nav& o : navs())
        if (o.ready && strcmp(o.table, n.table) == 0)
            ++same;
    if (same <= 1)
        return true;
    const Item* last = input::last_press_root();
    bool        any  = false;
    for (const Nav& o : navs())
        if (o.ready && strcmp(o.table, n.table) == 0 && last && window_root_of(o) == last)
            any = true;
    if (any)
        return last && window_root_of(n) == last;
    return window_root_of(n) == nullptr;
}

void publish(Nav& n)
{
    if (!is_active(n))
        return;   // `current` and `depth` follow the active window's Navigator
    const int at  = newest_shown(n);
    const int cur = at < 0 ? 0 : n.entries[(size_t)at].route;
    const int dep = (int)n.entries.size();
    if (cur == n.current && dep == n.depth)
        return;
    n.current = cur;
    n.depth   = dep;
    if (n.publish)
        n.publish(cur, dep);
}

// Out of whatever child list holds it -- a created page another view took is
// no longer in the box it was created into -- so destroying it leaves nothing
// pointing at it.
void unparent(Item* page)
{
    if (!page || !page->parent)
        return;
    if (std::vector<Item*>* kids = children_of(*page->parent))
        for (size_t i = kids->size(); i-- > 0;)
            if ((*kids)[i] == page)
                kids->erase(kids->begin() + (long)i);
    relayout(page->parent);
    page->parent = nullptr;
}

bool sliding_out(const Nav& n, const Item* page)
{
    for (void* s : n.stacks)
        if (stack_leaving(s) == page)
            return true;
    return false;
}

// The pop itself, the gates already passed: the newest shown entry goes.
bool back_pop(Nav& n, const Ctx& c)
{
    if (!n.ready)
        return false;
    const int at = newest_shown(n);
    if (at < 0)
        return false;
    const Entry e = n.entries[(size_t)at];
    if (e.popup)
    {
        if (!popup_alive(e))
            return false;   // newest_shown() skips one that is gone; never asked of one
        e.popup->close();   // its closed() drops the entry
        return true;
    }
    void* const stack = n.stacks[(size_t)e.k];
    // Something the app pushed by hand is over the routed page: the stack's
    // own Back has it, as it did before there was a Navigator.
    if (stack_top(stack) != e.page)
        return false;
    // The page has the first word: an editor with unsaved changes keeps the key.
    if (overlay::ask_screen_back_of(e.page))
        return true;
    return stack_back(stack, c);
}

bool back_key(const Ctx& c)
{
    // The active window's Navigators first, then the newest.
    for (size_t i = navs().size(); i-- > 0;)
        if (is_active(navs()[i]) && back_pop(navs()[i], c))
            return true;
    for (size_t i = navs().size(); i-- > 0;)
        if (!is_active(navs()[i]) && back_pop(navs()[i], c))
            return true;
    return false;
}

} // namespace

void navigator_watch(void* nav, void (*poke)(void*))
{
    nav_for(nav).poke = poke;
    stack_watch(nav, &heard);
}

void navigator_drop(void* nav)
{
    stack_unwatch(nav);
    std::vector<Nav>& v = navs();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].owner == nav)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

bool navigator_setup(void* nav, const char* table, void* const* stacks, int nstacks, bool persist,
                     void (*publish_fn)(int, int))
{
    Nav& n = nav_for(nav);
    if (n.ready)
        return false;
    n.table   = table ? table : "";
    n.stacks.assign(stacks, stacks + nstacks);
    n.persist = persist;
    n.publish = publish_fn;
    n.ready   = true;
    overlay::set_back_key(&back_key, overlay::kBackRankNav);
#if defined(__ANDROID__)
    if (persist)
        settings::set_state_saver(&save_all);
#endif
    publish(n);
    return true;
}

bool navigator_find(void* nav, const Item* page, int& k, int& index)
{
    Nav* n = find_nav(nav);
    if (!n || !page)
        return false;
    for (size_t i = 0; i < n->stacks.size(); ++i)
    {
        const int at = stack_index_of(n->stacks[i], page);
        if (at >= 0)
        {
            k     = (int)i;
            index = at;
            return true;
        }
    }
    return false;
}

void navigator_opened(void* nav, int route, Item* page, int k, HandleRef made, std::string line)
{
    Nav& n = nav_for(nav);
    for (size_t i = 0; i < n.entries.size(); ++i)
        if (n.entries[i].page == page)
        {
            Entry e = n.entries[i];
            n.entries.erase(n.entries.begin() + (long)i);
            e.route = route;
            e.k     = k;
            e.line  = std::move(line);
            n.entries.push_back(std::move(e));
            write_persisted(n);
            publish(n);
            return;
        }
    Entry e;
    e.route = route;
    e.page  = page;
    e.k     = k;
    e.made  = made;
    e.line  = std::move(line);
    n.entries.push_back(std::move(e));
    // A page popped back to keeps its place in the back stack, but whatever
    // was above it on its stack is gone -- navigator_changed() drops those.
    write_persisted(n);
    publish(n);
}

void navigator_changed(void* nav)
{
    Nav* n = find_nav(nav);
    if (!n)
        return;
    bool waiting = false;
    for (size_t i = 0; i < n->entries.size();)
    {
        Entry& e = n->entries[i];
        if (e.popup)
        {
            if (popup_alive(e) && e.popup->opened())
            {
                ++i;
                continue;
            }
            if (valid(e.made))
            {
                unparent(e.page);   // gone with its instance otherwise: not touched
                destroy(e.made);
            }
            n->entries.erase(n->entries.begin() + (long)i);
            continue;
        }
        int k = -1, at = -1;
        if (navigator_find(nav, e.page, k, at))
        {
            e.k = k;   // a page the app moved to another stack is still one entry
            ++i;
            continue;
        }
        // Off every stack. A page the Navigator made is destroyed, but not
        // while it is still sliding out of the picture.
        if (valid(e.made))
        {
            if (sliding_out(*n, e.page))
            {
                waiting = true;
                ++i;
                continue;
            }
            unparent(e.page);
            destroy(e.made);
        }
        n->entries.erase(n->entries.begin() + (long)i);
    }
    if (waiting)
        want_next_frame();
    write_persisted(*n);
    publish(*n);
}

bool navigator_can_back(const char* table)
{
    for (Nav& n : navs())
        if (n.ready && strcmp(n.table, table) == 0)
        {
            if (!is_active(n))
                continue;
            const int at = newest_shown(n);
            if (at >= 0)
            {
                const Entry& e = n.entries[(size_t)at];
                if (e.popup)
                    return true;
                if (stack_top(n.stacks[(size_t)e.k]) == e.page)
                    return true;
            }
        }
    return false;
}

bool navigator_back(void* nav, const Ctx& c)
{
    Nav* n = find_nav(nav);
    if (!n || !n->ready)
        return false;
    // Nav.back() is one signal every Navigator serving the table hears -- one
    // per window -- and each used to pop its own page, so one call popped
    // every window at once. Only the active window's answers, the same test
    // the hardware key applies first (dilc review pass 2, 2026-10-18).
    if (!is_active(*n))
        return false;
    return back_pop(*n, c);
}

std::string navigator_saved(void* nav)
{
    Nav* n = find_nav(nav);
    if (!n || !n->persist)
        return std::string();
#if defined(__ANDROID__)
    return restored_for(n->table);
#else
    return settings::get_string(state_key(*n).c_str(), std::string());
#endif
}

int navigator_depth(void* nav)
{
    Nav* n = find_nav(nav);
    return n ? (int)n->entries.size() : 0;
}

int navigator_route_at(void* nav, int index)
{
    Nav* n = find_nav(nav);
    return n && index >= 0 && index < (int)n->entries.size() ? n->entries[(size_t)index].route : 0;
}

//-----------------------------------------------------------------------------
// Windows and popup routes
//-----------------------------------------------------------------------------

int nav_window_token(const Item* window)
{
    if (!window)
        return 0;
    const Item*               root = window_of(window).root;
    std::vector<WindowToken>& v    = window_tokens();
    v.erase(std::remove_if(v.begin(), v.end(), [](const WindowToken& t) { return !window_root_live(t.root); }),
            v.end());
    for (const WindowToken& t : v)
        if (t.root == root)
            return t.token;
    v.push_back(WindowToken{ ++g_next_window_token, root });
    return v.back().token;
}

void navigator_place(void* nav, const Item* item)
{
    nav_for(nav).item = item;
}

bool navigator_serves(void* nav, int target)
{
    Nav* n = find_nav(nav);
    if (!n)
        return true;
    if (target > 0)
    {
        for (const WindowToken& t : window_tokens())
            if (t.token == target)
                return window_root_live(t.root) && window_root_of(*n) == t.root;
        return false;   // a window that has gone
    }
    if (!is_active(*n))
        return false;
    // The window may have changed since this one last said: say now.
    n->current = -1;
    publish(*n);
    return true;
}

void navigator_opened_popup(void* nav, int route, Item* page, Popup* popup, HandleRef made)
{
    Nav&  n = nav_for(nav);
    Entry e;
    e.route = route;
    e.page  = page;
    e.k     = -1;
    e.made  = made;
    e.popup = popup;
    n.entries.push_back(std::move(e));
    publish(n);
}

void navigator_popup_closed(void* nav)
{
    // Not here: the popup saying closed() is still running. The control's
    // handler runs navigator_changed() in the frame, which lets it go.
    if (Nav* n = find_nav(nav))
        if (n->poke)
            n->poke(nav);
}

} // namespace dil
