"""v9 stage 3, slice B2: `card.closed.connect(fn)` and disconnect -- signals of
instances reached through handles, delivered to a function of the component
that connected, with the sender's handle first."""
import sys
sys.path.insert(0, 'tests/runtime-models-views')
from patchlib import Patch

# ---- runtime ---------------------------------------------------------------------
h = Patch('dil/runtime/dil.h')
h.rep(r'''    // Set while a Created list owns it.
    Created* dil_owner_ = nullptr;

private:
    uint32_t handle_slot_ = 0;
};''', r'''    // Set while a Created list owns it.
    Created* dil_owner_ = nullptr;

    // Set once it sends or receives a connection, so emitting a signal costs a
    // test of this until one does, and going away drops its connections.
    bool dil_connected_ = false;

private:
    uint32_t handle_slot_ = 0;
};''')
h.rep(r'''// `card.parent = other`: into `container`, owned by `to` -- the list of the
// scope holding that container -- at `index` among its children.''', r'''// `card.closed.connect(onClosed)`: what emitting signal number `signal` of
// the instance `sender` names calls, as `fn(receiver, sender, args)`, where
// `args` points at the generated class's dil_args_<signal>_ -- or is null for a
// signal that carries nothing. One connection per (sender, signal, receiver,
// fn); connecting it again does nothing, and a sender that is gone connects
// nothing. Either end going away drops the connection.
using SignalFn = void (*)(void* receiver, HandleRef sender, const void* args);
void connect(HandleRef sender, int signal, Instance* receiver, SignalFn fn);
void disconnect(HandleRef sender, int signal, Instance* receiver, SignalFn fn);
void emit_connected(Instance& sender, int signal, const void* args);

// `card.parent = other`: into `container`, owned by `to` -- the list of the
// scope holding that container -- at `index` among its children.''')
h.save()

c = Patch('dil/runtime/dil_created.cpp')
c.rep(r'''Instance::~Instance()
{
    if (dil_owner_)
        dil_owner_ = nullptr;
    if (handle_slot_ == 0)''', r'''namespace {

struct Connection
{
    Instance* from   = nullptr;
    int       signal = 0;
    Instance* to     = nullptr;
    SignalFn  fn     = nullptr;
};

std::vector<Connection>& connections()
{
    static std::vector<Connection> v;
    return v;
}

void drop_connections(const Instance* i)
{
    std::vector<Connection>& v = connections();
    for (size_t k = v.size(); k-- > 0;)
        if (v[k].from == i || v[k].to == i)
            v.erase(v.begin() + (long)k);
}

} // namespace

void connect(HandleRef sender, int signal, Instance* receiver, SignalFn fn)
{
    Instance* from = resolve(sender);
    if (!from || !receiver || !fn)
        return;
    for (const Connection& k : connections())
        if (k.from == from && k.signal == signal && k.to == receiver && k.fn == fn)
            return;
    Connection k;
    k.from   = from;
    k.signal = signal;
    k.to     = receiver;
    k.fn     = fn;
    connections().push_back(k);
    from->dil_connected_     = true;
    receiver->dil_connected_ = true;
}

void disconnect(HandleRef sender, int signal, Instance* receiver, SignalFn fn)
{
    const Instance* from = resolve(sender);
    if (!from)
        return;
    std::vector<Connection>& v = connections();
    for (size_t k = 0; k < v.size(); ++k)
        if (v[k].from == from && v[k].signal == signal && v[k].to == receiver && v[k].fn == fn)
        {
            v.erase(v.begin() + (long)k);
            return;
        }
}

// What is connected when the signal is emitted is what hears it: a function
// that connects or disconnects while it runs changes the next emission.
void emit_connected(Instance& sender, int signal, const void* args)
{
    std::vector<Connection> now;
    for (const Connection& k : connections())
        if (k.from == &sender && k.signal == signal)
            now.push_back(k);
    const HandleRef h = sender.dil_handle_();
    for (const Connection& k : now)
        k.fn(k.to, h, args);
}

Instance::~Instance()
{
    if (dil_owner_)
        dil_owner_ = nullptr;
    if (dil_connected_)
        drop_connections(this);
    if (handle_slot_ == 0)''')
