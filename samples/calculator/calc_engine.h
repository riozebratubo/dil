// samples/calculator: the engine behind the keys -- an expression held as a
// list of tokens, parsed with precedence, evaluated in double, and written out
// in the active language's separators.
//
// A token is what one key adds and one Backspace takes away:
//
//   "0".."9" "." "E"                 a number literal (E is the exponent key)
//   "+" "-" "*" "/" "^"              infix; "-" is also unary minus
//   "(" ")"                          parentheses
//   "%" "!" "sq" "cube" "inv"        postfix: /100, factorial, x², x³, x⁻¹
//   "pi" "e" "Ans"                   constants
//   "sin(" "cos(" "tan(" "asin(" "acos(" "atan(" "ln(" "log(" "log2("
//   "sqrt(" "cbrt(" "abs(" "exp(" "pow10(" "pow2("
//                                    a function and its opening parenthesis
//
// A value next to a value multiplies (2π, 3(4), )sin(), and parentheses left
// open at the end are closed, so the live preview has something to show while
// the expression is still being typed.
#pragma once

#include "dil/runtime/dil_i18n.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

namespace calc {

using Tokens = std::vector<std::string>;

constexpr double kPi = 3.14159265358979323846;
constexpr double kE  = 2.71828182845904523536;

enum class Err { None, Syntax, DivZero, Domain, Overflow };

struct Result
{
    double value = 0.0;
    Err    err   = Err::None;
};

// ---------------------------------------------------------------- tokens ---

inline bool is_digit_tok(const std::string& t) { return t.size() == 1 && t[0] >= '0' && t[0] <= '9'; }
inline bool is_num_tok(const std::string& t) { return is_digit_tok(t) || t == "." || t == "E"; }
inline bool is_func_tok(const std::string& t) { return t.size() > 1 && t.back() == '('; }
inline bool is_postfix_tok(const std::string& t)
{
    return t == "%" || t == "!" || t == "sq" || t == "cube" || t == "inv";
}
inline bool is_const_tok(const std::string& t) { return t == "pi" || t == "e" || t == "Ans"; }
inline bool is_infix_tok(const std::string& t) { return t == "+" || t == "-" || t == "*" || t == "/" || t == "^"; }

// Whether a value ends at this token (so a value after it multiplies).
inline bool ends_value(const std::string& t)
{
    return is_num_tok(t) || t == ")" || is_postfix_tok(t) || is_const_tok(t);
}
// Whether a value starts at this token.
inline bool starts_value(const std::string& t)
{
    return is_num_tok(t) || t == "(" || is_func_tok(t) || is_const_tok(t);
}

// --------------------------------------------------------------- parsing ---

struct Parser
{
    const Tokens& t;
    size_t        i = 0;
    bool          deg;
    double        ans;
    Err           err = Err::None;

    Parser(const Tokens& toks, bool degrees, double last) : t(toks), deg(degrees), ans(last) {}

    bool        at_end() const { return i >= t.size(); }
    const std::string& peek() const
    {
        static const std::string none;
        return i < t.size() ? t[i] : none;
    }

    void fail(Err e)
    {
        if (err == Err::None)
            err = e;
    }

    // expr := term (('+'|'-') term)*
    double expr()
    {
        double v = term();
        while (!at_end() && err == Err::None && (peek() == "+" || peek() == "-"))
        {
            const bool plus = peek() == "+";
            ++i;
            const double r = term();
            v = plus ? v + r : v - r;
        }
        return v;
    }

    // term := unary (('*'|'/'|implicit) unary)*
    double term()
    {
        double v = unary();
        while (!at_end() && err == Err::None)
        {
            const std::string& p = peek();
            if (p == "*" || p == "/")
            {
                const bool mul = p == "*";
                ++i;
                const double r = unary();
                if (!mul && r == 0.0)
                {
                    fail(Err::DivZero);
                    return 0.0;
                }
                v = mul ? v * r : v / r;
            }
            else if (starts_value(p) && i > 0 && ends_value(t[i - 1]))
                v *= unary();
            else
                break;
        }
        return v;
    }

    // unary := ('-'|'+') unary | power
    double unary()
    {
        if (peek() == "-")
        {
            ++i;
            return -unary();
        }
        if (peek() == "+")
        {
            ++i;
            return unary();
        }
        return power();
    }

