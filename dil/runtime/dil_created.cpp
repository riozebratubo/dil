// DIL: handles, and what is created while running. See dil.h.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_log.h"

#include <algorithm>
#include <cassert>

namespace dil {

//-----------------------------------------------------------------------------
// Handles
//-----------------------------------------------------------------------------

namespace {

struct Slot
{
    Instance* inst = nullptr;
    uint32_t  gen  = 1;
    uint32_t  next_free = 0;
};

// Constructed on first use, as every registry here is: a component built
// during static initialisation must find it made.
std::vector<Slot>& slots()
{
    static std::vector<Slot> v(1);   // slot 0 is no instance
    return v;
}

uint32_t& free_head()
{
    static uint32_t head = 0;
    return head;
}

} // namespace

HandleRef Instance::dil_handle_()
{
    std::vector<Slot>& v = slots();
    if (handle_slot_ == 0)
    {
        uint32_t at = free_head();
        if (at != 0)
        {
            free_head() = v[at].next_free;
        }
        else
        {
            at = (uint32_t)v.size();
            v.push_back(Slot());
        }
        v[at].inst      = this;
        v[at].next_free = 0;
        handle_slot_    = at;
    }
    HandleRef h;
    h.slot = handle_slot_;
    h.gen  = v[handle_slot_].gen;
    return h;
}

namespace {

// An instance's connections, kept beside it so one never connected costs
// nothing but its dil_connected_ flag: a ring per signal it sends, and the
// ring of what is connected to it as a receiver.
struct Heads
{
    std::vector<sig::Link*> sends;
    sig::Link*              recv = nullptr;
};

std::unordered_map<const Instance*, Heads>& connection_table()
{
    static std::unordered_map<const Instance*, Heads> t;
    return t;
}

// The instance whose rings are being torn down: a listener's destructor that
// connects to it again would make it a new entry that outlives it, for the
// next instance at that address to inherit (review 2026-11-08).
const Instance* g_dropping = nullptr;

void drop_connections(const Instance* i)
{
    auto& t  = connection_table();
    auto  it = t.find(i);
    if (it == t.end())
        return;
    Heads h = std::move(it->second);
    t.erase(it);
    const Instance* const was = g_dropping;
    g_dropping                = i;
    for (sig::Link*& s : h.sends)
        sig::destroy_sender(s);
    sig::destroy_receiver(h.recv);
    g_dropping = was;
}

// A .dil connection: the receiver and its trampoline, in the link.
struct DilConn
{
    SignalFn  fn;
    Instance* to;
};

void dil_conn_fn(sig::Link& l, const void* const* argv)
{
    if (argv == sig::kDrop)
        return;
    const DilConn& k = sig::callable<DilConn>(l);
    k.fn(k.to, *static_cast<const HandleRef*>(argv[0]), argv + 1);
}

// The same from a global's signal, which has no handle to hand over.
void dil_gconn_fn(sig::Link& l, const void* const* argv)
{
    if (argv == sig::kDrop)
        return;
    const DilConn& k = sig::callable<DilConn>(l);
    k.fn(k.to, HandleRef{}, argv + 1);
}

sig::Link* find_conn(sig::Link* s, sig::LinkFn thunk, SignalFn fn, const Instance* to)
{
    if (s)
        for (sig::Link* l = s->next; l != s; l = l->next)
            if ((l->flags & sig::kLive) && l->fn == thunk)
            {
                const DilConn& k = sig::callable<DilConn>(*l);
                if (k.fn == fn && k.to == to)
                    return l;
            }
    return nullptr;
}

} // namespace

void connect_global(GlobalSignal& s, Instance* receiver, SignalFn fn)
{
    if (!receiver || !fn || find_conn(s.dil_head_(), &dil_gconn_fn, fn, receiver))
        return;
    sig::add_link(s.dil_head_(), &dil_gconn_fn, DilConn{ fn, receiver }, sig::receiver_head(receiver));
}

void disconnect_global(GlobalSignal& s, Instance* receiver, SignalFn fn)
{
    if (sig::Link* l = find_conn(s.dil_head_(), &dil_gconn_fn, fn, receiver))
        sig::disconnect_link(l);
}

sig::Link*& signal_head(Instance& sender, int signal)
{
    assert(&sender != g_dropping && "connect to an instance being destroyed");
    sender.dil_connected_ = true;
    Heads& h              = connection_table()[&sender];
    if (h.sends.size() <= (size_t)signal)
        h.sends.resize((size_t)signal + 1, nullptr);
    return h.sends[(size_t)signal];
}

bool signal_has_listeners(const Instance& sender, int signal)
{
    if (!sender.dil_connected_ || signal < 0)
        return false;
    const auto& t  = connection_table();
    const auto  it = t.find(&sender);
    return it != t.end() && it->second.sends.size() > (size_t)signal &&
           sig::sender_has_live(it->second.sends[(size_t)signal]);
}

namespace sig {
Link** receiver_head(Instance* i)
{
    assert(i != g_dropping && "connect to an instance being destroyed");
    i->dil_connected_ = true;
    return &connection_table()[i].recv;
}
} // namespace sig

void connect(HandleRef sender, int signal, Instance* receiver, SignalFn fn)
{
    Instance* from = resolve(sender);
    if (!from || !receiver || !fn || signal < 0)
        return;
    if (find_conn(signal_head(*from, signal), &dil_conn_fn, fn, receiver))
        return;
    sig::Link** rhead = sig::receiver_head(receiver);
    sig::add_link(signal_head(*from, signal), &dil_conn_fn, DilConn{ fn, receiver }, rhead);
}

void disconnect(HandleRef sender, int signal, Instance* receiver, SignalFn fn)
{
    const Instance* from = resolve(sender);
    if (!from || !from->dil_connected_)
        return;
    auto& t  = connection_table();
    auto  it = t.find(from);
    if (it == t.end() || it->second.sends.size() <= (size_t)signal || signal < 0)
        return;
    if (sig::Link* l = find_conn(it->second.sends[(size_t)signal], &dil_conn_fn, fn, receiver))
        sig::disconnect_link(l);
}

// What is connected when the signal is emitted is what hears it: a function
// that connects or disconnects while it runs changes the next emission.
void emit_connected(Instance& sender, int signal, const void** argv)
{
    auto& t  = connection_table();
    auto  it = t.find(&sender);
    if (it == t.end() || it->second.sends.size() <= (size_t)signal || signal < 0)
        return;
    sig::Link* s = it->second.sends[(size_t)signal];
    if (!s || s->next == s)
        return;
    const HandleRef h = sender.dil_handle_();
    argv[0]           = &h;
    sig::emit(s, argv);
}

Instance::~Instance()
{
    if (dil_owner_)
        dil_owner_ = nullptr;
    if (dil_connected_)
        drop_connections(this);
    if (handle_slot_ == 0)
        return;
    std::vector<Slot>& v = slots();
    Slot& s     = v[handle_slot_];
    s.inst      = nullptr;
    ++s.gen;   // every handle taken so far is stale now
    s.next_free = free_head();
    free_head() = handle_slot_;
}

Instance* resolve(HandleRef h)
{
    const std::vector<Slot>& v = slots();
    if (h.slot == 0 || h.slot >= v.size())
        return nullptr;
    const Slot& s = v[h.slot];
    return s.gen == h.gen ? s.inst : nullptr;
}

void destroy(HandleRef h)
{
    Instance* i = resolve(h);
    if (i && i->dil_owner_)
        i->dil_owner_->destroy(i);
}

//-----------------------------------------------------------------------------
// Created
//-----------------------------------------------------------------------------

Created::~Created()
{
    for (Entry& e : items_)
    {
        e.inst->dil_owner_ = nullptr;
        e.drop(e.inst);
    }
}

void Created::bump(const Item* container)
{
    ++rev_all_;
    for (Rev& r : revs_)
        if (r.container == container)
        {
            ++r.rev;
            return;
        }
    revs_.push_back(Rev{ container, 1 });
}

uint32_t Created::revision(const Item* container) const
{
    for (const Rev& r : revs_)
        if (r.container == container)
            return r.rev;
    return 0;
}

// Out of the child list it is in; the entry itself stays.
void Created::take_out(Entry& e)
{
    if (!e.container)
        return;
    // In the overlay: in no child list, only written in the container.
    if (e.inst->dil_in_overlay_())
        return;
    if (std::vector<Item*>* kids = children_of(*e.container))
    {
        Item* item = &e.inst->dil_item_();
        for (size_t i = kids->size(); i-- > 0;)
            if ((*kids)[i] == item)
                kids->erase(kids->begin() + (long)i);
        relayout(e.container);
    }
    e.inst->dil_item_().parent = nullptr;
}

// Into a container's child list: at `index`, counted among all its children,
// or at the end -- unless it is in the overlay (a Window), which the container
// neither places nor paints, and which only remembers being written there.
static void put_in(Item& container, Instance& inst, int index)
{
    if (inst.dil_in_overlay_())
    {
        inst.dil_set_overlay_parent_(&container);
        return;
    }
    Item& item = inst.dil_item_();
    std::vector<Item*>* kids = children_of(container);
    if (!kids)
        return;
    item.parent = &container;
    if (index < 0 || index >= (int)kids->size())
        kids->push_back(&item);
    else
        kids->insert(kids->begin() + index, &item);
    relayout(&container);
}

// Whether `container` is `inst`'s item or inside it: a parent there would make
// the tree a loop, which every walk to the root would go round for ever (review
// 2026-11-02f: two boxes put in each other's slot hung the first hover). SplitView
// refuses it the same way.
static bool inside_own(Instance& inst, const Item& container)
{
    if (inst.dil_in_overlay_())
        return false;   // in no child list: no loop to make
    const Item* const item = &inst.dil_item_();
    int depth = 0;
    for (const Item* p = &container; p && depth < 4096; p = p->parent, ++depth)
        if (p == item)
            return true;
    return false;
}

static bool refuse_loop(Instance& inst, const Item& container)
{
    if (!inside_own(inst, container))
        return false;
    log_warning("dil", "%s.parent: that container is inside it already; it stays where it is",
                inst.dil_type_name_());
    return true;
}

HandleRef Created::add(Instance* inst, Item& container, int index, void (*drop)(Instance*),
                       const Ctx* c)
{
    Entry e;
    e.inst      = inst;
    e.container = &container;
    e.drop      = drop;
    inst->dil_owner_ = this;
    items_.push_back(e);
    put_in(container, *inst, index);
    bump(&container);
    if (wake_)
        wake_->mark();   // a component at rest has something to drive now
    inst->dil_wake_.link(wake_);
    if (c)
        inst->dil_attach_(c);
    want_next_frame();
    return inst->dil_handle_();
}

void Created::destroy(Instance* inst)
{
    for (Entry& e : items_)
        if (e.inst == inst && !e.dying)
        {
            e.dying    = true;
            any_dying_ = true;
            take_out(e);
            bump(e.container);
            want_next_frame();
            return;
        }
}

void Created::move(Instance* inst, Item& container, int index)
{
    if (refuse_loop(*inst, container))
        return;
    for (Entry& e : items_)
        if (e.inst == inst && !e.dying)
        {
            take_out(e);
            bump(e.container);
            e.container = &container;
            put_in(container, *inst, index);
            bump(&container);
            want_next_frame();
            return;
        }
}

void Created::adopt(Instance* inst, Item& container, int index)
{
    Created* from = inst->dil_owner_;
    if (!from || refuse_loop(*inst, container))
        return;
    if (from == this)
    {
        move(inst, container, index);
        return;
    }
    for (size_t i = 0; i < from->items_.size(); ++i)
    {
        Entry e = from->items_[i];
        if (e.inst != inst || e.dying)
            continue;
        take_out(e);
        from->bump(e.container);
        from->items_.erase(from->items_.begin() + (long)i);
        e.container      = &container;
        inst->dil_owner_ = this;
        // Its Wake is held by its new owner now: still linked to the old
        // one, a change in it marked a component that no longer drives it
        // -- and, once that component was destroyed, wrote into freed
        // memory (review 2026-11-06).
        inst->dil_wake_.link(wake_);
        if (wake_)
            wake_->mark();
        items_.push_back(e);
        put_in(container, *inst, index);
        bump(&container);
        want_next_frame();
        return;
    }
}

void reparent(HandleRef h, Created& to, Item& container, int index)
{
    if (Instance* i = resolve(h))
        to.adopt(i, container, index);
}

int Created::count(const Item* container) const
{
    int n = 0;
    for (const Entry& e : items_)
        if (e.container == container && !e.dying)
            ++n;
    return n;
}

// In the order the container holds them, which an index given to create() or
// a move decides, not the order they were made in.
void Created::children(const Item* container, std::vector<HandleRef>& out) const
{
    out.clear();
    const std::vector<Item*>* kids = container ? container->child_list() : nullptr;
    if (!kids)
        return;
    for (const Item* k : *kids)
        for (const Entry& e : items_)
            if (e.container == container && !e.dying && &e.inst->dil_item_() == k)
            {
                out.push_back(e.inst->dil_handle_());
                break;
            }
}

void Created::refill(Item& container) const
{
    for (const Entry& e : items_)
        if (e.container == &container && !e.dying)
            put_in(container, *e.inst, -1);
}

void Created::reap()
{
    if (!any_dying_)
        return;
    any_dying_ = false;
    // Out of the list first, then destroyed: an instance's destructor may
    // destroy what it created in turn, which reaches back into lists.
    // One pass, the living kept in order: erasing each one that went made
    // letting a few thousand go at once quadratic (review 2026-11-04).
    std::vector<Entry> gone;
    size_t             w = 0;
    for (size_t i = 0; i < items_.size(); ++i)
    {
        if (items_[i].dying)
            gone.push_back(items_[i]);
        else
            items_[w++] = items_[i];
    }
    items_.resize(w);
    for (Entry& e : gone)
    {
        e.inst->dil_owner_ = nullptr;
        e.drop(e.inst);
    }
}

// Every walk below is by index, re-reading the size, and holds the instance
// rather than its entry: what runs -- an animation's onFinished in a step, a
// handler it signals -- may create into this very list, which moves the
// entries (review 2026-11-02f: a created card whose fade's onFinished made
// its owner create more crashed in sync_all's range-for).
void Created::attach_all(const Ctx* c)
{
    for (size_t i = 0; i < items_.size(); ++i)
        items_[i].inst->dil_attach_(c);
}

// A created instance's animations advance here, with its sync: after the
// frame's input, before its recompute, which is early enough to be seen in it.
void Created::sync_all(const Ctx& c)
{
    // What destroy() marked where nothing ran this list's end of frame -- inside
    // a component whose holder has nothing of its own to run then -- goes now.
    reap();
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying)
        {
            Instance* const inst = items_[i].inst;
            inst->dil_step_anims_(c);
            inst->dil_sync_(c);
        }
}

