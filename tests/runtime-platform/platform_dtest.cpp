// platform-test.dil driven through dil::test::Screen<T>
// instead of platform-test.cpp's hand-rolled frame()/key_taken(). Same
// screen, same checks, at the same scale (1.0, so a dp is a px) and frame
// step (10 ms): Screen.* following the host, the sp unit following the
// system font scale, `persist property` surviving a "restart" (a second
// instance built against the same settings file), onActivated/onSuspended,
// the back-key chain's last stop, and the clipboard.
//
//   .\tests\runtime-platform\platform-dtest.ps1
//
// One continuous DIL_TEST, not several: settings-file state, Screen.*, the
// back chain and the clipboard all build on the same screen(s) in sequence,
// exactly as the original's one main() did.
//
// key_taken() is gone: it read dil::input::key_results() with no session,
// which is the *global* session, not this Screen's own -- silently wrong
// once a real Screen<T> session exists (every call here failed the first
// time this was built and run). Screen<T>::back() already does the same
// press+release-in-one-frame dance against the right session, and every
// call here is Key_Back, so this uses that instead; the one thing lost is
// key_taken()'s own "the release goes the way the press did" cross-check,
// which backchain-dtest.cpp (T2) already covers for the same invariant.
#include "platform-test.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_settings.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 800.0f;
    o.height = 3000.0f;
    o.scale  = 1.0f;
    o.dt     = 0.010f;
    return o;
}

void check(bool ok, const std::string& what) { EXPECT2(ok, what); }

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

dil::Text* text_at(Screen<ui::PlatformTest>& s, size_t i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && i < k->size() ? dynamic_cast<dil::Text*>((*k)[i]) : nullptr;
}

std::string text_of(Screen<ui::PlatformTest>& s, size_t i)
{
    dil::Text* t = text_at(s, i);
    return t ? t->text : std::string("<none>");
}

enum { kDims, kDark, kLife, kClip, kBig, kFixed, kShown, kThemed };

std::string read_file(const std::string& path)
{
    std::string out;
    if (FILE* f = fopen(path.c_str(), "rb"))
    {
        for (int ch = fgetc(f); ch != EOF; ch = fgetc(f))
            out += (char)ch;
        fclose(f);
    }
    return out;
}

} // namespace

// Review 2026-11-04 (sixth pass): `persist property real` went through
// dil::settings' float pair, so a double came back cut to ~7 digits.
DIL_TEST(Platform, a_persisted_real_keeps_every_digit)
{
    const std::string path = "platform-real.settings";
    remove(path.c_str());
    dil::settings::open(path);
    const double lat = 12.345678901234567, tiny = 0.1;
    dil::settings::set_real("R.lat", lat);
    dil::settings::set_real("R.tiny", tiny);
    dil::settings::open(path);   // read back as a new process would
    DIL_EXPECT(dil::settings::get_real("R.lat", 0.0) == lat);
    DIL_EXPECT(dil::settings::get_real("R.tiny", 0.0) == tiny);
    DIL_EXPECT(dil::settings::get_string("R.tiny", "") == "0.1");
    DIL_EXPECT(dil::settings::get_real("R.lat", 0.0f) == (float)lat);   // the float pair still reads it
    dil::settings::open(std::string());
    remove(path.c_str());
}

// Review 2026-11-05: a key with '=', a line break or a leading '#' was written
// raw, so reading the file back cut it at the '=', split the line, or took it
// for a comment.
DIL_TEST(Platform, an_odd_settings_key_comes_back_whole)
{
    const std::string path = "platform-keys.settings";
    remove(path.c_str());
    dil::settings::open(path);
    const char* const keys[] = { "a=b", "#hash", "line\nbreak", "back\\slash", "cr\rhere", "plain.key", "x#y" };
    for (const char* k : keys)
        dil::settings::set_string(k, std::string("v:") + k);
    dil::settings::open(path);   // read back as a new process would
    for (const char* k : keys)
        DIL_EXPECT(dil::settings::get_string(k, "missing") == std::string("v:") + k);
    DIL_EXPECT(dil::settings::get_string("a", "missing") == "missing");   // not cut at the '='
    dil::settings::open(std::string());
    remove(path.c_str());
}

