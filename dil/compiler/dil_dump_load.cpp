// `dilc --dump-load <file.dil> [--controls ... --style ...]`: the File load_file()
// made -- imports followed, controls loaded, bases merged -- as text, before sema has
// read any of it. A dev tool: rdil's rdilc prints the same, and its differential tool
// (rdil's tools/rdilc-diff, --mode load) compares the two (rdil's DECISIONS.md D14).
//
// Keep it in step with rdil's rdilc/src/dump_load.rs: every line here has its twin there.

#include "dil_dump_load.h"
#include "dil_sema.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ostream>
#include <string>

namespace dilc
{
namespace
{

const char* const kExprKinds[] = { "Number", "StringLit", "BoolLit", "Ident",  "Member",   "Call",    "Unary",
                                   "Binary", "Ternary",   "Interp",  "StructLit", "ListLit", "Index", "Stmts" };
const char* const kStmtKinds[] = { "Expr", "Assign", "Let",   "If",       "For",  "While",
                                   "DoWhile", "Return", "Break", "Continue", "Block" };

struct Dump
{
    std::ostream& out;

    void str(const std::string& s)
    {
        out << '"';
        for (char c : s)
        {
            if (c == '\n') out << "\\n";
            else if (c == '\r') out << "\\r";
            else if (c == '\t') out << "\\t";
            else if (c == '\\') out << "\\\\";
            else if (c == '"') out << "\\\"";
            else out << c;
        }
        out << '"';
    }

    void loc(const Loc& l)
    {
        const char* f = l.file == 0 ? "." : loc_file_name(l.file);
        out << " @" << (f ? f : "?") << ':' << l.line << ':' << l.col;
    }

    void ind(int d)
    {
        for (int i = 0; i < d; ++i)
            out << "  ";
    }

    void names(const char* what, const std::vector<std::string>& v)
    {
        if (v.empty())
            return;
        out << ' ' << what << "=[";
        for (size_t i = 0; i < v.size(); ++i)
        {
            if (i) out << ',';
            str(v[i]);
        }
        out << ']';
    }

    void expr(const Expr* e)
    {
        if (!e)
        {
            out << "()";
            return;
        }
        out << '(' << kExprKinds[static_cast<int>(e->kind)];
        if (e->kind == ExprKind::Number)
        {
            uint64_t bits = 0;
            std::memcpy(&bits, &e->num, sizeof bits);
            char buf[24];
            std::snprintf(buf, sizeof buf, "%016llx", static_cast<unsigned long long>(bits));
            out << " n=" << buf << " u=" << static_cast<int>(e->unit) << (e->is_int ? " int" : "");
        }
        if (e->kind == ExprKind::BoolLit)
            out << (e->bval ? " true" : " false");
        if (!e->text.empty()) { out << " t="; str(e->text); }
        if (!e->qual.empty()) { out << " q="; str(e->qual); }
        if (!e->op.empty())   { out << " op="; str(e->op); }
        if (e->css_color) out << " css";
        if (e->inline_fn) out << " inline";
        names("f", e->fields);
        if (e->object) { out << " obj="; expr(e->object.get()); }
        for (const ExprPtr& x : e->a)
        {
            out << ' ';
            expr(x.get());
        }
        for (const InterpPart& p : e->parts)
        {
            if (p.is_expr) { out << " $"; expr(p.expr.get()); }
            else { out << " "; str(p.literal); }
        }
        if (e->block) { out << " "; block(e->block->stmts); }
        out << ')';
    }

    void block(const Block& b)
    {
        out << '{';
        for (const StmtPtr& s : b)
        {
            out << '[' << kStmtKinds[static_cast<int>(s->kind)];
            if (!s->name.empty()) { out << " n="; str(s->name); }
            if (!s->op.empty()) { out << " op="; str(s->op); }
            if (s->is_const) out << " const";
            if (s->handler_part) names("part", s->handler_params);
            if (s->is_native) { out << " native="; str(s->native); }
            if (s->decl.kind != TypeKind::Unknown) out << " decl=" << type_name(s->decl);
            if (s->target) { out << " tg="; expr(s->target.get()); }
            if (s->value) { out << " v="; expr(s->value.get()); }
            if (s->end) { out << " e="; expr(s->end.get()); }
            if (!s->body.empty()) { out << " b="; block(s->body); }
            if (!s->else_body.empty()) { out << " else="; block(s->else_body); }
            out << ']';
        }
        out << '}';
    }

    void params(const std::vector<Param>& ps)
    {
        out << '(';
        for (size_t i = 0; i < ps.size(); ++i)
        {
            if (i) out << ", ";
            const Param& p = ps[i];
            out << p.name << ':' << type_name(p.type);
            if (p.inferred) out << " inferred";
            if (p.writable) out << " writable";
            if (p.by_ref) out << " by_ref";
            if (p.def) { out << " = "; expr(p.def.get()); }
        }
        out << ')';
    }

