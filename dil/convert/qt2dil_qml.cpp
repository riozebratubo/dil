// qt2dil - the QML pass; see qt2dil_qml.h.
#include "qt2dil_qml.h"

#include <algorithm>
#include <cctype>
#include <iostream>
#include <regex>
#include <sstream>

#include "dil_ast.h"
#include "dil_loader.h"
#include "dil_sema.h"

#include "qt2dil_audit.h"
#include "qt2dil_infer.h"
#include "qt2dil_rules.h"

namespace qt2dil {

namespace ld = dilc::ld;

//-----------------------------------------------------------------------------
// Tree helpers
//-----------------------------------------------------------------------------

std::string element_id(const QElement& e)
{
    for (const QMember& m : e.members)
        if (m.kind == QMember::Id)
            return m.name;
    return "";
}

namespace {

void walk_elements(QElement& e, QElement* parent, QMember* in,
                   const std::function<void(QElement&, QElement*, QMember*)>& fn)
{
    fn(e, parent, in);
    for (QMember& m : e.members)
        for (auto& sub : m.elems)
            walk_elements(*sub, &e, &m, fn);
}

} // namespace

void for_each_element(QElement& root, const std::function<void(QElement&, QElement*, QMember*)>& fn)
{
    walk_elements(root, nullptr, nullptr, fn);
}

void for_each_member(QElement& root, const std::function<void(QMember&, QElement&)>& fn)
{
    for_each_element(root, [&](QElement& e, QElement*, QMember*) {
        for (QMember& m : e.members)
            fn(m, e);
    });
}

QMember* find_member(QElement& root, size_t off, QElement** owner)
{
    for (QMember& m : root.members)
    {
        if (!(off >= m.b && off < std::max(m.e, m.b + 1)))
            continue;
        for (auto& sub : m.elems)
            if (off >= sub->b && off < sub->e)
            {
                if (QMember* r = find_member(*sub, off, owner))
                    return r;
            }
        if (owner)
            *owner = &root;
        return &m;
    }
    return nullptr;
}

//-----------------------------------------------------------------------------
// The gate
//-----------------------------------------------------------------------------

bool gate_check(const fs::path& file, std::vector<GateDiag>& out)
{
    out.clear();
    // load_file() says some things (an unreadable file, an import cycle) on std::cerr itself.
    std::ostringstream captured;
    std::streambuf*    old = std::cerr.rdbuf(captured.rdbuf());

    // The native elements a run registers point into its File: forgotten before this run's File goes (declared
    // first, so it is destroyed last) and before the next run's loader asks about a base.
    dilc::reset_native_registry();
    struct Forget
    {
        ~Forget() { dilc::reset_native_registry(); }
    } forget;
    dilc::Diags           diags(file.generic_string());
    dilc::File            f;
    std::vector<fs::path> stack;
    bool                  ok = ld::load_file(file, f, diags, stack, false);
    if (ok)
    {
        dilc::SemaOptions sopt;
        sopt.control_names = ld::control_names();
        const bool is_control = ld::under_controls(file);
        sopt.argb_colors = ld::g_argb_colors && !is_control && !ld::g_no_app_font;
        sopt.dil_names  = is_control || ld::g_no_app_font;
        std::vector<dilc::Info> infos;
        ok = dilc::analyze(f, diags, sopt, infos);
        // a file of nothing of its own is refused by dilc too
        if (ok)
        {
            bool any_own = false;
            for (const dilc::Component& c : f.components)
                any_own = any_own || !c.imported;
            for (const dilc::GlobalDecl& g : f.globals)
                any_own = any_own || !g.imported;
            for (const dilc::NativeElementDecl& n : f.native_elements)
                any_own = any_own || !n.imported;
            for (const dilc::NativeTypeDecl& n : f.native_types)
                any_own = any_own || !n.imported;
            if (!any_own)
            {
                GateDiag d;
                d.msg = "no component declared";
                out.push_back(d);
                ok = false;
            }
        }
    }
    std::cerr.rdbuf(old);

    for (const dilc::Diag& d : diags.items())
    {
        GateDiag g;
        g.line = d.loc.line;
        g.col  = d.loc.col;
        g.msg  = d.msg;
        // an imported file's parse error arrives as "path:line: message"
        static const std::regex pre("^(.+?\\.dil):(\\d+): (.*)$");
        std::smatch              m;
        if (std::regex_match(g.msg, m, pre))
        {
            g.file = m[1];
            g.line = std::atoi(std::string(m[2]).c_str());
            g.col  = 0;
            g.msg  = m[3];
        }
        out.push_back(g);
    }
    const std::string c = captured.str();
    if (!c.empty())
        for (const std::string& line : split_lines(c))
            if (!trim(line).empty())
            {
                GateDiag g;
                g.msg = trim(line);
                out.push_back(g);
            }
    return ok && out.empty();
}

//-----------------------------------------------------------------------------
// Stubs
//-----------------------------------------------------------------------------

namespace {

std::string one_line(const std::string& s, size_t limit = 240)
{
    std::string o;
    bool        space = false;
    for (const char c : s)
    {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ')
        {
            space = true;
            continue;
        }
        if (space && !o.empty())
            o += ' ';
        space = false;
        o += c;
    }
    if (o.size() > limit)
        o = o.substr(0, limit - 3) + "...";
    return o;
}

std::string stub_text(const std::string& src, size_t b, size_t e, int id, const std::string& reason)
{
    const size_t nl       = src.find('\n', e);
    const size_t line_end = nl == std::string::npos ? src.size() : nl;
    const bool   tail     = !trim(src.substr(e, line_end - e)).empty();
    const std::string tag = "TODO(convert:" + std::to_string(id) + "): " + one_line(reason, 200);
    const std::string orig = src.substr(b, e - b);
    if (tail)
        return "/* " + tag + " | " + replace_all(one_line(orig, 300), "*/", "* /") + " */";
    // the indentation of the line the member starts on
    size_t ls = src.rfind('\n', b == 0 ? 0 : b - 1);
    ls        = ls == std::string::npos ? 0 : ls + 1;
    std::string indent;
    for (size_t i = ls; i < src.size() && (src[i] == ' ' || src[i] == '\t'); ++i)
        indent += src[i];
    std::string out = "// " + tag;
    for (const std::string& line : split_lines(orig))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\t' || l.back() == '\r'))
            l.pop_back();
        out += "\n" + indent + "// | " + l;
    }
    return out;
}

} // namespace

