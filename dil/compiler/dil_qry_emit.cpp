// dilc: a resolved .qry, as C++.
//
// Two files per .qry: a header with an enum per `enum`, a namespace per
// Database (migrate(), check_schema()) and a class per query -- typed setters,
// a Result shaped by `returns:`, run(db) -- and a .cpp holding the code of each
// run() and the descriptors, which are static const data. No SQL parser and no
// .qry text reaches the device: what does is the SQL of each query, cut into
// text and binds and holes, and the descriptors the registry reads.
//
// The descriptors are written positionally rather than with designated
// initializers, which are C++20. dil/sql/dil_sql_qry.h is the contract -- change
// a member there and this must follow.

#include "dil_qry_ast.h"
#include "dil_cxx_literal.h"
#include "../sql/dil_sql_gen.h"   // gen::quote, for `returning`

#include <stdio.h>

#include <algorithm>
#include <map>
#include <set>
#include <sstream>

namespace dilc {

namespace {

std::string cxx_string(const std::string& s)
{
    return cxx_string_literal(s);
}

const char* field_enum(QType t)
{
    switch (t)
    {
    case QType::Int:        return "FieldType::Int";
    case QType::Real:       return "FieldType::Real";
    case QType::Bool:       return "FieldType::Bool";
    case QType::String:     return "FieldType::String";
    case QType::IntList:    return "FieldType::IntList";
    case QType::RealList:   return "FieldType::RealList";
    case QType::StringList: return "FieldType::StringList";
    case QType::Enum:       return "FieldType::Enum";
    }
    return "FieldType::String";
}

const char* col_enum(QColType t)
{
    switch (t)
    {
    case QColType::Int:    return "ColType::Int";
    case QColType::Real:   return "ColType::Real";
    case QColType::String: return "ColType::String";
    case QColType::Bool:   return "ColType::Bool";
    case QColType::Bytes:  return "ColType::Bytes";
    }
    return "ColType::Int";
}

// The type of one property's value, as the generated class spells it.
std::string value_type(const QTypeRef& t)
{
    switch (t.kind)
    {
    case QType::Int:        return "int64_t";
    case QType::Real:       return "double";
    case QType::Bool:       return "bool";
    case QType::String:     return "std::string";
    case QType::IntList:    return "std::vector<int64_t>";
    case QType::RealList:   return "std::vector<double>";
    case QType::StringList: return "std::vector<std::string>";
    case QType::Enum:       return t.en;
    }
    return "int64_t";
}

std::string literal_cxx(const QTypeRef& t, const QLiteral& l)
{
    switch (t.kind)
    {
    case QType::Int:
        // The text is "%lld" of the value: the least int64 is spelled apart
        // (dilc review 2026-11-04h).
        return "int64_t(" + (l.text == "-9223372036854775808" ? std::string("-9223372036854775807 - 1") : l.text) + ")";
    case QType::Real:   return "double(" + l.text + ")";
    case QType::Bool:   return l.text;
    case QType::String: return "std::string(" + cxx_string(l.text) + ")";
    case QType::Enum:   return t.en + "::" + l.text;
    default:
    {
        QTypeRef el;
        el.kind = qtype_elem(t.kind);
        std::string out = value_type(t) + "{";
        for (size_t i = 0; i < l.items.size(); ++i)
            out += (i ? ", " : "") + literal_cxx(el, l.items[i]);
        return out + "}";
    }
    }
}

bool required(const QryProp& p) { return !p.has_default && !p.omit; }

std::string one_line(const std::string& s)
{
    std::string out;
    bool        space = false;
    for (char c : s)
    {
        if (c == '\n' || c == '\r' || c == '\t' || c == ' ')
        {
            space = !out.empty();
            continue;
        }
        if (space)
            out += ' ';
        space = false;
        out += c;
    }
    return out;
}

// The accessors the C++ compiler tries for a member, first to last, for
// --dump-qry: the setters a read fills it with, the getters a write reads.
std::string setter_forms(const std::string& m)
{
    return "set_" + m + "() | set" + qry_upper_camel(m) + "() | ." + m;
}

std::string getter_forms(const std::string& m)
{
    std::string lower = qry_camel(m);
    for (char& ch : lower)
        if (ch != '_')
        {
            ch = (char)tolower((unsigned char)ch);
            break;
        }
    const std::string up = qry_upper_camel(m);
    return m + "() | " + (lower != m ? lower + "() | " : std::string()) + "is" + up + "() | get" + up + "() | ." + m;
}

// The hits of a fixed mapping, in the order the members are set.
std::vector<size_t> set_order(const QryQuery::Mapping& m)
{
    std::vector<size_t> order(m.hit_rules.size());
    for (size_t i = 0; i < order.size(); ++i)
        order[i] = i;
    auto key = [&](size_t i) {
        const QryQuery::MapRule& r = m.rules[m.hit_rules[i]];
        return QryMapRuleOrder{ r.natural, m.hit_at[i], r.order };
    };
    std::stable_sort(order.begin(), order.end(),
                     [&](size_t a, size_t b) { return qry_sets_before(key(a), key(b)); });
    return order;
}

class Emitter
{
public:
    Emitter(const QryFile& f, const QryEmitOptions& o)
        : f_(f)
        , opt_(o)
    {
    }

    QryOutput run()
    {
        QryOutput out;
        out.header = header();
        out.source = source();
        return out;
    }

private:
    //-- what is emitted ------------------------------------------------------

    std::vector<const QryQuery*> queries() const
    {
        std::vector<const QryQuery*> v;
        for (const QryQuery& q : f_.queries)
            if (q.has_query && q.db)
                v.push_back(&q);
        return v;
    }

    static QScope scope_of(const QryFile& f, const QryQuery& q)
    {
        QScope sc;
        sc.props     = &q.props;
        sc.enums     = &f.enums;
        sc.has_table = q.table.set;
        sc.table     = q.table.v;
        sc.instance  = has_instance(q) ? q.row_name() : "";
        return sc;
    }

    // The queries of one namespace ("" for the top), in file order.
    std::vector<const QryQuery*> in_group(const std::string& g) const
    {
        std::vector<const QryQuery*> v;
        for (const QryQuery* q : queries())
            if (q->group == g)
                v.push_back(q);
        return v;
    }

    std::vector<std::string> group_names() const
    {
        std::vector<std::string> names;
        for (const QryQuery* q : queries())
            if (!q->group.empty() && std::find(names.begin(), names.end(), q->group) == names.end())
                names.push_back(q->group);
        return names;
    }

    enum class Payload { None, Scalar, List, One, Exists, Values, Pairs };

    Payload payload(const QryQuery& q) const
    {
        if (q.mapping.rows)
            return q.mapping.shape == QReturns::One ? Payload::One : Payload::List;
        if (!q.returns.set)
            return Payload::None;
        const QReturns r = (QReturns)q.returns.v;
        if (qreturns_is_scalar(r))
            return Payload::Scalar;
        if (r == QReturns::Values)
            return Payload::Values;
        if (r == QReturns::Pairs)
            return Payload::Pairs;
        return r == QReturns::Exists ? Payload::Exists : Payload::None;
    }

    static const char* scalar_type(QReturns r)
    {
        switch (r)
        {
        case QReturns::ScalarInt:    return "int64_t";
        case QReturns::ScalarReal:   return "double";
        case QReturns::ScalarString: return "std::string";
        case QReturns::ScalarBool:   return "bool";
        default:                     return "";
        }
    }

    static const char* scalar_kind(QReturns r)
    {
        switch (r)
        {
        case QReturns::ScalarInt:    return "ScalarKind::Int";
        case QReturns::ScalarReal:   return "ScalarKind::Real";
        case QReturns::ScalarString: return "ScalarKind::Text";
        case QReturns::ScalarBool:   return "ScalarKind::Bool";
        default:                     return "ScalarKind::None";
        }
    }

    // The element of `list T` / the value of `map K -> V`, as C++.
    static std::string value_cxx(const QryQuery& q)
    {
        const std::string t = qry_col_cxx(q.values_type);
        return q.values_optional ? "std::optional<" + t + ">" : t;
    }

    bool has_scalar(const QryQuery& q) const
    {
        return payload(q) == Payload::Scalar;
    }

    // What execute(), Run and Batch::step() are told of the statement cache: a
    // checked query's statement is pinned, and the descriptor owns it.
    static std::string cache_args(const QryQuery& q)
    {
        return std::string(q.checked.ran ? "true" : "false") + ", &k" + q.name + "_desc";
    }

    // A generated statement that takes an object: run(db, post) -- the row a
    // write writes, or the one a select's `where` lines read.
    static bool has_instance(const QryQuery& q)
    {
        return q.kind.set && q.instance.set;
    }

    // `instances: posts as post`: one row's own name, given to what the
    // parameter holds -- "" when it is the parameter's own.
    static std::string row_alias(const QryQuery& q, const std::string& pad)
    {
        if (!has_instance(q) || q.instance_many || !q.instance_as.set || q.instance_as.v == q.instance.v)
            return std::string();
        return pad + "const auto& " + q.instance_as.v + " = " + q.instance.v + ";\n" + pad + "(void)" +
               q.instance_as.v + ";\n";
    }

    // Whether the new rowid goes back into the instance: an insert or upsert whose
    // key the database fills.
    static bool writes_back(const QryQuery& q)
    {
        if (!has_instance(q))
            return false;
        for (const GenCol& g : q.plan.cols)
            if (g.writeback)
                return true;
        return false;
    }

    // run()'s parameters. An insert or upsert takes its instance by reference,
    // as it writes the new key into it; an update or delete only reads it.
    static std::string run_params(const QryQuery& q)
    {
        const std::string p  = "::dil::sql::Database& db";
        const std::string ip = inst_param(q);
        return ip.empty() ? p : p + ", " + ip;
    }

    // `connection: per_thread`: the Database's Home holds the file, and a query
    // of it can run with no connection handed in.
    static bool per_thread(const QryQuery& q)
    {
        return q.db && q.db->connection.set && q.db->connection.v == "per_thread";
    }

    // `into model`: the rows go into a model, on whichever thread lands them.
    static bool has_model(const QryQuery& q)
    {
        return q.into_model.set;
    }

    // `entity: native "T" boxed`: rows, and the rows of `instances:`, are
    // std::unique_ptr<T>.
    static bool boxed(const QryQuery& q)
    {
        return q.entity.set && q.entity_boxed;
    }

    // One element of `instances:`, as the type the vector holds.
    static std::string inst_elem_type(const QryQuery& q)
    {
        return boxed(q) ? "std::unique_ptr<" + q.entity.v + ">" : q.entity.v;
    }

    // ...and the row it is, given the element.
    static std::string inst_row(const QryQuery& q, const std::string& elem)
    {
        return boxed(q) ? "*" + elem : elem;
    }

    // What the row or rows of a generated write are, as run_async() takes them:
    // by value, because the worker runs after the caller has moved on.
    static std::string inst_value_type(const QryQuery& q)
    {
        return q.instance_many ? "std::vector<" + inst_elem_type(q) + ">" : q.entity.v;
    }

