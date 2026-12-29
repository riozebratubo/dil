// dil::fmt's one function -- see dil_fmt.h.
//
// Its own translation unit, reached only by an app that calls dil::fmt, so
// every other app keeps none of it after --gc-sections.

#include "dil/runtime/dil_fmt.h"

#include <cstdio>

namespace dil {

// dil.h's: a number as "{value}" writes it in a .dil.
void append(std::string& s, float v);
void append(std::string& s, double v);

namespace fmtd {

namespace {

struct Spec
{
    char align = 0;      // '<' '>' '^', 0: by the value's kind
    bool zero  = false;
    int  width = 0;
    int  prec  = -1;
    char type  = 0;      // 'x' 'X' 'e', 0: plain
};

// Digits at `p`, up to `end`: their value, at most 4 of them (a width of
// thousands is a mistake, not a wish). -1 for none.
int number(const char*& p, const char* end)
{
    if (p == end || *p < '0' || *p > '9')
        return -1;
    int v = 0, n = 0;
    while (p != end && *p >= '0' && *p <= '9' && n < 4)
    {
        v = v * 10 + (*p - '0');
        ++p;
        ++n;
    }
    return v;
}

// What is after the ':' up to `end`. False when it is not a spec.
bool parse_spec(const char* p, const char* end, Spec& s)
{
    if (p != end && (*p == '<' || *p == '>' || *p == '^'))
        s.align = *p++;
    if (p != end && *p == '0')
    {
        s.zero = true;
        ++p;
    }
    if (const int w = number(p, end); w >= 0)
        s.width = w;
    if (p != end && *p == '.')
    {
        ++p;
        s.prec = number(p, end);
        if (s.prec < 0)
            return false;
    }
    if (p != end && (*p == 'x' || *p == 'X' || *p == 'e'))
        s.type = *p++;
    return p == end;
}

size_t code_points(const char* p, size_t n)
{
    size_t c = 0;
    for (size_t i = 0; i < n; ++i)
        c += ((unsigned char)p[i] & 0xC0) != 0x80;
    return c;
}

// The bytes the first `count` code points of p[0..n) take.
size_t bytes_of(const char* p, size_t n, size_t count)
{
    size_t i = 0;
    for (; i < n; ++i)
        if (((unsigned char)p[i] & 0xC0) != 0x80)
        {
            if (count == 0)
                break;
            --count;
        }
    return i;
}

// `body` into `out`, padded to the spec's width. `numeric`: zeros go after
// the sign, and the side it leans to by default is the right.
void put(std::string& out, const char* body, size_t n, const Spec& s, bool numeric)
{
    const size_t have = code_points(body, n);
    const size_t pad  = (size_t)s.width > have ? (size_t)s.width - have : 0;
    if (pad == 0)
    {
        out.append(body, n);
        return;
    }
    if (numeric && s.zero && s.align == 0)
    {
        const size_t sign = n > 0 && (body[0] == '-' || body[0] == '+') ? 1 : 0;
        out.append(body, sign);
        out.append(pad, '0');
        out.append(body + sign, n - sign);
        return;
    }
    const char   align = s.align ? s.align : numeric ? '>' : '<';
    const size_t left  = align == '>' ? pad : align == '^' ? pad / 2 : 0;
    out.append(left, ' ');
    out.append(body, n);
    out.append(pad - left, ' ');
}

// One value. False when the spec does not go with it.
bool put_arg(std::string& out, const Arg& a, const Spec& s)
{
    char buf[400];
    int  n = 0;
    switch (a.kind)
    {
    case Arg::Bool:
        if (s.type || s.prec >= 0)
            return false;
        put(out, a.i ? "true" : "false", a.i ? 4 : 5, s, false);
        return true;
    case Arg::Char:
        if (s.type || s.prec >= 0)
            return false;
        buf[0] = (char)a.i;
        put(out, buf, 1, s, false);
        return true;
    case Arg::Text:
    {
        if (s.type)
            return false;
        const size_t n_text = s.prec >= 0 ? bytes_of(a.s.p, a.s.n, (size_t)s.prec) : a.s.n;
        put(out, a.s.p, n_text, s, false);
        return true;
    }
    case Arg::Int:
    case Arg::UInt:
        if (s.type == 'e')
            return false;
        if (s.prec >= 0)
        {
            // An int where a real is written (`{:.1}` for a size that is
            // sometimes whole): as the real it is.
            n = snprintf(buf, sizeof buf, "%.*f", s.prec > 100 ? 100 : s.prec,
                         a.kind == Arg::Int ? (double)a.i : (double)a.u);
            break;
        }
        if (s.type == 'x' || s.type == 'X')
        {
            // A negative one as its sign and its size, not as the 64 bits it is held in.
            const bool     neg = a.kind == Arg::Int && a.i < 0;
            const uint64_t u   = neg ? (uint64_t)0 - (uint64_t)a.i : a.u;
            n = snprintf(buf, sizeof buf, s.type == 'x' ? "%s%llx" : "%s%llX", neg ? "-" : "",
                         (unsigned long long)u);
        }
        else if (a.kind == Arg::Int)
            n = snprintf(buf, sizeof buf, "%lld", (long long)a.i);
        else
            n = snprintf(buf, sizeof buf, "%llu", (unsigned long long)a.u);
        break;
    case Arg::Real:
    case Arg::Float:
        if (s.type == 'x' || s.type == 'X')
            return false;
        if (s.type == 'e')
            n = snprintf(buf, sizeof buf, "%.*e", s.prec < 0 ? 6 : s.prec > 100 ? 100 : s.prec, a.d);
        else if (s.prec >= 0)
            n = snprintf(buf, sizeof buf, "%.*f", s.prec > 100 ? 100 : s.prec, a.d);
        else
        {
            // As the .dil writes it.
            std::string t;
            if (a.kind == Arg::Float)
                append(t, (float)a.d);
            else
                append(t, a.d);
            put(out, t.data(), t.size(), s, true);
            return true;
        }
        break;
    }
    if (n < 0)
        return false;
    put(out, buf, (size_t)n < sizeof buf ? (size_t)n : sizeof buf - 1, s, true);
    return true;
}

} // namespace

void format(std::string& out, std::string_view pattern, const Arg* args, size_t count)
{
    const char* p    = pattern.data();
    const char* end  = p + pattern.size();
    size_t      next = 0;   // which value a plain {} takes
    out.reserve(out.size() + pattern.size() + count * 8);
    while (p != end)
    {
        // Up to the next brace, as it is.
        const char* q = p;
        while (q != end && *q != '{' && *q != '}')
            ++q;
        out.append(p, (size_t)(q - p));
        if (q == end)
            break;
        if (q + 1 != end && q[1] == *q)   // {{ and }}
        {
            out += *q;
            p = q + 2;
            continue;
        }
        if (*q == '}')   // one alone: as it stands
        {
            out += '}';
            p = q + 1;
            continue;
        }
        const char* close = q + 1;
        while (close != end && *close != '}' && *close != '{')
            ++close;
        if (close == end || *close != '}')   // never closed: as it stands
        {
            out.append(q, (size_t)(close - q));
            p = close;
            continue;
        }
        // q ... close is one place: {[index][:spec]}
        const char* at    = q + 1;
        const int   index = number(at, close);
        Spec        spec;
        bool        ok    = true;
        if (at != close)
            ok = *at == ':' && parse_spec(at + 1, close, spec);
        const size_t which = index >= 0 ? (size_t)index : next;
        if (index < 0)
            ++next;
        const size_t mark = out.size();
        if (!ok || which >= count || !put_arg(out, args[which], spec))
        {
            out.resize(mark);
            out.append(q, (size_t)(close + 1 - q));
        }
        p = close + 1;
    }
}

} // namespace fmtd
} // namespace dil
