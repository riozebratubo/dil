// DIL - signals and slots for C++, easy and close to free.
//
//     struct Thermostat
//     {
//         dil::Signal<double>            changed;      // 8 bytes; emitting to nobody is one test
//         dil::Signal<int, std::string>  failed;
//     };
//
//     Thermostat t;
//     t.changed.connect([](double c) { printf("%.1f\n", c); });          // lives as long as t
//     t.changed.connect(&panel, &Panel::show);                            // dropped when panel goes
//     t.failed.connect(&panel, [&](int code) { ... });                    // fewer arguments: fine
//     dil::ScopedConnection c = t.changed.connect([&](double) { ... });   // dropped with c
//     t.changed.connect(other.changed);                                    // signal to signal
//     t.changed.connect([](double) { ... }, dil::queued);                  // the next frame
//     t.changed(21.5);                                                     // emit
//
// A listener is anything callable with the signal's arguments, or with the
// first few of them: a lambda with or without captures, a function, an
// object's member function. One whose captures fit in 16 bytes (`this` and one
// more) is stored in its connection; a bigger one is allocated. A connection
// is one 64-byte link from a pool, so connecting allocates nothing once the
// pool has grown to what the app uses.
//
// A receiver -- what `connect(receiver, ...)` names -- is a dil::Receiver (an
// 8-byte base), a DIL component, or anything else. When a Receiver or a
// component goes, its connections go with it; a plain
// object is not watched, so keep its Connection and disconnect it yourself.
//
// The frame thread. Connecting, disconnecting and emitting are the frame
// thread's, like everything a .dil touches. A signal emitted on any other
// thread is delivered on the frame thread at the top of the next frame
// (dil::post), with its arguments copied -- AutoConnection -- and not at
// all if the signal is gone by then. That is a post per emit, listened to or
// not (a worker cannot look at who listens): "emitting to nobody is one test"
// holds on the frame thread.
//
// Emitting calls the listeners connected when it starts, in the order they
// connected. A listener may connect (heard from the next emit), disconnect
// itself or any other (not called if it has not been), and destroy the
// signal's owner or a receiver: nothing is freed until the outermost emit on
// the frame thread returns.
#pragma once

#include <atomic>
#include <thread>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <new>
#include <tuple>
#include <type_traits>
#include <utility>

// MSVC gives only the first empty base no room unless told: without this a
// Signal (a ring pointer and two empty bases) would be 16 bytes, not 8.
#if defined(_MSC_VER)
#define DIL_EMPTY_BASES __declspec(empty_bases)
#else
#define DIL_EMPTY_BASES
#endif

