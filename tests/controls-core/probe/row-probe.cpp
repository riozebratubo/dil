// Drives v10's controls test screen, tests\controls-core\controls-test.dil, frame by
// frame, under either style.
//
//   tests\controls-core\screen-test.ps1 -Name controls-test [-Style simple]
//
// No window and no GL. Scale is 1, so a dp is a px. Frames are 16 ms apart.
#include "row-probe.dil.h"
#include "theme.dil.h"

#include <stdio.h>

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

const float kDt   = 0.016f;
double      g_now = 0.0;

template <class C>
void frame(C& s)
{
    g_now += kDt;
    dil::set_frame_time(kDt, g_now);
    dil::Frame f = dil::begin_region(dil::Rect{ 0.0f, 0.0f, 400.0f, 1400.0f }, 1.0f);
    s.build(f.ctx);
    dil::end(f);
}

template <class C>
void frames(C& s, int n)
{
    for (int i = 0; i < n; ++i)
        frame(s);
}

const std::vector<dil::Item*>& kids(const dil::Item* it)
{
    static const std::vector<dil::Item*> none;
    const std::vector<dil::Item*>* k = it ? it->child_list() : nullptr;
    return k ? *k : none;
}

dil::Item* kid(const dil::Item* it, size_t i)
{
    const auto& k = kids(it);
    return i < k.size() ? k[i] : nullptr;
}

template <class C>
dil::Item* child(C& s, size_t i)
{
    return kid(&s.root(), i);
}

std::string rect(const dil::Rect& r)
{
    char b[96];
    snprintf(b, sizeof b, "%.0f,%.0f %.0fx%.0f", r.x, r.y, r.w, r.h);
    return b;
}

std::string hex(dil::Color c)
{
    char b[16];
    const uint32_t v = c.u32();
    snprintf(b, sizeof b, "#%02x%02x%02x%02x", v & 0xff, (v >> 8) & 0xff, (v >> 16) & 0xff, (v >> 24) & 0xff);
    return b;
}

// What a Button's background holder shows: the style's art, or a replacement.
dil::Color fill_of(const dil::Item* button)
{
    const dil::Item* art = kid(kid(button, 0), 0);
    const dil::Panel* p  = dynamic_cast<const dil::Panel*>(art);
    return p ? p->color : dil::Color();
}

// The first Text anywhere inside: what a control shows, whatever the style
// wrapped it in.
const dil::Text* text_in(const dil::Item* it)
{
    if (!it)
        return nullptr;
    if (const dil::Text* t = dynamic_cast<const dil::Text*>(it))
        return t;
    for (const dil::Item* k : kids(it))
        if (const dil::Text* t = text_in(k))
            return t;
    return nullptr;
}

std::string label_of(const dil::Item* button)
{
    const dil::Text* t = text_in(kid(button, 1));
    return t ? t->text : std::string("(none)");
}

dil::Color ink_of(const dil::Item* button)
{
    const dil::Text* t = text_in(kid(button, 1));
    return t ? t->color : dil::Color();
}

template <class C>
void press(C& s, const dil::Item* it, int held)
{
    const dil::Rect r = it->frame;
    dil::input::press(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, g_now);
    frames(s, held);
}

template <class C>
void release(C& s, const dil::Item* it)
{
    const dil::Rect r = it->frame;
    dil::input::release(1, r.x + r.w * 0.5f, r.y + r.h * 0.5f, g_now);
    frames(s, 3);
}

template <class C>
void tap(C& s, const dil::Item* it)
{
    press(s, it, 1);
    release(s, it);
}


void probe()
{
    ui::RowProbe s;
    frames(s, 4);
    for (size_t i = 0; i < kids(&s.root()).size(); ++i)
    {
        const dil::Item* k = kid(&s.root(), i);
        printf("child %d: %s  inner %s\n", (int)i, rect(k->frame).c_str(),
               kids(k).empty() ? "-" : rect(kid(k, 0)->frame).c_str());
    }
}

} // namespace

int main()
{
    probe();
    return 0;
}