c.save()

# ---- AST and sema ------------------------------------------------------------------
a = Patch('dil/compiler/dil_ast.h')
a.rep(r'''    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
};''', r'''    HandleMethod,  // on a handle, object: ref_what 'd' destroy(), 'f' a function (func)
    Connect,       // `h.sig.connect(fn)`: object is `h.sig`, ref_what 'c' connect, 'x'
                   // disconnect, func the receiving function, prop_index the
                   // connection (Info::connections), qual the receiving component
};''')
a.save()

sh = Patch('dil/compiler/dil_sema.h')
sh.rep(r'''struct Info
{
    Component*            comp = nullptr;''', r'''// v9 stage 3: a signal of one component delivered to a function of this one.
struct Connection
{
    const Component* from   = nullptr;
    int              signal = -1;
    const FuncDecl*  fn     = nullptr;
};

struct Info
{
    Component*            comp = nullptr;''')
sh.rep(r'''    PropDecl*                   state_prop     = nullptr;   // the component's own `state`, with states''', r'''    std::vector<Connection>     connections;   // v9: what connect() names, each once
    PropDecl*                   state_prop     = nullptr;   // the component's own `state`, with states''')
sh.save()

s = Patch('dil/compiler/dil_sema.cpp')
s.rep(r'''    Type method(Expr& e, Env& env)
    {''', r'''    Type method(Expr& e, Env& env)
    {
        // v9: `card.closed.connect(onClosed)`.
        if ((e.text == "connect" || e.text == "disconnect") && e.object->kind == ExprKind::Member)
            return connect_call(e, env);
''')
s.rep(r'''    // `h.valid`, and a property through a handle.''', r'''    // `card.closed.connect(onClosed)` and disconnect: the function takes the
    // sender's handle, then what the signal carries.
    Type connect_call(Expr& e, Env& env)
    {
        e.callee   = Callee::Connect;
        e.ref_what = e.text == "connect" ? 'c' : 'x';
        if (in_binding(env))
        {
            d_.error(e.loc, "a binding cannot " + e.text + "; " + e.text + " from a handler");
            return e.type = Type::Unknown;
        }
        Expr& sig  = *e.object;
        Env   sub  = env;
        sub.length = false;
        const Type ht = check(*sig.a[0], sub, Type::Unknown);
        if (ht.kind != TypeKind::Handle)
        {
            if (ht.kind != TypeKind::Unknown)
                d_.error(e.loc, "'" + e.text + "' is a signal's, reached through a handle, as in "
                                "card.closed." + e.text + "(onClosed)");
            return e.type = Type::Unknown;
        }
        if (!ht.comp)
        {
            d_.error(e.loc, "an Item handle has no signals; cast it, as in (h as Card)." + sig.text +
                            "." + e.text + "(f)");
            return e.type = Type::Unknown;
        }
        int idx = -1;
        for (size_t i = 0; i < ht.comp->callbacks.size(); ++i)
            if (ht.comp->callbacks[i].name == sig.text)
                idx = (int)i;
        if (idx < 0)
        {
            d_.error(sig.loc, "'" + ht.comp->name + "' has no signal '" + sig.text + "'");
            return e.type = Type::Unknown;
        }
        const CallbackDecl& k = ht.comp->callbacks[(size_t)idx];

        std::string want = "(sender: " + ht.name;
        for (const Param& p : k.params)
            want += ", " + (p.name.empty() ? std::string("x") : p.name) + ": " + type_name(p.type);
        want += ")";
        FuncDecl* fn = (e.a.size() == 1 && e.a[0]->kind == ExprKind::Ident && env.comp)
                     ? find_func(*env.comp, e.a[0]->text) : nullptr;
        if (!fn)
        {
            d_.error(e.loc, "'" + e.text + "' takes a function of this component, as in card." +
                            k.name + "." + e.text + "(f), with f" + want);
            return e.type = Type::Unknown;
        }
        bool ok = fn->params.size() == k.params.size() + 1;
        if (ok)
        {
            const Type& first = fn->params[0].type;
            ok = first.kind == TypeKind::Handle && (!first.comp || first.comp == ht.comp);
            for (size_t i = 0; ok && i < k.params.size(); ++i)
                ok = fn->params[i + 1].type == k.params[i].type;
        }
        if (!ok)
        {
            d_.error(e.a[0]->loc, "'" + fn->name + "' is not something '" + k.name + "' can call: it "
                                  "takes the sender, then what the signal carries, as in " +
                                  fn->name + want);
            return e.type = Type::Unknown;
        }
        if (fn->ret != Type::Void)
            d_.error(e.a[0]->loc, "'" + fn->name + "' returns a value, which nothing would read; a "
                                  "function a signal calls returns nothing");

        int at = -1;
        if (env.info)
        {
            std::vector<Connection>& cs = env.info->connections;
            for (size_t i = 0; i < cs.size(); ++i)
                if (cs[i].from == ht.comp && cs[i].signal == idx && cs[i].fn == fn)
                    at = (int)i;
            if (at < 0)
            {
                Connection cn;
                cn.from   = ht.comp;
                cn.signal = idx;
                cn.fn     = fn;
                at = (int)cs.size();
                cs.push_back(cn);
            }
        }
        e.prop_index = at;
        e.func       = fn;
        e.qual       = env.comp ? env.comp->name : std::string();
        wrote(env, e.text + "s to '" + k.name + "'");
        return e.type = Type::Void;
    }

    // `h.valid`, and a property through a handle.''')
