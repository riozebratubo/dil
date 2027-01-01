// DIL compiler: the linter, `dilc --lint`.
//
// Runs over a file that sema has checked, so names are what they resolved to.
// The four groups:
//
//   unused       what is declared and never used: locals, functions,
//                properties, signals, imports; ids, struct fields and enum
//                values (those three off by default)
//   suspicious   self-assignment, an empty handler, a
//                condition that is always one way, == on reals, arithmetic of
//                literals, a local or parameter named like a property (== between
//                two reals is said only when neither is a literal: `scale == 0.8`
//                asks whether it was set to exactly that, which it can answer)
//   performance  a ListView over a model that does not reuse its delegates, a
//                repeated block over a model (or over a list, when the block is
//                a ScrollView's or Flickable's whole vertical content), a
//                component that needs more than two layout passes, a picture
//                decoded far bigger than it is shown
//   a11y         a control or a tap target with no accessible name, a font size
//                that does not follow the user's text size; text not passed
//                through dTr (off by default)
//
// A property, function or signal of a component that this file does not
// instantiate is left alone: it may be a screen's, read from C++, or a
// library component's, used from another file.
//
// Suppression, in the file: `// dil-lint: disable <rule>[, <rule>]` at the end
// of a line, `// dil-lint: disable-next-line <rule>` before a construct (a
// statement through its last line; an element's own lines, not its
// children's), and `// dil-lint: disable-file <rule>` anywhere. No rule named
// means every rule; a reason after `--`, `;` or `:` is not read as rules.

#include "dil_lint.h"

#include "dil_lexer.h"
#include "dil_loader.h"
#include "dil_sema.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <tuple>

namespace fs = std::filesystem;

namespace dilc {

const std::vector<LintRule>& lint_rules()
{
    static const std::vector<LintRule> k = {
        { "unused-local", "unused", LintLevel::Warn, "a `let` that is never read" },
        { "unused-function", "unused", LintLevel::Warn, "a function nothing calls" },
        { "unused-property", "unused", LintLevel::Warn, "a property nothing reads" },
        { "unused-signal", "unused", LintLevel::Warn, "a signal that is never emitted" },
        { "unused-import", "unused", LintLevel::Warn, "an import nothing in the file uses" },
        { "unused-id", "unused", LintLevel::Off, "an id nothing refers to" },
        { "unused-field", "unused", LintLevel::Off, "a struct field nothing reads" },
        { "unused-enum-value", "unused", LintLevel::Off, "an enum value nothing names" },
        { "self-assign", "suspicious", LintLevel::Warn, "`x = x`" },
        { "empty-handler", "suspicious", LintLevel::Warn, "a handler with nothing in it" },
        { "constant-condition", "suspicious", LintLevel::Warn, "an `if`, `while` or `?:` that always goes one way" },
        { "real-equality", "suspicious", LintLevel::Warn, "`==` or `!=` between two reals" },
        { "constant-binding", "suspicious", LintLevel::Warn, "arithmetic of literals, which could be one literal" },
        { "shadowing", "suspicious", LintLevel::Warn, "a local or parameter named like a property or an id" },
        { "listview-no-reuse", "performance", LintLevel::Warn, "a ListView over a model without reuseItems" },
        { "repeat-over-model", "performance", LintLevel::Warn,
          "a repeated block over a model, or over a list that is a scrolling page's whole vertical content, "
          "which a ListView would virtualise" },
        { "layout-passes", "performance", LintLevel::Warn, "a component that needs more than two layout passes" },
        { "image-oversized", "performance", LintLevel::Warn, "a picture decoded far bigger than it is shown" },
        { "unknown-suppression", "suspicious", LintLevel::Warn,
          "a dil-lint comment naming a rule that does not exist" },
        { "a11y-no-name", "a11y", LintLevel::Warn, "a control or tap target with no accessible name" },
        { "font-size-dp", "a11y", LintLevel::Warn, "a font size in dp, which does not follow the user's text size" },
        { "i18n-untranslated", "a11y", LintLevel::Off, "text a person reads, not passed through dTr" },
    };
    return k;
}

namespace {

const LintRule* find_rule(const std::string& id)
{
    for (const LintRule& r : lint_rules())
        if (id == r.id)
            return &r;
    return nullptr;
}

bool read_file(const fs::path& p, std::string& out)
{
    // Through the loader, so --overlay buffers and the BOM strip apply here
    // the same as everywhere else (dilc review 2026-10-18).
    return ld::read_file(p, out);
}

// `.dillint` is a JSON object: `{ "rules": { "unused-id": "warn" } }`, or the
// rules at its top level. Read by a small JSON reader of its own: objects,
// strings, and any other JSON value skipped. A file that is not a JSON object,
// a level other than off/warn/error, or an unknown rule is a problem the run
// prints (dilc review 2026-10-19 T-20); the rules read before it still apply.
struct DillintReader
{
    const std::string& t;
    size_t             i = 0;
    LintConfig&        cfg;
    bool               bad = false;

