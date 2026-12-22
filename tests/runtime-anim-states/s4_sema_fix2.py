#!/usr/bin/env python3
"""v8 stage 4, sema fix: a sub-expression is checked with a copy of the Env, so
"ViewTransition was read" has to be a flag the copies share. Applied once; see
patch.py.
"""
from patch import edit

S = "dil/compiler/dil_sema.cpp"
edit(S, """    bool                      view_read = false;  // ViewTransition.* was read
""", """    bool*                     view_read = nullptr;   // where ViewTransition.* may be read:
                                                     // set once it is, through every copy
""")
edit(S, """        if (!at || !(at->view_role || at->view_top) || !env.slot)
        {""", """        if (!at || !(at->view_role || at->view_top) || !env.slot || !env.view_read)
        {""")
edit(S, """        env.view_read = true;
        return e.type;
    }""", """        *env.view_read = true;
        return e.type;
    }""")
edit(S, """        env.length = spec->length;
        env.duration = e.attached_as == "animation" && a.name == "duration";
""", """        env.length = spec->length;
        env.duration = e.attached_as == "animation" && a.name == "duration";
        bool view_read = false;
        env.view_read = &view_read;
""")
edit(S, """        // Read for each item a positioner's transition is played for.
        if (env.view_read)
        {""", """        // Read for each item a positioner's transition is played for.
        if (view_read)
        {""")
