// DIL v12 -- the registry, the store, trees and Host. See dil_dyn.h and
// dil_host.h; documents are dil_dyn_doc.cpp.

#include "dil/dyn/dil_dyn.h"
#include "dil/dyn/dil_host.h"
#include "dil/runtime/dil_log.h"

#include <limits.h>
#include <stdio.h>

#include <algorithm>
#include <functional>
#include <map>

namespace dil {
namespace dyn {
namespace {

std::vector<const KindDef*>& all()
{
    static std::vector<const KindDef*> v;
    return v;
}

std::map<std::string, std::function<void(const std::string&)>>& actions()
{
    static std::map<std::string, std::function<void(const std::string&)>> m;
    return m;
}

// Any container's children: a layout's, a positioner's, a Rectangle's.
void attach_child(Item& parent, Item* child)
{
    if (std::vector<Item*>* kids = children_of(parent))
    {
        child->parent = &parent;
        kids->push_back(child);
        relayout(&parent);
    }
}

void detach_child(Item& parent, Item* child)
{
    if (std::vector<Item*>* kids = children_of(parent))
    {
        // The last one -- a list's last row going -- without a scan.
        if (!kids->empty() && kids->back() == child)
            kids->pop_back();
        else
            kids->erase(std::remove(kids->begin(), kids->end(), child), kids->end());
        relayout(&parent);
    }
}

// What a template substitutes for a key.
std::string text_of(const json::Value& v)
{
    if (v.is_string())
        return v.str();
    if (v.is_int())
        return std::to_string((long long)v.to_int());
    if (v.is_double())
    {
        // 15 significant digits: every digit a double holds for sure, so
        // 1234567.5 reads 1234567.5 (not %g's 1.23457e+06) and 0.1 stays 0.1.
        char buf[40];
        snprintf(buf, sizeof buf, "%.15g", v.to_double());
        return buf;
    }
    if (v.is_bool())
        return v.to_bool() ? "true" : "false";
    return std::string();
}

} // namespace

//-----------------------------------------------------------------------------
// The registry and actions
//-----------------------------------------------------------------------------

void add_kinds(const KindDef* kinds, int count)
{
    for (int i = 0; i < count; ++i)
    {
        bool replaced = false;
        for (const KindDef*& k : all())
            if (std::string(k->name) == kinds[i].name)
            {
                k        = &kinds[i];
                replaced = true;
            }
        if (!replaced)
            all().push_back(&kinds[i]);
    }
}

void remove_kinds(const KindDef* kinds, int count)
{
    auto& v = all();
    v.erase(std::remove_if(v.begin(), v.end(), [&](const KindDef* k) { return k >= kinds && k < kinds + count; }),
            v.end());
}

const KindDef* find_kind(const std::string& name)
{
    for (const KindDef* k : all())
        if (name == k->name && (k->make_item || k->make_component))
            return k;   // "(common)" makes nothing, and is no element
    return nullptr;
}

const PropDef* find_prop(const KindDef& kind, const std::string& name)
{
    for (const KindDef* k = &kind; k; k = k->base)
        for (int i = 0; i < k->count; ++i)
            if (name == k->props[i].name)
                return &k->props[i];
    return nullptr;
}

const std::vector<const KindDef*>& kinds() { return all(); }

void set_action(const std::string& name, std::function<void(const std::string&)> fn)
{
    if (fn)
        actions()[name] = std::move(fn);
    else
        actions().erase(name);
}

namespace {

bool call_action(const std::string& name, const std::string& node_id)
{
    auto it = actions().find(name);
    if (it == actions().end())
        return false;
    // A copy: the action may register or remove actions, this one included.
    std::function<void(const std::string&)> fn = it->second;
    fn(node_id);
    return true;
}

} // namespace

bool run_action(const std::string& name, const std::string& node_id)
{
    if (call_action(name, node_id))
        return true;
    log_warning("dil", "dyn: no action '%s' (node '%s')", name.c_str(), node_id.c_str());
    return false;
}

//-----------------------------------------------------------------------------
// The store
//-----------------------------------------------------------------------------

Store& store()
{
    // Never destroyed: a Tree that outlives static destruction (a screen held
    // by a global) still unsubscribes from it, and its repeats unlisten from
    // its lists, as it goes.
    static Store* s = new Store;
    return *s;
}

Store::~Store() = default;

void Store::set(const std::string& key, const json::Value& v)
{
    values_[key] = v;
    auto subs = by_key_.find(key);
    if (subs == by_key_.end())
        return;
    // A copy: what runs may subscribe or unsubscribe.
    std::vector<std::function<void()>> fns;
    fns.reserve(subs->second.size());
    for (const auto& s : subs->second)
        fns.push_back(s.second);
    notified_ += (int)fns.size();
    for (auto& f : fns)
        f();
}

const json::Value& Store::get(const std::string& key) const
{
    auto it = values_.find(key);
    return it == values_.end() ? json::Value::null() : it->second;
}

bool Store::has(const std::string& key) const { return values_.count(key) != 0; }

VecModel<json::Value>& Store::list(const std::string& key)
{
    std::unique_ptr<VecModel<json::Value>>& m = lists_[key];
    if (!m)
        m = std::make_unique<VecModel<json::Value>>();
    return *m;
}

int Store::subscribe(const std::string& key, std::function<void()> fn)
{
    const int id = ++next_;
    by_key_[key][id] = std::move(fn);
    key_of_[id]      = key;
    return id;
}

void Store::unsubscribe(int id)
{
    auto k = key_of_.find(id);
    if (k == key_of_.end())
        return;
    auto subs = by_key_.find(k->second);
    if (subs != by_key_.end())
    {
        subs->second.erase(id);
        if (subs->second.empty())
            by_key_.erase(subs);
    }
    key_of_.erase(k);
}

//-----------------------------------------------------------------------------
// Repeats: a template over a list, a copy per row
//-----------------------------------------------------------------------------

struct Tree::Repeat : ModelListener
{
    Tree*                              tree   = nullptr;
    int                                parent = -1;   // the container node
    int                                index  = -1;   // which of the tree's repeats_
    std::string                        key;
    json::Value                        tmpl;
    VecModel<json::Value>*             model  = nullptr;
    std::vector<std::unique_ptr<Tree>> copies;
    // Removed copies: one of their handlers may be what removed them, so they
    // are let go of at the list's next change, or with the tree.
    std::vector<std::unique_ptr<Tree>> gone;
    bool                               warned = false;   // the template's errors said
    bool                               capped = false;   // the node limit reached