    std::string home_fn(const QryQuery& q) const
    {
        return "::" + opt_.ns + "::" + q.db->id + "::home()";
    }

    // What run() runs on: the query's own body is `run_raw` when the rows are to
    // go into a model, and `run` then adds that.
    static const char* core_name(const QryQuery& q)
    {
        return has_model(q) ? "run_raw" : "run";
    }

    // The row or rows a generated write takes, as a parameter: "" for a query
    // that takes none.
    static std::string inst_param(const QryQuery& q)
    {
        if (!has_instance(q))
            return "";
        const bool        writes = q.kind.v == (int)QKind::Insert || q.kind.v == (int)QKind::Upsert;
        const std::string cnst   = writes ? "" : "const ";
        if (q.instance_many)
            return cnst + "std::vector<" + inst_elem_type(q) + ">& dil_rows";
        return cnst + q.entity.v + "& " + q.instance.v;
    }

    // ...and what it is called inside run().
    static std::string inst_name(const QryQuery& q)
    {
        return q.instance_many ? "dil_rows" : q.instance.v;
    }

    // `boxed` rows: a null one fails the run before anything is written.
    static void null_rows_check(std::ostringstream& o, const QryQuery& q)
    {
        if (!boxed(q))
            return;
        o << "\n    for (size_t i = 0; i < dil_rows.size(); ++i)\n"
             "        if (!dil_rows[i])\n"
             "            return DilQ_::fail(r, clk, DilQ_::Failure::Instance, std::string("
          << cxx_string(q.final_id + ": row ") << ") + std::to_string(i) + \" is null\");\n";
    }

    // run(), run_async() and the rest of how a query is started, as the header
    // declares them. The async forms are written out here, inline, so that a
    // query nobody runs on a worker links no thread.
    void run_forms(std::ostringstream& o, const QryQuery& q) const
    {
        const bool        inst  = has_instance(q);
        const bool        pt    = per_thread(q);
        const std::string ip    = inst_param(q);
        const std::string iname = inst ? inst_name(q) : "";
        const std::string byval = inst ? inst_value_type(q) + " " + iname : "";

        o << "    // Runs on `db`, on the calling thread. Every way it can fail is in the\n"
             "    // Outcome; nothing throws.\n";
        if (inst)
            o << "    // Takes " << (q.instance_many ? "the rows" : "the row") << " it writes"
              << (writes_back(q) ? "; a new key goes back into the instance" : "") << ".\n";
        o << "    Result run(" << run_params(q) << ") const;\n";
        if (has_model(q))
            o << "    // The same, with the rows left where they were read: `into model` is not done.\n"
                 "    // run_async() reads them on the worker and lands them on the frame thread.\n"
                 "    Result run_raw(" << run_params(q) << ") const;\n"
                 "    // Merges the rows of a successful `r` into " << one_line(q.into_model.v)
              << " and empties them.\n"
                 "    static void land(Result& r);\n";

        if (pt)
        {
            o << "\n    // On this thread's connection (`connection: per_thread`): the Database's open()\n"
                 "    // has to have been called.\n";
            o << "    Result run(" << ip << ") const\n    {\n";
            o << "        std::string           why;\n";
            o << "        ::dil::sql::Database* c = " << home_fn(q) << ".connection(&why);\n";
            o << "        if (!c)\n        {\n            Result r;\n"
                 "            ::dil::sql::qry::fail_outcome(r, ::dil::sql::qry::Failure::NotOpen, why);\n"
                 "            return r;\n        }\n";
            o << "        return run(*c" << (inst ? ", " + iname : std::string()) << ");\n    }\n";
        }

        o << "\n    // Runs on a worker and hands the answer to `done` on the frame thread. The worker\n"
             "    // has a connection of its own to the file `db` is open on, so the app's `db` is\n"
             "    // never touched from another thread; an in-memory database cannot be run this way.\n";
        if (inst && boxed(q) && q.instance_many)
            o << "    // The rows are moved in (std::move them): the caller's are not touched again"
              << (writes_back(q) ? ", so the new key is in the Result's last_rowid" : "") << ".\n";
        else if (inst)
            o << "    // The " << (q.instance_many ? "rows are" : "row is") << " copied: the caller's is never written to"
              << (writes_back(q) ? ", so the new key is in the Result's last_rowid" : "") << ".\n";
        if (boxed(q) && q.mapping.rows)
            o << "    // `boxed`: `done` may move the rows out of the Result it is given.\n"
                 "    using Done = std::function<void(Result&)>;\n";
        else
            o << "    using Done = std::function<void(const Result&)>;\n";
        o << "    ::dil::sql::qry::Handle run_async(::dil::sql::Database& db, "
          << (inst ? byval + ", " : std::string()) << "Done done = nullptr) const\n    {\n"
          << "        return run_async_(::dil::sql::qry::Target::of(db), "
          << (inst ? "std::move(" + iname + "), " : std::string()) << "std::move(done));\n    }\n";
        if (pt)
            o << "    ::dil::sql::qry::Handle run_async(" << (inst ? byval + ", " : std::string())
              << "Done done = nullptr) const\n    {\n"
              << "        return run_async_(::dil::sql::qry::Target::of(" << home_fn(q) << "), "
              << (inst ? "std::move(" + iname + "), " : std::string()) << "std::move(done));\n    }\n";

        o << "    // The work of both; not for callers.\n";
        o << "    ::dil::sql::qry::Handle run_async_(::dil::sql::qry::Target target, "
          << (inst ? byval + ", " : std::string()) << "Done done) const\n    {\n";
        o << "        namespace DilQ_ = ::dil::sql::qry;\n";
        o << "        auto      res = std::make_shared<Result>();\n";
        o << "        DilQ_::Job    job;\n";
        if (inst && boxed(q) && q.instance_many)
            // std::function wants a copyable callable: move-only rows ride in a
            // shared_ptr.
            o << "        job.work = [q = *this, res, rows = std::make_shared<" << inst_value_type(q)
              << ">(std::move(" << iname << "))](::dil::sql::Database& c) mutable { *res = q." << core_name(q)
              << "(c, *rows); };\n";
        else
            o << "        job.work = [q = *this, res" << (inst ? ", " + iname : std::string())
              << "](::dil::sql::Database& c) mutable { *res = q." << core_name(q) << "(c"
              << (inst ? ", " + iname : std::string()) << "); };\n";
        o << "        job.fail = [res](DilQ_::Failure f, std::string m) { DilQ_::fail_outcome(*res, f, std::move(m)); };\n";
        o << "        job.deliver = [res, done]() {\n";
        if (has_model(q))
            o << "            land(*res);\n";
        o << "            if (done)\n                done(*res);\n        };\n";
        o << "        return DilQ_::submit(target, std::move(job));\n    }\n";

        o << "    static ::dil::sql::qry::TextResult run_text(::dil::sql::Database& db, "
             "const ::dil::sql::qry::Fields& params);\n";
    }

    //-- the header -----------------------------------------------------------

    void banner(std::ostringstream& o) const
    {
        o << "// Generated by dilc from " << opt_.source_name << " -- do not edit.\n"
          << "//\n"
          << "// One class per query block, with the descriptor it was compiled to. The\n"
          << "// .qry itself does not reach the device: what does is the SQL below, cut\n"
          << "// into text, binds and holes that dilc already checked.\n\n";
    }

    std::string header()
    {
        std::ostringstream o;
        banner(o);
        o << "#pragma once\n\n";
        o << "#include <stdint.h>\n\n";
        o << "#include <functional>\n";
        bool any_pairs = false;   // `returns: map K -> V`: only then, so other files stay as they were
        for (const QryQuery* q : queries())
            any_pairs = any_pairs || payload(*q) == Payload::Pairs;
        if (any_pairs)
            o << "#include <map>\n";
        o << "#include <memory>\n";
        o << "#include <optional>\n";
        o << "#include <string>\n";
        o << "#include <utility>\n";
        o << "#include <vector>\n\n";
        o << "#include \"dil/sql/dil_sql_qry.h\"\n";

        if (!f_.natives.empty())
        {
            o << "\n";
            for (const NativeBlock& nb : f_.natives)
            {
                o << "#line " << nb.line << " " << cxx_string(opt_.source_name) << "\n";
                o << nb.text;
                if (nb.text.empty() || nb.text.back() != '\n')
                    o << "\n";
            }
            const std::string so_far   = o.str();
            const long        newlines = (long)std::count(so_far.begin(), so_far.end(), '\n');
            o << "#line " << newlines + 2 << " " << cxx_string(opt_.header_name) << "\n";
        }

        o << "\nnamespace " << opt_.ns << " {\n";

        for (const QryEnum& e : f_.enums)
        {
            o << "\nenum class " << e.name << " : int64_t\n{\n";
            for (size_t i = 0; i < e.values.size(); ++i)
                o << "    " << e.values[i].name << " = " << qry_int64_cxx(e.values[i].value)
                  << (i + 1 < e.values.size() ? "," : "") << "\n";
            o << "};\n";
            o << "const char* name_of(" << e.name << " v);\n";
            o << "bool from_name(const std::string& s, " << e.name << "& out);\n";
        }

        for (const QryDatabase& db : f_.databases)
        {
            if (!db.has_id)
                continue;
            o << "\n// The Database \"" << db.id << "\": what its Migration blocks and `table` "
                 "descriptions came to.\n";
            o << "namespace " << db.id << " {\n";
            o << "const ::dil::sql::qry::DatabaseDesc& desc();\n";
            o << "::dil::sql::qry::Outcome     migrate(::dil::sql::Database& db);\n";
            o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db);\n";
            if (!(db.connection.set && db.connection.v == "per_thread"))
            {
                // The connection the app opened, handed over once,
                // so that a .dil's `Query` can run this Database's blocks (on the
                // worker, which opens its own connection to the same file).
                o << "\n// The app's own connection, for a .dil's `Query`: use(db) once after opening it,\n"
                     "// unuse() before closing it. A Query run while none is handed fails NotOpen.\n"
                     "inline ::dil::sql::Database*& dil_handed_() { static ::dil::sql::Database* p = nullptr; "
                     "return p; }\n"
                     "inline void                  use(::dil::sql::Database& db) { dil_handed_() = &db; }\n"
                     "inline void                  unuse() { dil_handed_() = nullptr; }\n"
                     "inline ::dil::sql::Database* handed() { return dil_handed_(); }\n";
            }
            if (db.connection.set && db.connection.v == "per_thread")
            {
                o << "\n// `connection: per_thread`: the layer's connections, one for each thread that runs a\n"
                     "// query -- opened on its first use, closed when the thread ends. open() is called once,\n"
                     "// before the first query; nothing is migrated for you.\n";
                o << "::dil::sql::qry::Home&       home();\n";
                o << "::dil::sql::qry::Outcome     open(const char* path, const ::dil::sql::Options& options = "
                     "::dil::sql::Options());\n";
                o << "void                         close();\n";
                o << "::dil::sql::Database*        connection();   // this thread's; null when not open\n";
                o << "::dil::sql::qry::Outcome     migrate();      // on this thread's connection\n";
                o << "::dil::sql::qry::CheckResult check_schema();\n";
            }
            o << "} // namespace " << db.id << "\n";
        }

