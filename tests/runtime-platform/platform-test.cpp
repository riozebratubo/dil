// Drives DIL v11's test screen, tests\runtime-platform\platform-test.dil,
// frame by frame: Screen.* following the host, the sp unit following the
// system font scale, `persist property` surviving a "restart" (a second
// instance built against the same settings file), onActivated/onSuspended,
// the back-key chain's last stop, and the clipboard.
//
//   tests\runtime-platform\screen-test.ps1 -Name platform-test
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 10 ms apart.
#include "platform-test.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_settings.h"

#include <stdio.h>

#include <memory>
#include <string>
#include <vector>

namespace {

int failures = 0;
int checks   = 0;

void check(bool ok, const std::string& what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what.c_str());
    }
}

void same(const std::string& got, const std::string& want, const std::string& what)
{
    check(got == want, what + " (got '" + got + "', want '" + want + "')");
}

const float kDt   = 0.010f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 800.0f, 3000.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

dil::Text* text_at(ui::PlatformTest& s, size_t i)
{
    const std::vector<dil::Item*>* k = s.root().child_list();
    return k && i < k->size() ? dynamic_cast<dil::Text*>((*k)[i]) : nullptr;
}

std::string text_of(ui::PlatformTest& s, size_t i)
{
    dil::Text* t = text_at(s, i);
    return t ? t->text : std::string("<none>");
}

enum { kDims, kDark, kLife, kClip, kBig, kFixed, kShown, kThemed };

// One press and release of `key`, and what the frame did with the press.
bool key_taken(ui::PlatformTest& s, int key)
{
    dil::input::key(true, key, 0, nullptr, false, g_now);
    dil::input::key(false, key, 0, nullptr, false, g_now);
    frame(s);
    bool press_taken = false, release_taken = false;
    for (const dil::input::KeyResult& r : dil::input::key_results())
        if (r.key == key)
            (r.press ? press_taken : release_taken) = r.accepted;
    check(press_taken == release_taken, "Back's release goes the way its press did");
    return press_taken;
}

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

