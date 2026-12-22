import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_emit.cpp')
p.rep(r'''            // v9: a list a repeated block follows starts its copies again when
            // it comes out different.
            if (s.prop->as_model)
                return "{ auto v_ = " + ex(*s.prop->init, member) + "; if (" + s.prop->name +
                       "_ != v_) { " + s.prop->name + "_ = std::move(v_); dil_list_" +
                       s.prop->name + "_.reset(); } }";

            return s.prop->name + "_ = " + ex(*s.prop->init, member) + ";";''', r'''            return s.prop->name + "_ = " + ex(*s.prop->init, member) + ";";''')
p.rep(r'''            // A property something watches has to know whether it really
            // changed, not just that it was recomputed.
            if (changed_handler(info, s.prop))''', r'''            // v9: a list a repeated block follows starts its copies again when
            // it comes out different.
            if (s.prop->as_model)
                return "{ auto v_ = " + ex(*s.prop->init, member) + "; if (" + s.prop->name +
                       "_ != v_) { " + s.prop->name + "_ = std::move(v_); dil_list_" +
                       s.prop->name + "_.reset();" +
                       (changed_handler(info, s.prop)
                            ? " changed_.set(" + info.comp->name + "_g::" + slot_id(s) + ");"
                            : std::string()) +
                       " } }";

            // A property something watches has to know whether it really
            // changed, not just that it was recomputed.
            if (changed_handler(info, s.prop))''')
p.save()
