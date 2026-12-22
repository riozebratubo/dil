p = r'dil\compiler\dil_qry_emit.cpp'
s = open(p, newline='').read()
crlf = '\r\n' in s
s = s.replace('\r\n', '\n')

def rep(old, new, count=1):
    global s
    assert old in s, old[:60]
    s = s.replace(old, new, count)

# --- header includes
rep('''        o << "#include <optional>\\n";
        o << "#include <string>\\n";
        o << "#include <utility>\\n";
        o << "#include <vector>\\n\\n";''',
'''        o << "#include <functional>\\n";
        o << "#include <memory>\\n";
        o << "#include <optional>\\n";
        o << "#include <string>\\n";
        o << "#include <utility>\\n";
        o << "#include <vector>\\n\\n";''')

# --- library namespace: per_thread additions
rep('''            o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db);\\n";
            o << "} // namespace " << db.id << "\\n";''',
'''            o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db);\\n";
            if (db.connection.set && db.connection.v == "per_thread")
            {
                o << "\\n// `connection: per_thread`: the layer's connections, one for each thread that runs a\\n"
                     "// query -- opened on its first use, closed when the thread ends. open() is called once,\\n"
                     "// before the first query; nothing is migrated for you.\\n";
                o << "::dil::sql::qry::Home&       home();\\n";
                o << "::dil::sql::qry::Outcome     open(const char* path, const ::dil::sql::Options& options = "
                     "::dil::sql::Options());\\n";
                o << "void                         close();\\n";
                o << "::dil::sql::Database*        connection();   // this thread's; null when not open\\n";
                o << "::dil::sql::qry::Outcome     migrate();      // on this thread's connection\\n";
                o << "::dil::sql::qry::CheckResult check_schema();\\n";
            }
            o << "} // namespace " << db.id << "\\n";''')

# --- database_source: per_thread definitions
rep('''        o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db)\\n{\\n"
             "    return ::dil::sql::qry::check_schema(db, kDesc);\\n}\\n";
        o << "\\n} // namespace " << db.id << "\\n";''',
'''        o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db)\\n{\\n"
             "    return ::dil::sql::qry::check_schema(db, kDesc);\\n}\\n";
        if (db.connection.set && db.connection.v == "per_thread")
        {
            o << "\\n::dil::sql::qry::Home& home()\\n{\\n"
                 "    // Made once and never freed: a worker thread may still be looking at it when the\\n"
                 "    // process ends.\\n"
                 "    static ::dil::sql::qry::Home* h = new ::dil::sql::qry::Home;\\n"
                 "    return *h;\\n}\\n\\n";
            o << "::dil::sql::qry::Outcome open(const char* path, const ::dil::sql::Options& options)\\n{\\n"
                 "    return home().open(path, options);\\n}\\n\\n";
            o << "void close()\\n{\\n    home().close();\\n}\\n\\n";
            o << "::dil::sql::Database* connection()\\n{\\n    return home().connection();\\n}\\n\\n";
            o << "::dil::sql::qry::Outcome migrate()\\n{\\n"
                 "    std::string           why;\\n"
                 "    ::dil::sql::Database* c = home().connection(&why);\\n"
                 "    if (!c)\\n    {\\n        ::dil::sql::qry::Outcome o;\\n"
                 "        ::dil::sql::qry::fail_outcome(o, ::dil::sql::qry::Failure::NotOpen, why);\\n"
                 "        return o;\\n    }\\n"
                 "    return migrate(*c);\\n}\\n\\n";
            o << "::dil::sql::qry::CheckResult check_schema()\\n{\\n"
                 "    std::string           why;\\n"
                 "    ::dil::sql::Database* c = home().connection(&why);\\n"
                 "    if (!c)\\n    {\\n        ::dil::sql::qry::CheckResult r;\\n"
                 "        ::dil::sql::qry::fail_outcome(r, ::dil::sql::qry::Failure::NotOpen, why);\\n"
                 "        return r;\\n    }\\n"
                 "    return check_schema(*c);\\n}\\n";
        }
        o << "\\n} // namespace " << db.id << "\\n";''')

