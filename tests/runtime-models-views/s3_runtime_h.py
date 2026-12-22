"""v9 stage 3: dil::Instance, handles and the list of what was created, in dil.h
ahead of dil::Component, which becomes an Instance."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil.h')
h.rep(r'''struct TypeInfo;   // dil/runtime/dil_reflect.h; preview builds only

class Component
{
public:
    virtual ~Component() {}
''', r'''//-----------------------------------------------------------------------------
// Instances and handles (v9 stage 3)
//-----------------------------------------------------------------------------
//
// An Instance is anything the tree can hold more than one of while running: a
// component, a copy of a repeated block. It can be driven without knowing its
// C++ type -- which is how a component drives what was created into its
// containers -- and it can be named by a handle.
//
// A handle is a slot in a process-wide table and the generation that slot had
// when the handle was taken. An instance that is destroyed gives its slot
// back with the generation moved on, so a handle kept past it resolves to
// nothing: reads give defaults and writes do nothing, instead of reaching
// freed memory. Slot 0 is no instance at all.

struct HandleRef
{
    uint32_t slot = 0;
    uint32_t gen  = 0;

    bool operator==(const HandleRef& o) const { return slot == o.slot && gen == o.gen; }
    bool operator!=(const HandleRef& o) const { return !(*this == o); }
};

class Created;

class Instance
{
public:
    Instance() = default;
    Instance(const Instance&) = delete;
    Instance& operator=(const Instance&) = delete;
    virtual ~Instance();

    // The item it contributes: a component's root, a copy's element.
    virtual Item& dil_item_() = 0;

    // What whoever holds it does each frame. The generated classes define
    // them; a holder that knows the concrete type calls them directly.
    virtual void dil_attach_(const Ctx* c) = 0;
    virtual void dil_sync_(const Ctx& c) = 0;
    virtual bool dil_flush_(const Ctx& c, int level) = 0;
    virtual bool dil_poll_scroll_() = 0;
    virtual bool dil_pending_() const = 0;
    virtual void dil_run_later_(const Ctx& c) = 0;
    virtual void dil_run_changed_(const Ctx& c) = 0;
    virtual bool dil_step_anims_(const Ctx& c)
    {
        (void)c;
        return false;
    }

    // Layout passes its own bindings need; a holder runs at least as many.
    virtual int dil_passes_() const { return 1; }

    // Which generated class it is: the address of a static in that class,
    // since the app has no RTTI.
    virtual const void* dil_type_() const = 0;

    // A handle to it, taken the first time one is asked for.
    HandleRef dil_handle_();

    // Set while a Created list owns it.
    Created* dil_owner_ = nullptr;

private:
    uint32_t handle_slot_ = 0;
};

// The instance a handle names, or null when it is gone or never was.
Instance* resolve(HandleRef h);

// ...and as a particular generated class, or null when it is another.
template <class T>
T* as(HandleRef h)
{
    Instance* i = resolve(h);
    return (i && i->dil_type_() == T::dil_type_id_()) ? static_cast<T*>(i) : nullptr;
}

// Whether a handle names an instance that still exists.
inline bool valid(HandleRef h)
{
    return resolve(h) != nullptr;
}

// A container's children as something to change: null for an item that holds
// none. Every container keeps them in a vector its child_list() hands out.
inline std::vector<Item*>* children_of(Item& it)
{
    return const_cast<std::vector<Item*>*>(it.child_list());
}

// What was created into a scope's containers while running, and is owned by
// them: each instance with the container holding it. Drives them each frame,
// puts them in their containers' child lists, moves them between containers,
// and destroys what is asked to go at the end of the frame, so a handler running
// in one never sees it vanish. Defined in dil_created.cpp.
class Created
{
public:
    Created() = default;
    Created(const Created&) = delete;
    Created& operator=(const Created&) = delete;
    ~Created();

    // `inst` joins `container` at `index` among its children (at the end when
    // negative or past it); `drop` destroys it.
    HandleRef add(Instance* inst, Item& container, int index, void (*drop)(Instance*));

    // Destroyed at the end of the frame; gone from its container at once.
    void destroy(Instance* inst);

    // To another container, at `index`.
    void move(Instance* inst, Item& container, int index);

    // What bindings may read of a container: how many were created into it,
    // and a number that moves whenever that set changes.
    int      count(const Item* container) const;
    uint32_t revision(const Item* container) const;
    void     children(const Item* container, std::vector<HandleRef>& out) const;

    // After a container's child list was rebuilt from what the .dil wrote: its
    // created children go back at the end, in their order.
    void refill(Item& container) const;

    // Destroys what destroy() marked.
    void reap();

    bool empty() const { return items_.empty(); }
    int  size() const { return (int)items_.size(); }

    void attach(const Ctx* c);
    void sync(const Ctx& c);
    bool flush(const Ctx& c, int level);
    bool poll();
    bool pending() const;
    void run_changed(const Ctx& c);
    void run_later(const Ctx& c);
    bool step(const Ctx& c);
    int  passes() const;

private:
    struct Entry
    {
        Instance* inst = nullptr;
        Item*     container = nullptr;
        void (*drop)(Instance*) = nullptr;
        bool      dying = false;
    };
    struct Rev
    {
        const Item* container;
        uint32_t    rev;
    };

    void bump(const Item* container);
    static void take_out(Entry& e);

    std::vector<Entry> items_;
    std::vector<Rev>   revs_;
    bool               any_dying_ = false;
};

// Destroys a handle's instance at the end of the frame, when a Created list
// owns it; anything else -- a copy of a repeated block -- is not the handle's to
// destroy, and nothing happens.
void destroy(HandleRef h);

// A C++ handle, typed.
template <class T>
class Handle
{
public:
    Handle() = default;
    explicit Handle(HandleRef r) : ref(r) {}

    T*   get() const { return as<T>(ref); }
    bool valid() const { return get() != nullptr; }

    HandleRef ref;
};

struct TypeInfo;   // dil/runtime/dil_reflect.h; preview builds only

class Component : public Instance
{
public:
    ~Component() override {}

    Item& dil_item_() override { return root(); }

    // Creates a T -- any generated component -- into `container`, one of this
    // component's containers, at `index` among its children (at the end when
    // negative). This component owns it from then on, drives it each frame,
    // and destroys it with itself or when destroy() is called on its handle.
    template <class T>
    Handle<T> create(Item& container, int index = -1);

    void destroy(HandleRef h) { dil::destroy(h); }
    template <class T>
    void destroy(Handle<T> h) { dil::destroy(h.ref); }

    // What was created into this component's containers.
    Created dil_created_;
''')
h.rep(r'''// The handlers a screen writes: TapHandler and the rest, and MouseArea, which is
// an Item and so has to come after one.
#include "dil/runtime/dil_handlers.h"''', r'''// The handlers a screen writes: TapHandler and the rest, and MouseArea, which is
// an Item and so has to come after one.
#include "dil/runtime/dil_handlers.h"

// A copy's memory, kept for the next one, and what Component::create() takes.
#include "dil/runtime/dil_pool.h"

namespace dil {

// One pool per generated class, for what is created while running. Never
// destroyed: a component destroyed at exit gives its instances back to it.
template <class T>
Pool<T>& pool_of()
{
    static Pool<T>* p = new Pool<T>();
    return *p;
}

template <class T>
void drop_created(Instance* i)
{
    pool_of<T>().drop(static_cast<T*>(i));
}

template <class T>
Handle<T> Component::create(Item& container, int index)
{
    T* t = pool_of<T>().make();
    return Handle<T>(dil_created_.add(t, container, index, &drop_created<T>));
}

} // namespace dil''')
h.save()
print('ok')
