// A binding that reads what a component instance measures to hears it change
// after its first measure (an app's field dialog, 2026-11-01). Rows whose
// `height: column.height` settles a level late left a Flickable's `height:
// Math.min(form.height, 520)` at the form's first measure: the last row was
// clipped and the button after it sat over it. FAILS without the watch-only
// geometry read on an instance's implicit size (dil_sema.cpp, holds_instance).
//
//   .\tests\runtime-layout\instance-measure-dtest.ps1
#include "instance-measure-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <math.h>

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 1200.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

std::string num(float v) { return std::to_string(v); }

bool near(float a, float b) { return fabsf(a - b) < 0.5f; }

} // namespace

DIL_TEST(InstanceMeasure, flickable_follows_late_rows)
{
    Screen<ui::InstanceMeasureProbe> s(opts());
    s.frames(10);
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect flick = s.find("#flickForm").rect();
    const dil::Rect form  = s.find("#form").rect();
    const dil::Rect after = s.find("#after").rect();

    // Three rows and two gaps of 12: the form is as tall as what it holds.
    float rows = 0.0f, last_bottom = 0.0f;
    int   n    = 0;
    for (const dil::test::Found& f : s.find_all("#form > MeasureRow"))
    {
        const dil::Rect r = f.rect();
        rows += r.h;
        last_bottom = r.y + r.h;
        ++n;
    }
    VERIFY2(n == 3, "three rows (" + std::to_string(n) + ")");
    EXPECT2(near(form.h, rows + 24.0f), "the form holds its rows (h " + num(form.h) + ", rows " + num(rows) + ")");
    EXPECT2(near(last_bottom, form.y + form.h), "the last row ends where the form does");

    // The last row is as tall as its label, its value and its hint.
    float inner = 0.0f;
    int   labels = 0;
    for (const dil::test::Found& f : s.find_all("#form > MeasureRow:nth(2) Label"))
    {
        inner += f.rect().h;
        ++labels;
    }
    VERIFY2(labels == 3, "the read-only row shows three labels (" + std::to_string(labels) + ")");
    const dil::Rect last = s.find("#form > MeasureRow:nth(2)").rect();
    EXPECT2(near(last.h, inner + 8.0f), "the last row holds its labels (h " + num(last.h) + ", labels " + num(inner) + ")");

    EXPECT2(near(flick.h, form.h), "the Flickable is as tall as the form (" + num(flick.h) + " vs " + num(form.h) + ")");
    EXPECT2(after.y >= flick.y + flick.h + 11.5f, "what follows the Flickable is below it (y " + num(after.y) + ")");
}

DIL_TEST(InstanceMeasure, written_out_rows)
{
    Screen<ui::InstanceMeasureProbe> s(opts());
    s.frames(10);
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect flick = s.find("#flickStatic").rect();
    const dil::Rect form  = s.find("#staticForm").rect();
    EXPECT2(form.h > 100.0f, "the rows have their heights (h " + num(form.h) + ")");
    EXPECT2(near(flick.h, form.h), "the Flickable is as tall as the rows (" + num(flick.h) + " vs " + num(form.h) + ")");
}

DIL_TEST(InstanceMeasure, item_as_tall_as_its_form)
{
    Screen<ui::InstanceMeasureProbe> s(opts());
    s.frames(10);
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect box  = s.find("#box").rect();
    const dil::Rect form = s.find("#boxForm").rect();
    float rows = 0.0f;
    for (const dil::test::Found& f : s.find_all("#boxForm > MeasureRow"))
        rows += f.rect().h;
    EXPECT2(near(form.h, rows + 12.0f), "the form holds its rows (h " + num(form.h) + ", rows " + num(rows) + ")");
    EXPECT2(near(box.h, form.h), "the Item is as tall as its form (" + num(box.h) + " vs " + num(form.h) + ")");
}

DIL_TEST(InstanceMeasure, functions_read_an_instance)
{
    Screen<ui::InstanceMeasureProbe> s(opts());
    s.frames(20);
    EXPECT2(s.settle(), "the screen settles");

    const dil::Rect solo = s.find("#soloRow").rect();
    EXPECT2(solo.h > 20.0f, "the row has its height (h " + num(solo.h) + ")");
    EXPECT2(near((float)s->measuredHeight(), solo.h),
            "a function reads the instance's height (" + num((float)s->measuredHeight()) + " vs " + num(solo.h) + ")");
    EXPECT2(s->measuredShown(), "a function reads the instance's visible");
    EXPECT2(near((float)s->measuredY(), 700.0f), "a function reads the instance's y (" + num((float)s->measuredY()) + ")");
}
