// Text features dilc used to refuse (2026-10-26): letter and word spacing,
// small capitals, justification and fontSizeMode -- in a Text, and in the
// editors, whose caret sums advances itself and has to agree with what
// dil_font.cpp draws.
//
//   .\tests\text-layout\text-features-dtest.ps1
#include "text-features-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_grab.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <math.h>
#include <stdio.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 640.0f;
    o.height = 560.0f;
    o.scale  = 1.0f;   // px == dp
    return o;
}

// A file of the repository: up from this source (whose path the runner spells
// with a "..") to the first folder that has it.
std::string repo(const char* rel)
{
    std::string here = __FILE__;
    for (size_t cut; (cut = here.find_last_of("/\\")) != std::string::npos;)
    {
        here = here.substr(0, cut);
        const std::string path = here + "/" + rel;
        if (FILE* f = fopen(path.c_str(), "rb"))
        {
            fclose(f);
            return path;
        }
    }
    return rel;
}

dil::font::Face* open_sans()
{
    static dil::font::Face* f =
        dil::font::load_file(repo("tests/data/fonts/opensans.ttf").c_str());
    return f;
}

std::string str(float v)
{
    char b[32];
    snprintf(b, sizeof b, "%.2f", v);
    return b;
}

// A string's width with nothing added: advances and kerning.
float plain(const char* s, float px)
{
    float w = 0.0f;
    for (size_t i = 0; s[i]; ++i)
    {
        if (i > 0)
            w += dil::font::kern(open_sans(), (char32_t)s[i - 1], (char32_t)s[i], px);
        w += dil::font::advance(open_sans(), (char32_t)s[i], px);
    }
    return w;
}

template <class T> T* item(Screen<ui::TextFeaturesProbe>& s, const char* id)
{
    return dynamic_cast<T*>(s.find(id).item());
}

bool ready()
{
    EXPECT2(open_sans() != nullptr, "Open Sans loads from the repository");
    if (!open_sans())
        return false;
    dil::font::set_default(open_sans(), 14.0f);
    return true;
}

} // namespace

// Its default face (and app font) goes back when the suite ends: the probes after it in
// tests\regress\dtest-run.ps1's bundle start with none, as in an exe of their own.
DIL_TEST_SUITE_HOOKS(TextFeatures, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

// font.letterSpacing after every character and font.wordSpacing after every
// space; the editor's caret where the glyphs are.
DIL_TEST(TextFeatures, letter_and_word_spacing)
{
    if (!ready())
        return;
    Screen<ui::TextFeaturesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    auto* ls  = item<dil::Text>(s, "#ls");
    auto* lsi = item<dil::TextInput>(s, "#lsi");
    auto* ws  = item<dil::Text>(s, "#ws");
    VERIFY2(ls && lsi && ws, "the items");
    const float want = plain("AVATAR", 40.0f) + 6 * 5.0f;
    EXPECT2(fabsf(ls->content_width() - want) < 0.05f,
            "letter spacing 5 over six letters: " + str(ls->content_width()) + ", want " + str(want));
    const float x0 = lsi->position_to_rectangle(0).x;
    const float end = lsi->position_to_rectangle(6).x - x0;
    EXPECT2(fabsf(end - want) < 0.05f, "the TextInput's end caret " + str(end) + ", want " + str(want));
    const float wsw = plain("a b c", 40.0f) + 2 * 10.0f;
    EXPECT2(fabsf(ws->content_width() - wsw) < 0.05f,
            "word spacing 10 over two spaces: " + str(ws->content_width()) + ", want " + str(wsw));
}

// Font.SmallCaps: a lowercase letter drawn as its capital at 70% of the size.
DIL_TEST(TextFeatures, small_capitals)
{
    if (!ready())
        return;
    Screen<ui::TextFeaturesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    auto* sc  = item<dil::Text>(s, "#sc");
    auto* sci = item<dil::TextInput>(s, "#sci");
    VERIFY2(sc && sci, "the items");
    const float want = dil::font::advance(open_sans(), U'A', 40.0f) + dil::font::advance(open_sans(), U'B', 28.0f);
    EXPECT2(fabsf(sc->content_width() - want) < 0.05f,
            "\"Ab\" as A and a small B: " + str(sc->content_width()) + ", want " + str(want));
    const float end = sci->position_to_rectangle(2).x - sci->position_to_rectangle(0).x;
    EXPECT2(fabsf(end - want) < 0.05f, "the TextInput's end caret " + str(end) + ", want " + str(want));
}

// Text.AlignJustify: a line that wraps reaches across the box; the last one
// does not. The TextEdit's caret goes with its widened spaces.
DIL_TEST(TextFeatures, justified_lines)
{
    if (!ready())
        return;
    Screen<ui::TextFeaturesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    auto* jt = item<dil::Text>(s, "#jt");
    auto* je = item<dil::TextInput>(s, "#je");
    VERIFY2(jt && je, "the items");
    EXPECT2(jt->line_count() >= 2, "the Text wraps: " + std::to_string(jt->line_count()) + " lines");
    const dil::test::Bitmap bm = s.grab();
    VERIFY2(bm.ok(), "the screen grabs");
    // The first line's ink: its rightmost dark pixel, near the box's right edge.
    int right = -1;
    for (int y = 262; y < 285; ++y)
        for (int x = 0; x < 220; ++x)
            if (bm.rgba[((size_t)y * (size_t)bm.w + (size_t)x) * 4] < 128 && x > right)
                right = x;
    EXPECT2(right >= 192 && right < 202, "the justified first line ends at the box's edge (200): " +
                                             std::to_string(right));
    // The TextEdit: its first line's last letter ends at the width.
    EXPECT2(je->line_count() >= 2, "the TextEdit wraps");
    const std::string text = "one two three four five six seven eight";
    int end = 0;
    for (int k = 1; k <= (int)text.size(); ++k)
        if (je->position_to_rectangle(k).y > je->position_to_rectangle(0).y)
            break;
        else
            end = k;
    while (end > 0 && text[(size_t)end - 1] == ' ')
        --end;
    const float w = je->position_to_rectangle(end).x - je->position_to_rectangle(0).x;
    // The width it wraps at is the box less the cursor's width (a dp or two).
    EXPECT2(w > 196.0f && w <= 200.5f, "the TextEdit's first line ends at " + str(w) + ", at the width (200)");
}

// fontSizeMode: Text.HorizontalFit shrinks the text until it fits the box,
// and its implicit size stays its own size's.
DIL_TEST(TextFeatures, font_size_mode_fits)
{
    if (!ready())
        return;
    Screen<ui::TextFeaturesProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    s.frame();
    auto* fit = item<dil::Text>(s, "#fit");
    VERIFY2(fit, "the item");
    const float own = plain("Fit into the box", 40.0f);
    EXPECT2(own > 200.0f, "at its own size it is far wider than its box: " + str(own));
    EXPECT2(fit->content_width() <= 100.5f && fit->content_width() > 80.0f,
            "fitted: " + str(fit->content_width()) + " wide, in a box of 100");

    // What it is fitted in changing -- the same string, the same box -- fits
    // it again: the size kept was only good for the spacing it was found with.
    fit->letter_spacing = 4.0f;
    dil::relayout(fit);
    EXPECT2(s.settle(), "the screen settles again");
    s.frame();
    EXPECT2(fit->content_width() <= 100.5f, "fitted again: " + str(fit->content_width()) + " wide, in a box of 100");
}
