"""v9 stage 2: how many copies each block has, for the preview's inspector and
its dump."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

pool = Patch('dil/runtime/dil_pool.h')
pool.rep(r'''            at = ::operator new(sizeof(T));
        }
        return new (at) T(std::forward<A>(a)...);
    }

    void drop(T* t)
    {
        if (!t)
            return;
        t->~T();
        free_.push_back(t);
    }

    // Memory kept for copies that do not exist right now.
    size_t spare() const { return free_.size(); }

private:
    std::vector<void*> free_;
};''', r'''            at = ::operator new(sizeof(T));
            ++allocated_;
        }
        ++made_;
        return new (at) T(std::forward<A>(a)...);
    }

    void drop(T* t)
    {
        if (!t)
            return;
        t->~T();
        ++dropped_;
        free_.push_back(t);
    }

    // Memory kept for copies that do not exist right now; how many copies were
    // ever made and dropped; and how many times it asked the heap for one.
    size_t spare() const { return free_.size(); }
    size_t made() const { return made_; }
    size_t dropped() const { return dropped_; }
    size_t allocated() const { return allocated_; }

private:
    std::vector<void*> free_;
    size_t             made_      = 0;
    size_t             dropped_   = 0;
    size_t             allocated_ = 0;
};''')
pool.rep(r'''    std::vector<T*>& items() { return v_; }
    Pool<T>&         pool() { return pool_; }''', r'''    std::vector<T*>& items() { return v_; }
    Pool<T>&         pool() { return pool_; }
    const Pool<T>&   pool() const { return pool_; }''')
pool.save()

r = Patch('dil/runtime/dil_reflect.h')
r.rep(r'''struct TypeInfo
{''', r'''// v9: one repeated block -- a `for`, an `if` branch, a Repeater, an
// Instantiator, a Loader's Component -- as dilc numbered it.
struct BlockInfo
{
    const char* name;      // its id, or "Repeater", "for c", "if3", ...
    int         parent;    // the block it is written in, or -1
    int         element;   // the element holding its copies, or -1
};

// How many copies a block has now, across every copy of the blocks around it:
// live, kept in its pool to be made again, and made and dropped so far.
struct BlockCount
{
    int live      = 0;
    int spare     = 0;
    int made      = 0;
    int dropped   = 0;
    int allocated = 0;   // times its pool asked the heap for memory
    int bytes     = 0;   // what one copy weighs
};

struct TypeInfo
{''')
r.rep(r'''    const SlotInfo*    slots;
    int                slot_count;
    const DebugState* (*debug)(const Component*);
''', r'''    const SlotInfo*    slots;
    int                slot_count;
    const DebugState* (*debug)(const Component*);

    // v9: the blocks, and how many copies each has now; `out` has
    // block_count entries.
    const BlockInfo* blocks      = nullptr;
    int              block_count = 0;
    void (*block_counts)(const Component*, BlockCount* out) = nullptr;
''')
r.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''             "    static dil::Item* dil_element_at_(dil::Component* c_, int i_);\n"
             "    static const dil::DebugState* dil_debug_of_(const dil::Component* c_);\n"
             "#endif\n";''', r'''             "    static dil::Item* dil_element_at_(dil::Component* c_, int i_);\n"
             "    static const dil::DebugState* dil_debug_of_(const dil::Component* c_);\n";
        if (!info.repeats.empty())
            o << "    static void dil_block_counts_(const dil::Component* c_, dil::BlockCount* out_);\n";
        o << "#endif\n";''')
e.rep(r'''        o << "\nconst dil::TypeInfo kType = {\n"
             "    " << cxx_string(c.name) << ",\n"
             "    " << (props_n ? "kProps" : "nullptr") << ", "
          << props_n << ",\n"
             "    " << (callbacks_n ? "kCallbacks" : "nullptr") << ", "
          << callbacks_n << ",\n"
             "    kElements, " << info.elements.size() << ",\n"
             "    &" << c.name << "::dil_element_at_,\n"
             "    kSlots, " << info.slots.size() << ",\n"
             "    &" << c.name << "::dil_debug_of_\n};\n"''', r'''        // v9: the blocks, parents before what is written in them.
        if (!info.repeats.empty())
        {
            o << "\nconst dil::BlockInfo kBlocks[] = {\n";
            for (const Element* rep : info.repeats)
                o << "    { " << cxx_string(block_name(*rep)) << ", "
                  << (rep->owning_repeat ? rep->owning_repeat->repeat_index : -1) << ", "
                  << (rep->parent ? rep->parent->index : -1) << " },\n";
            o << "};\n";
        }

        o << "\nconst dil::TypeInfo kType = {\n"
             "    " << cxx_string(c.name) << ",\n"
             "    " << (props_n ? "kProps" : "nullptr") << ", "
          << props_n << ",\n"
             "    " << (callbacks_n ? "kCallbacks" : "nullptr") << ", "
          << callbacks_n << ",\n"
             "    kElements, " << info.elements.size() << ",\n"
             "    &" << c.name << "::dil_element_at_,\n"
             "    kSlots, " << info.slots.size() << ",\n"
             "    &" << c.name << "::dil_debug_of_,\n";
        if (info.repeats.empty())
            o << "    nullptr, 0, nullptr\n};\n";
        else
            o << "    kBlocks, " << info.repeats.size() << ", &" << c.name << "::dil_block_counts_\n};\n";
        o << ""''')
e.rep(r'''        o << "\nconst dil::DebugState* " << c.name
          << "::dil_debug_of_(const dil::Component* c_)\n{\n"
             "    return &static_cast<const " << c.name << "*>(c_)->dil_debug_;\n}\n#endif\n";
    }''', r'''        o << "\nconst dil::DebugState* " << c.name
          << "::dil_debug_of_(const dil::Component* c_)\n{\n"
             "    return &static_cast<const " << c.name << "*>(c_)->dil_debug_;\n}\n";

        if (!info.repeats.empty())
        {
            o << "\nvoid " << c.name << "::dil_block_counts_(const dil::Component* c_, dil::BlockCount* out_)\n{\n"
                 "    const " << c.name << "& self = *static_cast<const " << c.name << "*>(c_);\n"
                 "    for (int b_ = 0; b_ < " << info.repeats.size() << "; ++b_)\n"
                 "        out_[b_] = dil::BlockCount{};\n"
                 "    auto add_ = [out_](int b_, int bytes_, size_t live_, const auto& pool_) {\n"
                 "        out_[b_].live      += (int)live_;\n"
                 "        out_[b_].spare     += (int)pool_.spare();\n"
                 "        out_[b_].made      += (int)pool_.made();\n"
                 "        out_[b_].dropped   += (int)pool_.dropped();\n"
                 "        out_[b_].allocated += (int)pool_.allocated();\n"
                 "        out_[b_].bytes      = bytes_;\n"
                 "    };\n";
            block_counts(o, info, nullptr, "self.", 1);
            o << "}\n";
        }
        o << "#endif\n";
    }

    // Each block's copies, reached through every copy of the blocks around it.
    void block_counts(std::ostringstream& o, const Info& info, const Element* scope,
                      const std::string& at, int depth) const
    {
        const std::string in((size_t)depth * 4, ' ');
        for (const Element* rep : blocks_in(info, scope))
        {
            o << in << "add_(" << rep->repeat_index << ", (int)sizeof(" << info.comp->name << "::"
              << rep_cls(*rep) << "), " << at << rep_vec(*rep) << ".size(), " << at << rep_vec(*rep)
              << ".pool());\n";
            if (blocks_in(info, rep).empty())
                continue;
            const std::string v = "r" + std::to_string(depth) + "_";
            o << in << "for (const auto* " << v << " : " << at << rep_vec(*rep) << ")\n" << in << "{\n";
            block_counts(o, info, rep, v + "->", depth + 1);
            o << in << "}\n";
        }
    }''')
e.save()

pv = Patch('dil/preview/dil_preview.cpp')
pv.rep(r'''    fprintf(f, "\n# frames that did work: layout passes, flushes, measures, "''', r'''    // v9: each repeated block's copies, as the last frame left them.
    if (t->block_count > 0 && t->block_counts)
    {
        std::vector<dil::BlockCount> n((size_t)t->block_count);
        t->block_counts(g.screen, n.data());
        fprintf(f, "\n# blocks: live copies, kept in the pool, made and dropped so far, "
                   "heap allocations, bytes a copy\n");
        for (int i = 0; i < t->block_count; ++i)
            fprintf(f, "block %2d  %-24s live %4d  spare %4d  made %5d  dropped %5d  alloc %4d  bytes %d\n",
                    i, t->blocks[i].name, n[(size_t)i].live, n[(size_t)i].spare, n[(size_t)i].made,
                    n[(size_t)i].dropped, n[(size_t)i].allocated, n[(size_t)i].bytes);
    }

    fprintf(f, "\n# frames that did work: layout passes, flushes, measures, "''')
pv.rep(r'''    // ---- the whole graph ------------------------------------------------------
    if (t->slot_count > 0 && ImGui::TreeNode("slots"))''', r'''    // ---- v9: repeated blocks ---------------------------------------------------
    if (t->block_count > 0 && t->block_counts && ImGui::TreeNode("blocks"))
    {
        std::vector<dil::BlockCount> n((size_t)t->block_count);
        t->block_counts(g.screen, n.data());
        int live = 0;
        long bytes = 0;
        for (const dil::BlockCount& b : n)
        {
            live += b.live;
            bytes += (long)b.live * b.bytes;
        }
        ImGui::TextDisabled("%d copies live, %ld bytes of them", live, bytes);
        if (ImGui::BeginTable("##blocks", 6,
                              ImGuiTableFlags_SizingStretchProp | ImGuiTableFlags_RowBg))
        {
            ImGui::TableSetupColumn("block");
            ImGui::TableSetupColumn("live");
            ImGui::TableSetupColumn("spare");
            ImGui::TableSetupColumn("made");
            ImGui::TableSetupColumn("dropped");
            ImGui::TableSetupColumn("bytes");
            ImGui::TableHeadersRow();
            for (int i = 0; i < t->block_count; ++i)
            {
                const dil::BlockInfo& b = t->blocks[i];
                int depth = 0;
                for (int p = b.parent; p >= 0 && depth < 8; p = t->blocks[p].parent)
                    ++depth;
                ImGui::TableNextRow();
                ImGui::TableNextColumn();
                ImGui::Text("%*s%s", depth * 2, "", b.name);
                ImGui::TableNextColumn();
                ImGui::Text("%d", n[(size_t)i].live);
                ImGui::TableNextColumn();
                ImGui::Text("%d", n[(size_t)i].spare);
                ImGui::TableNextColumn();
                ImGui::Text("%d", n[(size_t)i].made);
                ImGui::TableNextColumn();
                ImGui::Text("%d", n[(size_t)i].dropped);
                ImGui::TableNextColumn();
                ImGui::Text("%d", n[(size_t)i].bytes);
            }
            ImGui::EndTable();
        }
        ImGui::TreePop();
    }

    // ---- the whole graph ------------------------------------------------------
    if (t->slot_count > 0 && ImGui::TreeNode("slots"))''')
pv.save()
print('ok')
