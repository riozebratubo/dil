// Checks the runtime fixes from the 2026-09-23 DIL review that no other suite
// reaches: Back closing the popup that is on top, the settings store's
// atomic write-through and its recovery, and how a real is written into a string.
//
//   tests\regress\runtime-fixes-test.ps1
//
// Built against every runtime translation unit, no GL and no window, like
// an app's suite.
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_popup.h"
#include "dil/runtime/dil_settings.h"

#include <stdio.h>
#include <string.h>

#include <string>

namespace {

int checks   = 0;
int failures = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL: %s\n", what);
    }
}

std::string slurp(const std::string& path)
{
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        char buf[4096];
        size_t n;
        while ((n = fread(buf, 1, sizeof buf, f)) > 0)
            out.append(buf, n);
        fclose(f);
    }
    return out;
}

bool exists(const std::string& path)
{
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        fclose(f);
        return true;
    }
    return false;
}

//-----------------------------------------------------------------------------
// Popups: Back closes the one on top, whatever order they were made in
//-----------------------------------------------------------------------------

int g_dismissed_a = 0, g_dismissed_b = 0;

void test_popup_order()
{
    int owner_a = 0, owner_b = 0;
    dil::Popup& a = dil::popup_for(&owner_a);   // made first
    dil::Popup& b = dil::popup_for(&owner_b);   // made second
    a.on_dismiss = [](void*) { ++g_dismissed_a; };
    b.on_dismiss = [](void*) { ++g_dismissed_b; };

    // The one made second opened first, and the one made first over it: a
    // menu made at start-up opened from a dialog made later.
    b.open();
    a.open();
    check(dil::popup_close_top(), "Back is taken while popups are open");
    check(!a.opened() && b.opened(), "...and closes the one opened last, on top");
    check(g_dismissed_a == 1 && g_dismissed_b == 0, "...which is the one told it was dismissed");
    check(dil::popup_close_top(), "Back again");
    check(!b.opened(), "...closes the one underneath");
    check(!dil::popup_close_top(), "nothing open: Back is not taken");

    // Opened in the other order, closed in the other order.
    a.open();
    b.open();
    dil::popup_close_top();
    check(a.opened() && !b.opened(), "the other way round, the other one first");
    dil::popup_close_top();

    dil::popup_drop(&owner_a);
    dil::popup_drop(&owner_b);
}

//-----------------------------------------------------------------------------
// Settings
//-----------------------------------------------------------------------------

void test_settings(const std::string& dir)
{
    const std::string path = dir + "/review.settings";
    remove(path.c_str());
    remove((path + ".new").c_str());

    // Written through, every change, by a rename over the old file.
    dil::settings::open(path);
    dil::settings::set_int("T.a", 1);
    check(slurp(path).find("T.a=1") != std::string::npos, "a write goes through at once");
    dil::settings::set_int("T.a", 2);
    dil::settings::set_int("T.a", 3);
    check(slurp(path).find("T.a=3") != std::string::npos, "...every one of them");
    check(!exists(path + ".new"), "no .new is left behind");

    // A store an older DIL left half-renamed: the file gone, its new one whole.
    dil::settings::clear();
    const std::string lost = dir + "/lost.settings";
    remove(lost.c_str());
    if (FILE* f = fopen((lost + ".new").c_str(), "wb"))
    {
        fputs("# dil settings 1\nT.b=7\n", f);
        fclose(f);
    }
    dil::settings::open(lost);
    check(dil::settings::loaded() && dil::settings::get_int("T.b", 0) == 7,
          "a store with only its .new left is read from it");
    check(dil::settings::flush() && slurp(lost).find("T.b=7") != std::string::npos,
          "...and put back under its own name");
    dil::settings::clear();
}

//-----------------------------------------------------------------------------
// A real in a string
//-----------------------------------------------------------------------------

std::string text_of(float v)
{
    std::string s;
    dil::append(s, v);
    return s;
}

void test_real_text()
{
    check(text_of(1234567.0f) == "1234567", "a whole number is written whole, not 1.23457e+06");
    check(text_of(10000000.0f) == "10000000", "...10000000 included");
    check(text_of(0.5f) == "0.5", "0.5");
    check(text_of(0.1f) == "0.1", "0.1 in the fewest digits that read back as the float");
    check(text_of(-2.0f) == "-2", "-2");
    check(text_of(-0.0f) == "0", "-0 is 0, as JavaScript writes it");
    check(text_of(3.14159f) == "3.14159", "3.14159");
    check(text_of(1e30f) == "1e+30", "past 1e21 the exponent form");
}

} // namespace

int main(int argc, char** argv)
{
    const std::string dir = argc > 1 ? argv[1] : ".";
    test_popup_order();
    test_settings(dir);
    test_real_text();
    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