s.save()

# ---- emitter -----------------------------------------------------------------------
e = Patch('dil/compiler/dil_emit.cpp')
# the call
e.rep(r'''        // Through a handle: nothing happens when it names nothing.
        if (e.callee == Callee::HandleMethod && e.object)''', r'''        // A connection: to this component, through a trampoline it declares
        // for each one.
        if (e.callee == Callee::Connect && e.object && !e.object->a.empty() && e.prop_index >= 0)
        {
            std::string recv = k.out();
            if (recv.empty())
                recv = "this";
            else if (recv.size() > 2 && recv.compare(recv.size() - 2, 2, "->") == 0)
                recv = recv.substr(0, recv.size() - 2);
            else if (recv.back() == '.')
                recv = "&" + recv.substr(0, recv.size() - 1);
            return std::string(e.ref_what == 'c' ? "dil::connect(" : "dil::disconnect(") +
                   ex(*e.object->a[0], plain) + ", " +
                   std::to_string(e.object->a[0]->type.comp
                                      ? signal_index(*e.object->a[0]->type.comp, e.object->text) : 0) +
                   ", " + recv + ", &" + e.qual + "::dil_conn" + std::to_string(e.prop_index) + "_)";
        }

        // Through a handle: nothing happens when it names nothing.
        if (e.callee == Callee::HandleMethod && e.object)''')
e.rep(r'''    static std::string local_name(int index, const std::string& name)
    {''', r'''    static int signal_index(const Component& c, const std::string& name)
    {
        for (size_t i = 0; i < c.callbacks.size(); ++i)
            if (c.callbacks[i].name == name)
                return (int)i;
        return 0;
    }

    static std::string local_name(int index, const std::string& name)
    {''')
# the sender: what a connection reads of the arguments, and emitting to it
e.rep(r'''            o << ");\n"
              << "    void set_on_" << k.name << "(" << k.name << "Fn fn, void* ctx)"
              << " { on_" << k.name << "_ = fn; on_" << k.name << "_ctx_ = ctx; }\n";
        }''', r'''            o << ");\n"
              << "    void set_on_" << k.name << "(" << k.name << "Fn fn, void* ctx)"
              << " { on_" << k.name << "_ = fn; on_" << k.name << "_ctx_ = ctx; }\n";
            // What a function connected through a handle is handed.
            if (!k.params.empty())
            {
                o << "    struct dil_args_" << k.name << "_ {";
                for (size_t i = 0; i < k.params.size(); ++i)
                    o << " const " << cxx_type(k.params[i].type) << "* a" << i << ";";
                o << " };\n";
            }
        }''')
