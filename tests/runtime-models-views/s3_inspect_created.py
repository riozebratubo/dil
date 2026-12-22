"""v9 stage 3: the preview's inspector counts what was created while running, by
type, in the screen and in whatever that created in turn; --dump-inspect writes
the same as `created` lines."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil.h')
h.rep(r'''    // A copy of a block shares its component's slot table: what went dirty
    // there goes dirty in it. A component has a table of its own and ignores it.
    virtual void dil_share_dirty_(const uint64_t* w) { (void)w; }''', r'''    // A copy of a block shares its component's slot table: what went dirty
    // there goes dirty in it. A component has a table of its own and ignores it.
    virtual void dil_share_dirty_(const uint64_t* w) { (void)w; }

    // For the inspector: what it is called, and the list of what was created
    // into its containers, when it has one.
    virtual const char*    dil_type_name_() const { return "instance"; }
    virtual const Created* dil_created_list_() const { return nullptr; }''')
h.rep(r'''    bool empty() const { return items_.empty(); }
    int  size() const { return (int)items_.size(); }''', r'''    bool empty() const { return items_.empty(); }
    int  size() const { return (int)items_.size(); }

    // Each instance not marked to go, with the container holding it.
    template <class F>
    void each(F f) const
    {
        for (const Entry& e : items_)
            if (!e.dying)
                f(*e.inst, e.container);
    }''')
h.rep(r'''    Item& dil_item_() override { return root(); }
''', r'''    Item& dil_item_() override { return root(); }
    const char*    dil_type_name_() const override { return type_name(); }
    const Created* dil_created_list_() const override { return &dil_created_; }
''')
h.save()

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''             "        dil::Item& dil_item_() override { return item(); }\n"''', r'''             "        dil::Item& dil_item_() override { return item(); }\n"
             "        const char* dil_type_name_() const override { return " << cxx_string(block_name(blk)) << "; }\n"''')
e.rep(r'''        if (scope_creates(info, rep))
            o << "        dil::Created    dil_created_;   // what was created into this copy's containers\n"
                 "        uint32_t        seen_created_ = 0;\n";''', r'''        if (scope_creates(info, rep))
            o << "        dil::Created    dil_created_;   // what was created into this copy's containers\n"
                 "        uint32_t        seen_created_ = 0;\n"
                 "        const dil::Created* dil_created_list_() const override { return &dil_created_; }\n";''')
e.save()

p = Patch('dil/preview/dil_preview.cpp')
p.rep(r'''    fprintf(f, "\n# frames that did work: layout passes, flushes, measures, "''', r'''    // v9 stage 3: what was created while running, by type.
    {
        std::vector<std::pair<std::string, int>> made;
        count_created(g.screen, made, 0);
        fprintf(f, "\n# created while running: live instances by type, in the screen and in "
                   "what it created\n");
        for (const auto& m : made)
            fprintf(f, "created  %-24s live %5d\n", m.first.c_str(), m.second);
    }

    fprintf(f, "\n# frames that did work: layout passes, flushes, measures, "''')
p.rep(r'''    // ---- the whole graph ------------------------------------------------------
    if (t->slot_count > 0 && ImGui::TreeNode("slots"))''', r'''    // ---- v9 stage 3: what was created while running ---------------------------
    {
        std::vector<std::pair<std::string, int>> made;
        count_created(g.screen, made, 0);
        int live = 0;
        for (const auto& m : made)
            live += m.second;
        if (ImGui::TreeNode("created", "created (%d live)", live))
        {
            if (made.empty())
                ImGui::TextDisabled("nothing created while running");
            for (const auto& m : made)
                ImGui::Text("%-24s %5d", m.first.c_str(), m.second);
            ImGui::TreePop();
        }
    }

    // ---- the whole graph ------------------------------------------------------
    if (t->slot_count > 0 && ImGui::TreeNode("slots"))''')
p.save()
print('ok')
