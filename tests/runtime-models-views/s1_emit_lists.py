import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch
p = Patch('dil/compiler/dil_emit.cpp')

# path_write: capture the row index and say what changed
p.rep(r'''        std::string ptr = "p0_";
        std::string closing;
        for (size_t i = 0; i < s.path.size(); ++i)
        {
            const std::string next = "p" + std::to_string(i + 1) + "_";
            if (s.path[i].field)
            {
                o << ind << "auto* " << next << " = &" << ptr << "->" << s.path[i].field->cxx << ";\n";
            }
            else
            {
                o << ind << "if (auto* " << next << " = dil::at_ptr(*" << ptr << ", "
                  << ex(*s.path[i].index, plain) << ", " << line << "))\n" << ind << "{\n";
                closing = ind + "}\n" + closing;
                ind += "    ";
            }
            ptr = next;
        }
''', r'''        // v9: a list a repeated block follows is told which row changed, and
        // which field of it, or where rows came and went.
        const bool        follow = prop && s.prop->as_model;
        const std::string lref   = follow ? std::string(k.out()) + "dil_list_" + s.prop->name + "_"
                                          : std::string();
        const bool        row_write = follow && !s.path.empty() && !s.path[0].field;
        if (row_write)
            o << ind << "const int row_ = " << ex(*s.path[0].index, plain) << ";\n";
        if (follow && s.path.empty() && call && call->text == "removeAt")
            o << ind << "const int row_ = " << ex(*call->a[0], plain) << ";\n";
        if (follow && s.path.empty() && call && call->text == "clear")
            o << ind << "const int rows_ = (int)p0_->size();\n";

        std::string ptr = "p0_";
        std::string closing;
        for (size_t i = 0; i < s.path.size(); ++i)
        {
            const std::string next = "p" + std::to_string(i + 1) + "_";
            if (s.path[i].field)
            {
                o << ind << "auto* " << next << " = &" << ptr << "->" << s.path[i].field->cxx << ";\n";
            }
            else
            {
                o << ind << "if (auto* " << next << " = dil::at_ptr(*" << ptr << ", "
                  << (i == 0 && row_write ? std::string("row_") : ex(*s.path[i].index, plain))
                  << ", " << line << "))\n" << ind << "{\n";
                closing = ind + "}\n" + closing;
                ind += "    ";
            }
            ptr = next;
        }
''')
p.rep(r'''        else if (call->text == "removeAt")
        {
            const std::string rm = "dil::remove_at(*" + ptr + ", " + ex(*call->a[0], plain) + ", " + line + ")";''', r'''        else if (call->text == "removeAt")
        {
            const std::string at = (follow && s.path.empty()) ? std::string("row_")
                                                              : ex(*call->a[0], plain);
            const std::string rm = "dil::remove_at(*" + ptr + ", " + at + ", " + line + ")";''')
p.rep(r'''        o << closing;
        if (prop)
        {
            const std::string g  = info.comp->name + "_g";
            const Slot&       sl = info.slots[(size_t)s.prop->slot];
            o << in << "    if (wrote_)\n"
              << in << "        " << k.out() << "dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(sl) << "]);\n";
        }
        o << in << "}\n";
    }''', r'''        o << closing;
        if (prop)
        {
            const std::string g  = info.comp->name + "_g";
            const Slot&       sl = info.slots[(size_t)s.prop->slot];
            o << in << "    if (wrote_)\n"
              << in << "    {\n"
              << in << "        " << k.out() << "dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(sl) << "]);\n";
            if (follow && row_write)
            {
                // The first field below the row, when there is one, is all
                // that can have changed.
                const std::string fields =
                    (s.path.size() > 1 && s.path[1].field && s.prop->type.elem &&
                     s.prop->type.elem->kind == TypeKind::Struct && s.prop->type.elem->st)
                    ? s.prop->type.elem->st->cxx + "::F_" + s.path[1].field->cxx
                    : std::string("dil::kAllFields");
                o << in << "        " << lref << ".changed(row_, row_, " << fields << ");\n";
            }
            else if (follow && call && call->text == "append")
                o << in << "        " << lref << ".inserted(" << lref << ".count() - 1, " << lref
                  << ".count() - 1);\n";
            else if (follow && call && call->text == "removeAt")
                o << in << "        " << lref << ".removed(row_, row_);\n";
            else if (follow && call && call->text == "clear")
                o << in << "        " << lref << ".removed(0, rows_ - 1);\n";
            o << in << "    }\n";
        }
        o << in << "}\n";
    }''')

# setter of a list a block follows: a whole new list starts the copies again
p.rep(r'''            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                 "    if (" << p.name << "_ == v)\n        return;\n"
                 "    " << p.name << "_ = v;\n"
                 "    dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            if (changed_handler(info, &p))''', r'''            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                 "    if (" << p.name << "_ == v)\n        return;\n"
                 "    " << p.name << "_ = v;\n"
                 "    dirty_.or_mask(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            if (p.as_model)
                o << "    dil_list_" << p.name << "_.reset();   // a whole new list\n";
            if (changed_handler(info, &p))''')

# derived list property a block follows
p.rep(r'''            return s.prop->name + "_ = " + ex(*s.prop->init, member) + ";";
        }''', r'''            // v9: a list a repeated block follows starts its copies again when
            // it comes out different.
            if (s.prop->as_model)
                return "{ auto v_ = " + ex(*s.prop->init, member) + "; if (" + s.prop->name +
                       "_ != v_) { " + s.prop->name + "_ = std::move(v_); dil_list_" +
                       s.prop->name + "_.reset(); } }";

            return s.prop->name + "_ = " + ex(*s.prop->init, member) + ";";
        }''')
p.save()