    void prop(int d, const PropDecl& p)
    {
        ind(d);
        out << "prop " << p.name;
        if (!p.dotted.empty()) out << " dotted=" << p.dotted;
        out << " : " << type_name(p.type);
        if (p.readonly) out << " readonly";
        if (p.required) out << " required";
        if (p.is_default) out << " default";
        if (p.is_state) out << " state";
        if (p.persist) out << " persist";
        if (!p.persist_key.empty()) { out << " key="; str(p.persist_key); }
        if (!p.persist_cat.empty()) out << " cat=" << p.persist_cat;
        if (p.is_alias) out << " alias=" << p.alias_obj << '.' << p.alias_prop;
        if (p.from_base) out << " from_base";
        if (p.linked) out << " linked=" << p.linked->name;
        if (p.twoway_first) out << " twoway_first";
        if (p.hidden) out << " hidden";
        if (!p.bind_native.empty()) { out << " bind_native="; str(p.bind_native); }
        if (!p.native_get.empty()) { out << " native_get="; str(p.native_get); }
        if (!p.native_set.empty()) { out << " native_set="; str(p.native_set); }
        loc(p.loc);
        if (p.init) { out << " init="; expr(p.init.get()); }
        if (p.twoway) { out << " twoway="; expr(p.twoway.get()); }
        if (p.persist_by) { out << " persist_by="; expr(p.persist_by.get()); }
        out << '\n';
    }

    void signal(int d, const CallbackDecl& k)
    {
        ind(d);
        out << "signal " << k.name;
        params(k.params);
        if (k.from_base) out << " from_base";
        if (!k.native_sig.empty()) { out << " native_sig="; str(k.native_sig); }
        loc(k.loc);
        out << '\n';
    }

    void func(int d, const FuncDecl& f)
    {
        ind(d);
        out << "func " << f.name;
        params(f.params);
        out << " -> " << type_name(f.ret);
        if (f.ret_declared) out << " declared";
        if (f.is_override) out << " override";
        if (f.replaceable) out << " replaceable";
        if (f.nullable) out << " nullable";
        if (f.from_base) out << " from_base";
        if (f.is_native) { out << " native="; str(f.native); }
        loc(f.loc);
        for (const ExprPtr& r : f.reads) { out << " reads="; expr(r.get()); }
        out << ' ';
        block(f.body.stmts);
        out << '\n';
    }

    void assignment(int d, const char* what, const Assignment& x)
    {
        ind(d);
        out << what << ' ' << x.name;
        if (x.twoway) out << " twoway";
        if (x.from_derived) out << " from_derived";
        loc(x.loc);
        // What a ShaderEffect's translators left on it (--spirv-embed, --msl-embed,
        // --hlsl-fxc): length and FNV-1a of the bytes.
        auto hash = [&](const char* tag, const void* p, size_t n) {
            uint64_t h = 1469598103934665603ull;
            for (size_t i = 0; i < n; ++i)
            {
                h ^= ((const unsigned char*)p)[i];
                h *= 1099511628211ull;
            }
            char b[64];
            snprintf(b, sizeof b, " %s=%zu:%016llx", tag, n, (unsigned long long)h);
            out << b;
        };
        if (!x.spirv_words.empty()) hash("spirv", x.spirv_words.data(), x.spirv_words.size() * 4);
        if (!x.msl_source.empty()) hash("msl", x.msl_source.data(), x.msl_source.size());
        if (!x.hlsl_bytecode.empty()) hash("hlsl", x.hlsl_bytecode.data(), x.hlsl_bytecode.size());
        out << " = ";
        expr(x.value.get());
        out << '\n';
    }

    void paths(const std::vector<AnimTarget>& ts)
    {
        for (const AnimTarget& t : ts)
        {
            out << ' ';
            for (size_t i = 0; i < t.path.size(); ++i)
                out << (i ? "." : "") << t.path[i];
        }
    }

