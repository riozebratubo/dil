"""v9 stage 3: the pointer a handle resolves to is named uniquely, so a read
through a handle inside a write through one shadows nothing."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''            const std::string read = ht.tmpl ? e.handle_prop->name + "_" : e.handle_prop->name + "()";
            return "[&]() -> " + cxx_type(e.type) + " { auto* p_ = dil::as<" + handle_cls(ht) + ">(" + h +
                   "); return p_ ? " + cxx_type(e.type) + "(p_->" + read + ") : " +
                   default_expr(e.type) + "; }()";''', r'''            const std::string read = ht.tmpl ? e.handle_prop->name + "_" : e.handle_prop->name + "()";
            const std::string p    = "p" + std::to_string(tmp_++) + "_";
            return "[&]() -> " + cxx_type(e.type) + " { auto* " + p + " = dil::as<" + handle_cls(ht) + ">(" +
                   h + "); return " + p + " ? " + cxx_type(e.type) + "(" + p + "->" + read + ") : " +
                   default_expr(e.type) + "; }()";''')
e.rep(r'''                const std::string cls  = e.object->type.name;
                const std::string call = "p_->fn_" + e.text + "(" + with + ")";
                if (e.func->ret == Type::Void)
                    return "[&]() { if (auto* p_ = dil::as<" + cls + ">(" + h + ")) " + call + "; }()";
                return "[&]() -> " + cxx_type(e.func->ret) + " { auto* p_ = dil::as<" + cls + ">(" + h +
                       "); return p_ ? " + cxx_type(e.func->ret) + "(" + call + ") : " +
                       default_expr(e.func->ret) + "; }()";''', r'''                const std::string cls  = handle_cls(e.object->type);
                const std::string p    = "p" + std::to_string(tmp_++) + "_";
                const std::string call = p + "->fn_" + e.text + "(" + with + ")";
                if (e.func->ret == Type::Void)
                    return "[&]() { if (auto* " + p + " = dil::as<" + cls + ">(" + h + ")) " + call + "; }()";
                return "[&]() -> " + cxx_type(e.func->ret) + " { auto* " + p + " = dil::as<" + cls + ">(" +
                       h + "); return " + p + " ? " + cxx_type(e.func->ret) + "(" + call + ") : " +
                       default_expr(e.func->ret) + "; }()";''')
e.rep(r'''        case Target::HandleProp:
            o << in << "if (auto* p_ = dil::as<" << handle_cls(s.target->a[0]->type) << ">("
              << ex(*s.target->a[0], plain) << "))\n"
              << in << "    p_->set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;''', r'''        case Target::HandleProp:
        {
            const std::string p = "p" + std::to_string(tmp_++) + "_";
            o << in << "if (auto* " << p << " = dil::as<" << handle_cls(s.target->a[0]->type) << ">("
              << ex(*s.target->a[0], plain) << "))\n"
              << in << "    " << p << "->set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;
        }''')
e.save()
print('ok')
