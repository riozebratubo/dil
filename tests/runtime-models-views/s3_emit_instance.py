"""v9 stage 3, slice A: generated components and copies are dil::Instances, and a
component drives what was created into its containers."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')

# ---- the component class ----
e.rep(r'''        o << "\nclass " << c.name << " : public dil::Component\n{\npublic:\n"''',
      r'''        o << "\nclass " << c.name << " final : public dil::Component\n{\npublic:\n"''')
e.rep(r'''             "    void dil_attach_(const dil::Ctx* c);\n"
             "    void dil_sync_(const dil::Ctx& c);\n"
             "    bool dil_flush_(const dil::Ctx& c, int level);\n"
             "    bool dil_poll_scroll_();\n"
             "    bool dil_pending_() const;   // written to since the last recompute\n"
             "    void dil_run_later_(const dil::Ctx& c);\n"
             "    void dil_run_changed_(const dil::Ctx& c);\n"
             "\n    dil::Item& root() override { return " << c.root->var << "; }\n"
             "    const char* type_name() const override { return " << cxx_string(c.name) << "; }\n";
        if (c.has_anim)
            o << "\n    // Advances every animation this component, and anything inside it,\n"
                 "    // is running. First thing in a frame, so what moved is recomputed in it.\n"
                 "    bool dil_step_anims_(const dil::Ctx& c);\n";''', r'''             "    void dil_attach_(const dil::Ctx* c) override;\n"
             "    void dil_sync_(const dil::Ctx& c) override;\n"
             "    bool dil_flush_(const dil::Ctx& c, int level) override;\n"
             "    bool dil_poll_scroll_() override;\n"
             "    bool dil_pending_() const override;   // written to since the last recompute\n"
             "    void dil_run_later_(const dil::Ctx& c) override;\n"
             "    void dil_run_changed_(const dil::Ctx& c) override;\n"
             "    int  dil_passes_() const override { return " << info.passes << "; }\n"
             "\n    // Which generated class this is, for a handle: the app has no RTTI.\n"
             "    static const void* dil_type_id_() { static const char k_ = 0; return &k_; }\n"
             "    const void* dil_type_() const override { return dil_type_id_(); }\n"
             "\n    dil::Item& root() override { return " << c.root->var << "; }\n"
             "    const char* type_name() const override { return " << cxx_string(c.name) << "; }\n";
        if (c.has_anim)
            o << "\n    // Advances every animation this component, and anything inside it,\n"
                 "    // is running. First thing in a frame, so what moved is recomputed in it.\n"
                 "    bool dil_step_anims_(const dil::Ctx& c) override;\n";''')
e.rep(r'''    unsigned        seen_content_ = 0;
    float           last_scale_   = 0.0f;''', r'''    unsigned        seen_content_ = 0;
    uint32_t        seen_created_ = 0;   // dil_created_'s revision, as the layout last saw it
    float           last_scale_   = 0.0f;''') if '    unsigned        seen_content_ = 0;\n    float           last_scale_   = 0.0f;' in e.s else None
e.rep(r'''             "    unsigned        seen_content_ = 0;\n"''', r'''             "    unsigned        seen_content_ = 0;\n"
             "    uint32_t        seen_created_ = 0;   // dil_created_'s revision, as the layout last saw it\n"''')

# ---- per frame ----
e.rep(r'''        o << "\nvoid " << c.name << "::dil_attach_(const dil::Ctx* c)\n{\n"
             "    ctx_ = c;\n";
        each_copy(o, info, nullptr, "r_->dil_attach_(c);");''', r'''        o << "\nvoid " << c.name << "::dil_attach_(const dil::Ctx* c)\n{\n"
             "    ctx_ = c;\n"
             "    dil_created_.attach(c);\n";
        each_copy(o, info, nullptr, "r_->dil_attach_(c);");''')
created_sync = r'''             "    // What was created into this component's containers: driven like what\n"
             "    // the .dil wrote, and laid out again when the set of them changes.\n"
             "    dil_created_.sync(c);\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "    }\n"'''
e.rep(r'''             "        last_bounds_ = " << root << ".frame;\n"
             "        dirty_.or_mask(" << g << "::kMasks[" << g << "::S_bounds]);\n"
             "    }\n"
             "    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";''', r'''             "        last_bounds_ = " << root << ".frame;\n"
             "        dirty_.or_mask(" << g << "::kMasks[" << g << "::S_bounds]);\n"
             "    }\n"
             "    sync();\n"
''' + created_sync + r''';
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";''')
e.rep(r'''             "    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        each_copy(o, info, nullptr, "r_->dil_sync_(c);");
        o << "    update(c);\n";''', r'''             "    sync();\n"
''' + created_sync + r''';
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        each_copy(o, info, nullptr, "r_->dil_sync_(c);");
        o << "    update(c);\n";''')
e.rep(r'''        each_copy(o, info, nullptr, "if (r_->dil_flush_(c, level))\n            need_ = true;");
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_flush_(c, level))\n        need_ = true;\n";
        if (any_anim_elem(info))''', r'''        each_copy(o, info, nullptr, "if (r_->dil_flush_(c, level))\n            need_ = true;");
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_flush_(c, level))\n        need_ = true;\n";
        o << "    if (dil_created_.flush(c, level))\n        need_ = true;\n";
        if (any_anim_elem(info))''')
e.rep(r'''        o << "\nbool " << c.name << "::dil_poll_scroll_()\n{\n    bool moved_ = false;\n";
        if (scroll)
            o << "    if (poll_scroll())\n        moved_ = true;\n";''', r'''        o << "\nbool " << c.name << "::dil_poll_scroll_()\n{\n    bool moved_ = false;\n";
        if (scroll)
            o << "    if (poll_scroll())\n        moved_ = true;\n";
        o << "    if (dil_created_.poll())\n        moved_ = true;\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "        moved_ = true;\n    }\n";''')
e.rep(r'''        each_copy(o, info, nullptr, "if (r_->dil_pending_())\n            return true;");
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_pending_())\n        return true;\n";
        o << "    return false;\n}\n";''', r'''        each_copy(o, info, nullptr, "if (r_->dil_pending_())\n            return true;");
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_pending_())\n        return true;\n";
        o << "    if (dil_created_.pending())\n        return true;\n"
             "    return false;\n}\n";''')
e.rep(r'''        each_copy(o, info, nullptr, "r_->dil_run_later_(c);");''', r'''        each_copy(o, info, nullptr, "r_->dil_run_later_(c);");
        o << "    dil_created_.run_later(c);   // and what destroy() marked goes\n";''')
e.rep(r'''        each_copy(o, info, nullptr, "r_->dil_run_changed_(c);");
        o << "}\n";

        repeat_defs(o, info);''', r'''        each_copy(o, info, nullptr, "r_->dil_run_changed_(c);");
        o << "    dil_created_.run_changed(c);\n";
        o << "}\n";

        repeat_defs(o, info);''')
e.rep(r'''        o << "\nvoid " << c.name << "::update(const dil::Ctx& c)\n{\n"
             "    bool need_ = dil_flush_(c, 0);\n"
             "    for (int pass = 1; pass <= " << g << "::kPasses; ++pass)\n    {\n"''', r'''        o << "\nvoid " << c.name << "::update(const dil::Ctx& c)\n{\n"
             "    bool need_ = dil_flush_(c, 0);\n"
             "    // What was created here may need more passes than the .dil does.\n"
             "    const int passes_ = dil::max_of(" << g << "::kPasses, dil_created_.passes());\n"
             "    for (int pass = 1; pass <= passes_; ++pass)\n    {\n"''')
# a rebuilt container gets what was created into it back
e.rep(r'''                if (ch->children.empty() || ch->detached)
                    continue;
                o << "    for (auto* r_ : " << rep_vec(*ch) << ")\n"
                     "        " << e->var << ".add(&r_->item());\n";
            }
            o << "}\n";''', r'''                if (ch->children.empty() || ch->detached)
                    continue;
                o << "    for (auto* r_ : " << rep_vec(*ch) << ")\n"
                     "        " << e->var << ".add(&r_->item());\n";
            }
            if (!scope)
                o << "    dil_created_.refill(" << e->var << ");   // what was created into it\n";
            o << "}\n";''')

# ---- copies ----
e.rep(r'''             "    class " << cls << "\n    {\n    public:\n"
             "        " << cls << "(" << c.name << "* o, " << (up.empty() ? "" : up + "* up, ")
          << "int i);\n"
             "        void dil_attach_(const dil::Ctx* c);\n"
             "        void dil_sync_(const dil::Ctx& c);\n"
             "        void dil_run_changed_(const dil::Ctx& c);\n"
             "        void dil_run_later_(const dil::Ctx& c);\n"
             "        bool dil_flush_(const dil::Ctx& c, int level);\n"
             "        bool dil_poll_scroll_();\n"
             "        bool dil_pending_() const;\n"
             "        void dil_set_index_(int i);\n";''', r'''             "    class " << cls << " final : public dil::Instance\n    {\n    public:\n"
             "        " << cls << "(" << c.name << "* o, " << (up.empty() ? "" : up + "* up, ")
          << "int i);\n"
             "        void dil_attach_(const dil::Ctx* c) override;\n"
             "        void dil_sync_(const dil::Ctx& c) override;\n"
             "        void dil_run_changed_(const dil::Ctx& c) override;\n"
             "        void dil_run_later_(const dil::Ctx& c) override;\n"
             "        bool dil_flush_(const dil::Ctx& c, int level) override;\n"
             "        bool dil_poll_scroll_() override;\n"
             "        bool dil_pending_() const override;\n"
             "        static const void* dil_type_id_() { static const char k_ = 0; return &k_; }\n"
             "        const void* dil_type_() const override { return dil_type_id_(); }\n"
             "        dil::Item& dil_item_() override { return item(); }\n"
             "        void dil_set_index_(int i);\n";''')
e.rep(r'''        if (rep_has_anim(info, rep))
            o << "        bool dil_step_anims_(const dil::Ctx& c);\n";''', r'''        if (rep_has_anim(info, rep))
            o << "        bool dil_step_anims_(const dil::Ctx& c) override;\n";''')
e.save()

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''void Created::sync(const Ctx& c)
{
    for (Entry& e : items_)
        if (!e.dying)
            e.inst->dil_sync_(c);
}''', r'''// A created instance's animations advance here, with its sync: after the
// frame's input, before its recompute, which is early enough to be seen in it.
void Created::sync(const Ctx& c)
{
    for (Entry& e : items_)
        if (!e.dying)
        {
            e.inst->dil_step_anims_(c);
            e.inst->dil_sync_(c);
        }
}''')
c.save()
print('ok')
