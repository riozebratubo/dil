// dilc - a component that is another component. See dil_inherit.h.

#include "dil_inherit.h"
#include "dil_sema.h"   // element_spec: one field under two spellings

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <utility>
#include <vector>

namespace dilc {

namespace {

bool named(const Element& e, const std::string& id)
{
    if (e.id == id)
        return true;
    for (const std::string& a : e.id_aliases)
        if (a == id)
            return true;
    return false;
}

Element* find_by_id(Element& e, const std::string& id)
{
    if (!id.empty() && named(e, id))
        return &e;
    for (ElementPtr& ch : e.children)
        if (ch)
            if (Element* f = find_by_id(*ch, id))
                return f;
    return nullptr;
}

// Every id written in a tree, with the element that has it.
void collect_ids(Element& e, std::vector<std::pair<std::string, Element*>>& out)
{
    if (!e.id.empty())
        out.emplace_back(e.id, &e);
    for (const std::string& a : e.id_aliases)
        out.emplace_back(a, &e);
    for (ElementPtr& ch : e.children)
        if (ch)
            collect_ids(*ch, out);
}

void mark_from_base(Element& e)
{
    e.from_base = true;
    for (ElementPtr& ch : e.children)
        if (ch)
            mark_from_base(*ch);
}

bool has_id_below(const Element& e)
{
    if (!e.id.empty())
        return true;
    for (const ElementPtr& ch : e.children)
        if (ch && has_id_below(*ch))
            return true;
    return false;
}

// What belongs to the component rather than to a place in it: it is not a
// part of the picture, so it goes on the root instead of into the content.
bool non_visual(const std::string& k)
{
    static const char* const kNames[] = {
        "Timer", "Connections", "Binding", "Shortcut", "Behavior", "Transition",
        "Component", "ListModel", "Request", "Query",
    };
    for (const char* n : kNames)
        if (k == n)
            return true;
    return k.size() > 9 && k.compare(k.size() - 9, 9, "Animation") == 0;
}

bool has_return(const Block& b)
{
    for (const StmtPtr& s : b)
        if (s && (s->kind == StmtKind::Return || has_return(s->body) || has_return(s->else_body)))
            return true;
    return false;
}

// What a handler does, taken out of it as the parts of a merged one: itself, or
// the parts it already is. `sees`: what its body calls the event's parameters.
std::vector<StmtPtr> take_parts(Handler& h, const std::vector<std::string>& sees)
{
    if (h.merged)
        return std::move(h.body.stmts);
    auto part            = std::make_unique<Stmt>();
    part->kind           = StmtKind::Block;
    part->loc            = h.body.stmts.empty() || !h.body.stmts[0] ? h.loc : h.body.stmts[0]->loc;
    part->handler_part   = true;
    part->handler_params = sees;
    part->is_native      = h.is_native;
    part->native         = std::move(h.native);
    part->native_line    = h.native_line;
    part->body           = std::move(h.body.stmts);
    std::vector<StmtPtr> parts;
    parts.push_back(std::move(part));
    return parts;
}

PropDecl* find_prop(Component& c, const std::string& n)
{
    for (PropDecl& p : c.props)
        if (p.name == n || (!p.dotted.empty() && p.dotted == n))
            return &p;
    return nullptr;
}

const SlotDecl* find_slot(const Component& c, const std::string& n)
{
    for (const SlotDecl& s : c.slots)
        if (s.name == n)
            return &s;
    return nullptr;
}

// `header: Item { }` on the derived root: what the slot held gives way, except
// what has an id, which the base's own code may still read -- that stays where
// it is, out of sight.
void fill_slot(Element& holder, ElementPtr fill)
{
    std::vector<ElementPtr> kept;
    for (ElementPtr& ch : holder.children)
    {
        if (!ch || !has_id_below(*ch))
            continue;
        // What draws nothing -- a HoverHandler on the holder, a Timer -- has no
        // `visible` to take, and goes on working for the holder as it did:
        // ComboBox's rowHover made `delegate:` on a component based on one
        // "'HoverHandler' has no property 'visible'" (dilc review 2027-01-01).
        if (runtime_class(ch->kind) != nullptr && element_spec(ch->kind, "visible") == nullptr)
        {
            kept.push_back(std::move(ch));
            continue;
        }
        Assignment hide;
        hide.loc         = ch->loc;
        hide.name        = "visible";
        hide.value       = std::make_unique<Expr>();
        hide.value->kind = ExprKind::BoolLit;
        hide.value->loc  = ch->loc;
        hide.value->bval = false;
        for (size_t i = 0; i < ch->props.size();)
            if (ch->props[i].name == "visible")
                ch->props.erase(ch->props.begin() + (long)i);
            else
                ++i;
        ch->props.push_back(std::move(hide));
        kept.push_back(std::move(ch));
    }
    // The given element goes first: a holder that is a StackLayout (Button's
    // backgroundHolder) shows its first child, which must not be the art
    // just hidden; in any other holder the hidden ones draw nothing anyway.
    fill->slot_name.clear();
    fill->attached_as.clear();
    holder.children.clear();
    holder.children.push_back(std::move(fill));
    for (ElementPtr& k : kept)
        holder.children.push_back(std::move(k));
}

// Every read of the name `from` in an expression or a block, renamed `to`:
// a derived handler's parameter, under the name the merged handler gives it.
void rename_ident(Expr& e, const std::string& from, const std::string& to);

void rename_ident(Block& b, const std::string& from, const std::string& to)
{
    for (StmtPtr& s : b)
    {
        if (!s)
            continue;
        for (ExprPtr* x : { &s->target, &s->value, &s->end })
            if (*x)
                rename_ident(**x, from, to);
        rename_ident(s->body, from, to);
        rename_ident(s->else_body, from, to);
    }
}

void rename_ident(Expr& e, const std::string& from, const std::string& to)
{
    if (e.kind == ExprKind::Ident && e.text == from)
        e.text = to;
    if (e.kind == ExprKind::Call && e.qual == from && e.object && e.object->kind == ExprKind::Ident)
        e.qual = to;
    if (e.object)
        rename_ident(*e.object, from, to);
    for (ExprPtr& a : e.a)
        if (a)
            rename_ident(*a, from, to);
    for (InterpPart& p : e.parts)
        if (p.expr)
            rename_ident(*p.expr, from, to);
    if (e.block)
        rename_ident(e.block->stmts, from, to);
}

// A derived handler's statements, re-read under the merged handler's parameter
// names in one pass that knows scopes (dilc review 2026-11-01). Renaming one
// pair at a time swapped `(y, x)` over the base's `(x, y)` into reading `y`
// twice, and a `let x` of the derived captured the parameter renamed to x.
//
// `env` maps each name visible here to what it is called in the merged
// handler: a parameter to the base's name for it, a local to itself -- or,
// when its name is one the merged parameters take, to a fresh one.
struct ParamRenamer
{
    std::set<std::string> taken;   // the merged parameters' names, and every name used
    int                   serial = 0;

