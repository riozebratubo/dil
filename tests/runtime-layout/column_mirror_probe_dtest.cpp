// A Column under LayoutMirroring (review 2026-11-05f). the Column takes no
// part in mirroring: a Column puts each child at its own
// itemX() plus the left padding, and an anchored child moves only because its
// anchors are mirrored. the reference run on column-mirror-probe.dil's body logs
// "plain 0 moved 20 left 150 right 0". DIL turned every child of a mirrored
// Column over, the unanchored ones too: `plain` landed at 150 and `moved` at
// 130.
//
//   .\tests\runtime-layout\column-mirror-dtest.ps1
#include "column-mirror-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 400.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}

// x within the Column it sits in.
float x_in(Screen<ui::ColumnMirrorProbe>& s, const char* id, const char* column)
{
    return s.find(id).rect().x - s.find(column).rect().x;
}

} // namespace

DIL_TEST(ColumnMirror, a_mirrored_column_leaves_unanchored_children_where_their_x_says)
{
    Screen<ui::ColumnMirrorProbe> s(opts());
    s.frames(3);
    COMPARE(x_in(s, "#plain", "#col"), 0.0f);
    COMPARE(x_in(s, "#moved", "#col"), 20.0f);
    // Anchors are mirrored, as the reference mirrors them.
    COMPARE(x_in(s, "#left", "#col"), 150.0f);
    COMPARE(x_in(s, "#right", "#col"), 0.0f);
    COMPARE(x_in(s, "#middle", "#col"), 75.0f);
}

// Row, Grid and Flow mirrored, with paddings, against the reference run's numbers
// for the same body (see the probe).
DIL_TEST(ColumnMirror, row_grid_and_flow_mirror)
{
    Screen<ui::ColumnMirrorProbe> s(opts());
    s.frames(3);
    COMPARE(x_in(s, "#r1", "#prow"), 166.0f);
    COMPARE(x_in(s, "#r2", "#prow"), 123.0f);
    COMPARE(s.find("#r2").rect().y - s.find("#prow").rect().y, 5.0f);
    COMPARE(s.find("#prow2").rect().w, 87.0f);
    COMPARE(x_in(s, "#r3", "#prow2"), 53.0f);
    COMPARE(x_in(s, "#r4", "#prow2"), 10.0f);
    COMPARE(x_in(s, "#g1", "#pgrid"), 170.0f);
    COMPARE(x_in(s, "#g2", "#pgrid"), 118.0f);
    COMPARE(x_in(s, "#g3", "#pgrid"), 180.0f);
    COMPARE(s.find("#g3").rect().y - s.find("#pgrid").rect().y, 12.0f);
    COMPARE(x_in(s, "#f1", "#pflow"), 60.0f);
    COMPARE(x_in(s, "#f2", "#pflow"), 18.0f);
    COMPARE(x_in(s, "#f3", "#pflow"), 60.0f);
    COMPARE(s.find("#f3").rect().y - s.find("#pflow").rect().y, 12.0f);
}

// Anchors with margins and offsets, mirrored: the reference run's numbers for the
// same body (see the probe).
DIL_TEST(ColumnMirror, anchors_mirror)
{
    Screen<ui::ColumnMirrorProbe> s(opts());
    s.frames(3);
    COMPARE(x_in(s, "#a1", "#abox"), 160.0f);
    COMPARE(x_in(s, "#a2", "#abox"), 7.0f);
    COMPARE(x_in(s, "#a3", "#abox"), 65.0f);
    COMPARE(x_in(s, "#a4", "#abox"), 11.0f);
    COMPARE(s.find("#a4").rect().w, 186.0f);
    COMPARE(x_in(s, "#a5", "#abox"), 15.0f);
    COMPARE(x_in(s, "#a6", "#abox"), 148.0f);
}

DIL_TEST(ColumnMirror, an_unmirrored_column_is_as_written)
{
    Screen<ui::ColumnMirrorProbe> s(opts());
    s.frames(3);
    COMPARE(x_in(s, "#plain2", "#col2"), 0.0f);
    COMPARE(x_in(s, "#moved2", "#col2"), 20.0f);
    COMPARE(x_in(s, "#left2", "#col2"), 0.0f);
    COMPARE(x_in(s, "#right2", "#col2"), 150.0f);
}