    void ws()
    {
        while (i < t.size() && (t[i] == ' ' || t[i] == '\t' || t[i] == '\r' || t[i] == '\n'))
            ++i;
    }
    bool eat(char c)
    {
        ws();
        if (i < t.size() && t[i] == c)
        {
            ++i;
            return true;
        }
        return false;
    }
    void fail(const std::string& why)
    {
        if (!bad)
            cfg.problems.push_back("not read past " + why + "; .dillint is a JSON object, "
                                   "{ \"rules\": { \"<rule>\": \"off\" | \"warn\" | \"error\" } }");
        bad = true;
    }
    bool string(std::string& s)
    {
        ws();
        if (i >= t.size() || t[i] != '"')
            return false;
        for (++i; i < t.size() && t[i] != '"'; ++i)
        {
            if (t[i] == '\\' && i + 1 < t.size())
                ++i;
            s.push_back(t[i]);
        }
        if (i >= t.size())
            return false;
        ++i;
        return true;
    }
    // Any value: an object (`rules` true reads it as rules), a string, or a
    // number / true / false / null / array, skipped. `level` gets a string.
    bool value(bool rules_obj, std::string* level, bool* was_string)
    {
        ws();
        if (i >= t.size())
            return false;
        if (t[i] == '{')
            return object(rules_obj);
        if (t[i] == '"')
        {
            std::string s;
            if (!string(s))
                return false;
            if (level)
                *level = s;
            if (was_string)
                *was_string = true;
            return true;
        }
        if (t[i] == '[')
        {
            ++i;
            if (eat(']'))
                return true;
            do
            {
                if (!value(false, nullptr, nullptr))
                    return false;
            } while (eat(','));
            return eat(']');
        }
        const size_t b = i;
        while (i < t.size() && (std::isalnum((unsigned char)t[i]) || t[i] == '-' || t[i] == '+' || t[i] == '.'))
            ++i;
        return i > b;
    }
    // `rules_obj`: every member is a rule. At the top, so is every member
    // but "rules" itself.
    bool object(bool rules_obj)
    {
        if (!eat('{'))
            return false;
        if (eat('}'))
            return true;
        do
        {
            std::string key;
            if (!string(key) || !eat(':'))
                return false;
            if (!rules_obj && key == "rules")
            {
                ws();
                if (i < t.size() && t[i] != '{')
                {
                    cfg.problems.push_back("\"rules\" is an object of rule names to levels");
                    if (!value(false, nullptr, nullptr))
                        return false;
                }
                else if (!object(true))
                    return false;
                continue;
            }
            std::string lvs;
            bool        is_str = false;
            const bool  nested = (ws(), i < t.size() && t[i] == '{');
            if (!value(false, &lvs, &is_str))
                return false;
            if (nested)
                continue;   // an object of something else: not ours
            if (!find_rule(key))
            {
                cfg.problems.push_back("unknown rule '" + key + "'");
                continue;
            }
            LintLevel lv;
            if (is_str && lvs == "off")
                lv = LintLevel::Off;
            else if (is_str && (lvs == "warn" || lvs == "warning"))
                lv = LintLevel::Warn;
            else if (is_str && lvs == "error")
                lv = LintLevel::Error;
            else
            {
                cfg.problems.push_back("rule '" + key + "': '" + (is_str ? lvs : std::string("not a string")) +
                                       "' is not a level; write \"off\", \"warn\" or \"error\"");
                continue;
            }
            cfg.levels.push_back({ key, lv });
        } while (eat(','));
        return eat('}');
    }
};

void parse_dillint(const std::string& text, LintConfig& cfg)
{
    DillintReader r{ text, 0, cfg };
    r.ws();
    if (r.i >= text.size())
        return;   // an empty file says nothing
    if (!r.object(false))
    {
        r.fail("byte " + std::to_string(r.i + 1));
        return;
    }
    r.ws();
    if (r.i < text.size())
        r.fail("byte " + std::to_string(r.i + 1) + " (text after the object)");
}

//-----------------------------------------------------------------------------
// Walking the checked tree
//-----------------------------------------------------------------------------

using ExprFn = std::function<void(const Expr&)>;
using StmtFn = std::function<void(const Stmt&)>;

void walk_expr(const Expr* e, const ExprFn& f, const StmtFn* sf = nullptr);

void walk_block(const Block& b, const ExprFn& f, const StmtFn* sf)
{
    for (const StmtPtr& s : b)
    {
        if (!s)
            continue;
        if (sf)
            (*sf)(*s);
        walk_expr(s->target.get(), f, sf);
        walk_expr(s->value.get(), f, sf);
        walk_expr(s->end.get(), f, sf);
        walk_block(s->body, f, sf);
        walk_block(s->else_body, f, sf);
    }
}

void walk_expr(const Expr* e, const ExprFn& f, const StmtFn* sf)
{
    if (!e)
        return;
    f(*e);
    for (const ExprPtr& a : e->a)
        walk_expr(a.get(), f, sf);
    walk_expr(e->object.get(), f, sf);
    for (const InterpPart& p : e->parts)
        walk_expr(p.expr.get(), f, sf);
    if (e->block)
        walk_block(e->block->stmts, f, sf);
}

// Everything an element holds that can be read: its assignments, handlers,
// states, repeated block's expressions and its children.
void walk_element(const Element& el, const ExprFn& f, const StmtFn* sf)
{
    for (const Assignment& a : el.props)
    {
        walk_expr(a.value.get(), f, sf);
    }
    for (const Assignment& a : el.material)
        walk_expr(a.value.get(), f, sf);
    for (const Handler& h : el.handlers)
        if (!h.synthesized)   // sema's drag-target `t.x = t.x`, not the file's
            walk_block(h.body.stmts, f, sf);
    for (const StateDecl& st : el.states)
    {
        walk_expr(st.when.get(), f, sf);
        for (const StateChange& c : st.changes)
            walk_expr(c.value.get(), f, sf);
    }
    for (const PropDecl& p : el.block_props)
        walk_expr(p.init.get(), f, sf);
    walk_expr(el.repeat_from.get(), f, sf);
    walk_expr(el.repeat_to.get(), f, sf);
    walk_expr(el.repeat_model.get(), f, sf);
    walk_expr(el.repeat_cond.get(), f, sf);
    walk_expr(el.repeat_active.get(), f, sf);
    walk_expr(el.cal_month.get(), f, sf);
    walk_expr(el.cal_year.get(), f, sf);
    for (const ElementPtr& c : el.children)
        if (c)
            walk_element(*c, f, sf);
}

void walk_component(const Component& c, const ExprFn& f, const StmtFn* sf = nullptr)
{
    for (const PropDecl& p : c.props)
    {
        walk_expr(p.init.get(), f, sf);
        walk_expr(p.twoway.get(), f, sf);
    }
    for (const FuncDecl& fn : c.funcs)
    {
        walk_block(fn.body.stmts, f, sf);
        for (const ExprPtr& r : fn.reads)
            walk_expr(r.get(), f, sf);
    }
    if (c.root)
        walk_element(*c.root, f, sf);
}

void each_element(const Element& el, const Element* parent,
                  const std::function<void(const Element&, const Element*)>& f)
{
    f(el, parent);
    for (const ElementPtr& c : el.children)
        if (c)
            each_element(*c, &el, f);
}

void each_handler_body(const Component& c, const std::function<void(const Body&)>& f)
{
    for (const FuncDecl& fn : c.funcs)
        f(fn.body);
    if (!c.root)
        return;
    each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
        for (const Handler& h : el.handlers)
            if (!h.synthesized)
                f(h.body);
    });
}

