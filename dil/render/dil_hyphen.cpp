// DIL - hyphenation. See dil_hyphen.h.
#ifdef DIL_TEXT_HYPHEN

#include "dil/render/dil_hyphen.h"

#include <string.h>

#include <algorithm>
#include <string>
#include <vector>

#include "dil/runtime/dil_case.h"

namespace dil {
namespace hyph {

namespace {

std::vector<const Patterns*>& all()
{
    static std::vector<const Patterns*> v;
    return v;
}

void put_utf8(std::string& s, char32_t c)
{
    if (c < 0x80)
        s += (char)c;
    else if (c < 0x800)
    {
        s += (char)(0xC0 | (c >> 6));
        s += (char)(0x80 | (c & 0x3F));
    }
    else if (c < 0x10000)
    {
        s += (char)(0xE0 | (c >> 12));
        s += (char)(0x80 | ((c >> 6) & 0x3F));
        s += (char)(0x80 | (c & 0x3F));
    }
    else
    {
        s += (char)(0xF0 | (c >> 18));
        s += (char)(0x80 | ((c >> 12) & 0x3F));
        s += (char)(0x80 | ((c >> 6) & 0x3F));
        s += (char)(0x80 | (c & 0x3F));
    }
}

bool same_tag(const char* a, const char* b)
{
    for (;; ++a, ++b)
    {
        const char x = *a == '_' ? '-' : *a, y = *b == '_' ? '-' : *b;
        if ((x | 0x20) != (y | 0x20))
            return false;
        if (!x)
            return true;
    }
}

// Compares a key of length n against a blob entry.
int compare_key(const unsigned char* blob, uint32_t offset, const char* key, size_t n)
{
    const unsigned len = blob[offset];
    const int c = memcmp(blob + offset + 1, key, std::min<size_t>(len, n));
    if (c)
        return c;
    return len < n ? -1 : len > n ? 1 : 0;
}

// The entry for `key`, as its offset into the blob, or -1.
long find_entry(const unsigned char* blob, const uint32_t* index, uint32_t count, const char* key, size_t n)
{
    long lo = 0, hi = (long)count - 1;
    while (lo <= hi)
    {
        const long mid = (lo + hi) / 2;
        const int c = compare_key(blob, index[mid], key, n);
        if (c == 0)
            return (long)index[mid];
        if (c < 0)
            lo = mid + 1;
        else
            hi = mid - 1;
    }
    return -1;
}

inline unsigned nibble(const unsigned char* p, size_t i)
{
    return (i & 1) ? (p[i / 2] & 15u) : (p[i / 2] >> 4);
}

} // namespace

void register_patterns(const Patterns* p)
{
    for (const Patterns*& e : all())
        if (strcmp(e->lang, p->lang) == 0)
        {
            e = p;
            return;
        }
    all().push_back(p);
}

const Patterns* find(const char* lang)
{
    if (!lang || !*lang)
        return nullptr;
    char   buf[32];
    size_t n = strlen(lang);
    if (n >= sizeof(buf))
        return nullptr;
    memcpy(buf, lang, n + 1);
    for (;;)
    {
        for (const Patterns* p : all())
            if (same_tag(buf, p->lang))
                return p;
        while (n > 0 && buf[n - 1] != '-' && buf[n - 1] != '_')
            --n;
        if (n <= 1)
            return nullptr;
        buf[n - 1] = 0;
        --n;
    }
}

void hyphenate(const Patterns& p, const char32_t* w, size_t n, uint8_t* allowed)
{
    for (size_t i = 0; i <= n; ++i)
        allowed[i] = 0;
    if (n < (size_t)(p.left_min + p.right_min))
        return;

    // The word lower-cased, with its edges marked: ".word.".
    std::vector<char32_t> t;
    t.reserve(n + 2);
    t.push_back('.');
    for (size_t i = 0; i < n; ++i)
        t.push_back((char32_t)ucase::to_lower((uint32_t)w[i]));
    t.push_back('.');
    const size_t m = t.size();

    // Cumulative UTF-8 offsets, so that a key is a slice of one string.
    std::string utf8;
    std::vector<size_t> off(m + 1, 0);
    for (size_t i = 0; i < m; ++i)
    {
        off[i] = utf8.size();
        put_utf8(utf8, t[i]);
    }
    off[m] = utf8.size();

    // A whole word with its own break points overrides the patterns.
    if (p.exc_count)
    {
        const std::string word = utf8.substr(off[1], off[m - 1] - off[1]);
        const long e = find_entry(p.exc_blob, p.exc_index, p.exc_count, word.data(), word.size());
        if (e >= 0)
        {
            const unsigned len = p.exc_blob[e];
            const unsigned char* gaps = p.exc_blob + e + 1 + len;
            for (size_t i = 1; i < n; ++i)
                allowed[i] = nibble(gaps, i - 1) ? 1 : 0;
            return;
        }
    }

    std::vector<uint8_t> level(m + 1, 0);
    for (size_t i = 0; i < m; ++i)
    {
        const size_t longest = std::min<size_t>(p.max_len, m - i);
        for (size_t len = 1; len <= longest; ++len)
        {
            const long e = find_entry(p.blob, p.index, p.count, utf8.data() + off[i], off[i + len] - off[i]);
            if (e < 0)
                continue;
            const unsigned klen = p.blob[e];
            const unsigned char* digits = p.blob + e + 1 + klen;
            for (size_t k = 0; k <= len; ++k)
            {
                const uint8_t d = (uint8_t)nibble(digits, k);
                if (d > level[i + k])
                    level[i + k] = d;
            }
        }
    }

    // level[j] is the gap before t[j]; t[1] is the word's first character, so the
    // gap before word character i is level[i + 1], odd meaning a break.
    for (size_t i = (size_t)p.left_min; i + p.right_min <= n; ++i)
        allowed[i] = (level[i + 1] & 1) ? 1 : 0;
}

} // namespace hyph
} // namespace dil

#endif // DIL_TEXT_HYPHEN
