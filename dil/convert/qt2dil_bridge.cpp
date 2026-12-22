// qt2dil - the C++ bridge generator; see qt2dil_bridge.h.
#include "qt2dil_bridge.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <functional>
#include <iostream>
#include <regex>
#include <set>
#include <sstream>

#include "dil_loader.h"
#include "qt2dil_audit.h"
#include "qt2dil_qml.h"

namespace qt2dil {

//-----------------------------------------------------------------------------
// Surfaces
//-----------------------------------------------------------------------------

void load_surfaces(Project& p, Report& rep)
{
    p.surfaces.clear();
    for (const std::string& f : p.cpp_files)
    {
        std::string text;
        if (!read_text(p.in_dir / f, text))
            continue;
        CFileSurface s = parse_surface(text, f);
        if (!s.ok)
            rep.note("cxx-surface", f, 0, "the C++ surface parser lost its place: " + s.error);
        p.surfaces.push_back(std::move(s));
    }
}

void dump_surfaces(const Project& p, std::ostream& out)
{
    for (const CFileSurface& s : p.surfaces)
    {
        out << "== " << s.file << (s.ok ? "" : "   !! " + s.error) << "\n";
        for (const CRegistration& r : s.registrations)
            out << "   reg " << r.kind << " cls=" << r.cls << " name=" << r.qml_name << " uri=" << r.uri
                << " expr=" << r.expr << "  (line " << r.line << ")\n";
        for (const CClass& c : s.classes)
        {
            out << "   " << (c.is_struct ? "struct " : "class ") << c.qualified << " :";
            for (const std::string& b : c.bases)
                out << " " << b;
            out << (c.q_object ? "  [Q_OBJECT]" : "") << (c.q_gadget ? "  [Q_GADGET]" : "")
                << (c.qml_element ? "  [QML_ELEMENT " + c.qml_name + "]" : "") << (c.qml_singleton ? " [singleton]" : "")
                << "\n";
            for (const CProperty& pr : c.props)
                out << "      prop " << pr.type << " " << pr.name << " read=" << pr.read << " write=" << pr.write
                    << " notify=" << pr.notify << (pr.constant ? " CONSTANT" : "") << "\n";
            for (const CMethod& m : c.methods)
            {
                out << "      " << (m.is_signal ? "signal " : m.is_slot ? "slot " : m.invokable ? "invokable " : "method ")
                    << m.ret << " " << m.name << "(";
                for (size_t i = 0; i < m.params.size(); ++i)
                    out << (i ? ", " : "") << m.params[i].type << " " << m.params[i].name;
                out << ")" << (m.is_const ? " const" : "") << (m.is_static ? " static" : "") << "\n";
            }
            for (const CEnum& e : c.enums)
            {
                out << "      enum " << e.name << (e.exported ? " [exported]" : "") << " {";
                for (const auto& v : e.values)
                    out << " " << v.first << (v.second.empty() ? "" : "=" + v.second);
                out << " }\n";
            }
        }
    }
}

//-----------------------------------------------------------------------------
// Types
//-----------------------------------------------------------------------------

namespace {

std::string collapse(const std::string& s)
{
    std::string o;
    bool        sp = false;
    for (const char c : s)
    {
        if (std::isspace((unsigned char)c))
        {
            sp = true;
            continue;
        }
        if (sp && !o.empty() && (std::isalnum((unsigned char)o.back()) || o.back() == '_') &&
            (std::isalnum((unsigned char)c) || c == '_'))
            o += ' ';
        sp = false;
        o += c;
    }
    return o;
}

// `const QString &` -> "QString"; `QList<int>` stays; pointers keep a trailing '*'.
std::string bare_type(std::string t)
{
    t = collapse(t);
    for (const char* q : { "const ", "volatile ", "static ", "constexpr ", "mutable " })
    {
        size_t at;
        while ((at = t.find(q)) != std::string::npos && (at == 0 || !std::isalnum((unsigned char)t[at - 1])))
            t.erase(at, std::strlen(q));
    }
    while (!t.empty() && (t.back() == '&'))
        t.pop_back();
    t = trim(t);
    if (ends_with(t, " const"))
        t = trim(t.substr(0, t.size() - 6));
    if (ends_with(t, "const") && t.size() > 5 && !std::isalnum((unsigned char)t[t.size() - 6]))
        t = trim(t.substr(0, t.size() - 5));
    t = replace_all(t, "std::", "");
    t = replace_all(t, "dil_compat::", "");
    return trim(t);
}

struct Mapped
{
    bool        ok = false;
    std::string dil;            // the DIL type
    std::string cpp;            // the C++ type the DIL one is in generated code (for casts)
    std::string why;            // when !ok
    bool        is_enum = false;
    std::string enum_cpp;       // the enum's C++ name, qualified as the class's scope needs
    bool        is_struct = false;
    std::string struct_name;
    const CClass* struct_cls = nullptr;
    bool        is_color = false;
    bool        is_native = false;      // a pointer to a QObject class: a `native type`
    bool        is_real = false;
    bool        is_int = false;
    bool        is_bool = false;
    bool        is_string = false;
    bool        is_list = false;
};

// The native types the bridge used, by DIL name: declared once in ui/globals.dil.
std::map<std::string, const CClass*>& native_type_sink()
{
    static std::map<std::string, const CClass*> m;
    return m;
}

struct Index
{
    std::map<std::string, const CClass*> classes;   // by short and qualified name
    std::map<std::string, std::string>   enums;     // short or Class::Enum -> qualified C++ name
    std::set<std::string>                enum_class_names;

