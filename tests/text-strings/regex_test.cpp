// Checks both kinds of DIL regexp -- a literal compiled by dilc and one built
// while running -- against what JavaScript (node) answers for the same
// pattern and subject: test, search, match, replace, replaceAll and split.
// Also checks that bad patterns are refused with a reason, and that a
// catastrophic pattern gives up instead of hanging. Built by regex-test.ps1.

#include "dil/runtime/dil_regex.h"

#include <stdio.h>

#include <string>
#include <vector>

#include "regex_compiled_gen.h"
#include "regex_expected.h"

static int g_pass = 0, g_fail = 0;

static std::string show(const std::vector<std::string>& v)
{
    std::string s = "[";
    for (size_t i = 0; i < v.size(); ++i)
        s += (i ? ", \"" : "\"") + v[i] + "\"";
    return s + "]";
}

template <class T>
static void same(const T& got, const T& want, const char* what, const Expected& e, const char* kind)
{
    if (got == want)
    {
        ++g_pass;
        return;
    }
    ++g_fail;
    printf("FAIL %s %s: /%s/%s on \"%s\"\n", kind, what, kCompiled[e.pattern].pattern,
           kCompiled[e.pattern].flags, e.subject);
}

static void same_list(const std::vector<std::string>& got, const std::vector<std::string>& want,
                      const char* what, const Expected& e, const char* kind)
{
    if (got == want)
    {
        ++g_pass;
        return;
    }
    ++g_fail;
    printf("FAIL %s %s: /%s/%s on \"%s\"\n    got  %s\n    want %s\n", kind, what,
           kCompiled[e.pattern].pattern, kCompiled[e.pattern].flags, e.subject, show(got).c_str(),
           show(want).c_str());
}

// Each operation on a regexp of its own, as regex_expected.js makes a new one for
// each: under g or y, test() and exec() move lastIndex.
static void run(const dil::Regex& re0, const Expected& e, const char* kind)
{
    auto fresh = [&]() { return dil::regex_fresh(re0); };
    same(dil::regex_test(fresh(), e.subject), e.test, "test", e, kind);
    same(dil::regex_search(e.subject, fresh()), e.search, "search", e, kind);
    same_list(dil::regex_match(e.subject, fresh()), e.match, "match", e, kind);
    same(dil::regex_replace(e.subject, fresh(), e.with, false), std::string(e.replace), "replace", e, kind);
    if (e.replace_all)
        same(dil::regex_replace(e.subject, fresh(), e.with, true), std::string(e.replace_all),
             "replaceAll", e, kind);
    same_list(dil::regex_split(e.subject, fresh()), e.split, "split", e, kind);

    // Four exec() calls on one regexp: lastIndex's story.
    const dil::Regex         r = fresh();
    std::vector<std::string> exec;
    for (int k = 0; k < 4; ++k)
    {
        const dil::RegexMatch m = dil::regex_exec(r, e.subject);
        exec.push_back(std::to_string(m.index) + ":" + std::to_string(r.last_index()) + ":" +
                       (m ? m.captures[0] : std::string()));
    }
    same_list(exec, e.exec, "exec", e, kind);

    std::vector<std::string> all;
    for (const dil::RegexMatch& m : dil::regex_match_all(e.subject, fresh()))
    {
        std::string s = std::to_string(m.index) + ":";
        for (size_t g = 0; g < m.captures.size(); ++g)
            s += (g ? "|" : "") + m.captures[g];
        all.push_back(s);
    }
    same_list(all, e.all, "matchAll", e, kind);

    std::vector<std::string> groups;
    const dil::RegexMatch    first = dil::regex_exec(fresh(), e.subject);
    if (first && first.names)
        for (size_t g = 0; g < first.names->size(); ++g)
            if (!(*first.names)[g].empty())
                groups.push_back((*first.names)[g] + "=" + first.group((*first.names)[g]));
    same_list(groups, e.groups, "groups", e, kind);
}

static void refused(const char* pattern, const char* flags)
{
    const dil::Regex r = dil::regex_runtime(pattern, flags);
    if (!r.valid && !r.error.empty())
    {
        ++g_pass;
        return;
    }
    ++g_fail;
    printf("FAIL: /%s/%s was accepted\n", pattern, flags);
}

int main()
{
    for (const Expected& e : kExpected)
    {
        const Compiled& c = kCompiled[e.pattern];
        if (!c.fn)
        {
            ++g_fail;
            printf("FAIL: /%s/%s did not compile\n", c.pattern, c.flags);
            continue;
        }
        run(dil::regex_compiled(c.pattern, c.flags, c.fn, c.groups, (uint8_t)c.bits, c.names), e,
            "compiled");
        const dil::Regex r = dil::regex_runtime(c.pattern, c.flags);
        if (!r.valid)
        {
            ++g_fail;
            printf("FAIL: /%s/%s refused at run time: %s\n", c.pattern, c.flags, r.error.c_str());
            continue;
        }
        run(r, e, "runtime");
    }

    refused("(", "");
    refused("a)", "");
    refused("[a-", "");
    refused("[z-a]", "");
    refused("*a", "");
    refused("a{3,1}", "");
    refused("\\1(a)(b)\\3", "");
    refused("a", "gg");
    refused("a", "q");
    refused("\\", "");
    // What the new syntax still refuses.
    refused("(?<a>x)(?<a>y)", "");
    refused("(?<a>x)\\k<b>", "");
    refused("\\k<a>", "");
    refused("(?<1a>x)", "");
    refused("(?<=a)*b", "");
    refused("\\p{Nope}", "");
    refused("\\p{sc=Nope}", "");
    refused("\\p{Foo=Latin}", "");
    refused("\\p{L", "");
    refused("[a-\\p{L}]", "");

    // A pattern that backtracks without end gives up rather than hang.
    {
        const dil::Regex r = dil::regex_runtime("(a*)*b", "");
        const std::string s(40, 'a');
        const bool        m = dil::regex_test(r, s);
        if (!m && r.valid)
            ++g_pass;
        else
        {
            ++g_fail;
            printf("FAIL: (a*)*b on a long run\n");
        }
    }

    printf("%d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