        for (const QryQuery* q : in_group(""))
            class_decl(o, *q);

        for (const std::string& g : group_names())
        {
            o << "\nnamespace " << g << " {\n";
            for (const QryQuery* q : in_group(g))
                class_decl(o, *q);
            o << "\n} // namespace " << g << "\n";
        }

        o << "\n} // namespace " << opt_.ns << "\n";
        return o.str();
    }

    void class_decl(std::ostringstream& o, const QryQuery& q)
    {
        const std::string label = q.group.empty() ? q.name : q.group + "." + q.name;
        o << "\n// " << label << "  (" << opt_.source_name << ":" << q.loc.line << ")\n";
        o << "class " << q.name << "\n{\npublic:\n";
        o << "    static const char* id() { return " << cxx_string(q.final_id) << "; }\n";
        o << "    static const ::dil::sql::qry::QueryDesc& desc();\n\n";

        if (q.mapping.rows)
        {
            if (q.mapping.generated)
            {
                o << "    // Written by dilc from the columns the statement returns.\n";
                o << "    struct Row\n    {\n";
                for (const QryQuery::GenMember& g : q.mapping.members)
                {
                    const std::string t = qry_col_cxx(g.type);
                    o << "        ";
                    if (g.optional)
                        o << "std::optional<" << t << "> " << g.name << ";\n";
                    else if (g.type == QColType::Int || g.type == QColType::Real)
                        o << t << " " << g.name << " = 0;\n";
                    else if (g.type == QColType::Bool)
                        o << t << " " << g.name << " = false;\n";
                    else
                        o << t << " " << g.name << ";\n";
                }
                o << "    };\n\n";
            }
            else
                o << "    using Row = " << q.mapping.entity << ";\n\n";
        }

        switch (payload(q))
        {
        case Payload::Scalar:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            o << "        std::optional<" << scalar_type((QReturns)q.returns.v)
              << "> scalar;   // the first column of the first row; empty for NULL or no row\n";
            o << "    };\n\n";
            break;
        case Payload::List:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            if (boxed(q))
                o << "        std::vector<std::unique_ptr<Row>> rows;   // `boxed`: each row on the heap\n";
            else
                o << "        std::vector<Row> rows;\n";
            o << "    };\n\n";
            break;
        case Payload::One:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            if (boxed(q))
                o << "        std::unique_ptr<Row> row;   // `boxed`: null when the statement returned none\n";
            else
                o << "        std::optional<Row> row;   // empty when the statement returned none\n";
            o << "    };\n\n";
            break;
        case Payload::Exists:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            o << "        bool exists = false;   // the statement returned a row\n";
            o << "    };\n\n";
            break;
        case Payload::Values:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            o << "        std::vector<" << value_cxx(q) << "> values;   // the first column of each row\n";
            o << "    };\n\n";
            break;
        case Payload::Pairs:
            o << "    struct Result : ::dil::sql::qry::Outcome\n    {\n";
            o << "        std::map<" << qry_col_cxx(q.values_key) << ", " << value_cxx(q)
              << "> values;   // column 1 -> column 2; a key twice keeps the last row's\n";
            o << "    };\n\n";
            break;
        case Payload::None:
            o << "    using Result = ::dil::sql::qry::Outcome;\n\n";
            break;
        }

        for (const QryProp& p : q.props)
        {
            const std::string t = value_type(p.type);
            o << "    " << q.name << "& set_" << p.name << "(" << t << " v) { " << p.name
              << "_ = std::move(v); return *this; }\n";
            if (p.omit)
                o << "    " << q.name << "& unset_" << p.name << "() { " << p.name
                  << "_.reset(); return *this; }\n";
        }
        if (!q.props.empty())
            o << "\n";

        run_forms(o, q);

        if (!q.props.empty())
        {
            o << "\nprivate:\n";
            for (const QryProp& p : q.props)
            {
                o << "    std::optional<" << value_type(p.type) << "> " << p.name << "_";
                if (p.has_default)
                    o << " = " << literal_cxx(p.type, p.def);
                o << ";\n";
            }
        }
        o << "};\n";
    }

    //-- the source -----------------------------------------------------------

    std::string source()
    {
        std::ostringstream o;
        banner(o);
        o << "#include \"" << opt_.header_name << "\"\n\n";
        o << "#include <utility>\n\n";
        bool any_model = false;
        for (const QryQuery* q : queries())
            any_model = any_model || has_model(*q);
        if (any_model)
            o << "// `into model`: header-only, and names nothing of dil::net's transport.\n"
                 "#include \"dil/net/dil_net_req_model.h\"\n\n";
        o << "namespace " << opt_.ns << " {\n";

        for (const QryEnum& e : f_.enums)
        {
            o << "\nconst char* name_of(" << e.name << " v)\n{\n    switch (v)\n    {\n";
            for (const QryEnumValue& v : e.values)
                o << "    case " << e.name << "::" << v.name << ": return " << cxx_string(v.name) << ";\n";
            o << "    }\n    return \"\";\n}\n";
            o << "\nbool from_name(const std::string& s, " << e.name << "& out)\n{\n";
            for (const QryEnumValue& v : e.values)
                o << "    if (s == " << cxx_string(v.name) << ") { out = " << e.name << "::" << v.name
                  << "; return true; }\n";
            o << "    return false;\n}\n";
        }

        for (const QryDatabase& db : f_.databases)
            if (db.has_id)
                database_source(o, db);

        for (const QryQuery* q : in_group(""))
            class_source(o, *q);
        for (const std::string& g : group_names())
        {
            o << "\nnamespace " << g << " {\n";
            for (const QryQuery* q : in_group(g))
                class_source(o, *q);
            o << "\n} // namespace " << g << "\n";
        }

        // The registry: a pointer per block, registered at start-up.
        std::vector<const QryQuery*> all = queries();
        if (!all.empty())
        {
            o << "\nnamespace {\n\n";
            o << "const ::dil::sql::qry::QueryDesc* const kAll[] = {\n";
            for (const QryQuery* q : all)
                o << "    &" << (q->group.empty() ? "" : q->group + "::") << q->name << "::desc(),\n";
            o << "};\n\n";
            o << "[[maybe_unused]] const bool kRegistered = (::dil::sql::qry::register_queries(kAll, "
              << all.size() << "), true);\n\n";
            o << "} // namespace\n";
        }

        o << "\n} // namespace " << opt_.ns << "\n";
        return o.str();
    }

    void database_source(std::ostringstream& o, const QryDatabase& db)
    {
        o << "\nnamespace " << db.id << " {\n\nnamespace {\n\n";

        for (const QryMigration& m : db.migrations)
        {
            if (m.ensures.empty())
                continue;
            o << "const ::dil::sql::qry::EnsureColumnDesc kEnsure" << m.version << "[] = {\n";
            for (const QryEnsureColumn& e : m.ensures)
                o << "    { " << cxx_string(e.table) << ", " << cxx_string(e.column) << ", "
                  << cxx_string(e.decl) << " },\n";
            o << "};\n\n";
        }
        if (!db.migrations.empty())
        {
            o << "const ::dil::sql::qry::MigrationDesc kMigrations[] = {\n";
            for (const QryMigration& m : db.migrations)
            {
                o << "    { " << m.version << ", " << cxx_string(m.sql) << ", ";
                if (m.ensures.empty())
                    o << "nullptr, 0 },\n";
                else
                    o << "kEnsure" << m.version << ", " << m.ensures.size() << " },\n";
            }
            o << "};\n\n";
        }
        if (db.has_baseline)
            o << "const ::dil::sql::qry::MigrationDesc kBaseline = { " << db.baseline.version << ", "
              << cxx_string(db.baseline.sql) << ", nullptr, 0 };\n\n";

        int t = 0;
        for (const QryTable& tb : db.tables)
        {
            o << "const ::dil::sql::qry::ColumnDesc kTable" << t << "[] = {\n";
            for (const QryColumn& c : tb.columns)
                o << "    { " << cxx_string(c.name) << ", ::dil::sql::qry::" << col_enum(c.type)
                  << " },\n";
            o << "};\n";
            ++t;
        }
        if (!db.tables.empty())
        {
            o << "\nconst ::dil::sql::qry::TableDesc kTables[] = {\n";
            t = 0;
            for (const QryTable& tb : db.tables)
            {
                o << "    { " << cxx_string(tb.name) << ", kTable" << t << ", "
                  << tb.columns.size() << " },\n";
                ++t;
            }
            o << "};\n\n";
        }
        if (!db.functions.empty())
        {
            o << "const ::dil::sql::qry::FunctionDesc kFunctions[] = {\n";
            for (const QryFunction& fn : db.functions)
                o << "    { " << cxx_string(fn.name) << ", " << fn.nargs << " },\n";
            o << "};\n\n";
        }
        if (!db.collations.empty())
        {
            o << "const char* const kCollations[] = {\n";
            for (const QryCollation& c : db.collations)
                o << "    " << cxx_string(c.name) << ",\n";
            o << "};\n\n";
        }

        o << "const ::dil::sql::qry::DatabaseDesc kDesc = {\n";
        o << "    " << cxx_string(db.id) << ",\n";
        o << "    " << (db.migrations.empty() ? "nullptr" : "kMigrations") << ", " << db.migrations.size() << ",\n";
        o << "    " << (db.versions_table.set ? cxx_string(db.versions_table.v) : "nullptr") << ",\n";
        o << "    " << (db.tables.empty() ? "nullptr" : "kTables") << ", " << db.tables.size() << ",\n";
        o << "    " << (db.functions.empty() ? "nullptr" : "kFunctions") << ", " << db.functions.size() << ",\n";
        o << "    " << (db.collations.empty() ? "nullptr" : "kCollations") << ", " << db.collations.size() << ",\n";
        o << "    " << (db.versions_column.set ? cxx_string(db.versions_column.v) : "nullptr") << ",\n";
        o << "    " << (db.has_baseline ? "&kBaseline" : "nullptr") << ",\n";
        o << "};\n\n} // namespace\n\n";

        o << "const ::dil::sql::qry::DatabaseDesc& desc() { return kDesc; }\n\n";
        o << "::dil::sql::qry::Outcome migrate(::dil::sql::Database& db)\n{\n"
             "    return ::dil::sql::qry::migrate(db, kDesc);\n}\n\n";
        o << "::dil::sql::qry::CheckResult check_schema(::dil::sql::Database& db)\n{\n"
             "    return ::dil::sql::qry::check_schema(db, kDesc);\n}\n";
        if (db.connection.set && db.connection.v == "per_thread")
        {
            o << "\n::dil::sql::qry::Home& home()\n{\n"
                 "    // Made once and never freed: a worker thread may still be looking at it when the\n"
                 "    // process ends.\n"
                 "    static ::dil::sql::qry::Home* h = new ::dil::sql::qry::Home;\n"
                 "    return *h;\n}\n\n";
            o << "::dil::sql::qry::Outcome open(const char* path, const ::dil::sql::Options& options)\n{\n"
                 "    return home().open(path, options);\n}\n\n";
            o << "void close()\n{\n    home().close();\n}\n\n";
            o << "::dil::sql::Database* connection()\n{\n    return home().connection();\n}\n\n";
            o << "::dil::sql::qry::Outcome migrate()\n{\n"
                 "    std::string           why;\n"
                 "    ::dil::sql::Database* c = home().connection(&why);\n"
                 "    if (!c)\n    {\n        ::dil::sql::qry::Outcome o;\n"
                 "        ::dil::sql::qry::fail_outcome(o, ::dil::sql::qry::Failure::NotOpen, why);\n"
                 "        return o;\n    }\n"
                 "    return migrate(*c);\n}\n\n";
            o << "::dil::sql::qry::CheckResult check_schema()\n{\n"
                 "    std::string           why;\n"
                 "    ::dil::sql::Database* c = home().connection(&why);\n"
                 "    if (!c)\n    {\n        ::dil::sql::qry::CheckResult r;\n"
                 "        ::dil::sql::qry::fail_outcome(r, ::dil::sql::qry::Failure::NotOpen, why);\n"
                 "        return r;\n    }\n"
                 "    return check_schema(*c);\n}\n";
        }
        o << "\n} // namespace " << db.id << "\n";
    }