    void add(const CFileSurface& s)
    {
        for (const CClass& c : s.classes)
        {
            if (c.name.empty())
                continue;
            if (!classes.count(c.name) || classes[c.name]->props.size() + classes[c.name]->methods.size() <
                                              c.props.size() + c.methods.size())
                classes[c.name] = &c;
            classes[c.qualified] = &c;
            for (const CEnum& e : c.enums)
            {
                if (e.name.empty())
                    continue;
                enums[e.name]                = c.qualified + "::" + e.name;
                enums[c.name + "::" + e.name] = c.qualified + "::" + e.name;
                enums[c.qualified + "::" + e.name] = c.qualified + "::" + e.name;
            }
        }
        for (const CEnum& e : s.enums)
            if (!e.name.empty())
                enums[e.name] = e.name;
    }
    const CClass* find(const std::string& n) const
    {
        const auto it = classes.find(n);
        if (it != classes.end())
            return it->second;
        // unqualified lookup of ns::Name
        const size_t at = n.rfind("::");
        if (at != std::string::npos)
        {
            const auto j = classes.find(n.substr(at + 2));
            if (j != classes.end())
                return j->second;
        }
        return nullptr;
    }
};

Mapped map_type(const Index& ix, const std::string& raw, bool allow_struct)
{
    Mapped m;
    std::string t = bare_type(raw);
    const bool  ptr = !t.empty() && t.back() == '*';
    if (ptr)
        t = trim(t.substr(0, t.size() - 1));
    const auto done = [&](const char* dil, const char* cpp) {
        m.ok  = true;
        m.dil = dil;
        m.cpp = cpp;
        return m;
    };
    if (!ptr)
    {
        if (t == "bool") { m.is_bool = true; return done("bool", "bool"); }
        static const std::set<std::string> ints = { "int", "short", "long", "unsigned", "unsigned int", "uint", "qint8", "quint8",
                                                    "qint16", "quint16", "qint32", "quint32", "qint64", "quint64", "long long",
                                                    "unsigned long", "unsigned long long", "size_t", "int8_t", "int16_t", "int32_t",
                                                    "int64_t", "uint8_t", "uint16_t", "uint32_t", "uint64_t", "qsizetype", "ulong",
                                                    "ushort", "char" };
        if (ints.count(t)) { m.is_int = true; return done("int", "int"); }
        if (t == "double" || t == "float" || t == "qreal") { m.is_real = true; return done("real", "double"); }   // a .dil real is a double
        if (t == "QString" || t == "QByteArray" || t == "QUrl" || t == "string" || t == "QLatin1String" || t == "QStringView")
        {
            m.is_string = true;
            return done("string", "std::string");
        }
        if (t == "QColor" || t == "Color") { m.is_color = true; return done("color", "dil::Color"); }
        if (t == "QStringList" || t == "vector<string>" || t == "vector<QString>")
        {
            m.is_list = true;
            return done("list<string>", "std::vector<std::string>");
        }
        const std::regex lst("^(?:QList|QVector|vector)<\\s*([^<>]+)\\s*>$");
        std::smatch      mm;
        if (std::regex_match(t, mm, lst))
        {
            const Mapped inner = map_type(ix, mm[1], false);
            if (inner.ok && (inner.is_int || inner.is_real || inner.is_bool || inner.is_string))
            {
                m.is_list = true;
                return done(("list<" + inner.dil + ">").c_str(), ("std::vector<" + inner.cpp + ">").c_str());
            }
            m.why = "a list of '" + std::string(mm[1]) + "': DIL native functions take lists of int, real, bool, string or color";
            return m;
        }
        const auto en = ix.enums.find(t);
        if (en != ix.enums.end())
        {
            m.is_enum  = true;
            m.enum_cpp = en->second;
            m.is_int   = true;
            return done("int", "int");
        }
        if (allow_struct)
        {
            if (const CClass* c = ix.find(t))
                if (c->q_gadget || (c->q_object == false && !c->props.empty()))
                {
                    m.is_struct   = true;
                    m.struct_cls  = c;
                    m.struct_name = c->name + "Value";
                    m.ok          = true;
                    m.dil         = m.struct_name;
                    m.cpp         = c->qualified;
                    return m;
                }
        }
        if (t == "void")
        {
            m.ok = true;
            return m;
        }
        m.why = "'" + raw + "' has no DIL type" +
                ((t == "QVariant" || t == "QVariantMap" || t == "QVariantList" || t == "QJsonObject" || t == "QJsonArray" ||
                  t == "QJsonDocument" || t == "QJsonValue")
                     ? " (open data: a typed struct, list<T> or dil::json::Value)"
                     : "");
        return m;
    }
    // a pointer to a QObject class: a native type, a pointer DIL carries and never reads into
    if (const CClass* c = ix.find(t))
        if (c->q_object || c->derives_from("QObject"))
        {
            m.ok        = true;
            m.is_native = true;
            m.dil       = c->name;
            m.cpp       = c->qualified + "*";
            native_type_sink()[c->name] = c;
            return m;
        }
    // a pointer: a nested object published as a value
    if (allow_struct)
        if (const CClass* c = ix.find(t))
        {
            bool simple = !c->props.empty();
            if (simple)
            {
                m.is_struct   = true;
                m.struct_cls  = c;
                m.struct_name = c->name + "Value";
                m.ok          = true;
                m.dil         = m.struct_name;
                m.cpp         = c->qualified;
                return m;
            }
        }
    m.why = "'" + raw + "': a pointer to an object DIL cannot publish as a value";
    return m;
}

std::string default_value(const Mapped& m)
{
    if (m.is_string)
        return "\"\"";
    if (m.is_bool)
        return "false";
    if (m.is_real || m.is_int)
        return "0";
    if (m.is_color)
        return "\"transparent\"";
    if (m.is_list)
        return "[]";
    return "";   // a struct is written by the caller; a native type is null until given
}

bool reserved_name(const std::string& n)
{
    static const std::set<std::string> r = {
        "root", "build", "create", "destroy", "type_name", "type_info", "resolve", "dirty", "up", "self", "class",
        "new", "delete", "default", "operator", "template", "typename", "namespace", "this", "int", "float", "double",
        "bool", "char", "void", "long", "short", "signed", "unsigned", "register", "volatile", "union", "enum", "struct",
        "switch", "case", "private", "public", "protected", "friend", "virtual", "static", "extern", "inline", "export",
        "auto", "goto", "typedef", "sizeof", "const", "explicit", "mutable", "asm", "and", "or", "not", "xor" };
    return r.count(n) != 0;
}

} // namespace

//-----------------------------------------------------------------------------
// What the QML reaches
//-----------------------------------------------------------------------------

namespace {

struct Exposure
{
    std::string   qml_name;
    std::string   kind;       // "global" | "object" | "element" | "model"
    const CClass* cls = nullptr;
    std::string   inst;       // the instance expression, "" when the glue must make one
    std::string   file;       // where it was registered
    int           line = 0;
    std::string   how;
};

std::string strip_amp(std::string e)
{
    e = trim(e);
    while (!e.empty() && (e[0] == '&' || e[0] == '*' || std::isspace((unsigned char)e[0])))
        e.erase(0, 1);
    return trim(e);
}

bool derives_from_deep(const Index& ix, const CClass& c, const std::string& base, int depth = 0)
{
    if (depth > 12)
        return false;
    for (const std::string& b : c.bases)
    {
        const std::string bn = b.substr(b.rfind(':') == std::string::npos ? 0 : b.rfind(':') + 1);
        if (bn == base || b == base)
            return true;
        if (const CClass* bc = ix.find(b))
            if (bc != &c && derives_from_deep(ix, *bc, base, depth + 1))
                return true;
    }
    return false;
}

// Every property, method and enum a class offers QML, its bases' too.
struct Offer
{
    std::vector<const CProperty*> props;
    std::vector<const CMethod*>   methods;     // invokables and slots
    std::vector<const CMethod*>   signals;
    std::vector<const CEnum*>     enums;
};

void collect_offer(const Index& ix, const CClass& c, Offer& o, std::set<const CClass*>& seen)
{
    if (!seen.insert(&c).second)
        return;
    for (const std::string& b : c.bases)
        if (const CClass* bc = ix.find(b))
            collect_offer(ix, *bc, o, seen);
    for (const CProperty& p : c.props)
        o.props.push_back(&p);
    for (const CMethod& m : c.methods)
    {
        if (m.is_ctor || m.is_dtor || starts_with(m.name, "operator"))
            continue;
        if (m.is_signal)
            o.signals.push_back(&m);
        else if ((m.invokable || m.is_slot) && m.access != Access::Private)
            o.methods.push_back(&m);
    }
    for (const CEnum& e : c.enums)
        if (e.exported)
            o.enums.push_back(&e);
}

// A literal enum value: an integer or hex literal.
bool literal_int(const std::string& s, long long& out)
{
    const std::string t = trim(s);
    if (t.empty())
        return false;
    char* end = nullptr;
    const long long v = std::strtoll(t.c_str(), &end, 0);
    if (end && *end == '\0')
    {
        out = v;
        return true;
    }
    return false;
}

} // namespace

//-----------------------------------------------------------------------------
// Generation
//-----------------------------------------------------------------------------

namespace {

struct Chunk
{
    std::string text;        // what is written
    std::string tag;         // for the report ("App.theme")
    int         group = 0;   // a head/tail error stubs the whole group
    bool        stubbed = false;
    int         id      = 0;
    std::string reason;
    bool        is_head = false, is_tail = false;
};

std::string commented(const std::string& text, int id, const std::string& reason)
{
    std::string o = "// TODO(convert:" + std::to_string(id) + "): " + reason;
    for (const std::string& l : split_lines(text))
        o += "\n// | " + l;
    return o;
}

// The gate for a file written as chunks: a chunk dilc refuses is commented out with a TODO; an error in a head or a
// tail takes its whole group.
void gate_chunks(const fs::path& out_dil, std::vector<Chunk>& chunks, Report& rep, const Options& opt)
{
    const auto assemble = [&]() {
        std::string s;
        for (const Chunk& c : chunks)
            s += c.text + "\n";
        return s;
    };
    write_text(out_dil, dil_names(assemble()));
    if (opt.verbose)
        std::cerr << "qt2dil: gate " << gen(out_dil) << "\n";
    if (opt.no_gate)
        return;
    for (int round = 0; round < 200; ++round)
    {
        std::vector<GateDiag> diags;
        if (gate_check(out_dil, diags))
            return;
        const std::string text = assemble();
        bool              progressed = false;
        for (const GateDiag& d : diags)
        {
            const size_t off = offset_of(text, d.line, d.col);
            size_t       pos = 0;
            for (size_t i = 0; i < chunks.size(); ++i)
            {
                Chunk&       c   = chunks[i];
                const size_t end = pos + c.text.size() + 1;
                if (off >= pos && off < end)
                {
                    if (c.stubbed)
                        break;
                    std::vector<size_t> victims;
                    if (c.is_head || c.is_tail || c.tag == "native")
                    {
                        for (size_t j = 0; j < chunks.size(); ++j)
                            if (chunks[j].group == c.group && !chunks[j].stubbed)
                                victims.push_back(j);
                    }
                    else
                        victims.push_back(i);
                    for (const size_t v : victims)
                    {
                        Chunk& x  = chunks[v];
                        x.stubbed = true;
                        x.reason  = d.msg;
                        x.id      = rep.todo("B", "bridge", "", 0, x.tag + ": dilc refused it: " + d.msg, x.text);
                        x.text    = commented(x.text, x.id, d.msg);
                    }
                    progressed = true;
                    break;
                }
                pos = end;
            }
        }
        if (!progressed)
        {
            rep.note("bridge", gen(out_dil), 0, "the generated DIL does not compile and could not be narrowed: " + (diags.empty() ? std::string() : diags[0].msg));
            return;
        }
        write_text(out_dil, dil_names(assemble()));
    }
}

struct Bridge
{
    const Project&  p;
    const Options&  opt;
    Report&         rep;
    Index           ix;
    std::vector<Exposure> exposures;

