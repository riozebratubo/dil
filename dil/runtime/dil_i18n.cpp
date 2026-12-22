#include "dil/runtime/dil_framework_strings.h"
#include "dil/runtime/dil_ascii.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/runtime/dil_locale.h"

#include <ctype.h>
#include <limits.h>
#include <math.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>

#include <algorithm>
#include <vector>


//-----------------------------------------------------------------------------
// Locale data (dil_locale.h): nothing is registered unless the app linked a
// generated locale file, and then it wins over the built-in rules below.
//-----------------------------------------------------------------------------

namespace dil {
namespace locale {
namespace {

std::vector<const Data*>& all()
{
    static std::vector<const Data*> v;
    return v;
}

bool same_tag(const char* a, const char* b, size_t n)
{
    for (size_t i = 0; i < n; ++i)
    {
        char x = a[i] == '_' ? '-' : a[i];
        char y = b[i];
        // b may be shorter than n: its end is a mismatch, not something to
        // read past (a ' ' in `a` equals a 0 once both are or'ed with 0x20).
        if (y == 0 || (x | 0x20) != (y | 0x20))
            return false;
    }
    return b[n] == 0;
}

} // namespace

void register_locale(const Data* d)
{
    for (const Data*& e : all())
        if (strcmp(e->tag, d->tag) == 0)
        {
            e = d;
            return;
        }
    all().push_back(d);
}

std::vector<const char*> tags()
{
    std::vector<const char*> out;
    for (const Data* d : all())
        out.push_back(d->tag);
    return out;
}

const Data* find(const char* tag)
{
    if (!tag || !*tag || all().empty())
        return nullptr;
    char   buf[64];
    size_t n = strlen(tag);
    if (n >= sizeof(buf))
        return nullptr;
    memcpy(buf, tag, n + 1);
    // "zh-TW", "zh-HK", "zh-MO" and a Hant script are Traditional Chinese.
    if ((buf[0] | 0x20) == 'z' && (buf[1] | 0x20) == 'h' && n > 2 && !same_tag(buf, "zh-Hant", n))
    {
        const char* rest = buf + 3;
        if (strstr(rest, "TW") || strstr(rest, "HK") || strstr(rest, "MO") || strstr(rest, "Hant"))
        {
            for (const Data* d : all())
                if (strcmp(d->tag, "zh-Hant") == 0)
                    return d;
        }
    }
    for (;;)
    {
        for (const Data* d : all())
            if (same_tag(buf, d->tag, n))
                return d;
        // Drop the last subtag: "de-CH" -> "de".
        while (n > 0 && buf[n - 1] != '-' && buf[n - 1] != '_')
            --n;
        if (n == 0)
            return nullptr;
        --n;
        if (n == 0)
            return nullptr;
    }
}

} // namespace locale
} // namespace dil

namespace dil {
namespace i18n {
namespace {

// Meyer's-singleton statics: register_catalog() runs from other translation
// units' own static initializers, so the registry has to come up the first
// time anything touches it, not in whatever order the linker happened to run
// constructors -- the usual static-initialization-order fix.
std::vector<const Catalog*>& catalogs()
{
    static std::vector<const Catalog*> c;
    return c;
}

struct State
{
    std::string current;         // "" until set_language() is called
    const Catalog* active = nullptr;
    uint32_t version = 1;        // 0 would equal a fresh component's seen_language_
};

State& state()
{
    static State s;
    return s;
}

int compare(const char* a, const char* b) { return strcmp(a ? a : "", b ? b : ""); }

// (context, msgid) order, the same as dilc emits a catalog's entries in, so
// a binary search can find one without a linear scan over every string in
// the language.
int order(const CatalogEntry& e, const char* context, const char* msgid)
{
    const int c = compare(e.context, context);
    return c != 0 ? c : compare(e.msgid, msgid);
}

const CatalogEntry* find(const Catalog& cat, const char* context, const char* msgid)
{
    int lo = 0, hi = cat.entry_count - 1;
    while (lo <= hi)
    {
        const int mid = lo + (hi - lo) / 2;
        const int c   = order(cat.entries[mid], context, msgid);
        if (c == 0) return &cat.entries[mid];
        if (c < 0)  lo = mid + 1;
        else        hi = mid - 1;
    }
    return nullptr;
}

// The decimal separator and the digit-grouping separator most of the
// world's languages write a number with, matched on the 2-letter prefix --
// the same simplification is_rtl() already makes. Everything not listed
// here (English among them) gets the "1,234.56" convention; there is no
// attempt at India's 2-and-3 grouping, Switzerland's apostrophe, or any
// other convention beyond these two families.
bool uses_comma_decimal(const char* lang)
{
    static const char* const kCommaDecimal[] = {
        "fr", "de", "es", "it", "pt", "nl", "pl", "tr", "sv", "fi", "da",
        "nb", "nn", "cs", "sk", "el", "ro", "uk", "ru", "hu", "id",
    };
    if (!lang || !lang[0] || !lang[1])
        return false;
    for (const char* p : kCommaDecimal)
        if ((lang[0] | 0x20) == p[0] && (lang[1] | 0x20) == p[1] &&
            (lang[2] == 0 || lang[2] == '-' || lang[2] == '_'))
            return true;
    return false;
}

std::string substitute_n(const std::string& s, int n)
{
    std::string out;
    out.reserve(s.size());
    char digits[16];
    snprintf(digits, sizeof(digits), "%d", n);
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '%' && i + 1 < s.size() && s[i + 1] == 'n')
        {
            out += digits;
            ++i;
        }
        else
            out += s[i];
    }
    return out;
}

} // namespace