    //-- one query ------------------------------------------------------------

    static const QryProp* prop_of(const QryQuery& q, const std::string& name)
    {
        for (const QryProp& p : q.props)
            if (p.name == name)
                return &p;
        return nullptr;
    }

    // The statement that binds property `p` where `{x}` stands.
    std::string bind_stmt(const QryQuery& q, const QPiece& piece)
    {
        // `{post.userId}`: read off the row (getter, else field), bound by its
        // C++ type.
        const size_t dot = piece.text.find('.');
        if (dot != std::string::npos)
        {
            const std::string read = "DIL_QRY_READ(" + piece.text.substr(0, dot) + ", " +
                                     qry_read_tokens(piece.text.substr(dot + 1)) + ")";
            return piece.as == "text" ? "a.bind_value_text(" + read + ");" : "a.bind_value(" + read + ");";
        }
        const QryProp* p = prop_of(q, piece.text);
        if (!p)
            return "a.bind_null();";
        const std::string m = p->name + "_";
        switch (p->type.kind)
        {
        case QType::Int:        return piece.as == "text" ? "a.bind_int_as_text(" + m + ");"
                                                          : "a.bind_int(" + m + ");";
        case QType::Real:       return piece.as == "text" ? "a.bind_real_as_text(" + m + ");"
                                                          : "a.bind_real(" + m + ");";
        case QType::Bool:       return "a.bind_bool(" + m + ");";
        case QType::String:     return "a.bind_text(" + m + ");";
        case QType::IntList:    return "a.bind_ints(" + m + ");";
        case QType::RealList:   return "a.bind_reals(" + m + ");";
        case QType::StringList: return "a.bind_texts(" + m + ");";
        case QType::Enum:
        {
            int as = -1;
            if (piece.as == "int")
                as = 0;
            else if (piece.as == "text")
                as = 1;
            else
            {
                auto it = q.checked.bind_as.find(piece.id);
                as      = it == q.checked.bind_as.end() ? 0 : it->second;
            }
            if (as == 1)
                return "a.bind_enum_text(" + m + ", static_cast<const char* (*)(" + p->type.en +
                       ")>(name_of));";
            return "a.bind_enum_int(" + m + ");";
        }
        }
        return "a.bind_null();";
    }

    void write_pieces(std::ostringstream& o, const QryQuery& q, const QTemplate& t,
                      const std::string& pad)
    {
        for (const QPiece& p : t)
        {
            if (p.kind == QPiece::Text)
                o << pad << "a.text(" << cxx_string(p.text) << ");\n";
            else if (p.kind == QPiece::Bind)
                o << pad << bind_stmt(q, p) << "\n";
        }
    }

    // Whether a hole's expression writes nothing at all: the '' of
    // `c ? '...' : ''`, which is left out rather than emitted as an empty block.
    static bool writes_nothing(const QExpr& e)
    {
        if (e.kind == QExprKind::Str)
            return e.frag.empty();
        if (e.kind == QExprKind::Ternary)
            return writes_nothing(*e.b2) && writes_nothing(*e.c);
        return false;
    }

    // A hole the sema let through and this cannot write: the build stops in
    // the C++ compiler, with the expression named, rather than the statement
    // silently missing its text (dilc review 2026-10-19).
    static void internal_error(std::ostringstream& o, const QExpr& e)
    {
        std::string text = one_line(qry_expr_text(e));
        for (char& c : text)
            if (c == '"' || c == '\\')
                c = '\'';
        o << "#error \"dilc internal error: a {{ " << text << " }} it has no way to write\"\n";
    }

    // A number a hole writes: the value qry_cxx_value() computes (idiv, imod,
    // len() and the rest), as text, at run time.
    static bool write_number(std::ostringstream& o, const QExpr& e, const QScope& sc, const std::string& pad)
    {
        const QTy t = qry_type_of(e, sc, nullptr);
        if (t.k == QTy::Int)
            o << pad << "a.text(std::to_string(static_cast<long long>(" << qry_cxx_value(e, sc) << ")));\n";
        else if (t.k == QTy::Real)
            o << pad << "a.text(::dil::sql::qry::real_text(double(" << qry_cxx_value(e, sc) << ")));\n";
        else
            return false;
        return true;
    }

    // The statements that write what a hole's expression comes to: the branch
    // of `? :` that is taken, each side of a string `+`, the text of a literal,
    // and the value of arithmetic (dilc review 2026-10-19: `{{ n + 1 }}` wrote
    // n's text and then "1"; `{{ -n }}` and `{{ 1.5 }}` wrote nothing).
    void write_expr(std::ostringstream& o, const QryQuery& q, const QExpr& e, const QScope& sc,
                    const std::string& pad)
    {
        switch (e.kind)
        {
        case QExprKind::Str:
            write_pieces(o, q, e.frag, pad);
            break;
        case QExprKind::Int:
            o << pad << "a.text(\"" << e.i << "\");\n";
            break;
        case QExprKind::Real:
            o << pad << "a.text(" << cxx_string(qry_real_text(e.r)) << ");\n";
            break;
        case QExprKind::Ternary:
        {
            const bool        yes_empty = writes_nothing(*e.b2), no_empty = writes_nothing(*e.c);
            const std::string in        = pad + "    ";
            if (yes_empty && no_empty)
                break;
            if (yes_empty)
            {
                o << pad << "if (!" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n";
                write_expr(o, q, *e.c, sc, in);
                o << pad << "}\n";
                break;
            }
            o << pad << "if (" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n";
            write_expr(o, q, *e.b2, sc, in);
            o << pad << "}\n";
            if (!no_empty)
            {
                o << pad << "else\n" << pad << "{\n";
                write_expr(o, q, *e.c, sc, in);
                o << pad << "}\n";
            }
            break;
        }
        case QExprKind::Binary:
            // Text `+` is written piece by piece; arithmetic is one number.
            if (e.text == "+" && qry_type_of(e, sc, nullptr).k == QTy::String)
            {
                write_expr(o, q, *e.a, sc, pad);
                write_expr(o, q, *e.b2, sc, pad);
            }
            else if (!write_number(o, e, sc, pad))
                internal_error(o, e);
            break;
        case QExprKind::Unary:
            if (!write_number(o, e, sc, pad))
                internal_error(o, e);
            break;
        case QExprKind::Member:
            if (sc.enums && std::any_of(sc.enums->begin(), sc.enums->end(),
                                        [&](const QryEnum& en) { return en.name == e.text; }))
                o << pad << "a.text(" << cxx_string(e.member) << ");\n";   // Enum.Value
            else if (!write_number(o, e, sc, pad))                          // x.length
                internal_error(o, e);
            break;
        case QExprKind::Name:
        {
            if (const QryProp* p = prop_of(q, e.text))
            {
                const std::string m = p->name + "_";
                switch (p->type.kind)
                {
                case QType::Enum:
                    o << pad << "a.text(name_of(::dil::sql::qry::val(" << m << ")));\n";
                    break;
                case QType::String:
                    o << pad << "a.text(::dil::sql::qry::val(" << m << "));\n";
                    break;
                case QType::Int:
                    o << pad << "a.text(std::to_string(::dil::sql::qry::val(" << m << ")));\n";
                    break;
                case QType::Real:
                    o << pad << "a.text(::dil::sql::qry::real_text(::dil::sql::qry::val(" << m
                      << ")));\n";
                    break;
                case QType::Bool:
                    o << pad << "a.text(::dil::sql::qry::val(" << m << ") ? \"1\" : \"0\");\n";
                    break;
                default:
                    internal_error(o, e);
                    break;
                }
            }
            else if (e.text == "table" && sc.has_table)
                o << pad << "a.text(" << cxx_string(sc.table) << ");\n";   // `table`
            else
                internal_error(o, e);
            break;
        }
        default:
            internal_error(o, e);
            break;
        }
    }