// The last line a subtree touches, for `disable-next-line`: the directive
// covers the whole construct that follows it, an `if` whose condition wraps
// onto the next line included (dilc review pass 2, 2026-10-18).
int max_line_block(const Block& b);

int max_line_expr(const Expr* e)
{
    if (!e)
        return 0;
    int m = e->loc.line;
    for (const ExprPtr& a : e->a)
        m = std::max(m, max_line_expr(a.get()));
    m = std::max(m, max_line_expr(e->object.get()));
    for (const InterpPart& p : e->parts)
        m = std::max(m, max_line_expr(p.expr.get()));
    if (e->block)
        m = std::max(m, max_line_block(e->block->stmts));
    return m;
}

int max_line_stmt(const Stmt& s)
{
    int m = s.loc.line;
    m = std::max(m, max_line_expr(s.target.get()));
    m = std::max(m, max_line_expr(s.value.get()));
    m = std::max(m, max_line_expr(s.end.get()));
    m = std::max(m, max_line_block(s.body));
    m = std::max(m, max_line_block(s.else_body));
    return m;
}

int max_line_block(const Block& b)
{
    int m = 0;
    for (const StmtPtr& s : b)
        if (s)
            m = std::max(m, max_line_stmt(*s));
    return m;
}

int max_line_element(const Element& el)
{
    int m = el.loc.line;
    for (const Assignment& a : el.props)
        m = std::max(m, std::max(a.loc.line, max_line_expr(a.value.get())));
    for (const Assignment& a : el.material)
        m = std::max(m, std::max(a.loc.line, max_line_expr(a.value.get())));
    for (const Handler& h : el.handlers)
        m = std::max(m, std::max(h.loc.line, max_line_block(h.body.stmts)));
    for (const StateDecl& st : el.states)
    {
        m = std::max(m, max_line_expr(st.when.get()));
        for (const StateChange& c : st.changes)
            m = std::max(m, max_line_expr(c.value.get()));
    }
    for (const PropDecl& p : el.block_props)
        m = std::max(m, std::max(p.loc.line, max_line_expr(p.init.get())));
    m = std::max(m, max_line_expr(el.repeat_from.get()));
    m = std::max(m, max_line_expr(el.repeat_to.get()));
    m = std::max(m, max_line_expr(el.repeat_model.get()));
    m = std::max(m, max_line_expr(el.repeat_cond.get()));
    m = std::max(m, max_line_expr(el.repeat_active.get()));
    for (const ElementPtr& c : el.children)
        if (c)
            m = std::max(m, max_line_element(*c));
    return m;
}

const Assignment* assignment(const Element& el, const char* name)
{
    for (const Assignment& a : el.props)
        if (a.name == name)
            return &a;
    return nullptr;
}

bool is_literal(const Expr& e)
{
    return e.kind == ExprKind::Number || e.kind == ExprKind::StringLit || e.kind == ExprKind::BoolLit;
}

// Arithmetic of number literals and nothing else, with at least one operator.
bool literal_arith(const Expr& e, int* ops)
{
    if (e.kind == ExprKind::Number)
        return e.unit == Unit::None || e.unit == Unit::Dp;
    if (e.kind == ExprKind::Unary && e.a.size() == 1 && (e.op == "-" || e.op == "+"))
        return literal_arith(*e.a[0], ops);
    if (e.kind == ExprKind::Binary && e.a.size() == 2 &&
        (e.op == "+" || e.op == "-" || e.op == "*" || e.op == "/"))
    {
        ++*ops;
        return literal_arith(*e.a[0], ops) && literal_arith(*e.a[1], ops);
    }
    return false;
}

bool same_place(const Expr& a, const Expr& b)
{
    if (a.kind != b.kind || a.text != b.text || a.ref != b.ref || a.prop_index != b.prop_index ||
        a.ref_elem != b.ref_elem || a.local != b.local || a.global != b.global)
        return false;
    if (a.kind != ExprKind::Ident && a.kind != ExprKind::Member)
        return false;
    if ((a.object == nullptr) != (b.object == nullptr) || a.a.size() != b.a.size())
        return false;
    if (a.object && !same_place(*a.object, *b.object))
        return false;
    for (size_t i = 0; i < a.a.size(); ++i)
        if (!a.a[i] || !b.a[i] || !same_place(*a.a[i], *b.a[i]))
            return false;
    return true;
}

bool has_letters(const std::string& s)
{
    for (const char c : s)
        if (std::isalpha((unsigned char)c))
            return true;
    return false;
}

//-----------------------------------------------------------------------------
// The linter
//-----------------------------------------------------------------------------

class Linter
{
public:
    Linter(const File& f, const std::string& path, const std::string& src, const LintConfig& cfg)
        : f_(f), path_(path), src_(src), cfg_(cfg) {}

    std::vector<LintFinding> run()
    {
        lex_source();
        for (Directive& d : dirs_)
            if (d.next)
                expand_next_line(d);
        gather_uses();
        for (const Component& c : f_.components)
        {
            if (c.imported)
                continue;
            comp_ = &c;
            unused(c);
            suspicious(c);
            performance(c);
            a11y(c);
        }
        unused_imports();
        unused_decls();

        std::vector<LintFinding> kept;
        for (LintFinding& x : out_)
            if (!suppressed(x))
                kept.push_back(std::move(x));
        std::stable_sort(kept.begin(), kept.end(), [](const LintFinding& a, const LintFinding& b) {
            return a.loc.line != b.loc.line ? a.loc.line < b.loc.line : a.loc.col < b.loc.col;
        });
        return kept;
    }

private:
    void say(const char* rule, Loc loc, const std::string& msg)
    {
        const LintLevel lv = cfg_.level_of(rule);
        if (lv == LintLevel::Off)
            return;
        // What another file wrote is said where that file is linted: the walk
        // of a component goes through what it is based on, and a shipped
        // control's own `!=` between two reals was said at the line of every
        // component based on it, in a file that has no such line (controls
        // review 2026-11-15).
        if (loc.file != 0)
            return;
        // Sema copies some subtrees -- a Component's body into each Loader
        // that shows it -- so the same line can be walked twice: one finding.
        // Keyed on the file too: a base file's line must not hide one of this
        // file's (dilc review 2026-10-19). The message stays in the key, so
        // two parameters shadowing at one function's line are both said.
        if (!seen_.insert(std::make_tuple(loc.file, loc.line, loc.col, std::string(rule), msg)).second)
            return;
        LintFinding x;
        x.loc     = loc;
        x.rule    = rule;
        x.message = msg;
        x.level   = lv;
        out_.push_back(std::move(x));
    }