int plural_index(PluralRule rule, int n)
{
    // gettext writes these as C expressions over an unsigned n; a negative
    // count (shouldn't happen -- callers pass a count, not an offset) reads
    // as its absolute value, the same as every other n here.
    if (n < 0) n = n == INT_MIN ? INT_MAX : -n;   // -INT_MIN does not exist
    switch (rule)
    {
    case PluralRule::None:
        return 0;
    case PluralRule::ZeroOneOther:
        return (n == 0 || n == 1) ? 0 : 1;
    case PluralRule::Slavic:
    {
        const int mod10  = n % 10;
        const int mod100 = n % 100;
        if (mod10 == 1 && mod100 != 11)
            return 0;
        if (mod10 >= 2 && mod10 <= 4 && (mod100 < 12 || mod100 > 14))
            return 1;
        return 2;
    }
    case PluralRule::OneOther:
    default:
        return n == 1 ? 0 : 1;
    }
}

void register_catalog(const Catalog* catalog)
{
    if (!catalog || !catalog->language)
        return;
    std::vector<const Catalog*>& all = catalogs();
    for (const Catalog*& c : all)
        if (strcmp(c->language, catalog->language) == 0)
        {
            c = catalog;
            return;
        }
    all.push_back(catalog);
}

namespace {

// The system's languages and whether the app follows them.
struct Follow
{
    bool                     on = true;      // until the app chooses one itself
    std::string              source = "en";  // what the untranslated text is written in
    std::vector<std::string> system;         // the host's, most preferred first
    void (*listeners[8])() = {};
    int  listener_count = 0;
};

Follow& follow()
{
    static Follow f;
    return f;
}

void apply_language(const char* code);

// "pt_BR" -> "pt-br": tags compared without case and with either separator.
std::string norm_tag(const std::string& t)
{
    std::string s;
    for (char c : t)
    {
        if (c == '.' || c == '@')
            break;   // "pt_BR.UTF-8@euro"
        s += c == '_' ? '-' : (char)((c >= 'A' && c <= 'Z') ? c + 32 : c);
    }
    return s;
}

std::string lang_of(const std::string& normed) { return normed.substr(0, normed.find('-')); }

} // namespace

std::string best_language(const std::vector<std::string>& wanted, const std::vector<std::string>& available)
{
    // For each wanted tag in order: the same tag; then a shorter form of it
    // ("de-ch" -> "de"); then any available tag of the same language
    // ("pt-pt" takes "pt-br"). The first wanted tag that matches anything wins,
    // as Android picks resources -- a language later in the list is used only
    // when the earlier ones have nothing.
    for (const std::string& w0 : wanted)
    {
        const std::string w = norm_tag(w0);
        if (w.empty())
            continue;
        for (const std::string& a : available)
            if (norm_tag(a) == w)
                return a;
        std::string cut = w;
        while (cut.find('-') != std::string::npos)
        {
            cut.erase(cut.rfind('-'));
            for (const std::string& a : available)
                if (norm_tag(a) == cut)
                    return a;
        }
        const std::string lang = lang_of(w);
        for (const std::string& a : available)
            if (lang_of(norm_tag(a)) == lang)
                return a;
    }
    return std::string();
}

std::vector<std::string> available_languages()
{
    std::vector<std::string> out;
    for (const Catalog* c : catalogs())
        out.push_back(c->language);
    for (const char* t : locale::tags())
    {
        bool dup = false;
        for (const std::string& o : out)
            dup = dup || norm_tag(o) == norm_tag(t);
        if (!dup)
            out.push_back(t);
    }
    return out;
}

void set_source_language(const char* tag) { follow().source = tag ? tag : ""; }
const char* source_language() { return follow().source.c_str(); }

void set_follow_system(bool on)
{
    follow().on = on;
    if (on)
        set_language_from_system();
}

bool follows_system() { return follow().on; }

const std::vector<std::string>& system_languages() { return follow().system; }

bool set_language_from_system()
{
    Follow& f = follow();
    f.on = true;
    std::vector<std::string> avail = available_languages();
    if (avail.empty())
        return false;   // nothing to choose between: an app with no translations is left alone
    if (!f.source.empty())
        avail.push_back(f.source);
    const std::string pick = best_language(f.system, avail);
    if (pick.empty())
        return false;
    // The source language is the untranslated text: no catalog, "" is that --
    // unless a locale table was linked for it, whose numbers and dates it then
    // uses.
    if (norm_tag(pick) == norm_tag(f.source) && !locale::find(pick.c_str()))
    {
        bool has_catalog = false;
        for (const Catalog* c : catalogs())
            has_catalog = has_catalog || norm_tag(c->language) == norm_tag(pick);
        if (!has_catalog)
        {
            apply_language("");
            return true;
        }
    }
    apply_language(pick.c_str());
    return true;
}