    std::vector<Chunk>      chunks;
    std::vector<std::string> glue_decl;       // for qt2dil_bridge.h
    std::vector<std::string> glue_body;       // for qt2dil_bridge.cpp
    std::set<std::string>    headers;         // the C++ headers the glue and the native blocks include
    std::set<std::string>    structs_done;
    int                      group = 0;
    BridgeResult             res;

    Bridge(const Project& pp, const Options& oo, Report& rr) : p(pp), opt(oo), rep(rr) {}

    void add(const std::string& text, const std::string& tag, bool head = false, bool tail = false)
    {
        Chunk c;
        c.text    = text;
        c.tag     = tag;
        c.group   = group;
        c.is_head = head;
        c.is_tail = tail;
        chunks.push_back(c);
    }

    // A chunk that could not be written at all: a TODO at once.
    void add_stub(const std::string& original, const std::string& tag, const std::string& reason, const std::string& src_file,
                  int line)
    {
        Chunk c;
        c.tag     = tag;
        c.group   = group;
        c.stubbed = true;
        c.reason  = reason;
        c.id      = rep.todo("B", "bridge", src_file, line, tag + ": " + reason, original);
        c.text    = commented(original, c.id, reason);
        chunks.push_back(c);
    }

    //--- discovery ----------------------------------------------------------------

    std::string header_of(const CClass& c) const
    {
        // the header that declares it: its own file when that is a header, else the file's header
        std::string f = c.file;
        if (ends_with(f, ".cpp") || ends_with(f, ".cc"))
        {
            const std::string h = f.substr(0, f.rfind('.')) + ".h";
            for (const std::string& x : p.cpp_files)
                if (x == h)
                    return h;
        }
        return f;
    }

    const CClass* class_from_instance_expr(const std::string& e, std::string& inst, std::string& note)
    {
        const std::string x = strip_amp(e);
        static const std::regex inst_re("^((?:\\w+::)*\\w+)::(instance|getInstance|sharedInstance|self|get)\\s*\\(\\s*\\)$");
        std::smatch             m;
        if (std::regex_match(x, m, inst_re))
        {
            inst = x;
            return ix.find(m[1]);
        }
        // `A::instance().getB()` / `a.getB()->getC()`: the class each call returns
        {
            static const std::regex chain("^((?:\\w+::)*\\w+)::(?:instance|getInstance|sharedInstance|self|get)\\s*\\(\\s*\\)((?:\\s*(?:\\.|->)\\s*\\w+\\s*\\(\\s*\\))+)$");
            std::smatch             cm;
            if (std::regex_match(x, cm, chain))
            {
                const CClass* cur = ix.find(cm[1]);
                const std::string calls = cm[2];
                static const std::regex one("(?:\\.|->)\\s*(\\w+)\\s*\\(\\s*\\)");
                for (std::sregex_iterator it(calls.begin(), calls.end(), one), end; cur && it != end; ++it)
                {
                    const CClass* next = nullptr;
                    for (const CMethod& m : cur->methods)
                        if (m.name == (*it)[1] && m.params.empty())
                        {
                            std::string rt = bare_type(m.ret);
                            while (!rt.empty() && (rt.back() == '*' || rt.back() == '&'))
                                rt.pop_back();
                            next = ix.find(trim(rt));
                            break;
                        }
                    cur = next;
                }
                if (cur)
                {
                    inst = x;
                    return cur;
                }
            }
        }
        // `new Foo(...)`
        static const std::regex new_re("^new\\s+((?:\\w+::)*\\w+)\\s*(?:\\(.*\\))?$");
        if (std::regex_match(x, m, new_re))
        {
            note = "created with new in the original; the bridge makes one";
            return ix.find(m[1]);
        }
        // a variable declared in main()
        static const std::regex id_re("^\\w+$");
        if (std::regex_match(x, id_re) && p.main.found)
        {
            std::string text;
            read_text(p.in_dir / p.main.path, text);
            const std::regex decl("\\b((?:\\w+::)*[A-Z]\\w*)\\s*[*&]?\\s*" + x + "\\s*(?:[;({=])");
            std::smatch      dm;
            if (std::regex_search(text, dm, decl))
            {
                note = "a local of main() in the original; the bridge makes one";
                return ix.find(dm[1]);
            }
        }
        return nullptr;
    }

    // Every `id:` a shipped control declares: a global of that name would win over the control's own element.
    static std::set<std::string> control_ids()
    {
        std::set<std::string> ids;
        std::error_code       ec;
        const fs::path        root = dilc::ld::g_controls;
        if (root.empty() || !fs::is_directory(root, ec))
            return ids;
        const std::regex idre("\\bid\\s*:\\s*([A-Za-z_][A-Za-z0-9_]*)");
        for (fs::recursive_directory_iterator it(root, ec), end; it != end && !ec; it.increment(ec))
        {
            if (!it->is_regular_file(ec) || it->path().extension() != ".dil")
                continue;
            std::string text;
            if (!read_text(it->path(), text))
                continue;
            for (std::sregex_iterator m(text.begin(), text.end(), idre), e; m != e; ++m)
                ids.insert((*m)[1]);
        }
        return ids;
    }

    void discover()
    {
        const std::set<std::string> ctl_ids = control_ids();
        std::set<std::string> names;
        const auto add_exposure = [&](Exposure e) {
            if (e.qml_name.empty() || !e.cls || names.count(e.qml_name))
                return;
            names.insert(e.qml_name);
            // an id of the same name in the QML would win over the global: spell the global another way
            if (e.kind == "global" && (p.qml_ids.count(e.qml_name) || ctl_ids.count(e.qml_name)))
            {
                std::string alt = e.qml_name;
                alt[0]          = (char)std::toupper((unsigned char)alt[0]);
                if (alt == e.qml_name || p.qml_ids.count(alt) || ctl_ids.count(alt) || names.count(alt))
                    alt = e.qml_name + "Global";
                rep.note("bridge", e.file, e.line,
                         "'" + e.qml_name + "' is also an `id:` in " + (p.qml_ids.count(e.qml_name) ? "the QML" : "a shipped control") +
                             "; the global is called '" + alt + "' and the QML files that use the context property are respelled");
                res.renames[e.qml_name] = alt;
                e.qml_name              = alt;
                names.insert(alt);
            }
            exposures.push_back(e);
        };
        for (const CFileSurface& s : p.surfaces)
            for (const CRegistration& r : s.registrations)
            {
                Exposure e;
                e.file = r.file;
                e.line = r.line;
                if (r.kind == "context")
                {
                    std::string inst, note;
                    const CClass* c = class_from_instance_expr(r.expr, inst, note);
                    if (!c)
                    {
                        rep.todo("B", "bridge", r.file, r.line,
                                 "context property '" + r.qml_name + "': could not tell which class '" + r.expr + "' is", r.expr);
                        continue;
                    }
                    e.qml_name = r.qml_name;
                    e.kind     = "global";
                    e.cls      = c;
                    e.inst     = inst;
                    e.how      = "setContextProperty";
                    if (!note.empty())
                        rep.note("bridge", r.file, r.line, "'" + r.qml_name + "': " + note);
                    add_exposure(e);
                }
                else if (r.kind == "singleton")
                {
                    const CClass* c = ix.find(r.cls);
                    if (!c)
                        continue;
                    std::string inst, note;
                    if (!r.expr.empty())
                        class_from_instance_expr(r.expr, inst, note);
                    e.qml_name = r.qml_name.empty() ? c->name : r.qml_name;
                    e.kind     = "global";
                    e.cls      = c;
                    e.inst     = inst;
                    e.how      = "qmlRegisterSingleton";
                    add_exposure(e);
                }
                else if (r.kind == "type" || r.kind == "uncreatable")
                {
                    const CClass* c = ix.find(r.cls);
                    if (!c)
                        continue;
                    e.qml_name = r.qml_name.empty() ? c->name : r.qml_name;
                    e.cls      = c;
                    e.how      = "qmlRegisterType";
                    if (r.kind == "uncreatable")
                        e.kind = "global";   // an enum holder: its constants
                    else if (derives_from_deep(ix, *c, "QQuickPaintedItem") || derives_from_deep(ix, *c, "QQuickItem"))
                        e.kind = "element";
                    else if (derives_from_deep(ix, *c, "QAbstractListModel") || derives_from_deep(ix, *c, "QAbstractItemModel"))
                        e.kind = "model";
                    else
                        e.kind = "object";
                    add_exposure(e);
                }
            }
        // QML_ELEMENT / QML_SINGLETON in the headers
        for (const CFileSurface& s : p.surfaces)
            for (const CClass& c : s.classes)
            {
                if (!c.qml_element && !c.qml_singleton)
                    continue;
                Exposure e;
                e.cls      = &c;
                e.qml_name = c.qml_name.empty() ? c.name : c.qml_name;
                e.file     = c.file;
                e.line     = c.line;
                e.how      = c.qml_singleton ? "QML_SINGLETON" : "QML_ELEMENT";
                if (c.qml_singleton)
                    e.kind = "global";
                else if (derives_from_deep(ix, c, "QQuickPaintedItem") || derives_from_deep(ix, c, "QQuickItem"))
                    e.kind = "element";
                else if (derives_from_deep(ix, c, "QAbstractListModel") || derives_from_deep(ix, c, "QAbstractItemModel"))
                    e.kind = "model";
                else
                    e.kind = "object";
                add_exposure(e);
            }
    }

