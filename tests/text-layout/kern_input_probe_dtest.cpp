// Pair kerning in TextInput and TextEdit (2026-10-24): an editor sums advances
// itself for the caret and for where a line wraps, while what it draws is laid
// out by dil_font.cpp, which kerns. Unless the sums kern too, the caret drifts
// off the glyphs after a kerned pair ("To", "AV", "P.") and a TextEdit wraps
// where a Text of the same width does not.
//
//   .\tests\text-layout\kern-input-dtest.ps1
#include "kern-input-probe.dil.h"

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_text_edit.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"
#include "tests/regress/dtest_bundle.h"

#include <math.h>
#include <stdio.h>

#include <string>
#include <vector>

using dil::test::Screen;

namespace {

constexpr float kPx = 40.0f;   // the probe's font.pixelSize, at scale 1

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 900.0f;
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
    snprintf(b, sizeof b, "%.3f", v);
    return b;
}

// Where each character is drawn from, kerned as a Text lays it out.
std::vector<float> pens(const std::string& s)
{
    std::vector<float> x(s.size() + 1, 0.0f);
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (i > 0)
            x[i] += dil::font::kern(open_sans(), (char32_t)s[i - 1], (char32_t)s[i], kPx);
        x[i + 1] = x[i] + dil::font::advance(open_sans(), (char32_t)s[i], kPx);
    }
    return x;
}

} // namespace

// Its default face (and app font) goes back when the suite ends: the probes after it in
// tests\regress\dtest-run.ps1's bundle start with none, as in an exe of their own.
DIL_TEST_SUITE_HOOKS(KernInput, dtest_bundle::save_fonts, dtest_bundle::restore_fonts, nullptr, nullptr);

// The caret before each character is where the character is drawn, and a
// point just inside a character puts the caret before it.
DIL_TEST(KernInput, caret_follows_kerned_glyphs)
{
    EXPECT2(open_sans() != nullptr, "Open Sans loads from the repository");
    if (!open_sans())
        return;
    dil::font::set_default(open_sans(), 14.0f);

    Screen<ui::KernInputProbe> s(opts());
    EXPECT2(s.settle(), "the screen settles");
    auto* in = dynamic_cast<dil::TextInput*>(s.find("TextInput").item());
    EXPECT2(in != nullptr, "the TextInput");
    if (!in)
        return;

    const std::string        word = "AVATAR To P. Te";
    const std::vector<float> x    = pens(word);
    const float              x0   = in->position_to_rectangle(0).x;
    int                      off  = 0;
    for (size_t i = 0; i <= word.size(); ++i)
    {
        const float got = in->position_to_rectangle((int)i).x - x0;
        if (fabsf(got - x[i]) > 0.01f)
        {
            ++off;
            fprintf(stderr, "  caret %d at %.3f, the glyph at %.3f\n", (int)i, got, x[i]);
        }
    }
    EXPECT2(off == 0, std::to_string(off) + " caret positions off their glyphs");

    int wrong = 0;
    for (size_t i = 0; i < word.size(); ++i)
        wrong += in->position_at(x0 + x[i] + 0.1f) != (int)i;
    EXPECT2(wrong == 0, std::to_string(wrong) + " points inside a character not before it");

    // ...and the line ends where the Text of the same string does.
    std::vector<dil::test::Found> texts = s.find_all("Text");
    EXPECT2(texts.size() == 2, "two Texts");
    if (texts.size() == 2)
    {
        auto*       text   = dynamic_cast<dil::Text*>(texts[0].item());
        const float text_w = text ? text->content_width() : -1.0f;
        const float caret  = in->position_to_rectangle((int)word.size()).x - x0;
        EXPECT2(fabsf(text_w - caret) <= 0.01f, "the end caret " + str(caret) + ", the Text " + str(text_w));
    }
}

// A TextEdit as wide as the kerned text, which its advances alone overrun,
// wraps it where a Text of that width does: not at all.
DIL_TEST(KernInput, wraps_where_a_text_does)
{
    EXPECT2(open_sans() != nullptr, "Open Sans loads from the repository");
    if (!open_sans())
        return;
    dil::font::set_default(open_sans(), 14.0f);

    const std::string word   = "AVATAR To P. Te";
    const float       kerned = pens(word).back();
    float             plain  = 0.0f;
    for (char c : word)
        plain += dil::font::advance(open_sans(), (char32_t)c, kPx);
    EXPECT2(plain > kerned + 4.0f, "the advances alone are wider: " + str(plain) + " > " + str(kerned));

    Screen<ui::KernInputProbe> s(opts());
    s->set_wrapAt(kerned + 1.0f);
    EXPECT2(s.settle(), "the screen settles");
    auto* ed = dynamic_cast<dil::TextInput*>(s.find("TextEdit").item());
    std::vector<dil::test::Found> texts = s.find_all("Text");
    EXPECT2(ed != nullptr && texts.size() == 2, "the TextEdit and the Texts");
    if (!ed || texts.size() != 2)
        return;
    auto* text = dynamic_cast<dil::Text*>(texts[1].item());
    EXPECT2(text && text->line_count() == 1, "the Text is one line: " + std::to_string(text ? text->line_count() : -1));
    EXPECT2(ed->line_count() == 1, "the TextEdit is one line: " + std::to_string(ed->line_count()));
}