void system_languages_changed(const std::vector<std::string>& tags)
{
    Follow& f = follow();
    f.system  = tags;
    if (f.on)
        set_language_from_system();
    for (int i = 0; i < f.listener_count; ++i)
        f.listeners[i]();
}

void add_system_language_listener(void (*fn)())
{
    Follow& f = follow();
    for (int i = 0; i < f.listener_count; ++i)
        if (f.listeners[i] == fn)
            return;
    if (f.listener_count < 8)
        f.listeners[f.listener_count++] = fn;
}

void set_language(const char* code)
{
    // The app chose: the system's language is no longer followed.
    follow().on = false;
    apply_language(code);
}

namespace {

void apply_language(const char* code)
{
    State& s = state();
    const std::string next = code ? code : "";
    if (next == s.current)
        return;

    s.current = next;
    s.active  = nullptr;
    for (const Catalog* c : catalogs())
        if (next == c->language)
        {
            s.active = c;
            break;
        }
    ++s.version;
}

} // namespace

const char* current_language() { return state().current.c_str(); }

bool is_rtl(const char* code)
{
    if (!code) return false;
    // The two-letter prefix is enough: "ar", "ar-EG", "he", "he-IL", "fa",
    // "fa-IR", "ur", "ur-PK", "yi", "ps", "sd", "dv" cover Arabic, Hebrew,
    // Persian, Urdu, Yiddish, Pashto, Sindhi and Dhivehi: the right-to-left
    // scripts DIL lays out, without complex shaping.
    static const char* const kRtl[] = { "ar", "he", "fa", "ur", "yi", "ps", "sd", "dv" };
    for (const char* p : kRtl)
        if ((code[0] | 0x20) == p[0] && (code[1] | 0x20) == p[1] &&
            (code[2] == 0 || code[2] == '-' || code[2] == '_'))
            return true;
    return false;
}

uint32_t version() { return state().version; }

std::string tr(const std::string& context, const std::string& disambiguation,
               const std::string& source, int n)
{
    const Catalog* cat = state().active;
    const CatalogEntry* e = nullptr;
    if (cat)
    {
        if (!context.empty())
            e = find(*cat, context.c_str(), source.c_str());
        if (!e && !disambiguation.empty())
            e = find(*cat, disambiguation.c_str(), source.c_str());
        if (!e)
            e = find(*cat, "", source.c_str());
    }

    if (n < 0)
        return e ? e->msgstr : source;

    const int idx = !e                 ? plural_index(PluralRule::OneOther, n)
                    : cat->plural_fn   ? cat->plural_fn(n)
                                       : plural_index(cat->rule, n);
    std::string picked = source;   // no catalog / no entry: the source string is form 0 and up
    if (e)
    {
        if (idx <= 0 || !e->plural || idx - 1 >= e->plural_count)
            picked = e->msgstr;
        else
            picked = e->plural[idx - 1];
    }
    return substitute_n(picked, n);
}

namespace {

// The active language's locale data, looked up once per language switch.
const locale::Data* active_locale()
{
    static uint32_t           seen = 0;
    static const locale::Data* d   = nullptr;
    if (seen != version())
    {
        d    = locale::find(current_language());
        seen = version();
    }
    return d;
}

// How many binary digits |v| has after the point: its exact decimal
// expansion has that many digits after the point too, the last one a 5.
int fraction_bits(double v)
{
    if (v == 0.0 || !isfinite(v))
        return 0;
    int          e    = 0;
    const double m    = frexp(fabs(v), &e);           // |v| = m * 2^e, m in [0.5, 1)
    uint64_t     mant = (uint64_t)ldexp(m, 53);        // exact: 53 bits at most
    int          k    = 53 - e;
    while (k > 0 && (mant & 1u) == 0)
    {
        mant >>= 1;
        --k;
    }
    return k > 0 ? k : 0;
}

// |value| with `decimals` after the point, however long: 1e80 has 81 digits,
// more than a fixed buffer holds. A half is taken up, 
// (2.5 -> "3", 0.125 -> "0.13"); printf takes it to the even digit. A value is
// exactly halfway only when its expansion ends one place past `decimals`, and
// then the next double up is past the half and printf rounds it up.
std::string fixed_digits(double value, int decimals)
{
    const int places = decimals < 0 ? 0 : decimals;
    double    v      = value < 0 ? -value : value;
    if (fraction_bits(v) == places + 1)
        v = nextafter(v, HUGE_VAL);
    const int    n      = snprintf(nullptr, 0, "%.*f", places, v);
    if (n <= 0)
        return std::string();
    std::string out((size_t)n + 1, ' ');
    snprintf(&out[0], out.size(), "%.*f", places, v);
    out.resize((size_t)n);
    return out;
}

// ASCII digits to the locale's own, when it has them.
void put_digits(std::string& out, const std::string& ascii, const locale::Data* L)
{
    for (char c : ascii)
        if (c >= '0' && c <= '9' && L && L->digits[0])
            out += L->digits[c - '0'];
        else
            out += c;
}

// Marks a group boundary while the number is still ASCII, swapped for the
// locale's separator below. 0x1D is ASCII's own "group separator" control,
// which snprintf's digits can never contain.
constexpr char kGroupMark = '\x1D';

std::string format_number_locale(double value, int decimals, const locale::Data& L)
{
    const std::string digits = fixed_digits(value, decimals);
    const size_t      dot    = digits.find('.');
    const std::string whole  = dot == std::string::npos ? digits : digits.substr(0, dot);
    const std::string frac   = dot == std::string::npos ? std::string() : digits.substr(dot + 1);

    // Groups from the right: the lowest of group_primary digits, the rest of
    // group_secondary (3,3 almost everywhere, 3,2 in India); nothing when the
    // leading group would be shorter than the locale's minimum.
    std::vector<std::string> groups;
    const size_t primary = L.group_primary, secondary = L.group_secondary ? L.group_secondary : primary;
    if (primary == 0 || whole.size() < primary + (L.min_grouping ? L.min_grouping : 1))
    {
        groups.push_back(whole);
    }
    else
    {
        size_t end = whole.size();
        size_t size = primary;
        while (end > 0)
        {
            const size_t start = end > size ? end - size : 0;
            groups.insert(groups.begin(), whole.substr(start, end - start));
            end  = start;
            size = secondary;
        }
    }

    std::string ascii;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (i)
            ascii += kGroupMark;   // the group separator, swapped in below
        ascii += groups[i];
    }

