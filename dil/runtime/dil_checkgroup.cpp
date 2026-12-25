// DIL - exclusive checkable controls. See dil_checkgroup.h.
//
// A control is keyed by its own address, so it can say the same thing twice
// without joining twice. The members live in a hash map, whose nodes do not
// move, so a pointer to one stays good while other members join or leave.
// Each group keeps its members, and the checked ones among them, in join
// order. So finding a member, a group's state and the button it shows each
// cost a lookup, not a walk of every checkable in the app. Building a group
// of N used to cost O(N^2), and so did checking all of one (controls review 32).
// Checked members of no group (`autoExclusive` siblings) are kept in a set
// of their own. That set is small (one per radio set), and it is walked to
// find the siblings: an item's parent is read as it is now, never cached.

#include "dil/runtime/dil_checkgroup.h"
#include "dil/runtime/dil_focus.h"

#include <set>
#include <unordered_map>
#include <unordered_set>
#include <utility>
#include <vector>

namespace dil {

namespace {

struct Member
{
    void*       self = nullptr;
    Instance*   inst = nullptr;
    const Item* item = nullptr;
    void      (*set)(void*, bool) = nullptr;
    HandleRef   group{};
    bool        auto_exclusive = false;
    bool        checked = false;
    uint64_t    seq = 0;   // when it first joined: the order a set is walked in
};

struct Group
{
    void*     self = nullptr;
    Instance* inst = nullptr;
    void    (*set_button)(void*, HandleRef) = nullptr;
    void    (*set_state)(void*, int) = nullptr;
    void    (*clicked)(void*, HandleRef) = nullptr;
    bool      exclusive = true;
};

// One group's members, in join order.
using Ordered = std::set<std::pair<uint64_t, void*>>;
struct Set
{
    Ordered all;
    Ordered on;
};

std::unordered_map<const void*, Member>& members()
{
    static std::unordered_map<const void*, Member> m;
    return m;
}

std::unordered_map<uint64_t, Set>& sets()
{
    static std::unordered_map<uint64_t, Set> s;
    return s;
}

// The checked members of no group that answer for their siblings.
std::unordered_set<void*>& loose_on()
{
    static std::unordered_set<void*> s;
    return s;
}

uint64_t g_seq = 0;

// While a group sets all of its members at once (group_check_all), it is
// refreshed once, at the end, not once for each member.
HandleRef g_batch{};

std::vector<Group>& groups()
{
    static std::vector<Group> v;
    return v;
}

uint64_t key_of(HandleRef h) { return ((uint64_t)h.slot << 32) | h.gen; }

Member* find_member(const void* self)
{
    auto& m = members();
    const auto it = m.find(self);
    return it == m.end() ? nullptr : &it->second;
}

const Set* set_of(HandleRef h)
{
    if (h.slot == 0)
        return nullptr;
    const auto& s  = sets();
    const auto  it = s.find(key_of(h));
    return it == s.end() ? nullptr : &it->second;
}

// The member taken out of, and put back into, the sets that answer for it.
// Every change of its `group`, `checked` or `auto_exclusive` goes between the two.
void unindex(const Member& m)
{
    const std::pair<uint64_t, void*> k{ m.seq, m.self };
    if (m.group.slot != 0)
    {
        auto& s  = sets();
        auto  it = s.find(key_of(m.group));
        if (it != s.end())
        {
            it->second.all.erase(k);
            it->second.on.erase(k);
            if (it->second.all.empty())
                s.erase(it);
        }
    }
    loose_on().erase(m.self);
}

void index(const Member& m)
{
    const std::pair<uint64_t, void*> k{ m.seq, m.self };
    if (m.group.slot != 0)
    {
        Set& s = sets()[key_of(m.group)];
        s.all.insert(k);
        if (m.checked)
            s.on.insert(k);
    }
    else if (m.auto_exclusive && m.checked)
    {
        loose_on().insert(m.self);
    }
}

void set_checked(Member& m, bool on)
{
    unindex(m);
    m.checked = on;
    index(m);
}

Group* find_group(HandleRef h)
{
    if (h.slot == 0)
        return nullptr;
    Instance* i = resolve(h);
    if (!i)
        return nullptr;
    for (Group& g : groups())
        if (g.inst == i)
            return &g;
    return nullptr;
}

bool together(const Member& a, const Member& b)
{
    if (&a == &b)
        return false;
    if (a.group.slot != 0 || b.group.slot != 0)
        return a.group == b.group;
    return a.auto_exclusive && b.auto_exclusive && a.item && b.item &&
           a.item->parent == b.item->parent;
}

// 0 none checked, 1 some, 2 all; `on` gets the first checked member, in join order.
int state_of(HandleRef ref, HandleRef* on)
{
    const Set* s = set_of(ref);
    if (!s || s->all.empty() || s->on.empty())
        return 0;
    if (on && on->slot == 0)
        for (const auto& k : s->on)
            if (const Member* m = find_member(k.second); m && m->inst)
            {
                *on = m->inst->dil_handle_();
                break;
            }
    return s->on.size() == s->all.size() ? 2 : 1;
}

void refresh(HandleRef ref)
{
    if (ref.slot != 0 && ref == g_batch)
        return;
    Group* g = find_group(ref);
    if (!g)
        return;
    HandleRef on{};
    const int state = state_of(ref, &on);
    void* const self               = g->self;
    void (*const set_state)(void*, int) = g->set_state;
    if (g->set_button)
        g->set_button(self, on);
    if (set_state && find_group(ref))   // still there: the handler may have destroyed it
        set_state(self, state);
}

void set_each(const std::vector<void*>& who, bool on)
{
    for (void* self : who)
    {
        Member* m = find_member(self);
        if (!m || m->checked == on)
            continue;   // gone, or a handler before it already did it
        set_checked(*m, on);
        if (m->set)
            m->set(self, on);   // `m` may be gone after this
    }
}

// The members of a group, the checked ones or all, in join order.
std::vector<void*> list_of(HandleRef ref, bool checked_only)
{
    std::vector<void*> out;
    if (const Set* s = set_of(ref))
    {
        const Ordered& from = checked_only ? s->on : s->all;
        out.reserve(from.size());
        for (const auto& k : from)
            out.push_back(k.second);
    }
    return out;
}

void only(Member& winner_in)
{
    const Member winner = winner_in;   // a copy: the members may change under set_each()
    const Group* g = find_group(winner.group);
    if (g && !g->exclusive)
        return;
    if (!g && !winner.auto_exclusive)
        return;
    std::vector<void*> off;
    if (winner.group.slot != 0)
    {
        for (void* self : list_of(winner.group, true))
            if (self != winner.self)
                off.push_back(self);
    }
    else
    {
        for (void* self : loose_on())
            if (const Member* m = find_member(self); m && self != winner.self && m->checked &&
                                                     together(*m, winner))
                off.push_back(self);
    }
    set_each(off, false);
}

} // namespace

namespace {
bool        tab_same_set(const Item* a, const Item* b);
const Item* tab_set_checked(const Item* member);
}

void check_sync(void* self, Instance* inst, const Item* item,
                void (*set)(void*, bool), bool checked, bool auto_exclusive,
                HandleRef group)
{
    Member* m = find_member(self);
    if (!auto_exclusive && group.slot == 0)
    {
        if (m)
            check_leave(self);
        return;
    }
    focus::set_tab_sets(&tab_same_set, &tab_set_checked);
    if (!m)
    {
        m       = &members()[self];
        m->self = self;
        m->seq  = ++g_seq;
    }
    else
    {
        unindex(*m);
    }
    const HandleRef was_group = m->group;
    const bool      turned_on = checked && !m->checked;

    m->inst           = inst;
    m->item           = item;
    m->set            = set;
    m->group          = group;
    m->auto_exclusive = auto_exclusive;
    m->checked        = checked;
    index(*m);

    if (turned_on)
        only(*m);
    if (!(was_group == group))
        refresh(was_group);
    refresh(group);
}

void check_clicked(void* self)
{
    Member* m = find_member(self);
    if (!m)
        return;
    if (Group* g = find_group(m->group))
        if (g->clicked && m->inst)
            g->clicked(g->self, m->inst->dil_handle_());
}

bool check_locked(void* self)
{
    const Member* m = find_member(self);
    if (!m || !m->checked)
        return false;
    if (const Group* g = find_group(m->group))
        return g->exclusive;
    return m->auto_exclusive;
}

namespace {

// focus::set_tab_sets()'s two questions, asked by the item a member gives.
const Member* member_of(const Item* item)
{
    if (item)
        for (const auto& kv : members())
            if (kv.second.item == item)
                return &kv.second;
    return nullptr;
}

bool keeps_one(const Member& m)
{
    const Group* g = find_group(m.group);
    return g ? g->exclusive : m.auto_exclusive;
}

bool tab_same_set(const Item* a, const Item* b)
{
    const Member* const ma = member_of(a);
    const Member* const mb = member_of(b);
    return ma && mb && keeps_one(*ma) && together(*ma, *mb);
}

const Item* tab_set_checked(const Item* member)
{
    const Member* const me = member_of(member);
    if (!me || me->checked || !keeps_one(*me))
        return nullptr;
    for (const auto& kv : members())
        if (kv.second.checked && together(*me, kv.second))
            return kv.second.item;
    return nullptr;
}

} // namespace

bool check_peer(void* self, const Item* other)
{
    const Member* me = find_member(self);
    if (!me || !other)
        return false;
    const Group* g = find_group(me->group);
    if (g ? !g->exclusive : !me->auto_exclusive)
        return false;
    for (const auto& kv : members())
        if (kv.second.item == other)
            return together(*me, kv.second);
    return false;
}

void check_leave(void* self)
{
    auto& v  = members();
    auto  it = v.find(self);
    if (it == v.end())
        return;
    const HandleRef g = it->second.group;
    unindex(it->second);
    v.erase(it);
    refresh(g);
}

void group_sync(void* self, Instance* inst,
                void (*set_button)(void*, HandleRef),
                void (*set_state)(void*, int),
                void (*clicked)(void*, HandleRef),
                bool exclusive)
{
    Group* found = nullptr;
    for (Group& g : groups())
        if (g.self == self)
            found = &g;
    if (!found)
    {
        groups().push_back(Group());
        found = &groups().back();
        found->self = self;
    }
    found->inst       = inst;
    found->set_button = set_button;
    found->set_state  = set_state;
    found->clicked    = clicked;
    found->exclusive  = exclusive;
    if (!inst)
        return;
    const HandleRef ref = inst->dil_handle_();
    // Members that joined before the group did -- checked while there was no
    // group to answer to, so only() let them be -- or a group just turned
    // exclusive: one stays on, the last one checked (the last to join with
    // `checked`), as ButtonGroup leaves the last button that checked
    // itself (controls review 24).
    if (exclusive)
    {
        std::vector<void*> on = list_of(ref, true);
        if (on.size() > 1)
        {
            on.pop_back();   // the winner
            set_each(on, false);
        }
    }
    refresh(ref);
}

void group_leave(void* self)
{
    std::vector<Group>& v = groups();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].self == self)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

