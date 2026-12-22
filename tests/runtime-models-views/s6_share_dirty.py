"""v9 stage 6, from profiling the scale page: every flush of every level ORed the
component's dirty bits -- 25 words on the main screen -- into every copy of
every block, dirty or not. Nothing is shared when nothing is dirty."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''        if (!blocks_in(info, nullptr).empty())
            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too.\n";
        each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");
        if (any_creatable(info))
            o << "    dil_created_.share(dirty_.w);   // copies of an inline Component, created\n";''', r'''        if (!blocks_in(info, nullptr).empty() || any_creatable(info))
        {
            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy(o, info, nullptr, "r_->dirty_.or_mask(dirty_.w);");
            if (any_creatable(info))
                o << "    dil_created_.share(dirty_.w);   // copies of an inline Component, created\n";
            o << "    }\n";
        }''')
e.rep(r'''        if (!blocks_in(info, rep).empty())
            o << "    // The copies inside share the slot table too.\n";
        each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");
        if (creates && any_creatable(info))
            o << "    dil_created_.share(dirty_.w);\n";''', r'''        if (!blocks_in(info, rep).empty() || (creates && any_creatable(info)))
        {
            o << "    // The copies inside share the slot table too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy(o, info, rep, "r_->dirty_.or_mask(dirty_.w);");
            if (creates && any_creatable(info))
                o << "    dil_created_.share(dirty_.w);\n";
            o << "    }\n";
        }''')
e.save()
print('ok')