    void element(int d, const Element& e)
    {
        ind(d);
        out << "E " << e.kind;
        if (!e.id.empty()) out << " #" << e.id;
        if (!e.spelled.empty()) out << " spelled=" << e.spelled;
        names("aliases", e.id_aliases);
        if (e.from_base) out << " from_base";
        if (e.derived_root) out << " derived_root";
        if (e.stripped_accessible) out << " stripped_a11y";
        if (e.has_states) out << " has_states";
        if (e.element_states) out << " element_states";
        if (e.repeat) out << " repeat";
        if (e.repeat_element) out << " repeat_element";
        if (e.detached) out << " detached";
        if (e.branch >= 0) out << " branch=" << e.branch;
        if (e.if_chain) out << " if_chain";
        if (e.loader_choice) out << " loader_choice";
        if (e.in_menu) out << " in_menu";
        if (e.repeat_var_made) out << " var_made";
        if (!e.row_struct_name.empty()) out << " rows=" << e.row_struct_name;
        if (!e.state_enum.empty()) out << " state_enum=" << e.state_enum;
        if (!e.repeat_var.empty()) out << " var=" << e.repeat_var;
        if (!e.slot_name.empty()) out << " slot=" << e.slot_name;
        if (!e.attached_as.empty()) out << " attached=" << e.attached_as;
        if (!e.on_prop.empty()) out << " on=" << e.on_prop;
        if (!e.bar_part.empty()) out << " bar_part=" << e.bar_part;
        if (!e.from_component.empty()) out << " from_component=" << e.from_component;
        if (e.bar_flick) { out << " bar_flick"; loc(e.bar_flick->loc); }
        if (e.bar_vertical) out << " bar_vertical";
        loc(e.loc);
        out << '\n';
        if (e.repeat_from || e.repeat_to || e.repeat_model)
        {
            ind(d + 1);
            out << "range ";
            expr(e.repeat_from.get());
            out << ' ';
            expr(e.repeat_to.get());
            out << ' ';
            expr(e.repeat_model.get());
            loc(e.repeat_model_loc);
            out << '\n';
        }
        if (e.repeat_cond)
        {
            ind(d + 1);
            out << "cond ";
            expr(e.repeat_cond.get());
            out << '\n';
        }
        if (e.repeat_active)
        {
            ind(d + 1);
            out << "active ";
            expr(e.repeat_active.get());
            out << '\n';
        }
        if (e.in_view || e.view_section || e.overlay_written_in || !e.tree_rows_name.empty() ||
            !e.object_model_name.empty() || !e.section_role.empty() || e.section_first || e.section_labels ||
            e.table_columns_given || !e.sync_name.empty() || !e.col_provider_name.empty() ||
            !e.row_provider_name.empty())
        {
            ind(d + 1);
            out << "view" << (e.in_view ? " in_view" : "") << (e.view_section ? " section_block" : "");
            if (e.overlay_written_in) { out << " overlay_in"; loc(e.overlay_written_in->loc); }
            out << " tree=" << e.tree_rows_name << " om=" << e.object_model_name;
            loc(e.object_model_loc);
            out << " section=" << e.section_role;
            loc(e.section_loc);
            out << " first=" << (e.section_first ? 1 : 0) << " labels=" << e.section_labels
                << " cols=" << (e.table_columns_given ? 1 : 0);
            names("names", e.table_column_names);
            loc(e.table_columns_loc);
            out << " sync=" << e.sync_name;
            loc(e.sync_loc);
            out << " colp=" << e.col_provider_name;
            loc(e.col_provider_loc);
            out << " rowp=" << e.row_provider_name;
            loc(e.row_provider_loc);
            out << '\n';
        }
        if (e.cal_month || e.cal_year)
        {
            ind(d + 1);
            out << "cal ";
            expr(e.cal_month.get());
            out << ' ';
            expr(e.cal_year.get());
            out << '\n';
        }
        for (const Assignment& x : e.props)
            assignment(d + 1, "p", x);
        for (const Assignment& x : e.material)
            assignment(d + 1, "m", x);
        for (const Handler& h : e.handlers)
        {
            ind(d + 1);
            out << "h " << h.name;
            if (h.has_param_list) names("params", h.param_names);
            if (h.from_derived) out << " from_derived";
            if (h.function_value) out << " function_value";
            if (h.link_watch) out << " link_watch";
            if (h.merged) out << " merged";
            if (!h.watch_prop.empty()) out << " watch=" << h.watch_prop;
            if (h.is_native) { out << " native="; str(h.native); }
            loc(h.loc);
            out << ' ';
            block(h.body.stmts);
            out << '\n';
        }
        for (const PropDecl& p : e.block_props)
            prop(d + 1, p);
        for (const FuncDecl& f : e.local_func_decls)
            func(d + 1, f);
        for (const StateDecl& s : e.states)
        {
            ind(d + 1);
            out << "state " << s.name;
            if (s.when) { out << " when="; expr(s.when.get()); }
            for (const StateChange& c : s.changes)
            {
                out << " ";
                for (size_t i = 0; i < c.path.size(); ++i)
                    out << (i ? "." : "") << c.path[i];
                out << '=';
                expr(c.value.get());
            }
            for (const AnimateDecl& a : s.in) { out << " in:"; paths(a.targets); }
            for (const AnimateDecl& a : s.out) { out << " out:"; paths(a.targets); }
            out << '\n';
        }
        for (const AnimateDecl& a : e.animates)
        {
            ind(d + 1);
            out << "animate";
            paths(a.targets);
            out << '\n';
        }
        for (const ElementPtr& c : e.children)
            element(d + 1, *c);
    }

