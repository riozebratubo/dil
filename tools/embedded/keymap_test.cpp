// What dil/embedded/dil_keymap.h types, checked with no keyboard and no Linux:
//
//     clang++ -std=c++17 -I . tools/embedded/keymap_test.cpp -o build/keymap_test.exe
//     build/keymap_test.exe
//
// (tools/embedded/keymap-test.ps1 does both.) Keys are evdev numbers: 16 is
// the Q of a US board, 30 its A, 2 its 1.
#include "dil/embedded/dil_keymap.h"

#include <stdio.h>
#include <string>

using namespace dil::embedded;

static int g_failed = 0;

static void expect(const char* what, const std::string& got, const char* want)
{
    if (got != want)
    {
        printf("FAIL %s: typed \"%s\", not \"%s\"\n", what, got.c_str(), want);
        ++g_failed;
    }
}

struct Press
{
    int  code;
    bool shift = false, altgr = false;
};

static std::string typed(KeyTyper& t, std::initializer_list<Press> keys)
{
    std::string out;
    for (const Press& k : keys)
    {
        char text[8];
        t.type(k.code, k.shift, k.altgr, text);
        out += text;
    }
    return out;
}

int main()
{
    {
        KeyTyper t{ keymap_named("us") };
        expect("us hello", typed(t, { { 35 }, { 18 }, { 38 }, { 38 }, { 24 } }), "hello");
        expect("us shift", typed(t, { { 2, true }, { 30, true }, { 53, true } }), "!A?");
        expect("us space", typed(t, { { 57 } }), " ");
        t.caps = true;
        expect("us caps", typed(t, { { 30 }, { 30, true }, { 2 } }), "Aa1");
    }
    {
        KeyTyper t{ keymap_named("de") };
        expect("de y/z", typed(t, { { 21 }, { 44 } }), "zy");
        expect("de umlauts", typed(t, { { 39 }, { 40 }, { 26 }, { 12 } }), "\xC3\xB6\xC3\xA4\xC3\xBC\xC3\x9F");
        expect("de altgr", typed(t, { { 16, false, true }, { 18, false, true }, { 8, false, true } }), "@\xE2\x82\xAC{");
        expect("de dead circumflex", typed(t, { { 41 }, { 18 } }), "\xC3\xAA");
        t.caps = true;
        expect("de caps umlaut", typed(t, { { 39 } }), "\xC3\x96");
    }
    {
        KeyTyper t{ keymap_named("fr") };
        expect("fr azerty", typed(t, { { 16 }, { 17 }, { 18 }, { 30 } }), "azeq");
        expect("fr digits are shifted", typed(t, { { 2 }, { 2, true }, { 3 } }), "&1\xC3\xA9");
        expect("fr dead diaeresis", typed(t, { { 26, true }, { 18 } }), "\xC3\xAB");
    }
    {
        KeyTyper t{ keymap_named("es") };
        expect("es enye and at", typed(t, { { 39 }, { 3, false, true } }), "\xC3\xB1@");
        expect("es acute", typed(t, { { 40 }, { 30 }, { 40 }, { 18, true } }), "\xC3\xA1\xC3\x89");
    }
    {
        KeyTyper t{ keymap_named("br") };
        expect("br cedilla", typed(t, { { 39 }, { 39, true } }), "\xC3\xA7\xC3\x87");
        expect("br a-tilde, a-acute", typed(t, { { 40 }, { 30 }, { 26 }, { 30 } }), "\xC3\xA3\xC3\xA1");
        expect("br dead then space", typed(t, { { 40 }, { 57 } }), "~");
        expect("br dead twice", typed(t, { { 26 }, { 26 } }), "\xC2\xB4");
        expect("br dead then a letter it has no form with", typed(t, { { 40 }, { 45 } }), "~x");
        expect("br its extra key", typed(t, { { 89 }, { 89, true } }), "/?");
    }
    {
        KeyTyper t{ keymap_named("pt") };
        expect("pt c-cedilla, o-tilde", typed(t, { { 39 }, { 43 }, { 24 } }), "\xC3\xA7\xC3\xB5");
    }
    {
        KeyTyper t{ keymap_named("gb") };
        expect("gb pound, hash", typed(t, { { 4, true }, { 43 } }), "\xC2\xA3#");
    }
    {
        KeyTyper t{ keymap_named("it") };
        expect("it accents", typed(t, { { 26 }, { 39 }, { 40 } }), "\xC3\xA8\xC3\xB2\xC3\xA0");
    }
    if (keymap_for_locale("pt_BR.UTF-8") != keymap_named("br") || keymap_for_locale("de_DE") != keymap_named("de") ||
        keymap_for_locale("C") != nullptr)
    {
        printf("FAIL the layout for a locale\n");
        ++g_failed;
    }
    {
        // a file: the US layout with Y and Z swapped, and a dead key on `
        const char* path = "keymap_test.tmp";
        FILE*       f    = fopen(path, "wb");
        fputs("# a test\n21 z Z\n44 y Y U+00A5\n41 dead:U+0300 ~\n", f);
        fclose(f);
        Keymap m;
        char   why[128] = "";
        if (!keymap_load(path, m, why, sizeof why))
        {
            printf("FAIL the file: %s\n", why);
            ++g_failed;
        }
        KeyTyper t{ &m };
        expect("file", typed(t, { { 21 }, { 44, true }, { 44, false, true }, { 41 }, { 30 }, { 16 } }), "zY\xC2\xA5\xC3\xA0q");
        remove(path);
    }
    printf(g_failed ? "%d check(s) failed\n" : "the layouts type what they should\n", g_failed);
    return g_failed ? 1 : 0;
}