    std::string out;
    if (value < 0)
        out += L.minus;
    std::string num;
    put_digits(num, ascii, &L);
    for (char c : num)
    {
        if (c == kGroupMark)
            out += L.group;
        else
            out += c;
    }
    if (!frac.empty())
    {
        out += L.decimal;
        put_digits(out, frac, &L);
    }
    return out;
}

} // namespace

std::string format_number(double value, int decimals)
{
    if (const locale::Data* L = active_locale())
        return format_number_locale(value, decimals, *L);

    const bool comma_decimal  = uses_comma_decimal(current_language());
    const char decimal_sep    = comma_decimal ? ',' : '.';
    const char group_sep      = comma_decimal ? '.' : ',';

    const std::string digits = fixed_digits(value, decimals);
    const size_t dot         = digits.find('.');
    const std::string whole  = dot == std::string::npos ? digits : digits.substr(0, dot);
    const std::string frac   = dot == std::string::npos ? std::string() : digits.substr(dot + 1);

    std::string grouped;
    grouped.reserve(whole.size() + whole.size() / 3);
    int since_group = 0;
    for (auto it = whole.rbegin(); it != whole.rend(); ++it)
    {
        if (since_group == 3)
        {
            grouped += group_sep;
            since_group = 0;
        }
        grouped += *it;
        ++since_group;
    }
    std::reverse(grouped.begin(), grouped.end());

    std::string out;
    if (value < 0)
        out += '-';
    out += grouped;
    if (!frac.empty())
    {
        out += decimal_sep;
        out += frac;
    }
    return out;
}

char decimal_separator()
{
    if (const locale::Data* L = active_locale())
        if (L->decimal[0] && !L->decimal[1])
            return L->decimal[0];
    return uses_comma_decimal(current_language()) ? ',' : '.';
}

//-----------------------------------------------------------------------------
// Dil.locale(name)
//-----------------------------------------------------------------------------