void Created::share_all(const uint64_t* dirty)
{
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying)
            items_[i].inst->dil_share_dirty_(dirty);
}

bool Created::flush_all(const Ctx& c, int level)
{
    bool need = false;
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying && items_[i].inst->dil_flush_(c, level))
            need = true;
    return need;
}

bool Created::poll_all()
{
    bool moved = false;
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying && items_[i].inst->dil_poll_scroll_())
            moved = true;
    return moved;
}

bool Created::pending_all() const
{
    if (any_dying_)
        return true;
    for (const Entry& e : items_)
        if (e.inst->dil_pending_())
            return true;
    return false;
}

bool Created::watch_due_all() const
{
    for (const Entry& e : items_)
        if (!e.dying && e.inst->dil_watch_due_())
            return true;
    return false;
}

void Created::run_changed_all(const Ctx& c)
{
    // By index: a handler may create more.
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying)
            items_[i].inst->dil_run_changed_(c);
}

bool Created::run_later_all(const Ctx& c)
{
    // The end of the frame: what destroy() marked goes now, before any
    // function Dil.callLater() queued can mark more.
    reap();
    bool ran = false;
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying)
            if (items_[i].inst->dil_run_later_(c))
                ran = true;
    return ran;
}

bool Created::step_all(const Ctx& c)
{
    bool moved = false;
    for (size_t i = 0; i < items_.size(); ++i)
        if (!items_[i].dying && items_[i].inst->dil_step_anims_(c))
            moved = true;
    return moved;
}

int Created::passes_all() const
{
    int n = 0;
    for (const Entry& e : items_)
    {
        const int p = e.inst->dil_passes_();
        if (p > n)
            n = p;
    }
    return n;
}

} // namespace dil