DIL_TEST(Platform, all)
{
    const std::string path = "platform-test.settings";
    remove(path.c_str());

    // ---- a settings file from "last time" --------------------------------
    {
        FILE* f = fopen(path.c_str(), "wb");
        fputs("# dil settings 1\n"
              "Other.thing=kept\n"
              "PlatformTest.page=3\n"
              "PlatformTest.name=Ada\\nLovelace\n", f);
        fclose(f);
    }
    dil::settings::open(path);
    check(dil::settings::loaded(), "the settings file is read");

    // dil::screen::dark/font_scale and the clipboard are process-wide, and
    // this test sets all three -- fine for the original's one-shot main(),
    // but the first -repeat of this port left the second run seeing "dark"
    // and a stale clipboard from the first. Reset up front, not papered over.
    dil::screen::set_size(360.0f, 640.0f);
    dil::screen::set_dark(false);
    dil::screen::set_font_scale(1.0f);
    dil::clipboard::set_text("");
    dil::app::set_state(dil::app::State::Active);

    // Screen<T>'s constructor already runs one frame of its own ("an item's
    // fields are not valid until laid out once"), which is the original's
    // own single frame(*s) right after construction -- so no extra frame()
    // is needed here to match it. Scoped in its own block so it is destroyed
    // (unregistering from the back-key chain) before the "restart" section
    // opens a second instance against the same settings file -- the same
    // ordering the original's s.reset() relied on.
    {
    Screen<ui::PlatformTest> s(opts());

    check(s->page() == 3, "persist: page restored from the file");
    same(s->name(), "Ada\nLovelace", "persist: an escaped newline comes back");
    same(text_of(s, kShown), "3 Ada\nLovelace", "the restored values are what the screen shows");
    check(s->tint() == dil::Color::rgba(0x33, 0x66, 0x99, 0xff), "persist: a key not in the file keeps the default");
    check(read_file(path).find("PlatformTest.tint") == std::string::npos,
          "restoring writes nothing back");

    // ---- Screen.* ------------------------------------------------------------
    same(text_of(s, kDims), "360x640 portrait", "Screen.width/height/orientation");
    same(text_of(s, kDark), "light", "Screen.darkMode");
    dil::screen::set_size(640.0f, 360.0f);
    dil::screen::set_dark(true);
    s.frame();
    same(text_of(s, kDims), "640x360 landscape", "rotation re-lays out in one frame");
    same(text_of(s, kDark), "dark", "dark mode follows the host");

    // ---- sp -----------------------------------------------------------------
    check(text_at(s, kBig) && text_at(s, kBig)->pixel_size == 10.0f, "10sp at font scale 1");
    dil::screen::set_font_scale(1.5f);
    s.frame();
    check(text_at(s, kBig) && text_at(s, kBig)->pixel_size == 15.0f, "10sp follows the font scale");
    check(text_at(s, kFixed) && text_at(s, kFixed)->pixel_size == 10.0f, "a dp size does not");
    check(text_at(s, kThemed) && text_at(s, kThemed)->pixel_size == 15.0f,
          "a global's 10sp follows it too, through the global's own refresh");
    dil::screen::set_font_scale(1.0f);
    s.frame();

    // ---- lifecycle --------------------------------------------------------
    same(text_of(s, kLife), "active", "Application.state");
    check(s->resumes() == 0 && s->suspends() == 0, "nothing runs for the state the screen was built in");
    dil::app::set_state(dil::app::State::Inactive);
    s.frame();
    check(s->suspends() == 0, "losing focus is inactive, not suspended");
    same(text_of(s, kLife), "inactive", "Application.state reads inactive");
    dil::app::set_state(dil::app::State::Suspended);
    s.frame();
    check(s->suspends() == 1, "onSuspended");
    same(text_of(s, kLife), "suspended", "Application.state follows");
    dil::app::set_state(dil::app::State::Hidden);
    s.frame();
    check(s->suspends() == 1, "suspended to hidden is not a second onSuspended");
    dil::app::set_state(dil::app::State::Active);
    s.frame();
    check(s->resumes() == 1, "onActivated");

    // A host draws nothing in the background: the suspension and the return
    // both happen between two frames, and both handlers still run.
    dil::app::set_state(dil::app::State::Inactive);
    dil::app::set_state(dil::app::State::Suspended);
    dil::app::set_state(dil::app::State::Inactive);
    dil::app::set_state(dil::app::State::Active);
    s.frame();
    check(s->suspends() == 2 && s->resumes() == 2,
          "a suspension with no frame in it is still heard, and so is the return");

    // ---- the back-key chain: the screen, then the app ---------------------
    check(s.back(), "Back on page 3 is taken");
    check(s->page() == 2, "...and steps back a page");
    check(s.back() && s.back(), "twice more");
    check(s->page() == 0, "...to the first page");
    check(!s.back(), "Back on the first page goes to the app");

    // ---- a page held by the screen answers first, while it is shown -------
    s->set_page(2);
    s.frame();
    check(s.back() && s->page() == 1 && s->innerBacks() == 0,
          "a hidden page is not asked");
    s->set_innerShown(true);
    s.frame();
    check(s.back() && s->page() == 1 && s->innerBacks() == 1,
          "a shown page is asked before the screen, and takes it");
    s->set_innerEats(false);
    s.frame();
    check(s.back() && s->page() == 0 && s->innerBacks() == 2,
          "a page that declines passes Back on to the screen");
    s->set_innerShown(false);
    s.frame();

    // ---- persist: written back as it moves --------------------------------
    s->set_page(7);
    s->set_name("Grace");
    s.frame();
    {
        const std::string file = read_file(path);
        check(file.find("PlatformTest.page=7\n") != std::string::npos, "page written through");
        check(file.find("PlatformTest.name=Grace\n") != std::string::npos, "name written through");
        check(file.find("Other.thing=kept\n") != std::string::npos, "someone else's key is kept");
    }

    // ---- clipboard (process-local: no host hooks here) --------------------
    same(text_of(s, kClip), "[]", "Clipboard.text starts empty");
    s.call(&ui::PlatformTest::fn_copyName);
    same(text_of(s, kClip), "[Grace]", "Clipboard.setText, read back reactively");
    check(!dil::url::open_external("https://example.com"), "no host: a URL is not opened");

    } // s destroyed here: unregisters from the back-key chain

    // ---- a restart: a new instance against the file ---------------------------
    dil::settings::open(path);
    Screen<ui::PlatformTest> s2(opts());
    check(s2->page() == 7 && s2->name() == "Grace", "settings survive a restart");
    check(s2.back() && s2->page() == 6,
          "the new instance's onBackPressed is the one registered");

    remove(path.c_str());
}

