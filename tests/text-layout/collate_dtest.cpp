// Dil::collate against ICU. collate_oracle.js wrote, per locale,
// pairs of strings and the sign Node's Intl.Collator (ICU) gives them; every pair
// is compared here and has to agree.
//
//   node tests/text-layout/collate_oracle.js      (once; the files are kept)
//   .\tests\text-layout\collate-dtest.ps1

#include "dil/runtime/dil_collate.h"

#include "dil/test/dil_test.h"

#include <algorithm>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace {

struct Pair
{
    int         sign;
    std::string opts, a, b;
};

std::vector<Pair> load(const std::string& loc)
{
    std::vector<Pair> out;
    std::ifstream f("tests/text-layout/collation/oracle_" + loc + ".txt", std::ios::binary);
    std::string line;
    while (std::getline(f, line))
    {
        if (line.empty() || line[0] == '#')
            continue;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        Pair p;
        size_t t1 = line.find('\t'), t2 = line.find('\t', t1 + 1), t3 = line.find('\t', t2 + 1);
        if (t3 == std::string::npos)
            continue;
        p.sign = std::stoi(line.substr(0, t1));
        p.opts = line.substr(t1 + 1, t2 - t1 - 1);
        p.a    = line.substr(t2 + 1, t3 - t2 - 1);
        p.b    = line.substr(t3 + 1);
        out.push_back(p);
    }
    return out;
}

int sgn(int v) { return v < 0 ? -1 : (v > 0 ? 1 : 0); }

void check_locale(const std::string& loc)
{
    const std::vector<Pair> pairs = load(loc);
    DIL_VERIFY2(!pairs.empty(), "no oracle for " + loc + ": run collate_oracle.js");
    int bad = 0;
    std::string first;
    for (const Pair& p : pairs)
    {
        const dil::collate::Options o = dil::collate::parse_options(p.opts);
        const int got = sgn(dil::collate::compare(p.a, p.b, o, loc == "und" ? "root" : loc.c_str()));
        if (got != p.sign)
        {
            if (++bad <= 6)
                first += "\n      [" + p.opts + "] '" + p.a + "' vs '" + p.b + "': ICU " + std::to_string(p.sign) +
                         ", DIL " + std::to_string(got);
        }
    }
    dil::test::detail::note(loc + ": " + std::to_string(pairs.size() - bad) + " of " + std::to_string(pairs.size()) +
                                " agree" + first,
                            DIL_TEST_LOC_);
    DIL_COMPARE(bad, 0);
}

} // namespace

DIL_TEST(collate, root) { check_locale("und"); }

struct LocRow
{
    const char* loc;
};

DIL_TEST(collate, every_tailoring)
{
    for (const char* loc : { "ar", "cs", "da", "de", "es", "et", "fa", "fi", "fr", "hi", "hr", "hu", "lt", "lv",
                             "nb", "pl", "ro", "sk", "sl", "sv", "tr", "uk", "ur", "vi" })
    {
        dil::test::set_row(loc);
        check_locale(loc);
    }
}

DIL_TEST(collate, the_classics_in_a_list)
{
    // What a person sees in a sorted list.
    auto sorted = [](const char* loc, std::vector<std::string> v) {
        dil::collate::Collator c(loc);
        std::stable_sort(v.begin(), v.end(), [&](const std::string& a, const std::string& b) { return c.compare(a, b) < 0; });
        std::string s;
        for (const std::string& w : v)
            s += (s.empty() ? "" : " ") + w;
        return s;
    };
    DIL_COMPARE(sorted("de", { "Zebra", "Ärger", "Apfel", "Ofen", "Österreich" }),
                std::string("Apfel Ärger Ofen Österreich Zebra"));
    DIL_COMPARE(sorted("sv", { "öl", "zebra", "ål", "ära", "apa" }), std::string("apa zebra ål ära öl"));
    DIL_COMPARE(sorted("es", { "oso", "ñandú", "nube" }), std::string("nube ñandú oso"));
    DIL_COMPARE(sorted("cs", { "ivan", "chata", "hrad" }), std::string("hrad chata ivan"));
    DIL_COMPARE(sorted("tr", { "ilk", "ıhlamur", "çay", "cam", "dal" }), std::string("cam çay dal ıhlamur ilk"));
    DIL_COMPARE(sorted("root", { "item 10", "item 2" }), std::string("item 10 item 2"));
}

DIL_TEST(collate, numeric_option)
{
    dil::collate::Options o;
    o.numeric = true;
    DIL_VERIFY(dil::collate::compare("item 2", "item 10", o, "root") < 0);
    DIL_VERIFY(dil::collate::compare("2", "10", o, "root") < 0);
    DIL_VERIFY(dil::collate::compare("x9y", "x10y", o, "root") < 0);
    DIL_VERIFY(dil::collate::compare("item 2", "item 10", dil::collate::Options(), "root") > 0);
}