namespace {

// The names of the members stubbed so far, over every file: a later error about one of them is a cascade.
std::map<std::string, int>& stubbed_names()
{
    static std::map<std::string, int> m;
    return m;
}

// A quoted name in a gate message that an earlier stub removed: that stub's TODO number, 0 when none.
int cascade_cause(const std::string& msg)
{
    static const std::regex q("'([A-Za-z_][A-Za-z0-9_.]*)'");
    for (std::sregex_iterator it(msg.begin(), msg.end(), q), end; it != end; ++it)
    {
        std::string n = (*it)[1];
        const auto  f = stubbed_names().find(n);
        if (f != stubbed_names().end())
            return f->second;
        const size_t dot = n.rfind('.');
        if (dot != std::string::npos)
        {
            const auto g = stubbed_names().find(n.substr(dot + 1));
            if (g != stubbed_names().end())
                return g->second;
        }
    }
    return 0;
}

} // namespace

int RuleCtx::stub_at(size_t off, const std::string& category_in, const std::string& rule_in, const std::string& name_in,
                     const std::string& msg)
{
    std::string category = category_in, rule = rule_in, name = name_in;
    int         cause    = 0;
    if (category == "gap" || rule == "gate")
        if ((cause = cascade_cause(msg)) != 0)
        {
            category = "todo";
            rule     = "cascade";
        }
    QElement* owner = nullptr;
    QMember*  m     = u.sf.root ? find_member(*u.sf.root, off, &owner) : nullptr;
    if (!m)
        return 0;
    for (const Stub& s : u.stubs)
        if (s.b <= m->b && s.e >= m->e)
            return s.id;   // already covered
    const int line = line_of(u.sf, m->b);
    int       id;
    const std::string snippet = u.sf.text.substr(m->b, std::min<size_t>(m->e - m->b, 400));
    if (cause)
        id = rep.todo("B", "cascade", src(), line, "uses what TODO(convert:" + std::to_string(cause) + ") removed: " + msg, snippet);
    else if (category == "gap")
        id = rep.gap(rule, name, "", src(), line, msg, snippet);
    else if (category == "bydesign")
        id = rep.todo("C", rule, src(), line, msg, snippet);
    else
        id = rep.todo("B", rule, src(), line, msg, snippet);
    // what this stub took away: a later error that names it is a cascade of this one
    if (!m->name.empty() && (m->kind == QMember::Property || m->kind == QMember::Function || m->kind == QMember::Signal ||
                             m->kind == QMember::Id || m->kind == QMember::Enum))
        if (!stubbed_names().count(m->name))
            stubbed_names()[m->name] = cause ? cause : id;
    Stub s;
    s.b      = m->b;
    s.e      = m->e;
    s.id     = id;
    s.reason = msg;
    // a stub swallows the stubs it contains
    u.stubs.erase(std::remove_if(u.stubs.begin(), u.stubs.end(),
                                 [&](const Stub& x) { return x.b >= s.b && x.e <= s.e; }),
                  u.stubs.end());
    u.stubs.push_back(s);
    return id;
}