    //--- emission -----------------------------------------------------------------

    static std::string dil_ident(const std::string& n) { return reserved_name(n) ? n + "_" : n; }

    std::string param_list(const CMethod& m, std::vector<Mapped>& types, std::string& why)
    {
        std::string out;
        for (size_t i = 0; i < m.params.size(); ++i)
        {
            const Mapped t = map_type(ix, m.params[i].type, false);
            if (!t.ok || t.dil.empty())
            {
                why = "parameter '" + m.params[i].type + " " + m.params[i].name + "': " + (t.why.empty() ? "no DIL type" : t.why);
                return "";
            }
            types.push_back(t);
            const std::string name = m.params[i].name.empty() ? "arg" + std::to_string(i) : dil_ident(m.params[i].name);
            out += (i ? ", " : "") + name + ": " + t.dil;
        }
        return out;
    }

    // The C++ expression for a DIL parameter, as the original's parameter wants it.
    std::string arg_expr(const CMethod& m, size_t i, const Mapped& t) const
    {
        const std::string name = m.params[i].name.empty() ? "arg" + std::to_string(i) : dil_ident(m.params[i].name);
        if (t.is_enum)
            return "static_cast<" + t.enum_cpp + ">(" + name + ")";
        return name;
    }

    // A C++ value of the original's type as DIL's `from`.
    std::string value_expr(const Mapped& t, const std::string& expr) const
    {
        if (t.is_enum || t.is_int)
            return "static_cast<int>(" + expr + ")";
        if (t.is_real)
            return "static_cast<double>(" + expr + ")";
        if (t.is_bool)
            return "static_cast<bool>(" + expr + ")";
        return expr;
    }

    void emit_struct(const Mapped& t)
    {
        if (!t.is_struct || !t.struct_cls || !structs_done.insert(t.struct_name).second)
            return;
        const CClass& c = *t.struct_cls;
        std::string   s = "// " + c.name + " (" + c.file + "): the value type QML reads as <name>." + "<prop>.\nstruct " + t.struct_name + "\n{\n";
        std::vector<std::pair<std::string, Mapped>> fields;
        for (const CProperty& pr : c.props)
        {
            const Mapped m = map_type(ix, pr.type, false);
            if (!m.ok || m.dil.empty())
                continue;
            s += "    " + dil_ident(pr.name) + ": " + m.dil + "\n";
        }
        s += "}\n";
        add(s, "struct " + t.struct_name);
        group++;
    }

    void emit_global(const Exposure& e)
    {
        const CClass& c = *e.cls;
        Offer         o;
        std::set<const CClass*> seen;
        collect_offer(ix, c, o, seen);
        const std::string inst = "dil_compat::inst_" + e.qml_name + "()";
        headers.insert(header_of(c));

        // value types the properties publish come first: a `struct` cannot sit inside a global
        for (const CProperty* pr : o.props)
        {
            const Mapped m = map_type(ix, pr->type, true);
            if (m.ok && m.is_struct)
                emit_struct(m);
        }

        group++;
        GlueGlobal gg;
        gg.name = e.qml_name;
        gg.cls  = c.qualified;
        gg.inst = e.inst;
        std::string head = "// " + e.qml_name + ": " + c.qualified + " (" + c.file + ":" + std::to_string(c.line) + "), reached from QML as `" +
                           e.qml_name + "` (" + e.how + ").\n// Its properties are republished by src/dil_bridge.cpp when a signal of the class fires;\n"
                           "// `revision` moves with them, which is what a binding that calls a function below depends on.\n";
        head += "global " + e.qml_name + "\n{";
        add(head, e.qml_name, true);
        add("    readonly property int revision: 0", e.qml_name + ".revision");

        std::set<std::string> member_names = { "revision" };

        // properties
        for (const CProperty* pr : o.props)
        {
            if (member_names.count(pr->name))
                continue;
            const std::string tag = e.qml_name + "." + pr->name;
            const Mapped m = map_type(ix, pr->type, true);
            if (!m.ok || m.dil.empty())
            {
                add_stub("    readonly property " + pr->type + " " + pr->name + "", tag, "Q_PROPERTY " + pr->name + ": " + m.why, c.file, pr->line);
                continue;
            }
            std::string getter = pr->read;
            if (getter.empty() && !pr->member.empty())
                getter = pr->member;
            if (getter.empty())
            {
                add_stub("    readonly property " + pr->type + " " + pr->name + "", tag, "Q_PROPERTY " + pr->name + " has no READ", c.file, pr->line);
                continue;
            }
            member_names.insert(pr->name);
            std::string def = default_value(m);
            std::string line = "    readonly property " + m.dil + " " + dil_ident(pr->name);
            if (m.is_struct)
            {
                // a struct initializer written out with its zero fields
                std::string init = "{ ";
                bool        first = true;
                for (const CProperty& f : m.struct_cls->props)
                {
                    const Mapped fm = map_type(ix, f.type, false);
                    if (!fm.ok || fm.dil.empty())
                        continue;
                    init += (first ? "" : ", ") + dil_ident(f.name) + ": " + default_value(fm);
                    first = false;
                }
                def = init + " }";
            }
            if (!def.empty())
                line += ": " + def;
            add(line, tag);
            // the publish statement
            const std::string getcall = getter + (pr->member.empty() || pr->read.empty() ? "" : "") + "()";
            std::string       pub;
            if (m.is_struct)
            {
                std::string fill = "{ ui::" + m.struct_name + " v; ";
                const std::string src = "o." + (pr->member.empty() ? getcall : pr->member);
                const std::string obj = "(" + src + ")";
                const bool        is_ptr = bare_type(pr->type).back() == '*';
                for (const CProperty& f : m.struct_cls->props)
                {
                    const Mapped fm = map_type(ix, f.type, false);
                    if (!fm.ok || fm.dil.empty())
                        continue;
                    const std::string fget = (f.read.empty() ? f.member : f.read) + (f.read.empty() && !f.member.empty() ? "" : "()");
                    fill += "v." + dil_ident(f.name) + " = " + value_expr(fm, obj + (is_ptr ? "->" : ".") + fget) + "; ";
                }
                fill += "ui::" + e.qml_name + "::set_" + dil_ident(pr->name) + "(v); }";
                pub = fill;
            }
            else
            {
                const std::string value = pr->read.empty() ? "o." + pr->member : "o." + getter + "()";
                pub = "ui::" + e.qml_name + "::set_" + dil_ident(pr->name) + "(" + value_expr(m, value) + ");";
            }
            gg.pubs.push_back({ tag, pub });
            const_cast<Project&>(p).bridge_types[e.qml_name + "." + pr->name] = m.is_struct ? "" : m.dil;
            if (!pr->notify.empty())
                gg.notify.insert(pr->notify);
            if (!pr->write.empty())
            {
                // QML assigned it; DIL's global property is the C++'s to set, so the write is a call
                std::string sname = pr->write;
                std::vector<Mapped> pt;
                std::string why;
                const std::string fn = dil_ident(sname);
                if (!member_names.count(fn))
                {
                    member_names.insert(fn);
                    add("    function " + fn + "(value: " + m.dil + ") native\n    {\n        " + inst + "." + pr->write + "(" +
                            (m.is_enum ? "static_cast<" + m.enum_cpp + ">(value)" : std::string("value")) + ");\n    }",
                        e.qml_name + "." + fn);
                    res.setters[e.qml_name][pr->name] = fn;
                }
            }
        }

        // enums: their values as constants, as QML reads Class.VALUE
        for (const CEnum* en : o.enums)
        {
            long long   next = 0;
            std::string after;   // the last value that was not a literal: the implicit ones after it count from it
            for (const auto& v : en->values)
            {
                long long val = next;
                if (!v.second.empty() && !literal_int(v.second, val))
                {
                    add_stub("    readonly property int " + v.first + ": " + v.second, e.qml_name + "." + v.first,
                             "enum value " + v.first + " = " + v.second + " is not a literal", c.file, en->line);
                    after = v.first;
                    continue;
                }
                if (v.second.empty() && !after.empty())
                {
                    // `B = Other::X, C`: C is X + 1, which is not known here either (it used to come out as the
                    // value after the last literal, silently wrong)
                    add_stub("    readonly property int " + v.first, e.qml_name + "." + v.first,
                             "enum value " + v.first + " follows " + after + ", which is not a literal", c.file, en->line);
                    after = v.first;
                    continue;
                }
                after.clear();
                next = val + 1;
                if (member_names.count(v.first))
                    continue;
                member_names.insert(v.first);
                add("    readonly property int " + dil_ident(v.first) + ": " + std::to_string(val), e.qml_name + "." + v.first);
            }
        }

        // signals
        for (const CMethod* sg : o.signals)
        {
            if (member_names.count(sg->name))
                continue;
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*sg, pt, why);
            const std::string   tag = e.qml_name + "." + sg->name;
            if (!why.empty())
            {
                add_stub("    signal " + sg->name + "(...)", tag, "signal " + sg->name + ": " + why, c.file, sg->line);
                continue;
            }
            member_names.insert(sg->name);
            add("    signal " + dil_ident(sg->name) + "(" + plist + ")", tag);
            // the glue: forward the C++ signal
            GlueGlobal::Fwd f;
            f.tag    = tag;
            f.signal = sg->name;
            f.dil    = dil_ident(sg->name);
            for (size_t i = 0; i < pt.size(); ++i)
            {
                f.params += (i ? ", " : "") + std::string("auto a") + std::to_string(i);
                f.args += (i ? ", " : "") + value_expr(pt[i], "a" + std::to_string(i));
            }
            f.nparams = (int)pt.size();
            gg.fwds.push_back(f);
        }
        // the C++ signals that carry property changes, with the arity the surface gave them
        for (const std::string& n : gg.notify)
        {
            int np = 0;
            for (const CMethod* sg : o.signals)
                if (sg->name == n)
                    np = (int)sg->params.size();
            gg.notify_arity[n] = np;
        }