    void component(const Component& c)
    {
        out << "component " << c.name << " : " << c.base;
        if (c.imported) out << " imported";
        if (!c.state_enum.empty()) out << " state_enum=" << c.state_enum;
        out << " header=" << c.header << " dir=";
        str(c.dir);
        names("ancestors", c.ancestors);
        loc(c.loc);
        out << '\n';
        for (const PropDecl& p : c.props)
            prop(1, p);
        for (const CallbackDecl& k : c.callbacks)
            signal(1, k);
        for (const FuncDecl& f : c.funcs)
            func(1, f);
        for (const SlotDecl& s : c.slots)
            out << "  slot " << s.name << " holder=" << s.holder << " click=" << s.click_fn << '\n';
        for (const EnumItem& i : c.consts)
            out << "  const " << i.name << '=' << (i.has_value ? std::to_string(i.value) : std::string("-")) << '\n';
        if (c.root)
            element(1, *c.root);
    }

    void file(const File& f)
    {
        out << "headers";
        for (const std::string& h : f.headers)
            out << ' ' << h;
        out << '\n';
        for (const NativeBlock& b : f.natives)
        {
            out << "native " << b.line << ' ';
            str(b.text);
            out << '\n';
        }
        out << "native-text ";
        str(f.native);
        out << '\n';
        for (const UnusedComponent& u : f.unused_components)
        {
            out << "unused " << u.id;
            loc(u.begin);
            loc(u.end);
            out << '\n';
        }
        for (const EnumDecl& e : f.enums)
        {
            out << "enum " << e.name << (e.imported ? " imported" : "") << (e.states ? " states" : "");
            for (const EnumItem& i : e.items)
                out << ' ' << i.name;
            out << '\n';
        }
        for (const StructDecl& s : f.structs)
        {
            out << "struct " << s.name << (s.imported ? " imported" : "");
            for (const FieldDecl& x : s.fields)
                out << ' ' << x.name << ':' << type_name(x.type);
            out << '\n';
        }
        for (const GlobalDecl& g : f.globals)
        {
            out << "global " << g.name << (g.imported ? " imported" : "");
            if (g.has_native_to) { out << " native_to="; str(g.native_to); }
            out << '\n';
            for (const PropDecl& p : g.props)
                prop(1, p);
            for (const CallbackDecl& k : g.signals)
                signal(1, k);
            for (const FuncDecl& fn : g.funcs)
                func(1, fn);
        }
        for (const NativeTypeDecl& n : f.native_types)
            out << "native-type " << n.name << (n.imported ? " imported" : "") << (n.object ? " object" : "")
                << (n.base.empty() ? std::string() : " base=" + n.base) << '\n';
        for (const NativeElementDecl& n : f.native_elements)
            out << "native-element " << n.name << " : " << n.base << (n.imported ? " imported" : "") << '\n';
        for (const Component& c : f.components)
            component(c);
    }

    //-------------------------------------------------------------------------
    // --dump-sema: what sema's checker decided, after the File's dump. A
    // pointer prints as what it points to: {e3} f.enums[3], {s1} f.structs[1],
    // {b2} a value type, {r0} a regex struct, {c4} f.components[4], {n0}
    // f.native_types[0], {g1} f.globals[1]; an element as its place.
    // Grows with each slice of the checker rdilc ports (rdil's DECISIONS.md D14).
    //-------------------------------------------------------------------------

    const File* fp = nullptr;

    // What only check() decides (a global's derived and inputs, a function's reads),
    // printed: rdilc has ported check() (slice 2, 2026-12-06).
    static constexpr bool kChecked = true;

    template <class T, class C>
    static int index_in(const C& c, const T* p)
    {
        int i = 0;
        for (const T& x : c)
        {
            if (&x == p)
                return i;
            ++i;
        }
        return -1;
    }

    void ty(const Type& t)
    {
        const auto inner = [&](const char* what, const std::shared_ptr<const Type>& e) {
            out << what << '<';
            if (e) ty(*e); else out << '?';
            out << '>';
        };
        switch (t.kind)
        {
        case TypeKind::List:  inner("list", t.elem); return;
        case TypeKind::Model: inner("model", t.elem); return;
        case TypeKind::Table: inner("table", t.elem); return;
        case TypeKind::Tree:  inner("tree", t.elem); return;
        case TypeKind::Map:
            out << "map<";
            if (t.key) ty(*t.key); else out << '?';
            out << ',';
            if (t.elem) ty(*t.elem); else out << '?';
            out << '>';
            return;
        case TypeKind::Named:   out << "named:" << t.name; return;
        case TypeKind::Element: out << "element:" << t.name; return;
        case TypeKind::Enum:
            out << t.name << "{e" << (t.en ? index_in(fp->enums, t.en) : -1) << '}';
            return;
        case TypeKind::Struct:
        {
            out << t.name << '{';
            int i = t.st ? index_in(fp->structs, t.st) : -1;
            if (i >= 0) out << 's' << i;
            else if (t.st && (i = builtin_struct_index(t.st)) >= 0) out << 'b' << i;
            else if (t.st && (i = index_in(fp->regex_structs, t.st)) >= 0) out << 'r' << i;
            else out << '-';
            out << '}';
            return;
        }
        case TypeKind::Native:
            out << t.name << "{n" << (t.nt ? index_in(fp->native_types, t.nt) : -1) << '}';
            return;
        case TypeKind::Handle:
            out << t.name << '{';
            if (t.comp) out << 'c' << index_in(fp->components, t.comp);
            else if (t.tmpl) { out << 't'; loc(t.tmpl->loc); out << " o" << (t.owner ? index_in(fp->components, t.owner) : -1); }
            else out << "item";
            out << '}';
            return;
        default:
            out << type_name(t);
            return;
        }
    }

