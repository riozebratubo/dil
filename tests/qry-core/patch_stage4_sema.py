p = r'dil\compiler\dil_sema.cpp'
s = open(p, newline='').read()
crlf = '\r\n' in s
s = s.replace('\r\n', '\n')


def rep(old, new, count=1):
    global s
    assert old in s, old[:80]
    assert s.count(old) >= 1
    s = s.replace(old, new, count)


# ---- the property table, the enum's names -------------------------------------------
rep('''// The animation elements. None is an item, so none takes kCommon.''',
'''// A Query: the answer of a .qry block run on the database worker (the plan stage
// 4), reported the way a Request's is -- polled, never written from DIL. The
// block's own properties are not in this table: they vary per query, and are
// resolved against the catalog `--queries` gave the compile.
//
// `failure` is a QryFailure, the enum dilc writes into the generated header when
// a screen holds a Query; behind it is the int dil::sql::qry::Failure already is.
const PropSpec kQuery[] = {
    { "busy",      TypeKind::Bool,   false, false, Sink::Poll, "busy"       },
    { "success",   TypeKind::Bool,   false, false, Sink::Poll, "success"    },
    { "message",   TypeKind::String, false, false, Sink::Poll, "message"    },
    { "code",      TypeKind::Int,    false, false, Sink::Poll, "code"       },
    { "changes",   TypeKind::Int,    false, false, Sink::Poll, "changes"    },
    { "lastRowid", TypeKind::Int,    false, false, Sink::Poll, "last_rowid" },
    { "rowCount",  TypeKind::Int,    false, false, Sink::Poll, "row_count"  },
    { "elapsed",   TypeKind::Real,   false, false, Sink::Poll, "elapsed"    },
    { "failure",   TypeKind::Int,    false, false, Sink::Poll, "failure",
      TypeKind::Unknown, "QryFailure" },
};

// The DIL enum a Query's `failure` reads as: dil::sql::qry::Failure, name for
// name and value for value.
const char* const kQryFailureNames[] = {
    "None", "MissingField", "Require", "UnknownField", "BadField", "NoQuery", "Instance",
    "NotOpen", "Busy", "Constraint", "Sql", "BadColumn", "Migration", "Schema",
};

// The animation elements. None is an item, so none takes kCommon.''')

# ---- signals --------------------------------------------------------------------------
rep('''const SignalSpec kShortcutSignals[] = {''',
'''// A Query's two, the same as a Request's: from the element's tick, inside build().
const SignalSpec kQuerySignals[] = {
    { "finished", "on_finished", "finished_ctx", nullptr, 0 },
    { "failed",   "on_failed",   "failed_ctx",   nullptr, 0 },
};

const SignalSpec kShortcutSignals[] = {''')

rep('''    if (kind == "Request")
        return give(kRequestSignals, sizeof(kRequestSignals) / sizeof(*kRequestSignals));''',
'''    if (kind == "Request")
        return give(kRequestSignals, sizeof(kRequestSignals) / sizeof(*kRequestSignals));
    if (kind == "Query")
        return give(kQuerySignals, sizeof(kQuerySignals) / sizeof(*kQuerySignals));''')

# ---- kinds that are in the tree and not in the picture ---------------------------------
rep('''kind != "Timer" && kind != "Shortcut" && kind != "Request" && !is_native_object(kind);''',
    '''kind != "Timer" && kind != "Shortcut" && kind != "Request" && kind != "Query" &&
           !is_native_object(kind);''')

rep('''    if (kind == "Request")    return look(kRequest, name);''',
    '''    if (kind == "Request")    return look(kRequest, name);
    if (kind == "Query")      return look(kQuery, name);''')

rep('''        add(kRequest);
        add(kAnimation);''', '''        add(kRequest);
        add(kQuery);
        add(kAnimation);''')

rep('''"Component", "Timer", "Request",
                                             "ListModel",''', '''"Component", "Timer", "Request", "Query",
                                             "ListModel",''')

rep('''k->kind == "Component" || k->kind == "Timer" || k->kind == "Request")''',
    '''k->kind == "Component" || k->kind == "Timer" || k->kind == "Request" ||
                k->kind == "Query")''')

rep('''to->kind == "Timer" ||
                to->kind == "Shortcut" || to->kind == "Request" || is_native_object(to->kind) ||''',
    '''to->kind == "Timer" ||
                to->kind == "Shortcut" || to->kind == "Request" || to->kind == "Query" ||
                is_native_object(to->kind) ||''')