namespace {

// CLDR's likely territory for a language alone (likelySubtags), for the
// languages DIL has tables for and the others commonly met: what turns
// "de" into "de_DE". A language not here and with no table linked is one
// not known either, and is the "C" locale.
struct Likely
{
    const char* lang;
    const char* territory;
};
const Likely kLikely[] = {
    { "af", "ZA" }, { "am", "ET" }, { "ar", "EG" }, { "az", "AZ" }, { "be", "BY" }, { "bg", "BG" },
    { "bn", "BD" }, { "bs", "BA" }, { "ca", "ES" }, { "cs", "CZ" }, { "cy", "GB" }, { "da", "DK" },
    { "de", "DE" }, { "el", "GR" }, { "en", "US" }, { "es", "ES" }, { "et", "EE" }, { "eu", "ES" },
    { "fa", "IR" }, { "fi", "FI" }, { "fil", "PH" }, { "fr", "FR" }, { "ga", "IE" }, { "gl", "ES" },
    { "gu", "IN" }, { "he", "IL" }, { "hi", "IN" }, { "hr", "HR" }, { "hu", "HU" }, { "hy", "AM" },
    { "id", "ID" }, { "is", "IS" }, { "it", "IT" }, { "ja", "JP" }, { "ka", "GE" }, { "kk", "KZ" },
    { "km", "KH" }, { "kn", "IN" }, { "ko", "KR" }, { "ky", "KG" }, { "lo", "LA" }, { "lt", "LT" },
    { "lv", "LV" }, { "mk", "MK" }, { "ml", "IN" }, { "mn", "MN" }, { "mr", "IN" }, { "ms", "MY" },
    { "my", "MM" }, { "nb", "NO" }, { "ne", "NP" }, { "nl", "NL" }, { "nn", "NO" }, { "no", "NO" },
    { "pa", "IN" }, { "pl", "PL" }, { "pt", "BR" }, { "ro", "RO" }, { "ru", "RU" }, { "si", "LK" },
    { "sk", "SK" }, { "sl", "SI" }, { "sq", "AL" }, { "sr", "RS" }, { "sv", "SE" }, { "sw", "TZ" },
    { "ta", "IN" }, { "te", "IN" }, { "th", "TH" }, { "tr", "TR" }, { "uk", "UA" }, { "ur", "PK" },
    { "uz", "UZ" }, { "vi", "VN" }, { "zh", "CN" }, { "zu", "ZA" },
};

const char* likely_territory(const std::string& lang)
{
    for (const Likely& l : kLikely)
        if (lang == l.lang)
            return l.territory;
    return nullptr;
}

// What a locale name stands for: its table when one is linked, its language,
// and whether it is the "C" locale (a name not known).
struct Loc
{
    const locale::Data* L = nullptr;
    std::string         lang;       // "de"
    std::string         territory;  // "CH", or "" when the name gave none
    bool                c = false;
};

Loc resolve_locale(const std::string& name_in)
{
    Loc         out;
    std::string name = name_in.empty() ? std::string(current_language()) : name_in;
    if (name == "C" || name == "POSIX" || name.empty())
    {
        out.c = true;
        return out;
    }
    // "de_CH", "de-CH", "zh_Hant_TW": the language, then a script or a territory.
    std::vector<std::string> parts;
    std::string              cur;
    for (char ch : name)
    {
        if (ch == '_' || ch == '-' || ch == '.' || ch == '@')
        {
            if (ch == '.' || ch == '@')
                break;   // "de_DE.UTF-8", "sr@latin": not a subtag
            parts.push_back(cur);
            cur.clear();
        }
        else
            cur += ch;
    }
    if (!cur.empty())
        parts.push_back(cur);
    if (parts.empty() || parts[0].empty())
    {
        out.c = true;
        return out;
    }
    for (char& ch : parts[0])
        ch = (char)dil::ascii::lower((unsigned char)ch);
    out.lang = parts[0];
    bool hant = false;
    for (size_t i = 1; i < parts.size(); ++i)
    {
        std::string p = parts[i];
        if (p.size() == 2 || (p.size() == 3 && isdigit((unsigned char)p[0])))
        {
            for (char& ch : p)
                ch = (char)dil::ascii::upper((unsigned char)ch);
            out.territory = p;
        }
        else if (p.size() == 4)
        {
            if ((p[0] | 0x20) == 'h' && (p[1] | 0x20) == 'a' && (p[2] | 0x20) == 'n' && (p[3] | 0x20) == 't')
                hant = true;
        }
    }
    std::string tag = out.lang;
    if (hant)
        tag += "-Hant";
    if (!out.territory.empty())
        tag += "-" + out.territory;
    out.L = locale::find(tag.c_str());
    // Traditional Chinese with no territory is Taiwan's.
    if (hant && out.territory.empty())
        out.territory = "TW";
    if (!out.L && !likely_territory(out.lang))
        out.c = true;
    return out;
}

// The text a locale writes for a sign, its table's or the ASCII one.
std::string minus_of(const Loc& l)
{
    return l.L && l.L->minus && l.L->minus[0] ? std::string(l.L->minus) : std::string("-");
}

// CLDR's plus sign is the minus sign with '+' for its dash ("؜-" and
// "؜+" in Arabic, U+2212 and '+' after an LRM in Persian).
std::string plus_of(const Loc& l)
{
    std::string m = minus_of(l), out;
    for (size_t i = 0; i < m.size(); ++i)
    {
        if (m[i] == '-')
            out += '+';
        else if (i + 2 < m.size() && (unsigned char)m[i] == 0xE2 && (unsigned char)m[i + 1] == 0x88 &&
                 (unsigned char)m[i + 2] == 0x92)
        {
            out += '+';
            i += 2;
        }
        else
            out += m[i];
    }
    return out;
}

std::string decimal_of(const Loc& l)
{
    if (l.L && l.L->decimal && l.L->decimal[0])
        return l.L->decimal;
    if (l.c)
        return ".";
    return uses_comma_decimal(l.lang.c_str()) ? "," : ".";
}

std::string group_of(const Loc& l)
{
    if (l.L && l.L->group && l.L->group[0])
        return l.L->group;
    if (l.c)
        return ",";
    return uses_comma_decimal(l.lang.c_str()) ? "." : ",";
}

// CLDR's exponential symbol, which the tables do not carry: "E" but for the
// Arabic and Persian numbering systems ("C" writes 'e').
std::string exponential_of(const Loc& l)
{
    if (l.c)
        return "e";
    if (l.L && l.L->digits[0])
    {
        if (l.lang == "ar")
            return "\xD8\xA3\xD8\xB3";                          // أس
        if (l.lang == "fa")
            return "\xC3\x97\xDB\xB1\xDB\xB0^";                 // ×۱۰^
    }
    return "E";
}

std::string digits_of(const Loc& l, const std::string& ascii)
{
    std::string out;
    put_digits(out, ascii, l.L);
    return out;
}

// `whole` (ASCII digits) grouped by the locale's rule.
std::string grouped(const Loc& l, const std::string& whole)
{
    size_t primary = 3, secondary = 3, min_group = 1;
    if (l.c)
        primary = 0;
    else if (l.L)
    {
        primary   = l.L->group_primary;
        secondary = l.L->group_secondary ? l.L->group_secondary : primary;
        min_group = l.L->min_grouping ? l.L->min_grouping : 1;
    }
    if (primary == 0 || whole.size() < primary + min_group)
        return digits_of(l, whole);
    std::vector<std::string> groups;
    size_t end = whole.size(), size = primary;
    while (end > 0)
    {
        const size_t start = end > size ? end - size : 0;
        groups.insert(groups.begin(), whole.substr(start, end - start));
        end  = start;
        size = secondary;
    }
    const std::string sep = group_of(l);
    std::string       out;
    for (size_t i = 0; i < groups.size(); ++i)
    {
        if (i)
            out += sep;
        out += digits_of(l, groups[i]);
    }
    return out;
}

// |v| to `sig` significant digits, halves rounded up :
// `digits` (ASCII, exactly `sig` of them) and the power of ten of the first.
void significant(double v, int sig, std::string& digits, int& exp10)
{
    if (sig < 1)
        sig = 1;
    v = fabs(v);
    if (v == 0.0)
    {
        digits.assign((size_t)sig, '0');
        exp10 = 0;
        return;
    }
    // The exact expansion, far enough to see whether the rest is a half.
    char buf[128];
    snprintf(buf, sizeof buf, "%.70e", v);
    const char* e = strchr(buf, 'e');
    exp10         = e ? atoi(e + 1) : 0;
    std::string all;
    for (const char* p = buf; p < (e ? e : buf + strlen(buf)); ++p)
        if (*p >= '0' && *p <= '9')
            all += *p;
    digits = all.substr(0, (size_t)sig);
    while (digits.size() < (size_t)sig)
        digits += '0';
    if ((size_t)sig < all.size() && all[(size_t)sig] >= '5')
    {
        int i = sig - 1;
        while (i >= 0 && digits[(size_t)i] == '9')
            digits[(size_t)i--] = '0';
        if (i >= 0)
            ++digits[(size_t)i];
        else
        {
            digits.insert(digits.begin(), '1');
            digits.pop_back();
            ++exp10;
        }
    }
}

std::string exponent_form(const Loc& l, bool negative, const std::string& digits, int exp10, bool upper,
                          bool trim)
{
    std::string frac = digits.substr(1);
    if (trim)
        while (!frac.empty() && frac.back() == '0')
            frac.pop_back();
    std::string out = negative ? minus_of(l) : std::string();
    out += digits_of(l, digits.substr(0, 1));
    if (!frac.empty())
        out += decimal_of(l) + digits_of(l, frac);
    std::string x = exponential_of(l);
    for (char& ch : x)
        if ((unsigned char)ch < 0x80)
            ch = upper ? (char)dil::ascii::upper((unsigned char)ch) : (char)dil::ascii::lower((unsigned char)ch);
    out += x;
    out += exp10 < 0 ? minus_of(l) : plus_of(l);
    char e[16];
    snprintf(e, sizeof e, "%02d", exp10 < 0 ? -exp10 : exp10);
    out += digits_of(l, e);
    return out;
}

std::string fixed_form(const Loc& l, double value, int decimals, bool trim)
{
    const std::string d     = fixed_digits(value, decimals);
    const size_t      dot   = d.find('.');
    const std::string whole = dot == std::string::npos ? d : d.substr(0, dot);
    std::string       frac  = dot == std::string::npos ? std::string() : d.substr(dot + 1);
    if (trim)
        while (!frac.empty() && frac.back() == '0')
            frac.pop_back();
    std::string out = value < 0 ? minus_of(l) : std::string();
    out += grouped(l, whole);
    if (!frac.empty())
        out += decimal_of(l) + digits_of(l, frac);
    return out;
}

} // namespace

