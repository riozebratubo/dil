// Probe: does a global replace over a long input finish, or stop part-way?
#include "dil/runtime/dil_regex.h"
#include <cstdio>
#include <string>

int main()
{
    for (const char* pat : { "b", "\\s", "\\s+", " +", "[ ]+" })
    {
        dil::Regex t = dil::regex_runtime(pat, "g");
        std::printf("sanity /%s/g on 'ab  ab': '%s' (valid=%d err=%s)\n", pat,
                    dil::regex_replace("ab  ab", t, "_", true).c_str(), (int)t.valid, t.error.c_str());
    }
    dil::Regex re = dil::regex_runtime(" +", "g");
    int fails = 0;
    for (size_t words : { 1000u, 100000u, 400000u })
    {
        std::string s;
        for (size_t i = 0; i < words; ++i) s += "ab  ";
        const std::string r = dil::regex_replace(s, re, " ", true);
        size_t doubles = 0;
        for (size_t i = 1; i < r.size(); ++i) doubles += (r[i] == ' ' && r[i - 1] == ' ');
        std::printf("%-6s %zu words (%zu bytes): %zu double spaces left\n", doubles ? "FAIL" : "ok", words, s.size(), doubles);
        fails += doubles != 0;
        if (words <= 1000)
        {
            const auto all = dil::regex_match_all(s, re);
            size_t held = 0;
            for (const auto& m : all) held += m.input.size();
            std::printf("       matchAll: %zu matches hold %zu bytes of input copies (subject is %zu bytes)\n", all.size(), held, s.size());
        }
    }
    return fails;
}
