p = r'dil\compiler\dil_emit.cpp'
s = open(p, newline='').read()
crlf = '\r\n' in s
s = s.replace('\r\n', '\n')


def rep(old, new, count=1):
    global s
    assert old in s, old[:80]
    s = s.replace(old, new, count)


# ---- result.<x> --------------------------------------------------------------------------
rep('''        case Ref::ReqResult:
            return request_result_read(*e.ref_elem, e.text, self);''',
    '''        case Ref::ReqResult:
            return request_result_read(*e.ref_elem, e.text, self);

        // `result.value` in a Query's handler: off the Result the last answer
        // filled.
        case Ref::QryResult:
            return query_result_read(*e.ref_elem, e.text, self);''')

# ---- run() and cancel() -------------------------------------------------------------------
rep('''            if (!e.ref_elem->instance_of && e.ref_elem->kind == "Request")
                return request_call(e, k);''',
    '''            if (!e.ref_elem->instance_of && e.ref_elem->kind == "Request")
                return request_call(e, k);
            if (!e.ref_elem->instance_of && e.ref_elem->kind == "Query")
                return query_call(e, k);''')

rep('''    // A pointer to what an access path names: "" is this object, "self." the''',
    '''    // `notes.run()` and `notes.cancel()`.
    //
    // The same arrangement as request_call(), over dil::sql::qry's worker: run()
    // stops whatever was in flight, takes a token for this one and hands the
    // worker the query, whose completion comes back on the frame thread. The
    // completion captures the token, which the node bumps when it is destroyed
    // or cancelled, so an answer that arrives for a screen that is gone, a query
    // that was cancelled or one a second run() superseded touches nothing.
    std::string query_call(const Expr& e, const Ek& k) const
    {
        const Element&    el  = *e.ref_elem;
        const std::string on  = k.of(&el);
        const std::string var = on + el.var;

        if (e.text == "cancel")
            return var + ".cancel()";

        const std::string p    = pointer_to(on);
        const std::string cls  = query_class(el);
        const bool        keep = el.qry && !qry_result_reads(*el.qry->q).empty();

        return "[&]{ const uint32_t g_ = " + var + ".begin(); "
               "const std::shared_ptr<uint32_t> t_ = " + var + ".token(); "
               "auto* const p_ = " + p + "; " +
               var + ".handle = " + var + "q_.run_async("
               "[p_, t_, g_](const " + cls + "::Result& r_) { "
               "if (*t_ != g_) return; " +
               (keep ? "p_->" + el.var + "r_ = r_; " : std::string()) +
               "p_->" + el.var + ".settle(r_.success, (int)r_.failure, r_.sqlite_code, r_.message, "
               "r_.changes, r_.last_rowid, r_.row_count, r_.elapsed_us); }); }()";
    }

    // A pointer to what an access path names: "" is this object, "self." the''')

# ---- includes -------------------------------------------------------------------------------
rep('''        // Whatever this file imports: its components are held by value here, so
        // their definitions have to be visible.''',
    '''        // A Query: the node it is, and the generated header of every .qry whose
        // class this file holds. dil_query.h names dil::sql::qry, which the core
        // runtime does not, so only a screen that wrote one includes it.
        {
            std::vector<std::string> qry_headers;
            for (const Info* info : own_infos_)
                for (const Element* e : info->elements)
                    if (e->qry)
                    {
                        bool seen = false;
                        for (const std::string& h : qry_headers)
                            seen = seen || h == e->qry->header;
                        if (!seen)
                            qry_headers.push_back(e->qry->header);
                    }
            if (!qry_headers.empty())
            {
                o << "#include \\"dil/runtime/dil_query.h\\"\\n";
                for (const std::string& h : qry_headers)
                    o << "#include \\"" << h << "\\"\\n";
            }
        }

        // Whatever this file imports: its components are held by value here, so
        // their definitions have to be visible.''')

# ---- helpers next to the Request's -----------------------------------------------------------
rep('''    // An element's C++ type: a runtime class, or a component's own class when
    // the element is an instance of one.''',
    '''    // The class a Query element runs: the one its .qry compiled into.
    static std::string query_class(const Element& e)
    {
        return e.qry ? "::" + e.qry->cxx() : std::string();
    }

    // One part of a Query's Result, as the .dil writes it after `result.`.
    static std::string query_result_read(const Element& el, const std::string& name,
                                         const std::string& self)
    {
        const std::string r = self + el.var + "r_";
        if (!el.qry)
            return r;
        for (const QryResultRead& x : qry_result_reads(*el.qry->q))
            if (x.name == name)
                return qry_result_cxx(x, r);
        return r;
    }

    // Beside the node, the two members only a Query needs: the query itself,
    // which its property bindings write into, and the last answer, which its
    // handlers read -- kept only when there is something in it to read (a list
    // is read through its model, and is not copied).
    static std::string query_members(const Element& e, const char* indent)
    {
        if (!e.qry)
            return std::string();
        const std::string cls = query_class(e);
        std::string       out = std::string(indent) + cls + " " + e.var + "q_;   // what it runs\\n";
        if (!qry_result_reads(*e.qry->q).empty())
            out += std::string(indent) + cls + "::Result " + e.var + "r_;   // ...and what came back\\n";
        return out;
    }

    // An element's C++ type: a runtime class, or a component's own class when
    // the element is an instance of one.''')

rep('''                o << request_members(*e, "        ");''',
    '''                o << request_members(*e, "        ");
                o << query_members(*e, "        ");''')
rep('''                o << request_members(*e, "    ");''',
    '''                o << request_members(*e, "    ");
                o << query_members(*e, "    ");''')

# ---- writing a property ------------------------------------------------------------------------
rep('''        if (a.req_field && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.req_field->setter << "("
              << ex(*a.value, Ek{}) << ");\\n";
            return;
        }''',
    '''        if (a.req_field && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.req_field->setter << "("
              << ex(*a.value, Ek{}) << ");\\n";
            return;
        }

        // A Query's, the same way: the typed setter on the query object.
        if (a.qry_prop && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.qry_prop->name << "(" << ex(*a.value, Ek{}) << ");\\n";
            return;
        }''')

rep('''        if (a.req_field)
            return on + e.var + "q_.set_" + a.req_field->setter + "(" + ex(*a.value, member) + ");";''',
    '''        if (a.req_field)
            return on + e.var + "q_.set_" + a.req_field->setter + "(" + ex(*a.value, member) + ");";
        if (a.qry_prop)
            return on + e.var + "q_.set_" + a.qry_prop->name + "(" + ex(*a.value, member) + ");";''')

if crlf:
    s = s.replace('\n', '\r\n')
open(p, 'w', newline='').write(s)
print('ok')