e.rep(r'''            o << ")\n{\n    if (on_" << k.name << "_)\n        on_" << k.name << "_(on_"
              << k.name << "_ctx_";
            for (size_t i = 0; i < k.params.size(); ++i)
                o << ", a" << i;
            o << ");\n}\n";''', r'''            o << ")\n{\n    if (on_" << k.name << "_)\n        on_" << k.name << "_(on_"
              << k.name << "_ctx_";
            for (size_t i = 0; i < k.params.size(); ++i)
                o << ", a" << i;
            o << ");\n";
            const int si = signal_index(c, k.name);
            if (k.params.empty())
                o << "    if (dil_connected_)\n        dil::emit_connected(*this, " << si << ", nullptr);\n";
            else
            {
                o << "    if (dil_connected_)\n    {\n        const dil_args_" << k.name << "_ args_{";
                for (size_t i = 0; i < k.params.size(); ++i)
                    o << (i ? ", &a" : " &a") << i;
                o << " };\n        dil::emit_connected(*this, " << si << ", &args_);\n    }\n";
            }
            o << "}\n";''')
# the receiver: a trampoline per connection
e.rep(r'''        for (const Element* e : info.elements)
            if (!e->owning_repeat)
                for (const Handler& h : e->handlers)
                    o << "    static void h" << h.index << "_(" << handler_params(h) << ");\n";

        // What a positioner's transitions read of ViewTransition, per item.''', r'''        for (const Element* e : info.elements)
            if (!e->owning_repeat)
                for (const Handler& h : e->handlers)
                    o << "    static void h" << h.index << "_(" << handler_params(h) << ");\n";

        // v9: a signal connected through a handle, into one of the functions.
        for (size_t i = 0; i < info.connections.size(); ++i)
            o << "    static void dil_conn" << i << "_(void* self_, dil::HandleRef from_, const void* args_);\n";

        // What a positioner's transitions read of ViewTransition, per item.''')
e.rep(r'''        // ---- sync -----------------------------------------------------------
        //
        // A `bind` reads app state every frame.''', r'''        // ---- connections ----------------------------------------------------
        for (size_t i = 0; i < info.connections.size(); ++i)
        {
            const Connection&   cn = info.connections[i];
            const CallbackDecl& k  = cn.from->callbacks[(size_t)cn.signal];
            o << "\nvoid " << c.name << "::dil_conn" << i
              << "_(void* self_, dil::HandleRef from_, const void* args_)\n{\n"
                 "    " << c.name << "& self = *static_cast<" << c.name << "*>(self_);\n";
            if (k.params.empty())
                o << "    (void)args_;\n";
            else
                o << "    const auto& a_ = *static_cast<const " << cn.from->name << "::dil_args_" << k.name
                  << "_*>(args_);\n";
            std::string args;
            if (cn.fn->uses_ctx)
            {
                o << "    const dil::Ctx no_frame_{};\n"
                     "    const dil::Ctx& c = self.ctx_ ? *self.ctx_ : no_frame_;\n";
                args = "c, ";
            }
            const Type& first = cn.fn->params[0].type;
            args += first.comp ? "dil::Handle<" + first.name + ">(from_)" : std::string("from_");
            for (size_t p = 0; p < k.params.size(); ++p)
                args += ", *a_.a" + std::to_string(p);
            o << "    self.fn_" << cn.fn->name << "(" << args << ");\n}\n";
        }

        // ---- sync -----------------------------------------------------------
        //
        // A `bind` reads app state every frame.''')
e.save()
print('ok')