rep('''kind_of(e) != "Timer" && kind_of(e) != "Shortcut" && kind_of(e) != "Request" &&
               !is_native_object(kind_of(e));''',
    '''kind_of(e) != "Timer" && kind_of(e) != "Shortcut" && kind_of(e) != "Request" &&
               kind_of(e) != "Query" && !is_native_object(kind_of(e));''')

rep('''t->kind == "Timer" || t->kind == "Shortcut" || t->kind == "Request" ||
            is_native_object(t->kind))''',
    '''t->kind == "Timer" || t->kind == "Shortcut" || t->kind == "Request" ||
            t->kind == "Query" || is_native_object(t->kind))''')

# ---- the enum ---------------------------------------------------------------------------
rep('''    static bool holds_request(const File& f)
    {
        std::function<bool(const Element&)> walk = [&](const Element& e) -> bool {
            if (e.kind == "Request")
                return true;''',
    '''    static bool holds_request(const File& f, const char* kind = "Request")
    {
        std::function<bool(const Element&)> walk = [&](const Element& e) -> bool {
            if (e.kind == kind)
                return true;''')

rep('''        auto taken = [&](const std::string& n, Loc loc) {
            const bool primitive =''',
    '''        // QryFailure, the same for a Query: dil::sql::qry::Failure by another name.
        if (holds_request(f, "Query"))
        {
            bool have = false;
            for (EnumDecl& e : f.enums)
                if (e.name == "QryFailure")
                {
                    have = true;
                    if (!e.builtin)
                        d_.error(e.loc, "'QryFailure' is DIL's own: it is the enum a Query's "
                                        "'failure' reads as");
                }
            if (!have)
            {
                EnumDecl d;
                d.name    = "QryFailure";
                d.builtin = true;
                for (size_t i = 0; i < sizeof(kQryFailureNames) / sizeof(*kQryFailureNames); ++i)
                {
                    EnumItem it;
                    it.name      = kQryFailureNames[i];
                    it.has_value = true;
                    it.value     = (long long)i;
                    d.items.push_back(it);
                }
                f.enums.insert(f.enums.begin(), d);
            }
        }

        auto taken = [&](const std::string& n, Loc loc) {
            const bool primitive =''')

# ---- element shape ---------------------------------------------------------------------
rep('''            if (e->kind == "Request")
                request_shape(*e);''',
    '''            if (e->kind == "Request")
                request_shape(*e);
            if (e->kind == "Query")
                query_shape(*e);''')