    ~Repeat()
    {
        if (model)
            model->unlisten(this);
    }

    std::unique_ptr<Tree> make(int row)
    {
        auto c         = std::make_unique<Tree>(tree->store_);
        c->outer_      = tree;
        c->row_        = model->row(row);
        c->max_nodes   = tree->max_nodes;
        c->max_depth   = tree->max_depth;
        c->base_depth_ = tree->nodes_[(size_t)parent].depth;
        if (tree->total_nodes() >= tree->max_nodes)
        {
            if (!capped)
                log_warning("dil", "dyn: @%s stops at row %d: the document's node limit", key.c_str(), row);
            capped = true;
            return c;
        }
        // The document's own limits, and its depth counted on from the
        // container: a template is no fresh start for a nested document.
        BuildReport rep;
        BuildLimits lim;
        lim.max_nodes = tree->max_nodes;
        lim.max_depth = tree->max_depth;
        build_node(*c, tmpl, -1, "@" + key + "[" + std::to_string(row) + "]", rep, c->base_depth_ + 1, lim);
        // The template is the same for every row: what is wrong with it is said once.
        if (!warned)
            for (const std::string& e : rep.errors)
                log_warning("dil", "dyn: %s", e.c_str());
        warned = warned || !rep.errors.empty();
        return c;
    }

    void show(Tree& c)
    {
        if (tree->into_ && !c.nodes_.empty() && !c.attached())
            c.attach(*tree->nodes_[(size_t)parent].item, tree->owner_, tree->scale_, false);
    }

    void take_down_all()
    {
        for (auto& c : copies)
        {
            if (c->attached())
                c->detach();
            gone.push_back(std::move(c));
        }
        copies.clear();
    }