std::string dil_locale_name(const std::string& name)
{
    const Loc l = resolve_locale(name);
    if (l.c)
        return "C";
    const char* t = !l.territory.empty() ? l.territory.c_str() : likely_territory(l.lang);
    return t ? l.lang + "_" + t : l.lang;
}

std::string format_number_as(double value, const std::string& locale, const std::string& format, int precision)
{
    const Loc  l   = resolve_locale(locale);
    const char f   = format.empty() ? 'f' : format[0];
    const int  p   = precision < 0 ? 6 : precision;
    if (isnan(value))
        return "nan";
    if (isinf(value))
        return value < 0 ? minus_of(l) + "inf" : "inf";
    switch (f)
    {
    case 'e':
    case 'E':
    {
        std::string digits;
        int         exp10 = 0;
        significant(value, p + 1, digits, exp10);
        return exponent_form(l, value < 0, digits, exp10, f == 'E', false);
    }
    case 'g':
    case 'G':
    {
        const int   sig = p == 0 ? 1 : p;
        std::string digits;
        int         exp10 = 0;
        significant(value, sig, digits, exp10);
        if (exp10 < -4 || exp10 >= sig)
            return exponent_form(l, value < 0, digits, exp10, f == 'G', true);
        return fixed_form(l, value, sig - 1 - exp10, true);
    }
    default:
        return fixed_form(l, value, p, false);
    }
}

