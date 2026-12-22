# v2.4 bug found by v5 stage 3's tag cloud: an instance that is a repeated
# block's delegate -- `for i in 0..n { Tag { } }` -- was driven by the
# component as if it were one of its own members (n9_.dil_sync_(c)), and did
# not compile. The copy owns it, so the component now leaves it out and asks
# each copy to sync it, run its change handlers and its Dil.callLater work, as
# copies already did for attaching, flushing and scroll polling.
import sys
sys.path.insert(0, 'tests/runtime-layout')
from patchlib import patch, patch_multi

E = 'dil/compiler/dil_emit.cpp'

patch_multi(E, [
(r'''        std::vector<const Element*> instances;
        for (const Element* e : info.elements)
            if (e->instance_of)
                instances.push_back(e);
''',
r'''        std::vector<const Element*> instances;
        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat)   // a copy drives the ones it holds
                instances.push_back(e);
''', 1),
(r'''        for (const Element* e : info.elements)
            if (e->instance_of && e->instance_of->has_later)
                o << "    " << e->var << ".dil_run_later_(c);\n";
''',
r'''        for (const Element* e : info.elements)
            if (e->instance_of && e->instance_of->has_later && !e->owning_repeat)
                o << "    " << e->var << ".dil_run_later_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_run_later_(c);\n";
''', 1),
(r'''        for (const Element* e : info.elements)
            if (e->instance_of)
                o << "    " << e->var << ".dil_run_changed_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    (void)rep" << rep->repeat_index << "_;\n";
''',
r'''        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat)
                o << "    " << e->var << ".dil_run_changed_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_run_changed_(c);\n";
''', 1),
# dil_sync_() and build() both sync the instances; both now sync the copies' too.
(r'''             "    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
''',
r'''             "    sync();\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_(c);\n";
        for (const Element* rep : info.repeats)
            o << "    for (auto& r_ : rep" << rep->repeat_index << "_)\n"
                 "        r_->dil_sync_(c);\n";
''', 2),
(r'''        for (const Element* e : info.elements)
            if (e->instance_of && !e->id.empty())
''',
r'''        for (const Element* e : info.elements)
            if (e->instance_of && !e->id.empty() && !e->owning_repeat)
''', 1),
(r'''                 "        void dil_attach_(const dil::Ctx* c);\n"
''',
r'''                 "        void dil_attach_(const dil::Ctx* c);\n"
                 "        void dil_sync_(const dil::Ctx& c);\n"
                 "        void dil_run_changed_(const dil::Ctx& c);\n"
                 "        void dil_run_later_(const dil::Ctx& c);\n"
''', 1),
(r'''            o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
            for (const Element* e : nested)
                o << "    " << e->var << ".dil_attach_(c);\n";
            o << "}\n";
''',
r'''            o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
            for (const Element* e : nested)
                o << "    " << e->var << ".dil_attach_(c);\n";
            o << "}\n";

            // What the component does each frame for the instances it holds,
            // done by the copy for the ones inside it.
            o << "\nvoid " << cls << "::dil_sync_(const dil::Ctx& c)\n{\n    (void)c;\n";
            for (const Element* e : nested)
                o << "    " << e->var << ".dil_sync_(c);\n";
            o << "}\n";
            o << "\nvoid " << cls << "::dil_run_changed_(const dil::Ctx& c)\n{\n    (void)c;\n";
            for (const Element* e : nested)
                o << "    " << e->var << ".dil_run_changed_(c);\n";
            o << "}\n";
            o << "\nvoid " << cls << "::dil_run_later_(const dil::Ctx& c)\n{\n    (void)c;\n";
            for (const Element* e : nested)
                if (e->instance_of->has_later)
                    o << "    " << e->var << ".dil_run_later_(c);\n";
            o << "}\n";
''', 1),
])
