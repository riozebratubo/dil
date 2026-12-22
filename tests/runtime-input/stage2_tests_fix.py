# Corrections to the stage 2 checks, where the test itself was wrong: a drag's
# translation starts where the threshold was passed (it does not include it), a
# list that has scrolled has a different row under the finger, hovering in only
# counts as entering if the pointer was outside, `accepted` is written by the
# handler rather than before the press, and a MouseArea put at the end of a long
# list is nowhere near the viewport.
#
#   python tests/runtime-input/stage2_tests_fix.py
from patchlib import patch

patch('tests/runtime-input/input-test.cpp', [
    ('    w.drag(page, 40, 40, 70, 40, 4);\n'
     '    w.release(page, 70, 40);\n'
     '    check_near(drag.translation_x(), 40, "a second drag adds to the first");\n',
     '    // 15 px of the second drag\'s 30 are what it moved: the first 15 were spent\n'
     '    // reaching the threshold, which is where it starts counting.\n'
     '    w.drag(page, 40, 40, 70, 40, 4);\n'
     '    w.release(page, 70, 40);\n'
     '    check_near(drag.translation_x(), 35, "a second drag adds to the first");\n'),

    ('    // Across it, where the list cannot go: the handler takes it.\n'
     '    w.drag(n.outer, 50, 65, 90, 65, 8);\n',
     '    // Across it, where the list cannot go: the handler takes it. Back to the\n'
     '    // top first, or the row under the finger is a different one.\n'
     '    n.scroll_to(w, 0, 0);\n'
     '    w.drag(n.outer, 50, 65, 90, 65, 8);\n'),

    ('    g_entered = g_exited = 0;\n'
     '    w.hover(page, 100, 100);\n'
     '    check(area.contains_mouse() && g_entered == 1, "the pointer entered");\n'
     '    w.hover(page, 10, 10);\n'
     '    check(!area.contains_mouse() && g_exited == 1, "and left");\n',
     '    // The press left the pointer inside, so it leaves before it can enter.\n'
     '    g_entered = g_exited = 0;\n'
     '    w.hover(page, 10, 10);\n'
     '    check(!area.contains_mouse() && g_exited == 1, "the pointer left");\n'
     '    w.hover(page, 100, 100);\n'
     '    check(area.contains_mouse() && g_entered == 1, "and entered again");\n'),

    ('int   g_clicks = 0, g_double_clicks = 0, g_holds = 0, g_entered = 0, g_exited = 0, g_canceled = 0;\n',
     'int   g_clicks = 0, g_double_clicks = 0, g_holds = 0, g_entered = 0, g_exited = 0, g_canceled = 0;\n'
     'dil::MouseArea* g_refuser = nullptr;\n'),

    ('void count_canceled(void*)                          { ++g_canceled; }\n',
     'void count_canceled(void*)                          { ++g_canceled; }\n'
     '\n'
     '// What `onPressed: { accepted = false }` compiles to: the property, written\n'
     '// while the press is being delivered.\n'
     'void refuse_press(void*, float, float, int)\n'
     '{\n'
     '    if (g_refuser)\n'
     '        g_refuser->accepted = false;\n'
     '}\n'),

    ('    // What `accepted = false` inside onPressed comes to: the property, written\n'
     '    // while the press is being delivered.\n'
     '    area.accepted = false;\n'
     '    g_log.clear();\n',
     '    area.on_pressed = &refuse_press;\n'
     '    g_refuser       = &area;\n'
     '    g_log.clear();\n'),

    ('    check(g_log == std::vector<int>({ 1 }), "accepted = false lets the press through");\n'
     '    check(!area.pressed(), "and the area does not hold it");\n'
     '}\n',
     '    check(g_log == std::vector<int>({ 1 }), "accepted = false lets the press through");\n'
     '    check(!area.pressed(), "and the area does not hold it");\n'
     '    g_refuser = nullptr;\n'
     '}\n'),

    ('void test_prevent_stealing()\n'
     '{\n'
     '    World  w;\n'
     '    Nested n;\n'
     '    dil::MouseArea area;\n'
     '    fixed(area, 100, 30);\n'
     '    area.prevent_stealing = true;\n'
     '    n.inner_col.add(&area);\n'
     '    n.settle(w);\n'
     '\n'
     '    const float y = area.frame.y + 15.0f;\n'
     '    w.drag(n.outer, 50, y, 50, y - 40.0f, 8);\n'
     '    check(area.pressed(), "preventStealing keeps the press");\n'
     '    check_near(n.inner.offset(), 0, "so the list does not scroll");\n'
     '    w.release(n.outer, 50, y - 40.0f);\n'
     '\n'
     '    area.prevent_stealing = false;\n'
     '    n.scroll_to(w, 0, 0);\n'
     '    w.drag(n.outer, 50, y, 50, y - 40.0f, 8);\n'
     '    check(!area.pressed(), "without it the list takes the drag");\n'
     '    check(n.inner.offset() > 0.0f, "and scrolls");\n'
     '    w.idle(n.outer, 10);\n'
     '    w.release(n.outer, 50, y - 40.0f);\n'
     '}\n',
     '// A list 100 x 100 over a column that starts with a MouseArea and carries on\n'
     '// with rows, so the area is in the viewport and the content is long enough to\n'
     '// scroll.\n'
     'void test_prevent_stealing()\n'
     '{\n'
     '    World w;\n'
     '    dil::ScrollView     list;\n'
     '    dil::VerticalLayout col;\n'
     '    dil::MouseArea      area;\n'
     '    dil::Rectangle      tail;\n'
     '    fixed(list, 100, 100);\n'
     '    fixed(area, 100, 60);\n'
     '    fixed(tail, 100, 300);\n'
     '    list.add(&col);\n'
     '    col.add(&area);\n'
     '    col.add(&tail);\n'
     '    lay_out(list, w.c, dil::Rect{ 0, 0, 100, 100 });\n'
     '    w.frame(list);\n'
     '    check_rect(area, 0, 0, 100, 60, "the area is at the top of the list");\n'
     '\n'
     '    area.prevent_stealing = true;\n'
     '    w.drag(list, 50, 50, 50, 10, 8);\n'
     '    check(area.pressed(), "preventStealing keeps the press");\n'
     '    check_near(list.offset(), 0, "so the list does not scroll");\n'
     '    w.release(list, 50, 10);\n'
     '\n'
     '    area.prevent_stealing = false;\n'
     '    w.drag(list, 50, 50, 50, 10, 8);\n'
     '    check(!area.pressed(), "without it the list takes the drag");\n'
     '    check(list.offset() > 0.0f, "and scrolls");\n'
     '    w.idle(list, 10);\n'
     '    w.release(list, 50, 10);\n'
     '}\n'),
])
