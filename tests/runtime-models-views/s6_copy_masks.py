"""v9 stage 6, from profiling the scale page again: a component handed its dirty
bits to every copy of every block whenever anything was dirty, and a list whose
content moves has a slot dirty in nearly every frame. dilc now writes, per
block, the slots its copies -- and the copies inside them -- evaluate, and the
bits go to a block's copies only when they touch those. A slot's mask already
holds everything that depends on it, so nothing a copy computes is missed."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''        words(o, info.geom_read_mask);
        o << ";\n\n";
''', r'''        words(o, info.geom_read_mask);
        o << ";\n\n";

        // v9 stage 6: per block, the slots its copies and the copies inside
        // them evaluate -- what the component's dirty bits are handed on for.
        for (const Element* rep : info.repeats)
        {
            std::vector<uint64_t> m((size_t)info.words, 0ull);
            for (const Slot& s : info.slots)
            {
                const Element* b = slot_block(s);
                if (b && encloses(rep, b))
                    m[(size_t)(s.index >> 6)] |= 1ull << (s.index & 63);
            }
            o << "const uint64_t kCopy" << rep->repeat_index << "[" << info.words << "] = ";
            words(o, m);
            o << ";  // what copies of " << block_name(*rep) << " evaluate\n";
        }
        if (!info.repeats.empty())
            o << "\n";
''')
e.rep(r'''    void each_copy_flush(std::ostringstream& o, const Info& info, const Element* scope) const
    {''', r'''    // The dirty bits handed to each block's copies, when they touch what the
    // copies evaluate.
    void each_copy_share(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        const std::string g = info.comp->name + "_g";
        for (const Element* rep : blocks_in(info, scope))
            o << "    if (dirty_.intersects(" << g << "::kCopy" << rep->repeat_index << "))\n"
                 "        for (auto* r_ : " << rep_vec(*rep) << ")\n"
                 "            r_->dirty_.or_mask(dirty_.w);\n";
    }

    void each_copy_flush(std::ostringstream& o, const Info& info, const Element* scope) const
    {''')
e.rep(r'''            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");''', r'''            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too -- in the copies of\n"
                 "    // each block that evaluates any of it.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy_share(o, info, nullptr);''')
e.rep(r'''            o << "    // The copies inside share the slot table too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");''', r'''            o << "    // The copies inside share the slot table too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy_share(o, info, rep);''')
e.save()
print('ok')