    // power := postfix ('^' unary)?   -- right associative, binds tighter than
    // unary minus on its left: -2^2 = -4, as a scientific calculator does.
    double power()
    {
        double b = postfix();
        if (peek() == "^")
        {
            ++i;
            const double x = unary();
            const double r = std::pow(b, x);
            if (std::isnan(r))
                fail(Err::Domain);
            return r;
        }
        return b;
    }

    static double factorial(double x, Err& e)
    {
        if (x < 0 && x == std::floor(x))
        {
            e = Err::Domain;
            return 0.0;
        }
        if (x > 170.5)
        {
            e = Err::Overflow;
            return 0.0;
        }
        if (x == std::floor(x))
        {
            double f = 1.0;
            for (int k = 2; k <= (int)x; ++k)
                f *= k;
            return f;
        }
        return std::tgamma(x + 1.0);
    }

    double postfix()
    {
        double v = primary();
        while (!at_end() && err == Err::None)
        {
            const std::string& p = peek();
            if (p == "%")
                v /= 100.0;
            else if (p == "sq")
                v = v * v;
            else if (p == "cube")
                v = v * v * v;
            else if (p == "inv")
            {
                if (v == 0.0)
                {
                    fail(Err::DivZero);
                    return 0.0;
                }
                v = 1.0 / v;
            }
            else if (p == "!")
            {
                Err e = Err::None;
                v = factorial(v, e);
                if (e != Err::None)
                    fail(e);
            }
            else
                break;
            ++i;
        }
        return v;
    }

    double number()
    {
        std::string s;
        while (!at_end() && is_num_tok(peek()))
        {
            const std::string& p = peek();
            if (p == "E")
            {
                s += 'e';
                ++i;
                // The exponent's own sign belongs to it: 1E-5.
                if (peek() == "-" || peek() == "+")
                {
                    s += peek();
                    ++i;
                }
                continue;
            }
            s += p;
            ++i;
        }
        if (s == "." || s.empty())
        {
            fail(Err::Syntax);
            return 0.0;
        }
        if (s.back() == 'e' || s.back() == '-' || s.back() == '+')
            s += '0';
        return std::strtod(s.c_str(), nullptr);
    }

    double to_rad(double x) const { return deg ? x * (kPi / 180.0) : x; }
    double from_rad(double x) const { return deg ? x * (180.0 / kPi) : x; }

    // Degrees land on the exact values where a person expects them: sin 180 is
    // 0, cos 90 is 0, tan 45 is 1, and tan 90 has none.
    double trig(const std::string& f, double x)
    {
        if (deg && (f == "sin(" || f == "cos(" || f == "tan("))
        {
            double a = std::fmod(x, 360.0);
            if (a < 0)
                a += 360.0;
            if (f == "tan(")
            {
                if (std::fmod(a, 180.0) == 90.0)
                {
                    fail(Err::Domain);
                    return 0.0;
                }
                if (std::fmod(a, 180.0) == 0.0)
                    return 0.0;
                if (a == 45.0 || a == 225.0)
                    return 1.0;
                if (a == 135.0 || a == 315.0)
                    return -1.0;
            }
            const double s = f == "sin(" ? a : a + 90.0;     // cos is sin a quarter on
            const double m = std::fmod(s, 360.0);
            if (m == 0.0 || m == 180.0)
                return 0.0;
            if (m == 90.0)
                return 1.0;
            if (m == 270.0)
                return -1.0;
            if (m == 30.0 || m == 150.0)
                return 0.5;
            if (m == 210.0 || m == 330.0)
                return -0.5;
        }
        // pi in radians is not quite pi: sin pi comes out 1.2e-16, which is 0.
        if (f == "sin(" || f == "cos(")
        {
            const double v = f == "sin(" ? std::sin(to_rad(x)) : std::cos(to_rad(x));
            return std::fabs(v) < 1e-14 ? 0.0 : v;
        }
        if (f == "tan(")
        {
            const double c = std::cos(to_rad(x));
            if (std::fabs(c) < 1e-15)
            {
                fail(Err::Domain);
                return 0.0;
            }
            return std::tan(to_rad(x));
        }
        if (x < -1.0 || x > 1.0)
        {
            if (f != "atan(")
            {
                fail(Err::Domain);
                return 0.0;
            }
        }
        if (f == "asin(")
            return from_rad(std::asin(x));
        if (f == "acos(")
            return from_rad(std::acos(x));
        return from_rad(std::atan(x));
    }