namespace dil {

// dil_after.h's: runs a task on the frame thread at the top of the next frame.
void post(std::function<void()> fn);

class Instance;
class Receiver;
class Connection;
class SignalBase;

// `connect(f, dil::queued)`: the listener runs at the top of the next frame, with the arguments copied, and not if the
// connection has gone by then.
struct Queued
{
};
inline constexpr Queued queued{};

namespace sig {

struct Link;

// What a link's `fn` is called with to destroy its callable instead of
// calling it. A fixed value no argument array can have, not the address of a
// variable: generated code in another module (the preview's exe and its reload
// DLL, beside dil_runtime.dll) compares against it, and a data symbol is not
// importable from a DLL that exports only by WINDOWS_EXPORT_ALL_SYMBOLS -- the
// preview failed to link on it.
inline const void* const* const kDrop = reinterpret_cast<const void* const*>(static_cast<uintptr_t>(1));

using LinkFn = void (*)(Link& l, const void* const* argv);

// One connection, or the sentinel at the head of a sender's or a receiver's
// ring. A link is on its sender's ring (next/prev) and, when it has a
// receiver, on the receiver's (rnext/rprev). Links come from a pool and are
// never given back to the heap, so a stale pointer to one still reads a
// generation that says it is no longer the same link.
struct Link
{
    Link*    next  = nullptr;
    Link*    prev  = nullptr;
    Link*    rnext = nullptr;
    Link*    rprev = nullptr;
    LinkFn   fn    = nullptr;
    void*    store[2]{};
    uint32_t gen   = 0;
    uint16_t flags = 0;
};
static_assert(sizeof(void*) != 8 || sizeof(Link) == 64, "a link is one cache line");

enum : uint16_t
{
    kLive     = 1,   // a connection, connected
    kSentinel = 2,
    kOrphan   = 4,   // a sender sentinel whose signal is gone, freed after its emit
    kRaw      = 8,   // a raw listener: {ctx, fn} in store, called through an invoker
};

// The frame thread: the one that begins frames (set_frame_thread(), each
// time), or, before one has, the first to connect. Not dil::run_posted()'s:
// dil/work pumps that on its own thread while no host draws. Until one is known every thread counts as it.
// Header-only, so the frame loop and dil::run_posted() can say so without
// linking the rest. Until one is known every thread counts as it, and an emit
// is a direct call: an emit claims nothing, so a worker emitting first cannot
// make the frame thread "another" one for good (review 2026-11-08).
inline std::atomic<std::thread::id> g_frame_thread{};
inline bool on_frame_thread()
{
    const std::thread::id f = g_frame_thread.load(std::memory_order_relaxed);
    return f == std::thread::id() || f == std::this_thread::get_id();
}
inline void claim_frame_thread()
{
    std::thread::id none;
    g_frame_thread.compare_exchange_strong(none, std::this_thread::get_id());
}
inline void set_frame_thread() { g_frame_thread.store(std::this_thread::get_id(), std::memory_order_relaxed); }

Link* alloc_link();
Link* sentinel_of(Link*& head);   // the ring's sentinel, made the first time
void  connect_link(Link*& sender_head, Link* l, Link** receiver_head);
void  disconnect_link(Link* l);
void  destroy_sender(Link*& head);
void  disconnect_sender(Link* head);   // every listener dropped, the signal kept
void  destroy_receiver(Link*& head);
bool  sender_has_live(const Link* head);

// A listener dilc's generated code installs: a context and a function whose
// real type only the emitter knows. Such a link is flagged kRaw, its store
// {ctx, fn}; the emitter hands an invoker that casts and calls it.
using RawFn      = void (*)();
using RawInvoker = void (*)(void* ctx, RawFn fn, const void* const* argv);
void  raw_link_fn(Link& l, const void* const* argv);
// Connects {ctx, fn} unless it already is; the link either way.
Link* connect_raw(Link*& sender_head, void* ctx, RawFn fn, Link** receiver_head);
void  disconnect_raw(Link* head, void* ctx, RawFn fn);

// Calls every live link of the ring, as connected when it starts; a raw link
// through `inv` (and not at all without one). Every signal hands its listeners
// the same `argv`: [0] the sender's slot (a component's handle, else null),
// then one pointer per argument.
void emit(Link* head, const void* const* argv, RawInvoker inv = nullptr);

// An emit off the frame thread: `deliver` runs on the frame thread unless the
// signal at `owner` (null: no signal to watch) has been destroyed by then.
// dil::post is named here, in a template's path, so a program that never
// emits a dil::Signal off the frame thread or queues need not link it.
std::function<void()> watch_posted(const void* owner, std::function<void()> deliver);
template <class D = void>
void post_emit(const void* owner, std::function<void()> deliver)
{
    if (owner)
        deliver = watch_posted(owner, std::move(deliver));
    dil::post(std::move(deliver));
}

// Holds off freeing, as an emit does, while a queued call runs: a listener
// that disconnects itself does not free what is running.
struct Hold
{
    Hold();
    ~Hold();
    Hold(const Hold&)            = delete;
    Hold& operator=(const Hold&) = delete;
};
void signal_destroyed_slow(const void* owner);
extern std::atomic<int> g_posted_emits;
inline void signal_destroyed(const void* owner)
{
    if (g_posted_emits.load(std::memory_order_relaxed) != 0)
        signal_destroyed_slow(owner);
}

// ---- calling a listener with the first K arguments it takes ----------------

template <class F, class Tup, std::size_t... I>
constexpr bool invocable_prefix(std::index_sequence<I...>)
{
    return std::is_invocable_v<F&, decltype(std::get<I>(std::declval<Tup&>()))...>;
}

// Whether `f` takes the first K, for some K, of what `Tup` holds.
template <std::size_t K, class F, class Tup>
constexpr bool any_prefix()
{
    if constexpr (invocable_prefix<F, Tup>(std::make_index_sequence<K>()))
        return true;
    else if constexpr (K > 0)
        return any_prefix<K - 1, F, Tup>();
    else
        return false;
}

template <class F, class Tup, std::size_t... I>
void apply_prefix(F& f, Tup& t, std::index_sequence<I...>)
{
    f(std::get<I>(t)...);
}

template <std::size_t K, class F, class Tup>
void call_k(F& f, Tup& t)
{
    if constexpr (invocable_prefix<F, Tup>(std::make_index_sequence<K>()))
        apply_prefix(f, t, std::make_index_sequence<K>());
    else if constexpr (K > 0)
        call_k<K - 1>(f, t);
    else
        static_assert(K > 0, "dil::Signal::connect: the listener cannot be called with the signal's "
                             "arguments, or with the first few of them");
}

// By const reference; a listener that takes one by non-const reference (a
// `std::string&`) gets a copy.
template <class... A, class F, std::size_t... I>
void call_argv(F& f, const void* const* argv, std::index_sequence<I...>)
{
    (void)argv;
    using Refs = std::tuple<const A&...>;
    if constexpr (any_prefix<sizeof...(A), F, Refs>())
    {
        Refs t(*static_cast<const A*>(argv[I + 1])...);
        call_k<sizeof...(A)>(f, t);
    }
    else
    {
        std::tuple<A...> t(*static_cast<const A*>(argv[I + 1])...);
        call_k<sizeof...(A)>(f, t);
    }
}

// Where a link keeps its callable: in place when it fits.
template <class F>
inline constexpr bool kInline = sizeof(F) <= sizeof(void*) * 2 && alignof(F) <= alignof(void*) &&
                                std::is_nothrow_move_constructible_v<F>;

template <class F>
F& callable(Link& l)
{
    if constexpr (kInline<F>)
        return *std::launder(reinterpret_cast<F*>(&l.store[0]));
    else
        return *static_cast<F*>(l.store[0]);
}

template <class F>
void store_callable(Link& l, F&& f)
{
    using D = std::decay_t<F>;
    if constexpr (kInline<D>)
        ::new (static_cast<void*>(&l.store[0])) D(std::forward<F>(f));
    else
        l.store[0] = new D(std::forward<F>(f));
}

template <class F>
void drop_callable(Link& l)
{
    if constexpr (kInline<F>)
    {
        if constexpr (!std::is_trivially_destructible_v<F>)
            callable<F>(l).~F();
    }
    else
        delete static_cast<F*>(l.store[0]);
}

template <class F, class... A>
void link_fn(Link& l, const void* const* argv)
{
    if (argv == kDrop)
    {
        drop_callable<F>(l);
        return;
    }
    call_argv<A...>(callable<F>(l), argv, std::index_sequence_for<A...>());
}

template <class... A, std::size_t... I>
std::tuple<std::decay_t<A>...> copy_argv(const void* const* argv, std::index_sequence<I...>)
{
    (void)argv;
    return std::tuple<std::decay_t<A>...>(*static_cast<const A*>(argv[I + 1])...);
}

// A queued connection: the arguments are copied and the call posted, made
// then only if the link is still the same live link.
template <class F, class... A>
void queued_fn(Link& l, const void* const* argv)
{
    if (argv == kDrop)
    {
        drop_callable<F>(l);
        return;
    }
    Link* const    at  = &l;
    const uint32_t gen = l.gen;
    post_emit(nullptr, [at, gen, copy = copy_argv<A...>(argv, std::index_sequence_for<A...>())]() {
        if (at->gen != gen || !(at->flags & kLive))
            return;
        Hold hold;
        std::apply(
            [at](auto&... x) {
                if constexpr (any_prefix<sizeof...(A), F, std::tuple<const A&...>>())
                {
                    std::tuple<const A&...> t(x...);
                    call_k<sizeof...(A)>(callable<F>(*at), t);
                }
                else
                {
                    // A listener taking a non-const reference gets a copy, as
                    // a direct connection's does (call_argv): `x` is const here.
                    std::tuple<A...> t(x...);
                    call_k<sizeof...(A)>(callable<F>(*at), t);
                }
            },
            copy);
    });
}

// A member function and its object, called with whatever prefix of the
// arguments it takes.
template <class R, class M>
struct Mem
{
    R* o;
    M  m;
    template <class... X>
    auto operator()(X&&... x) const -> decltype((o->*m)(std::forward<X>(x)...))
    {
        return (o->*m)(std::forward<X>(x)...);
    }
};

#if !defined(_MSC_VER)
// Outside the MSVC ABI a member function pointer is two words -- the function
// and a `this` adjustment -- so a Mem is three, one more than a link holds in
// place. The adjustment is nearly always the same, so it is part of the type
// instead: 0, or, on Arm, whose low bit of it marks a virtual function, 1.
template <class R, class M, std::uintptr_t Adj>
struct ThinMem
{
    R*             o;
    std::uintptr_t fn;
    static M member(std::uintptr_t fn)
    {
        const std::uintptr_t words[2] = { fn, Adj };
        M                    m;
        std::memcpy(&m, words, sizeof m);
        return m;
    }
    template <class... X>
    auto operator()(X&&... x) const -> decltype((o->*std::declval<M>())(std::forward<X>(x)...))
    {
        return (o->*member(fn))(std::forward<X>(x)...);
    }
};
#endif

// Calls `make` with the callable for `o->*m`: the two-word one when `m` allows
// it, else a Mem, which the link allocates.
template <class R, class M, class Make>
auto with_member(R* o, M m, Make make)
{
#if !defined(_MSC_VER)
    if constexpr (sizeof(M) == 2 * sizeof(std::uintptr_t))
    {
        std::uintptr_t words[2];
        std::memcpy(words, &m, sizeof words);
        if (words[1] == 0)
            return make(ThinMem<R, M, 0>{ o, words[0] });
#if defined(__arm__) || defined(__aarch64__)
        if (words[1] == 1)
            return make(ThinMem<R, M, 1>{ o, words[0] });
#endif
    }
#endif
    return make(Mem<R, M>{ o, m });
}

// A receiver as a ring head: a dil::Receiver's, a DIL component's (kept in a
// side table), or none.
Link** receiver_head(const Receiver* r);
Link** receiver_head(Instance* i);
template <class R>
Link** receiver_head_of(R* r)
{
    if constexpr (std::is_base_of_v<Receiver, R>)
        return r ? receiver_head(static_cast<const Receiver*>(r)) : nullptr;
    else if constexpr (std::is_base_of_v<Instance, R>)
        return r ? receiver_head(static_cast<Instance*>(const_cast<std::remove_const_t<R>*>(r))) : nullptr;
    else
        return nullptr;
}

} // namespace sig


// One connection, as connect() returns it: disconnect() it, ask whether it is
// still connected(). Copyable, 16 bytes; dropping it leaves the connection as
// it is. A connection that has gone -- its sender or receiver
// destroyed, disconnected elsewhere -- answers false and disconnects nothing.
class Connection
{
public:
    Connection() = default;