    void class_source(std::ostringstream& o, const QryQuery& q)
    {
        const QScope      sc    = scope_of(f_, q);
        const std::string label = q.final_id;

        o << "\n//" << std::string(75, '-') << "\n// " << (q.group.empty() ? q.name : q.group + "." + q.name)
          << "\n";
        o << "//" << std::string(75, '-') << "\n\n";

        // ---- the descriptor
        o << "namespace {\n\n";
        if (!q.props.empty())
        {
            o << "const ::dil::sql::qry::FieldDesc k" << q.name << "_fields[] = {\n";
            for (const QryProp& p : q.props)
                o << "    { " << cxx_string(p.name) << ", ::dil::sql::qry::" << field_enum(p.type.kind)
                  << ", " << (required(p) ? "true" : "false") << ", " << (p.omit ? "true" : "false")
                  << ", " << cxx_string(p.type.kind == QType::Enum ? p.type.en : "") << " },\n";
            o << "};\n\n";
        }
        o << "const ::dil::sql::qry::QueryDesc k" << q.name << "_desc = {\n";
        o << "    " << cxx_string(q.final_id) << ", " << cxx_string(q.name) << ", "
          << cxx_string(q.group) << ", " << cxx_string(q.db->id) << ",\n";
        o << "    " << cxx_string(opt_.source_name) << ", " << q.loc.line << ",\n";
        o << "    " << (q.props.empty() ? "nullptr" : "k" + q.name + "_fields") << ", "
          << q.props.size() << ", " << (q.checked.ran ? "true" : "false") << ",\n";
        o << "    &" << q.name << "::run_text,\n";
        o << "    " << (per_thread(q) ? "&" + opt_.ns + "::" + q.db->id + "::home" : std::string("nullptr")) << "\n";
        o << "};\n\n";
        by_name_tables(o, q);
        o << "} // namespace\n\n";
        o << "const ::dil::sql::qry::QueryDesc& " << q.name << "::desc() { return k" << q.name
          << "_desc; }\n\n";

        // ---- run()
        if (has_model(q))
        {
            o << q.name << "::Result " << q.name << "::run(" << run_params(q) << ") const\n{\n"
              << "    Result r = run_raw(db" << (has_instance(q) ? ", " + inst_name(q) : std::string())
              << ");\n    land(r);\n    return r;\n}\n\n";
            land_source(o, q);
        }
        o << q.name << "::Result " << q.name << "::" << core_name(q) << "(" << run_params(q) << ") const\n{\n";
        o << "    namespace DilQ_ = ::dil::sql::qry;\n";
        o << "    Result         r;\n";
        o << "    const DilQ_::Clock clk;\n";
        o << row_alias(q, "    ") << "\n";

        for (const QryProp& p : q.props)
            if (required(p))
                o << "    if (!" << p.name << "_.has_value())\n"
                  << "        return DilQ_::fail(r, clk, DilQ_::Failure::MissingField, "
                  << cxx_string(label + ": " + p.name + " was never set") << ");\n";
        if (!has_instance(q))   // with an instance they are checked per row, by column_source()
            for (const QryRequire& r : q.requires)
                o << "    if (!" << qry_cxx_cond(*r.cond, sc) << ")\n"
                  << "        return DilQ_::fail(r, clk, DilQ_::Failure::Require, " << cxx_string(r.message) << ");\n";

        if (q.plan.column_mode)
        {
            column_source(o, q, sc);
            o << "}\n\n";
            run_text_source(o, q);
            return;
        }

        const std::string frag_cache = cache_args(q);
        auto pieces = [&](const std::string& pad) {
            for (const QPiece& p : q.tmpl)
            {
                if (p.kind == QPiece::Text)
                    o << pad << "a.text(" << cxx_string(p.text) << ");\n";
                else if (p.kind == QPiece::Bind)
                    o << pad << bind_stmt(q, p) << "\n";
                else
                {
                    o << pad << "// {{ " << one_line(qry_expr_text(*p.expr)) << " }}\n";
                    o << pad << "{\n";
                    write_expr(o, q, *p.expr, sc, pad + "    ");
                    o << pad << "}\n";
                }
            }
        };

        // A fragment statement given rows: every row checked,
        // then the statement once for each, in one transaction.
        if (has_instance(q) && q.instance_many)
        {
            const std::string row = q.row_name();
            null_rows_check(o, q);
            if (!q.requires.empty())
            {
                o << "\n    for (size_t i = 0; i < dil_rows.size(); ++i)\n    {\n";
                o << "        const auto& " << row << " = " << inst_row(q, "dil_rows[i]") << ";\n";
                for (const QryRequire& rq : q.requires)
                    o << "        if (!" << qry_cxx_cond(*rq.cond, sc) << ")\n"
                      << "            return DilQ_::fail(r, clk, DilQ_::Failure::Require, std::string("
                      << cxx_string(rq.message) << ") + \" (row \" + std::to_string(i) + \")\");\n";
                o << "    }\n";
            }
            o << "\n    DilQ_::Batch batch(db, r, clk);\n";
            o << "    for (size_t i = 0; i < dil_rows.size() && batch.ok(); ++i)\n    {\n";
            o << "        const auto& " << row << " = " << inst_row(q, "dil_rows[i]") << ";\n";
            o << "        DilQ_::Assembly a;\n";
            pieces("        ");
            o << "        if (!batch.step(a, " << frag_cache << "))\n            break;\n";
            o << "    }\n";
            o << "    batch.finish();\n";
            o << "    return r;\n}\n\n";
            run_text_source(o, q);
            return;
        }
        if (has_instance(q))
            for (const QryRequire& rq : q.requires)
                o << "    if (!" << qry_cxx_cond(*rq.cond, sc) << ")\n"
                  << "        return DilQ_::fail(r, clk, DilQ_::Failure::Require, " << cxx_string(rq.message) << ");\n";

        o << "\n    DilQ_::Assembly a;\n";
        pieces("    ");
        // A hand-written upsert rewritten for SQLite 3.22 (--sqlite android): the
        // UPDATE the runtime runs first, on the same binds.
        if (!q.update_first.empty())
            // With how many of the binds it takes: the runtime no longer
            // counts the ?N in the text (an odd `"` in a literal stopped it;
            // dilc review 2026-10-19).
            o << "    a.update_first(" << cxx_string(q.update_first) << ", " << q.update_first_binds << ");\n";

        const std::string cache = cache_args(q);

        if (q.mapping.rows || payload(q) == Payload::Exists)
            rows_source(o, q, cache);
        else if (payload(q) == Payload::Values || payload(q) == Payload::Pairs)
            values_source(o, q, cache);
        else if (has_scalar(q))
        {
            const QReturns k = (QReturns)q.returns.v;
            o << "\n    DilQ_::Scalar sc;\n";
            o << "    DilQ_::execute(db, a, r, clk, DilQ_::" << scalar_kind(k) << ", &sc, " << cache << ");\n";
            o << "    if (r.success && sc.has)\n        r.scalar = ";
            switch (k)
            {
            case QReturns::ScalarInt:    o << "sc.i"; break;
            case QReturns::ScalarReal:   o << "sc.r"; break;
            case QReturns::ScalarString: o << "std::move(sc.s)"; break;
            case QReturns::ScalarBool:   o << "sc.i != 0"; break;
            default: break;
            }
            o << ";\n";
        }
        else
            o << "\n    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
        o << "    return r;\n}\n\n";

        run_text_source(o, q);
    }

    //-- a column statement ---------------------------------------------------

    static std::string gen_on_null_cxx(const GenCol& g)
    {
        if (!g.has_on_null)
            return "::dil::sql::qry::map::NoNull()";
        QTypeRef t;
        t.kind = g.on_null.kind;
        t.en   = g.on_null_enum;
        return "::dil::sql::qry::map::on_null(" + literal_cxx(t, g.on_null) + ")";
    }

    // The statements that hand each paired column's value to the `cols` list:
    // from a member of the instance (getter or field, decided by the C++
    // compiler) or from the property.
    void column_lines(std::ostringstream& o, const QryQuery& q, const std::string& pad) const
    {
        const bool inst = has_instance(q);
        o << pad << "DilQ_::Columns cols;\n";
        for (size_t i = 0; i < q.plan.cols.size(); ++i)
        {
            const GenCol&     g    = q.plan.cols[i];
            const std::string spec = "kSpec[" + std::to_string(i) + "]";
            o << pad << "// " << g.column << (g.key ? " (names the row)" : "") << " <- "
              << (inst ? q.instance.v + "." : "") << g.member << (g.natural ? "  (map natural)" : "")
              << (g.has_on_null ? "  on null ..." : "") << (g.via.empty() ? "" : "  via " + g.via) << "\n";
            const std::string dflt = gen_on_null_cxx(g);
            const std::string base = g.via.empty() ? "::dil::sql::qry::map::Identity"
                                                   : "::dil::sql::qry::map::Via<" + g.via + ">";
            const std::string conv = "::dil::sql::qry::map::Conv<" + base + ", ::dil::sql::qry::map::EnumAs::" +
                                     (g.text_enum ? "Text" : "Int") + ">";
            o << pad << "{\n";
            o << pad << "    using Conv = " << conv << ";\n";
            if (inst)
                o << pad << "    " << (g.natural ? "DIL_QRY_COL_MAYBE" : "DIL_QRY_COL") << "(cols, "
                  << q.row_name() << ", " << qry_read_tokens(g.member) << ", " << spec << ", " << dflt
                  << ", Conv);\n";
            else
            {
                // A property that is not `: null` is a plain value to the block's
                // user (it is set, or has its default), so it is handed over as
                // one: "holds its default" then means what it does for a member.
                const QryProp* p = prop_of(q, g.member);
                const std::string value = p && !p->omit ? "::dil::sql::qry::val(" + g.member + "_)"
                                                        : g.member + "_";
                o << pad << "    cols.put<Conv>(" << spec << ", " << value << ", " << dflt << ");\n";
            }
            o << pad << "}\n";
        }
    }