//-----------------------------------------------------------------------------
// Rendering
//-----------------------------------------------------------------------------

namespace {

std::string whole_file_stub(const UnitState& u, int id, const std::string& reason)
{
    const QmlUnit& q = *u.unit;
    std::string    o;
    o += "// TODO(convert:" + std::to_string(id) + "): " + one_line(reason, 200) +
         " -- the whole file is a placeholder; the original follows, commented out\n";
    if (q.singleton)
        o += "global " + q.type + "\n{\n}\n\n";
    else
        o += q.type + " : Item\n{\n}\n\n";
    for (const std::string& line : split_lines(u.sf.text))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == ' ' || l.back() == '\r'))
            l.pop_back();
        o += "// | " + l + "\n";
    }
    return o;
}

void render(UnitState& u, int whole_id, const std::string& whole_reason)
{
    if (u.whole_stub)
    {
        u.text = u.header + whole_file_stub(u, whole_id, whole_reason);
        u.map.clear();
        return;
    }
    std::vector<Edit> all = u.rule_edits;
    for (const Stub& s : u.stubs)
    {
        Edit e;
        e.b    = s.b;
        e.e    = s.e;
        e.text = stub_text(u.sf.text, s.b, s.e, s.id, s.reason);
        e.prio = 100;
        e.rule = "stub";
        all.push_back(e);
    }
    const std::string body = apply_edits(u.sf.text, all, &u.map);
    u.text                 = u.header + body;
}

std::string leading_comment(const QmlUnit& q)
{
    return "// " + q.type + (q.singleton ? " (a global)" : "") + ": converted by qt2dil from " + q.src + ".\n";
}

} // namespace


//-----------------------------------------------------------------------------
// Structure: how like the .qml the .dil is
//-----------------------------------------------------------------------------