    bool connected() const { return l_ && l_->gen == gen_ && (l_->flags & sig::kLive); }
    explicit operator bool() const { return connected(); }

    void disconnect()
    {
        if (connected())
            sig::disconnect_link(l_);
        l_ = nullptr;
    }

    // The runtime's: a Connection naming the link just connected.
    static Connection dil_of_(sig::Link* l)
    {
        Connection c;
        c.l_   = l;
        c.gen_ = l ? l->gen : 0;
        return c;
    }

private:
    sig::Link* l_   = nullptr;
    uint32_t   gen_ = 0;
};

// A Connection that disconnects when it goes: a member of the object whose
// listener it is, for an object that is not a dil::Receiver.
class ScopedConnection
{
public:
    ScopedConnection() = default;
    ScopedConnection(Connection c)
        : c_(c)
    {
    }
    ScopedConnection(ScopedConnection&& o) noexcept
        : c_(o.release())
    {
    }
    ScopedConnection& operator=(ScopedConnection&& o) noexcept
    {
        if (this != &o)
        {
            c_.disconnect();
            c_ = o.release();
        }
        return *this;
    }
    ScopedConnection& operator=(Connection c)
    {
        c_.disconnect();
        c_ = c;
        return *this;
    }
    ScopedConnection(const ScopedConnection&)            = delete;
    ScopedConnection& operator=(const ScopedConnection&) = delete;
    ~ScopedConnection() { c_.disconnect(); }

