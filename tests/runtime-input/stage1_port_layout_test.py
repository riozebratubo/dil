# v6 stage 1: v5's layout test drove taps through Item::on_click and
# dispatch_tap(), which v6 replaced with TapHandlers and routed input. The same
# three checks, through the new path.
#
#   python tests/runtime-input/stage1_port_layout_test.py
from patchlib import patch

patch('tests/runtime-layout/layout-test.cpp', [
    ('dil::AnchorRef line(dil::Item& it, dil::AnchorLine l) { return dil::AnchorRef{ &it, l }; }\n',
     'dil::AnchorRef line(dil::Item& it, dil::AnchorLine l) { return dil::AnchorRef{ &it, l }; }\n'
     '\n'
     '// A press and a release at one point, routed through `root` as a generated\n'
     '// build() routes them (v6).\n'
     'void tap_at(dil::Item& root, const dil::Ctx& base, float x, float y)\n'
     '{\n'
     '    dil::Ctx f = base;\n'
     '    dil::input::press(1, x, y, 0.0);\n'
     '    dil::input::begin_frame(f);\n'
     '    dil::route_input(f, root);\n'
     '    dil::input::end_frame();\n'
     '    dil::input::release(1, x, y, 0.05);\n'
     '    dil::input::begin_frame(f);\n'
     '    dil::route_input(f, root);\n'
     '    dil::input::end_frame();\n'
     '}\n'),

    ('        for (Mark* m : { &a, &b, &d, &e })\n'
     '        {\n'
     '            m->on_click  = &on_tap;\n'
     '            m->click_ctx = &m->id;\n'
     '        }\n'
     '        dil::Ctx tap = c;\n'
     '        tap.press = ImVec2(10, 10);\n'
     '        g_log.clear();\n'
     '        item.dispatch_tap(tap);\n'
     '        check(g_log == std::vector<int>({ 1 }), "the highest z takes the tap");\n'
     '\n'
     '        a.z = -1;\n'
     '        g_log.clear();\n'
     '        item.dispatch_tap(tap);\n',
     '        // As onClicked compiles since v6: a TapHandler that takes the press.\n'
     '        dil::TapHandler ta, tb, td, te;\n'
     '        dil::TapHandler* const handlers[] = { &ta, &tb, &td, &te };\n'
     '        int k = 0;\n'
     '        for (Mark* m : { &a, &b, &d, &e })\n'
     '        {\n'
     '            dil::TapHandler& t = *handlers[k++];\n'
     '            t.on_tapped    = &on_tap;\n'
     '            t.tap_ctx      = &m->id;\n'
     '            t.accept_press = true;\n'
     '            t.attach(*m);\n'
     '        }\n'
     '        g_log.clear();\n'
     '        tap_at(item, c, 10, 10);\n'
     '        check(g_log == std::vector<int>({ 1 }), "the highest z takes the tap");\n'
     '\n'
     '        a.z = -1;\n'
     '        g_log.clear();\n'
     '        tap_at(item, c, 10, 10);\n'),

    ('        out.on_click  = &on_tap;\n'
     '        out.click_ctx = &out.id;\n'
     '        item.add(&out);\n',
     '        dil::TapHandler to;\n'
     '        to.on_tapped    = &on_tap;\n'
     '        to.tap_ctx      = &out.id;\n'
     '        to.accept_press = true;\n'
     '        to.attach(out);\n'
     '        item.add(&out);\n'),

    ('        dil::Ctx tap = c;\n'
     '        tap.press = ImVec2(105, 5);\n'
     '        g_log.clear();\n'
     '        item.dispatch_tap(tap);\n'
     '        check(g_log == std::vector<int>({ 7 }), "a tap outside the item, on its child");\n'
     '\n'
     '        item.clip = true;\n'
     '        g_log.clear();\n'
     '        item.dispatch_tap(tap);\n',
     '        g_log.clear();\n'
     '        tap_at(item, c, 105, 5);\n'
     '        check(g_log == std::vector<int>({ 7 }), "a tap outside the item, on its child");\n'
     '\n'
     '        item.clip = true;\n'
     '        g_log.clear();\n'
     '        tap_at(item, c, 105, 5);\n'),
])

patch('tests/runtime-layout/layout-test-stage4.inc', [
    ('        p0.on_click  = &on_tap;\n'
     '        p0.click_ctx = &p0.id;\n'
     '        p1.on_click  = &on_tap;\n'
     '        p1.click_ctx = &p1.id;\n'
     '        dil::Ctx tap = c;\n'
     '        tap.press = ImVec2(5, 5);\n'
     '        g_log.clear();\n'
     '        st.dispatch_tap(tap);\n',
     '        dil::TapHandler t0, t1;\n'
     '        t0.on_tapped = &on_tap;\n'
     '        t0.tap_ctx   = &p0.id;\n'
     '        t0.attach(p0);\n'
     '        t1.on_tapped = &on_tap;\n'
     '        t1.tap_ctx   = &p1.id;\n'
     '        t1.attach(p1);\n'
     '        g_log.clear();\n'
     '        tap_at(st, c, 5, 5);\n'),
])

patch('tests/runtime-layout/layout-test.ps1', [
    ("@('dil.cpp', 'dil_input.cpp', 'dil_item.cpp', ",
     "@('dil.cpp', 'dil_input.cpp', 'dil_tap.cpp', 'dil_item.cpp', "),
])