    std::string fresh(const std::string& n)
    {
        for (;;)
        {
            std::string c = n + "_" + std::to_string(++serial);
            if (!taken.count(c))
            {
                taken.insert(c);
                return c;
            }
        }
    }

    static void names_in(const Expr& e, std::set<std::string>& out)
    {
        if (e.kind == ExprKind::Ident)
            out.insert(e.text);
        if (e.object)
            names_in(*e.object, out);
        for (const ExprPtr& a : e.a)
            if (a)
                names_in(*a, out);
        for (const InterpPart& p : e.parts)
            if (p.expr)
                names_in(*p.expr, out);
        if (e.block)
            names_in(e.block->stmts, out);
    }
    static void names_in(const Block& b, std::set<std::string>& out)
    {
        for (const StmtPtr& s : b)
        {
            if (!s)
                continue;
            if (!s->name.empty())
                out.insert(s->name);
            for (const ExprPtr* x : { &s->target, &s->value, &s->end })
                if (*x)
                    names_in(**x, out);
            names_in(s->body, out);
            names_in(s->else_body, out);
        }
    }

    void expr(Expr& e, const std::map<std::string, std::string>& env)
    {
        if (e.kind == ExprKind::Ident)
        {
            const auto it = env.find(e.text);
            if (it != env.end())
                e.text = it->second;
        }
        if (e.kind == ExprKind::Call && e.object && e.object->kind == ExprKind::Ident)
        {
            const auto it = env.find(e.qual);
            if (it != env.end())
                e.qual = it->second;
        }
        if (e.object)
            expr(*e.object, env);
        for (ExprPtr& a : e.a)
            if (a)
                expr(*a, env);
        for (InterpPart& p : e.parts)
            if (p.expr)
                expr(*p.expr, env);
        if (e.block)
            block(e.block->stmts, env);
    }