double parse_number_as(const std::string& locale, const std::string& text)
{
    const Loc         l       = resolve_locale(locale);
    const std::string decimal = decimal_of(l), group = group_of(l), minus = minus_of(l), plus = plus_of(l);
    std::string       ascii;
    size_t            i = 0;
    // Skip spaces round it.
    while (i < text.size() && (text[i] == ' ' || text[i] == '\t'))
        ++i;
    size_t end = text.size();
    while (end > i && (text[end - 1] == ' ' || text[end - 1] == '\t'))
        --end;
    auto at = [&](const std::string& s) { return !s.empty() && text.compare(i, s.size(), s) == 0 && i + s.size() <= end; };
    while (i < end)
    {
        if (at(minus) && minus != "-")
        {
            ascii += '-';
            i += minus.size();
            continue;
        }
        if (at(plus) && plus != "+")
        {
            ascii += '+';
            i += plus.size();
            continue;
        }
        if (at(decimal))
        {
            ascii += '.';
            i += decimal.size();
            continue;
        }
        if (at(group) && group != decimal)
        {
            i += group.size();
            continue;
        }
        bool native = false;
        if (l.L && l.L->digits[0])
            for (int d = 0; d < 10 && !native; ++d)
            {
                const std::string nd = l.L->digits[d];
                if (at(nd))
                {
                    ascii += (char)('0' + d);
                    i += nd.size();
                    native = true;
                }
            }
        if (native)
            continue;
        const char ch = text[i];
        // The exponent: 'e' or 'E', or the locale's own symbol.
        const std::string x = exponential_of(l);
        if (x.size() > 1 && at(x))
        {
            ascii += 'e';
            i += x.size();
            continue;
        }
        if ((ch >= '0' && ch <= '9') || ch == '-' || ch == '+' || ch == 'e' || ch == 'E')
        {
            ascii += ch;
            ++i;
            continue;
        }
        return NAN;
    }
    if (ascii.empty())
        return NAN;
    char*        stop = nullptr;
    const double v    = strtod(ascii.c_str(), &stop);
    return stop && *stop == 0 ? v : NAN;
}

std::string locale_text(const std::string& locale, LocaleField field)
{
    const Loc l = resolve_locale(locale);
    switch (field)
    {
    case LocaleField::DecimalPoint:   return decimal_of(l);
    case LocaleField::GroupSeparator: return group_of(l);
    case LocaleField::Percent:        return l.L && l.L->percent && l.L->percent[0] ? std::string(l.L->percent) : "%";
    case LocaleField::ZeroDigit:      return l.L && l.L->digits[0] ? std::string(l.L->digits[0]) : "0";
    case LocaleField::Exponential:    return exponential_of(l);
    case LocaleField::AmText:         return l.L && l.L->am && l.L->am[0] ? std::string(l.L->am) : "AM";
    case LocaleField::PmText:         return l.L && l.L->pm && l.L->pm[0] ? std::string(l.L->pm) : "PM";
    default:                          return std::to_string(locale_int(locale, field));
    }
}

int locale_int(const std::string& locale, LocaleField field)
{
    const Loc l = resolve_locale(locale);
    switch (field)
    {
    case LocaleField::FirstDayOfWeek:
        if (l.L)
            return l.L->first_day;
        // Without a table: Sunday where CLDR starts the week on it, else Monday.
        return l.c ? 1 : (l.lang == "en" || l.lang == "ja" || l.lang == "ko" || l.lang == "zh" ||
                          l.lang == "pt" || l.lang == "he" || l.lang == "hi" || l.lang == "th")
                             ? 0
                             : (l.lang == "ar" || l.lang == "fa") ? 6 : 1;
    case LocaleField::TextDirection:
        return !l.c && is_rtl(l.lang.c_str()) ? 1 : 0;
    default:
        return 0;
    }
}

} // namespace i18n
} // namespace dil

//-----------------------------------------------------------------------------
// The words DIL itself draws: the text selection bar's Cut,
// Copy, Paste and Select all, in every language DIL ships locale tables for,
// worded as Android's own selection toolbar words them. The app's .po wins: a
// translation of "Cut" (under the context "DIL", as dTranslate("DIL", "Cut")
// writes it, or plain) replaces this table's. Here rather than in a file of its
// own so everything that links the text field links it (dil_framework_strings.h).
//-----------------------------------------------------------------------------

