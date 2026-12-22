#!/usr/bin/env python3
"""v8 stage 4 fix, continued: s4_props_fn.py changed the runtime and then
stopped at the emitter edit, whose search text lost its backslash on the way
through the shell. The emitter and the test, here. Applied once; see patch.py.
"""
from patch import edit

edit("dil/compiler/dil_emit.cpp",
     r'''                o << "            dil::ViewTransitioner::kProps[" << r.view << "],\n";''',
     r'''                o << "            dil::ViewTransitioner::props()[" << r.view << "],\n";''')

T = "tests/runtime-anim-states/layout-anim-test.cpp"
edit(T, "add_x.set_props(&dil::ViewTransitioner::kProps[dil::ViewTransitioner::X], 1, &vt);",
        "add_x.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::X], 1, &vt);")
edit(T, "move_xy.set_props(dil::ViewTransitioner::kProps, 2, &vt);",
        "move_xy.set_props(dil::ViewTransitioner::props(), 2, &vt);")
edit(T, "pop_opacity.set_props(&dil::ViewTransitioner::kProps[dil::ViewTransitioner::Opacity], 1, &vt);",
        "pop_opacity.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::Opacity], 1, &vt);")