# --- descriptor: the home
rep('''        o << "    &" << q.name << "::run_text\\n";
        o << "};\\n\\n";''',
'''        o << "    &" << q.name << "::run_text,\\n";
        o << "    " << (per_thread(q) ? "&" + opt_.ns + "::" + q.db->id + "::home" : std::string("nullptr")) << "\\n";
        o << "};\\n\\n";''')

# --- run(): the model split
rep('''        o << q.name << "::Result " << q.name << "::run(" << run_params(q) << ") const\\n{\\n";''',
'''        if (has_model(q))
        {
            o << q.name << "::Result " << q.name << "::run(" << run_params(q) << ") const\\n{\\n"
              << "    Result r = run_raw(db);\\n    land(r);\\n    return r;\\n}\\n\\n";
            land_source(o, q);
        }
        o << q.name << "::Result " << q.name << "::" << core_name(q) << "(" << run_params(q) << ") const\\n{\\n";''')

# --- rows: the row count
rep('''        o << "    run.finish();\\n";
        o << "    if (!r.success)\\n        " << (p == Payload::List ? "r.rows.clear();" : "r.row.reset();")
          << "\\n";''',
'''        o << "    run.finish();\\n";
        o << "    if (!r.success)\\n        " << (p == Payload::List ? "r.rows.clear();" : "r.row.reset();")
          << "\\n";
        o << "    r.row_count = " << (p == Payload::List ? "(int64_t)r.rows.size();" : "r.row ? 1 : 0;") << "\\n";''')

# --- run_text: the count is the Outcome's now
rep('''        if (payload(q) == Payload::List)
            o << "    out.row_count = (int64_t)r.rows.size();\\n";
        else if (payload(q) == Payload::One)
            o << "    out.row_count = r.row ? 1 : 0;\\n";
        else if (payload(q) == Payload::Exists)
            o << "    out.exists = r.exists;\\n";''',
'''        if (payload(q) == Payload::Exists)
            o << "    out.exists = r.exists;\\n";''')

# --- land()
rep('''    void run_text_source(std::ostringstream& o, const QryQuery& q)
    {''',
'''    // `into model`: what has to wait for the frame thread. A query that failed
    // leaves the model exactly as it was.
    void land_source(std::ostringstream& o, const QryQuery& q)
    {
        o << "// " << opt_.source_name << ":" << q.into_model.loc.line << " -- into model "
          << cxx_string(q.into_model.v) << ". Here and not on the worker: it is rows a view is built\\n"
          << "// from, and listeners hear about it.\\n";
        o << "void " << q.name << "::land(Result& r)\\n{\\n";
        o << "    if (!r.success)\\n        return;\\n";
        o << "    r.row_count = (int64_t)r.rows.size();\\n";
        if (q.model_key.set)
            o << "    ::dil::net::req::merge_model(" << q.into_model.v << ", std::move(r.rows),\\n"
              << "        [](const Row& row_) { return DIL_QRY_READ(row_, " << q.model_key.v << "); });\\n";
        else
            o << "    ::dil::net::req::fill_model(" << q.into_model.v << ", std::move(r.rows));\\n";
        o << "    r.rows.clear();\\n}\\n\\n";
    }

    void run_text_source(std::ostringstream& o, const QryQuery& q)
    {''')

# --- source includes
rep('''        o << "#include \\"" << opt_.header_name << "\\"\\n\\n";
        o << "#include <utility>\\n\\n";''',
'''        o << "#include \\"" << opt_.header_name << "\\"\\n\\n";
        o << "#include <utility>\\n\\n";
        bool any_model = false;
        for (const QryQuery* q : queries())
            any_model = any_model || has_model(*q);
        if (any_model)
            o << "// `into model`: header-only, and names nothing of dil::net's transport.\\n"
                 "#include \\"dil/net/dil_net_req_model.h\\"\\n\\n";''')

if crlf:
    s = s.replace('\n', '\r\n')
open(p, 'w', newline='').write(s)
print('ok')
