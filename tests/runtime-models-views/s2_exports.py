"""v9 stage 2: what a copy writes by itself -- its own property, one of its
elements' -- is told to what reads it in the scopes around the copy."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

d = Patch('tests/runtime-models-views/s2_docs.py')
d.rep(r'''- A copy's own property written by a handler does not tell what reads it
  outside the copy -- a column's height -- until something else there changes.''', r'''''')
d.save()

e = Patch('dil/compiler/dil_emit.cpp')
# which slots a copy dirties by itself
e.rep(r'''    static std::string row_type_cxx(const Element& rep)''', r'''    // A slot a copy can dirty by itself: its row, its own property, or one of
    // its elements' properties a handler writes.
    static bool copy_writes(const Slot& s)
    {
        return slot_block(s) && (s.is_row || s.is_block_prop || s.source || s.breakable);
    }

    // What writing such a slot from `copy` -- "", "self." -- dirties in the
    // scopes around the copy, as statements.
    std::string exports_of(const Info& info, int slot, const std::string& copy) const
    {
        const Slot& s = info.slots[(size_t)slot];
        if (!copy_writes(s))
            return std::string();
        const std::string                 g      = info.comp->name + "_g";
        const std::vector<const Element*> around = scopes_around(*slot_block(s));
        std::string                       out;
        for (size_t k = 0; k < around.size(); ++k)
            if (!outer_part(info, slot, around[k]).empty())
                out += " " + copy + path_up(k, around[k]) + "dirty_.or_mask(" + g + "::kX" +
                       std::to_string(slot) + "_" + std::to_string(k) + ");";
        return out;
    }

    static std::string row_type_cxx(const Element& rep)''')
# the tables: every such slot, not only rows
e.rep(r'''        // v9: what a copy's row changing dirties in each scope around it.
        for (const Element* rep : info.repeats)
        {
            const std::vector<const Element*> around = scopes_around(*rep);
            for (const auto& rs : rep->row_slots)
                for (size_t k = 0; k < around.size(); ++k)
                {
                    const std::vector<uint64_t> x = outer_part(info, rs.second, around[k]);
                    if (x.empty())
                        continue;
                    o << "const uint64_t kX" << rs.second << "_" << k << "[" << info.words << "] = ";
                    words(o, x);
                    o << ";  // what reads " << slot_label(info.slots[(size_t)rs.second]) << " in "
                      << (around[k] ? block_name(*around[k]) : std::string("the component")) << "\n";
                }
        }''', r'''        // v9: what a copy dirties by itself -- its row changing, a handler
        // writing its property -- dirties in each scope around it.
        for (const Slot& s : info.slots)
        {
            if (!copy_writes(s))
                continue;
            const std::vector<const Element*> around = scopes_around(*slot_block(s));
            for (size_t k = 0; k < around.size(); ++k)
            {
                const std::vector<uint64_t> x = outer_part(info, s.index, around[k]);
                if (x.empty())
                    continue;
                o << "const uint64_t kX" << s.index << "_" << k << "[" << info.words << "] = ";
                words(o, x);
                o << ";  // what reads " << slot_label(s) << " in "
                  << (around[k] ? block_name(*around[k]) : std::string("the component")) << "\n";
            }
        }''')
# a copy's own property
e.rep(r'''                 "    " << bp.name << "_ = v;\n"
                 "    dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)bp.slot]) << "]);\n}\n";''', r'''                 "    " << bp.name << "_ = v;\n"
                 "    dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)bp.slot]) << "]);\n";
            const std::string x = exports_of(info, bp.slot, "");
            if (!x.empty())
                o << "   " << x << "\n";
            o << "}\n";''')
# an element's property a handler writes in a copy
e.rep(r'''            if (sl.breakable)
                o << in << on << "broken_.set(" << g << "::" << slot_id(sl) << ");\n";
            o << in << on << "dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(sl) << "]);\n";
            break;''', r'''            if (sl.breakable)
                o << in << on << "broken_.set(" << g << "::" << slot_id(sl) << ");\n";
            o << in << on << "dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(sl) << "]);\n";
            const std::string x = exports_of(info, sl.index, on);
            if (!x.empty())
                o << in << x.substr(1) << "\n";
            break;''')
# rows: the same helper
e.rep(r'''            o << at << "dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            for (size_t k = 0; k < around.size(); ++k)
                if (!outer_part(info, rs.second, around[k]).empty())
                    o << at << path_up(k, around[k]) << "dirty_.or_mask(" << g << "::kX" << rs.second
                      << "_" << k << ");\n";''', r'''            o << at << "dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            const std::string x = exports_of(info, rs.second, "");
            if (!x.empty())
                o << at << x.substr(1) << "\n";''')
e.save()
print('ok')