    bool       connected() const { return c_.connected(); }
    void       disconnect() { c_.disconnect(); }
    Connection release()
    {
        Connection c = c_;
        c_           = Connection();
        return c;
    }

private:
    Connection c_;
};

// A base that makes an object a receiver the signals' way: what is connected to it
// with `sig.connect(this, ...)` is disconnected when it goes. 8 bytes, no
// virtual functions. Copying or moving one does not carry its connections.
class Receiver
{
public:
    Receiver() = default;
    Receiver(const Receiver&) {}
    Receiver& operator=(const Receiver&) { return *this; }
    ~Receiver() { sig::destroy_receiver(head_); }

    // Drops every connection made to this receiver.
    void disconnect_all() { sig::destroy_receiver(head_); }

private:
    friend sig::Link** sig::receiver_head(const Receiver*);
    mutable sig::Link* head_ = nullptr;
};

template <class... A>
class Signal;
template <class... A>
class SignalRef;

// A component's ring for its signal number `signal`, made the first time
// (dil_created.cpp); and whether it has a live listener, asking without making
// one -- what isSignalConnected answers.
sig::Link*& signal_head(Instance& sender, int signal);
bool        signal_has_listeners(const Instance& sender, int signal);

namespace sig {

template <class F>
Connection add_link(Link*& head, LinkFn fn, F&& f, Link** rhead)
{
    // The pool and the rings are the frame thread's: connect there (a worker
    // emits; it does not connect).
    assert(on_frame_thread() && "dil::Signal: connect on the frame thread");
    claim_frame_thread();
    Link* l = alloc_link();
    l->fn   = fn;
    store_callable(*l, std::forward<F>(f));
    connect_link(head, l, rhead);
    return Connection::dil_of_(l);
}

struct SignalBaseTag
{
};

// The connect() overloads every signal has: on a dil::Signal and on the typed
// reference to a component's or a global's signal (dil::SignalRef). `D`
// supplies `add_link(fn, callable, receiver_ring)`.
template <class D, class... A>
class Connectable
{
    static_assert((!std::is_reference_v<A> && ...),
                  "a signal's argument types are named by value (Signal<std::string>, not "
                  "Signal<const std::string&>); listeners receive them by const reference");

public:
    // A listener for as long as the signal lives.
    template <class F, class = std::enable_if_t<!std::is_base_of_v<SignalBaseTag, std::decay_t<F>>>>
    Connection connect(F&& f)
    {
        using C = std::decay_t<F>;
        return self().add_link(&link_fn<C, A...>, std::forward<F>(f), nullptr);
    }