    std::set<std::string> params;   // the merged handler's parameter names

    // A local declared under `n`: itself, unless a merged parameter is called that.
    std::string declare(const std::string& n)
    {
        return params.count(n) ? fresh(n) : n;
    }

    void block(Block& b, std::map<std::string, std::string> env)
    {
        for (StmtPtr& s : b)
        {
            if (!s)
                continue;
            switch (s->kind)
            {
            case StmtKind::Let:
                // Its value reads what was visible before it.
                if (s->value)
                    expr(*s->value, env);
                {
                    const std::string to = declare(s->name);
                    env[s->name]         = to;
                    s->name              = to;
                }
                break;
            case StmtKind::For:
            {
                if (s->value)
                    expr(*s->value, env);
                if (s->end)
                    expr(*s->end, env);
                std::map<std::string, std::string> inner = env;
                if (!s->name.empty())
                {
                    const std::string to = declare(s->name);
                    inner[s->name]       = to;
                    s->name              = to;
                }
                block(s->body, inner);
                break;
            }
            default:
                for (ExprPtr* x : { &s->target, &s->value, &s->end })
                    if (*x)
                        expr(**x, env);
                block(s->body, env);
                block(s->else_body, env);
                break;
            }
        }
    }
};

void rename_params(Block& body, const std::vector<std::string>& mine, const std::vector<std::string>& base)
{
    ParamRenamer r;
    std::map<std::string, std::string> env;
    bool any = false;
    for (size_t i = 0; i < mine.size() && i < base.size(); ++i)
    {
        if (mine[i].empty() || base[i].empty())
            continue;
        env[mine[i]] = base[i];
        any          = any || mine[i] != base[i];
    }
    if (!any)
        return;
    for (const std::string& b : base)
        r.params.insert(b);
    r.taken = r.params;
    ParamRenamer::names_in(body, r.taken);
    r.block(body, env);
}

// The same through an element written as a delegate: its values, handlers and
// what it holds -- not into a repeated block of its own, whose `index` is its
// own.
void rename_in_element(Element& e, const std::string& from, const std::string& to)
{
    for (Assignment& a : e.props)
        if (a.value)
            rename_ident(*a.value, from, to);
    for (Handler& h : e.handlers)
    {
        bool shadowed = false;
        for (const std::string& p : h.param_names)
            shadowed = shadowed || p == from;
        if (!shadowed)
            rename_ident(h.body.stmts, from, to);
    }
    for (PropDecl& p : e.block_props)
        if (p.init)
            rename_ident(*p.init, from, to);
    for (StateDecl& st : e.states)
    {
        if (st.when)
            rename_ident(*st.when, from, to);
        for (StateChange& ch : st.changes)
            if (ch.value)
                rename_ident(*ch.value, from, to);
    }
    for (ElementPtr& ch : e.children)
        if (ch && !ch->repeat)
            rename_in_element(*ch, from, to);
}

// The repeated block (a range, `for i in 0..n`) that `target` is the element
// of, inside `root`, or null.
Element* range_block_of(Element& root, const Element* target, Element* block = nullptr)
{
    if (&root == target)
        return block;
    Element* inner = root.repeat && root.kind == "for" && !root.repeat_var.empty() && !root.repeat_model
                         ? &root : block;
    for (ElementPtr& ch : root.children)
        if (ch)
            if (Element* found = range_block_of(*ch, target, inner))
                return found;
    return nullptr;
}

} // namespace

bool inherit(Component& d, Component& b, const std::set<std::string>& structs, Diags& diags)
{
    bool ok = true;
    const auto err = [&](Loc l, const std::string& m) {
        diags.error(l, m);
        ok = false;
    };

    if (!d.root || !b.root)
        return true;
    Element& dr = *d.root;
    Element& br = *b.root;

    // ---- what the two declare ------------------------------------------------
    for (const PropDecl& p : d.props)
        if (find_prop(b, p.name))
            err(p.loc, "property '" + p.name + "' is already declared by " + b.name +
                       ", which '" + d.name + "' is based on");
    for (const CallbackDecl& k : d.callbacks)
        for (const CallbackDecl& o : b.callbacks)
            if (o.name == k.name)
                err(k.loc, "signal '" + k.name + "' is already declared by " + b.name);
    // A function of the base's name: an error, unless it says `override` --
    // then it must be called the same way, and the base's is dropped below,
    // so every call of the name, the base's own included, runs this one.
    for (const FuncDecl& f : d.funcs)
    {
        const FuncDecl* base_fn = nullptr;
        for (const FuncDecl& o : b.funcs)
            if (o.name == f.name)
                base_fn = &o;
        if (!f.is_override)
        {
            if (base_fn)
                err(f.loc, "function '" + f.name + "' is already declared by " + b.name +
                           "; write 'override function " + f.name + "' to replace it");
            continue;
        }
        if (!base_fn)
        {
            err(f.loc, "'override function " + f.name + "': " + b.name + " has no function of that name");
            continue;
        }
        if (base_fn->replaceable)
        {
            err(f.loc, "'" + f.name + "' is a property function of " + b.name +
                       ": give it a body as a value ('" + f.name + ": function(...) { }'), not an override");
            continue;
        }
        bool same = f.params.size() == base_fn->params.size();
        for (size_t i = 0; same && i < f.params.size(); ++i)
            same = (f.params[i].inferred && base_fn->params[i].inferred) ||
                   (!f.params[i].inferred && !base_fn->params[i].inferred &&
                    f.params[i].type == base_fn->params[i].type);
        if (same && f.ret_declared != base_fn->ret_declared)
            same = false;
        if (same && f.ret_declared && !(f.ret == base_fn->ret))
            same = false;
        if (!same)
            err(f.loc, "'override function " + f.name + "' is not called as " + b.name + "'s " + f.name +
                       " is: the parameters' types and the return type must be the same");
    }
    for (const SlotDecl& s : d.slots)
        if (find_slot(b, s.name))
            err(s.loc, "slot '" + s.name + "' is already declared by " + b.name);
    for (const EnumItem& i : d.consts)
        for (const EnumItem& o : b.consts)
            if (o.name == i.name)
                err(i.loc, "constant '" + i.name + "' is already declared by " + b.name);
    if (!ok)
        return false;

    // What the base wrote is the base's: its names were checked in its own
    // file, by that file's rules (a control DIL ships may say dil_*).
    for (PropDecl& p : b.props)
        p.from_base = true;
    for (FuncDecl& f : b.funcs)
        f.from_base = true;
    for (CallbackDecl& k : b.callbacks)
        k.from_base = true;
    mark_from_base(br);
    for (Assignment& x : br.props)
        x.from_derived = false;   // the base's own derived values are the base's now

    // ---- ids: the two trees become one ---------------------------------------
    std::vector<std::pair<std::string, Element*>> bids, dids;
    collect_ids(br, bids);
    collect_ids(dr, dids);
    for (const auto& di : dids)
        for (const auto& bi : bids)
            if (bi.first == di.first && bi.second != &br)
                err(di.second->loc, "id '" + di.first + "' is also used inside " + b.name +
                                    ", which '" + d.name + "' is based on; rename yours");
    for (const auto& bi : bids)
        if (bi.second == &br)
            for (const auto& di : dids)
                if (di.second != &dr && di.first == bi.first)
                    err(di.second->loc, "id '" + di.first + "' is the name " + b.name +
                                        " gives its own root; rename yours");
    if (!ok)
        return false;

    // The root has both names, the derived one first.
    if (!dr.id.empty() && dr.id != br.id)
    {
        if (!br.id.empty())
            br.id_aliases.push_back(br.id);
        br.id = dr.id;
    }
    for (const std::string& a : dr.id_aliases)
        br.id_aliases.push_back(a);

    // ---- the root's own values -----------------------------------------------
    // Where the base puts what is written inside an instance of it.
    Element* content = nullptr;
    for (const PropDecl& p : b.props)
        if (p.is_default && p.is_alias && p.alias_prop == "children")
            content = find_by_id(br, p.alias_obj);
    if (!content)
        content = &br;

    const auto slot_holder = [&](const std::string& slot) -> Element* {
        const SlotDecl* s = find_slot(b, slot);
        return s ? find_by_id(br, s->holder) : nullptr;
    };

    std::vector<ElementPtr> given;   // written on the root as elements
    std::vector<std::string> given_slot;

    for (Assignment& a : dr.props)
    {
        a.from_derived = true;   // the user's own, wherever it lands
        // `contentItem: Text { }`
        if (a.value && a.value->kind == ExprKind::StructLit && find_slot(b, a.name) &&
            !structs.count(a.value->text))
        {
            given.push_back(element_from_literal(a, diags));   // dil_ast.h, shared with sema
            given_slot.push_back(a.name);
            continue;
        }

        if (PropDecl* p = find_prop(b, a.name))
        {
            if (p->readonly)
            {
                err(a.loc, "property '" + a.name + "' is readonly in " + b.name);
                continue;
            }
            if (p->is_alias)
            {
                // The alias is the element inside it: the value goes there.
                // (alias_geom is sema's, and still unset here.)
                Element* target = find_by_id(br, p->alias_obj);
                if (!target)
                {
                    err(a.loc, "'" + a.name + "' cannot be given a value here: it stands for " +
                               p->alias_obj + "." + p->alias_prop + "; write a binding");
                    continue;
                }
                a.name = p->alias_prop;
                // Either spelling of the field, as for the root's below.
                const PropSpec* as = element_spec(target->kind, a.name);
                bool replaced = false;
                for (Assignment& t : target->props)
                {
                    const PropSpec* ts = t.name == a.name ? nullptr : element_spec(target->kind, t.name);
                    if (t.name == a.name ||
                        (as && ts && as->sink == ts->sink && std::string(as->field) == ts->field))
                    {
                        t = std::move(a);
                        replaced = true;
                        break;
                    }
                }
                if (!replaced)
                    target->props.push_back(std::move(a));
                continue;
            }
            // `page <=> me.shown` on the derived root is the base's property
            // linked both ways, as `property int page <=> me.shown` declares
            // one: it starts as the other side is, so what the base gave it
            // gives way.
            if (a.twoway)
            {
                p->twoway = std::move(a.value);
                p->init.reset();
            }
            else
                p->init = std::move(a.value);
            p->bind_native.clear();
            // Given here, for everything that uses the derived component.
            p->required = false;
            continue;
        }

        // An element property of the root: the base's own value, if it has one,
        // gives way -- under either spelling: the base's `border.color` is the
        // derived's `borderColor` (dilc review 2026-11-04h: both were kept, and
        // the base's binding recomputed over the derived value).
        const PropSpec* as = element_spec(br.kind, a.name);
        bool replaced = false;
        for (Assignment& t : br.props)
        {
            const PropSpec* ts = t.name == a.name ? nullptr : element_spec(br.kind, t.name);
            if (t.name == a.name ||
                (as && ts && as->sink == ts->sink && std::string(as->field) == ts->field))
            {
                t = std::move(a);
                replaced = true;
                break;
            }
        }
        if (!replaced)
            br.props.push_back(std::move(a));
    }

    // ---- handlers ------------------------------------------------------------
    for (Handler& h : dr.handlers)
    {
        h.from_derived = true;
        Handler* same = nullptr;
        for (Handler& t : br.handlers)
            if (t.name == h.name)
                same = &t;
        if (!same)
        {
            br.handlers.push_back(std::move(h));
            continue;
        }
        // `textFromValue: function(value) { ... }` is what the component answers
        // with, not something that happened: there is one.
        if ((same->function_value || h.function_value) &&
            (same->is_native || h.is_native || has_return(same->body.stmts)))
        {
            err(h.loc, "'" + h.name + "' is also given by " + b.name + ", and a function given as a "
                       "value cannot be run after another that is native C++ or returns; "
                       "give it in one of the two");
            continue;
        }
        std::vector<std::string> base_sees, mine_sees;
        // One handler takes one parameter list: the derived's statements read
        // the signal's values under the names the merged handler gives them.
        // `(n) => ...` on the derived over the base's `(w) => ...` lost `n`
        // (dilc review 2026-10-19).
        {
            // The signal's own names, when it is a component's signal.
            std::vector<std::string> declared;
            if (h.name.size() > 2)
            {
                std::string sig = h.name.substr(2);
                sig[0] = (char)std::tolower((unsigned char)sig[0]);
                for (const Component* c : { &b, &d })
                    for (const CallbackDecl& k : c->callbacks)
                        if (k.name == sig && declared.empty())
                            for (const Param& pm : k.params)
                                declared.push_back(pm.name);
            }
            const std::vector<std::string>& base_names = same->has_param_list ? same->param_names : declared;
            const std::vector<std::string>& mine       = h.has_param_list ? h.param_names : declared;
            base_sees = base_names;
            mine_sees = mine;
            if (!same->has_param_list && h.has_param_list && declared.empty())
            {
                // A built-in signal whose names the base did not write: the
                // derived's list is the merged handler's.
                same->has_param_list = true;
                same->param_names    = h.param_names;
            }
            else if (!h.is_native)   // C++ keeps its names: the emitter hands it the values under them
            {
                rename_params(h.body.stmts, mine, base_names);
                if (!base_names.empty())
                    mine_sees = base_names;
            }
        }

        // Each a body of its own, with its own variables and its own `return`: the
        // base's, then the derived's. As the component goes away it is the other
        // way round, as destructors run: the derived's still finds what it is
        // based on whole.
        std::vector<StmtPtr> first = take_parts(*same, base_sees), then = take_parts(h, mine_sees);
        if (h.name == "Component.onDestruction")
            std::swap(first, then);
        for (StmtPtr& p : then)
            first.push_back(std::move(p));
        same->body.stmts  = std::move(first);
        same->merged      = true;
        same->is_native   = false;
        same->native.clear();
    }

    // ---- what is written inside ----------------------------------------------
    for (ElementPtr& ch : dr.children)
    {
        if (!ch)
            continue;
        const std::string slot = !ch->slot_name.empty() ? ch->slot_name : ch->attached_as;
        if (!slot.empty() && find_slot(b, slot))
        {
            given.push_back(std::move(ch));
            given_slot.push_back(slot);
            continue;
        }
        // `ScrollBar.vertical: ...` and the like belong to the root itself.
        if (!ch->attached_as.empty() || non_visual(ch->kind))
        {
            br.children.push_back(std::move(ch));
            continue;
        }
        content->children.push_back(std::move(ch));
    }

    for (size_t i = 0; i < given.size(); ++i)
    {
        // One slot given twice -- two elements, or a literal and an element
        // -- kept only the last in silence (dilc review 2026-10-19).
        bool twice = false;
        for (size_t k = 0; k < i && !twice; ++k)
            twice = given_slot[k] == given_slot[i];
        if (twice)
        {
            err(given[i]->loc, "slot '" + given_slot[i] + "' is given twice; give it one element");
            continue;
        }
        Element* holder = slot_holder(given_slot[i]);
        if (!holder)
        {
            err(given[i]->loc, "slot '" + given_slot[i] + "' of " + b.name + " has no holder");
            continue;
        }
        // A slot inside the base's repeated block -- ComboBox's `delegate:`,
        // one per row -- reads `index` as an instance's delegate does: the
        // block's own variable, here written under the base's name for it
        // (dilc review 2026-10-19).
        if (Element* blk = range_block_of(br, holder))
        {
            if (blk->repeat_var != "index")
                rename_in_element(*given[i], "index", blk->repeat_var);
            // `slot delegate: rowHolder clicked pick`: the element's clicked
            // runs pick(i), as it does for an instance's delegate.
            const SlotDecl* sd = find_slot(b, given_slot[i]);
            if (sd && !sd->click_fn.empty())
            {
                auto call    = std::make_unique<Expr>();
                call->kind   = ExprKind::Call;
                call->loc    = given[i]->loc;
                call->text   = sd->click_fn;
                auto arg     = std::make_unique<Expr>();
                arg->kind    = ExprKind::Ident;
                arg->loc     = given[i]->loc;
                arg->text    = blk->repeat_var;
                call->a.push_back(std::move(arg));
                auto st      = std::make_unique<Stmt>();
                st->kind     = StmtKind::Expr;
                st->loc      = given[i]->loc;
                st->value    = std::move(call);
                Handler* on  = nullptr;
                for (Handler& h : given[i]->handlers)
                    if (h.name == "onClicked" && !h.is_native)
                        on = &h;
                if (!on)
                {
                    Handler h;
                    h.loc  = given[i]->loc;
                    h.name = "onClicked";
                    given[i]->handlers.push_back(std::move(h));
                    on = &given[i]->handlers.back();
                }
                // After what the handler does, whatever that is: its statements
                // are a part of their own, so a `return` in them leaves them
                // and the row is still picked -- as an instance's delegate,
                // whose pick is connected apart, always was (dilc review
                // 2027-01-01: `if (...) return` left the row unpicked).
                if (!on->merged && !on->body.stmts.empty())
                {
                    on->body.stmts = take_parts(*on, on->has_param_list ? on->param_names
                                                                        : std::vector<std::string>());
                    on->merged     = true;
                }
                on->body.stmts.push_back(std::move(st));
            }
        }
        fill_slot(*holder, std::move(given[i]));
    }

    // ---- states and animation ------------------------------------------------
    if (dr.has_states)
    {
        if (br.has_states)
            err(dr.states_loc, "'" + d.name + "' writes states, and so does " + b.name +
                               "; a component has one set");
        else
        {
            br.states     = std::move(dr.states);
            br.has_states = true;
            br.states_loc = dr.states_loc;
            br.element_states = dr.element_states;
        }
    }
    for (AnimateDecl& a : dr.animates)
        br.animates.push_back(std::move(a));

    if (!ok)
        return false;

    // ---- the merged component ------------------------------------------------
    // The base's declarations, then the derived's. A default property the
    // derived declares wins.
    bool derived_default = false;
    for (const PropDecl& p : d.props)
        derived_default = derived_default || p.is_default;

    std::vector<PropDecl> props = std::move(b.props);
    if (derived_default)
    {
        // The base's own `default property alias x: holder.children` has said
        // all it had to (where the derived's own children went, above) and
        // goes: left as a plain alias of `children` it is no value at all.
        std::vector<PropDecl> kept;
        for (PropDecl& p : props)
        {
            if (p.is_default && p.is_alias && p.alias_prop == "children")
                continue;
            p.is_default = false;
            kept.push_back(std::move(p));
        }
        props = std::move(kept);
    }
    for (PropDecl& p : d.props)
        props.push_back(std::move(p));
    d.props = std::move(props);

    std::vector<CallbackDecl> callbacks = std::move(b.callbacks);
    for (CallbackDecl& k : d.callbacks)
        callbacks.push_back(std::move(k));
    d.callbacks = std::move(callbacks);

    // The base's functions, less the ones the derived overrides.
    std::vector<FuncDecl> funcs;
    for (FuncDecl& o : b.funcs)
    {
        bool overridden = false;
        for (const FuncDecl& f : d.funcs)
            overridden = overridden || (f.is_override && f.name == o.name);
        if (!overridden)
            funcs.push_back(std::move(o));
    }
    for (FuncDecl& f : d.funcs)
    {
        // Once merged it is an ordinary function: one based on THIS component
        // overrides it in its turn only by saying so.
        f.is_override = false;
        funcs.push_back(std::move(f));
    }
    d.funcs = std::move(funcs);

    std::vector<SlotDecl> slots = std::move(b.slots);
    for (SlotDecl& s : d.slots)
        slots.push_back(std::move(s));
    d.slots = std::move(slots);

    std::vector<EnumItem> consts = std::move(b.consts);
    for (EnumItem& i : d.consts)
        consts.push_back(std::move(i));
    d.consts = std::move(consts);

    std::vector<std::string> ancestors = b.ancestors;
    ancestors.push_back(b.name);
    for (std::string& a : d.ancestors)
        ancestors.push_back(std::move(a));
    d.ancestors = std::move(ancestors);

    d.base = b.base;
    br.loc = d.loc;
    br.from_base = dr.id.empty();   // the root carries the derived one's id
    br.derived_root = true;         // ...and what the derived wrote on it is marked from_derived
    d.root = std::move(b.root);
    return true;
}

} // namespace dilc