// "A URL or a path", as Clipboard.saveImage/setImage/setFiles,
// AudioRecorder.outputLocation, Audio sources and Image sources take it: a
// file:// URL is the path it names. The clipboard and the recorder only cut
// "file://" off, so file:///C:/x was "/C:/x" on Windows and %20 stayed.
DIL_TEST(Platform, file_urls_name_local_paths)
{
    DIL_COMPARE(dil::local_path_of("C:/x/y.png"), std::string("C:/x/y.png"));
    DIL_COMPARE(dil::local_path_of("relative.png"), std::string("relative.png"));
    DIL_COMPARE(dil::local_path_of("file:///home/a%20b/c.png"), std::string("/home/a b/c.png"));
    DIL_COMPARE(dil::local_path_of("file://localhost/home/x"), std::string("/home/x"));
    DIL_COMPARE(dil::local_path_of("file:///x/100%"), std::string("/x/100%"));
#if defined(_WIN32)
    DIL_COMPARE(dil::local_path_of("file:///C:/My%20Pictures/x.png"), std::string("C:/My Pictures/x.png"));
    DIL_COMPARE(dil::local_path_of("file://C:/x.png"), std::string("C:/x.png"));
#endif
}

// A text/uri-list line or a drop's file: URL, decoded by every host the same
// way: strtol() over the two bytes after a '%' made "%zz" a NUL in the path,
// "%4z" a 0x04 and "%+1" a 0x01 (review 2026-11-08).
DIL_TEST(Platform, percent_escapes_are_checked)
{
    DIL_COMPARE(dil::percent_decoded("a%20b%2Fc"), std::string("a b/c"));
    DIL_COMPARE(dil::percent_decoded("%C3%A9"), std::string("\xC3\xA9"));
    DIL_COMPARE(dil::percent_decoded("100%zz"), std::string("100%zz"));
    DIL_COMPARE(dil::percent_decoded("x%4zy"), std::string("x%4zy"));
    DIL_COMPARE(dil::percent_decoded("%+1%-1% 1"), std::string("%+1%-1% 1"));
    DIL_COMPARE(dil::percent_decoded("end%4"), std::string("end%4"));
    DIL_COMPARE(dil::percent_decoded("file:///a%20b", 7), std::string("/a b"));
    DIL_COMPARE(dil::local_path_of("file:///x/a%zzb"), std::string("/x/a%zzb"));
}