    // ... run at the top of the next frame, with the arguments copied.
    template <class F>
    Connection connect(F&& f, Queued)
    {
        using C = std::decay_t<F>;
        return self().add_link(&queued_fn<C, A...>, std::forward<F>(f), nullptr);
    }

    // A listener that belongs to `receiver`: a member function of it, or any
    // callable; dropped when a dil::Receiver or a DIL component receiver goes.
    // (Not for a plain function as `receiver`: `connect(&fn, dil::queued)` is
    // the queued overload above.)
    template <class R, class F,
              class = std::enable_if_t<!std::is_function_v<R> && !std::is_same_v<std::decay_t<F>, Queued>>>
    Connection connect(R* receiver, F f)
    {
        if constexpr (std::is_member_function_pointer_v<F>)
        {
            return with_member(receiver, f, [this, receiver](auto m) {
                return self().add_link(&link_fn<decltype(m), A...>, std::move(m), receiver_head_of(receiver));
            });
        }
        else
            return self().add_link(&link_fn<F, A...>, std::move(f), receiver_head_of(receiver));
    }

    // ... queued, and dropped -- even a call already on its way -- when the
    // receiver goes.
    template <class R, class F, class = std::enable_if_t<!std::is_function_v<R>>>
    Connection connect(R* receiver, F f, Queued)
    {
        if constexpr (std::is_member_function_pointer_v<F>)
        {
            return with_member(receiver, f, [this, receiver](auto m) {
                return self().add_link(&queued_fn<decltype(m), A...>, std::move(m), receiver_head_of(receiver));
            });
        }
        else
            return self().add_link(&queued_fn<F, A...>, std::move(f), receiver_head_of(receiver));
    }

    // Signal to signal: emitting this emits `to` with the first arguments it
    // takes. Dropped when either goes.
    template <class... B>
    Connection connect(Signal<B...>& to)
    {
        // Itself would emit itself until the stack runs out; refused, as the
        // .dil refuses it (longer cycles are the app's).
        if (static_cast<const void*>(&to) == static_cast<const void*>(&self()))
        {
            assert(!"dil::Signal: a signal connected to itself");
            return Connection();
        }
        using W = Fwd<B...>;
        return self().add_link(&link_fn<W, A...>, W{ &to }, &to.dil_head_());
    }

