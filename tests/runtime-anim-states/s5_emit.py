#!/usr/bin/env python3
"""v8 stage 5, emitter: a component that has been written to since its last
recompute -- by a timer, by a handler watching a change, by Dil.callLater(), or
through a nested instance's setter -- asks for the next frame, which is where
that write is shown. Applied once; see patch.py.
"""
from patch import edit

E = "dil/compiler/dil_emit.cpp"

# ---- declarations ----------------------------------------------------------------------
edit(E, r'''                 "        bool dil_poll_scroll_();\n"
                 "        void dil_set_index_(int i);\n"''', r'''                 "        bool dil_poll_scroll_();\n"
                 "        bool dil_pending_() const;\n"
                 "        void dil_set_index_(int i);\n"''')

edit(E, r'''             "    bool dil_poll_scroll_();\n"
             "    void dil_run_later_(const dil::Ctx& c);\n"''', r'''             "    bool dil_poll_scroll_();\n"
             "    bool dil_pending_() const;   // written to since the last recompute\n"
             "    void dil_run_later_(const dil::Ctx& c);\n"''')

# ---- the component's ------------------------------------------------------------------------
edit(E, r'''        for (const Element* e : instances)
            if (e->instance_of->has_scroll)
                o << "    if (" << e->var << ".dil_poll_scroll_())\n        moved_ = true;\n";
        o << "    return moved_;\n}\n";

        if (c.has_anim)
            step_def(o, info, c.name, nullptr, instances);''', r'''        for (const Element* e : instances)
            if (e->instance_of->has_scroll)
                o << "    if (" << e->var << ".dil_poll_scroll_())\n        moved_ = true;\n";
        o << "    return moved_;\n}\n";

        o << "\nbool " << c.name << "::dil_pending_() const\n{\n"
             "    if (dirty_.any() || layout_dirty_)\n        return true;\n";
        for (const Element* rep : info.repeats)
            o << "    for (const auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        if (r_->dil_pending_())\n            return true;\n";
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_pending_())\n        return true;\n";
        o << "    return false;\n}\n";

        if (c.has_anim)
            step_def(o, info, c.name, nullptr, instances);''')

# ---- a repeated block's copy's -------------------------------------------------------------------
edit(E, r'''            for (const Element* e : nested)
                if (e->instance_of->has_scroll)
                    o << "    if (" << e->var << ".dil_poll_scroll_())\n        moved_ = true;\n";
            o << "    return moved_;\n}\n";

            if (rep_has_anim(info, rep))''', r'''            for (const Element* e : nested)
                if (e->instance_of->has_scroll)
                    o << "    if (" << e->var << ".dil_poll_scroll_())\n        moved_ = true;\n";
            o << "    return moved_;\n}\n";

            o << "\nbool " << cls << "::dil_pending_() const\n{\n"
                 "    if (dirty_.any() || layout_dirty_)\n        return true;\n";
            for (const Element* e : nested)
                o << "    if (" << e->var << ".dil_pending_())\n        return true;\n";
            o << "    return false;\n}\n";

            if (rep_has_anim(info, rep))''')

# ---- the end of build() -------------------------------------------------------------------------
edit(E, r'''             "    dil_run_later_(c);   // whatever Dil.callLater() queued this frame\n"
             "\n    " << root << ".render(c);\n"''', r'''             "    dil_run_later_(c);   // whatever Dil.callLater() queued this frame\n"
             "\n    // Written after this frame's recompute -- by a timer, by a handler\n"
             "    // watching a change, by Dil.callLater() -- and so shown in the next.\n"
             "    if (dil_pending_())\n"
             "        dil::want_next_frame();\n"
             "\n    " << root << ".render(c);\n"''')