        // functions
        std::set<std::string> fn_done;
        for (const CMethod* m : o.methods)
        {
            if (member_names.count(m->name) && !fn_done.count(m->name))
                continue;
            const std::string tag = e.qml_name + "." + m->name;
            if (fn_done.count(m->name))
            {
                rep.note("bridge", c.file, m->line, tag + ": overloaded in C++; DIL has one function by this name: the first is bridged");
                continue;
            }
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*m, pt, why);
            const Mapped        rt = map_type(ix, m->ret.empty() ? "void" : m->ret, true);
            std::string         orig = "    function " + m->name + "(...)";
            if (!why.empty() || !rt.ok || (rt.is_struct && !rt.dil.empty() && false))
            {
                add_stub(orig, tag, "function " + m->name + ": " + (why.empty() ? rt.why : why), c.file, m->line);
                fn_done.insert(m->name);
                continue;
            }
            if (rt.is_struct)
            {
                add_stub(orig, tag, "function " + m->name + ": returns a value type ('" + m->ret + "'): publish it as a property or return a native type", c.file, m->line);
                fn_done.insert(m->name);
                continue;
            }
            fn_done.insert(m->name);
            member_names.insert(m->name);
            std::string call = inst + "." + m->name + "(";
            for (size_t i = 0; i < pt.size(); ++i)
                call += (i ? ", " : "") + arg_expr(*m, i, pt[i]);
            call += ")";
            std::string fn = "    function " + dil_ident(m->name) + "(" + plist + ")";
            const_cast<Project&>(p).bridge_types[e.qml_name + "." + m->name + "()"] = rt.dil;
            if (!rt.dil.empty())
                fn += " -> " + rt.dil + " reads(revision)";
            fn += " native\n    {\n        ";
            fn += rt.dil.empty() ? call + ";" : "return " + value_expr(rt, call) + ";";
            fn += "\n    }";
            add(fn, tag);
        }
        add("}", e.qml_name, false, true);

        globals_.push_back(gg);
        res.class_of[e.qml_name] = c.qualified;
    }