# ---- the Query functions --------------------------------------------------------------
rep('''    void assignment(Component& c, Info& info, Element& e, Assignment& a)
    {''',
'''    //-------------------------------------------------------------------------
    // Query
    //-------------------------------------------------------------------------
    //
    // `Query { query: "recentPosts"; userId: 7 }` names a runnable block of the
    // .qry files this compile was given and sets that block's properties as if
    // they were properties of the element -- the same arrangement as a Request,
    // and checked in the same places: the id, the property names and types,
    // whether the block can be run from DIL at all.

    static Type qry_prop_type(const QryProp& p)
    {
        switch (p.type.kind)
        {
        case QType::Int:        return Type::Int;
        case QType::Real:       return Type::Real;
        case QType::Bool:       return Type::Bool;
        case QType::StringList: return Type::list_of(Type::String);
        default:                break;
        }
        return Type::String;
    }

    static Type qry_read_type(QType t)
    {
        switch (t)
        {
        case QType::Int:  return Type::Int;
        case QType::Real: return Type::Real;
        case QType::Bool: return Type::Bool;
        default:          return Type::String;
        }
    }

    static const QryProp* qry_prop_named(const QryQuery& q, const std::string& name)
    {
        for (const QryProp& p : q.props)
            if (p.name == name)
                return &p;
        return nullptr;
    }

    static std::vector<std::string> qry_prop_names(const QryQuery& q)
    {
        std::vector<std::string> v;
        for (const QryProp& p : q.props)
            v.push_back(p.name);
        return v;
    }

    // `query: "recentPosts"`, read before anything else on the element: the rest
    // of its properties are that query's. The assignment itself is taken out of
    // the list once read, so that nothing downstream looks for a property by
    // that name. An id that does not resolve, or a block DIL cannot run, is said
    // here and leaves `e.qry` empty, so the rest is quiet about it.
    void query_shape(Element& e)
    {
        if (!e.children.empty())
            d_.error(e.children[0]->loc, "a Query holds no elements");

        int at = -1;
        for (size_t i = 0; i < e.props.size(); ++i)
            if (e.props[i].name == "query")
                at = (int)i;

        if (at < 0)
        {
            d_.error(e.loc, "a Query needs 'query:', the id of a query declared in a .qry");
            return;
        }

        const Loc   loc = e.props[(size_t)at].loc;
        const Expr* v   = e.props[(size_t)at].value.get();
        if (!v || v->kind != ExprKind::StringLit)
        {
            d_.error(loc, "'query' is the id of a declared query, written out: query: \\"recentPosts\\"");
            e.props.erase(e.props.begin() + at);
            return;
        }
        const std::string id = v->text;
        e.props.erase(e.props.begin() + at);

        if (!opt_.queries || opt_.queries->empty())
        {
            d_.error(loc, "this screen is compiled against no .qry file, so there is no query '" + id +
                          "'; name the file in QUERIES, beside DIL, where the app is declared");
            return;
        }

        const QryCatalogEntry* found = opt_.queries->find(id);
        if (!found)
        {
            d_.error(loc, "no query has the id '" + id + "'" + did_you_mean(id, opt_.queries->ids()));
            return;
        }

        std::string why;
        if (!qry_element_runnable(*found->q, why))
        {
            d_.error(loc, "'" + id + "': " + why);
            return;
        }

        // A property with no default and no `: null` has to be given a value:
        // the run would fail with MissingField, and from DIL there is no other
        // place to set it. One DIL cannot give is refused for the same reason.
        bool ok = true;
        for (const QryProp& p : found->q->props)
        {
            if (p.has_default || p.omit)
                continue;
            if (!qry_prop_settable(p))
            {
                d_.error(loc, "'" + id + "' has the property '" + p.name + "' with no default, of a type "
                              "(" + std::string(qtype_name(p.type.kind)) + ") that DIL cannot give; run "
                              "it from C++, or give the property a default");
                ok = false;
                continue;
            }
            bool set = false;
            for (const Assignment& a : e.props)
                set = set || a.name == p.name;
            if (!set)
            {
                d_.error(loc, "'" + id + "' declares '" + p.name + "' with no default, so it has to be "
                              "given one here: " + p.name + ": ...");
                ok = false;
            }
        }
        if (ok)
            e.qry = found;
    }

    // `result.value`, `result.found`, `result.<member>`, in a handler on a
    // Query. The element's own facts -- failure, message, rowCount -- are
    // properties of the element and are read by their bare names.
    Type query_result(Expr& e, Element& on, Env& env)
    {
        (void)env;   // nothing here is recorded: a result is read in a handler
        if (!on.qry)
            return e.type = Type::Unknown;   // the id never resolved; already reported

        const QryQuery&                  q     = *on.qry->q;
        const std::vector<QryResultRead> reads = qry_result_reads(q);

        for (const QryResultRead& r : reads)
            if (r.name == e.text)
            {
                e.ref      = Ref::QryResult;
                e.ref_elem = &on;
                e.a.clear();   // the base named nothing of its own
                return e.type = qry_read_type(r.type);
            }

        if (reads.empty())
        {
            const bool rows = q.mapping.rows;
            d_.error(e.loc, rows && q.mapping.shape != QReturns::One
                                ? "query '" + q.final_id + "' returns a list, which a screen reads through "
                                  "a model: add `into model \\"...\\"` to it, or read it from C++"
                            : rows
                                ? "query '" + q.final_id + "' returns rows of the app's own class, whose "
                                  "members DIL cannot see; read it from C++, or leave out `entity:` so "
                                  "dilc writes the row"
                                : "query '" + q.final_id + "' declares no result, so there is nothing to read");
        }
        else
        {
            std::vector<std::string> names;
            for (const QryResultRead& r : reads)
                names.push_back(r.name);
            d_.error(e.loc, "query '" + q.final_id + "'s result has no '" + e.text + "'" +
                            did_you_mean(e.text, names));
        }
        return e.type = Type::Unknown;
    }

    // One of the properties the .qry declared, written like a property of the
    // element and set through the typed setter on the query object beside it.
    bool query_assignment(Component& c, Info& info, Element& e, Assignment& a)
    {
        const QryQuery& q = *e.qry->q;
        const QryProp*  p = qry_prop_named(q, a.name);
        if (!p)
        {
            if (find_spec("Query", a.name))
                d_.error(a.loc, "'" + a.name + "' is what a Query reports; it cannot be given a value");
            else
                d_.error(a.loc, "query '" + q.final_id + "' has no property '" + a.name + "'" +
                                did_you_mean(a.name, qry_prop_names(q)));
            return false;
        }
        if (!qry_prop_settable(*p))
        {
            d_.error(a.loc, "'" + a.name + "' is of a type (" + std::string(qtype_name(p->type.kind)) +
                            ") that DIL cannot give; run the query from C++ to set it");
            return false;
        }

        a.qry_prop = p;
        a.geometry = false;

        const Type want = qry_prop_type(*p);

        Slot tmp;
        Env  env;
        env.comp = &c;
        env.info = &info;
        env.elem = &e;
        env.slot = &tmp;

        const Type got = check_assign(*a.value, env, want);
        require_assignable(got, want, a.value->loc, "'" + a.name + "'");
        reject_percent(*a.value);

        add_slot(info, e, a, std::move(tmp));
        return true;
    }

    void assignment(Component& c, Info& info, Element& e, Assignment& a)
    {''')