    void column_source(std::ostringstream& o, const QryQuery& q, const QScope& sc)
    {
        const QKind       kind  = (QKind)q.kind.v;
        const bool        inst  = has_instance(q);
        const bool        many  = inst && q.instance_many;
        const std::string cache = cache_args(q);
        const std::string row   = many ? q.row_name() : q.instance.v;

        o << "\n    static const DilQ_::ColSpec kSpec[] = {\n";
        for (const GenCol& g : q.plan.cols)
            o << "        { " << cxx_string(g.column) << ", " << (g.key ? "true" : "false") << ", "
              << (g.omit ? "true" : "false") << ", " << (g.text_enum ? "true" : "false") << ", "
              << (g.writeback ? "true" : "false") << ", " << (g.table_key ? "true" : "false") << " },\n";
        o << "    };\n";

        std::string gk = "DilQ_::GenKind::";
        switch (kind)
        {
        case QKind::Insert: gk += "Insert"; break;
        case QKind::Upsert: gk += "Upsert"; break;
        case QKind::Update: gk += "Update"; break;
        default:            gk += "Delete"; break;
        }
        std::string conflict = "nullptr, 0";
        if (kind == QKind::Upsert)
        {
            o << "    static const char* const kConflict[] = { ";
            for (size_t i = 0; i < q.plan.conflict.size(); ++i)
                o << (i ? ", " : "") << cxx_string(q.plan.conflict[i]);
            o << " };\n";
            conflict = "kConflict, " + std::to_string(q.plan.conflict.size());
        }
        const std::string build = "cols.build(a, " + gk + ", " + cxx_string(q.plan.table) + ", " + conflict + ")";
        const std::string nothing = cxx_string(q.final_id + ": nothing to write: no column pairs with a " +
                                               (inst ? "member of the instance" : "property") + " that this " +
                                               qkind_name(kind) + " could use");

        // The key an insert or upsert was left to the database to give goes back.
        const GenCol* back = nullptr;
        for (const GenCol& g : q.plan.cols)
            if (g.writeback)
                back = &g;
        auto put_back = [&](const std::string& target, const std::string& value) {
            return std::string(back && back->natural ? "DIL_QRY_PUT_VALUE_MAYBE" : "DIL_QRY_PUT_VALUE") +
                   "(" + target + ", " + qry_write_tokens(back->member) + ", " + value + ");";
        };

        if (!many)
        {
            if (inst)
                for (const QryRequire& rq : q.requires)
                    o << "\n    if (!" << qry_cxx_cond(*rq.cond, sc) << ")\n"
                      << "        return DilQ_::fail(r, clk, DilQ_::Failure::Require, " << cxx_string(rq.message) << ");\n";
            o << "\n";
            column_lines(o, q, "    ");
            o << "\n    DilQ_::Assembly a;\n";
            o << "    if (!" << build << ")\n        return DilQ_::fail(r, clk, DilQ_::Failure::Sql, " << nothing << ");\n";
            if (q.returning.set && q.mapping.rows)
            {
                // `returning`: the columns come back as rows.
                std::string ret;
                for (const std::string& c : q.returning_cols)
                    ret += (ret.empty() ? " RETURNING " : ", ") +
                           (c == "*" ? std::string("*") : ::dil::sql::qry::gen::quote(c));
                o << "    a.text(" << cxx_string(ret) << ");\n";
                rows_source(o, q, cache);
                // The key the database gave goes back here too: `returning`
                // used to turn the write-back off (dilc review 2026-10-19).
                if (back && inst)
                    o << "    if (r.success && cols.key_left_out() && r.last_rowid != 0)\n        "
                      << put_back(row, "static_cast<int64_t>(r.last_rowid)") << "\n";
                o << "    return r;\n";
                return;
            }
            o << "    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
            if (back && inst)
                o << "    if (r.success && cols.key_left_out() && r.last_rowid != 0)\n        "
                  << put_back(row, "static_cast<int64_t>(r.last_rowid)") << "\n";
            o << "    return r;\n";
            return;
        }

        // A batch: every row is checked before anything is written, then one
        // statement runs for each, in one transaction.
        const bool writes = kind == QKind::Insert || kind == QKind::Upsert;
        null_rows_check(o, q);
        if (!q.requires.empty())
        {
            o << "\n    for (size_t i = 0; i < dil_rows.size(); ++i)\n    {\n";
            o << "        const auto& " << row << " = " << inst_row(q, "dil_rows[i]") << ";\n";
            for (const QryRequire& rq : q.requires)
                o << "        if (!" << qry_cxx_cond(*rq.cond, sc) << ")\n"
                  << "            return DilQ_::fail(r, clk, DilQ_::Failure::Require, std::string("
                  << cxx_string(rq.message) << ") + \" (row \" + std::to_string(i) + \")\");\n";
            o << "    }\n";
        }
        o << "\n    DilQ_::Batch batch(db, r, clk);\n";
        if (back)
            o << "    std::vector<std::pair<size_t, int64_t>> back;\n";
        o << "    for (size_t i = 0; i < dil_rows.size() && batch.ok(); ++i)\n    {\n";
        o << "        " << (writes ? "" : "const ") << "auto& " << row << " = " << inst_row(q, "dil_rows[i]") << ";\n";
        column_lines(o, q, "        ");
        o << "        DilQ_::Assembly a;\n";
        o << "        if (!" << build << ")\n        {\n            batch.fail(DilQ_::Failure::Sql, " << nothing
          << ");\n            break;\n        }\n";
        o << "        if (!batch.step(a, " << cache << "))\n            break;\n";
        // The rowid of THIS row's step, 0 when it inserted nothing (an upsert
        // that took the UPDATE branch): batch.last_rowid() kept the last
        // non-zero one, and handed it to the next row (dilc review 2026-10-19).
        if (back)
            o << "        if (cols.key_left_out() && batch.step_rowid() != 0)\n"
                 "            back.push_back({ i, batch.step_rowid() });\n";
        o << "    }\n";
        o << "    batch.finish();\n";
        if (back)
            o << "    if (r.success)\n        for (const auto& b : back)\n            "
              << put_back(inst_row(q, "dil_rows[b.first]"), "b.second") << "\n";
        o << "    return r;\n";
    }

    //-- rows -----------------------------------------------------------------

    std::string on_null_cxx(const QryQuery::MapRule& r) const
    {
        if (!r.has_on_null)
            return "::dil::sql::qry::map::NoNull()";
        QTypeRef t;
        t.kind = r.on_null.kind;
        t.en   = r.on_null_enum;
        return "::dil::sql::qry::map::on_null(" + literal_cxx(t, r.on_null) + ")";
    }

    // The statement that puts the column `cell` names into the member `e`.
    // `guess`: the rule is speculative (a `map natural` rule for a column the
    // query may not return), so a member it cannot read into is left out too.
    std::string rule_stmt(const QryQuery& q, const QryQuery::MapRule& r, const std::string& cell,
                          bool guess) const
    {
        const bool        maybe = r.natural && !q.mapping.generated;
        const std::string dflt  = on_null_cxx(r);
        if (!r.via.empty())
            return std::string("DIL_QRY_PUT_VALUE") + (maybe ? "_MAYBE" : "") + "(e, " + qry_write_tokens(r.member) +
                   ", (::dil::sql::qry::map::via<" + r.via + ">(" + cell + ", " + dflt + ")));";
        const char* macro = guess && maybe ? "DIL_QRY_PUT_GUESS" : maybe ? "DIL_QRY_PUT_MAYBE" : "DIL_QRY_PUT";
        return std::string(macro) + "(e, " + qry_write_tokens(r.member) + ", " + cell + ", " + dflt + ");";
    }

    static std::string rule_comment(const QryQuery::MapRule& r)
    {
        std::string s = r.natural ? "map natural: " : "map ";
        s += r.column + " -> " + r.member;
        if (r.has_on_null)
            s += " on null ...";
        if (!r.via.empty())
            s += " via " + r.via;
        return s;
    }

    // The rules a by-name mapper carries: all of them for the app's class, and
    // for a struct dilc wrote only those that met a column at build time (a
    // rule for a member the struct does not have would not compile).
    std::vector<const QryQuery::MapRule*> by_name_rules(const QryQuery& q) const
    {
        std::vector<const QryQuery::MapRule*> v;
        const QryQuery::Mapping&              m = q.mapping;
        for (size_t i = 0; i < m.rules.size(); ++i)
        {
            if (m.generated &&
                std::find(m.hit_rules.begin(), m.hit_rules.end(), (int)i) == m.hit_rules.end())
                continue;
            v.push_back(&m.rules[i]);
        }
        return v;
    }

    // What a query mapped by name carries: the assign function and its rules.
    void by_name_tables(std::ostringstream& o, const QryQuery& q)
    {
        const QryQuery::Mapping& m = q.mapping;
        if (!m.rows || m.fixed)
            return;
        const auto rules = by_name_rules(q);
        o << "// Mapped by name: the columns are not all known when this is built.\n";
        o << "void k" << q.name << "_assign(" << q.name << "::Row& e, int slot, const "
          << "::dil::sql::qry::Cell& c)\n{\n    (void)e;\n    (void)c;\n    switch (slot)\n    {\n";
        for (const QryQuery::MapRule* r : rules)
        {
            // A natural rule that met a column at build time is as sure as one
            // in a query with fixed columns; one that did not is a guess.
            const size_t idx = (size_t)(r - m.rules.data());
            const bool   hit = std::find(m.hit_rules.begin(), m.hit_rules.end(), (int)idx) != m.hit_rules.end();
            o << "    case " << r->slot << ":   // " << rule_comment(*r) << "\n        "
              << rule_stmt(q, *r, "c", !hit) << "\n        break;\n";
        }
        o << "    default:\n        break;\n    }\n}\n\n";
        if (!rules.empty())
        {
            o << "const ::dil::sql::qry::NameRule k" << q.name << "_rules[] = {\n";
            for (const QryQuery::MapRule* r : rules)
                o << "    { " << cxx_string(r->column) << ", " << r->slot << ", " << r->member_id << ", "
                  << r->order << ", " << (r->natural ? "true" : "false") << " },\n";
            o << "};\n\n";
        }
    }

    // The body of run() for a statement that returns rows (or asks whether it
    // does). Ends short of `return r;`, which the caller writes.
    void rows_source(std::ostringstream& o, const QryQuery& q, const std::string& cache)
    {
        const QryQuery::Mapping& m = q.mapping;
        const Payload            p = payload(q);

        if (!q.update_first.empty())
        {
            // A hand-written upsert rewritten for SQLite 3.22: its UPDATE and
            // INSERT run as a pair in execute() -- a Run of its own ran the
            // INSERT alone (dilc review 2026-10-19). Neither returns a row on
            // 3.22, which has no RETURNING.
            o << "\n    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
            if (p == Payload::Exists)
                o << "    r.exists = false;\n";
            return;
        }

        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";
        o << "    if (!run.ok())\n        return r;\n";
        if (p == Payload::Exists)
        {
            o << "    r.exists = run.step();\n    run.finish();\n";
            return;
        }

        std::ostringstream body;
        if (m.fixed)
        {
            o << "    if (!run.expect_columns(" << q.checked.columns.size() << "))\n        return r;\n";
            // In the set order: what `map natural` pairs,
            // by column, then the explicit lines in the order they are written.
            for (size_t i : set_order(m))
            {
                const QryQuery::MapRule& r = m.rules[m.hit_rules[i]];
                body << "        // column " << m.hit_at[i] + 1 << ", " << rule_comment(r) << "\n";
                body << "        "
                     << rule_stmt(q, r, "::dil::sql::qry::Cell(st, " + std::to_string(m.hit_at[i]) + ")", false)
                     << "\n";
            }
        }
        else
        {
            const auto rules = by_name_rules(q);
            if (rules.empty())
                o << "    const std::vector<DilQ_::Assign>& plan = run.plan(nullptr, 0);\n";
            else
                o << "    const std::vector<DilQ_::Assign>& plan = run.plan(k" << q.name << "_rules, "
                  << rules.size() << ");\n";
            body << "        for (const DilQ_::Assign& p : plan)\n            k" << q.name
                 << "_assign(e, p.slot, DilQ_::Cell(st, p.column));\n";
        }

        o << "    const ::dil::sql::Statement& st = run.statement();\n    (void)st;\n";
        // `boxed`: made on the heap and filled in place, never copied.
        const std::string make = boxed(q) ? "        auto ep = std::make_unique<Row>();\n        Row& e  = *ep;\n"
                                          : "        Row e;\n";
        const std::string made = boxed(q) ? "std::move(ep)" : "std::move(e)";
        if (p == Payload::List)
        {
            o << "    while (run.step())\n    {\n" << make << body.str()
              << "        r.rows.push_back(" << made << ");\n    }\n";
        }
        else
        {
            o << "    if (run.step())\n    {\n" << make << body.str()
              << "        r.row = " << made << ";\n    }\n";
        }
        o << "    run.finish();\n";
        o << "    if (!r.success)\n        " << (p == Payload::List ? "r.rows.clear();" : "r.row.reset();")
          << "\n";
        o << "    r.row_count = " << (p == Payload::List ? "(int64_t)r.rows.size();" : "r.row ? 1 : 0;") << "\n";
    }