    // `native object` for a registered non-visual type.
    void emit_object(const Exposure& e)
    {
        const CClass& c = *e.cls;
        Offer         o;
        std::set<const CClass*> seen;
        collect_offer(ix, c, o, seen);
        headers.insert(header_of(c));
        group++;
        std::string head = "// " + e.qml_name + ": " + c.qualified + " (" + c.file + ":" + std::to_string(c.line) + "), registered with " + e.how +
                           ".\nnative object " + e.qml_name + " class \"" + c.qualified + "\" header \"" + header_of(c) + "\"\n{";
        add(head, e.qml_name, true);
        std::set<std::string> names;
        std::string           reads_list;
        for (const CProperty* pr : o.props)
        {
            const std::string tag = e.qml_name + "." + pr->name;
            const Mapped      m   = map_type(ix, pr->type, false);
            if (!m.ok || m.dil.empty() || pr->read.empty())
            {
                add_stub("    property " + pr->type + " " + pr->name, tag, "Q_PROPERTY " + pr->name + ": " + (m.why.empty() ? "no READ function" : m.why), c.file, pr->line);
                continue;
            }
            if (!names.insert(pr->name).second)
                continue;
            std::string line = std::string("    ") + (pr->write.empty() ? "readonly property " : "property ") + m.dil + " " + dil_ident(pr->name) +
                               " read " + pr->read;
            if (!pr->write.empty())
                line += " write " + pr->write;
            add(line, tag);
            reads_list += (reads_list.empty() ? "" : ", ") + dil_ident(pr->name);
        }
        for (const CMethod* sg : o.signals)
        {
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*sg, pt, why);
            const std::string   tag   = e.qml_name + "." + sg->name;
            if (!why.empty())
            {
                add_stub("    signal " + sg->name + "(...)", tag, "signal " + sg->name + ": " + why, c.file, sg->line);
                continue;
            }
            if (names.insert(sg->name).second)
                add("    signal " + dil_ident(sg->name) + "(" + plist + ")", tag);
        }
        for (const CMethod* m : o.methods)
        {
            const std::string tag = e.qml_name + "." + m->name;
            if (!names.insert(m->name).second)
                continue;
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*m, pt, why);
            const Mapped        rt    = map_type(ix, m->ret.empty() ? "void" : m->ret, false);
            if (!why.empty() || !rt.ok)
            {
                add_stub("    function " + m->name + "(...)", tag, "function " + m->name + ": " + (why.empty() ? rt.why : why), c.file, m->line);
                continue;
            }
            std::string fn = "    function " + dil_ident(m->name) + "(" + plist + ")";
            if (!rt.dil.empty())
                fn += " -> " + rt.dil + (reads_list.empty() ? "" : " reads(" + reads_list + ")");
            add(fn, tag);
        }
        add("}", e.qml_name, false, true);
        res.class_of[e.qml_name] = c.qualified;
    }

    //--- list models (Q7) -----------------------------------------------------------

    struct ModelRole { std::string role, name, expr, type, note; };
    struct ModelInfo
    {
        const CClass*          cls = nullptr;
        std::string            row;       // the struct's name
        std::vector<ModelRole> roles;
    };
    std::vector<ModelInfo> models_;

    std::map<std::string, std::pair<std::string, std::vector<CTok>>> file_cache_;

    const std::pair<std::string, std::vector<CTok>>& cached(const std::string& rel)
    {
        auto it = file_cache_.find(rel);
        if (it == file_cache_.end())
        {
            std::string text;
            read_text(p.in_dir / rel, text);
            std::vector<CTok> toks = lex_cxx(text);
            it = file_cache_.emplace(rel, std::make_pair(std::move(text), std::move(toks))).first;
        }
        return it->second;
    }

    // The text of every body of `cls::method`: in the class, and out of line in any .cpp of the project.
    std::vector<std::string> method_bodies(const CClass& c, const std::string& method)
    {
        std::vector<std::string> out;
        for (const CMethod& m : c.methods)
            if (m.name == method && m.has_body)
            {
                const auto& f = cached(c.file);
                out.push_back(f.first.substr(m.body_b, m.body_e - m.body_b));
            }
        for (const std::string& rel : p.cpp_files)
        {
            if (!(ends_with(rel, ".cpp") || ends_with(rel, ".cc")))
                continue;
            const auto& f = cached(rel);
            if (f.first.find(c.name + "::" + method) == std::string::npos && f.first.find(c.name + " :: " + method) == std::string::npos)
                continue;
            const std::vector<CTok>& t = f.second;
            for (size_t i = 0; i + 3 < t.size(); ++i)
            {
                if (!(t[i].kind == CK::Ident && t[i].text == c.name && t[i + 1].text == "::" && t[i + 2].kind == CK::Ident &&
                      t[i + 2].text == method && t[i + 3].text == "("))
                    continue;
                size_t j = i + 3;
                int    d = 0;
                for (; j < t.size(); ++j)
                {
                    if (t[j].kind != CK::Punct)
                        continue;
                    if (t[j].text == "(") ++d;
                    else if (t[j].text == ")" && --d == 0) break;
                }
                ++j;
                while (j < t.size() && t[j].text != "{" && t[j].text != ";")
                    ++j;
                if (j >= t.size() || t[j].text != "{")
                    continue;
                size_t k = j;
                d        = 0;
                for (; k < t.size(); ++k)
                {
                    if (t[k].kind != CK::Punct)
                        continue;
                    if (t[k].text == "{") ++d;
                    else if (t[k].text == "}" && --d == 0) break;
                }
                out.push_back(f.first.substr(t[j].off, t[k].end - t[j].off));
            }
        }
        return out;
    }

    // role-enumerator -> role name, in the order they were written
    static std::vector<std::pair<std::string, std::string>> parse_roles(const std::string& body)
    {
        std::vector<std::pair<size_t, std::pair<std::string, std::string>>> hits;
        const std::string q = "(?:QByteArray(?:Literal)?\\s*\\(\\s*)?\"([A-Za-z_]\\w*)\"\\s*\\)?";
        const std::regex  pair_re("\\{\\s*([A-Za-z_][\\w:]*)\\s*,\\s*" + q + "\\s*\\}");
        const std::regex  assign_re("\\[\\s*([A-Za-z_][\\w:]*)\\s*\\]\\s*=\\s*" + q);
        const std::regex  insert_re("\\.insert\\(\\s*([A-Za-z_][\\w:]*)\\s*,\\s*" + q);
        for (const std::regex* re : { &pair_re, &assign_re, &insert_re })
            for (std::sregex_iterator it(body.begin(), body.end(), *re), end; it != end; ++it)
                hits.push_back({ (size_t)it->position(), { (*it)[1], (*it)[2] } });
        std::sort(hits.begin(), hits.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& h : hits)
            out.push_back(h.second);
        return out;
    }

    // role-enumerator -> the first returned expression of its `case`
    static std::map<std::string, std::string> parse_data_cases(const std::string& body)
    {
        std::map<std::string, std::string> out;
        const std::vector<CTok> t = lex_cxx(body);
        for (size_t i = 0; i + 2 < t.size(); ++i)
        {
            if (!(t[i].kind == CK::Ident && t[i].text == "case"))
                continue;
            // case A::B: / case B:
            size_t j = i + 1;
            std::string role;
            while (j < t.size() && t[j].text != ":" )
            {
                role += t[j].text;
                ++j;
            }
            ++j;
            // up to the first `return`, within this case (stop at the next `case`/`default`)
            size_t k = j;
            while (k < t.size() && !(t[k].kind == CK::Ident && (t[k].text == "return" || t[k].text == "case" || t[k].text == "default")))
                ++k;
            if (k >= t.size() || t[k].text != "return")
                continue;
            size_t e = k + 1;
            int    d = 0;
            for (; e < t.size(); ++e)
            {
                if (t[e].kind == CK::Punct)
                {
                    if (t[e].text == "(" || t[e].text == "{" || t[e].text == "[") ++d;
                    else if (t[e].text == ")" || t[e].text == "}" || t[e].text == "]") --d;
                    else if (t[e].text == ";" && d == 0) break;
                }
            }
            if (k + 1 < e)
                out[role.substr(role.rfind(':') == std::string::npos ? 0 : role.rfind(':') + 1)] =
                    trim(body.substr(t[k + 1].off, t[e - 1].end - t[k + 1].off));
        }
        return out;
    }

    // What type the expression a role returns has: "string" | "int" | "real" | "bool" | "color", "" when unknown.
    std::string infer_row_type(const std::string& expr_in, std::string& note)
    {
        const std::string expr = trim(expr_in);
        const auto has = [&](const char* s) { return expr.find(s) != std::string::npos; };
        if (starts_with(expr, "QString") || starts_with(expr, "qstr(") || starts_with(expr, "QStringLiteral") ||
            starts_with(expr, "QLatin1String") || has("toString()") || has("QString::") || (!expr.empty() && expr[0] == '"') ||
            starts_with(expr, "QString{}") || starts_with(expr, "std::string"))
            return "string";
        // `cond ? a : b`: what a (or else b) is
        {
            int    d = 0;
            size_t q = std::string::npos, colon = std::string::npos;
            for (size_t i = 0; i < expr.size(); ++i)
            {
                const char ch = expr[i];
                if (ch == '(' || ch == '[' || ch == '{') ++d;
                else if (ch == ')' || ch == ']' || ch == '}') --d;
                else if (d == 0 && ch == '?' && q == std::string::npos) q = i;
                else if (d == 0 && ch == ':' && q != std::string::npos && colon == std::string::npos &&
                         !(i + 1 < expr.size() && expr[i + 1] == ':') && !(i > 0 && expr[i - 1] == ':'))
                    colon = i;
            }
            if (q != std::string::npos && colon != std::string::npos)
            {
                std::string note2;
                const std::string a = infer_row_type(expr.substr(q + 1, colon - q - 1), note2);
                if (!a.empty())
                    return a;
                return infer_row_type(expr.substr(colon + 1), note2);
            }
        }
        if (expr == "true" || expr == "false" || starts_with(expr, "!") || has("==") || has("!=") || has("&&") || has("||") ||
            has(".empty()") || has(".isEmpty()") || has("isValid()") || has(" > ") || has(" < ") || has(">=") || has("<="))
            return "bool";
        if (starts_with(expr, "QColor"))
            return "color";
        if (starts_with(expr, "static_cast<int>") || starts_with(expr, "static_cast<qint") || starts_with(expr, "static_cast<long"))
            return "int";
        if (starts_with(expr, "static_cast<double>") || starts_with(expr, "static_cast<float>") || starts_with(expr, "static_cast<qreal>"))
            return "real";
        {
            char* end = nullptr;
            const double v = std::strtod(expr.c_str(), &end);
            (void)v;
            if (end && *end == '\0' && end != expr.c_str())
                return expr.find('.') == std::string::npos && expr.find('e') == std::string::npos ? "int" : "real";
            if (end && (*end == 'f' || *end == 'F') && end != expr.c_str())
                return "real";
        }
        // a member: `button.row`, `item->title`, `m_items[row].name()`: the member's own type, looked up by name
        static const std::regex mem("(?:\\.|->)\\s*([A-Za-z_]\\w*)\\s*(?:\\(\\s*\\))?\\s*$");
        std::smatch             mm;
        if (std::regex_search(expr, mm, mem))
        {
            const std::string name = mm[1];
            for (const auto& kv : ix.classes)
            {
                const CClass& c = *kv.second;
                for (const CField& f : c.fields)
                    if (f.name == name)
                    {
                        const Mapped t = map_type(ix, f.type, false);
                        if (t.ok && !t.dil.empty() && !t.is_list && !t.is_struct)
                            return t.dil;
                    }
                for (const CMethod& m : c.methods)
                    if (m.name == name && m.params.empty())
                    {
                        const Mapped t = map_type(ix, m.ret, false);
                        if (t.ok && !t.dil.empty() && !t.is_list && !t.is_struct)
                            return t.dil;
                    }
            }
        }
        note = "type not inferred from `" + expr.substr(0, 60) + "`";
        return "";
    }

    void emit_models()
    {
        std::set<const CClass*> done;
        for (const auto& kv : ix.classes)
        {
            const CClass& c = *kv.second;
            if (!done.insert(&c).second)
                continue;
            if (!(derives_from_deep(ix, c, "QAbstractListModel") || derives_from_deep(ix, c, "QAbstractTableModel")))
                continue;
            // the rows: roleNames() says the names, data() says what each is
            std::vector<std::pair<std::string, std::string>> roles;
            for (const std::string& body : method_bodies(c, "roleNames"))
            {
                roles = parse_roles(body);
                if (!roles.empty())
                    break;
            }
            std::map<std::string, std::string> cases;
            for (const std::string& body : method_bodies(c, "data"))
            {
                const auto got = parse_data_cases(body);
                cases.insert(got.begin(), got.end());
            }
            if (roles.empty())
            {
                rep.todo("B", "model", c.file, c.line,
                         c.qualified + ": a list model whose roleNames() could not be read: write its row struct and a dil::Model<T> by hand",
                         "");
                continue;
            }
            ModelInfo mi;
            mi.cls = &c;
            std::string base = c.name;
            if (ends_with(base, "Model") && base.size() > 5)
                base = base.substr(0, base.size() - 5);
            mi.row = base + "Row";
            for (const auto& r : roles)
            {
                ModelRole mr;
                mr.role = r.first;
                mr.name = r.second;
                const std::string shortrole = r.first.substr(r.first.rfind(':') == std::string::npos ? 0 : r.first.rfind(':') + 1);
                const auto        ce        = cases.find(shortrole);
                mr.expr                     = ce == cases.end() ? "" : ce->second;
                mr.type                     = mr.expr.empty() ? "" : infer_row_type(mr.expr, mr.note);
                if (mr.type.empty())
                {
                    if (mr.note.empty())
                        mr.note = "no `case " + shortrole + "` returning a value was found in data()";
                    mr.type = "string";
                }
                mi.roles.push_back(mr);
            }
            // the struct
            std::string s = "// " + c.qualified + " (" + c.file + ":" + std::to_string(c.line) + "): one row of the list model, the roles of its roleNames().\n";
            s += "struct " + mi.row + "\n{\n";
            for (const ModelRole& r : mi.roles)
                s += "    " + dil_ident(r.name) + ": " + r.type + (r.note.empty() ? "" : "   // convert: " + r.note) + "\n";
            s += "}\n";
            group++;
            add(s, "struct " + mi.row);
            structs_done.insert(mi.row);
            int guessed = 0;
            for (const ModelRole& r : mi.roles)
                guessed += r.note.empty() ? 0 : 1;
            rep.todo("B", "model", c.file, c.line,
                     c.qualified + ": rows are `" + mi.row + "` (ui/globals.dil), the container is dil_compat::" + base + "Rows in src/dil_models.h; " +
                         "expose it as a `property model<" + mi.row + "> x bind \"...\"` where the QML reads the model" +
                         (guessed ? "; " + std::to_string(guessed) + " role type(s) were not inferred (string)" : ""),
                     "");
            models_.push_back(mi);
        }
    }

    std::string models_header() const
    {
        std::string h = "// Written by qt2dil: the Qt app's list models as DIL rows (ui/globals.dil) and the container that holds them.\n"
                        "// dil::VecModel<T> announces its own changes (append, insert, remove, move, set, edit, clear, assign); where the\n"
                        "// Qt model did beginInsertRows/endInsertRows, call those instead. The comments list what each role was in data().\n"
                        "#pragma once\n\n#include \"dil/runtime/dil_model.h\"\n#include \"globals.dil.h\"\n\nnamespace dil_compat {\n\n";
        for (const ModelInfo& m : models_)
        {
            std::string base = m.row.substr(0, m.row.size() - 3);
            h += "// " + m.cls->qualified + " (" + m.cls->file + ")\nusing " + base + "Rows = dil::VecModel<ui::" + m.row + ">;\n";
            for (const ModelRole& r : m.roles)
                h += "//   " + r.name + " <- " + (r.expr.empty() ? "(not found in data())" : replace_all(r.expr, "\n", " ")) + "\n";
            h += "\n";
        }
        h += "} // namespace dil_compat\n";
        return h;
    }

    //--- painted items (Q7) ----------------------------------------------------------

    // A `native element : PaintedItem` in a file of its own (dilc wants it so); the class has to derive from the
    // generated <Name>Base by hand.
    void emit_element_file(const Exposure& e, std::vector<std::string>& files)
    {
        const CClass& c = *e.cls;
        if (!derives_from_deep(ix, c, "QQuickPaintedItem"))
        {
            rep.todo("B", "native-element", e.file, e.line,
                     "'" + e.qml_name + "' (" + c.qualified + ") is a QQuickItem that paints nothing itself: a component in DIL; written by hand", "");
            return;
        }
        Offer o;
        std::set<const CClass*> seen;
        collect_offer(ix, c, o, seen);
        std::vector<Chunk> ch;
        const auto addc = [&](const std::string& text, const std::string& tag, bool head = false, bool tail = false) {
            Chunk x;
            x.text = text; x.tag = tag; x.group = 1; x.is_head = head; x.is_tail = tail;
            ch.push_back(x);
        };
        const std::string stem = snake_case(e.qml_name);
        std::string       head = "// " + e.qml_name + ": " + c.qualified + " (" + c.file + ":" + std::to_string(c.line) +
                           "), a QQuickPaintedItem.\n// dilc writes " + e.qml_name + "Base : dil::PaintedItem from this declaration; the class derives from it (see CONVERSION.md).\n";
        head += "native element " + e.qml_name + " : PaintedItem class \"" + c.qualified + "\" header \"" + header_of(c) + "\"\n{";
        addc(head, e.qml_name, true);
        std::set<std::string> names;
        for (const CProperty* pr : o.props)
        {
            const std::string tag = e.qml_name + "." + pr->name;
            Mapped            m   = map_type(ix, pr->type, false);
            std::string       dil = m.dil;
            if (!m.ok || m.dil.empty())
            {
                // a pointer to a native object this app also exposes
                const std::string bt = bare_type(pr->type);
                if (!bt.empty() && bt.back() == '*')
                {
                    const CClass* pc = ix.find(trim(bt.substr(0, bt.size() - 1)));
                    for (const Exposure& x : exposures)
                        if (pc && x.cls == pc && x.kind == "object")
                            dil = x.qml_name;
                }
                if (dil.empty())
                {
                    addc("    property " + pr->type + " " + pr->name, tag);
                    // a stubbed line, with the reason
                    ch.back().stubbed = true;
                    ch.back().reason  = m.why;
                    ch.back().id      = rep.todo("B", "native-element", c.file, pr->line, tag + ": " + m.why, ch.back().text);
                    ch.back().text    = commented(ch.back().text, ch.back().id, m.why);
                    continue;
                }
            }
            if (!names.insert(pr->name).second)
                continue;
            std::string line = std::string("    ") + (pr->write.empty() && pr->member.empty() ? "readonly property " : "property ") + dil + " " + dil_ident(pr->name);
            const std::string def = m.ok ? default_value(m) : std::string();
            if (!def.empty() && !(pr->write.empty() && pr->member.empty()))
                line += ": " + def;
            else if (!def.empty())
                line += ": " + def;
            addc(line, tag);
        }
        for (const CMethod* sg : o.signals)
        {
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*sg, pt, why);
            if (!why.empty() || !names.insert(sg->name).second)
                continue;
            addc("    signal " + dil_ident(sg->name) + "(" + plist + ")", e.qml_name + "." + sg->name);
        }
        for (const CMethod* m : o.methods)
        {
            std::vector<Mapped> pt;
            std::string         why;
            const std::string   plist = param_list(*m, pt, why);
            const Mapped        rt = map_type(ix, m->ret.empty() ? "void" : m->ret, false);
            if (!why.empty() || !rt.ok || !names.insert(m->name).second)
                continue;
            addc("    function " + dil_ident(m->name) + "(" + plist + ")" + (rt.dil.empty() ? "" : " -> " + rt.dil), e.qml_name + "." + m->name);
        }
        addc("}", e.qml_name, false, true);
        const std::string rel = "ui/" + stem + ".dil";
        gate_chunks(opt.out_dir / rel, ch, rep, opt);
        files.push_back(rel);
        res.extern_types[e.qml_name] = rel;
        FileRec& fr = rep.file(c.file + " (native element)");
        fr.dst  = rel;
        fr.kind = "native-element";
        rep.todo("B", "native-element", c.file, c.line,
                 c.qualified + ": derive from " + e.qml_name + "Base (dilc writes it from " + rel + ") and remove the storage and accessors of the declared properties; paint(dil::Painter&) takes the painter by reference",
                 "");
        headers.insert(header_of(c));
    }

    // What the glue of one global needs, kept until the gate has said which declarations survived.
    struct GlueGlobal
    {
        std::string name, cls, inst;
        struct Pub { std::string tag, stmt; };
        std::vector<Pub> pubs;
        struct Fwd { std::string tag, signal, dil, params, args; int nparams = 0; };
        std::vector<Fwd>             fwds;       // the signals declared in the global
        std::set<std::string>        notify;     // C++ signals that carry a property change
        std::map<std::string, int>   notify_arity;
    };
    std::vector<GlueGlobal> globals_;

    std::set<std::string> stubbed_tags() const
    {
        std::set<std::string> s;
        for (const Chunk& c : chunks)
            if (c.stubbed)
                s.insert(c.tag);
        return s;
    }

    //--- the files ----------------------------------------------------------------

    std::string assemble() const
    {
        std::string out;
        for (const Chunk& c : chunks)
            out += c.text + "\n";
        return out;
    }

    std::string glue_header() const
    {
        std::string h = "// Written by qt2dil: the instances of the C++ objects the QML reaches, and the call that wires them to the\n"
                        "// globals declared in ui/globals.dil.\n#pragma once\n\n#include \"dil_compat.h\"\n";
        for (const std::string& hh : headers)
            h += "#include \"" + hh + "\"\n";
        h += "\nnamespace dil_compat {\n\n";
        for (const GlueGlobal& g : globals_)
            h += g.cls + "& inst_" + g.name + "();\n";
        h += "\n// Publishes every bridged property into its global and connects the signals that keep them current.\n"
             "// Call once, before the root component runs (main.cpp).\nvoid install_bridge();\n\n} // namespace dil_compat\n";
        return h;
    }

    std::string glue_source() const
    {
        const std::set<std::string> dead = stubbed_tags();
        std::string s = "// Written by qt2dil; see dil_bridge.h.\n#include \"dil_bridge.h\"\n\n#include \"globals.dil.h\"\n\nnamespace dil_compat {\n\n";
        for (const GlueGlobal& g : globals_)
        {
            s += "// " + g.name + ": " + (g.inst.empty() ? "the bridge's own instance" : g.inst) + "\n";
            s += g.cls + "& inst_" + g.name + "()\n{\n";
            if (!g.inst.empty())
                s += "    return " + g.inst + ";\n";
            else
                s += "    static " + g.cls + " instance;\n    return instance;\n";
            s += "}\n\nstatic int rev_" + g.name + " = 0;\n";
            s += "static void publish_" + g.name + "()\n{\n    " + g.cls + "& o = inst_" + g.name + "();\n    (void)o;\n";
            for (const GlueGlobal::Pub& pb : g.pubs)
                if (!dead.count(pb.tag))
                    s += "    " + pb.stmt + "\n";
            s += "}\n\n";
        }
        s += "void install_bridge()\n{\n    static bool installed = false;\n    if (installed)\n        return;\n    installed = true;\n";
        for (const GlueGlobal& g : globals_)
        {
            s += "    publish_" + g.name + "();\n    {\n        " + g.cls + "& o = inst_" + g.name + "();\n        (void)o;\n";
            // one connection per C++ signal that matters: a declared one forwards, a notify one republishes
            std::set<std::string> done;
            for (const GlueGlobal::Fwd& f : g.fwds)
            {
                if (dead.count(f.tag))
                    continue;
                done.insert(f.signal);
                s += "        o." + f.signal + ".connect([](" + f.params + ") {\n";
                if (g.notify.count(f.signal))
                    s += "            publish_" + g.name + "();\n";
                s += "            ui::" + g.name + "::set_revision(++rev_" + g.name + ");\n";
                s += "            ui::" + g.name + "::" + f.dil + "(" + f.args + ");\n        });\n";
            }
            for (const std::string& n : g.notify)
            {
                if (done.count(n))
                    continue;
                std::string lambda_params;
                const auto  it = g.notify_arity.find(n);
                for (int i = 0; it != g.notify_arity.end() && i < it->second; ++i)
                    lambda_params += (i ? ", " : "") + std::string("auto");
                s += "        o." + n + ".connect([](" + lambda_params + ") {\n            publish_" + g.name + "();\n";
                s += "            ui::" + g.name + "::set_revision(++rev_" + g.name + ");\n        });\n";
            }
            s += "    }\n";
        }
        s += "}\n\n} // namespace dil_compat\n";
        return s;
    }
};

} // namespace