    //-- what the source says, token by token --------------------------------

    void lex_source()
    {
        Diags d("<lint>");
        toks_ = lex(src_, d, false, true);
        for (const Token& t : toks_)
        {
            if (t.kind == Tok::Ident)
                ++ident_count_[t.text];
            else if (t.kind == Tok::String || t.kind == Tok::Raw)
                count_words(t.text);
            else if (t.kind == Tok::Comment)
                read_directive(t);
        }
    }

    // A name read inside a string's `{ }` or a native block counts as a use.
    void count_words(const std::string& s)
    {
        size_t i = 0;
        while (i < s.size())
        {
            if (std::isalpha((unsigned char)s[i]) || s[i] == '_')
            {
                const size_t b = i;
                while (i < s.size() && (std::isalnum((unsigned char)s[i]) || s[i] == '_'))
                    ++i;
                ++word_count_[s.substr(b, i - b)];
            }
            else
                ++i;
        }
    }

    int mentions(const std::string& name) const
    {
        int  n  = 0;
        auto it = ident_count_.find(name);
        if (it != ident_count_.end())
            n += it->second;
        auto w = word_count_.find(name);
        if (w != word_count_.end())
            n += w->second;
        return n;
    }

    struct Directive
    {
        int                   line     = 0;   // 0: the whole file
        int                   end_line = 0;   // ...through this line, inclusive
        // disable-next-line: run() widens end_line to the construct that
        // follows, so an `if` whose condition wraps onto the next line is
        // still covered (dilc review pass 2, 2026-10-18).
        bool                  next = false;
        // ...and when that construct is an element, only the element's own
        // lines -- its header, assignments, handlers -- not its children's
        // (dilc review 2026-10-19 T-19). Empty: line..end_line.
        std::vector<std::pair<int, int>> ranges;
        std::set<std::string> rules;      // empty: every rule
    };

    void read_directive(const Token& t)
    {
        const size_t at = t.text.find("dil-lint:");
        if (at == std::string::npos)
            return;
        std::istringstream in(t.text.substr(at + 9));
        std::string        verb;
        in >> verb;
        Directive d;
        if (verb == "disable-next-line")
        {
            d.line = t.loc.line + 1;
            d.next = true;
        }
        else if (verb == "disable")
            d.line = t.loc.line;
        else if (verb == "disable-file")
            d.line = 0;
        else
            return;
        d.end_line = d.line;
        std::string rest;
        std::getline(in, rest);
        // What follows `--`, `;` or `:` is the reason, not more rules:
        // `disable font-size-dp -- the design asks for it` (dilc review
        // 2026-10-19 T-18).
        for (const char* stop : { "--", ";", ":" })
        {
            const size_t cut = rest.find(stop);
            if (cut != std::string::npos)
                rest.erase(cut);
        }
        std::string one;
        for (char c : rest + ",")
        {
            if (c == ',' || c == ' ' || c == '\t' || c == '*' || c == '/')
            {
                // An unknown name stays in the set: it suppresses nothing. It
                // used to be dropped, and a lone misspelling left the set
                // empty, which means "every rule" -- a typo silently disabled
                // the whole linter at that scope (dilc review 2026-10-18).
                if (!one.empty())
                {
                    if (!find_rule(one))
                        say("unknown-suppression", t.loc,
                            "no lint rule is called '" + one + "'; this comment suppresses nothing");
                    d.rules.insert(one);
                }
                one.clear();
            }
            else
                one.push_back(c);
        }
        dirs_.push_back(d);
    }

    bool suppressed(const LintFinding& x) const
    {
        for (const Directive& d : dirs_)
        {
            if (!d.rules.empty() && !d.rules.count(x.rule))
                continue;
            if (d.line == 0)
                return true;
            if (x.loc.file != 0)
                continue;   // a line of another file: no comment of this one covers it
            if (d.ranges.empty())
            {
                if (x.loc.line >= d.line && x.loc.line <= d.end_line)
                    return true;
                continue;
            }
            for (const auto& r : d.ranges)
                if (x.loc.line >= r.first && x.loc.line <= r.second)
                    return true;
        }
        return false;
    }

    // An element's own lines: where it starts, and each assignment, handler,
    // state and block property it writes -- not its children.
    static std::vector<std::pair<int, int>> own_lines(const Element& el)
    {
        std::vector<std::pair<int, int>> r;
        r.push_back({ el.loc.line, el.loc.line });
        for (const Assignment& a : el.props)
            r.push_back({ a.loc.line, std::max(a.loc.line, max_line_expr(a.value.get())) });
        for (const Assignment& a : el.material)
            r.push_back({ a.loc.line, std::max(a.loc.line, max_line_expr(a.value.get())) });
        for (const Handler& h : el.handlers)
            if (!h.synthesized)
                r.push_back({ h.loc.line, std::max(h.loc.line, max_line_block(h.body.stmts)) });
        for (const StateDecl& st : el.states)
        {
            const int w = max_line_expr(st.when.get());
            if (w > 0)
                r.push_back({ w, w });
            for (const StateChange& c : st.changes)
            {
                const int v = max_line_expr(c.value.get());
                if (v > 0)
                    r.push_back({ v, v });
            }
        }
        for (const PropDecl& p : el.block_props)
            r.push_back({ p.loc.line, std::max(p.loc.line, max_line_expr(p.init.get())) });
        for (const Expr* e : { el.repeat_from.get(), el.repeat_to.get(), el.repeat_model.get(),
                               el.repeat_cond.get(), el.repeat_active.get() })
            if (e && e->loc.file == 0 && e->loc.line > 0)
                r.push_back({ e->loc.line, std::max(e->loc.line, max_line_expr(e)) });
        return r;
    }