    void fill()
    {
        for (int i = 0; i < model->count(); ++i)
        {
            copies.push_back(make(i));
            show(*copies.back());
        }
    }

    void model_inserted(int first, int last) override
    {
        gone.clear();
        for (int i = first; i <= last; ++i)
        {
            auto c = make(i);
            show(*c);
            copies.insert(copies.begin() + i, std::move(c));
        }
        if (!append_in_place(first, last))
            tree->order(parent);
    }

    // Rows added at the end of a repeat that is the last thing its container
    // holds -- a list being appended to, the usual case -- go at the end of the
    // container's children as they are: no rebuilding them all (order()), which
    // made appending row by row quadratic.
    bool append_in_place(int first, int last)
    {
        if (last != (int)copies.size() - 1 || !tree->into_)
            return false;
        if (!is_last_slot())
            return false;
        Item&               at   = *tree->nodes_[(size_t)parent].item;
        std::vector<Item*>* kids = children_of(at);
        if (!kids)
            return false;
        for (int i = first; i <= last; ++i)
        {
            Tree& c = *copies[(size_t)i];
            if (!c.attached() || c.nodes_.empty())
                continue;
            Item* root = c.nodes_[0].item;
            root->parent = &at;
            // A component's root is already there: its created list appended
            // it as the copy was shown, so it is among the last few.
            const size_t tail = std::min(kids->size(), (size_t)(last - first + 1));
            if (std::find(kids->end() - (long)tail, kids->end(), root) == kids->end())
                kids->push_back(root);
        }
        relayout(&at);
        bump_content_revision();
        return true;
    }
    void model_removed(int first, int last) override
    {
        gone.clear();
        // The last rows of a repeat that is its container's last slot: each
        // copy's detach() takes its root off the container's end (detach_child
        // pops it), and what is left is in order already -- no order(), which
        // made removing row by row quadratic.
        const bool tail = last >= (int)copies.size() - 1 && is_last_slot() && tree->into_;
        for (int i = std::min(last, (int)copies.size() - 1); i >= first; --i)
        {
            if (copies[(size_t)i]->attached())
                copies[(size_t)i]->detach();
            gone.push_back(std::move(copies[(size_t)i]));
            copies.erase(copies.begin() + i);
        }
        if (tail)
            bump_content_revision();
        else
            tree->order(parent);
    }