void group_write_state(void* self, int state)
{
    const Group* g = nullptr;
    for (const Group& it : groups())
        if (it.self == self)
            g = &it;
    if (!g || !g->inst)
        return;
    const HandleRef ref = g->inst->dil_handle_();
    if (state_of(ref, nullptr) == state)
        return;
    // As setting checkState: Unchecked turns every control off -- the checked
    // one of an exclusive group too (it did nothing there) -- and Checked turns
    // all of a group that is not exclusive on. Anything else cannot be: the
    // property goes back to what the controls say, where it used to keep the
    // number written and read "none" over a checked control from then on.
    if (state == 0 || (state == 2 && !g->exclusive))
        group_check_all(self, state == 2);
    else
        refresh(ref);
}

void group_check_all(void* self, bool on)
{
    Instance* inst      = nullptr;
    bool      exclusive = false;
    for (const Group& g : groups())
        if (g.self == self)
        {
            inst      = g.inst;
            exclusive = g.exclusive;
        }
    if (!inst)
        return;
    // An exclusive group keeps one on: checking them all is refused, as
    // writing checkState = Dil.Checked is (group_write_state). set_each()
    // marks each member before its setter runs, so the onCheckedChanged round
    // through check_sync would never see a "turned on" and uncheck the rest:
    // every member stayed on (controls review 24).
    if (on && exclusive)
        return;
    const HandleRef ref = inst->dil_handle_();
    std::vector<void*> turn;
    for (void* m : list_of(ref, false))
        if (const Member* x = find_member(m); x && x->checked != on)
            turn.push_back(m);
    // Refreshed once, when all are set: each member's own check_sync would
    // have refreshed the group -- its button and state, and their bindings --
    // once a member.
    const HandleRef was = g_batch;
    g_batch = ref;
    set_each(turn, on);
    g_batch = was;
    refresh(ref);
}

} // namespace dil