    void global_ref(const std::pair<const GlobalDecl*, int>& in)
    {
        out << 'g' << index_in(fp->globals, in.first) << '.' << in.second;
    }

    void sema_params(const std::vector<Param>& ps)
    {
        out << '(';
        for (size_t i = 0; i < ps.size(); ++i)
        {
            if (i) out << ',';
            out << ps[i].name << ':';
            ty(ps[i].type);
        }
        out << ')';
    }

    void sema(const File& f, const std::vector<Info>& infos)
    {
        fp = &f;
        out << "sema\n";
        for (size_t i = 0; i < f.enums.size(); ++i)
        {
            const EnumDecl& e = f.enums[i];
            out << "s-enum " << i << ' ' << e.name << (e.builtin ? " builtin" : "");
            for (const EnumItem& it : e.items)
                out << ' ' << it.name << '=' << it.value;
            out << '\n';
        }
        for (size_t i = 0; i < f.structs.size(); ++i)
        {
            const StructDecl& s = f.structs[i];
            out << "s-struct " << i << ' ' << s.name;
            for (const FieldDecl& x : s.fields)
            {
                out << ' ' << x.name << ':';
                ty(x.type);
            }
            out << '\n';
        }
        for (size_t i = 0; i < f.globals.size(); ++i)
        {
            const GlobalDecl& g = f.globals[i];
            out << "s-global " << i << ' ' << g.name << '\n';
            for (size_t k = 0; k < g.props.size(); ++k)
            {
                const PropDecl& p = g.props[k];
                out << "  prop " << p.name << ':';
                ty(p.type);
                if (kChecked && p.derived) out << " derived";
                if (kChecked && k < g.inputs.size() && !g.inputs[k].empty())
                {
                    out << " in=[";
                    for (size_t j = 0; j < g.inputs[k].size(); ++j)
                    {
                        if (j) out << ',';
                        global_ref(g.inputs[k][j]);
                    }
                    out << ']';
                }
                if (kChecked && k < g.platform_inputs.size() && !g.platform_inputs[k].empty())
                {
                    out << " plat=[";
                    for (size_t j = 0; j < g.platform_inputs[k].size(); ++j)
                        out << (j ? "," : "") << g.platform_inputs[k][j];
                    out << ']';
                }
                out << '\n';
            }
            for (const CallbackDecl& k : g.signals)
            {
                out << "  signal " << k.name;
                sema_params(k.params);
                out << '\n';
            }
            for (const FuncDecl& fn : g.funcs)
            {
                out << "  fn " << fn.name;
                sema_params(fn.params);
                out << " -> ";
                ty(fn.ret);
                if (!fn.param_used.empty())
                {
                    out << " used=";
                    for (char u : fn.param_used)
                        out << (u ? '1' : '0');
                }
                if (fn.key_reads)
                    out << " key=" << fn.key_param << " notify="
                        << (fn.notify_signal ? fn.notify_signal->name : std::string("-"));
                if (kChecked && !fn.global_inputs.empty())
                {
                    out << " gin=[";
                    for (size_t j = 0; j < fn.global_inputs.size(); ++j)
                    {
                        if (j) out << ',';
                        global_ref(fn.global_inputs[j]);
                    }
                    out << ']';
                }
                out << '\n';
            }
        }
        for (size_t i = 0; i < infos.size(); ++i)
            info(infos[i]);
    }

    //-------------------------------------------------------------------------
    // Each component's Info: what the checker decided for the emitter. A
    // pointer prints as: an element as x<i> (its place in Info::elements),
    // r<i> (a repeated block) or ?<kind>@line:col; a declaration by its name
    // and line:col; a global as g<i>, a component as c<i>.
    //-------------------------------------------------------------------------

    const Info* ip = nullptr;

    void at(const Loc& l) { out << '@' << l.line << ':' << l.col; }