    // disable-next-line covers the construct that starts on the next line: the
    // first declaration, statement, assignment, handler or element at or after
    // it, through the last line that construct touches. Nothing found keeps
    // the plain next line (dilc review pass 2, 2026-10-18).
    void expand_next_line(Directive& d) const
    {
        int            best_start = 0, best_end = 0;
        const Element* best_el    = nullptr;
        const auto offer = [&](const Loc& at, int end, const Element* el = nullptr) {
            // An imported base's nodes count their lines in the base's file:
            // not this directive's.
            if (at.file != 0 || at.line < d.line)
                return;
            if (best_start == 0 || at.line < best_start)
            {
                best_start = at.line;
                best_end   = std::max(at.line, end);
                best_el    = el;
            }
        };
        const ExprFn noop = [](const Expr&) {};
        const StmtFn sf   = [&](const Stmt& s) { offer(s.loc, max_line_stmt(s)); };
        for (const Component& c : f_.components)
        {
            if (c.imported)
                continue;
            for (const PropDecl& p : c.props)
            {
                if (p.from_base)
                    continue;
                offer(p.loc, std::max(max_line_expr(p.init.get()), max_line_expr(p.twoway.get())));
                walk_expr(p.init.get(), noop, &sf);
                walk_expr(p.twoway.get(), noop, &sf);
            }
            for (const FuncDecl& fn : c.funcs)
            {
                offer(fn.loc, max_line_block(fn.body.stmts));
                walk_block(fn.body.stmts, noop, &sf);
            }
            for (const CallbackDecl& cb : c.callbacks)
                offer(cb.loc, cb.loc.line);
            if (c.root)
                each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
                    if (el.from_base)
                        return;
                    offer(el.loc, max_line_element(el), &el);
                    for (const Assignment& a : el.props)
                    {
                        offer(a.loc, max_line_expr(a.value.get()));
                        walk_expr(a.value.get(), noop, &sf);
                    }
                    for (const Handler& h : el.handlers)
                    {
                        offer(h.loc, max_line_block(h.body.stmts));
                        walk_block(h.body.stmts, noop, &sf);
                    }
                    for (const PropDecl& p : el.block_props)
                        offer(p.loc, max_line_expr(p.init.get()));
                });
        }
        if (best_start > 0)
            d.end_line = std::max(d.line, best_end);
        if (best_el)
        {
            // The plain next line stays covered, whatever starts there.
            d.ranges = own_lines(*best_el);
            d.ranges.push_back({ d.line, d.line });
        }
    }

    //-- who uses what ------------------------------------------------------

    void gather_uses()
    {
        for (const Component& c : f_.components)
        {
            if (c.root)
                each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
                    if (el.instance_of)
                        instantiated_.insert(el.instance_of);
                    for (const Handler& h : el.handlers)
                    {
                        if (h.prop)
                            watched_.insert(h.prop);
                        if (h.inst_prop)
                            watched_.insert(h.inst_prop);
                        if (h.func_of)
                            called_.insert(h.func_of);
                        if (!h.native.empty())
                            count_words(h.native);
                    }
                });
            for (const FuncDecl& fn : c.funcs)
                if (!fn.native.empty())
                    count_words(fn.native);

            walk_component(c, [&](const Expr& e) {
                if (e.ref == Ref::Prop && e.prop_index >= 0 && (size_t)e.prop_index < c.props.size())
                    read_.insert(&c.props[(size_t)e.prop_index]);
                if (e.ref_elem && e.ref_elem->instance_of)
                    inst_read_.insert({ e.ref_elem->instance_of, e.text });
                if (e.func)
                    called_.insert(e.func);
                if (e.callee == Callee::Callback)
                    emitted_.insert({ &c, e.text });
                if (e.callee == Callee::Callback && e.ref_elem && e.ref_elem->instance_of)
                    emitted_.insert({ e.ref_elem->instance_of, e.text });
                if (e.type.kind == TypeKind::Handle && e.type.comp)
                    instantiated_.insert(e.type.comp);
            });
        }
    }

    //-- unused ---------------------------------------------------------------

    void unused(const Component& c)
    {
        // Locals: a `let` whose index no expression reads.
        each_handler_body(c, [&](const Body& b) {
            std::set<int> read;
            const ExprFn  f = [&](const Expr& e) {
                if (e.ref == Ref::Local)
                    read.insert(e.local);
            };
            walk_block(b.stmts, f, nullptr);
            const StmtFn sf = [&](const Stmt& s) {
                if (s.kind == StmtKind::Let && s.local >= 0 && !read.count(s.local) &&
                    (size_t)s.local < b.locals.size() && s.name.compare(0, 1, "_") != 0)
                    say("unused-local", s.loc, "'" + s.name + "' is given a value and never read");
            };
            walk_block(b.stmts, [](const Expr&) {}, &sf);
        });

        // The rest only for a component this file instantiates: anything else
        // may be read from C++ or from another file.
        if (!instantiated_.count(&c) || c.base == "TestCase")
            return;

        for (const PropDecl& p : c.props)
        {
            // One declared on a child element and lowered onto the component
            // (`property bool massEdit` inside a ListView) is read through that
            // element, which a Ref::Prop does not show: left alone.
            if (p.scope_elem)
                continue;
            if (p.is_alias || p.is_default || p.is_state || p.hidden || p.from_base || p.persist ||
                !p.bind_native.empty() || p.name.compare(0, 4, "dil_") == 0)
                continue;
            if (read_.count(&p) || watched_.count(&p) || inst_read_.count({ &c, p.name }))
                continue;
            if (word_count_.count(p.name))
                continue;   // named in a string's hole or in C++
            say("unused-property", p.loc,
                "property '" + p.name + "' of " + c.name + " is never read");
        }
        // A base's functions and signals are the base's: said in its own file,
        // never here at its line numbers (dilc review 2026-10-19 T-4).
        for (const FuncDecl& fn : c.funcs)
        {
            if (fn.from_base || fn.loc.file != 0 || called_.count(&fn) || fn.replaceable || fn.scope_elem ||
                word_count_.count(fn.name))
                continue;
            say("unused-function", fn.loc, "function '" + fn.name + "' of " + c.name + " is never called");
        }
        for (const CallbackDecl& cb : c.callbacks)
        {
            if (cb.from_base || cb.loc.file != 0 || emitted_.count({ &c, cb.name }) || cb.own_handled ||
                word_count_.count(cb.name))
                continue;
            say("unused-signal", cb.loc, "signal '" + cb.name + "' of " + c.name + " is never emitted");
        }
    }

    void unused_decls()
    {
        for (const Component& c : f_.components)
        {
            if (c.imported || !c.root)
                continue;
            each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
                if (!el.id.empty() && !el.made_id && !el.from_base && mentions(el.id) <= 1)
                    say("unused-id", el.loc, "id '" + el.id + "' is never referred to");
            });
        }
        for (const StructDecl& s : f_.structs)
        {
            if (s.imported || s.builtin)
                continue;
            for (const FieldDecl& fd : s.fields)
                if (mentions(fd.name) <= 1)
                    say("unused-field", fd.loc, "field '" + fd.name + "' of " + s.name + " is never read");
        }
        for (const EnumDecl& en : f_.enums)
        {
            if (en.imported)
                continue;
            for (const EnumItem& it : en.items)
                if (mentions(it.name) <= 1)
                    say("unused-enum-value", it.loc, en.name + "." + it.name + " is never named");
        }
    }

    // An import whose file declares nothing this file names.
    void unused_imports()
    {
        // Read off the source: the loader merges what an import brings and
        // keeps no list of the imports themselves.
        std::vector<ImportDecl> imports;
        for (size_t i = 0; i + 1 < toks_.size(); ++i)
            if (toks_[i].kind == Tok::Ident && toks_[i].text == "import" && toks_[i + 1].kind == Tok::String &&
                (i == 0 || toks_[i - 1].loc.line < toks_[i].loc.line))
                imports.push_back({ toks_[i].loc, toks_[i + 1].text });

        // The path came from the command line, in the process's code page
        // (UTF-8 under dilc.manifest): fs::path, not u8path (T-14).
        const fs::path here = fs::path(path_).parent_path();
        for (const ImportDecl& im : imports)
        {
            std::vector<fs::path> files;
            std::error_code       ec;
            fs::path              p = here / fs::u8path(im.path);
            if (fs::is_directory(p, ec))
            {
                for (const auto& de : fs::directory_iterator(p, ec))
                    if (de.path().extension() == ".dil")
                        files.push_back(de.path());
            }
            else if (fs::exists(p, ec))
                files.push_back(p);
            else if (fs::exists(fs::path(p).concat(".dil"), ec))
                files.push_back(fs::path(p).concat(".dil"));
            if (files.empty())
                continue;   // not found here: sema has said what it had to

            bool used = false;
            for (const fs::path& fp : files)
            {
                std::string text;
                if (!read_file(fp, text))
                {
                    used = true;
                    break;
                }
                for (const std::string& n : declared_names(text))
                    if (ident_count_.count(n))
                    {
                        used = true;
                        break;
                    }
                if (used)
                    break;
            }
            if (!used)
                say("unused-import", im.loc, "nothing from '" + im.path + "' is used here");
        }
    }

    // The names a file declares at its top level: components, structs, enums,
    // globals and native declarations.
    static std::vector<std::string> declared_names(const std::string& text)
    {
        Diags                    d("<lint>");
        const std::vector<Token> t = lex(text, d);
        std::vector<std::string> out;
        int                      depth = 0;
        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i].kind == Tok::Punct && (t[i].text == "{" || t[i].text == "[" || t[i].text == "("))
                ++depth;
            else if (t[i].kind == Tok::Punct && (t[i].text == "}" || t[i].text == "]" || t[i].text == ")"))
                --depth;
            if (depth != 0 || t[i].kind != Tok::Ident)
                continue;
            static const std::set<std::string> kw = { "struct", "enum", "global", "type", "object",
                                                      "element" };
            if (kw.count(t[i].text) && i + 1 < t.size() && t[i + 1].kind == Tok::Ident)
                out.push_back(t[i + 1].text);
            else if (i + 2 < t.size() && t[i + 1].kind == Tok::Punct && t[i + 1].text == ":" &&
                     t[i + 2].kind == Tok::Ident)
                out.push_back(t[i].text);   // `Card : Rectangle {`
            else if (i + 1 < t.size() && t[i + 1].kind == Tok::Punct && t[i + 1].text == "{" &&
                     std::isupper((unsigned char)t[i].text[0]))
                out.push_back(t[i].text);   // `Card {`
        }
        return out;
    }

    //-- suspicious -----------------------------------------------------------

    void suspicious(const Component& c)
    {
        std::set<std::string> names;
        for (const PropDecl& p : c.props)
            if (!p.from_base && !p.hidden)
                names.insert(p.name);
        if (c.root)
            each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
                if (!el.id.empty())
                    names.insert(el.id);
            });

        const StmtFn sf = [&](const Stmt& s) {
            // What an assignment writes is resolved on the statement, not on its
            // target expression: compared through that.
            if (s.kind == StmtKind::Assign && s.op == "=" && s.value && s.path.empty())
            {
                const Expr& v    = *s.value;
                bool        same = false;
                if (s.tgt == Target::Prop && s.prop && v.ref == Ref::Prop && v.prop_index >= 0 &&
                    (size_t)v.prop_index < c.props.size() && &c.props[(size_t)v.prop_index] == s.prop)
                    same = true;
                else if (s.tgt == Target::Local && v.ref == Ref::Local && v.local == s.local)
                    same = true;
                else if (s.target && same_place(*s.target, v))
                    same = true;
                if (same)
                    say("self-assign", s.loc, "this gives something its own value");
            }
            if ((s.kind == StmtKind::If || s.kind == StmtKind::While) && s.value &&
                constant_condition(*s.value))
                say("constant-condition", s.value->loc,
                    std::string("this condition is always ") +
                        (s.value->kind == ExprKind::BoolLit ? (s.value->bval ? "true" : "false")
                                                            : "the same"));
            if (s.kind == StmtKind::Let && names.count(s.name))
                say("shadowing", s.loc, "'" + s.name + "' hides the property or id of the same name");
        };
        const ExprFn ef = [&](const Expr& e) {
            if (e.kind == ExprKind::Ternary && !e.a.empty() && e.a[0] && constant_condition(*e.a[0]))
                say("constant-condition", e.a[0]->loc, "this `?:` always takes the same side");
            if (e.kind == ExprKind::Binary && (e.op == "==" || e.op == "!=") && e.a.size() == 2 &&
                e.a[0] && e.a[1] && e.a[0]->type.kind == TypeKind::Real &&
                e.a[1]->type.kind == TypeKind::Real && !is_literal(*e.a[0]) && !is_literal(*e.a[1]))
                say("real-equality", e.loc,
                    "comparing two reals with '" + e.op + "': a value worked out may miss by a little; "
                    "compare with a tolerance, Math.abs(a - b) < 0.001");
        };
        walk_component(c, ef, &sf);

        for (const FuncDecl& fn : c.funcs)
            for (const Param& p : fn.params)
                if (names.count(p.name))
                    say("shadowing", fn.loc,
                        "parameter '" + p.name + "' of " + fn.name + " hides the property or id of the same name");

        auto constant_binding = [&](const Expr* v, Loc loc, const std::string& name) {
            int ops = 0;
            if (v && literal_arith(*v, &ops) && ops > 0)
                say("constant-binding", loc,
                    "'" + name + "' is arithmetic of literals; write the number it comes to");
        };
        for (const PropDecl& p : c.props)
            constant_binding(p.init.get(), p.loc, p.name);

        if (!c.root)
            return;
        each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
            // What a base wrote is the base's: said once where it is written,
            // not again for every derived component, and never at another
            // file's line numbers -- the unused-id/props precedent (dilc
            // review pass 2, 2026-10-18).
            // ...save what the user wrote on a derived root, whose root is
            // the base's (dilc review 2026-10-19).
            if (el.from_base && !el.derived_root)
                return;
            for (const Assignment& a : el.props)
                if (!el.from_base || a.from_derived)
                    constant_binding(a.value.get(), a.loc, a.name);
            for (const Handler& h : el.handlers)
                if ((!el.from_base || h.from_derived) &&
                    h.body.stmts.empty() && !h.is_native && h.kind != HandlerKind::FuncOverride &&
                    h.kind != HandlerKind::BackPressed && h.kind != HandlerKind::AppClosing)
                    say("empty-handler", h.loc,
                        "'" + h.name + "' does nothing; if it is there to take the event from what is "
                        "under it (an overlay), `// dil-lint: disable empty-handler` on its line says so");
        });
    }

    static bool constant_condition(const Expr& e)
    {
        if (e.kind == ExprKind::BoolLit)
            return true;
        if (e.kind == ExprKind::Binary && e.a.size() == 2 && e.a[0] && e.a[1] && is_literal(*e.a[0]) &&
            is_literal(*e.a[1]) &&
            (e.op == "==" || e.op == "!=" || e.op == "<" || e.op == ">" || e.op == "<=" || e.op == ">="))
            return true;
        return false;
    }

    //-- performance -----------------------------------------------------------

    void performance(const Component& c)
    {
        if (c.passes > 2)
            say("layout-passes", c.loc,
                c.name + " needs " + std::to_string(c.passes) +
                    " layout passes a frame; a binding that reads a size which depends on what it "
                    "sizes costs one more each time (see the inspector's slot levels)");
        if (!c.root)
            return;
        each_element(*c.root, nullptr, [&](const Element& el, const Element*) {
            if (el.from_base)
                return;   // the base's, said where it is written
            const std::string kind = el.spelled.empty() ? el.kind : el.spelled;
            if (kind == "ListView" || kind == "GridView")
            {
                // The model is the delegate's: sema makes the delegate a repeated
                // block inside the view, and the model that block's.
                const Expr*       model = nullptr;
                const Assignment* m     = assignment(el, "model");
                if (m && m->value)
                    model = m->value.get();
                for (const ElementPtr& ch : el.children)
                    if (!model && ch && ch->repeat && ch->repeat_model)
                        model = ch->repeat_model.get();
                if (model && (model->type.kind == TypeKind::Model || model->type.kind == TypeKind::List) &&
                    !assignment(el, "reuseItems"))
                    say("listview-no-reuse", el.loc,
                        "this " + kind + " makes a new delegate for every row that scrolls in; "
                        "`reuseItems: true` keeps a few and hands them the next rows");
            }
            // Every copy exists, shown or not. Right for an overlay or an
            // editor's pieces -- each must be there -- so the advice says how to
            // keep it (dilc review 2026-10-19).
            static const char* kKeep =
                "; if every copy must exist (an overlay, an editor's pieces), "
                "`// dil-lint: disable-next-line repeat-over-model` keeps it";
            if (el.repeat && el.repeat_model && el.repeat_model->type.kind == TypeKind::Model && !el.in_view)
                say("repeat-over-model", el.loc,
                    std::string("a repeated block makes a copy for every row of a model, shown or not; "
                                "a ListView makes only the rows on screen") + kKeep);
            // ...and over a list that is not written out, when the block IS the
            // scrolling page: the ScrollView's or Flickable's vertical content.
            // A list has no size the compiler can see, so a block that is one
            // part of a page, or that lays out across (a row of chips, a menu,
            // a grid of swatches), is left alone (dilc review 2026-10-19 T-5).
            else if (el.repeat && el.repeat_model && el.repeat_model->type.kind == TypeKind::List &&
                     el.repeat_model->kind != ExprKind::ListLit && !el.in_view && is_scrolling_page(el))
                say("repeat-over-model", el.loc,
                    std::string("this repeated block is the whole of a scrolling page: it makes a copy for every "
                                "row of the list, on screen or not; a ListView over the same list makes only "
                                "the rows in view") + kKeep);
            if (el.kind == "Image" && el.image_w > 0 && el.image_h > 0)
            {
                const double w = literal_size(el, "width"), h = literal_size(el, "height");
                // Four device pixels to a dp is past every phone's density.
                if ((w > 0 && el.image_w > 4 * w) || (h > 0 && el.image_h > 4 * h))
                    say("image-oversized", el.loc,
                        "'" + el.image_path + "' is " + std::to_string(el.image_w) + " x " +
                            std::to_string(el.image_h) + " px for a box of " +
                            (w > 0 ? std::to_string((int)w) : std::string("?")) + " x " +
                            (h > 0 ? std::to_string((int)h) : std::string("?")) +
                            " dp; give it `sourceSize`, or ship a smaller picture");
            }
        });
    }

    static std::string kind_name(const Element& e)
    {
        if (!e.spelled.empty())
            return e.spelled;
        return e.instance_of ? e.instance_of->name : e.kind;
    }

    static bool is_scroller(const Element& e)
    {
        const std::string k = kind_name(e);
        return k == "ScrollView" || k == "Flickable";
    }

    // The block is the scroll view's content, laid out down the page: the one
    // thing in the vertical container (Column, ColumnLayout, VerticalLayout)
    // that is the ScrollView's or Flickable's own child. Never under a
    // HorizontalLayout / Row / Flow / Grid / Menu, never one section among
    // others of a page, and never a Flickable's own children, which it places
    // by their x and y (a canvas of nodes, a PDF's visible pages).
    static bool is_scrolling_page(const Element& el)
    {
        const Element* p = el.parent;
        if (!p)
            return false;
        const std::string k = kind_name(*p);
        if (k != "Column" && k != "ColumnLayout" && k != "VerticalLayout")
            return false;
        if (!p->parent || !is_scroller(*p->parent))
            return false;
        for (const ElementPtr& ch : p->children)
            if (ch && ch.get() != &el)
                return false;
        return true;
    }

    static double literal_size(const Element& el, const char* name)
    {
        const Assignment* a = assignment(el, name);
        if (!a || !a->value || a->value->kind != ExprKind::Number)
            return 0;
        if (a->value->unit != Unit::None && a->value->unit != Unit::Dp)
            return 0;
        return a->value->num;
    }

    //-- accessibility and i18n -------------------------------------------------

    void a11y(const Component& c)
    {
        if (!c.root)
            return;
        static const std::set<std::string> kNamed = { "Button", "ToolButton", "RoundButton", "DelayButton",
                                                       "ItemDelegate", "TabButton", "MenuItem" };
        static const std::set<std::string> kText = { "text", "title", "placeholderText", "ToolTip.text",
                                                      "label", "subtitle" };
        each_element(*c.root, nullptr, [&](const Element& el, const Element* parent) {
            if (el.from_base)
                return;   // the base's, said where it is written
            // stripped_accessible covers Accessible.* the loader stripped when
            // the app does not ask for accessibility (dilc review 2026-10-18).
            const bool named = el.has_accessible || el.stripped_accessible ||
                               assignment(el, "Accessible.name") != nullptr;
            if (el.instance_of && kNamed.count(el.instance_of->name) && !named)
            {
                const Assignment* t = assignment(el, "text");
                const bool        empty =
                    !t || !t->value || (t->value->kind == ExprKind::StringLit && t->value->text.empty());
                if (empty)
                    say("a11y-no-name", el.loc,
                        "this " + el.instance_of->name + " has no text, so a screen reader has nothing "
                        "to call it; give it `Accessible.name`");
            }
            // A control that says its value and nothing of what the value is
            // (controls audit 2027-01-01g): "60", not "Volume, 60".
            static const std::set<std::string> kValued = { "Slider", "Dial", "Tumbler", "SpinBox" };
            if (el.instance_of && kValued.count(el.instance_of->name) && !named)
                say("a11y-no-name", el.loc,
                    "this " + el.instance_of->name + " tells a screen reader its value and not what the "
                    "value is of; give it `Accessible.name`");
            if ((el.kind == "MouseArea" || el.kind == "TapHandler") && parent && !parent->instance_of &&
                !parent->has_accessible && !parent->stripped_accessible &&
                !assignment(*parent, "Accessible.name"))
            {
                bool taps = false;
                for (const Handler& h : el.handlers)
                    taps = taps || h.name == "onClicked" || h.name == "onTapped" || h.name == "onPressed";
                if (taps)
                    say("a11y-no-name", el.loc,
                        "a tap target that a screen reader cannot name; give the " +
                            (parent->spelled.empty() ? parent->kind : parent->spelled) +
                            " it is in `Accessible.role` and `Accessible.name`");
            }
            for (const Assignment& a : el.props)
            {
                if ((a.name == "font.pixelSize" || a.name == "pixelSize" || a.name == "fontSize") && a.value &&
                    a.value->kind == ExprKind::Number && (a.value->unit == Unit::None || a.value->unit == Unit::Dp))
                {
                    char num[32];
                    std::snprintf(num, sizeof(num), "%g", a.value->num);
                    say("font-size-dp", a.loc,
                        "'" + a.name + ": " + num + "' stays the same size whatever text size the person "
                        "chose; " + num + "sp follows it");
                }
                if (kText.count(a.name) && a.value &&
                    ((a.value->kind == ExprKind::StringLit && has_letters(a.value->text)) ||
                     (a.value->kind == ExprKind::Interp && interp_has_letters(*a.value))))
                    say("i18n-untranslated", a.loc,
                        "'" + a.name + "' is text a person reads; pass it through dTr() to translate it");
            }
        });
    }

    static bool interp_has_letters(const Expr& e)
    {
        for (const InterpPart& p : e.parts)
            if (!p.is_expr && has_letters(p.literal))
                return true;
        return false;
    }

    const File&               f_;
    std::string               path_;
    const std::string&        src_;
    const LintConfig&         cfg_;
    const Component*          comp_ = nullptr;
    std::vector<LintFinding>  out_;
    std::set<std::tuple<int, int, int, std::string, std::string>> seen_;   // say()'s de-dup
    std::vector<Token>        toks_;
    std::map<std::string, int> ident_count_, word_count_;
    std::vector<Directive>    dirs_;

    std::set<const Component*>                         instantiated_;
    std::set<const PropDecl*>                          read_, watched_;
    std::set<std::pair<const Component*, std::string>> inst_read_, emitted_;
    std::set<const FuncDecl*>                          called_;
};

} // namespace

LintLevel LintConfig::level_of(const std::string& rule) const
{
    for (auto it = levels.rbegin(); it != levels.rend(); ++it)
        if (it->first == rule)
            return it->second;
    if (const LintRule* r = find_rule(rule))
        return r->level;
    return LintLevel::Off;
}

LintConfig lint_config_for(const std::string& path)
{
    LintConfig      cfg;
    std::error_code ec;
    fs::path        dir = fs::absolute(fs::path(path), ec).parent_path();   // argv's code page (T-14)
    for (int depth = 0; depth < 32 && !dir.empty(); ++depth)
    {
        const fs::path p = dir / ".dillint";
        std::string    text;
        if (fs::exists(p, ec) && read_file(p, text))
        {
            parse_dillint(text, cfg);
            break;
        }
        const fs::path up = dir.parent_path();
        if (up == dir)
            break;
        dir = up;
    }
    return cfg;
}

std::vector<LintFinding> lint_file(const File& file, const std::vector<Info>& infos, const std::string& path,
                                   const std::string& source, const LintConfig& cfg)
{
    (void)infos;
    return Linter(file, path, source, cfg).run();
}

} // namespace dilc