    // A signal dilc declared is emitted by its emit_<name>() / the global's
    // function, which run its .dil handlers too: connect a lambda that calls
    // that, not the reference.
    template <class... B>
    Connection connect(SignalRef<B...>) = delete;

private:
    template <class... B>
    struct Fwd
    {
        Signal<B...>* to;
        template <class... X, class = std::enable_if_t<sizeof...(X) == sizeof...(B)>>
        void operator()(const X&... x) const
        {
            to->emit(x...);
        }
    };

    D& self() { return *static_cast<D*>(this); }
};

} // namespace sig

// What every dil::Signal is underneath: its ring. Its sentinel's receiver ring
// holds the signal-to-signal links that forward into it, so those go with it.
class DIL_EMPTY_BASES SignalBase : public sig::SignalBaseTag
{
public:
    SignalBase() = default;
    SignalBase(const SignalBase&) {}                             // a copy is a new signal,
    SignalBase& operator=(const SignalBase&) { return *this; }   // with nobody connected
    ~SignalBase()
    {
        sig::destroy_sender(head_);
        sig::signal_destroyed(this);   // one relaxed load unless emits are on their way
    }

    // Whether anything is connected.
    bool connected() const { return sig::sender_has_live(head_); }

    // Drops every listener of this signal. A signal connected to this one
    // (`other.connect(*this)`) still forwards into it: that connection is the
    // other signal's.
    void disconnect_all() { sig::disconnect_sender(head_); }

    // The runtime's: the ring.
    sig::Link*& dil_head_() { return head_; }

protected:
    sig::Link* head_ = nullptr;
};

template <class... A>
class DIL_EMPTY_BASES Signal : public SignalBase, public sig::Connectable<Signal<A...>, A...>
{
public:
    // Emits: calls every listener connected now, in the order they connected.
    // Off the frame thread: on the frame thread, at the top of the next frame.
    void operator()(const A&... a) const { emit(a...); }
    void emit(const A&... a) const
    {
        if (!sig::on_frame_thread())
        {
            emit_later(a...);
            return;
        }
        emit_here(a...);
    }

private:
    friend class sig::Connectable<Signal<A...>, A...>;

    template <class F>
    Connection add_link(sig::LinkFn fn, F&& f, sig::Link** rhead)
    {
        return sig::add_link(head_, fn, std::forward<F>(f), rhead);
    }

    // Delivered as it is taken from the queue, by whichever pump runs it --
    // the frame loop's, or dil/work's while no host draws -- without asking
    // the thread again, which re-posted it every pump.
    void emit_later(const A&... a) const
    {
        const Signal* self = this;
        sig::post_emit(this, [self, copy = std::tuple<std::decay_t<A>...>(a...)]() {
            std::apply([self](const auto&... x) { self->emit_here(x...); }, copy);
        });
    }

    void emit_here(const A&... a) const
    {
        if (head_)
        {
            const void* const argv[] = { nullptr, static_cast<const void*>(&a)... };
            sig::emit(head_, argv);
        }
    }
};

// A typed reference to a signal dilc declared: a component's
// (`screen.picked_signal()`) or a global's (`ui::UI::toast_signal()`). Made on
// the stack where it is used, 16 bytes; connect() as on a dil::Signal.
// Emitting stays the generated emit_<name>() / the global's function, which
// run the .dil handlers too.
template <class... A>
class SignalRef : public sig::Connectable<SignalRef<A...>, A...>
{
public:
    SignalRef(Instance& sender, int signal)
        : inst_(&sender)
        , idx_(signal)
    {
    }
    explicit SignalRef(SignalBase& global)
        : glob_(&global)
    {
    }

    bool connected() const
    {
        return glob_ ? sig::sender_has_live(glob_->dil_head_()) : signal_has_listeners(*inst_, idx_);
    }

private:
    friend class sig::Connectable<SignalRef<A...>, A...>;

    template <class F>
    Connection add_link(sig::LinkFn fn, F&& f, sig::Link** rhead)
    {
        return sig::add_link(glob_ ? glob_->dil_head_() : signal_head(*inst_, idx_), fn, std::forward<F>(f),
                             rhead);
    }

    Instance*   inst_ = nullptr;
    int         idx_  = 0;
    SignalBase* glob_ = nullptr;
};

} // namespace dil