    void eref(const Element* e)
    {
        if (!e) { out << '-'; return; }
        for (size_t i = 0; i < ip->elements.size(); ++i)
            if (ip->elements[i] == e) { out << 'x' << i; return; }
        for (size_t i = 0; i < ip->repeats.size(); ++i)
            if (ip->repeats[i] == e) { out << 'r' << i; return; }
        out << '?' << e->kind;
        at(e->loc);
    }
    void pref(const PropDecl* p)
    {
        if (!p) { out << '-'; return; }
        out << p->name;
        at(p->loc);
    }
    void sref(const PropSpec* s) { out << (s ? s->name : "-"); }
    void fref(const FuncDecl* f) { out << (f ? f->name : std::string("-")); }
    void gref(const GlobalDecl* g) { if (g) out << 'g' << index_in(fp->globals, g); else out << '-'; }
    void stref(const StateDecl* st)
    {
        if (!st) { out << '-'; return; }
        out << st->name;
        at(st->loc);
    }
    void ints(const std::vector<int>& v)
    {
        out << '[';
        for (size_t i = 0; i < v.size(); ++i)
            out << (i ? "," : "") << v[i];
        out << ']';
    }
    void words(const std::vector<uint64_t>& v)
    {
        out << '[';
        for (size_t i = 0; i < v.size(); ++i)
        {
            char b[24];
            snprintf(b, sizeof b, "%llx", (unsigned long long)v[i]);
            out << (i ? "," : "") << b;
        }
        out << ']';
    }
    void erefs(const std::vector<const Element*>& v)
    {
        out << '[';
        for (size_t i = 0; i < v.size(); ++i)
        {
            if (i) out << ',';
            eref(v[i]);
        }
        out << ']';
    }
    void flag(bool b, const char* w) { if (b) out << ' ' << w; }
    void num(int v, int dflt, const char* w) { if (v != dflt) out << ' ' << w << '=' << v; }
    void assign_ref(const Assignment* a)
    {
        if (!a) { out << '-'; return; }
        for (size_t i = 0; i < ip->elements.size(); ++i)
        {
            const Element* e = ip->elements[i];
            for (size_t k = 0; k < e->props.size(); ++k)
                if (&e->props[k] == a) { out << 'x' << i << ".p" << k; return; }
        }
        out << '?' << a->name;
    }

    void slot(size_t i, const Slot& s)
    {
        out << "  slot " << i << " index=" << s.index << " level=" << s.level;
        flag(s.is_scale, "scale");
        flag(s.is_bounds, "bounds");
        flag(s.is_scroll, "scroll");
        flag(s.is_enabled, "enabled");
        flag(s.is_shown, "shown");
        flag(s.is_poll, "poll");
        if (s.through_base) { out << " through_base="; expr(s.through_base); }
        num(s.through_what, 0, "through_what");
        flag(s.through_window, "through_window");
        if (!s.through_getter.empty()) { out << " through_getter="; str(s.through_getter); }
        if (s.through_base) { out << " through_type="; ty(s.through_type); }
        flag(s.is_prop, "prop");
        flag(s.self_read, "self_read");
        flag(s.derived, "derived");
        flag(s.geometry, "geometry");
        flag(s.source, "source");
        flag(s.breakable, "breakable");
        flag(s.is_global, "global");
        flag(s.is_keyed, "keyed");
        if (s.keyed_global) { out << " keyed_global="; gref(s.keyed_global); }
        if (s.keyed_func) { out << " keyed_func="; fref(s.keyed_func); }
        if (s.keyed_key_expr) { out << " keyed_key="; expr(s.keyed_key_expr); }
        flag(s.is_language, "language");
        flag(s.is_platform, "platform");
        num(s.platform_prop, -1, "platform_prop");
        flag(s.is_bind, "bind");
        flag(s.is_count, "count");
        flag(s.is_index, "index");
        flag(s.is_state_set, "state_set");
        flag(s.is_motion, "motion");
        flag(s.is_row, "row");
        num(s.row_field, -1, "row_field");
        flag(s.is_block_prop, "block_prop");
        flag(s.is_model_rev, "model_rev");
        flag(s.is_created, "created");
        num(s.sf_what, 0, "sf_what");
        num(s.state_ov, -1, "state_ov");
        num(s.machine, -1, "machine");
        if (!s.name.empty()) { out << " name="; str(s.name); }
        num(s.anchor_ov, -1, "anchor_ov");
        num(s.parent_ov, -1, "parent_ov");
        if (s.prop) { out << " p="; pref(s.prop); }
        if (s.elem) { out << " e="; eref(s.elem); }
        if (s.assign) { out << " a="; assign_ref(s.assign); }
        if (s.global) { out << " g="; gref(s.global); }
        if (s.poll_spec) { out << " poll_spec="; sref(s.poll_spec); }
        if (s.poll_prop) { out << " poll_prop="; pref(s.poll_prop); }
        if (!s.changed_handlers.empty()) { out << " changed="; ints(s.changed_handlers); }
        num(s.global_prop, -1, "global_prop");
        if (!s.deps.empty()) { out << " deps="; ints(s.deps); }
        if (!s.geo_reads.empty())
        {
            out << " geo=[";
            for (size_t k = 0; k < s.geo_reads.size(); ++k)
            {
                const GeoRead& g = s.geo_reads[k];
                if (k) out << ',';
                eref(g.elem);
                out << ':' << (int)g.what << (g.of_parent ? "P" : "") << (g.watch_only ? "W" : "");
            }
            out << ']';
        }
        if (!s.geo_deps.empty()) { out << " geo_deps="; ints(s.geo_deps); }
        if (!s.prop_reads.empty())
        {
            out << " prop_reads=[";
            for (size_t k = 0; k < s.prop_reads.size(); ++k)
            {
                if (k) out << ',';
                eref(s.prop_reads[k].first);
                out << '.' << s.prop_reads[k].second;
            }
            out << ']';
        }
        if (!s.implicit_reads.empty()) { out << " implicit="; erefs(s.implicit_reads); }
        if (!s.enabled_reads.empty()) { out << " enabled_reads="; erefs(s.enabled_reads); }
        if (!s.shown_reads.empty()) { out << " shown_reads="; erefs(s.shown_reads); }
        if (!s.poll_reads.empty())
        {
            out << " poll_reads=[";
            for (size_t k = 0; k < s.poll_reads.size(); ++k)
            {
                if (k) out << ',';
                eref(s.poll_reads[k].first);
                out << '.';
                sref(s.poll_reads[k].second);
            }
            out << ']';
        }
        if (!s.created_reads.empty()) { out << " created_reads="; erefs(s.created_reads); }
        for (const Slot::ThroughRead& t : s.through_reads)
        {
            out << " through{";
            str(t.key);
            out << ' ';
            if (t.base) expr(t.base); else out << '-';
            out << ' ' << (int)t.what << (t.window ? " window" : "") << ' ';
            str(t.getter);
            out << ' ';
            ty(t.type);
            out << '}';
        }
        out << '\n';
    }