    double apply(const std::string& f, double x)
    {
        if (f == "sin(" || f == "cos(" || f == "tan(" || f == "asin(" || f == "acos(" || f == "atan(")
            return trig(f, x);
        if (f == "ln(" || f == "log(" || f == "log2(")
        {
            if (x <= 0.0)
            {
                fail(Err::Domain);
                return 0.0;
            }
            return f == "ln(" ? std::log(x) : f == "log(" ? std::log10(x) : std::log2(x);
        }
        if (f == "sqrt(")
        {
            if (x < 0.0)
            {
                fail(Err::Domain);
                return 0.0;
            }
            return std::sqrt(x);
        }
        if (f == "cbrt(")
            return std::cbrt(x);
        if (f == "abs(")
            return std::fabs(x);
        if (f == "exp(")
            return std::exp(x);
        if (f == "pow10(")
            return std::pow(10.0, x);
        if (f == "pow2(")
            return std::pow(2.0, x);
        // "(" alone: grouping.
        return x;
    }

    double primary()
    {
        if (at_end())
        {
            fail(Err::Syntax);
            return 0.0;
        }
        const std::string& p = peek();
        if (is_num_tok(p))
            return number();
        if (p == "pi")
        {
            ++i;
            return kPi;
        }
        if (p == "e")
        {
            ++i;
            return kE;
        }
        if (p == "Ans")
        {
            ++i;
            return ans;
        }
        if (p == "(" || is_func_tok(p))
        {
            const std::string f = p;
            ++i;
            const double x = expr();
            if (peek() == ")")
                ++i;
            else if (!at_end())
                fail(Err::Syntax);
            // An open parenthesis at the very end closes itself.
            return apply(f, x);
        }
        fail(Err::Syntax);
        return 0.0;
    }
};

inline Result evaluate(const Tokens& toks, bool degrees, double ans)
{
    Result r;
    if (toks.empty())
        return r;
    Parser p(toks, degrees, ans);
    r.value = p.expr();
    if (p.err == Err::None && !p.at_end())
        p.fail(Err::Syntax);
    r.err = p.err;
    if (r.err == Err::None)
    {
        if (std::isnan(r.value))
            r.err = Err::Domain;
        else if (std::isinf(r.value))
            r.err = Err::Overflow;
    }
    return r;
}

// The preview evaluates what has been typed so far: an operator or a function
// left hanging at the end is dropped rather than called an error.
inline Result preview(Tokens toks, bool degrees, double ans)
{
    while (!toks.empty() && (is_infix_tok(toks.back()) || toks.back() == "E"))
        toks.pop_back();
    return evaluate(toks, degrees, ans);
}

// Whether the expression is more than a number on its own, so a preview line
// would say something the main line does not.
inline bool has_operation(const Tokens& toks)
{
    for (size_t k = 0; k < toks.size(); ++k)
    {
        const std::string& t = toks[k];
        if (is_num_tok(t))
            continue;
        if (t == "-" && k == 0)
            continue;
        return true;
    }
    return false;
}

// ---------------------------------------------------------- formatting ---

// The active language's separators, read off the locale's own writing of
// 1000.5 so they follow whatever dil::i18n has active.
struct Separators
{
    std::string decimal = ".";
    std::string group   = ",";
};

inline Separators separators()
{
    Separators s;
    const std::string w = dil::i18n::format_number(1000.5, 1);   // "1,000.5", "1.000,5", "1 000,5"
    const size_t d = w.rfind('5');
    if (w.size() < 6 || w[0] != '1' || d == std::string::npos)
        return s;                                                // native digits: keep the ASCII forms
    const size_t z = w.find("000");
    if (z == std::string::npos || z + 3 > d)
        return s;
    s.group   = w.substr(1, z - 1);
    s.decimal = w.substr(z + 3, d - (z + 3));
    // A no-break or narrow no-break space draws as a plain one: the display
    // face need not have either.
    if (s.group == "\xC2\xA0" || s.group == "\xE2\x80\xAF" || s.group == "\xE2\x80\x89")
        s.group = " ";
    if (s.decimal.empty())
        s.decimal = ".";
    return s;
}

// A result as tokens: up to 12 significant digits, the float noise of
// 0.1 + 0.2 rounded away, and E notation for the very large and very small.
inline Tokens tokens_of(double v)
{
    Tokens out;
    if (v == 0.0 || std::fabs(v) < 1e-300)
        v = 0.0;
    char b[64];
    const double a = std::fabs(v);
    if (a != 0.0 && (a >= 1e12 || a < 1e-9))
    {
        snprintf(b, sizeof b, "%.10e", v);
        // Trim the mantissa's trailing zeros: 1.5000000000e+15 -> 1.5e15.
        std::string s = b;
        const size_t ep = s.find('e');
        std::string man = s.substr(0, ep);
        std::string ex  = s.substr(ep + 1);
        if (man.find('.') != std::string::npos)
        {
            while (!man.empty() && man.back() == '0')
                man.pop_back();
            if (!man.empty() && man.back() == '.')
                man.pop_back();
        }
        int e = std::atoi(ex.c_str());
        for (char ch : man)
            out.push_back(std::string(1, ch));
        out.push_back("E");
        const std::string es = std::to_string(e);
        for (char ch : es)
            out.push_back(std::string(1, ch));
        return out;
    }
    snprintf(b, sizeof b, "%.12g", v);
    std::string s = b;
    if (s.find('e') != std::string::npos)        // %.12g chose E itself (1e-5 .. 1e-9)
    {
        // Twelve significant digits written out in full: 0.0000012345.
        int places = 11 - (int)std::floor(std::log10(a));
        if (places > 24)
            places = 24;
        snprintf(b, sizeof b, "%.*f", places, v);
        s = b;
        while (s.back() == '0')
            s.pop_back();
        if (s.back() == '.')
            s.pop_back();
    }
    if (s == "-0")
        s = "0";
    for (char ch : s)
        out.push_back(std::string(1, ch));
    return out;
}

// What a token looks like on the display, in the active language.
inline std::string glyph(const std::string& t, const Separators& sep)
{
    if (t == ".")      return sep.decimal;
    if (t == "*")      return "\xC3\x97";            // ×
    if (t == "/")      return "\xC3\xB7";            // ÷
    if (t == "-")      return "\xE2\x88\x92";        // −
    if (t == "^")      return "^";
    if (t == "pi")     return "\xCF\x80";            // π
    if (t == "sq")     return "\xC2\xB2";            // ²
    if (t == "cube")   return "\xC2\xB3";            // ³
    if (t == "inv")    return "\xE2\x81\xBB\xC2\xB9";// ⁻¹
    if (t == "E")      return "E";
    if (t == "sqrt(")  return "\xE2\x88\x9A(";       // √(
    if (t == "cbrt(")  return "\xE2\x88\x9B(";       // ∛(
    if (t == "asin(")  return "sin\xE2\x81\xBB\xC2\xB9(";
    if (t == "acos(")  return "cos\xE2\x81\xBB\xC2\xB9(";
    if (t == "atan(")  return "tan\xE2\x81\xBB\xC2\xB9(";
    if (t == "abs(")   return "abs(";
    if (t == "exp(")   return "e^(";
    if (t == "pow10(") return "10^(";
    if (t == "pow2(")  return "2^(";
    if (t == "log2(")  return "log\xE2\x82\x82(";    // log₂(
    return t;
}

inline std::vector<std::string> glyphs(const Tokens& toks)
{
    const Separators sep = separators();
    std::vector<std::string> out;
    out.reserve(toks.size());
    for (const std::string& t : toks)
        out.push_back(glyph(t, sep));
    return out;
}

// The digit-group separator that follows each token, or "": after an integer
// digit with a whole multiple of three integer digits still to come.
inline std::vector<std::string> suffixes(const Tokens& toks)
{
    const Separators sep = separators();
    std::vector<std::string> out(toks.size());
    size_t k = 0;
    while (k < toks.size())
    {
        if (!is_digit_tok(toks[k]))
        {
            ++k;
            continue;
        }
        // An exponent's digits are not grouped.
        if (k > 0 && (toks[k - 1] == "E" || (toks[k - 1] == "-" && k > 1 && toks[k - 2] == "E")))
        {
            while (k < toks.size() && is_digit_tok(toks[k]))
                ++k;
            continue;
        }
        size_t end = k;
        while (end < toks.size() && is_digit_tok(toks[end]))
            ++end;
        const size_t n = end - k;
        for (size_t j = k; j + 1 < end; ++j)
        {
            const size_t left = end - j - 1;
            if (left % 3 == 0)
                out[j] = sep.group;
        }
        (void)n;
        k = end;
        // The fraction after a decimal point stays ungrouped.
        if (k < toks.size() && toks[k] == ".")
        {
            ++k;
            while (k < toks.size() && is_digit_tok(toks[k]))
                ++k;
        }
    }
    return out;
}

// A token list written out whole, separators and all: the history rows.
inline std::string pretty(const Tokens& toks)
{
    const std::vector<std::string> g = glyphs(toks);
    const std::vector<std::string> s = suffixes(toks);
    std::string out;
    for (size_t k = 0; k < g.size(); ++k)
        out += g[k] + s[k];
    return out;
}

inline std::string format(double v) { return pretty(tokens_of(v)); }

inline const char* error_text(Err e)
{
    switch (e)
    {
    case Err::DivZero:  return "Can't divide by zero";
    case Err::Domain:   return "Not a number";
    case Err::Overflow: return "Too large";
    case Err::Syntax:   return "Incomplete expression";
    default:            return "";
    }
}

// ------------------------------------------------------------ text form ---

// Tokens to and from one string, for the history kept in Settings: tokens
// never hold a space.
inline std::string join(const Tokens& toks)
{
    std::string s;
    for (size_t k = 0; k < toks.size(); ++k)
    {
        if (k)
            s += ' ';
        s += toks[k];
    }
    return s;
}

inline Tokens split(const std::string& s)
{
    Tokens out;
    std::string cur;
    for (char ch : s)
    {
        if (ch == ' ')
        {
            if (!cur.empty())
                out.push_back(cur);
            cur.clear();
        }
        else
            cur += ch;
    }
    if (!cur.empty())
        out.push_back(cur);
    return out;
}

// The numbers that throw confetti.
inline bool is_fun(double v)
{
    static const double fun[] = { 42.0, 1337.0, 8008.0, 31337.0, 7777777.0 };
    for (double f : fun)
        if (v == f)
            return true;
    return std::fabs(v - kPi) < 1e-9 || std::fabs(v - kE) < 1e-9;
}

// ---------------------------------------------------------------- keys ---

// What the screen holds between presses. Numbers that must survive exactly --
// the last answer, the memory -- are kept as text: a DIL `real` is a float.
struct State
{
    Tokens      tokens;
    bool        just = false;        // the tokens are a result just shown
    bool        deg  = true;
    std::string ans  = "0";
    std::string mem  = "";           // "" when the memory is empty
};

enum class Outcome { Edited, Evaluated, Fun, Error, Ignored };

struct Report
{
    Outcome     outcome = Outcome::Edited;
    std::string error;               // Outcome::Error
    std::string expr;                // the expression an `=` evaluated, as tokens
    std::string raw;                 // its value, %.17g
};

inline std::string raw_of(double v)
{
    char b[40];
    snprintf(b, sizeof b, "%.17g", v);
    return b;
}

inline double value_of(const std::string& raw) { return raw.empty() ? 0.0 : std::strtod(raw.c_str(), nullptr); }

// Where the number literal at the end starts (tokens.size() when there is none).
inline size_t literal_start(const Tokens& t)
{
    size_t j = t.size();
    while (j > 0)
    {
        const std::string& p = t[j - 1];
        if (is_num_tok(p))
            --j;
        else if ((p == "-" || p == "+") && j >= 2 && t[j - 2] == "E")
            --j;                                  // the sign of an exponent
        else
            break;
    }
    return j;
}

inline bool literal_has(const Tokens& t, const char* what)
{
    for (size_t k = literal_start(t); k < t.size(); ++k)
        if (t[k] == what)
            return true;
    return false;
}

inline int open_parens(const Tokens& t)
{
    int n = 0;
    for (const std::string& p : t)
    {
        if (p == "(" || is_func_tok(p))
            ++n;
        else if (p == ")")
            --n;
    }
    return n;
}

inline void append_all(Tokens& t, const Tokens& more) { t.insert(t.end(), more.begin(), more.end()); }

// Text pasted in: digits, either decimal mark, the operators in their ASCII
// and their display forms. Group separators and spaces are skipped; anything
// else ends the paste. Whether anything was taken.
inline bool paste(State& s, const std::string& text)
{
    const Separators sep = separators();
    Tokens got;
    size_t k = 0;
    auto at = [&](const char* u) { return text.compare(k, std::strlen(u), u) == 0; };
    while (k < text.size())
    {
        const char ch = text[k];
        if (ch >= '0' && ch <= '9')                 { got.push_back(std::string(1, ch)); ++k; }
        else if (at(sep.decimal.c_str()))           { got.push_back("."); k += sep.decimal.size(); }
        else if (ch == '.')                         { got.push_back("."); ++k; }
        else if (sep.group != " " && at(sep.group.c_str())) k += sep.group.size();
        else if (ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r') ++k;
        else if (ch == '+' || ch == '-' || ch == '*' || ch == '/' || ch == '^' || ch == '(' || ch == ')' || ch == '%' || ch == '!')
                                                    { got.push_back(std::string(1, ch)); ++k; }
        else if (ch == 'x' || ch == 'X')            { got.push_back("*"); ++k; }
        else if (ch == 'e' || ch == 'E')            { got.push_back("E"); ++k; }
        else if (at("\xC3\x97"))                    { got.push_back("*"); k += 2; }
        else if (at("\xC3\xB7"))                    { got.push_back("/"); k += 2; }
        else if (at("\xE2\x88\x92"))                { got.push_back("-"); k += 3; }
        else if (at("\xCF\x80"))                    { got.push_back("pi"); k += 2; }
        else break;
    }
    if (got.empty())
        return false;
    if (s.just)
        s.tokens.clear();
    s.just = false;
    append_all(s.tokens, got);
    return true;
}

// One key. `id` is the token the key writes, or a command: AC back neg = EE
// MC MR M+ M- rand root deg.
inline Report press(State& s, const std::string& id)
{
    Report r;
    Tokens& t = s.tokens;
    const bool was_just = s.just;
    s.just = false;

    auto value_now = [&]() -> Result { return preview(t, s.deg, value_of(s.ans)); };

    if (id == "AC")
    {
        t.clear();
        return r;
    }
    if (id == "back")
    {
        if (was_just)
            t.clear();
        else if (!t.empty())
            t.pop_back();
        return r;
    }
    if (id == "deg")
    {
        s.deg = !s.deg;
        s.just = was_just;
        return r;
    }
    if (id == "MC")
    {
        s.mem.clear();
        s.just = was_just;
        return r;
    }
    if (id == "M+" || id == "M-")
    {
        const Result v = value_now();
        if (v.err != Err::None || t.empty())
        {
            r.outcome = Outcome::Ignored;
            s.just = was_just;
            return r;
        }
        const double m = value_of(s.mem) + (id == "M+" ? v.value : -v.value);
        s.mem = raw_of(m);
        s.just = was_just;
        return r;
    }

    // A value key after a result starts a new expression; an operator after a
    // result carries on from it.
    const bool starts_new = is_digit_tok(id) || id == "." || id == "pi" || id == "e" || id == "Ans" ||
                            id == "MR" || id == "rand" || id == "(";
    if (was_just && starts_new)
        t.clear();

    if (is_func_tok(id))
    {
        if (was_just && !t.empty())
        {
            // sin after a result is sin of the result.
            Tokens w;
            w.push_back(id);
            append_all(w, t);
            w.push_back(")");
            t = w;
            return r;
        }
        t.push_back(id);
        return r;
    }
    if (is_digit_tok(id))
    {
        // A lone 0 does not take more zeros in front of a number: 007 is 7.
        const size_t j = literal_start(t);
        if (t.size() == j + 1 && t[j] == "0")
            t.pop_back();
        t.push_back(id);
        return r;
    }
    if (id == ".")
    {
        if (literal_has(t, ".") || literal_has(t, "E"))
            return r.outcome = Outcome::Ignored, r;
        if (t.empty() || !is_digit_tok(t.back()))
            t.push_back("0");
        t.push_back(".");
        return r;
    }
    if (id == "EE")
    {
        if (t.empty() || !is_digit_tok(t.back()) || literal_has(t, "E"))
            return r.outcome = Outcome::Ignored, r;
        t.push_back("E");
        return r;
    }
    if (id == "pi" || id == "e" || id == "Ans")
    {
        t.push_back(id);
        return r;
    }
    if (id == "MR" || id == "rand")
    {
        double v = 0.0;
        if (id == "MR")
        {
            if (s.mem.empty())
                return r.outcome = Outcome::Ignored, r;
            v = value_of(s.mem);
        }
        else
            v = (double)(std::rand() % 1000000) / 1000000.0;
        // A number after a value is a product: say so, rather than run the digits together.
        if (!t.empty() && ends_value(t.back()))
            t.push_back("*");
        Tokens n = tokens_of(v);
        if (!n.empty() && n[0] == "-")
        {
            t.push_back("(");
            append_all(t, n);
            t.push_back(")");
        }
        else
            append_all(t, n);
        return r;
    }
    if (is_infix_tok(id))
    {
        if (t.empty())
        {
            if (id == "-")
                t.push_back("-");
            else
                r.outcome = Outcome::Ignored;
            return r;
        }
        const std::string& last = t.back();
        if (last == "E" && (id == "-" || id == "+"))
        {
            t.push_back(id);
            return r;
        }
        if (is_infix_tok(last))
        {
            // A minus after another operator is a sign; anything else replaces it.
            if (id == "-" && last != "-" && last != "+")
                t.push_back("-");
            else
            {
                t.pop_back();
                if (!t.empty() && !is_infix_tok(t.back()) && t.back() != "(" && !is_func_tok(t.back()))
                    t.push_back(id);
                else if (t.empty() && id == "-")
                    t.push_back("-");
            }
            return r;
        }
        if (last == "(" || is_func_tok(last))
        {
            if (id == "-")
                t.push_back("-");
            else
                r.outcome = Outcome::Ignored;
            return r;
        }
        t.push_back(id);
        return r;
    }
    if (id == "root")
    {
        // x ʸ√ y is x to the 1/y: the key writes ^(1/ and the person the rest.
        if (t.empty() || !ends_value(t.back()))
            return r.outcome = Outcome::Ignored, r;
        t.push_back("^");
        t.push_back("(");
        t.push_back("1");
        t.push_back("/");
        return r;
    }
    if (id == "(")
    {
        t.push_back("(");
        return r;
    }
    if (id == ")")
    {
        if (open_parens(t) <= 0 || t.empty() || !ends_value(t.back()))
            return r.outcome = Outcome::Ignored, r;
        t.push_back(")");
        return r;
    }
    if (is_postfix_tok(id))
    {
        if (t.empty() || !ends_value(t.back()) || t.back() == "E")
            return r.outcome = Outcome::Ignored, r;
        t.push_back(id);
        return r;
    }
    if (id == "neg")
    {
        // ± turns the sign of the number at the end: a binary + and - swap,
        // a leading or unary minus comes and goes.
        const size_t j = literal_start(t);
        if (j == t.size())
        {
            if (t.empty() || !ends_value(t.back()))
                t.push_back("-");
            else
                r.outcome = Outcome::Ignored;
            return r;
        }
        if (j > 0 && t[j - 1] == "-")
        {
            const bool unary = j == 1 || is_infix_tok(t[j - 2]) || t[j - 2] == "(" || is_func_tok(t[j - 2]);
            if (unary)
                t.erase(t.begin() + (long)(j - 1));
            else
                t[j - 1] = "+";
            return r;
        }
        if (j > 0 && t[j - 1] == "+")
        {
            t[j - 1] = "-";
            return r;
        }
        t.insert(t.begin() + (long)j, "-");
        return r;
    }
    if (id == "=")
    {
        if (t.empty())
            return r.outcome = Outcome::Ignored, r;
        if (was_just)
        {
            s.just = true;
            return r.outcome = Outcome::Ignored, r;
        }
        Tokens full = t;
        for (int k = open_parens(t); k > 0; --k)
            full.push_back(")");
        const Result v = evaluate(full, s.deg, value_of(s.ans));
        if (v.err != Err::None)
        {
            r.outcome = Outcome::Error;
            r.error   = error_text(v.err);
            return r;
        }
        r.expr = join(full);
        r.raw  = raw_of(v.value);
        // What is shown is what is kept: the answer carries on as displayed,
        // so 0.1 + 0.2 = and then - 0.3 = is 0.
        const Tokens shown = tokens_of(v.value);
        const double kept = evaluate(shown, s.deg, 0.0).value;
        s.ans = raw_of(kept);
        t = shown;
        s.just = true;
        r.outcome = is_fun(kept) ? Outcome::Fun : Outcome::Evaluated;
        return r;
    }
    r.outcome = Outcome::Ignored;
    return r;
}

} // namespace calc