rep('''        if (kind_of(e) == "Request")
        {
            if (e.req)
                request_assignment(c, info, e, a);
            return;
        }''',
    '''        if (kind_of(e) == "Request")
        {
            if (e.req)
                request_assignment(c, info, e, a);
            return;
        }

        // A Query's, the same way: the block's own properties, or a mistake.
        if (kind_of(e) == "Query")
        {
            if (e.qry)
                query_assignment(c, info, e, a);
            return;
        }''')

# ---- result.<member> ---------------------------------------------------------------------
rep('''        if (base.kind == ExprKind::Ident && base.text == "result" &&
            !is_local_or_param(env, base.text) && env.elem && kind_of(*env.elem) == "Request" &&
            !(env.info && find_id(*env.info, "result", env.elem)))
            return request_result(e, *env.elem, env);''',
    '''        if (base.kind == ExprKind::Ident && base.text == "result" &&
            !is_local_or_param(env, base.text) && env.elem && kind_of(*env.elem) == "Request" &&
            !(env.info && find_id(*env.info, "result", env.elem)))
            return request_result(e, *env.elem, env);

        // ...and a Query's, which reads the row a `returns: one` came back with,
        // or the scalar.
        if (base.kind == ExprKind::Ident && base.text == "result" &&
            !is_local_or_param(env, base.text) && env.elem && kind_of(*env.elem) == "Query" &&
            !(env.info && find_id(*env.info, "result", env.elem)))
            return query_result(e, *env.elem, env);''')

# ---- methods ----------------------------------------------------------------------------
rep('''        const bool canvas      = !on.instance_of && on.kind == "Canvas";
        const bool canvas_call = e.text == "requestPaint";

        if ((!timer || !known) && (!request || !req_call) && (!canvas || !canvas_call))
        {
            d_.error(e.loc, timer
                ? "a Timer has no method '" + e.text + "'; it has start, stop and restart"
                : request
                ? "a Request has no method '" + e.text + "'; it has send and cancel"''',
    '''        const bool canvas      = !on.instance_of && on.kind == "Canvas";
        const bool canvas_call = e.text == "requestPaint";

        // A Query's: run() and cancel(), which change what is happening too.
        const bool query    = !on.instance_of && on.kind == "Query";
        const bool qry_call = e.text == "run" || e.text == "cancel";

        if ((!timer || !known) && (!request || !req_call) && (!canvas || !canvas_call) &&
            (!query || !qry_call))
        {
            d_.error(e.loc, timer
                ? "a Timer has no method '" + e.text + "'; it has start, stop and restart"
                : request
                ? "a Request has no method '" + e.text + "'; it has send and cancel"
                : query
                ? "a Query has no method '" + e.text + "'; it has run and cancel"''')

rep('''        if (request && e.text == "send" && !sendable(on))
        {''',
    '''        if ((request && e.text == "send" && !sendable(on)) || (query && e.text == "run" && !on.qry))
        {''')

rep('''            d_.error(e.loc, request
                ? "a binding cannot send or cancel a request; do it from a handler"''',
    '''            d_.error(e.loc, request
                ? "a binding cannot send or cancel a request; do it from a handler"
                : query
                ? "a binding cannot run or cancel a query; do it from a handler"''')

# ---- schema and runtime class ------------------------------------------------------------
rep('''DILC_SCHEMA_TABLE(kTimer) DILC_SCHEMA_TABLE(kRequest) DILC_SCHEMA_TABLE(kAnimation)''',
    '''DILC_SCHEMA_TABLE(kTimer) DILC_SCHEMA_TABLE(kRequest) DILC_SCHEMA_TABLE(kQuery) DILC_SCHEMA_TABLE(kAnimation)''')

rep('''    { "Request",                   "dil::RequestNode" },''',
    '''    { "Request",                   "dil::RequestNode" },
    { "Query",                     "dil::QueryNode" },''')

if crlf:
    s = s.replace('\n', '\r\n')
open(p, 'w', newline='').write(s)
print('ok')