int main()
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

    dil::screen::set_size(360.0f, 640.0f);
    dil::app::set_state(dil::app::State::Active);

    auto s = std::make_unique<ui::PlatformTest>();
    frame(*s);

    check(s->page() == 3, "persist: page restored from the file");
    same(s->name(), "Ada\nLovelace", "persist: an escaped newline comes back");
    same(text_of(*s, kShown), "3 Ada\nLovelace", "the restored values are what the screen shows");
    check(s->tint() == dil::Color::rgba(0x33, 0x66, 0x99, 0xff), "persist: a key not in the file keeps the default");
    check(read_file(path).find("PlatformTest.tint") == std::string::npos,
          "restoring writes nothing back");

    // ---- Screen.* ------------------------------------------------------------
    same(text_of(*s, kDims), "360x640 portrait", "Screen.width/height/orientation");
    same(text_of(*s, kDark), "light", "Screen.darkMode");
    dil::screen::set_size(640.0f, 360.0f);
    dil::screen::set_dark(true);
    frame(*s);
    same(text_of(*s, kDims), "640x360 landscape", "rotation re-lays out in one frame");
    same(text_of(*s, kDark), "dark", "dark mode follows the host");

    // ---- sp -----------------------------------------------------------------
    check(text_at(*s, kBig) && text_at(*s, kBig)->pixel_size == 10.0f, "10sp at font scale 1");
    dil::screen::set_font_scale(1.5f);
    frame(*s);
    check(text_at(*s, kBig) && text_at(*s, kBig)->pixel_size == 15.0f, "10sp follows the font scale");
    check(text_at(*s, kFixed) && text_at(*s, kFixed)->pixel_size == 10.0f, "a dp size does not");
    check(text_at(*s, kThemed) && text_at(*s, kThemed)->pixel_size == 15.0f,
          "a global's 10sp follows it too, through the global's own refresh");
    dil::screen::set_font_scale(1.0f);
    frame(*s);

    // ---- lifecycle --------------------------------------------------------
    same(text_of(*s, kLife), "active", "Application.state");
    check(s->resumes() == 0 && s->suspends() == 0, "nothing runs for the state the screen was built in");
    dil::app::set_state(dil::app::State::Inactive);
    frame(*s);
    check(s->suspends() == 0, "losing focus is inactive, not suspended");
    same(text_of(*s, kLife), "inactive", "Application.state reads inactive");
    dil::app::set_state(dil::app::State::Suspended);
    frame(*s);
    check(s->suspends() == 1, "onSuspended");
    same(text_of(*s, kLife), "suspended", "Application.state follows");
    dil::app::set_state(dil::app::State::Hidden);
    frame(*s);
    check(s->suspends() == 1, "suspended to hidden is not a second onSuspended");
    dil::app::set_state(dil::app::State::Active);
    frame(*s);
    check(s->resumes() == 1, "onActivated");

    // A host draws nothing in the background: the suspension and the return
    // both happen between two frames, and both handlers still run.
    dil::app::set_state(dil::app::State::Inactive);
    dil::app::set_state(dil::app::State::Suspended);
    dil::app::set_state(dil::app::State::Inactive);
    dil::app::set_state(dil::app::State::Active);
    frame(*s);
    check(s->suspends() == 2 && s->resumes() == 2,
          "a suspension with no frame in it is still heard, and so is the return");

    // ---- the back-key chain: the screen, then the app ---------------------
    check(key_taken(*s, dil::keys::Key_Back), "Back on page 3 is taken");
    check(s->page() == 2, "...and steps back a page");
    check(key_taken(*s, dil::keys::Key_Back) && key_taken(*s, dil::keys::Key_Back), "twice more");
    check(s->page() == 0, "...to the first page");
    check(!key_taken(*s, dil::keys::Key_Back), "Back on the first page goes to the app");

    // ---- a page held by the screen answers first, while it is shown -------
    s->set_page(2);
    frame(*s);
    check(key_taken(*s, dil::keys::Key_Back) && s->page() == 1 && s->innerBacks() == 0,
          "a hidden page is not asked");
    s->set_innerShown(true);
    frame(*s);
    check(key_taken(*s, dil::keys::Key_Back) && s->page() == 1 && s->innerBacks() == 1,
          "a shown page is asked before the screen, and takes it");
    s->set_innerEats(false);
    frame(*s);
    check(key_taken(*s, dil::keys::Key_Back) && s->page() == 0 && s->innerBacks() == 2,
          "a page that declines passes Back on to the screen");
    s->set_innerShown(false);
    frame(*s);

    // ---- persist: written back as it moves --------------------------------
    s->set_page(7);
    s->set_name("Grace");
    frame(*s);
    {
        const std::string file = read_file(path);
        check(file.find("PlatformTest.page=7\n") != std::string::npos, "page written through");
        check(file.find("PlatformTest.name=Grace\n") != std::string::npos, "name written through");
        check(file.find("Other.thing=kept\n") != std::string::npos, "someone else's key is kept");
    }

    // ---- clipboard (process-local: no host hooks here) --------------------
    same(text_of(*s, kClip), "[]", "Clipboard.text starts empty");
    {
        dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 800.0f, 3000.0f }, 1.0f);
        s->build(f.ctx);
        s->fn_copyName(f.ctx);
        dil::end(f);
    }
    frame(*s);
    same(text_of(*s, kClip), "[Grace]", "Clipboard.setText, read back reactively");
    check(!dil::url::open_external("https://example.com"), "no host: a URL is not opened");

    // ---- a restart: a new instance against the file ---------------------------
    s.reset();
    dil::settings::open(path);
    s = std::make_unique<ui::PlatformTest>();
    frame(*s);
    check(s->page() == 7 && s->name() == "Grace", "settings survive a restart");
    check(key_taken(*s, dil::keys::Key_Back) && s->page() == 6,
          "the new instance's onBackPressed is the one registered");
    s.reset();   // its destructor takes it out of the back-key registry

    remove(path.c_str());
    printf("%d of %d checks passed\n", checks - failures, checks);
    return failures ? 1 : 0;
}
