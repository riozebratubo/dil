"""v9 stage 2: inline `Component { id: x; Elem { } }`, used as `delegate: x`.
The parser parses the Component's element again for each use, so each use is a
tree of its own; ids inside a block are the block's."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    // v9: `property` declared on the element a block makes -- one per copy.
    std::vector<PropDecl>    block_props;''', r'''    // v9: `property` declared on the element a block makes -- one per copy.
    std::vector<PropDecl>    block_props;

    // v9: where the element's own tokens start, so an inline Component's
    // element can be parsed again for each place that uses it; and on such a
    // copy, the Component it came from.
    int                      tok_begin = -1;
    std::string              from_component;''')
a.save()

p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''    void err(Loc loc, std::string msg) { d_.error(loc, std::move(msg)); }''',
      r'''    void err(Loc loc, std::string msg)
    {
        if (!quiet_)
            d_.error(loc, std::move(msg));
    }''')
p.rep(r'''    const std::vector<Token>& t_;''', r'''    const std::vector<Token>& t_;
    bool                      quiet_ = false;   // parsing again what was parsed once''') if 'const std::vector<Token>& t_;' in p.s else None
p.rep(r'''            if (is_punct("{", 1))
            {
                ElementPtr child = std::make_unique<Element>();
                child->loc  = t.loc;
                child->kind = next().text;''', r'''            if (is_punct("{", 1))
            {
                ElementPtr child = std::make_unique<Element>();
                child->loc       = t.loc;
                child->tok_begin = (int)i_;
                child->kind      = next().text;''')
p.rep(r'''            auto child = std::make_unique<Element>();
            child->loc  = peek().loc;
            child->kind = next().text;
            next();   // '{'
            body(*child, nullptr);
            expect_punct("}");
            rep->children.push_back(std::move(child));
        }
        expect_punct("}");
        return rep;''', r'''            auto child = std::make_unique<Element>();
            child->loc       = peek().loc;
            child->tok_begin = (int)i_;
            child->kind      = next().text;
            next();   // '{'
            body(*child, nullptr);
            expect_punct("}");
            rep->children.push_back(std::move(child));
        }
        expect_punct("}");
        return rep;''')
p.rep(r'''                auto child = std::make_unique<Element>();
                child->loc  = peek().loc;
                child->kind = next().text;
                next();   // '{'
                body(*child, nullptr);
                expect_punct("}");
                rep->children.push_back(std::move(child));
            }
            expect_punct("}");
            el.children.push_back(std::move(rep));''', r'''                auto child = std::make_unique<Element>();
                child->loc       = peek().loc;
                child->tok_begin = (int)i_;
                child->kind      = next().text;
                next();   // '{'
                body(*child, nullptr);
                expect_punct("}");
                rep->children.push_back(std::move(child));
            }
            expect_punct("}");
            el.children.push_back(std::move(rep));''')
p.rep(r'''                ElementPtr child = std::make_unique<Element>();
                child->loc = t.loc;
                const std::string name = next().text;
                next();   // ':'
                child->kind = next().text;''', r'''                ElementPtr child = std::make_unique<Element>();
                child->loc = t.loc;
                const std::string name = next().text;
                next();   // ':'
                child->tok_begin = (int)i_;
                child->kind      = next().text;''')
p.rep(r'''        c.root       = std::make_unique<Element>();
        c.root->loc  = c.loc;
        c.root->kind = c.base;

        expect_punct("{");
        body(*c.root, &c);
        expect_punct("}");
        return c;
    }''', r'''        c.root       = std::make_unique<Element>();
        c.root->loc  = c.loc;
        c.root->kind = c.base;

        expect_punct("{");
        body(*c.root, &c);
        expect_punct("}");
        expand_components(*c.root, 0);
        return c;
    }

    //-------------------------------------------------------------------------
    // v9: inline Components
    //-------------------------------------------------------------------------

    // The element a Component holds, parsed again from its tokens: a tree of
    // its own for each place that uses it. Anything wrong in it was said the
    // first time.
    ElementPtr reparse(int at)
    {
        const size_t saved   = i_;
        const bool   was     = quiet_;
        i_     = (size_t)at;
        quiet_ = true;
        auto e       = std::make_unique<Element>();
        e->loc       = peek().loc;
        e->tok_begin = at;
        e->kind      = next().text;
        next();   // '{'
        body(*e, nullptr);
        expect_punct("}");
        quiet_ = was;
        i_     = saved;
        return e;
    }

    static void collect_components(Element& e, std::map<std::string, Element*>& out)
    {
        if (e.kind == "Component" && !e.id.empty())
            out.emplace(e.id, &e);
        for (ElementPtr& ch : e.children)
            if (ch)
                collect_components(*ch, out);
    }

    // The element a Component is a template for, or null.
    static Element* component_content(Element& comp)
    {
        for (ElementPtr& ch : comp.children)
            if (ch && ch->kind != "Component" && ch->attached_as.empty() && ch->tok_begin >= 0)
                return ch.get();
        return nullptr;
    }

    // `delegate: note`, where note is a Component written in this component:
    // a copy of what the Component holds, as if written there.
    void expand_components(Element& root, int depth)
    {
        std::map<std::string, Element*> comps;
        collect_components(root, comps);
        if (comps.empty())
            return;
        std::vector<Element*> all;
        std::function<void(Element&)> walk = [&](Element& e) {
            all.push_back(&e);
            if (e.kind == "Component")
                return;   // a template is used where it is named, not where it is written
            for (ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch);
        };
        walk(root);
        for (Element* e : all)
        {
            for (size_t i = 0; i < e->props.size(); ++i)
            {
                Assignment& a = e->props[i];
                if (a.name != "delegate" || !a.value || a.value->kind != ExprKind::Ident)
                    continue;
                const auto it = comps.find(a.value->text);
                if (it == comps.end())
                    continue;
                Element* content = component_content(*it->second);
                if (!content || depth > 8)
                    continue;
                ElementPtr copy     = reparse(content->tok_begin);
                copy->attached_as    = "delegate";
                copy->from_component = it->first;
                expand_components(*copy, depth + 1);
                e->children.push_back(std::move(copy));
                e->props.erase(e->props.begin() + (long)i);
                --i;
            }
        }
    }''')
p.rep(r'''#include "dil_parser.h"

#include <cctype>''', r'''#include "dil_parser.h"

#include <cctype>
#include <functional>
#include <map>''')
p.rep(r'''        Parser  p(toks, d_);''', r'''        Parser  p(toks, d_);
        p.quiet_ = quiet_;''')
p.save()

s = Patch('dil/compiler/dil_sema.cpp')
# a Component is a template: its element is compiled where it is used
s.rep(r'''        e->parent        = parent;
        e->owning_repeat = rep;
        out.push_back(e);
        for (ElementPtr& ch : e->children)
            flatten(ch.get(), e, out, info, rep);
    }''', r'''        e->parent        = parent;
        e->owning_repeat = rep;
        out.push_back(e);
        if (e->kind == "Component")
            return;   // a template, compiled where it is used
        for (ElementPtr& ch : e->children)
            flatten(ch.get(), e, out, info, rep);
    }''')
s.rep(r'''            // v9: rows, not items. A ListModel is a member of the component and
            // its ListElements are what it starts with.''', r'''            // v9: a Component is a template for the element it holds, compiled
            // where its id is used.
            else if (e->kind == "Component")
            {
                if (!e->parent)
                    d_.error(e->loc, "a component cannot be a Component; declare it as `Name : "
                                     "Base { }`");
                int held = 0;
                for (const ElementPtr& ch : e->children)
                    held += ch->attached_as.empty() ? 1 : 0;
                if (held != 1)
                    d_.error(e->loc, "a Component holds exactly one element");
                if (e->id.empty() && e->attached_as.empty())
                    d_.error(e->loc, "a Component is used by its id, as in delegate: card; give "
                                     "this one an id");
                for (const Assignment& a : e->props)
                    d_.error(a.loc, "a Component takes an id and the element it holds; '" + a.name +
                                    "' is not something it has");
                e->pseudo = true;
            }
            // v9: rows, not items. A ListModel is a member of the component and
            // its ListElements are what it starts with.''')
# `delegate: Component { X { } }` is X
s.rep(r'''            if (k->attached_as == "delegate")
                k->attached_as.clear();''', r'''            if (k->attached_as == "delegate" && k->kind == "Component")
            {
                // `delegate: Component { Card { } }`: the element it holds.
                ElementPtr inner;
                for (ElementPtr& x : k->children)
                    if (x && x->attached_as.empty() && !inner)
                        inner = std::move(x);
                if (!inner)
                {
                    d_.error(k->loc, "a Component holds exactly one element");
                    continue;
                }
                k = std::move(inner);
            }
            else if (k->attached_as == "delegate")
                k->attached_as.clear();''')
s.rep(r'''        for (Assignment& a : r.props)
        {
            if (a.name == "model" && a.value)
            {
                r.repeat_model     = std::move(a.value);
                r.repeat_model_loc = a.loc;
            }
            else''', r'''        for (Assignment& a : r.props)
        {
            if (a.name == "model" && a.value)
            {
                r.repeat_model     = std::move(a.value);
                r.repeat_model_loc = a.loc;
            }
            else if (a.name == "delegate")
            {
                d_.error(a.loc, "'delegate' takes an element, as in delegate: Text { }, or the id of "
                                "a Component written in this component");
            }
            else''')

# ids: one per scope; the innermost is found first
s.rep(r'''        std::map<std::string, Loc> ids;
        for (Element* e : info.elements)
        {
            if (e->id.empty())
                continue;
            if (e->id == "parent")
                d_.error(e->loc, "'parent' is reserved and cannot be an id");
            else if (e->id == "Math")
                d_.error(e->loc, "'Math' is reserved and cannot be an id");
            else if (ids.count(e->id))
                d_.error(e->loc, "duplicate id '" + e->id + "'");
            else
                ids.emplace(e->id, e->loc);
        }''', r'''        // v9: an id is its block's. A block's elements -- a copy of a Component
        // used in two places, say -- may reuse an id from outside it, which
        // they then hide, but not one from their own block.
        std::map<std::pair<std::string, const Element*>, Loc> ids;
        for (Element* e : info.elements)
        {
            if (e->id.empty() || in_template(*e))
                continue;
            if (e->id == "parent")
                d_.error(e->loc, "'parent' is reserved and cannot be an id");
            else if (e->id == "Math")
                d_.error(e->loc, "'Math' is reserved and cannot be an id");
            else if (ids.count({ e->id, e->owning_repeat }))
                d_.error(e->loc, "duplicate id '" + e->id + "'");
            else
                ids.emplace(std::make_pair(e->id, (const Element*)e->owning_repeat), e->loc);
        }''')
s.rep(r'''            else if (ids.count(r->id))
                d_.error(r->loc, "duplicate id '" + r->id + "'");
            else
                ids.emplace(r->id, r->loc);''', r'''            else if (ids.count({ r->id, r->owning_repeat }))
                d_.error(r->loc, "duplicate id '" + r->id + "'");
            else
                ids.emplace(std::make_pair(r->id, (const Element*)r->owning_repeat), r->loc);''')
s.rep(r'''    static Element* find_id(Info& info, const std::string& id)
    {
        for (Element* e : info.elements)
            if (!e->id.empty() && e->id == id)
                return e;
        return nullptr;
    }''', r'''    // The element with an id, as code at `from` sees it: the innermost block
    // around `from` first, then outwards to the component. Failing that, one
    // in a block that is not around `from`, for the caller to say why it
    // cannot be used there.
    static Element* find_id(Info& info, const std::string& id, const Element* from = nullptr)
    {
        if (id.empty())
            return nullptr;
        for (const Element* r = from ? from->owning_repeat : nullptr;; r = r->owning_repeat)
        {
            for (Element* e : info.elements)
                if (e->id == id && e->owning_repeat == r && !in_template(*e))
                    return e;
            if (!r)
                break;
        }
        for (Element* e : info.elements)
            if (e->id == id && !in_template(*e))
                return e;
        return nullptr;
    }

    // Whether an element is inside a Component that is only a template.
    static bool in_template(const Element& e)
    {
        for (const Element* p = e.parent; p; p = p->parent)
            if (p->kind == "Component")
                return true;
        return false;
    }''')
# callers that know where they are
s.rep(r'''        return env.info ? find_id(*env.info, q) : nullptr;''', r'''        return env.info ? find_id(*env.info, q, env.elem) : nullptr;''')
s.rep(r'''        else if (!(target = find_id(*env.info, q)))''', r'''        else if (!(target = find_id(*env.info, q, env.elem)))''')
s.rep(r'''            else if (!(on = find_id(*env.info, q)))''', r'''            else if (!(on = find_id(*env.info, q, env.elem)))''')
s.rep(r'''                on = find_id(*env.info, e.qual);''', r'''                on = find_id(*env.info, e.qual, env.elem);''')
s.rep(r'''                                        : (env.info ? find_id(*env.info, q) : nullptr);''', r'''                                        : (env.info ? find_id(*env.info, q, env.elem) : nullptr);''')
s.rep(r'''            if (Element* lm = find_id(*env.info, e.text))''', r'''            if (Element* lm = find_id(*env.info, e.text, env.elem))''')
s.rep(r'''            if (Element* lm = find_id(*env.info, base.text))''', r'''            if (Element* lm = find_id(*env.info, base.text, env.elem))''')
s.rep(r'''        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q));''', r'''        return !(q == "parent" || is_component_name(env, q) || find_id(*env.info, q, env.elem));''')
s.rep(r'''        else
            t = find_id(info, v.text);
        if (!t)
        {
            d_.error(v.loc, "no element with id '" + v.text + "'");
            return;''', r'''        else
            t = find_id(info, v.text, &e);
        if (!t)
        {
            d_.error(v.loc, "no element with id '" + v.text + "'");
            return;''')
s.rep(r'''        else
            t = find_id(info, target_name);

        if (!t)''', r'''        else
            t = find_id(info, target_name, &e);

        if (!t)''')
s.save()
print('ok')
