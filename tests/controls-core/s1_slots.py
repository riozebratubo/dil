"""v10 stage 1: replaceable parts of a component.

    Button : Item {
        slot background: bgHolder        // in the control
        StackLayout { id: bgHolder; ... default art ... }
    }

    Button { background: Rectangle { color: "red" } }   // where it is used

The element written as the slot's value belongs to the component that wrote it,
and goes into the holder in place of the holder's own children."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

# ---------------------------------------------------------------- AST
p = Patch(os.path.join(C, 'dil_ast.h'))
p.rep(r'''    // `NumberAnimation on x { }`: the property a value source moves, on the
    // element it is written in. Dotted for a group, as in `on border.width`.
    std::string on_prop;''', r'''    // v10: `background: Rectangle { }` written on an instance: the slot of the
    // instance's component this element goes into. It is otherwise an ordinary
    // child of the instance.
    std::string slot_name;

    // `NumberAnimation on x { }`: the property a value source moves, on the
    // element it is written in. Dotted for a group, as in `on border.width`.
    std::string on_prop;''')

p.rep(r'''struct Component
{
    Loc                       loc;''', r'''// v10: `slot background: bgHolder` -- a part of a component that an instance
// may replace with an element of its own. The holder's children are the
// default; a replacement goes into the holder instead of them.
struct SlotDecl
{
    Loc         loc;
    std::string name;
    std::string holder;                 // the holder's id
    Element*    holder_elem = nullptr;  // filled in by sema
    std::string holder_kind;            // ...and what kind of container it is
};

struct Component
{
    Loc                       loc;''')
p.rep(r'''    Element*                 default_container = nullptr;
    std::string              default_kind;
''', r'''    Element*                 default_container = nullptr;
    std::string              default_kind;

    // v10: its replaceable parts.
    std::vector<SlotDecl>    slots;

    const SlotDecl* find_slot(const std::string& n) const
    {
        for (const SlotDecl& s : slots)
            if (s.name == n)
                return &s;
        return nullptr;
    }
''')
p.save()

# ---------------------------------------------------------------- parser
p = Patch(os.path.join(C, 'dil_parser.cpp'))
p.rep(r'''    void err(Loc loc, std::string msg)
    {
        if (!quiet_)
            d_.error(loc, std::move(msg));
    }''', r'''    void err(Loc loc, std::string msg)
    {
        if (!quiet_)
            d_.error(loc, std::move(msg));
        else
            ++quiet_errors_;
    }''')
p.rep(r'''    bool                      quiet_ = false;   // parsing again what was parsed once
''', r'''    bool                      quiet_ = false;   // parsing again what was parsed once
    int                       quiet_errors_ = 0;   // what quiet_ kept to itself
''')

p.rep(r'''            // `signal` and `callback` are one thing under two names.''',
      r'''            // v10: `slot background: bgHolder`, a part an instance may replace.
            if (t.text == "slot" && peek(1).kind == Tok::Ident && is_punct(":", 2))
            {
                SlotDecl s;
                s.loc = t.loc;
                next();   // 'slot'
                s.name = next().text;
                next();   // ':'
                s.holder = expect_ident("the id of the element holding the slot");
                accept_punct(";");
                if (comp) comp->slots.push_back(std::move(s));
                else err(t.loc, "slots may only be declared on a component");
                continue;
            }

            // `signal` and `callback` are one thing under two names.''')

p.rep(r'''            if (is_punct(":", 1))
            {
                Assignment a;
                a.loc  = t.loc;
                a.name = next().text;
                next();   // ':'
                a.value = expr();
                accept_punct(";");
                el.props.push_back(std::move(a));
                continue;
            }
''', r'''            // v10: `contentItem: Text { ... }`, an element as the value of a
            // slot. What reads as a struct literal is left as one, and sema
            // turns it into an element when the name is a slot; anything a
            // struct literal cannot hold -- a child, a dotted name, a handler --
            // is an element.
            if (is_punct(":", 1) && peek(2).kind == Tok::Ident && is_punct("{", 3) &&
                !t.text.empty() && std::islower((unsigned char)t.text[0]) &&
                std::isupper((unsigned char)peek(2).text[0]))
            {
                const size_t at     = i_;
                const bool   was    = quiet_;
                const int    before = quiet_errors_;
                quiet_ = true;
                next();   // the name
                next();   // ':'
                const Token& kind = peek();
                next();   // the kind, leaving us on its '{'
                ExprPtr lit = struct_lit(kind);
                quiet_ = was;
                const bool clean = quiet_errors_ == before;
                quiet_errors_ = before;
                i_ = at;
                if (!clean)
                {
                    ElementPtr child = std::make_unique<Element>();
                    child->loc = t.loc;
                    const std::string name = next().text;
                    next();   // ':'
                    child->tok_begin = (int)i_;
                    child->kind      = next().text;
                    next();   // '{'
                    body(*child, nullptr);
                    expect_punct("}");
                    accept_punct(";");
                    child->slot_name = name;
                    el.children.push_back(std::move(child));
                    continue;
                }
            }

            if (is_punct(":", 1))
            {
                Assignment a;
                a.loc  = t.loc;
                a.name = next().text;
                next();   // ':'
                a.value = expr();
                accept_punct(";");
                el.props.push_back(std::move(a));
                continue;
            }
''')
p.save()

# ---------------------------------------------------------------- sema
p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''const std::string& parent_kind(const Element& e)
{
    if (e.instance_of && e.instance_of->default_container)
        return e.instance_of->default_kind;
    return kind_of(e);
}''', r'''const std::string& parent_kind(const Element& e)
{
    if (e.instance_of && e.instance_of->default_container)
        return e.instance_of->default_kind;
    return kind_of(e);
}

// ...and to one child in particular: v10's slot elements are placed by their
// slot's holder.
const std::string& parent_kind(const Element& e, const Element& child)
{
    if (child.parent == &e && !child.slot_name.empty() && e.instance_of)
        if (const SlotDecl* s = e.instance_of->find_slot(child.slot_name))
            if (s->holder_elem)
                return s->holder_kind;
    return parent_kind(e);
}''')

p.rep(r'''            if (!is_free(parent_kind(*e.parent)))
            {
                const std::string pk = e.parent->instance_of ? parent_kind(*e.parent)''',
      r'''            if (!is_free(parent_kind(*e.parent, e)))
            {
                const std::string pk = e.parent->instance_of ? parent_kind(*e.parent, e)''')
p.rep(r'''        if (e.parent && parent_kind(*e.parent) == "StackLayout" &&''',
      r'''        if (e.parent && parent_kind(*e.parent, e) == "StackLayout" &&''')
p.rep(r'''        if (e.parent && is_positioner(parent_kind(*e.parent)))
        {
            const std::string pk = e.parent->instance_of ? parent_kind(*e.parent)''',
      r'''        if (e.parent && is_positioner(parent_kind(*e.parent, e)))
        {
            const std::string pk = e.parent->instance_of ? parent_kind(*e.parent, e)''')
p.rep(r'''            const std::string pk = e.parent ? parent_kind(*e.parent) : std::string();''',
      r'''            const std::string pk = e.parent ? parent_kind(*e.parent, e) : std::string();''', count=2)
p.rep(r'''                : is_positioner(e.parent ? parent_kind(*e.parent) : std::string())''',
      r'''                : is_positioner(e.parent ? parent_kind(*e.parent, e) : std::string())''')
p.s = p.s.replace('parent_kind(*p)', 'parent_kind(*p, e)')
p.save()

p = Patch(os.path.join(C, 'dil_sema.cpp'))
p.rep(r'''        flatten(c.root.get(), nullptr, info.elements, info, nullptr);
''', r'''        slot_values(c, *c.root);
        flatten(c.root.get(), nullptr, info.elements, info, nullptr);
''')

p.rep(r'''    void component(Component& c, Info& info)
    {''', r'''    // v10: on an instance of a component with slots, `background: Rectangle
    // { color: "red" }` parses as a struct literal; it is an element going into
    // the slot. A value that is not a struct literal -- `background: "#333"` --
    // is the property of that name, if the component has one.
    void slot_values(Component& c, Element& e)
    {
        for (size_t k = 0; k < e.children.size(); ++k)
            if (e.children[k])
                slot_values(c, *e.children[k]);

        const auto it = components_.find(e.kind);
        const Component* of = it != components_.end() ? it->second : nullptr;
        if (!of || of->slots.empty())
            return;

        for (size_t i = 0; i < e.props.size();)
        {
            Assignment& a = e.props[i];
            if (!a.value || a.value->kind != ExprKind::StructLit || !of->find_slot(a.name) ||
                structs_.count(a.value->text))
            {
                ++i;
                continue;
            }
            ElementPtr el = std::make_unique<Element>();
            el->loc       = a.value->loc;
            el->kind      = a.value->text;
            el->slot_name = a.name;
            for (size_t f = 0; f < a.value->fields.size(); ++f)
            {
                ExprPtr& v = a.value->a[f];
                if (a.value->fields[f] == "id")
                {
                    if (v && v->kind == ExprKind::Ident)
                        el->id = v->text;
                    else
                        d_.error(v ? v->loc : a.loc, "an id is a name");
                    continue;
                }
                Assignment fa;
                fa.loc   = v ? v->loc : a.loc;
                fa.name  = a.value->fields[f];
                fa.value = std::move(v);
                el->props.push_back(std::move(fa));
            }
            e.children.push_back(std::move(el));
            e.props.erase(e.props.begin() + (long)i);
        }
    }

    // v10: a component's own slots name containers it holds, and an instance
    // gives each at most one element.
    void check_slots(Component& c, Info& info)
    {
        std::set<std::string> names;
        for (SlotDecl& s : c.slots)
        {
            if (!names.insert(s.name).second)
                d_.error(s.loc, "'" + c.name + "' already has a slot '" + s.name + "'");
            Element* h = find_id(info, s.holder);
            if (!h)
            {
                d_.error(s.loc, "no element with id '" + s.holder + "' to hold slot '" + s.name + "'");
                continue;
            }
            if (h->owning_repeat)
            {
                d_.error(s.loc, "'" + s.holder + "' is inside a repeated block, so it cannot hold a slot");
                continue;
            }
            if (h->instance_of || !is_container(kind_of(*h)) || kind_of(*h) == "ScrollView" ||
                h == c.root.get())
            {
                d_.error(s.loc, "a slot is held by a container inside the component, such as a "
                                "StackLayout; '" + s.holder + "' is not one");
                continue;
            }
            s.holder_elem = h;
            s.holder_kind = kind_of(*h);
        }

        for (Element* e : info.elements)
        {
            std::set<std::string> given;
            for (const ElementPtr& ch : e->children)
            {
                if (!ch || ch->slot_name.empty())
                    continue;
                if (!e->instance_of || !e->instance_of->find_slot(ch->slot_name))
                {
                    d_.error(ch->loc, "'" + written_kind(*e) + "' has no slot '" + ch->slot_name +
                                      "' to put a " + ch->kind + " in");
                    continue;
                }
                if (!given.insert(ch->slot_name).second)
                    d_.error(ch->loc, "slot '" + ch->slot_name + "' is already given an element");
            }
        }
    }

    void component(Component& c, Info& info)
    {''')

p.rep(r'''        check_root_names(c);
''', r'''        check_root_names(c);
        check_slots(c, info);
''')

p.rep(r'''            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->repeat && !is_pointer_handler(ch->kind) &&
                    ch->attached_as.empty())
                    only_handlers = false;''', r'''            for (const ElementPtr& ch : e->children)
                if (!ch->pseudo && !ch->repeat && !is_pointer_handler(ch->kind) &&
                    ch->attached_as.empty() && ch->slot_name.empty())
                    only_handlers = false;''')
p.save()

# The emit half is tests/controls-core/s1_slots_emit.py.
print('ok')