    // `returns: list T` / `map K -> V`: the
    // first column (or two) of each row, read by the value's type -- a NULL is
    // the type's zero, or an empty optional for `T?`. Ends short of `return r;`.
    void values_source(std::ostringstream& o, const QryQuery& q, const std::string& cache)
    {
        const bool        pairs = payload(q) == Payload::Pairs;
        const std::string nn    = "::dil::sql::qry::map::NoNull()";
        if (!q.update_first.empty())
        {
            // As rows_source(): the 3.22 pair, which returns no values.
            o << "\n    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
            return;
        }
        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";
        o << "    if (!run.ok())\n        return r;\n";
        if (q.checked.ran && q.checked.has_columns)
            o << "    if (!run.expect_columns(" << q.checked.columns.size() << "))\n        return r;\n";
        else
            o << "    if (!run.expect_at_least(" << (pairs ? 2 : 1) << "))\n        return r;\n";
        o << "    const ::dil::sql::Statement& st = run.statement();\n";
        o << "    int64_t                      n  = 0;\n";
        o << "    while (run.step())\n    {\n        ++n;\n";
        if (pairs)
            o << "        r.values[DilQ_::map::read<" << qry_col_cxx(q.values_key) << ">(DilQ_::Cell(st, 0), " << nn
              << ")] =\n            DilQ_::map::read<" << value_cxx(q) << ">(DilQ_::Cell(st, 1), " << nn << ");\n";
        else
            o << "        r.values.push_back(DilQ_::map::read<" << value_cxx(q) << ">(DilQ_::Cell(st, 0), " << nn
              << "));\n";
        o << "    }\n";
        o << "    run.finish();\n";
        o << "    if (!r.success)\n        r.values.clear();\n";
        o << "    r.row_count = r.success ? n : 0;\n";
    }

    // `into model`: what has to wait for the frame thread. A query that failed
    // leaves the model exactly as it was.
    void land_source(std::ostringstream& o, const QryQuery& q)
    {
        o << "// " << opt_.source_name << ":" << q.into_model.loc.line << " -- into model "
          << cxx_string(q.into_model.v) << ". Here and not on the worker: it is rows a view is built\n"
          << "// from, and listeners hear about it.\n";
        o << "void " << q.name << "::land(Result& r)\n{\n";
        o << "    if (!r.success)\n        return;\n";
        o << "    r.row_count = (int64_t)r.rows.size();\n";
        if (q.model_key.set)
            o << "    ::dil::net::req::merge_model(" << q.into_model.v << ", std::move(r.rows),\n"
              << "        [](const Row& row_) { return DIL_QRY_READ(row_, " << qry_read_tokens(q.model_key.v)
              << "); });\n";
        else
            o << "    ::dil::net::req::fill_model(" << q.into_model.v << ", std::move(r.rows));\n";
        o << "    r.rows.clear();\n}\n\n";
    }

    void run_text_source(std::ostringstream& o, const QryQuery& q)
    {
        const std::string label = q.final_id;
        o << "::dil::sql::qry::TextResult " << q.name
          << "::run_text(::dil::sql::Database& db, const ::dil::sql::qry::Fields& params)\n{\n";
        o << "    namespace DilQ_ = ::dil::sql::qry;\n";
        if (has_instance(q))
        {
            o << "    (void)db;\n    (void)params;\n";
            o << "    DilQ_::TextResult  out;\n    const DilQ_::Clock clk;\n";
            o << "    DilQ_::set_failure(out, clk, DilQ_::Failure::Instance, "
              << cxx_string(label + " writes " + (q.instance_many ? "a list of " : "") + "an object of " +
                            q.entity.v + ", which a string-keyed run() cannot pass: call " + q.name +
                            "::run(db, ...) itself")
              << ");\n    return out;\n}\n";
            return;
        }
        // Qualified: a block called like something run_text() declares (`q`,
        // the `DilQ_` alias) would otherwise not name the class (dilc review
        // 2026-10-19).
        o << "    ::" << opt_.ns << "::" << (q.group.empty() ? "" : q.group + "::") << q.name << " q;\n";
        o << "    DilQ_::TextResult    out;\n";
        o << "    const DilQ_::Clock   clk;\n";
        o << "    for (const auto& kv : params)\n    {\n";
        o << "        const std::string& k = kv.first;\n";
        o << "        const std::string& v = kv.second;\n";
        o << "        (void)v;\n";

        for (const QryProp& p : q.props)
        {
            const std::string t   = value_type(p.type);
            const std::string bad = "DilQ_::set_failure(out, clk, DilQ_::Failure::BadField, "
                                    "std::string(" + cxx_string(label + ": " + p.name + " is \"") +
                                    ") + v + \"\\\", not ";
            std::string kind;
            switch (p.type.kind)
            {
            case QType::Int:        kind = "an int"; break;
            case QType::Real:       kind = "a real"; break;
            case QType::Bool:       kind = "true or false"; break;
            case QType::IntList:    kind = "a list of ints"; break;
            case QType::RealList:   kind = "a list of reals"; break;
            case QType::Enum:       kind = "a value of " + p.type.en; break;
            default:                break;
            }
            o << "        if (k == " << cxx_string(p.name) << ")\n        {\n";
            switch (p.type.kind)
            {
            case QType::String:
                o << "            q.set_" << p.name << "(v);\n";
                break;
            case QType::StringList:
                o << "            std::vector<std::string> x;\n"
                     "            DilQ_::parse_text_list(v, x);\n"
                     "            q.set_" << p.name << "(std::move(x));\n";
                break;
            default:
            {
                const char* parse = p.type.kind == QType::Int      ? "DilQ_::parse_int"
                                    : p.type.kind == QType::Real   ? "DilQ_::parse_real"
                                    : p.type.kind == QType::Bool   ? "DilQ_::parse_bool"
                                    : p.type.kind == QType::IntList ? "DilQ_::parse_int_list"
                                    : p.type.kind == QType::RealList ? "DilQ_::parse_real_list"
                                                                    : "from_name";
                const std::string init = p.type.kind == QType::Int ? " = 0"
                                         : p.type.kind == QType::Real ? " = 0"
                                         : p.type.kind == QType::Bool ? " = false" : "";
                o << "            " << t << " x" << init << ";\n";
                o << "            if (!" << parse << "(v, x))\n            {\n";
                o << "                " << bad << kind << "\");\n";
                o << "                return out;\n            }\n";
                o << "            q.set_" << p.name << "(std::move(x));\n";
                break;
            }
            }
            o << "            continue;\n        }\n";
        }
        o << "        DilQ_::set_failure(out, clk, DilQ_::Failure::UnknownField, std::string("
          << cxx_string(label + " has no property called ") << ") + k);\n";
        o << "        return out;\n    }\n\n";

        o << "    const Result r = q.run(db);\n";
        o << "    static_cast<DilQ_::Outcome&>(out) = r;\n";
        if (payload(q) == Payload::Exists)
            o << "    out.exists = r.exists;\n";
        if (has_scalar(q))
        {
            o << "    if (r.scalar)\n    {\n        out.has_text = true;\n        out.text = ";
            switch ((QReturns)q.returns.v)
            {
            case QReturns::ScalarInt:    o << "std::to_string(*r.scalar)"; break;
            case QReturns::ScalarReal:   o << "DilQ_::real_text(*r.scalar)"; break;
            case QReturns::ScalarString: o << "*r.scalar"; break;
            case QReturns::ScalarBool:   o << "*r.scalar ? \"true\" : \"false\""; break;
            default: break;
            }
            o << ";\n    }\n";
        }
        o << "    return out;\n}\n";
    }

    const QryFile&        f_;
    const QryEmitOptions& opt_;
};

} // namespace

QryOutput qry_emit(const QryFile& f, const QryEmitOptions& opt)
{
    return Emitter(f, opt).run();
}

//-----------------------------------------------------------------------------
// What a .dil's `Query` element reads of a block
//-----------------------------------------------------------------------------

std::string QryCatalogEntry::cxx() const
{
    return ns + "::" + (q->group.empty() ? std::string() : q->group + "::") + q->name;
}

const QryCatalogEntry* QryCatalog::find(const std::string& id) const
{
    for (const QryCatalogEntry& e : entries)
        if (e.q->final_id == id)
            return &e;
    return nullptr;
}

std::vector<std::string> QryCatalog::ids() const
{
    std::vector<std::string> v;
    for (const QryCatalogEntry& e : entries)
        v.push_back(e.q->final_id);
    return v;
}

std::vector<QryResultRead> qry_result_reads(const QryQuery& q)
{
    std::vector<QryResultRead> v;
    const QReturns             ret = q.returns.set ? (QReturns)q.returns.v : QReturns::None;

    auto add = [&](const char* name, QryResultRead::Kind kind, QType type, const char* result_member) {
        QryResultRead r;
        r.name   = name;
        r.kind   = kind;
        r.type   = type;
        r.member = result_member;
        v.push_back(r);
    };

    if (q.mapping.rows)
    {
        if (q.mapping.shape != QReturns::One)
            return v;   // a list is read through a model, or from C++
        add("found", QryResultRead::Found, QType::Bool, "row");
        v.back().boxed = q.entity.set && q.entity_boxed;
        if (!q.mapping.generated)
            return v;   // the app's own class: its members are not dilc's to see
        for (const QryQuery::GenMember& g : q.mapping.members)
        {
            QryResultRead r;
            r.name     = g.name;
            r.kind     = QryResultRead::Member;
            r.member   = g.name;
            r.optional = g.optional;
            switch (g.type)
            {
            case QColType::Int:    r.type = QType::Int; break;
            case QColType::Real:   r.type = QType::Real; break;
            case QColType::Bool:   r.type = QType::Bool; break;
            case QColType::String: r.type = QType::String; break;
            case QColType::Bytes:  continue;   // DIL has no bytes
            }
            v.push_back(r);
        }
        return v;
    }
    if (qreturns_is_scalar(ret))
    {
        const QType t = ret == QReturns::ScalarInt    ? QType::Int
                        : ret == QReturns::ScalarReal ? QType::Real
                        : ret == QReturns::ScalarBool ? QType::Bool
                                                      : QType::String;
        add("value", QryResultRead::Value, t, "scalar");
        add("found", QryResultRead::Found, QType::Bool, "scalar");
        return v;
    }
    if (ret == QReturns::Exists)
        add("exists", QryResultRead::Exists, QType::Bool, "exists");
    return v;
}

std::string qry_result_cxx(const QryResultRead& rd, const std::string& r)
{
    const char* cast = rd.type == QType::Int    ? "(int)"
                       : rd.type == QType::Real ? "(double)"
                       : rd.type == QType::Bool ? "(bool)"
                                                : "";
    switch (rd.kind)
    {
    case QryResultRead::Value:
        return "(" + std::string(cast) + "(::dil::sql::qry::val(" + r + ".scalar)))";
    case QryResultRead::Found:
        if (rd.boxed)
            return "(" + r + "." + rd.member + " != nullptr)";
        return "(" + r + "." + rd.member + ".has_value())";
    case QryResultRead::Exists:
        return "(" + r + ".exists)";
    case QryResultRead::Member:
    {
        const std::string row = "::dil::sql::qry::val(" + r + ".row)." + rd.member;
        return "(" + std::string(cast) + "(" + (rd.optional ? "::dil::sql::qry::val(" + row + ")" : row) + "))";
    }
    }
    return r;
}

