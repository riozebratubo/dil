// dil::test's selector engine. See dil_test_find.h.

#include "dil/test/dil_test_find.h"

#include "dil/test/dil_test.h"

#include "dil/runtime/dil_a11y.h"

#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <unordered_set>

namespace dil {
namespace test {

namespace {

void report_missing(const std::string& selector)
{
    // Blames this file rather than the test's own line: dil::test's C++
    // checks carry the call site through a macro (DIL_TEST_LOC_), which a
    // plain function such as this has no way to reach. The message still
    // names the selector, which is what a reader needs to fix it.
    detail::fail("no element matches " + quote(selector), detail::Loc{ __FILE__, __LINE__ });
}

// A dil::Text's own text -- the same convention the ported v9/v11/v14
// suites' own `tree()` helpers use.
std::string text_of(const Item* it)
{
    if (const Text* t = dynamic_cast<const Text*>(it))
        return t->text;
    return {};
}

bool role_matches(const AccessibleAttached* a, const std::string& want)
{
    return a && !a->ignored && want == dil::a11y::role_name(a->role);
}

bool name_matches(const AccessibleAttached* a, const std::string& want)
{
    return a && !a->ignored && a->name == want;
}

bool shown(const Item* it)
{
    return it && it->visible && !(it->accessible && it->accessible->ignored);
}

// Depth-first, parents before children, skipping anything invisible or
// Accessible.ignored (and everything under it).
void walk(Item* it, std::vector<Item*>& out, bool self)
{
    if (!shown(it))
        return;
    if (self)
        out.push_back(it);
    if (const std::vector<Item*>* kids = it->child_list())
        for (Item* k : *kids)
            walk(k, out, true);
}

// ---- parsing ---------------------------------------------------------------------

struct Pred
{
    std::string name;
    std::string value;
};

struct Part
{
    char        comb = 0;   // 0 first, '>' child, ' ' descendant
    enum Kind { Any, Type, Id, Role, Name, TextIs } kind = Any;
    std::string word;       // the type, id path, role, name or text
    std::vector<Pred> preds;
    int         nth = -1;
};

bool is_word(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' ||
           c == '.';
}

struct Parser
{
    const std::string& s;
    size_t             i = 0;
    std::string        err;

    explicit Parser(const std::string& src) : s(src) {}

    bool at_end() const { return i >= s.size(); }
    void skip_ws()
    {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t'))
            ++i;
    }
    bool fail(const std::string& m)
    {
        if (err.empty())
            err = m + " at column " + std::to_string(i + 1);
        return false;
    }

    bool quoted(std::string& out)
    {
        if (at_end() || (s[i] != '\'' && s[i] != '"'))
            return fail("expected a quoted string");
        const char q = s[i++];
        out.clear();
        while (i < s.size() && s[i] != q)
        {
            if (s[i] == '\\' && i + 1 < s.size())
                ++i;
            out += s[i++];
        }
        if (at_end())
            return fail("unterminated string");
        ++i;
        return true;
    }

    std::string word()
    {
        const size_t b = i;
        while (i < s.size() && (is_word(s[i]) || s[i] == '/' || s[i] == '-'))
            ++i;
        return s.substr(b, i - b);
    }

    bool value(std::string& out)
    {
        skip_ws();
        if (!at_end() && (s[i] == '\'' || s[i] == '"'))
            return quoted(out);
        const size_t b = i;
        while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ' ')
            ++i;
        out = s.substr(b, i - b);
        if (out.empty())
            return fail("expected a value");
        return true;
    }

    bool tail(Part& p)
    {
        // `{...}` and `:nth(n)`, in either order.
        for (int k = 0; k < 2; ++k)
            if (!tail_one(p))
                return false;
        return true;
    }

    bool tail_one(Part& p)
    {
        if (!at_end() && s[i] == '{')
        {
            ++i;
            for (;;)
            {
                skip_ws();
                Pred pr;
                pr.name = word();
                if (pr.name.empty())
                    return fail("expected a property name");
                skip_ws();
                if (at_end() || s[i] != '=')
                    return fail("expected '=' after '" + pr.name + "'");
                ++i;
                if (!value(pr.value))
                    return false;
                p.preds.push_back(pr);
                skip_ws();
                if (!at_end() && s[i] == ',')
                {
                    ++i;
                    continue;
                }
                if (!at_end() && s[i] == '}')
                {
                    ++i;
                    break;
                }
                return fail("expected ',' or '}'");
            }
        }
        if (s.compare(i, 5, ":nth(") == 0)
        {
            i += 5;
            const size_t b = i;
            while (i < s.size() && s[i] >= '0' && s[i] <= '9')
                ++i;
            if (b == i || at_end() || s[i] != ')')
                return fail("expected ':nth(<number>)'");
            p.nth = atoi(s.substr(b, i - b).c_str());
            ++i;
        }
        return true;
    }

