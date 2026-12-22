import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_emit.cpp')
p.rep(r'''    const uint64_t* const due = level <= " << g << "::kPasses\n"
             "                              ? " << g << "::kLevels[level] : nullptr;\n"
             "    if (due && dirty_.intersects(due))\n    {\n"
             "        if (dirty_.intersects_both(due, " << g << "::kLayoutMask))\n"
             "            layout_dirty_ = true;\n"
             "        switch (level)\n        {\n";
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            bool any = false;
            for (int idx : info.order)
            {
                const Slot& s = info.slots[(size_t)idx];
                if (s.level != lv || !s.elem || slot_block(s) != rep || s.is_index || s.is_row)
                    continue;
                const std::string stmt = slot_stmt_in(s, in_it, info);
                if (stmt.empty())
                    continue;
                if (!any)
                    o << "        case " << lv << ":\n";
                any = true;
                o << "            if (dirty_.test(" << g << "::" << slot_id(s) << ")"
                  << (s.breakable ? " && !broken_.test(" + g + "::" + slot_id(s) + ")"
                                  : std::string())
                  << ")\n                " << stmt << "\n";
            }
            if (any)
                o << "            break;\n";
        }
        o << "        default:\n            break;\n        }\n"
             "        dirty_.clear_mask(due);\n    }\n"''', r'''    const uint64_t* const due = level <= " << g << "::kPasses\n"
             "                              ? " << g << "::kLevels[level] : nullptr;\n"
             "    if (due && dirty_.intersects(due))\n    {\n"
             "        if (dirty_.intersects_both(due, " << g << "::kLayoutMask))\n"
             "            layout_dirty_ = true;\n";
        std::ostringstream cases;
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            bool any = false;
            for (int idx : info.order)
            {
                const Slot& s = info.slots[(size_t)idx];
                if (s.level != lv || !slot_in_copy(s, rep))
                    continue;
                const std::string stmt = slot_stmt_in(s, in_it, info);
                if (stmt.empty())
                    continue;
                if (!any)
                    cases << "        case " << lv << ":\n";
                any = true;
                cases << "            if (dirty_.test(" << g << "::" << slot_id(s) << ")"
                      << (s.breakable ? " && !broken_.test(" + g + "::" + slot_id(s) + ")"
                                      : std::string())
                      << ")\n                " << stmt << "\n";
            }
            if (any)
                cases << "            break;\n";
        }
        // A copy with nothing of its own to recompute still clears its bits.
        if (!cases.str().empty())
            o << "        switch (level)\n        {\n" << cases.str()
              << "        default:\n            break;\n        }\n";
        o << "        dirty_.clear_mask(due);\n    }\n"''')
p.rep(r'''    // Whether `outer` is `inner` or a block around it; null, the component,
    // is around everything.''', r'''    // Whether a copy of `rep` recomputes slot `s`: its elements' bindings, and
    // the counts of the blocks inside it.
    static bool slot_in_copy(const Slot& s, const Element* rep)
    {
        return s.elem && slot_block(s) == rep && !s.is_index && !s.is_row;
    }

    // Whether `outer` is `inner` or a block around it; null, the component,
    // is around everything.''')
p.save()
print('ok')
