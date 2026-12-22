"""v9 stage 3, slice B1 runtime: handles compare and convert, a typed cast, a
created instance attached at once, moving between owners, and a container's
created children as handles."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

h = Patch('dil/runtime/dil.h')
h.rep(r'''struct HandleRef
{
    uint32_t slot = 0;
    uint32_t gen  = 0;

    bool operator==(const HandleRef& o) const { return slot == o.slot && gen == o.gen; }
    bool operator!=(const HandleRef& o) const { return !(*this == o); }
};
''', r'''struct HandleRef
{
    uint32_t slot = 0;
    uint32_t gen  = 0;
};

// Free functions, so a typed handle on either side converts.
inline bool operator==(HandleRef a, HandleRef b) { return a.slot == b.slot && a.gen == b.gen; }
inline bool operator!=(HandleRef a, HandleRef b) { return !(a == b); }
''')
h.rep(r'''    // `inst` joins `container` at `index` among its children (at the end when
    // negative or past it); `drop` destroys it.
    HandleRef add(Instance* inst, Item& container, int index, void (*drop)(Instance*));
''', r'''    // `inst` joins `container` at `index` among its children (at the end when
    // negative or past it); `drop` destroys it. Attached to `c` at once when
    // there is a frame, so a handler that creates it can use it straight away.
    HandleRef add(Instance* inst, Item& container, int index, void (*drop)(Instance*),
                  const Ctx* c = nullptr);
''')
h.rep(r'''    // To another container, at `index`.
    void move(Instance* inst, Item& container, int index);
''', r'''    // To another container, at `index`.
    void move(Instance* inst, Item& container, int index);

    // To `container` in this list, from whichever list owns it now, which
    // hands over its ownership. Nothing happens to an instance no list owns.
    void adopt(Instance* inst, Item& container, int index);
''')
h.rep(r'''class Handle
{
public:
    Handle() = default;
    explicit Handle(HandleRef r) : ref(r) {}

    T*   get() const { return as<T>(ref); }
    bool valid() const { return get() != nullptr; }

    HandleRef ref;
};
''', r'''class Handle
{
public:
    Handle() = default;
    explicit Handle(HandleRef r) : ref(r) {}

    T*   get() const { return as<T>(ref); }
    bool valid() const { return get() != nullptr; }

    // Any handle is an untyped one.
    operator HandleRef() const { return ref; }

    HandleRef ref;
};

// `h as Card`: the same instance, typed, or no instance when it is another type.
template <class T>
Handle<T> handle_as(HandleRef h)
{
    return as<T>(h) ? Handle<T>(h) : Handle<T>();
}

template <class T>
bool valid(const Handle<T>& h)
{
    return h.valid();
}

// `card.parent = other`: into `container`, owned by `to` -- the list of the
// scope holding that container -- at `index` among its children.
void reparent(HandleRef h, Created& to, Item& container, int index = -1);

// A container's created children, typed when one type is created into it.
template <class T>
std::vector<Handle<T>> children_as(const Created& from, const Item* container)
{
    std::vector<HandleRef> refs;
    from.children(container, refs);
    std::vector<Handle<T>> out;
    out.reserve(refs.size());
    for (HandleRef r : refs)
        out.push_back(Handle<T>(r));
    return out;
}

inline std::vector<HandleRef> children_refs(const Created& from, const Item* container)
{
    std::vector<HandleRef> refs;
    from.children(container, refs);
    return refs;
}
''')
h.save()

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''HandleRef Created::add(Instance* inst, Item& container, int index, void (*drop)(Instance*))
{
    Entry e;
    e.inst      = inst;
    e.container = &container;
    e.drop      = drop;
    inst->dil_owner_ = this;
    items_.push_back(e);
    put_in(container, inst->dil_item_(), index);
    bump(&container);
    want_next_frame();
    return inst->dil_handle_();
}''', r'''HandleRef Created::add(Instance* inst, Item& container, int index, void (*drop)(Instance*),
                       const Ctx* c)
{
    Entry e;
    e.inst      = inst;
    e.container = &container;
    e.drop      = drop;
    inst->dil_owner_ = this;
    items_.push_back(e);
    put_in(container, inst->dil_item_(), index);
    bump(&container);
    if (c)
        inst->dil_attach_(c);
    want_next_frame();
    return inst->dil_handle_();
}''')
c.rep(r'''int Created::count(const Item* container) const''', r'''void Created::adopt(Instance* inst, Item& container, int index)
{
    Created* from = inst->dil_owner_;
    if (!from)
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
        items_.push_back(e);
        put_in(container, inst->dil_item_(), index);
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

int Created::count(const Item* container) const''')
c.save()
print('ok')
