// DIL - signals and slots for C++: the rings, the pool, deferred freeing,
// and emits from other threads. See dil_signal.h.
#include "dil/runtime/dil_signal.h"

#include <cassert>
#include <memory>
#include <thread>
#include <unordered_map>

namespace dil {
namespace sig {

namespace {

// ---- the pool (frame thread) ------------------------------------------------

Link* g_free = nullptr;

// Emits on the stack, all signals together: while there is one, nothing is
// freed -- a dead link stays on its sender's ring so a walk can step over it.
int   g_emit_depth = 0;
Link* g_pending    = nullptr;   // dead links and orphaned sentinels, through rnext

void grow()
{
    constexpr int kChunk = 64;   // 4 KB
    Link* chunk = new Link[kChunk];
    for (int i = kChunk - 1; i >= 0; --i)
    {
        chunk[i].next = g_free;
        g_free        = &chunk[i];
    }
}

void free_link(Link* l)
{
    ++l->gen;   // a Connection still naming it no longer matches
    l->flags = 0;
    l->fn    = nullptr;
    l->prev = l->rnext = l->rprev = nullptr;
    l->store[0] = l->store[1] = nullptr;
    l->next = g_free;
    g_free  = l;
}

void unlink_sender(Link* l)
{
    l->prev->next = l->next;
    l->next->prev = l->prev;
    l->next = l->prev = nullptr;
}

void unlink_receiver(Link* l)
{
    if (!l->rnext)
        return;
    l->rprev->rnext = l->rnext;
    l->rnext->rprev = l->rprev;
    l->rnext = l->rprev = nullptr;
}

void drop(Link* l)
{
    if (l->fn)
        l->fn(*l, kDrop);
}

void push_pending(Link* l)
{
    l->rnext  = g_pending;
    g_pending = l;
}

// What waited for the last emit to return: the dead links first, off their
// rings, then the sentinels of signals destroyed meanwhile. Dropping a
// callable may run a destructor that disconnects more, destroys a signal or
// emits: it does so with freeing held off, as inside an emit, so a sentinel
// that dead links of this round still stand on is not freed under them
// (review 2026-11-08: a listener capturing the last shared_ptr to the
// signal's owner cycled the pool). What it adds is swept in a next round.
void sweep()
{
    ++g_emit_depth;
    while (g_pending)
    {
        Link* list = g_pending;
        g_pending  = nullptr;
        Link* sentinels = nullptr;
        while (list)
        {
            Link* l = list;
            list    = l->rnext;
            l->rnext = nullptr;
            if (l->flags & kSentinel)
            {
                l->rnext  = sentinels;
                sentinels = l;
                continue;
            }
            unlink_sender(l);
            drop(l);
            free_link(l);
        }
        while (sentinels)
        {
            Link* s   = sentinels;
            sentinels = s->rnext;
            free_link(s);
        }
    }
    --g_emit_depth;
}


// ---- emits from other threads -------------------------------------------------

struct Posted
{
    int      pending = 0;
    uint32_t epoch   = 0;   // bumped when the signal at this address goes
};

// Who has emits on their way. Constant-initialised and never destroyed: a
// worker may reach it first (no function-local static: dil/CMakeLists.txt
// builds without thread-safe statics), and a delivery still queued at exit,
// or a static GlobalSignal going then, may reach it after every other static
// is gone (review 2026-11-08). A spin lock: held for a hash lookup, and only
// by emits off the frame thread.
struct PostedRegistry
{
    std::atomic<bool>                        busy{ false };
    std::unordered_map<const void*, Posted>* map = nullptr;   // made on first use, never freed
};
PostedRegistry g_registry;

struct PostedLock
{
    PostedLock()
    {
        while (g_registry.busy.exchange(true, std::memory_order_acquire))
            std::this_thread::yield();
    }
    ~PostedLock() { g_registry.busy.store(false, std::memory_order_release); }
    PostedLock(const PostedLock&)            = delete;
    PostedLock& operator=(const PostedLock&) = delete;
};

// Under the lock.
std::unordered_map<const void*, Posted>& posted()
{
    if (!g_registry.map)
        g_registry.map = new std::unordered_map<const void*, Posted>();
    return *g_registry.map;
}

} // namespace

Hold::Hold() { ++g_emit_depth; }
Hold::~Hold()
{
    if (--g_emit_depth == 0 && g_pending)
        sweep();
}

std::atomic<int> g_posted_emits{ 0 };


Link* alloc_link()
{
    if (!g_free)
        grow();
    Link* l = g_free;
    g_free  = l->next;
    l->next = nullptr;
    return l;
}

Link* sentinel_of(Link*& head)
{
    if (!head)
    {
        Link* s  = alloc_link();
        s->flags = kSentinel;
        s->next = s->prev = s;
        s->rnext = s->rprev = s;
        head = s;
    }
    return head;
}

void connect_link(Link*& sender_head, Link* l, Link** receiver_head)
{
    Link* s       = sentinel_of(sender_head);
    l->flags      = kLive;
    l->next       = s;
    l->prev       = s->prev;
    s->prev->next = l;
    s->prev       = l;
    if (receiver_head)
    {
        Link* r         = sentinel_of(*receiver_head);
        l->rnext        = r;
        l->rprev        = r->rprev;
        r->rprev->rnext = l;
        r->rprev        = l;
    }
}

void disconnect_link(Link* l)
{
    if (!(l->flags & kLive))
        return;
    l->flags &= (uint16_t)~kLive;
    unlink_receiver(l);
    if (g_emit_depth > 0)
    {
        push_pending(l);   // a walk may be standing on it
        return;
    }
    unlink_sender(l);
    drop(l);
    free_link(l);
}

// Both hold freeing off for the whole walk, as an emit does: a listener's
// callable dropped as the walk goes may disconnect the next link, whose
// `next` the walk was about to follow into the free list (review 2026-11-08).
// What they disconnect is swept when they return.
void destroy_sender(Link*& head)
{
    Link* s = head;
    if (!s)
        return;
    head = nullptr;
    Hold hold;
    for (Link* l = s->next; l != s;)
    {
        Link* next = l->next;
        disconnect_link(l);
        l = next;
    }
    while (s->rnext != s)   // signals forwarding into this one
        disconnect_link(s->rnext);
    s->flags |= kOrphan;
    push_pending(s);   // after its links, which still stand on it
}

// disconnect_all(): the signal stays, so its sentinel does, and with it the
// signals that forward into this one -- those are the other signals'
// connections, not this one's (it went through destroy_sender, and a
// `a.connect(b)` stopped for good the first time b dropped its listeners).
void disconnect_sender(Link* s)
{
    if (!s)
        return;
    Hold hold;
    for (Link* l = s->next; l != s;)
    {
        Link* next = l->next;
        disconnect_link(l);
        l = next;
    }
}

void destroy_receiver(Link*& head)
{
    Link* r = head;
    if (!r)
        return;
    head = nullptr;
    Hold hold;
    while (r->rnext != r)
        disconnect_link(r->rnext);   // takes it off this ring
    free_link(r);   // a receiver's ring is never walked by an emit
}

bool sender_has_live(const Link* head)
{
    if (!head)
        return false;
    for (const Link* l = head->next; l != head; l = l->next)
        if (l->flags & kLive)
            return true;
    return false;
}

void raw_link_fn(Link&, const void* const*) {}   // nothing to drop; called through an invoker

Link* connect_raw(Link*& sender_head, void* ctx, RawFn fn, Link** receiver_head)
{
    assert(on_frame_thread() && "dil::Signal: connect on the frame thread");
    if (Link* s = sender_head)
        for (Link* l = s->next; l != s; l = l->next)
            if ((l->flags & kLive) && (l->flags & kRaw) && l->store[0] == ctx &&
                l->store[1] == reinterpret_cast<void*>(fn))
                return l;
    claim_frame_thread();
    Link* l     = alloc_link();
    l->fn       = &raw_link_fn;
    l->store[0] = ctx;
    l->store[1] = reinterpret_cast<void*>(fn);
    connect_link(sender_head, l, receiver_head);
    l->flags |= kRaw;
    return l;
}

void disconnect_raw(Link* s, void* ctx, RawFn fn)
{
    if (!s)
        return;
    for (Link* l = s->next; l != s; l = l->next)
        if ((l->flags & kLive) && (l->flags & kRaw) && l->store[0] == ctx &&
            l->store[1] == reinterpret_cast<void*>(fn))
        {
            disconnect_link(l);
            return;
        }
}

void emit(Link* s, const void* const* argv, RawInvoker inv)
{
    if (s->next == s)
        return;
    Hold depth;
    Link* const last = s->prev;   // connected from here on: the next emit's
    for (Link* l = s->next;; l = l->next)
    {
        if (l->flags & kLive)
        {
            if (!(l->flags & kRaw))
                l->fn(*l, argv);
            else if (inv)
                inv(l->store[0], reinterpret_cast<RawFn>(l->store[1]), argv);
        }
        if (l == last)
            break;
    }
}

std::function<void()> watch_posted(const void* owner, std::function<void()> deliver)
{
    uint32_t epoch;
    {
        PostedLock hold;
        Posted& p = posted()[owner];
        ++p.pending;
        epoch = p.epoch;
        g_posted_emits.fetch_add(1, std::memory_order_relaxed);
    }
    // Its count is given back when the delivery goes -- run, or dropped
    // unrun with the queue (dil::cancel_all_timers): undone only on the run,
    // a dropped one kept every later ~SignalBase on the lock (review
    // 2026-11-08). The std::function is copied, so the token is shared.
    struct Token
    {
        const void* owner;
        uint32_t    epoch;
        Token(const void* o, uint32_t e)
            : owner(o)
            , epoch(e)
        {
        }
        Token(const Token&)            = delete;
        Token& operator=(const Token&) = delete;
        bool alive() const
        {
            PostedLock hold;
            auto it = posted().find(owner);
            return it != posted().end() && it->second.epoch == epoch;
        }
        ~Token()
        {
            PostedLock hold;
            auto it = posted().find(owner);
            if (it != posted().end() && --it->second.pending == 0)
                posted().erase(it);
            g_posted_emits.fetch_sub(1, std::memory_order_relaxed);
        }
    };
    auto token = std::make_shared<Token>(owner, epoch);
    return [token, deliver = std::move(deliver)]() {
        if (token->alive())
            deliver();
    };
}

void signal_destroyed_slow(const void* owner)
{
    PostedLock hold;
    auto it = posted().find(owner);
    if (it != posted().end())
        ++it->second.epoch;
}

Link** receiver_head(const Receiver* r) { return &r->head_; }

} // namespace sig
} // namespace dil