    bool is_last_slot() const
    {
        const auto slots = tree->slots_.find(parent);
        return slots != tree->slots_.end() && !slots->second.empty() &&
               slots->second.back() == std::pair<bool, int>(true, index);
    }
    void model_moved(int, int, int) override { model_reset(); }
    void model_changed(int first, int last, uint64_t) override
    {
        // The same nodes, reading the new row.
        for (int i = first; i <= last && i < (int)copies.size(); ++i)
        {
            Tree& c = *copies[(size_t)i];
            c.row_  = model->row(i);
            for (Binding& b : c.bindings_)
                c.evaluate(b);
        }
    }
    void model_reset() override
    {
        gone.clear();
        take_down_all();
        fill();
        tree->order(parent);
    }
    void model_gone(ModelBase*) override
    {
        model = nullptr;
        take_down_all();
    }
};

//-----------------------------------------------------------------------------
// Tree
//-----------------------------------------------------------------------------

Tree::Tree(Store* store) : store_(store ? store : &dyn::store()) {}

void hold(Tree& tree, std::shared_ptr<void> p) { tree.held_.push_back(std::move(p)); }

Tree::~Tree()
{
    for (int id : subs_)
        store_->unsubscribe(id);
    repeats_.clear();   // their copies first: they sit in this tree's containers
    // Components never handed to an owner's list are this tree's to let go of.
    for (Node& n : nodes_)
        if (n.inst && !n.handed && n.drop)
            n.drop(n.inst);
    if (outer_)
        top()->live_ -= (int)nodes_.size();   // the outer tree is alive: it owns this copy
}

Tree* Tree::top()
{
    Tree* t = this;
    while (t->outer_)
        t = t->outer_;
    return t;
}

// Every node of the tree and of its copies, those still being built included
// (a template holding a repeat would otherwise multiply past any limit).
int Tree::total_nodes() const { return const_cast<Tree*>(this)->top()->live_; }

int Tree::add(const std::string& kind_name, int parent, std::string* error)
{
    const KindDef* k = find_kind(kind_name);
    if (!k)
    {
        if (error)
            *error = "no element '" + kind_name + "' (a primitive, or a component the app's DYNAMIC names)";
        return -1;
    }
    if (parent < 0 && !nodes_.empty())
    {
        if (error)
            *error = "a tree has one root";
        return -1;
    }
    if (parent >= (int)nodes_.size() || (parent >= 0 && !nodes_[(size_t)parent].kind->container))
    {
        if (error)
            *error = "'" + std::string(parent >= 0 && parent < (int)nodes_.size()
                                           ? nodes_[(size_t)parent].kind->name : "?") +
                     "' holds no children";
        return -1;
    }
    if (total_nodes() >= max_nodes)
    {
        if (error)
            *error = "more than " + std::to_string(max_nodes) + " nodes";
        return -1;
    }
    Node n;
    n.kind   = k;
    n.parent = parent;
    n.depth  = parent >= 0 ? nodes_[(size_t)parent].depth + 1 : base_depth_ + 1;
    if (k->component)
    {
        n.inst = k->make_component(n.drop);
        n.item = n.inst ? &n.inst->dil_item_() : nullptr;
    }
    else
    {
        owned_.emplace_back(k->make_item());
        n.item = owned_.back().get();
        // A primitive joins its parent now; a component when the tree is shown
        // (through the owner's created list), and order() puts both in place.
        if (parent >= 0)
            attach_child(*nodes_[(size_t)parent].item, n.item);
    }
    if (!n.item)
    {
        if (error)
            *error = "'" + kind_name + "' could not be made";
        return -1;
    }
    nodes_.push_back(std::move(n));
    ++top()->live_;
    const int idx = (int)nodes_.size() - 1;
    if (parent >= 0)
        slots_[parent].push_back({ false, idx });
    return idx;
}

int Tree::add_placeholder(const std::string& what, int parent)
{
    if (parent >= (int)nodes_.size() || (parent >= 0 && !nodes_[(size_t)parent].kind->container))
        parent = -1;
    if ((parent < 0 && !nodes_.empty()) || total_nodes() >= max_nodes)
        return -1;
    // A primitive standing in: what the document wanted, in a colour that says so.
    static const KindDef kPlaceholder = { "Placeholder", false, false, [] { return (Item*)new Text; }, nullptr,
                                          nullptr, 0 };
    Node n;
    n.kind    = &kPlaceholder;
    n.parent  = parent;
    n.depth   = parent >= 0 ? nodes_[(size_t)parent].depth + 1 : base_depth_ + 1;
    Text* t   = new Text;
    t->text   = "[" + what + "]";
    t->color  = Color::rgba(200, 40, 40, 255);
    t->w_mode = SizeMode::Content;
    t->h_mode = SizeMode::Content;
    owned_.emplace_back(t);
    n.item = t;
    if (parent >= 0)
        attach_child(*nodes_[(size_t)parent].item, n.item);
    nodes_.push_back(std::move(n));
    ++top()->live_;
    const int idx = (int)nodes_.size() - 1;
    if (parent >= 0)
        slots_[parent].push_back({ false, idx });
    return idx;
}

void Tree::apply_value(Node& n, const PropDef& p, const Value& v)
{
    if (scale_ <= 0.0f)
        return;   // kept, and written when the tree is shown
    // detach() destroyed the component this node held, and a tree put away
    // lives on (Host::gone_, Repeat::gone) while the store and its lists can
    // still change.
    if (n.inst && n.handed && !into_)
        return;
    Target t{ n.inst ? nullptr : n.item, n.inst, this };
    if (v.px)
    {
        Value dp = v;                // the setter scales a dp; a px is one already
        dp.num   = v.num / scale_;
        dp.off   = v.off / scale_;
        p.set(t, dp, scale_);
    }
    else
        p.set(t, v, scale_);
    // No binding names it: a text, a font, a size may each move the layout.
    if (n.item)
        relayout(n.item);
    bump_content_revision();
    wake_host();
}

bool Tree::set(int node, const std::string& prop, const Value& v, std::string* error)
{
    if (node < 0 || node >= (int)nodes_.size())
        return false;
    Node& n = nodes_[(size_t)node];
    const PropDef* p = find_prop(*n.kind, prop);
    if (!p)
    {
        if (error)
            *error = "'" + std::string(n.kind->name) + "' has no property '" + prop + "'";
        return false;
    }
    if (p->type != v.type && !(p->type == VType::Real && v.type == VType::Int) &&
        !(p->type == VType::Int && v.type == VType::Real) && !(p->type == VType::Size && v.type == VType::Real))
    {
        if (error)
            *error = "'" + prop + "' of '" + std::string(n.kind->name) + "' takes another type";
        return false;
    }
    Value val = v;
    // A real for an int property: the generated setter's (int)v_.num is
    // undefined past an int, so it arrives as a whole number in range (NaN 0).
    if (p->type == VType::Int && v.type == VType::Real)
    {
        const double d = v.num;
        val     = Value::integer(!(d == d) ? 0 : d >= 2147483647.0 ? INT_MAX : d <= -2147483648.0 ? INT_MIN : (int)d);
        val.px  = v.px;
    }
    if (p->type == VType::Size && v.type == VType::Real)
    {
        val    = Value::size(0.0f, (float)v.num);
        val.px = v.px;
    }
    if (p->type == VType::Enum)
    {
        // "Text.WordWrap" or "WordWrap"
        const size_t dot = val.str.rfind('.');
        if (dot != std::string::npos)
            val.str = val.str.substr(dot + 1);
        bool known = false;
        for (int i = 0; i < p->enum_count; ++i)
            known = known || val.str == p->enum_names[i];
        if (!known)
        {
            if (error)
                *error = "'" + prop + "' takes no '" + v.str + "'";
            return false;
        }
    }
    bool replaced = false;
    for (auto& kv : n.values)
        if (kv.first == p)
        {
            kv.second = val;
            replaced  = true;
        }
    if (!replaced)
        n.values.emplace_back(p, val);
    apply_value(n, *p, val);
    return true;
}

void Tree::set_id(int node, const std::string& id)
{
    if (node >= 0 && node < (int)nodes_.size())
        nodes_[(size_t)node].id = id;
}

bool Tree::on(int node, const std::string& signal, const std::string& action, std::string* error)
{
    if (node < 0 || node >= (int)nodes_.size())
        return false;
    const Node& n = nodes_[(size_t)node];
    for (int i = 0; i < n.kind->signal_count; ++i)
        if (signal == n.kind->signals[i].name)
        {
            auto w    = std::make_unique<Wire>();
            w->node   = node;
            w->sig    = &n.kind->signals[i];
            w->action = action;
            wires_.push_back(std::move(w));
            return true;
        }
    if (error)
        *error = "'" + std::string(n.kind->name) + "' has no '" + signal + "' to handle";
    return false;
}

const json::Value& Tree::read(const std::string& key) const
{
    // "@.field": the row's -- this copy's, or the nearest enclosing copy's.
    if (!key.empty() && key[0] == '.')
    {
        const Tree* t = this;
        while (t->row_.is_null() && t->outer_)
            t = t->outer_;
        return key.size() == 1 ? t->row_ : t->row_[key.substr(1)];
    }
    return store_->get(key);
}

bool Tree::bind(int node, const std::string& prop, const std::string& text, std::string* error)
{
    if (node < 0 || node >= (int)nodes_.size())
        return false;
    const PropDef* p = find_prop(*nodes_[(size_t)node].kind, prop);
    if (!p)
    {
        if (error)
            *error = "'" + std::string(nodes_[(size_t)node].kind->name) + "' has no property '" + prop + "'";
        return false;
    }
    Binding b;
    b.node = node;
    b.prop = p;
    if (text.size() > 1 && text[0] == '@' && text.find("{@") == std::string::npos)
    {
        b.whole = true;
        b.parts.push_back({ true, text.substr(1) });
    }
    else
    {
        if (p->type != VType::String)
        {
            if (error)
                *error = "'" + prop + "' takes no template: a template is text";
            return false;
        }
        // "{@a} of {@b}": literal text and keys, alternately.
        size_t at = 0;
        while (at < text.size())
        {
            const size_t open = text.find("{@", at);
            if (open == std::string::npos)
            {
                b.parts.push_back({ false, text.substr(at) });
                break;
            }
            const size_t close = text.find('}', open);
            if (close == std::string::npos)
            {
                if (error)
                    *error = "'" + prop + "': '{@' without '}'";
                return false;
            }
            if (open > at)
                b.parts.push_back({ false, text.substr(at, open - at) });
            b.parts.push_back({ true, text.substr(open + 2, close - open - 2) });
            at = close + 1;
        }
    }
    bindings_.push_back(std::move(b));
    const int idx = (int)bindings_.size() - 1;
    // A row's field changes with the row (the repeat re-evaluates); a key, when set.
    std::vector<std::string> keys;
    for (const auto& part : bindings_.back().parts)
        if (part.first && !part.second.empty() && part.second[0] != '.' &&
            std::find(keys.begin(), keys.end(), part.second) == keys.end())
            keys.push_back(part.second);
    for (const std::string& k : keys)
        subs_.push_back(store_->subscribe(k, [this, idx] { evaluate(bindings_[(size_t)idx]); }));
    evaluate(bindings_.back());
    return true;
}

void Tree::evaluate(Binding& b)
{
    Node& n = nodes_[(size_t)b.node];
    Value v;
    if (b.whole)
    {
        const json::Value& j = read(b.parts[0].second);
        if (j.is_null())
            return;   // nothing there yet: the property keeps what it has
        std::string err;
        if (!convert(j, *b.prop, v, err))
        {
            log_warning("dil", "dyn: @%s: %s", b.parts[0].second.c_str(), err.c_str());
            return;
        }
    }
    else
    {
        std::string s;
        for (const auto& part : b.parts)
            s += part.first ? text_of(read(part.second)) : part.second;
        v = Value::string(s);
    }
    bool replaced = false;
    for (auto& kv : n.values)
        if (kv.first == b.prop)
        {
            kv.second = v;
            replaced  = true;
        }
    if (!replaced)
        n.values.emplace_back(b.prop, v);
    apply_value(n, *b.prop, v);
}

bool Tree::repeat(int parent, const std::string& key, const json::Value& tmpl, std::string* error)
{
    if (parent < 0 || parent >= (int)nodes_.size() || !nodes_[(size_t)parent].kind->container)
    {
        if (error)
            *error = "a repeat goes inside a container";
        return false;
    }
    if (!tmpl.is_object())
    {
        if (error)
            *error = "a repeat needs a \"template\" node";
        return false;
    }
    auto r    = std::make_unique<Repeat>();
    r->tree   = this;
    r->parent = parent;
    r->key    = key;
    r->tmpl   = tmpl;
    r->index  = (int)repeats_.size();
    r->model  = &store_->list(key);
    r->model->listen(r.get());
    for (int i = 0; i < r->model->count(); ++i)
        r->copies.push_back(r->make(i));   // shown when the tree is
    repeats_.push_back(std::move(r));
    slots_[parent].push_back({ true, (int)repeats_.size() - 1 });
    if (into_)
    {
        Repeat& rr = *repeats_.back();
        for (auto& c : rr.copies)
            rr.show(*c);
        order(parent);
    }
    return true;
}

int Tree::copies(int repeat_index) const
{
    return repeat_index >= 0 && repeat_index < (int)repeats_.size()
               ? (int)repeats_[(size_t)repeat_index]->copies.size()
               : 0;
}

Tree* Tree::copy(int repeat_index, int row) const
{
    if (repeat_index < 0 || repeat_index >= (int)repeats_.size())
        return nullptr;
    const auto& c = repeats_[(size_t)repeat_index]->copies;
    return row >= 0 && row < (int)c.size() ? c[(size_t)row].get() : nullptr;
}

// A container's children in the document's order: its nodes, and each
// repeat's copies where the repeat was written.
void Tree::order(int node)
{
    // Not shown: attach() orders every container, and after detach() a node's
    // item can be a destroyed component's.
    if (!into_ || node < 0 || node >= (int)nodes_.size())
        return;
    auto slots = slots_.find(node);
    if (slots == slots_.end())
        return;
    Item& at = *nodes_[(size_t)node].item;
    std::vector<Item*>* kids = children_of(at);
    if (!kids)
        return;
    std::vector<Item*> want;
    for (const auto& s : slots->second)
    {
        if (!s.first)
        {
            const Node& c = nodes_[(size_t)s.second];
            if (!c.inst || c.handed)
                want.push_back(c.item);
        }
        else
            for (const auto& copy : repeats_[(size_t)s.second]->copies)
                if (copy->attached() && !copy->nodes_.empty())
                    want.push_back(copy->nodes_[0].item);
    }
    for (Item* it : want)
        it->parent = &at;
    *kids = std::move(want);
    relayout(&at);
    bump_content_revision();
}

int Tree::find(const std::string& id) const
{
    for (size_t i = 0; i < nodes_.size(); ++i)
        if (nodes_[i].id == id)
            return (int)i;
    return -1;
}

Item* Tree::item(int node) const
{
    return node >= 0 && node < (int)nodes_.size() ? nodes_[(size_t)node].item : nullptr;
}

const KindDef* Tree::kind(int node) const
{
    return node >= 0 && node < (int)nodes_.size() ? nodes_[(size_t)node].kind : nullptr;
}

void Tree::apply_all(float scale)
{
    scale_ = scale;
    for (Node& n : nodes_)
        for (const auto& kv : n.values)
            apply_value(n, *kv.first, kv.second);
    for (auto& r : repeats_)
        for (auto& c : r->copies)
            c->apply_all(scale);
    bump_content_revision();
}

void Tree::attach(Item& into, Component* owner, float scale, bool place_root)
{
    into_  = &into;
    owner_ = owner;
    scale_ = scale;
    const Ctx* ctx = owner && owner->dil_between_.scale > 0.0f ? &owner->dil_between_ : nullptr;
    // Handlers: each wire's ctx is itself, which names its action and node.
    for (auto& w : wires_)
    {
        Node& n = nodes_[(size_t)w->node];
        w->id   = n.id;
        w->tree = this;
        if (n.inst && !n.handed)
            w->sig->connect(n.inst, [](void* c) {
                // The C++ action first, then the Host's onAction; a name
                // neither knows is said once in the log.
                auto*       wire  = static_cast<Wire*>(c);
                Host*       host  = wire->tree->top()->host_;
                const bool  ran   = call_action(wire->action, wire->id);
                const bool  heard = host && host->emit_action(wire->action, wire->id);
                if (!ran && !heard)
                    log_warning("dil", "dyn: no action '%s' (node '%s')", wire->action.c_str(), wire->id.c_str());
            }, w.get());
    }
    for (Node& n : nodes_)
    {
        Item& in = n.parent < 0 ? into : *nodes_[(size_t)n.parent].item;
        if (n.inst)
        {
            if (owner && !n.handed)
            {
                owner->dil_created_.add(n.inst, in, -1, n.drop, ctx);
                n.handed = true;
            }
        }
        else if (n.parent < 0 && place_root)
            attach_child(into, n.item);
    }
    for (auto& r : repeats_)
        for (auto& c : r->copies)
            r->show(*c);
    for (const auto& s : slots_)
        order(s.first);
    apply_all(scale);
}

void Tree::detach()
{
    if (!into_)
        return;
    for (auto& r : repeats_)
        for (auto& c : r->copies)
            if (c->attached())
                c->detach();
    for (Node& n : nodes_)
        if (n.inst && n.handed && owner_)
            owner_->dil_created_.destroy(n.inst);   // out of its container now, freed at the frame's end
    if (!nodes_.empty() && !nodes_[0].inst)
        detach_child(*into_, nodes_[0].item);
    into_ = nullptr;
}

} // namespace dyn

//-----------------------------------------------------------------------------
// Host
//-----------------------------------------------------------------------------

Host::~Host()
{
    // The owner is going too (the Host is its member, and its created list
    // outlives it): the components come out of their containers now, before
    // the tree frees the primitives that hold them.
    if (tree_ && tree_->attached())
        tree_->detach();
    if (alive_)
        *alive_ = nullptr;
}

std::shared_ptr<Host*> Host::alive_token()
{
    if (!alive_)
        alive_ = std::make_shared<Host*>(this);
    return alive_;
}

void Host::set_content(std::unique_ptr<dyn::Tree> tree)
{
    // From C++: whatever `source` was loading is forgotten.
    ++load_seq_;
    source_dirty_ = false;
    status_       = tree ? Ready : Null;
    error_.clear();
    show(std::move(tree));
}

void Host::show(std::unique_ptr<dyn::Tree> tree)
{
    if (tree_)
    {
        if (tree_->attached())
            tree_->detach();
        tree_->host_ = nullptr;
        children.clear();
        gone_.push_back(std::move(tree_));
    }
    tree_ = std::move(tree);
    if (tree_)
        tree_->host_ = this;
    ++rev_;
    // Shown at once when the owner has run a frame, so its components are in
    // its list before the next frame computes and lays it out: the screen
    // around the Host re-lays out with the new content in that same frame.
    if (tree_ && owner && owner->dil_between_.scale > 0.0f)
    {
        scale_ = owner->dil_between_.scale;
        tree_->attach(*this, owner, scale_);
    }
    relayout(this);
    bump_content_revision();   // the screen around the Host lays out again
    wake_host();
}

void Host::set_source(const std::string& s)
{
    if (s == source_)
        return;
    source_       = s;
    source_dirty_ = true;
    tick_if_unreached(this, &Host::deliver_unreached);
    wake_host();
}

bool Host::emit_action(const std::string& name, const std::string& node_id)
{
    if (!on_action)
        return false;
    on_action(action_ctx, name, node_id);
    return true;
}

void Host::finish_load(std::unique_ptr<dyn::Tree> tree, const dyn::BuildReport& report, uint32_t seq)
{
    if (seq != load_seq_)
        return;   // another source, or set_content(), since
    error_ = report.ok() ? std::string() : report.summary();
    if (!tree)
    {
        status_ = Error;   // what was shown stays
        log_warning("dil", "Host: %s: %s", source_.c_str(), error_.c_str());
        wake_host();
        return;
    }
    status_      = Ready;
    fire_loaded_ = true;
    tick_if_unreached(this, &Host::deliver_unreached);
    show(std::move(tree));
}

void Host::load()
{
    source_dirty_ = false;
    const uint32_t seq = ++load_seq_;
    if (source_.empty())
    {
        status_ = Null;
        error_.clear();
        show(nullptr);
        return;
    }
    if (source_.rfind("https://", 0) == 0 || source_.rfind("http://", 0) == 0)
    {
        if (!fetcher_)
        {
            dyn::BuildReport r;
            r.errors.push_back("(network): this Host may not fetch: its source was a literal path when dilc "
                               "compiled it (call allow_network() from C++)");
            finish_load(nullptr, r, seq);
            return;
        }
        status_ = Loading;
        fetcher_(*this, source_, seq);
        return;
    }
    dyn::BuildReport r;
    std::unique_ptr<dyn::Tree> t = dyn::load_asset(source_, r);
    finish_load(std::move(t), r, seq);
}

void Host::deliver()
{
    if (source_dirty_)
        load();
    if (fire_loaded_)
    {
        fire_loaded_ = false;
        if (on_loaded)
            on_loaded(loaded_ctx);
    }
}

void Host::deliver_unreached(Item& it, const Ctx&)
{
    static_cast<Host&>(it).deliver();
}

void Host::tick(const Ctx& c)
{
    gone_.clear();
    deliver();
    if (tree_ && (!tree_->attached() || c.scale != scale_))
    {
        scale_ = c.scale;
        if (!tree_->attached())
            tree_->attach(*this, owner, c.scale);
        else
            tree_->apply_all(c.scale);
    }
    Loader::tick(c);
}

} // namespace dil