    void info(const Info& in)
    {
        ip = &in;
        out << "info c" << (in.comp ? index_in(fp->components, in.comp) : -1) << ' '
            << (in.comp ? in.comp->name : std::string("-")) << " words=" << in.words
            << " passes=" << in.passes << " bounds=" << in.bounds_slot
            << " a11y=" << (in.any_a11y_name ? 1 : 0) << " state_set=" << in.state_set_slot
            << " transitions=" << (in.transitions ? 1 : 0) << " language=" << in.language_slot;
        if (in.state_prop) { out << " state_prop="; pref(in.state_prop); }
        out << '\n';
        for (size_t i = 0; i < in.elements.size(); ++i)
        {
            const Element* e = in.elements[i];
            out << "  x" << i << ' ' << e->kind << (e->id.empty() ? "" : " #" + e->id) << " var=" << e->var
                << " index=" << e->index;
            loc(e->loc);
            out << '\n';
        }
        for (size_t i = 0; i < in.repeats.size(); ++i)
        {
            out << "  r" << i << ' ' << in.repeats[i]->kind;
            loc(in.repeats[i]->loc);
            out << '\n';
        }
        for (size_t i = 0; i < in.slots.size(); ++i)
            slot(i, in.slots[i]);
        out << "  order=";
        ints(in.order);
        out << '\n';
        for (size_t i = 0; i < in.masks.size(); ++i)
        {
            out << "  mask " << i << '=';
            words(in.masks[i]);
            out << '\n';
        }
        out << "  layout_mask=";
        words(in.layout_mask);
        out << " geom_read_mask=";
        words(in.geom_read_mask);
        out << " a11y_name_mask=";
        words(in.a11y_name_mask);
        out << '\n';
        for (size_t i = 0; i < in.level_masks.size(); ++i)
        {
            out << "  level_mask " << i << '=';
            words(in.level_masks[i]);
            out << '\n';
        }
        for (const Info::MeasureWatch& m : in.measure_watch)
        {
            out << "  measure ";
            eref(m.elem);
            out << " readers=";
            ints(m.readers);
            out << '\n';
        }
        for (const FuncDecl* fn : in.later)
        {
            out << "  later ";
            fref(fn);
            out << '\n';
        }
        for (size_t i = 0; i < in.anims.size(); ++i)
        {
            const AnimInfo& a = in.anims[i];
            out << "  anim " << i << " e=";
            eref(a.elem);
            out << " spec=";
            sref(a.spec);
            out << " p=";
            pref(a.prop);
            out << " own=";
            if (a.own) at(a.own->loc); else out << '-';
            for (const auto& x : a.ins) { out << " in="; stref(x.first); out << '/'; at(x.second->loc); }
            for (const auto& x : a.outs) { out << " out="; stref(x.first); out << '/'; at(x.second->loc); }
            out << " ov=" << a.ov << " var=" << a.var << " behavior=";
            eref(a.behavior);
            out << " inst=";
            pref(a.inst);
            out << " held_by=";
            ints(a.held_by);
            out << '\n';
        }
        for (size_t i = 0; i < in.overrides.size(); ++i)
        {
            const StateOverride& o = in.overrides[i];
            out << "  ov " << i << " e=";
            eref(o.elem);
            out << " spec=";
            sref(o.spec);
            out << " p=";
            pref(o.prop);
            out << " inst=";
            pref(o.inst);
            out << " machine=" << o.machine;
            for (const auto& v : o.values) { out << " v="; stref(v.first); out << '/'; at(v.second->loc); }
            out << " slot=" << o.slot << " anim=" << o.anim << " own_slot=" << o.own_slot;
            flag(o.rest_bound, "rest_bound");
            if (!o.rest_var.empty()) out << " rest_var=" << o.rest_var;
            flag(o.snapshot, "snapshot");
            flag(o.leave_keep, "leave_keep");
            flag(o.deferred, "deferred");
            out << '\n';
        }
        for (size_t i = 0; i < in.anchor_ovs.size(); ++i)
        {
            const AnchorOverride& o = in.anchor_ovs[i];
            out << "  aov " << i << " e=";
            eref(o.elem);
            out << " machine=" << o.machine << " slot=" << o.slot;
            for (const auto& st : o.sets)
            {
                out << " set=";
                stref(st.first);
                out << '[';
                for (size_t k = 0; k < st.second.size(); ++k)
                {
                    if (k) out << ',';
                    eref(st.second[k].target);
                    out << ':' << (int)st.second[k].line;
                }
                out << ']';
            }
            out << '\n';
        }
        for (size_t i = 0; i < in.parent_ovs.size(); ++i)
        {
            const ParentOverride& o = in.parent_ovs[i];
            out << "  pov " << i << " e=";
            eref(o.elem);
            out << " machine=" << o.machine << " slot=" << o.slot;
            for (const auto& x : o.parents) { out << " parent="; stref(x.first); out << '/'; eref(x.second); }
            for (const auto& x : o.routes) { out << " route=" << x.first << '/'; eref(x.second); }
            out << '\n';
        }
        for (size_t i = 0; i < in.machines.size(); ++i)
        {
            const StateMachine& m = in.machines[i];
            out << "  machine " << i << " owner=";
            eref(m.owner);
            out << " enum=" << m.enum_name << " prefix=" << m.prefix << " prop_index=" << m.prop_index << " p=";
            pref(m.prop);
            out << " set_slot=" << m.set_slot;
            flag(m.track, "track");
            flag(m.scripts, "scripts");
            out << " transitions=[";
            for (size_t k = 0; k < m.transitions.size(); ++k)
            {
                if (k) out << ',';
                eref(m.transitions[k]);
            }
            out << "] trans=";
            ints(m.trans);
            out << " initial=[";
            for (size_t k = 0; k < m.initial.size(); ++k)
            {
                if (k) out << ',';
                str(m.initial[k]);
            }
            out << "]\n";
        }
        for (size_t i = 0; i < in.trans.size(); ++i)
        {
            const TransInfo& t = in.trans[i];
            out << "  trans " << i << " e=";
            eref(t.elem);
            out << " machine=" << t.machine << " from=";
            ints(t.from);
            out << " to=";
            ints(t.to);
            flag(t.from_any, "from_any");
            flag(t.to_any, "to_any");
            out << " held=";
            ints(t.held);
            out << " deferred=";
            ints(t.deferred);
            for (const std::string& sc : t.scripts)
                out << " script=" << sc;
            out << '\n';
        }
        for (size_t i = 0; i < in.connections.size(); ++i)
        {
            const Connection& c = in.connections[i];
            out << "  conn " << i << " sender=" << (int)c.sender << " from=";
            if (c.from) out << 'c' << index_in(fp->components, c.from); else out << '-';
            out << " e=";
            eref(c.elem);
            out << " g=";
            gref(c.global);
            out << " signal=" << c.signal << " fn=";
            fref(c.fn);
            flag(c.with_sender, "with_sender");
            out << " fwd_own=" << c.fwd_own << " fwd_global=";
            gref(c.fwd_global);
            out << " fwd_global_sig=" << c.fwd_global_sig << '\n';
        }
        std::vector<int> gs, ks;
        for (const auto& kv : in.global_slots) gs.push_back(kv.second);
        for (const auto& kv : in.keyed_slots) ks.push_back(kv.second);
        std::sort(gs.begin(), gs.end());
        std::sort(ks.begin(), ks.end());
        out << "  global_slots=";
        ints(gs);
        out << " keyed_slots=";
        ints(ks);
        out << " platform_slots=[";
        bool first = true;
        for (const auto& kv : in.platform_slots)
        {
            out << (first ? "" : ",") << kv.first << ':' << kv.second;
            first = false;
        }
        out << "]\n";
    }
};

} // namespace

void dump_load(const File& file, std::ostream& out)
{
    Dump{ out }.file(file);
}

void dump_sema(const File& file, const std::vector<Info>& infos, std::ostream& out)
{
    Dump{ out }.sema(file, infos);
}

} // namespace dilc