bool qry_element_runnable(const QryQuery& q, std::string& why)
{
    if (!q.has_query || !q.db)
    {
        why = q.name + " is a block other queries `use`: it has no query to run";
        return false;
    }
    // A Database whose connection is the app's is run through the one the app
    // handed over with qry::<id>::use(db).
    if (q.kind.set && q.instance.set)
    {
        why = q.name + " takes " + std::string(q.instance_many ? "a list of objects" : "an object") +
              " of the app's own class, which DIL cannot make; run it from C++, or write it from "
              "properties (leave out `instance:`)";
        return false;
    }
    return true;
}

bool qry_prop_settable(const QryProp& p)
{
    switch (p.type.kind)
    {
    case QType::Int:
    case QType::Real:
    case QType::Bool:
    case QType::String:
    case QType::StringList:
    // List<int>/list<real> as DIL's lists; an enum by the
    // value's name, as a string.
    case QType::IntList:
    case QType::RealList:
    case QType::Enum:
        return true;
    }
    return false;
}

//-----------------------------------------------------------------------------
// --dump-qry
//-----------------------------------------------------------------------------

std::string qry_dump(const QryFile& f)
{
    std::ostringstream o;

    for (const QryEnum& e : f.enums)
    {
        o << "enum " << e.name << " {";
        for (size_t i = 0; i < e.values.size(); ++i)
            o << (i ? ", " : " ") << e.values[i].name << " = " << e.values[i].value;
        o << " }\n";
    }

    for (const QryDatabase& db : f.databases)
    {
        o << "\nDatabase " << db.id << " {\n";
        if (db.connection.set)
            o << "    connection: " << db.connection.v << "\n";
        if (db.source.set)
            o << "    source: \"" << db.source.v << "\"\n";
        o << "    versions: " << (db.versions_table.set ? "table \"" + db.versions_table.v + "\"" : "user_version")
          << (db.versions_column.set ? " column \"" + db.versions_column.v + "\" (max, one row)" : "") << "\n";
        for (const QryMigration& m : db.migrations)
        {
            for (const QryEnsureColumn& e : m.ensures)
                o << "    migration " << m.version << ": ensure column " << e.table << "." << e.column
                  << " " << e.decl << "\n";
            if (!m.sql.empty() || m.ensures.empty())
                o << "    migration " << m.version << ": " << one_line(m.sql) << "\n";
        }
        if (db.has_baseline)
        {
            o << "    baseline " << db.baseline.version << ": " << one_line(db.baseline.sql) << "\n";
            for (const QryAllow& a : db.baseline.allows)
                o << "    baseline allows extra "
                  << (a.kind == QryAllow::Column  ? "column " + a.table + "." + a.name
                      : a.kind == QryAllow::Index ? "index " + a.name
                                                  : "table " + a.table)
                  << "\n";
        }
        for (const QryTable& t : db.tables)
        {
            o << "    table " << t.name;
            if (t.force)
                o << " force";
            if (t.unchecked)
                o << " unchecked";
            if (t.source.set)
                o << " source \"" << t.source.v << "\"";
            o << "\n";
            for (const QryColumn& c : t.columns)
                o << "        column " << qcol_type_name(c.type) << " " << c.name
                  << (c.key ? " key" : "") << (c.null ? " null" : "") << (c.has_default ? " default" : "")
                  << (c.readonly ? " readonly" : "") << "\n";
        }
        for (const QryFunction& fn : db.functions)
            o << "    function " << fn.name << "(" << fn.nargs << ")\n";
        for (const QryCollation& c : db.collations)
            o << "    collation " << c.name << "\n";
        o << "}\n";
    }

    for (const QryGroup& g : f.groups)
    {
        o << "\ngroup " << g.name << " {";
        if (g.table.set)
            o << " table: \"" << g.table.v << "\"";
        if (g.database.set)
            o << " database: " << g.database.v;
        o << " }\n";
    }

    for (const QryQuery& q : f.queries)
    {
        o << "\n" << (q.has_query ? "query " : "fragment ") << (q.group.empty() ? "" : q.group + ".")
          << q.name;
        if (q.has_query)
            o << "  id=" << q.final_id << "  database=" << (q.db ? q.db->id : "?");
        if (q.table.set)
            o << "  table=" << q.table.v;
        if (q.unchecked)
            o << "  unchecked";
        else if (q.has_query)
            o << (q.checked.ran ? "  checked" : q.checked.free_hole ? "  NOT-CHECKED" : "");
        o << " {\n";
        for (const QryProp& p : q.props)
        {
            o << "    property " << (p.type.kind == QType::Enum ? p.type.en : qtype_name(p.type.kind))
              << " " << p.name;
            if (p.omit)
                o << " : null";
            else if (p.has_default)
            {
                o << " : ";
                if (p.type.kind == QType::String)
                    o << "\"" << p.def.text << "\"";
                else if (p.type.kind == QType::Enum)
                    o << p.type.en << "." << p.def.text;
                else if (qtype_is_list(p.type.kind))
                    o << "[" << p.def.items.size() << " items]";
                else
                    o << p.def.text;
            }
            else
                o << "  (required)";
            if (!p.from.empty())
                o << "  [from " << p.from << "]";
            o << "\n";
        }
        for (const QryRequire& r : q.requires)
            o << "    require " << r.text << " \"" << r.message << "\"" << (r.from.empty() ? "" : "  [from " + r.from + "]")
              << "\n";
        if (q.returns.set)
            o << "    returns: " << qreturns_text(q) << "\n";
        if (q.entity.set)
            o << "    entity: native \"" << q.entity.v << "\"" << (q.entity_boxed ? " boxed" : "") << "\n";
        if (q.kind.set)
            o << "    kind: " << qkind_name((QKind)q.kind.v) << "\n";
        for (const QryClause& w : q.wheres)
            o << "    where \"" << w.text << "\"" << (w.when ? " when " + w.when_text : "")
              << (w.from.empty() ? "" : "  [from " + w.from + "]") << "\n";
        if (q.where_all)
            o << "    where all\n";
        for (const QryClause& s : q.sets)
            o << "    set \"" << s.text << "\"" << (s.from.empty() ? "" : "  [from " + s.from + "]") << "\n";
        if (q.order.set)
            o << "    order: \"" << one_line(q.order.v) << "\"\n";
        for (const QOpt<QryLimit>* l : { &q.limit, &q.offset })
            if (l->set)
                o << "    " << (l == &q.limit ? "limit: " : "offset: ")
                  << (l->v.is_prop ? l->v.prop : std::to_string(l->v.value)) << "\n";
        if (q.instance.set)
            o << "    " << (q.instance_many ? "instances: " : "instance: ") << q.instance.v
              << (q.instance_as.set ? " as " + q.instance_as.v : std::string()) << "\n";
        if (q.returning.set)
            o << "    returning \"" << q.returning.v << "\"\n";
        if (q.conflict.set)
            o << "    conflict: \"" << q.conflict.v << "\"\n";
        if (q.into_model.set)
            o << "    into model \"" << q.into_model.v << "\""
              << (q.model_key.set ? " key \"" + q.model_key.v + "\"" : std::string()) << "\n";
        if (q.plan.column_mode)
        {
            o << "    statement: column write into " << q.plan.table << "\n";
            for (const GenCol& g : q.plan.cols)
                o << "    column " << g.column << " <- " << (q.instance.set ? q.instance.v + "." : "") << g.member
                  << (g.key ? "  key" : "") << (g.omit ? "  omit-when-default" : "")
                  << (g.writeback ? "  writeback" : "") << (g.natural ? "  natural" : "")
                  << (g.text_enum ? "  text-enum" : "") << (g.has_on_null ? "  on-null" : "")
                  << (g.via.empty() ? "" : "  via " + g.via)
                  << (q.instance.set ? "  [" + getter_forms(g.member) + "]" : std::string()) << "\n";
            for (size_t i = 0; i < q.plan.conflict.size(); ++i)
                o << "    conflict column " << q.plan.conflict[i] << "\n";
        }
        for (const QryMap& mp : q.maps)
        {
            o << "    map ";
            if (mp.kind == QryMap::Natural)
                o << "natural";
            else if (mp.kind == QryMap::NaturalCamel)
                o << "natural camel";
            else
            {
                o << mp.column << " -> " << mp.member;
                if (mp.has_on_null)
                    o << " on null " << (mp.on_null.kind == QType::Enum ? mp.on_null_enum + "." : "")
                      << (mp.on_null.kind == QType::String ? "\"" + mp.on_null.text + "\"" : mp.on_null.text);
                if (!mp.via.empty())
                    o << " via \"" << mp.via << "\"";
            }
            if (!mp.from.empty())
                o << "  [from " << mp.from << "]";
            o << "\n";
        }
        if (q.mapping.rows)
        {
            const QryQuery::Mapping& mg = q.mapping;
            o << "    rows: " << qreturns_name(mg.shape) << " of "
              << (mg.generated ? "a generated struct" : mg.entity)
              << (q.entity_boxed && !mg.generated ? " (boxed)" : "") << ", "
              << (mg.fixed ? "columns by position" : "columns by name") << "\n";
            for (size_t i = 0; i < q.checked.columns.size(); ++i)
            {
                const QryQuery::ResultCol& c = q.checked.columns[i];
                o << "    column " << i + 1 << ": " << c.name;
                if (c.type_known)
                    o << " " << qcol_type_name(c.type) << (c.nullable ? "?" : "");
                o << "\n";
            }
            for (const QryQuery::GenMember& g : mg.members)
                o << "    member " << g.name << ": " << qcol_type_name(g.type) << (g.optional ? "?" : "") << "\n";
            // In the order the members are set, each with the accessors tried.
            const std::vector<size_t> order = set_order(mg);
            for (size_t k = 0; k < order.size(); ++k)
            {
                const size_t             i = order[k];
                const QryQuery::MapRule& r = mg.rules[mg.hit_rules[i]];
                o << "    rule column " << mg.hit_at[i] + 1 << " -> " << r.member << (r.natural ? "  (natural)" : "")
                  << (r.via.empty() ? "" : "  via " + r.via) << "  set " << k + 1;
                if (!mg.generated)
                    o << "  [" << setter_forms(r.member) << "]";
                o << "\n";
            }
        }
        if (q.sql_text.set)
            o << "    sql: " << one_line(q.sql_text.v) << "\n";
        if (q.checked.hole_count)
            o << "    holes: " << q.checked.hole_count << (q.checked.free_hole ? "  (free: " + q.checked.why_free + ")" : "")
              << "\n";
        for (size_t i = 0; i < q.checked.variants.size(); ++i)
            o << "    variant " << i + 1 << ": " << one_line(q.checked.variants[i]) << "\n";
        for (const auto& b : q.checked.bind_as)
            o << "    bind #" << b.first << " as " << (b.second == 0 ? "int" : "text") << "\n";
        o << "}\n";
    }
    return o.str();
}

} // namespace dilc
