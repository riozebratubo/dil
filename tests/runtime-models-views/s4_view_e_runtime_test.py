"""v9 stage 4, slice E: GridView runtime checks."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

t = Patch('tests/runtime-models-views/view-runtime-test.cpp')
t.rep(r'''} // namespace

int main()''', r'''void grid()
{
    Scope s;
    s.model = model(100);
    g_wide  = true;   // cells size themselves; the grid places them
    dil::GridView v;
    v.cache_buffer = 0.0f;
    v.cell_width   = 50.0f;
    v.cell_height  = 60.0f;
    v.delegate     = s.hooks(false);
    frame(v);
    same(v.columns(), 4, "200 px across, 50 px cells: four to a line");
    // 300 px of 60 px lines: five lines, twenty cells.
    check(window(v) == "0..19", "five lines of cells: " + window(v));
    same((long)v.item_at_index(6)->frame.x, 100, "cell 6 is the third in its line");
    same((long)v.item_at_index(6)->frame.y, 60, "and in the second line");
    same((long)v.content_size().h, 25 * 60, "twenty-five lines of content");
    same(v.index_at(120.0f, 130.0f), 10, "the cell under 120, 130 is 10");
    same(v.index_at(210.0f, 130.0f), -1, "past the last column, none");

    // Scrolled: whole lines come and go.
    v.set_content_y(610.0f);
    frame(v);
    check(window(v) == "40..63", "lines 10 to 15 show: " + window(v));

    // Keys: along a line, and a line at a time.
    v.set_current_index(41);
    frame(v);
    v.force_active_focus();
    dil::input::key(true, dil::keys::Key_Right, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 42, "Right: the next cell");
    dil::input::key(true, dil::keys::Key_Down, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 46, "Down: the cell below, a line on");
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    dil::input::key(true, dil::keys::Key_Up, 0, "", false, g_now);
    frame(v);
    same(v.current_index(), 38, "Up twice");

    // Right to left: the first cell at the right.
    v.mirror = 1;
    frame(v);
    same((long)v.item_at_index(40)->frame.x, 150, "mirrored, a line starts at the right");
    v.mirror = -1;

    // Flowing top to bottom: columns of cells, scrolling sideways.
    dil::GridView h;
    h.cache_buffer = 0.0f;
    h.cell_width   = 50.0f;
    h.cell_height  = 60.0f;
    h.flow         = dil::GridView::FlowTopToBottom;
    h.delegate     = s.hooks(false);
    frame(h);
    same(h.columns(), 5, "300 px down, 60 px cells: five to a column");
    check(window(h) == "0..19", "four columns of 50 px fill 200 px: " + window(h));
    same((long)h.item_at_index(7)->frame.x, 50, "cell 7 in the second column");
    same((long)h.item_at_index(7)->frame.y, 120, "third down");
    same((long)h.content_size().w, 20 * 50, "twenty columns of content");
    g_wide = false;
}

} // namespace

int main()''')
t.rep(r'''    snapping();
    sections();''', r'''    snapping();
    sections();
    grid();''')
t.save()
print('ok')
