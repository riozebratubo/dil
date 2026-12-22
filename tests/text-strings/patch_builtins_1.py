"""Adds the new string functions to dil/runtime/dil_builtins.cpp (one-off patch)."""
import os

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", ".."))
p = os.path.join(ROOT, "dil", "runtime", "dil_builtins.cpp")
s = open(p, encoding="utf-8").read()
here = os.path.dirname(__file__)
more = open(os.path.join(here, "builtins_more.cpp.txt"), encoding="utf-8").read()
helpers = open(os.path.join(here, "builtins_helpers.cpp.txt"), encoding="utf-8").read()


def swap(old, new):
    global s
    assert old in s, old[:60]
    s = s.replace(old, new, 1)


swap('#include "dil/runtime/dil_case.h"\n', '#include "dil/runtime/dil_unicode.h"\n')
swap('#include <stdio.h>\n#include <string.h>\n', '#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n')
swap('''bool space(char c)
{
    return c == ' ' || c == '\\t' || c == '\\n' || c == '\\r';
}
''', helpers)
swap('''// Latin, Greek and Cyrillic as well as ASCII: "ação" is "AÇÃO", and a German
// sharp s is "SS". See dil_case.h for exactly what is mapped.
std::string str_upper(const std::string& s)
{
    return ucase::upper(s);
}

std::string str_lower(const std::string& s)
{
    return ucase::lower(s);
}

std::string str_trim(const std::string& s)
{
    size_t a = 0;
    size_t b = s.size();
    while (a < b && space(s[a]))
        ++a;
    while (b > a && space(s[b - 1]))
        --b;
    return s.substr(a, b - a);
}
''', '''int str_character_count(const std::string& s)
{
    return uni::grapheme_count(s);
}

// The whole of Unicode's full case mapping: "Straße" is "STRASSE", and a
// capital sigma ending a word lower-cases to the final form.
std::string str_upper(const std::string& s)
{
    return uni::upper(s);
}

std::string str_lower(const std::string& s)
{
    return uni::lower(s);
}

std::string str_trim(const std::string& s)
{
    const size_t a = skip_space(s);
    return s.substr(a, trailing_space(s, a) - a);
}

std::string str_trim_start(const std::string& s)
{
    return s.substr(skip_space(s));
}

std::string str_trim_end(const std::string& s)
{
    return s.substr(0, trailing_space(s, 0));
}
''')
anchor = 'std::string str_arg(const std::string& s, const std::string& v)\n'
swap(anchor, more + anchor)
open(p, "w", encoding="utf-8", newline="\n").write(s)
print("patched", p)
