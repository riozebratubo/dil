"""v9 stage 5, slice B compiler: `DelegateModel { model; delegate; groups: [
DelegateModelGroup { name; includeByDefault } ]; filterOnGroup }`, compiled into
a dil::GroupModel. The delegate goes to the view whose model it is;
`DelegateModel.in<Group>` and `<group>Index` are read (and in<Group> written) in
it; a group, by its id or as `vm.items`, has count, get, remove, addGroups,
removeGroups and setGroups."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- runtime ----------------------------------------------------------------
m = Patch('dil/runtime/dil_model.h')
m.rep(r'''//-----------------------------------------------------------------------------
// A model in groups (v9 stage 5)
//-----------------------------------------------------------------------------''', r'''//-----------------------------------------------------------------------------
// A model in groups (v9 stage 5)
//-----------------------------------------------------------------------------

// What addGroups, removeGroups and setGroups do to the groups they name.
enum class GroupsHow
{
    Add,
    Remove,
    Set,
};
''')
m.rep(r'''    // Removes rows of group g, from its `at`th, from that group.
    void remove_from(int g, int at, int n)
    {
        std::vector<int> rows;
        int k = 0;
        for (size_t s = 0; s < bits_.size(); ++s)
            if ((bits_[s] >> g) & 1u)
            {
                if (k >= at && k < at + n)
                    rows.push_back((int)s);
                ++k;
            }
        for (int s : rows)
            set_in(s, g, false);
    }''', r'''    // The source row that is group g's ith, or -1.
    int source_in(int g, int i) const
    {
        if (g < 0 || g > 31 || i < 0)
            return -1;
        int k = 0;
        for (size_t s = 0; s < bits_.size(); ++s)
            if ((bits_[s] >> g) & 1u)
            {
                if (k == i)
                    return (int)s;
                ++k;
            }
        return -1;
    }

    // Group g's ith row, or a default row when it has none.
    const Row& group_row(int g, int i) const { return row_at<Row>(src_, source_in(g, i)); }

    // Rows of group g, n of them from its `at`th, joining, leaving or being put
    // in exactly the groups `mask` names. Nobody leaves `items`.
    void change_groups(int g, int at, int n, uint32_t mask, GroupsHow how)
    {
        if (g < 0 || g > 31 || n <= 0)
            return;
        std::vector<int> rows;
        int k = 0;
        for (size_t s = 0; s < bits_.size() && k < at + n; ++s)
            if ((bits_[s] >> g) & 1u)
            {
                if (k >= at)
                    rows.push_back((int)s);
                ++k;
            }
        for (int s : rows)
            for (int b = 1; b < 32; ++b)
            {
                const bool named = (mask >> b) & 1u;
                const bool now   = in(s, b);
                set_in(s, b, how == GroupsHow::Add ? (now || named)
                           : how == GroupsHow::Remove ? (now && !named) : named);
            }
    }

    // Removes rows of group g, from its `at`th, from that group.
    void remove_from(int g, int at, int n) { change_groups(g, at, n, 1u << g, GroupsHow::Remove); }''')
m.rep(r'''    void model_inserted(int first, int last) override
    {
        const int k = last - first + 1;
        bits_.insert(bits_.begin() + first, (size_t)k, defaults_ | 1u);''', r'''    void model_inserted(int first, int last) override
    {
        const int k = last - first + 1;
        bits_.insert(bits_.begin() + first, (size_t)k, defaults_ | 1u);
        ++counts_rev_;   // counts, and where every later row is in its groups''')
# Removals: the map is made whole first -- every index it holds valid for the
# source as it is now -- and the notices follow, last first, so each names where
# its row was among those before it.
m.rep(r'''    void model_removed(int first, int last) override
    {
        const int k = last - first + 1;
        for (size_t i = map_.size(); i-- > 0;)
            if (map_[i] >= first && map_[i] <= last)
            {
                map_.erase(map_.begin() + (long)i);
                this->removed((int)i, (int)i);
            }
        for (int& s : map_)
            if (s > last)
                s -= k;
        bits_.erase(bits_.begin() + first, bits_.begin() + last + 1);
    }''', r'''    void model_removed(int first, int last) override
    {
        std::vector<int> gone;
        drop_rows(map_, first, last, gone);
        bits_.erase(bits_.begin() + first, bits_.begin() + last + 1);
        ++counts_rev_;
        for (size_t j = gone.size(); j-- > 0;)
            this->removed(gone[j], gone[j]);
    }''')
m.rep(r'''    void model_removed(int first, int last) override
    {
        const int k = last - first + 1;
        for (size_t i = map_.size(); i-- > 0;)
            if (map_[i] >= first && map_[i] <= last)
            {
                map_.erase(map_.begin() + (long)i);
                this->removed((int)i, (int)i);
            }
        for (int& s : map_)
            if (s > last)
                s -= k;
    }''', r'''    void model_removed(int first, int last) override
    {
        std::vector<int> gone;
        drop_rows(map_, first, last, gone);
        for (size_t j = gone.size(); j-- > 0;)
            this->removed(gone[j], gone[j]);
    }''')
m.rep(r'''// Three-way comparison, for the compare functions dilc writes for a
// SortFilterModel's rows.''', r'''// Source rows first..last removed from a map of source rows: the positions
// they held go to `gone`, ascending, and the rest close up and renumber.
inline void drop_rows(std::vector<int>& map, int first, int last, std::vector<int>& gone)
{
    const int k = last - first + 1;
    size_t    w = 0;
    for (size_t i = 0; i < map.size(); ++i)
    {
        if (map[i] >= first && map[i] <= last)
            gone.push_back((int)i);
        else
            map[w++] = map[i] > last ? map[i] - k : map[i];
    }
    map.resize(w);
}

// Three-way comparison, for the compare functions dilc writes for a
// SortFilterModel's rows.''')
m.save()

# ---- AST ----------------------------------------------------------------------
a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    int              sf_state  = 0;''', r'''    int              sf_state  = 0;

    // v9 stage 5: a DelegateModel shares the fields above (its rows, its list
    // property, its slots: source, filterOnGroup, groups' revision) and has
    // groups, numbered from 1 as written, the groups a new row joins, and the
    // group a literal filterOnGroup names (-2: worked out while running). A
    // DelegateModelGroup has its name and bit. A block whose model is a
    // DelegateModel names it, for DelegateModel.in<Group> in its delegate.
    std::vector<Element*> dm_groups;
    unsigned         dm_defaults = 0;
    int              dm_filter   = 0;
    std::string      dm_name;
    int              dm_bit      = -1;
    Element*         dm_model    = nullptr;''')
a.rep(r'''    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,
                 // ref_what 'c' 'p' 'n'. A section delegate's `section` is its own property.''', r'''    ViewSection, // ListView.section / previousSection / nextSection: ref_elem the view's block,
                 // ref_what 'c' 'p' 'n'. A section delegate's `section` is its own property.

    // v9 stage 5.
    DelegateGroup, // DelegateModel.in<Group> ('i') or <group>Index ('x') in a delegate:
                   // ref_elem the block, group_bit the group''')
a.rep(r'''    ViewDelay,  // `ListView.delayRemove = v` in a delegate: elem is the view's block
};''', r'''    ViewDelay,  // `ListView.delayRemove = v` in a delegate: elem is the view's block
    DelegateGroup, // `DelegateModel.in<Group> = v` in a delegate: elem the block, group_bit
};''')
a.rep(r'''    const PropDecl* handle_prop   = nullptr;   // Ref::Handle 'p'
};''', r'''    const PropDecl* handle_prop   = nullptr;   // Ref::Handle 'p'
    int             group_bit     = -1;        // v9: a DelegateModel group, Ref::DelegateGroup,
                                               // a group's count and methods
    unsigned        group_mask    = 0;         // the groups addGroups and the rest name
};''')
a.rep(r'''    const PropSpec* spec  = nullptr;

    // Target::Path''', r'''    const PropSpec* spec  = nullptr;
    int             group_bit = -1;    // Target::DelegateGroup

    // Target::Path''')
a.save()

# ---- parser -------------------------------------------------------------------
p = Patch('dil/compiler/dil_parser.cpp')
p.rep(r'''            if ((t.text == "transform" || t.text == "states" || t.text == "transitions") &&
                is_punct(":", 1) && is_punct("[", 2))''', r'''            if ((t.text == "transform" || t.text == "states" || t.text == "transitions" ||
                 t.text == "groups") &&
                is_punct(":", 1) && is_punct("[", 2))''')
p.rep(r'''                            : name == "states" ? std::string("'states' takes a list of State blocks")
                                               : std::string("'transitions' takes a list of "
                                                             "Transition blocks"));''', r'''                            : name == "states" ? std::string("'states' takes a list of State blocks")
                            : name == "groups" ? std::string("'groups' takes a list of "
                                                             "DelegateModelGroup blocks")
                                               : std::string("'transitions' takes a list of "
                                                             "Transition blocks"));''')
p.rep(r'''                 t.text == "delegate" || t.text == "sourceComponent" || peek(2).text == "ListModel" ||''', r'''                 t.text == "delegate" || t.text == "sourceComponent" || peek(2).text == "ListModel" ||
                 peek(2).text == "DelegateModel" || t.text == "groups" ||''')
p.save()

# ---- sema.h -------------------------------------------------------------------
h = Patch('dil/compiler/dil_sema.h')
h.rep(r'''    char sf_what      = 0;       // v9: a SortFilterModel's (elem) 'm' source, 's' sort, 'f' filter''', r'''    char sf_what      = 0;       // v9: a SortFilterModel's (elem) 'm' source, 's' sort, 'f' filter;
                                 // a DelegateModel's 'm' source, 'g' filterOnGroup, 'r' groups (polled)''')
h.save()

# ---- sema ---------------------------------------------------------------------
s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''            views(c, *c.root, inline_models);
            repeaters(c, *c.root, inline_models);''', r'''            delegate_models(c, inline_models);
            views(c, *c.root, inline_models);
            repeaters(c, *c.root, inline_models);''')

# the two elements
s.rep(r'''            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {''', r'''            else if (e->kind == "DelegateModel")
            {
                if (!e->parent)
                    d_.error(e->loc, "a component cannot be a DelegateModel; write one inside it");
                if (e->owning_repeat)
                    d_.error(e->loc, "a DelegateModel inside a repeated block would be one per copy; "
                                     "write it outside the block");
                if (e->id.empty())
                    d_.error(e->loc, "a DelegateModel needs an id, which is how a view names it; or "
                                     "write it as the view's model: DelegateModel { }");
                for (const ElementPtr& ch : e->children)
                    if (ch->kind != "DelegateModelGroup")
                        d_.error(ch->loc, "a DelegateModel holds its delegate and its groups, as in "
                                          "groups: [ DelegateModelGroup { name: \"selected\" } ]");
                e->pseudo = true;
            }
            else if (e->kind == "DelegateModelGroup")
            {
                if (!e->parent || e->parent->kind != "DelegateModel" || e->attached_as != "groups")
                    d_.error(e->loc, "a DelegateModelGroup is one of a DelegateModel's groups, as in "
                                     "groups: [ DelegateModelGroup { name: \"selected\" } ]");
                else
                    delegate_group(*e->parent, *e);
                e->pseudo = true;
            }
            else if (e->kind == "ListModel" || e->kind == "ListElement")
            {''')

# its slots
s.rep(r'''        // v9 stage 3: what DIL creates into each container, and a source slot
        // for each container whose count or children something reads.
        creations(c, info);''', r'''        // v9 stage 5: a DelegateModel's revision, its source, the group it
        // shows, and the revision of its groups, which every count follows.
        for (Element* e : info.elements)
        {
            if (e->kind != "DelegateModel")
                continue;
            Slot rev;
            rev.index        = (int)info.slots.size();
            rev.is_model_rev = true;
            rev.elem         = e;
            e->list_rev_slot = rev.index;
            info.slots.push_back(std::move(rev));
            for (int k = 0; k < 3; ++k)
            {
                Slot sl;
                sl.index      = (int)info.slots.size();
                sl.sf_what    = "mgr"[k];
                sl.elem       = e;
                e->sf_slot[k] = sl.index;
                info.slots.push_back(std::move(sl));
            }
        }

        // v9 stage 3: what DIL creates into each container, and a source slot
        // for each container whose count or children something reads.
        creations(c, info);''')
s.rep(r'''            if (e->kind == "SortFilterModel")
                sort_filter(c, info, *e);''', r'''            if (e->kind == "SortFilterModel")
                sort_filter(c, info, *e);
            else if (e->kind == "DelegateModel")
                delegate_model(c, info, *e);''')
s.rep(r'''                           (s.is_model_rev && (s.prop || (s.elem && s.elem->kind == "SortFilterModel")));''', r'''                           (s.is_model_rev && (s.prop || (s.elem && (s.elem->kind == "SortFilterModel" ||
                                                                     s.elem->kind == "DelegateModel"))));''')
s.rep(r'''        if (s.sf_what)    return std::string(s.sf_what == 'm' ? "the model of " : s.sf_what == 's'
                                                               ? "the order of " : "the filter of ") +
                                 element_name(*s.elem);''', r'''        if (s.sf_what)    return std::string(s.sf_what == 'm' ? "the model of "
                                         : s.sf_what == 's' ? "the order of "
                                         : s.sf_what == 'g' ? "the group shown by "
                                         : s.sf_what == 'r' ? "the groups of " : "the filter of ") +
                                 element_name(*s.elem);''')

# a block over one
s.rep(r'''        if (t.kind == TypeKind::Model && t.elem)
        {
            rep.model_kind = 'm';
            rep.row_type   = *t.elem;
            return;
        }
        d_.error(m.loc, "a repeated block runs over a model''', r'''        if (t.kind == TypeKind::Model && t.elem)
        {
            rep.model_kind = 'm';
            rep.row_type   = *t.elem;
            if (m.ref == Ref::ModelElem && m.ref_elem && m.ref_elem->kind == "DelegateModel")
                rep.dm_model = const_cast<Element*>(m.ref_elem);
            return;
        }
        d_.error(m.loc, "a repeated block runs over a model''')

# the value, and the functions
s.rep(r'''    // A SortFilterModel by its id, as a value.
    Type sort_filter_value(Expr& e, Element& sf, Env& env)
    {
        if (env.comp && env.info)
            sort_filter(*env.comp, *env.info, sf);''', r'''    //-------------------------------------------------------------------------
    // v9 stage 5: DelegateModel
    //-------------------------------------------------------------------------

    // Before views and Repeaters take their delegates: a DelegateModel written
    // as a view's model joins the root under a name, as a ListModel does, and a
    // DelegateModel's delegate becomes the delegate of the view whose model it
    // is -- one view, since the copies are the DelegateModel's.
    void delegate_models(Component& c, int& inline_models)
    {
        std::vector<Element*> users;
        std::vector<Element*> models;
        std::function<void(Element&)> walk = [&](Element& e) {
            if (e.kind == "Component")
                return;   // a template, compiled where it is used
            if (view_kind(e.kind) || e.kind == "Repeater" || e.kind == "Instantiator")
                users.push_back(&e);
            if (e.kind == "DelegateModel")
                models.push_back(&e);
            for (ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch);
        };
        walk(*c.root);

        std::vector<ElementPtr> hoisted;
        for (Element* u : users)
            for (size_t i = 0; i < u->children.size(); ++i)
            {
                if (!u->children[i] || u->children[i]->attached_as != "model" ||
                    u->children[i]->kind != "DelegateModel")
                    continue;
                ElementPtr k = std::move(u->children[i]);
                u->children.erase(u->children.begin() + (long)i);
                --i;
                k->attached_as.clear();
                if (k->id.empty())
                    k->id = "dilModel" + std::to_string(inline_models++);
                bool given = false;
                for (const Assignment& ma : u->props)
                    given = given || ma.name == "model";
                if (given)
                    d_.error(k->loc, "the " + u->kind + "'s model is given twice");
                else
                {
                    Assignment ma;
                    ma.loc        = k->loc;
                    ma.name       = "model";
                    ma.value      = std::make_unique<Expr>();
                    ma.value->kind = ExprKind::Ident;
                    ma.value->loc  = k->loc;
                    ma.value->text = k->id;
                    u->props.push_back(std::move(ma));
                }
                hoisted.push_back(std::move(k));
            }
        for (ElementPtr& k : hoisted)
            c.root->children.push_back(std::move(k));

        std::map<const Element*, const Element*> given_to;
        for (Element* u : users)
        {
            const Assignment* ma = nullptr;
            for (const Assignment& x : u->props)
                if (x.name == "model" && x.value && x.value->kind == ExprKind::Ident)
                    ma = &x;
            if (!ma)
                continue;
            Element* dm = nullptr;
            for (Element* x : models)
                if (x->id == ma->value->text)
                    dm = x;
            if (!dm)
                continue;
            size_t at = dm->children.size();
            for (size_t i = 0; i < dm->children.size(); ++i)
                if (dm->children[i] && dm->children[i]->attached_as == "delegate" && at == dm->children.size())
                    at = i;
            if (given_to.count(dm))
            {
                d_.error(ma->loc, "'" + dm->id + "' gives its delegate to one view, and it is the model "
                                  "of another already");
                continue;
            }
            if (at == dm->children.size())
                continue;   // without a delegate it is a model like any other
            bool own = false;
            for (const ElementPtr& k : u->children)
                own = own || (k && (k->attached_as == "delegate" || (k->repeat && k->kind != "if")));
            if (own)
            {
                d_.error(ma->loc, "the delegate is given twice: '" + dm->id + "' has one, which is this "
                                  "view's");
                continue;
            }
            ElementPtr d = std::move(dm->children[at]);
            dm->children.erase(dm->children.begin() + (long)at);
            u->children.push_back(std::move(d));
            given_to[dm] = u;
        }
        for (Element* dm : models)
            for (size_t i = 0; i < dm->children.size(); ++i)
                if (dm->children[i] && dm->children[i]->attached_as == "delegate")
                {
                    d_.error(dm->children[i]->loc,
                             given_to.count(dm) ? std::string("a DelegateModel has one delegate")
                                                : "'" + dm->id + "' has a delegate for the view whose model "
                                                  "it is, and no ListView, GridView or Repeater names it");
                    dm->children.erase(dm->children.begin() + (long)i);
                    --i;
                }
    }

    // One of a DelegateModel's groups: a literal name, which DelegateModel.in<Name>
    // reads, and whether a new row joins it.
    void delegate_group(Element& dm, Element& g)
    {
        const Assignment* name = nullptr;
        const Assignment* incl = nullptr;
        for (const Assignment& x : g.props)
        {
            if (x.name == "name")
                name = &x;
            else if (x.name == "includeByDefault")
                incl = &x;
            else
                d_.error(x.loc, "a DelegateModelGroup takes a name and includeByDefault; not '" + x.name + "'");
        }
        for (const Handler& hd : g.handlers)
            d_.error(hd.loc, "a DelegateModelGroup has no handlers");
        for (const ElementPtr& ch : g.children)
            d_.error(ch->loc, "a DelegateModelGroup holds no elements");
        if (!name || !name->value || name->value->kind != ExprKind::StringLit || !name->value->op.empty())
        {
            d_.error(name ? name->loc : g.loc, "a DelegateModelGroup's name is a literal, as in "
                                               "name: \"selected\"");
            return;
        }
        const std::string& n = name->value->text;
        bool word = !n.empty() && !(n[0] >= '0' && n[0] <= '9');
        for (char ch : n)
            word = word && ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                            (ch >= '0' && ch <= '9') || ch == '_');
        if (!word)
        {
            d_.error(name->value->loc, "a group's name is a name, as DelegateModel.in<Name> reads it; "
                                       "not '" + n + "'");
            return;
        }
        if (n == "items" || n == "persistedItems")
        {
            d_.error(name->value->loc, "'" + n + "' is DelegateModel's own; name the group something else");
            return;
        }
        if (group_named(dm, n) >= 0)
        {
            d_.error(name->value->loc, "'" + dm.id + "' has two groups named '" + n + "'");
            return;
        }
        if (dm.dm_groups.size() >= 31)
        {
            d_.error(g.loc, "a DelegateModel has at most 31 groups besides items");
            return;
        }
        g.dm_name = n;
        g.dm_bit  = (int)dm.dm_groups.size() + 1;
        dm.dm_groups.push_back(&g);
        if (incl && incl->value)
        {
            if (incl->value->kind != ExprKind::BoolLit)
                d_.error(incl->value->loc, "includeByDefault is a literal: true or false");
            else if (incl->value->bval)
                dm.dm_defaults |= 1u << g.dm_bit;
        }
    }

    // A group of `dm` by name: 0 for items, -1 for none.
    static int group_named(const Element& dm, const std::string& n)
    {
        if (n == "items")
            return 0;
        for (const Element* g : dm.dm_groups)
            if (g->dm_name == n)
                return g->dm_bit;
        return -1;
    }

    static std::string groups_listed(const Element& dm)
    {
        std::string s = "; it has items";
        for (const Element* g : dm.dm_groups)
            s += ", " + g->dm_name;
        return s;
    }

    // A DelegateModel's model and filterOnGroup, checked once, before anything
    // reads it. Its groups were numbered with the elements.
    void delegate_model(Component& c, Info& info, Element& dm)
    {
        if (dm.sf_state == 2)
            return;
        if (dm.sf_state == 1)
        {
            d_.error(dm.loc, "'" + dm.id + "' is its own model");
            return;
        }
        dm.sf_state = 1;
        Assignment* model  = nullptr;
        Assignment* filter = nullptr;
        for (Assignment& x : dm.props)
        {
            if (x.name == "model")
                model = &x;
            else if (x.name == "filterOnGroup")
                filter = &x;
            else if (x.name == "delegate")
                d_.error(x.loc, "'delegate' takes an element, as in delegate: Text { }, or the id of a "
                                "Component written in this component");
            else
                d_.error(x.loc, "a DelegateModel takes model, delegate, groups and filterOnGroup; not '" +
                                x.name + "'");
        }
        for (const Handler& hd : dm.handlers)
            d_.error(hd.loc, "a DelegateModel has no handlers");

        Env env;
        env.comp = &c;
        env.info = &info;
        env.elem = dm.parent;

        if (!model || !model->value)
            d_.error(dm.loc, "a DelegateModel needs a model: a model<T>, a ListModel, a list property "
                             "or a SortFilterModel");
        else
        {
            Slot tmp;
            env.slot = &tmp;
            const Type  t = check(*model->value, env, Type::Unknown);
            const Expr& v = *model->value;
            if (t.kind == TypeKind::Model && t.elem)
                dm.sf_row = *t.elem;
            else if (t.kind == TypeKind::List && t.elem && v.ref == Ref::Prop && v.prop_index >= 0)
            {
                PropDecl& p = c.props[(size_t)v.prop_index];
                p.as_model  = true;
                dm.sf_list  = &p;
                dm.sf_row   = *t.elem;
            }
            else if (t.kind != TypeKind::Unknown)
                d_.error(v.loc, "a DelegateModel's model is a model<T>, a ListModel, a list property or "
                                "a SortFilterModel, not " + type_name(t));
            info.slots[(size_t)dm.sf_slot[0]].deps = std::move(tmp.deps);
        }

        if (filter && filter->value)
        {
            Slot tmp;
            env.slot = &tmp;
            const Type t = check(*filter->value, env, Type::String);
            require_assignable(t, Type::String, filter->value->loc, "'filterOnGroup'");
            const Expr& v = *filter->value;
            if (v.kind == ExprKind::StringLit && v.op.empty())
            {
                dm.dm_filter = group_named(dm, v.text);
                if (dm.dm_filter < 0)
                {
                    d_.error(v.loc, "'" + dm.id + "' has no group '" + v.text + "'" + groups_listed(dm));
                    dm.dm_filter = 0;
                }
            }
            else
                dm.dm_filter = -2;
            info.slots[(size_t)dm.sf_slot[1]].deps = std::move(tmp.deps);
        }
        dm.sf_state = 2;
    }

    // `selected`, a DelegateModelGroup's id, or `vm.items`: the DelegateModel
    // and the group's bit, -1 for a group already reported.
    bool group_ref(const Expr& x, Env& env, Element*& dm, int& bit)
    {
        if (!env.info)
            return false;
        if (x.kind == ExprKind::Ident && !is_local_or_param(env, x.text))
        {
            Element* g = find_id(*env.info, x.text, env.elem);
            if (!g || g->kind != "DelegateModelGroup" || !g->parent || g->parent->kind != "DelegateModel")
                return false;
            dm  = g->parent;
            bit = g->dm_bit;
            return true;
        }
        if (x.kind == ExprKind::Member && x.text == "items" && x.a.size() == 1 &&
            x.a[0]->kind == ExprKind::Ident && !is_local_or_param(env, x.a[0]->text))
        {
            Element* m = find_id(*env.info, x.a[0]->text, env.elem);
            if (!m || m->kind != "DelegateModel")
                return false;
            dm  = m;
            bit = 0;
            return true;
        }
        return false;
    }

    void resolve_dm(Element& dm, Env& env)
    {
        if (env.comp && env.info)
            delegate_model(*env.comp, *env.info, dm);
    }

    // What a group's count and rows follow: the model's rows, and its groups.
    static void group_deps(const Element& dm, Env& env)
    {
        if (!env.slot)
            return;
        if (dm.list_rev_slot >= 0)
            env.slot->deps.push_back(dm.list_rev_slot);
        if (dm.sf_slot[2] >= 0)
            env.slot->deps.push_back(dm.sf_slot[2]);
    }

    // `selected.count`.
    Type group_member(Expr& e, Element& dm, int bit, Env& env)
    {
        resolve_dm(dm, env);
        if (e.text != "count")
        {
            d_.error(e.loc, "a DelegateModelGroup has count, get(i), remove(i, n), addGroups, removeGroups "
                            "and setGroups; not '" + e.text + "'");
            return e.type = Type::Unknown;
        }
        if (bit < 0)
            return e.type = Type::Unknown;
        e.ref       = Ref::ModelCount;
        e.ref_what  = 'g';
        e.ref_elem  = &dm;
        e.group_bit = bit;
        group_deps(dm, env);
        return e.type = Type::Int;
    }

    // `selected.get(i)`, `selected.remove(i, n)`, and adding, removing and
    // setting the groups of a group's rows, named as literals.
    Type group_method(Expr& e, Element& dm, int bit, Env& env)
    {
        resolve_dm(dm, env);
        if (bit < 0)
        {
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        e.callee    = Callee::ElementMethod;
        e.ref_elem  = &dm;
        e.ref_what  = 'G';
        e.group_bit = bit;
        const std::string& m = e.text;
        if (m == "get")
        {
            std::vector<Param> ps(1);
            ps[0].name = "index";
            ps[0].type = Type::Int;
            check_args(e, env, &ps);
            group_deps(dm, env);
            return e.type = dm.sf_row;
        }
        if (m != "remove" && m != "addGroups" && m != "removeGroups" && m != "setGroups")
        {
            d_.error(e.loc, "a DelegateModelGroup has count, get(i), remove(i, n), addGroups(i, n, groups), "
                            "removeGroups(i, n, groups) and setGroups(i, n, groups); not '" + m + "'");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        if (m == "remove")
        {
            if (bit == 0)
                d_.error(e.loc, "every row is in items; remove rows from the model itself");
            e.group_mask = 1u << bit;
        }
        else
        {
            if (e.a.size() < 2 || e.a.size() > 3)
            {
                d_.error(e.loc, "'" + m + "' takes an index, a count and the groups, as in " + m +
                                "(0, 1, \"selected\")");
                check_args(e, env, nullptr);
                return e.type = Type::Unknown;
            }
            const Expr& gs = *e.a.back();
            std::vector<const Expr*> names;
            if (gs.kind == ExprKind::ListLit)
                for (const ExprPtr& x : gs.a)
                    names.push_back(x.get());
            else
                names.push_back(&gs);
            unsigned mask = 0;
            for (const Expr* x : names)
            {
                if (x->kind != ExprKind::StringLit || !x->op.empty())
                {
                    d_.error(x->loc, "the groups are named as literals: \"selected\", or "
                                     "[\"selected\", \"shown\"]");
                    continue;
                }
                const int b = group_named(dm, x->text);
                if (b < 0)
                    d_.error(x->loc, "'" + dm.id + "' has no group '" + x->text + "'" + groups_listed(dm));
                else if (b == 0 && m == "removeGroups")
                    d_.error(x->loc, "every row is in items; it cannot be removed from it");
                else
                    mask |= 1u << b;
            }
            e.group_mask = mask;
            e.a.pop_back();
        }
        if (e.a.size() == 1)
        {
            auto one    = std::make_unique<Expr>();
            one->kind   = ExprKind::Number;
            one->loc    = e.loc;
            one->num    = 1.0;
            one->is_int = true;
            e.a.push_back(std::move(one));
        }
        std::vector<Param> ps(2);
        ps[0].name = "index";
        ps[0].type = Type::Int;
        ps[1].name = "count";
        ps[1].type = Type::Int;
        check_args(e, env, &ps);
        if (env.fn >= 0)
            wrote(env, "changes the groups of '" + dm.id + "'");
        else if (env.slot)
            d_.error(e.loc, "a binding cannot change the groups of '" + dm.id + "'; do it from a handler");
        return e.type = Type::Void;
    }

    // The block around `at` whose model is a DelegateModel.
    static Element* dm_block(const Element* at)
    {
        for (Element* r = at ? at->owning_repeat : nullptr; r; r = r->owning_repeat)
            if (r->dm_model)
                return r;
        return nullptr;
    }

    // `inSelected` or `selectedIndex`: which group, and 'i' or 'x'.
    static bool attached_group(const Element& dm, const std::string& n, int& bit, char& what)
    {
        std::vector<std::pair<std::string, int>> gs = { { "items", 0 } };
        for (const Element* g : dm.dm_groups)
            gs.push_back({ g->dm_name, g->dm_bit });
        for (const auto& g : gs)
        {
            std::string cap = g.first;
            if (cap[0] >= 'a' && cap[0] <= 'z')
                cap[0] = (char)(cap[0] - 'a' + 'A');
            if (n == "in" + cap)
            {
                bit  = g.second;
                what = 'i';
                return true;
            }
            if (n == g.first + "Index")
            {
                bit  = g.second;
                what = 'x';
                return true;
            }
        }
        return false;
    }

    static std::string attached_listed(const Element& dm)
    {
        std::string s = "inItems, itemsIndex";
        for (const Element* g : dm.dm_groups)
        {
            std::string cap = g->dm_name;
            if (cap[0] >= 'a' && cap[0] <= 'z')
                cap[0] = (char)(cap[0] - 'a' + 'A');
            s += ", in" + cap + ", " + g->dm_name + "Index";
        }
        return s;
    }

    // `DelegateModel.inSelected`, `DelegateModel.selectedIndex`, in a delegate.
    Type delegate_attached(Expr& e, Env& env)
    {
        Element* blk = dm_block(env.elem);
        if (!blk)
        {
            d_.error(e.loc, "'DelegateModel." + e.text + "' is read in the delegate of a view whose model "
                            "is a DelegateModel");
            return e.type = Type::Unknown;
        }
        Element& dm = *blk->dm_model;
        resolve_dm(dm, env);
        int  bit  = -1;
        char what = 0;
        if (!attached_group(dm, e.text, bit, what))
        {
            d_.error(e.loc, "a delegate of '" + dm.id + "' reads " + attached_listed(dm) + "; not '" +
                            e.text + "'");
            return e.type = Type::Unknown;
        }
        if (env.slot && blk->repeat_index_slot >= 0)
            env.slot->deps.push_back(blk->repeat_index_slot);
        group_deps(dm, env);
        e.kind      = ExprKind::Ident;
        e.a.clear();
        e.ref       = Ref::DelegateGroup;
        e.ref_elem  = blk;
        e.ref_what  = what;
        e.group_bit = bit;
        return e.type = what == 'i' ? Type::Bool : Type::Int;
    }

    // A SortFilterModel or a DelegateModel by its id, as a value.
    Type sort_filter_value(Expr& e, Element& sf, Env& env)
    {
        if (env.comp && env.info)
        {
            if (sf.kind == "DelegateModel")
                delegate_model(*env.comp, *env.info, sf);
            else
                sort_filter(*env.comp, *env.info, sf);
        }''')
s.rep(r'''                if (lm->kind == "SortFilterModel")
                    return sort_filter_value(e, *lm, env);''', r'''                if (lm->kind == "SortFilterModel" || lm->kind == "DelegateModel")
                    return sort_filter_value(e, *lm, env);''')
s.rep(r'''            if (Element* lm = find_id(*env.info, base.text, env.elem))
                if (lm->kind == "SortFilterModel")
                {
                    if (e.text != "count")
                    {
                        d_.error(e.loc, "a SortFilterModel has count, get(i), mapToSource(i) and "
                                        "mapFromSource(i); not '" + e.text + "'");
                        return e.type = Type::Unknown;
                    }''', r'''            if (Element* lm = find_id(*env.info, base.text, env.elem))
                if (lm->kind == "SortFilterModel" || lm->kind == "DelegateModel")
                {
                    if (e.text != "count")
                    {
                        d_.error(e.loc, lm->kind == "SortFilterModel"
                                            ? "a SortFilterModel has count, get(i), mapToSource(i) and "
                                              "mapFromSource(i); not '" + e.text + "'"
                                            : "a DelegateModel has count, and items and its groups have "
                                              "theirs, as in " + lm->id + ".items.count; not '" + e.text + "'");
                        return e.type = Type::Unknown;
                    }''')
s.rep(r'''        // v9: a field of a delegate's row.
        if (row_member(e, env))
            return e.type;''', r'''        // v9 stage 5: a DelegateModel group's count, by its id or as `vm.items`.
        {
            Element* dm  = nullptr;
            int      bit = -1;
            if (group_ref(base, env, dm, bit))
                return group_member(e, *dm, bit, env);
        }

        // v9: a field of a delegate's row.
        if (row_member(e, env))
            return e.type;''')
s.rep(r'''        // ListView.Beginning ... ListView.SnapPosition, for positionViewAtIndex.''', r'''        // v9 stage 5: DelegateModel.inSelected, in a delegate.
        if (base.text == "DelegateModel" && !find_id(*env.info, base.text, env.elem))
            return delegate_attached(e, env);

        // ListView.Beginning ... ListView.SnapPosition, for positionViewAtIndex.''')
s.rep(r'''        // v9: `card.closed.connect(onClosed)`.
        if ((e.text == "connect" || e.text == "disconnect") && e.object->kind == ExprKind::Member)
            return connect_call(e, env);''', r'''        // v9: `card.closed.connect(onClosed)`.
        if ((e.text == "connect" || e.text == "disconnect") && e.object->kind == ExprKind::Member)
            return connect_call(e, env);

        // v9 stage 5: `selected.remove(0)`, `vm.items.get(i)`.
        {
            Element* dm  = nullptr;
            int      bit = -1;
            if (group_ref(*e.object, env, dm, bit))
                return group_method(e, *dm, bit, env);
        }''')
s.rep(r'''        if (on.kind == "SortFilterModel")
        {
            sort_filter_value(*e.object, on, env);''', r'''        if (on.kind == "DelegateModel")
        {
            d_.error(e.loc, "a DelegateModel's rows are read through its groups, as in " + on.id +
                            ".items.get(i)");
            check_args(e, env, nullptr);
            return e.type = Type::Unknown;
        }
        if (on.kind == "SortFilterModel")
        {
            sort_filter_value(*e.object, on, env);''')
s.rep(r'''        // v9: `ListView.delayRemove = true`, in a delegate's handler.''', r'''        // v9 stage 5: `DelegateModel.inSelected = true`, in a delegate's handler.
        if (s.target->kind == ExprKind::Member && s.target->a[0]->kind == ExprKind::Ident &&
            s.target->a[0]->text == "DelegateModel" && !is_local_or_param(env, "DelegateModel") &&
            !(env.info && find_id(*env.info, "DelegateModel", env.elem)))
        {
            const std::string full = "'DelegateModel." + s.target->text + "'";
            Element* blk = dm_block(env.elem);
            if (!blk)
            {
                d_.error(s.target->loc, full + " is a DelegateModel delegate's");
                return;
            }
            int  bit  = -1;
            char what = 0;
            if (!attached_group(*blk->dm_model, s.target->text, bit, what) || what != 'i')
            {
                d_.error(s.target->loc, "a delegate assigns DelegateModel.in<Group>; " + full + " cannot be");
                return;
            }
            if (bit == 0)
            {
                d_.error(s.target->loc, "every row is in items; " + full + " cannot be assigned");
                return;
            }
            if (s.op != "=")
            {
                d_.error(s.loc, full + " is assigned with =");
                return;
            }
            s.tgt       = Target::DelegateGroup;
            s.elem      = blk;
            s.group_bit = bit;
            wrote(env, "changes a row's groups");
            const Type got = check(*s.value, env, Type::Bool);
            reject_percent(*s.value);
            require_assignable(got, Type::Bool, s.value->loc, full);
            return;
        }

        // v9: `ListView.delayRemove = true`, in a delegate's handler.''')
s.save()

# ---- emit ---------------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''            (s.is_model_rev && (s.prop || (s.elem && s.elem->kind == "SortFilterModel"))))''', r'''            (s.is_model_rev && (s.prop || (s.elem && (s.elem->kind == "SortFilterModel" ||
                                                     s.elem->kind == "DelegateModel")))))''')
e.rep(r'''            if ((e->kind == "ListModel" && e->row_struct) || e->kind == "SortFilterModel")''', r'''            if ((e->kind == "ListModel" && e->row_struct) || e->kind == "SortFilterModel" ||
                e->kind == "DelegateModel")''')
e.rep(r'''                if (e->sf_filter)
                    o << "    static bool dil_keep" << e->index << "_(void* self_, const "
                      << cxx_type(e->sf_row) << "& row_);\n";
            }''', r'''                if (e->sf_filter)
                    o << "    static bool dil_keep" << e->index << "_(void* self_, const "
                      << cxx_type(e->sf_row) << "& row_);\n";
            }
            else if (e->kind == "DelegateModel" && e->sf_row.kind != TypeKind::Unknown)
            {
                o << "    dil::GroupModel<" << cxx_type(e->sf_row) << "> " << e->var
                  << ";   // DelegateModel " << e->id << "\n"
                     "    uint32_t seen_rev_" << e->var << " = 0;\n"
                     "    uint32_t seen_groups_" << e->var << " = 0;\n";
            }''')
e.rep(r'''        for (const Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel" || e->sf_row.kind == TypeKind::Unknown)
                continue;
            if (e->sf_row.st)''', r'''        for (const Element* e : info.elements)
            if (e->kind == "DelegateModel" && e->sf_row.kind != TypeKind::Unknown && e->dm_defaults)
                o << "    " << e->var << ".set_defaults(" << e->dm_defaults << "u);   // the groups a new row joins\n";
        for (const Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel" || e->sf_row.kind == TypeKind::Unknown)
                continue;
            if (e->sf_row.st)''')
e.rep(r'''            if (e->kind != "SortFilterModel" || e->sf_row.kind == TypeKind::Unknown || e->list_rev_slot < 0)
                continue;
            o << "    if (" << e->var << ".revision() != seen_rev_" << e->var << ")\n    {\n"
                 "        seen_rev_" << e->var << " = " << e->var << ".revision();\n"
                 "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)e->list_rev_slot]) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";''', r'''            if ((e->kind != "SortFilterModel" && e->kind != "DelegateModel") ||
                e->sf_row.kind == TypeKind::Unknown || e->list_rev_slot < 0)
                continue;
            o << "    if (" << e->var << ".revision() != seen_rev_" << e->var << ")\n    {\n"
                 "        seen_rev_" << e->var << " = " << e->var << ".revision();\n"
                 "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)e->list_rev_slot]) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
            if (e->kind == "DelegateModel" && e->sf_slot[2] >= 0)
            {
                o << "    if (" << e->var << ".groups_revision() != seen_groups_" << e->var << ")\n    {\n"
                     "        seen_groups_" << e->var << " = " << e->var << ".groups_revision();\n"
                     "        dirty_.or_mask(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)e->sf_slot[2]]) << "]);\n";
                if (moved)
                    o << "        " << moved << " = true;\n";
                o << "    }\n";
            }''')
e.rep(r'''            return sf.sf_filter ? v + ".refilter();" : std::string();
        }''', r'''            if (s.sf_what == 'r')
                return std::string();
            if (s.sf_what == 'g')
            {
                const Assignment* a = assignment_of(sf, "filterOnGroup");
                if (!a || !a->value)
                    return std::string();
                if (sf.dm_filter >= 0)
                    return v + ".set_filter_group(" + std::to_string(sf.dm_filter) + ");";
                return v + ".set_filter_group(" + group_lookup(info, sf) + "(" + ex(*a->value, member) + "));";
            }
            return sf.sf_filter ? v + ".refilter();" : std::string();
        }''')
e.rep(r'''        if (s.sf_what)    return elem + (s.sf_what == 'm' ? ".model" : s.sf_what == 's' ? ".sortBy" : ".filter");''', r'''        if (s.sf_what)    return elem + (s.sf_what == 'm' ? ".model" : s.sf_what == 's' ? ".sortBy"
                                       : s.sf_what == 'g' ? ".filterOnGroup" : s.sf_what == 'r' ? " (groups)"
                                       : ".filter");''')
e.rep(r'''        else if (s.sf_what) d = std::string(s.sf_what == 'm' ? "the model of " : s.sf_what == 's'
                                            ? "the order of " : "the filter of ") + s.elem->var;''', r'''        else if (s.sf_what) d = std::string(s.sf_what == 'm' ? "the model of "
                                            : s.sf_what == 's' ? "the order of "
                                            : s.sf_what == 'g' ? "the group shown by "
                                            : s.sf_what == 'r' ? "the groups of " : "the filter of ") + s.elem->var;''')
e.rep(r'''        case Ref::ViewDelay:
            return k.of(e.ref_elem->parent)''', r'''        case Ref::DelegateGroup:
        {
            const Element&    dm  = *e.ref_elem->dm_model;
            const std::string v   = k.of(&dm) + dm.var;
            const std::string src = v + ".map_to_source(" + k.copy_of(e.ref_elem) + "i_)";
            return v + (e.ref_what == 'i' ? ".in(" : ".index_in(") + src + ", " + std::to_string(e.group_bit) + ")";
        }

        case Ref::ViewDelay:
            return k.of(e.ref_elem->parent)''')
e.rep(r'''        case Target::ViewDelay:
''', r'''        case Target::DelegateGroup:
        {
            const Element&    dm = *s.elem->dm_model;
            const std::string v  = k.of(&dm) + dm.var;
            o << in << v << ".set_in(" << v << ".map_to_source(" << k.copy_of(s.elem) << "i_), " << s.group_bit
              << ", " << ex(*s.value, plain) << ");\n";
            return;
        }

        case Target::ViewDelay:
''')
e.rep(r'''        case Ref::ModelCount:
            if (e.ref_what == 'r')''', r'''        case Ref::ModelCount:
            if (e.ref_what == 'g')
                return k.of(e.ref_elem) + e.ref_elem->var + ".group_count(" + std::to_string(e.group_bit) + ")";
            if (e.ref_what == 'r')''')
e.rep(r'''            // A SortFilterModel's.
            if (e.ref_what == 'S')''', r'''            // A DelegateModel group's.
            if (e.ref_what == 'G')
            {
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                const std::string g = std::to_string(e.group_bit);
                if (e.text == "get")
                    return v + ".group_row(" + g + ", " + args + ")";
                const char* how = e.text == "addGroups" ? "Add" : e.text == "setGroups" ? "Set" : "Remove";
                return v + ".change_groups(" + g + ", " + args + ", " + std::to_string(e.group_mask) +
                       "u, dil::GroupsHow::" + how + ")";
            }

            // A SortFilterModel's.
            if (e.ref_what == 'S')''')
e.rep(r'''    void sort_filter_defs(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        std::vector<std::string> done;''', r'''    // A DelegateModel's groups by name, for a filterOnGroup worked out while
    // running.
    static std::string group_lookup(const Info& info, const Element& dm)
    {
        return "dil_group_" + info.comp->name + "_" + dm.var;
    }

    void sort_filter_defs(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        std::vector<std::string> done;
        for (const Element* dm : info.elements)
        {
            if (dm->kind != "DelegateModel" || dm->dm_filter != -2)
                continue;
            o << "\n// " << dm->id << "'s groups by name; one it does not have is items.\n"
                 "static int " << group_lookup(info, *dm) << "(const std::string& n_)\n{\n";
            for (const Element* g : dm->dm_groups)
                o << "    if (n_ == " << cxx_string(g->dm_name) << ")\n        return " << g->dm_bit << ";\n";
            o << "    return 0;\n}\n";
        }''')
e.save()
print('ok')

# A DelegateModel's groups are data: nothing attaches them.
e = Patch('dil/compiler/dil_emit.cpp')
e.rep(r'''           at == "states" || at == "stateItem";
}''', r'''           at == "states" || at == "stateItem" || at == "groups";
}''')
e.save()