namespace {

// `Type {` in reading order, comments dropped (the lexer does that); `from` skips tokens before it
std::vector<std::string> element_sequence(const std::vector<QTok>& t, size_t from)
{
    std::vector<std::string> out;
    for (size_t i = from; i + 1 < t.size(); ++i)
    {
        if (t[i].kind != QK::Ident || !std::isupper((unsigned char)t[i].text[0]))
            continue;
        size_t j = i;
        std::string name = t[i].text;
        while (j + 2 < t.size() && t[j + 1].kind == QK::Punct && t[j + 1].text == "." && t[j + 2].kind == QK::Ident)
        {
            name += "." + t[j + 2].text;
            j += 2;
        }
        if (j + 1 < t.size() && t[j + 1].kind == QK::Punct && t[j + 1].text == "{" && !(i > 0 && t[i - 1].kind == QK::Punct && t[i - 1].text == "."))
        {
            // not a declaration: `struct X {`, `enum E {`, `global G {` are not elements
            if (i > 0 && t[i - 1].kind == QK::Ident && (t[i - 1].text == "struct" || t[i - 1].text == "enum" || t[i - 1].text == "global" ||
                                                        t[i - 1].text == "component"))
                continue;
            out.push_back(name);
        }
        i = j;
    }
    return out;
}

// the sequences' similarity: twice the length of their longest common subsequence over their total length
double sequence_ratio(const std::vector<std::string>& a, const std::vector<std::string>& b)
{
    if (a.empty() && b.empty())
        return 1.0;
    std::vector<std::vector<int>> dp(a.size() + 1, std::vector<int>(b.size() + 1, 0));
    for (size_t i = 1; i <= a.size(); ++i)
        for (size_t j = 1; j <= b.size(); ++j)
            dp[i][j] = a[i - 1] == b[j - 1] ? dp[i - 1][j - 1] + 1 : std::max(dp[i - 1][j], dp[i][j - 1]);
    return 2.0 * dp[a.size()][b.size()] / (double)(a.size() + b.size());
}

// The body of the component in a .dil text: the tokens after its head `Name : Base {` / `global Name {`
size_t dil_body_start(const std::vector<QTok>& t)
{
    for (size_t i = 0; i + 2 < t.size(); ++i)
    {
        if (t[i].kind == QK::Ident && t[i].text == "global" && t[i + 1].kind == QK::Ident)
        {
            for (size_t j = i + 2; j < t.size(); ++j)
                if (t[j].kind == QK::Punct && t[j].text == "{")
                    return j + 1;
        }
        if (t[i].kind == QK::Ident && t[i + 1].kind == QK::Punct && t[i + 1].text == ":" && t[i + 2].kind == QK::Ident &&
            (i == 0 || !(t[i - 1].kind == QK::Punct && (t[i - 1].text == "." || t[i - 1].text == ":"))) && std::isupper((unsigned char)t[i].text[0]))
        {
            size_t j = i + 2;
            while (j + 1 < t.size() && t[j + 1].kind == QK::Punct && t[j + 1].text == "." )
                j += 2;
            if (j + 1 < t.size() && t[j + 1].kind == QK::Punct && t[j + 1].text == "{")
                return j + 2;
        }
    }
    return t.size();
}

} // namespace

//-----------------------------------------------------------------------------
// The pass
//-----------------------------------------------------------------------------

namespace {

// Counts of what the file holds and what came through untouched by a stub.
void count_metrics(UnitState& u, FileRec& rec)
{
    rec.elements = rec.elements_ok = rec.members = rec.members_ok = 0;
    if (!u.sf.root)
        return;
    const auto stubbed = [&](size_t b, size_t e) {
        if (u.whole_stub)
            return true;
        for (const Stub& s : u.stubs)
            if (b >= s.b && e <= s.e)
                return true;
        return false;
    };
    for_each_element(*u.sf.root, [&](QElement& e, QElement*, QMember*) {
        if (!e.kind.empty())
        {
            ++rec.elements;
            if (!stubbed(e.b, e.e))
                ++rec.elements_ok;
        }
        for (QMember& m : e.members)
        {
            if (m.kind == QMember::Child || m.kind == QMember::Group || m.kind == QMember::Component)
                continue;
            ++rec.members;
            if (!stubbed(m.b, m.e))
                ++rec.members_ok;
        }
    });
}

} // namespace

void collect_qml_ids(Project& p)
{
    p.qml_ids.clear();
    for (const QmlUnit& q : p.units)
    {
        if (q.js)
            continue;
        std::string text;
        if (!read_text(p.in_dir / q.src, text))
            continue;
        QFile sf = scan_qml(text);
        if (!sf.root)
            continue;
        for_each_element(*sf.root, [&](QElement& e, QElement*, QMember*) {
            const std::string id = element_id(e);
            if (!id.empty())
                p.qml_ids.insert(id);
        });
    }
}