BridgeResult generate_bridge(Project& p, const Options& opt, Report& rep)
{
    Bridge b(p, opt, rep);
    native_type_sink().clear();
    for (const CFileSurface& s : p.surfaces)
        b.ix.add(s);
    b.discover();

    // the list models, whether or not QML registered them: their rows are DIL structs
    b.emit_models();

    std::vector<std::string> element_files;
    for (const Exposure& e : b.exposures)
    {
        if (e.kind == "global")
            b.emit_global(e);
        else if (e.kind == "object")
            b.emit_object(e);
        else if (e.kind == "element")
            b.emit_element_file(e, element_files);
        else if (e.kind == "model")
        {
            // already given rows above; the exposure itself is wired by hand
            rep.note("bridge", e.file, e.line, "'" + e.qml_name + "' (" + e.cls->qualified + ") is a list model: its rows are in ui/globals.dil and dil_compat::*Rows in src/dil_models.h");
        }
    }
    if (b.chunks.empty() && b.exposures.empty() && element_files.empty())
        return b.res;

    // the native block goes ahead of everything
    {
        std::string nb = "// Generated by qt2dil from the Qt app's C++ surface (see CONVERSION.md).\n\nnative {\n#include \"dil_bridge.h\"\n";
        for (const std::string& h : b.headers)
            nb += "#include \"" + h + "\"\n";
        nb += "}\n";
        // the QObject classes that are passed around by pointer
        std::set<std::string> exposed;
        for (const Exposure& e : b.exposures)
            if (e.kind == "object" || e.kind == "element")
                exposed.insert(e.qml_name);
        for (const auto& nt : native_type_sink())
        {
            if (exposed.count(nt.first))
                continue;
            nb += "\nnative type " + nt.first + " class \"" + nt.second->qualified + "\" header \"" + b.header_of(*nt.second) + "\"\n";
        }
        Chunk c;
        c.text  = nb;
        c.tag   = "native";
        c.group = 0;
        b.chunks.insert(b.chunks.begin(), c);
        for (const auto& nt : native_type_sink())
            b.res.extern_types[nt.first] = "ui/globals.dil";
    }

    // a .dil file needs a component, a global or a native declaration of its own to be compiled: one that only
    // carries the row structs of a list model gets a small global
    {
        bool declares = !native_type_sink().empty();
        for (const Exposure& e : b.exposures)
            declares = declares || e.kind == "global" || e.kind == "object";
        if (!declares)
        {
            Chunk c;
            c.text  = "// This file only carries the row structs above; a .dil file needs a component or a global of its own.\n"
                      "global QtModels\n{\n    readonly property int revision: 0\n}";
            c.tag   = "QtModels";
            c.group = 9999;
            b.chunks.push_back(c);
            b.res.extern_types["QtModels"] = "ui/globals.dil";
        }
    }

    // the elements' files first: the globals may name them
    const fs::path out_dil = opt.out_dir / "ui" / "globals.dil";
    gate_chunks(out_dil, b.chunks, rep, opt);

    b.res.dil_file = "ui/globals.dil";
    FileRec& fr = rep.file("(C++ surface)");
    fr.dst  = "ui/globals.dil";
    fr.kind = "bridge";
    for (const Exposure& e : b.exposures)
        if (e.kind == "global" || e.kind == "object")
            b.res.extern_types[e.qml_name] = b.res.dil_file;
    for (const std::string& s : b.structs_done)
        b.res.extern_types[s] = b.res.dil_file;
    b.res.extra_dil_files = element_files;

    write_text(opt.out_dir / "src" / "dil_bridge.h", dil_names(b.glue_header()));
    write_text(opt.out_dir / "src" / "dil_bridge.cpp", dil_names(b.glue_source()));
    b.res.glue_files = { "src/dil_bridge.cpp" };
    if (!b.models_.empty())
        write_text(opt.out_dir / "src" / "dil_models.h", dil_names(b.models_header()));
    b.res.main_includes.push_back("dil_bridge.h");
    b.res.main_setup.push_back("dil_compat::install_bridge();");
    return b.res;
}

} // namespace qt2dil