    bool part(Part& p)
    {
        if (at_end())
            return fail("expected a selector part");
        auto prefix = [&](const char* w) {
            const size_t n = strlen(w);
            if (s.compare(i, n, w) == 0)
            {
                i += n;
                return true;
            }
            return false;
        };
        if (s[i] == '#')
        {
            ++i;
            p.kind = Part::Id;
            p.word = word();
            if (p.word.empty())
                return fail("expected an id after '#'");
        }
        else if (s[i] == '*')
        {
            ++i;
            p.kind = Part::Any;
        }
        else if (prefix("role:"))
        {
            p.kind = Part::Role;
            p.word = word();
            if (p.word.empty())
                return fail("expected a role after 'role:'");
        }
        else if (prefix("name:"))
        {
            p.kind = Part::Name;
            if (!quoted(p.word))
                return false;
        }
        else if (prefix("text:"))
        {
            p.kind = Part::TextIs;
            if (!quoted(p.word))
                return false;
        }
        else
        {
            p.kind = Part::Type;
            p.word = word();
            if (p.word.empty())
                return fail(std::string("unexpected '") + s[i] + "'");
        }
        return tail(p);
    }

    bool parse(std::vector<Part>& out)
    {
        skip_ws();
        Part first;
        if (!part(first))
            return false;
        out.push_back(first);
        for (;;)
        {
            const size_t before = i;
            skip_ws();
            if (at_end())
                return true;
            Part p;
            if (s[i] == '>')
            {
                ++i;
                skip_ws();
                p.comb = '>';
            }
            else if (i > before)
                p.comb = ' ';
            else
                return fail(std::string("unexpected '") + s[i] + "'");
            if (!part(p))
                return false;
            out.push_back(p);
        }
    }
};

bool matches(const Part& p, Item* it, Item* by_id, float scale)
{
    switch (p.kind)
    {
    case Part::Any:    break;
    case Part::Type:   if (!has_kind(it, p.word.c_str())) return false; break;
    case Part::Id:     if (it != by_id) return false; break;
    case Part::Role:   if (!role_matches(it->accessible, p.word)) return false; break;
    case Part::Name:   if (!name_matches(it->accessible, p.word)) return false; break;
    case Part::TextIs: if (text_of(it) != p.word) return false; break;
    }
    for (const Pred& pr : p.preds)
    {
        std::string v;
        if (!read_prop(it, pr.name, v, scale) || v != pr.value)
            return false;
    }
    return true;
}

bool find_prop_in(const ItemPropInfo* props, int n, const Item* it, const std::string& name,
                  std::string& out, float scale)
{
    for (int k = 0; k < n; ++k)
        if (props[k].name && name == props[k].name && props[k].get)
        {
            Value v = props[k].get(it);
            if (props[k].length && scale > 0.0f)
            {
                if (v.type == ValueType::Real)
                    v.r /= scale;
                else if (v.type == ValueType::Int)
                    v = Value((float)v.i / scale);
            }
            out = value_text(v);
            return true;
        }
    return false;
}

} // namespace

bool read_prop(const Item* it, const std::string& name, std::string& out, float scale)
{
    if (!it)
        return false;
    if (Component* c = component_of(it))
        if (const TypeInfo* ti = c->type_info())
            if (const PropInfo* pi = ti->find_prop(name.c_str()))
                if (pi->get)
                {
                    out = value_text(pi->get(c));
                    return true;
                }
    if (const std::vector<const char*>* kinds = kinds_of(it))
        for (const char* k : *kinds)
        {
            int n = 0;
            const ItemPropInfo* props = element_props(k, n);
            if (props && find_prop_in(props, n, it, name, out, scale))
                return true;
        }
    int n = 0;
    const ItemPropInfo* common = common_props(n);
    if (common && find_prop_in(common, n, it, name, out, scale))
        return true;
    if (name == "text")
        if (const Text* t = dynamic_cast<const Text*>(it))
        {
            out = t->text;
            return true;
        }
    return false;
}

bool Found::visible() const
{
    if (!item_)
    {
        report_missing(selector_);
        return false;
    }
    return item_->visible;
}

bool Found::enabled() const
{
    if (!item_)
    {
        report_missing(selector_);
        return false;
    }
    return item_->enabled;
}

Rect Found::rect() const
{
    if (!item_)
    {
        report_missing(selector_);
        return Rect{};
    }
    return item_->frame;
}

std::string Found::text() const
{
    if (!item_)
    {
        report_missing(selector_);
        return {};
    }
    if (dynamic_cast<const Text*>(item_))
        return text_of(item_);
    std::string v;   // a control built on a Text: its `text` property
    read_prop(item_, "text", v);
    return v;
}

std::string Found::prop(const std::string& name) const
{
    if (!item_)
    {
        report_missing(selector_);
        return {};
    }
    std::string v;
    read_prop(item_, name, v);
    return v;
}

Component* find_component(Component& comp, const std::string& id_path)
{
    Component* at = &comp;
    size_t     b  = 0;
    while (at)
    {
        const size_t e = id_path.find('/', b);
        const std::string id = id_path.substr(b, e == std::string::npos ? std::string::npos : e - b);
        const TypeInfo* ti = at->type_info();
        if (!ti || !ti->instance_at)
            return nullptr;
        const int idx = ti->find_element(id.c_str());
        if (idx < 0)
            return nullptr;
        at = ti->instance_at(at, idx);
        if (e == std::string::npos)
            return at;
        b = e + 1;
    }
    return nullptr;
}

Item* find_by_id(Component& comp, const TypeInfo* type_info, const std::string& id)
{
    const size_t slash = id.rfind('/');
    if (slash != std::string::npos)
    {
        Component* inner = find_component(comp, id.substr(0, slash));
        return inner ? find_by_id(*inner, inner->type_info(), id.substr(slash + 1)) : nullptr;
    }
    if (!type_info || !type_info->element_at)
        return nullptr;
    const int idx = type_info->find_element(id.c_str());
    if (idx < 0)
        return nullptr;
    return type_info->element_at(&comp, idx);
}

namespace {

std::vector<Item*> run(Component* comp, Item& root, const std::string& selector, float scale)
{
    std::vector<Part> parts;
    Parser            ps(selector);
    if (!ps.parse(parts))
    {
        detail::fail("bad selector " + quote(selector) + ": " + ps.err,
                     detail::Loc{ __FILE__, __LINE__ });
        return {};
    }

    std::vector<Item*> cur;
    for (size_t k = 0; k < parts.size(); ++k)
    {
        const Part& p = parts[k];
        Item* by_id = nullptr;
        if (p.kind == Part::Id)
        {
            by_id = comp ? find_by_id(*comp, comp->type_info(), p.word) : nullptr;
            if (!by_id)
                return {};
        }

        std::vector<Item*> scope;
        if (k == 0)
        {
            if (p.kind == Part::Id)
                scope.push_back(by_id);   // named directly, shown or not
            else
                walk(&root, scope, true);
        }
        else
        {
            std::unordered_set<Item*> seen;
            for (Item* at : cur)
            {
                std::vector<Item*> under;
                if (p.comb == '>')
                {
                    if (const std::vector<Item*>* kids = at->child_list())
                        for (Item* c : *kids)
                            if (shown(c))
                                under.push_back(c);
                }
                else
                    walk(at, under, false);
                for (Item* u : under)
                    if (seen.insert(u).second)
                        scope.push_back(u);
            }
        }

        std::vector<Item*> next;
        for (Item* it : scope)
            if (matches(p, it, by_id, scale))
                next.push_back(it);
        if (p.nth >= 0)
        {
            if ((size_t)p.nth < next.size())
                next = { next[(size_t)p.nth] };
            else
                next.clear();
        }
        cur.swap(next);
        if (cur.empty())
            break;
    }
    return cur;
}

} // namespace

bool selector_ok(const std::string& selector, std::string* why)
{
    std::vector<Part> parts;
    Parser            ps(selector);
    const bool ok = ps.parse(parts);
    if (!ok && why)
        *why = ps.err;
    return ok;
}

Item* find_one(Component& comp, const TypeInfo* type_info, const std::string& selector, float scale)
{
    // The common case, kept as cheap as it was: one plain #id.
    if (!selector.empty() && selector[0] == '#' &&
        selector.find_first_of(" >{:*") == std::string::npos)
        return find_by_id(comp, type_info, selector.substr(1));
    const std::vector<Item*> all = run(&comp, comp.root(), selector, scale);
    return all.empty() ? nullptr : all.front();
}

std::vector<Item*> find_all(Component& comp, const std::string& selector, float scale)
{
    return run(&comp, comp.root(), selector, scale);
}

std::vector<Item*> find_all(Item& root, const TypeInfo* type_info, const std::string& selector)
{
    (void)type_info;
    if (!selector.empty() && selector[0] == '#')
        return {};
    return run(nullptr, root, selector, 1.0f);
}

} // namespace test
} // namespace dil