namespace dil {
namespace {

struct Row
{
    const char* lang;
    const char* w[4];   // Cut, Copy, Paste, Select all
};

const char* const kEnglish[4] = { "Cut", "Copy", "Paste", "Select all" };

const Row kRows[] = {
    { "ar", { "قص", "نسخ", "لصق", "تحديد الكل" } },
    { "bg", { "Изрязване", "Копиране", "Поставяне", "Избиране на всички" } },
    { "bn", { "কাটুন", "কপি করুন", "পেস্ট করুন", "সব বেছে নিন" } },
    { "ca", { "Retalla", "Copia", "Enganxa", "Selecciona-ho tot" } },
    { "cs", { "Vyjmout", "Kopírovat", "Vložit", "Vybrat vše" } },
    { "da", { "Klip", "Kopiér", "Indsæt", "Vælg alle" } },
    { "de", { "Ausschneiden", "Kopieren", "Einfügen", "Alle auswählen" } },
    { "el", { "Αποκοπή", "Αντιγραφή", "Επικόλληση", "Επιλογή όλων" } },
    { "es", { "Cortar", "Copiar", "Pegar", "Seleccionar todo" } },
    { "et", { "Lõika", "Kopeeri", "Kleebi", "Vali kõik" } },
    { "fa", { "برش", "کپی", "جای‌گذاری", "انتخاب همه" } },
    { "fi", { "Leikkaa", "Kopioi", "Liitä", "Valitse kaikki" } },
    { "fil", { "I-cut", "Kopyahin", "I-paste", "Piliin lahat" } },
    { "fr", { "Couper", "Copier", "Coller", "Tout sélectionner" } },
    { "he", { "גזירה", "העתקה", "הדבקה", "בחירת הכול" } },
    { "hi", { "काटें", "कॉपी करें", "चिपकाएं", "सभी को चुनें" } },
    { "hr", { "Izreži", "Kopiraj", "Zalijepi", "Odaberi sve" } },
    { "hu", { "Kivágás", "Másolás", "Beillesztés", "Összes kijelölése" } },
    { "id", { "Potong", "Salin", "Tempel", "Pilih semua" } },
    { "it", { "Taglia", "Copia", "Incolla", "Seleziona tutto" } },
    { "ja", { "切り取り", "コピー", "貼り付け", "すべて選択" } },
    { "ko", { "잘라내기", "복사", "붙여넣기", "모두 선택" } },
    { "lt", { "Iškirpti", "Kopijuoti", "Įklijuoti", "Pasirinkti viską" } },
    { "lv", { "Izgriezt", "Kopēt", "Ielīmēt", "Atlasīt visu" } },
    { "mr", { "कट करा", "कॉपी करा", "पेस्ट करा", "सर्व निवडा" } },
    { "ms", { "Potong", "Salin", "Tampal", "Pilih semua" } },
    { "nb", { "Klipp ut", "Kopiér", "Lim inn", "Velg alle" } },
    { "ne", { "काट्नुहोस्", "प्रतिलिपि गर्नुहोस्", "टाँस्नुहोस्", "सबै छान्नुहोस्" } },
    { "nl", { "Knippen", "Kopiëren", "Plakken", "Alles selecteren" } },
    { "pl", { "Wytnij", "Kopiuj", "Wklej", "Zaznacz wszystko" } },
    { "pt-PT", { "Cortar", "Copiar", "Colar", "Selecionar tudo" } },
    { "pt", { "Recortar", "Copiar", "Colar", "Selecionar tudo" } },
    { "ro", { "Decupați", "Copiați", "Inserați", "Selectați tot" } },
    { "ru", { "Вырезать", "Копировать", "Вставить", "Выбрать все" } },
    { "sk", { "Vystrihnúť", "Kopírovať", "Prilepiť", "Vybrať všetko" } },
    { "sl", { "Izreži", "Kopiraj", "Prilepi", "Izberi vse" } },
    { "sr", { "Исеци", "Копирај", "Налепи", "Изабери све" } },
    { "sv", { "Klipp ut", "Kopiera", "Klistra in", "Markera alla" } },
    { "sw", { "Kata", "Nakili", "Bandika", "Chagua zote" } },
    { "ta", { "வெட்டு", "நகலெடு", "ஒட்டு", "அனைத்தையும் தேர்ந்தெடு" } },
    { "te", { "కత్తిరించు", "కాపీ చేయి", "అతికించు", "అన్నీ ఎంచుకోండి" } },
    { "th", { "ตัด", "คัดลอก", "วาง", "เลือกทั้งหมด" } },
    { "tr", { "Kes", "Kopyala", "Yapıştır", "Tümünü seç" } },
    { "uk", { "Вирізати", "Копіювати", "Вставити", "Вибрати все" } },
    { "ur", { "کٹ کریں", "کاپی کریں", "پیسٹ کریں", "سبھی منتخب کریں" } },
    { "vi", { "Cắt", "Sao chép", "Dán", "Chọn tất cả" } },
    { "zh-Hant", { "剪下", "複製", "貼上", "全選" } },
    { "zh", { "剪切", "复制", "粘贴", "全选" } },
};

// The row for a language tag: "pt-BR" is "pt", "pt-PT" its own, "zh-TW",
// "zh-HK" and "zh-Hant" Traditional.
const Row* row_for(const char* tag)
{
    if (!tag || !*tag)
        return nullptr;
    std::string t;
    for (const char* p = tag; *p; ++p)
        t += *p == '_' ? '-' : *p;
    auto starts = [&](const char* p) {
        const size_t n = strlen(p);
        return t.size() >= n && strncmp(t.c_str(), p, n) == 0 && (t.size() == n || t[n] == '-');
    };
    if (starts("zh") && (t.find("Hant") != std::string::npos || t.find("TW") != std::string::npos ||
                         t.find("HK") != std::string::npos || t.find("MO") != std::string::npos))
        t = "zh-Hant";
    if (starts("pt") && t.find("PT") != std::string::npos)
        t = "pt-PT";
    if (starts("nn") || starts("no"))
        t = "nb";
    if (starts("tl"))
        t = "fil";
    for (const Row& r : kRows)
        if (starts(r.lang))
            return &r;
    return nullptr;
}

} // namespace

std::string framework_string(FrameworkString which)
{
    const int   i       = (int)which;
    const char* english = kEnglish[i];
    // The app's own translation first.
    const std::string app = i18n::tr("DIL", "", english, -1);
    if (app != english)
        return app;
    if (const Row* r = row_for(i18n::current_language()))
        return r->w[i];
    return english;
}

} // namespace dil
