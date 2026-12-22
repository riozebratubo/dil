#!/usr/bin/env python3
"""v8 stage 4 fix: ViewTransitioner::kProps was a static data member, which the
preview's runtime DLL does not export (WINDOWS_EXPORT_ALL_SYMBOLS exports
functions only). A function hands the same array out instead. Applied once; see
patch.py. It stopped at the emitter edit; s4_props_fn_b.py has that and the rest.
"""
from patch import edit

edit("dil/runtime/dil_view_transition.h", """    // What a property animation in a transition moves, by Which, with this as
    // the object: kProps[X] and the rest.
    static const AnimProp kProps[5];""", """    // What a property animation in a transition moves, by Which, with this as
    // the object: props()[X] and the rest. A function rather than an array, so
    // a runtime built as a DLL hands it out too.
    static const AnimProp* props();""")

edit("dil/runtime/dil_view_transition.cpp", """} // namespace

const AnimProp ViewTransitioner::kProps[5] = {
    { w0, r0, t0, 0 }, { w1, r1, t1, 0 }, { w2, r2, t2, 0 }, { w3, r3, t3, 0 }, { w4, r4, t4, 0 },
};""", """const AnimProp kProps[5] = {
    { w0, r0, t0, 0 }, { w1, r1, t1, 0 }, { w2, r2, t2, 0 }, { w3, r3, t3, 0 }, { w4, r4, t4, 0 },
};

} // namespace

const AnimProp* ViewTransitioner::props()
{
    return kProps;
}""")

edit("dil/compiler/dil_emit.cpp", """                o << "            dil::ViewTransitioner::kProps[" << r.view << "],\n";""",
     """                o << "            dil::ViewTransitioner::props()[" << r.view << "],\n";""")

T = "tests/runtime-anim-states/layout-anim-test.cpp"
edit(T, "add_x.set_props(&dil::ViewTransitioner::kProps[dil::ViewTransitioner::X], 1, &vt);",
        "add_x.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::X], 1, &vt);")
edit(T, "move_xy.set_props(dil::ViewTransitioner::kProps, 2, &vt);",
        "move_xy.set_props(dil::ViewTransitioner::props(), 2, &vt);")
edit(T, "pop_opacity.set_props(&dil::ViewTransitioner::kProps[dil::ViewTransitioner::Opacity], 1, &vt);",
        "pop_opacity.set_props(&dil::ViewTransitioner::props()[dil::ViewTransitioner::Opacity], 1, &vt);")
