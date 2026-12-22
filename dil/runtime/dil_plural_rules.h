// DIL internationalization: the plural families beyond dil_i18n.h's
// PluralRule, one inline function each.
//
// dilc --compile-catalog reads a .po's `Plural-Forms:` expression, recognises
// the family by evaluating it (dil_main.cpp's plural_family()), and points the
// catalog's plural_fn at one of these. Only the families an app's catalogs
// name are compiled into it: a function nothing takes the address of is not
// emitted (pay for what you use). The formulas are gettext's own
// for each language (the GNU gettext manual, "Plural forms"), over n >= 0.
#pragma once

namespace dil {
namespace i18n {
namespace plural {

// Czech, Slovak: (n==1) ? 0 : (n>=2 && n<=4) ? 1 : 2
inline int czech(int n)
{
    return n == 1 ? 0 : (n >= 2 && n <= 4) ? 1 : 2;
}

// Polish: n==1 ? 0 : n%10>=2 && n%10<=4 && (n%100<10 || n%100>=20) ? 1 : 2
inline int polish(int n)
{
    if (n == 1)
        return 0;
    const int m10 = n % 10, m100 = n % 100;
    return (m10 >= 2 && m10 <= 4 && (m100 < 10 || m100 >= 20)) ? 1 : 2;
}

// Romanian, Moldavian: n==1 ? 0 : (n==0 || (n%100>0 && n%100<20)) ? 1 : 2
inline int romanian(int n)
{
    if (n == 1)
        return 0;
    const int m100 = n % 100;
    return (n == 0 || (m100 > 0 && m100 < 20)) ? 1 : 2;
}

// Lithuanian: n%10==1 && n%100!=11 ? 0 : n%10>=2 && (n%100<10 || n%100>=20) ? 1 : 2
inline int lithuanian(int n)
{
    const int m10 = n % 10, m100 = n % 100;
    if (m10 == 1 && m100 != 11)
        return 0;
    return (m10 >= 2 && (m100 < 10 || m100 >= 20)) ? 1 : 2;
}

// Latvian: n%10==1 && n%100!=11 ? 0 : n != 0 ? 1 : 2
inline int latvian(int n)
{
    const int m10 = n % 10, m100 = n % 100;
    if (m10 == 1 && m100 != 11)
        return 0;
    return n != 0 ? 1 : 2;
}

// Slovenian (4 forms): n%100==1 ? 0 : n%100==2 ? 1 : n%100==3 || n%100==4 ? 2 : 3
inline int slovenian(int n)
{
    const int m100 = n % 100;
    return m100 == 1 ? 0 : m100 == 2 ? 1 : (m100 == 3 || m100 == 4) ? 2 : 3;
}

// Icelandic, Macedonian (2 forms): n%10!=1 || n%100==11
inline int icelandic(int n)
{
    return (n % 10 != 1 || n % 100 == 11) ? 1 : 0;
}

// Irish (5 forms): n==1 ? 0 : n==2 ? 1 : n<7 ? 2 : n<11 ? 3 : 4
inline int irish(int n)
{
    return n == 1 ? 0 : n == 2 ? 1 : n < 7 ? 2 : n < 11 ? 3 : 4;
}

// Arabic (6 forms): n==0 ? 0 : n==1 ? 1 : n==2 ? 2 : n%100>=3 && n%100<=10 ? 3 : n%100>=11 ? 4 : 5
inline int arabic(int n)
{
    const int m100 = n % 100;
    return n == 0 ? 0 : n == 1 ? 1 : n == 2 ? 2 : (m100 >= 3 && m100 <= 10) ? 3 : m100 >= 11 ? 4 : 5;
}

} // namespace plural
} // namespace i18n
} // namespace dil