QmlResult convert_qml(Project& p, const Options& opt, Report& rep, const std::map<std::string, std::string>& extern_types,
                      const std::map<std::string, std::string>& renames)
{
    QmlResult res;
    stubbed_names().clear();
    std::map<std::string, const QmlUnit*> by_type;
    for (const QmlUnit& q : p.units)
        by_type[q.orig_type] = &q;

    std::vector<UnitState> states(p.units.size());
    for (size_t i = 0; i < p.units.size(); ++i)
    {
        UnitState& u = states[i];
        u.unit       = &p.units[i];
        FileRec& rec = rep.file(u.unit->src);
        rec.dst      = u.unit->dst;
        rec.kind     = u.unit->js ? "js" : (u.unit->singleton ? "singleton" : "qml");
    }

    // 1. scan every file, read what the types of things are across all of them, run the rules
    for (UnitState& u : states)
    {
        const QmlUnit& q = *u.unit;
        std::string    text;
        read_text(p.in_dir / q.src, text);
        rep.file(q.src).lines = (int)split_lines(text).size();
        u.sf                  = scan_qml(text);
        if (q.js)
        {
            u.scan_failed = true;
            u.whole_stub  = true;
            continue;
        }
        if (!u.sf.ok)
            u.scan_failed = true;
    }
    const Inference inf = build_inference(states, p);
    for (UnitState& u : states)
    {
        if (u.scan_failed)
            continue;
        RuleCtx rc{ p, opt, rep, u, by_type, extern_types, renames, inf };
        for (const Rule& r : rule_catalog())
            r.run(rc);
    }

    // the pictures and fonts the rules found
    {
        std::set<std::string> copied;
        for (UnitState& u : states)
            for (const auto& a : u.assets)
                if (copied.insert(a.second).second)
                {
                    if (copy_file_to(p.in_dir / a.first, opt.out_dir / a.second))
                    {
                        res.assets.push_back(a.second);
                        FileRec& r = rep.file(a.first);
                        r.dst      = a.second;
                        r.kind     = "asset";
                    }
                    else
                        rep.note("assets", a.first, 0, "could not copy to " + a.second);
                }
    }

    // 2. headers: the imports each unit needs
    for (UnitState& u : states)
    {
        const QmlUnit& q = *u.unit;
        std::string    h = leading_comment(q);
        std::set<std::string> done;
        std::vector<std::string> lines;
        for (const std::string& need : u.needs)
        {
            std::string dst;
            const auto it = by_type.find(need);
            if (it != by_type.end())
                dst = it->second->dst;
            else
            {
                const auto ex = extern_types.find(need);
                if (ex != extern_types.end())
                    dst = ex->second;
            }
            if (dst.empty() || dst == q.dst || !done.insert(dst).second)
                continue;
            lines.push_back("import \"" + fs::path(dst).filename().generic_string() + "\"");
        }
        std::sort(lines.begin(), lines.end());
        for (const std::string& l : lines)
            h += l + "\n";
        h += "\n";
        for (const std::string& d : u.extra_decls)
            h += d + "\n";
        u.header = h;
    }

    // 3. order: a unit after those it needs, so that what one imports is already clean
    std::vector<size_t> order;
    {
        std::vector<int> state(p.units.size(), 0);
        std::function<void(size_t)> visit = [&](size_t i) {
            if (state[i])
                return;
            state[i] = 1;
            for (const std::string& need : states[i].needs)
            {
                const auto it = by_type.find(need);
                if (it != by_type.end())
                    visit((size_t)(it->second - p.units.data()));
            }
            state[i] = 2;
            order.push_back(i);
        };
        for (size_t i = 0; i < p.units.size(); ++i)
            visit(i);
    }

    // 4. render, write, gate with stubs
    int whole_id_counter = 0;
    (void)whole_id_counter;
    for (const size_t i : order)
    {
        UnitState&     u   = states[i];
        const QmlUnit& q   = *u.unit;
        const fs::path out = opt.out_dir / q.dst;
        int            whole_id = 0;
        std::string    whole_reason;
        if (u.scan_failed)
        {
            u.whole_stub = true;
            whole_reason = q.js ? "JavaScript library: not converted" : "the QML could not be read: " + u.sf.error;
            whole_id     = rep.todo("B", q.js ? "js-files" : "scan", q.src, u.sf.error_line, whole_reason, "");
        }
        render(u, whole_id, whole_reason);
        write_text(out, dil_names(u.text));
        if (opt.verbose)
            std::cerr << "qt2dil: gate " << q.src << "\n";
        if (opt.no_gate)
            continue;

        for (int round = 0; round < 400 && !u.whole_stub; ++round)
        {
            std::vector<GateDiag> diags;
            if (gate_check(out, diags))
                break;
            bool progressed = false;
            for (const GateDiag& d : diags)
            {
                // an error in a file other than this one is a dependency's, already settled: say so
                if (!d.file.empty() && fs::path(d.file).lexically_normal() != out.lexically_normal())
                {
                    whole_reason = "an imported file does not compile: " + d.file + ":" + std::to_string(d.line) + ": " + d.msg;
                    continue;
                }
                const size_t new_off = offset_of(u.text, d.line, d.col);
                if (new_off < u.header.size())
                {
                    // the generated header: a bad import. Drop the line it names.
                    const size_t ls = u.text.rfind('\n', new_off == 0 ? 0 : new_off - 1);
                    (void)ls;
                    rep.note("gate", q.src, 0, "generated header refused: " + d.msg);
                    size_t b = u.header.rfind('\n', new_off == 0 ? 0 : new_off - 1);
                    b        = b == std::string::npos ? 0 : b + 1;
                    const size_t e = u.header.find('\n', new_off);
                    if (e != std::string::npos && u.header.compare(b, 7, "import ") == 0)
                    {
                        u.header.erase(b, e - b + 1);
                        progressed = true;
                    }
                    continue;
                }
                const size_t body_off = new_off - u.header.size();
                const size_t old_off  = old_offset(u.map, body_off);
                const Classified cl   = classify_diag(d.msg);
                RuleCtx      rc{ p, opt, rep, u, by_type, extern_types, renames, inf };
                if (rc.stub_at(old_off, cl.category, cl.rule, cl.name, d.msg))
                    progressed = true;
                else if (!u.whole_stub)
                {
                    // not inside any member: the file's own head (the root's kind, a header error)
                    u.whole_stub = true;
                    whole_reason = d.msg;
                    whole_id     = rep.todo("B", "gate", q.src, d.line, d.msg, "");
                    progressed   = true;
                }
            }
            if (!progressed)
            {
                // the same errors again: nothing left to stub
                if (!u.whole_stub)
                {
                    u.whole_stub = true;
                    whole_reason = diags.empty() ? "the file does not compile" : diags[0].msg;
                    whole_id     = rep.todo("B", "gate", q.src, 0, whole_reason, "");
                }
            }
            render(u, whole_id, whole_reason);
            write_text(out, dil_names(u.text));
        }
        if (!u.whole_stub)
        {
            std::vector<GateDiag> last;
            if (!gate_check(out, last))
            {
                u.whole_stub = true;
                whole_reason = last.empty() ? "the file does not compile" : last[0].msg;
                whole_id     = rep.todo("B", "gate", q.src, 0, "stubs did not converge: " + whole_reason, "");
                render(u, whole_id, whole_reason);
                write_text(out, dil_names(u.text));
            }
        }
    }

    for (const UnitState& u : states)
        for (const std::string& d : u.icon_dirs)
            if (std::find(res.icon_dirs.begin(), res.icon_dirs.end(), d) == res.icon_dirs.end())
                res.icon_dirs.push_back(d);

    // 5. metrics and the file list: the root component's file first
    for (UnitState& u : states)
    {
        count_metrics(u, rep.file(u.unit->src));
        if (!u.scan_failed && u.sf.root)
        {
            // the QML's elements, less the root (its type is the component's base); the .dil's, from its body
            std::vector<std::string> qml_seq = element_sequence(u.sf.toks, 0);
            if (!qml_seq.empty())
                qml_seq.erase(qml_seq.begin());
            const std::vector<QTok> dt = lex_qml(u.text);
            rep.file(u.unit->src).structure = sequence_ratio(qml_seq, element_sequence(dt, dil_body_start(dt)));
        }
    }
    for (const QmlUnit& q : p.units)
        if (q.type == p.root_type)
            res.dil_files.push_back(q.dst);
    for (const QmlUnit& q : p.units)
        if (q.type != p.root_type)
            res.dil_files.push_back(q.dst);
    return res;
}

} // namespace qt2dil
