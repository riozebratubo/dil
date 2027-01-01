// dilc: what a .qry means, before a database is opened.
//
// Everything that can be said about a file without SQLite: enums and databases
// indexed and their names checked, groups' defaults and `use` resolved in
// order (a group's defaults, then each `use`, then the block's own lines) with
// cycles and depth caught, ids inferred and checked for collisions across every
// .qry the app compiles, properties typed, `require` conditions and `{{ }}`
// holes type-checked against them, every `{x}` bind pointed at a property,
// and each hole worked out for what it can write -- which decides whether the
// query can be checked against the schema at all (the pass after this one).
//
// The output is the same AST with every block standing on its own, which is
// also what `dilc --dump-qry` prints and what the emitter walks.

#include "dil_qry_ast.h"
#include "dil_cxx_names.h"
#include "dil_infer_id.h"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>

namespace dilc {

namespace {

const int kMaxUseDepth = 8;
const int kMaxVariants = 64;

bool is_identifier(const std::string& s)
{
    return qry_is_identifier(s);
}

// Why `n` cannot be a name the generated C++ declares at namespace scope (an
// enum, a group, a Database, a block's class), or "" when it can. `in_class`:
// it is also spelled inside every query's class -- a block's own name, or an
// enum used as a property type there -- where the names the class declares for
// itself would collide with it or hide it (dilc review 2026-10-19).
std::string cxx_name_problem(const std::string& n, bool in_class)
{
    if (const char* why = ::dil::cxx::why_reserved(n))
        return std::string("it is ") + why;
    static const char* const kNamespace[] = { "std", "dil", "DilQ_", "name_of", "from_name" };
    for (const char* w : kNamespace)
        if (n == w)
            return "the generated code uses `" + n + "` itself";
    if (in_class)
    {
        static const char* const kClass[] = { "Row",       "Result",   "Done",       "id",       "desc",
                                              "run",       "run_raw",  "run_async",  "run_async_",
                                              "run_text",  "land" };
        for (const char* w : kClass)
            if (n == w)
                return "every query's class declares a `" + n + "` of its own";
    }
    return std::string();
}

// SQL names compare without case.
std::string lower_of(const std::string& s)
{
    std::string o = s;
    for (char& c : o)
        c = (char)tolower((unsigned char)c);
    return o;
}

class Sema
{
public:
    Sema(QryFile& f, Diags& d, const QrySemaOptions& opt)
        : f_(f)
        , out_(d)
        , opt_(opt)
    {
    }

    bool run()
    {
        for (QryDatabase& db : f_.databases)
        {
            db.file = opt_.file;
            db.dir  = opt_.dir;
        }
        for (size_t i = 0; i < opt_.context.size(); ++i)
            for (QryDatabase& db : opt_.context[i]->databases)
            {
                db.file = i < opt_.context_names.size() ? opt_.context_names[i] : "";
                db.dir  = i < opt_.context_dirs.size() ? opt_.context_dirs[i] : "";
            }

        index_enums();
        index_databases();
        index_blocks();
        for (QryQuery& q : f_.queries)
            resolve(q, 0);
        // A fragment's lines are checked in each block that uses it: five
        // users said one typo five times (dilc review 2026-10-19). Each
        // block's diagnostics go to a scratch list and on once.
        std::set<std::string> said;
        for (QryQuery& q : f_.queries)
        {
            Diags scratch("");
            dp_ = &scratch;
            check_query(q);
            dp_ = &out_;
            for (const Diag& e : scratch.items())
                if (said.insert("E" + std::to_string(e.loc.line) + ":" + std::to_string(e.loc.col) + ":" + e.msg).second)
                    out_.error(e.loc, e.msg);
            for (const Diag& w : scratch.warnings())
                if (said.insert("W" + std::to_string(w.loc.line) + ":" + std::to_string(w.loc.col) + ":" + w.msg).second)
                    out_.warn(w.loc, w.msg);
        }
        // ...and one nobody uses is checked nowhere: said, so its typos are not
        // silently kept.
        for (const QryQuery& q : f_.queries)
            if (!q.has_query && !used_any_.count(&q))
                out_.warn(q.loc, q.name + " has no `query:` or `kind:`, so it is a fragment for other blocks to "
                                          "`use` -- and no block uses it (its lines are checked only where it "
                                          "is used)");
        check_ids();
        return !dp_->failed();
    }

private:
    //-- the names ------------------------------------------------------------

    void claim(const std::string& name, const std::string& kind, Loc loc)
    {
        auto it = ns_.find(name);
        if (it != ns_.end())
        {
            dp_->error(loc, "\"" + name + "\" is already " + it->second.first + " (line " +
                              std::to_string(it->second.second.line) +
                              "); enums, groups, blocks and databases share one namespace, `qry`");
            return;
        }
        ns_[name] = { kind, loc };
    }

    void index_enums()
    {
        std::set<std::string> in_context;
        for (const std::shared_ptr<QryFile>& c : opt_.context)
            for (const QryEnum& e : c->enums)
                in_context.insert(e.name);

        for (const QryEnum& e : f_.enums)
        {
            if (!is_identifier(e.name))
            {
                dp_->error(e.loc, "\"" + e.name + "\" is a C++ enum's name, so it has to be an identifier");
                continue;
            }
            const std::string why = cxx_name_problem(e.name, /*in_class*/ true);
            if (!why.empty())
            {
                dp_->error(e.loc, "\"" + e.name + "\" cannot name an enum: " + why + "; rename it");
                continue;
            }
            for (const QryEnumValue& v : e.values)
                if (const char* what = ::dil::cxx::why_reserved(v.name))
                    dp_->error(v.loc, "\"" + v.name + "\" cannot be a value of enum " + e.name +
                                          ": it is " + what + ", and the value is an enumerator of "
                                          "the C++ enum; rename it");
            claim(e.name, "an enum", e.loc);
            if (in_context.count(e.name))
                dp_->error(e.loc, "enum " + e.name + " is declared in another .qry of this app "
                                "too; both would define qry::" + e.name);
            if (e.values.empty())
                dp_->error(e.loc, "enum " + e.name + " has no values");
            std::set<std::string> seen;
            for (const QryEnumValue& v : e.values)
                if (!seen.insert(v.name).second)
                    dp_->error(v.loc, "enum " + e.name + " already has a value called " + v.name);
            // Two names on one number: the generated name_of() switches on the
            // value, and duplicate case labels are C++ that does not compile
            // (dilc review pass 2, 2026-10-18).
            std::map<int64_t, std::string> numbers;
            for (const QryEnumValue& v : e.values)
            {
                auto at = numbers.find(v.value);
                if (at != numbers.end())
                    dp_->error(v.loc, "enum " + e.name + ": the value " + std::to_string(v.value) +
                                        " is already used by '" + at->second + "'; the generated "
                                        "name_of() switches on the values, so each needs its own");
                else
                    numbers[v.value] = v.name;
            }
        }
    }

    void index_databases()
    {
        // Two Databases keeping their version in PRAGMA user_version share the
        // count only when they open one file -- and a .qry never says which
        // file a Database opens (the app hands in the connection, or calls
        // open(path) at run time). With nothing to tell, nothing is said: a
        // warning for every two Databases was a false positive on the usual
        // one-file-each shape (dilc review 2026-10-19, lead's decision).
        std::map<std::string, std::pair<std::string, Loc>> ids;
        for (size_t i = 0; i < opt_.context.size(); ++i)
            for (const QryDatabase& db : opt_.context[i]->databases)
                if (db.has_id)
                    ids[db.id] = { i < opt_.context_names.size() ? opt_.context_names[i] : "?",
                                   db.loc };

        for (QryDatabase& db : f_.databases)
        {
            if (!db.has_id)
                dp_->error(db.loc, "a Database needs an id (`id: library`): queries name it, and "
                                 "its migrate() and check_schema() are called by it");
            else if (!is_identifier(db.id))
                dp_->error(db.id_loc, "\"" + db.id + "\" is a C++ namespace's name, so a Database's "
                                    "id has to be an identifier");
            else if (!cxx_name_problem(db.id, false).empty())
                dp_->error(db.id_loc, "\"" + db.id + "\" cannot be a Database's id, which names a C++ "
                                      "namespace: " + cxx_name_problem(db.id, false));
            else
            {
                auto other = ids.find(db.id);
                if (other != ids.end())
                    dp_->error(db.id_loc, "the Database id \"" + db.id + "\" is already used, in " +
                                            other->second.first + " line " +
                                            std::to_string(other->second.second.line));
                else
                    ids[db.id] = { opt_.file, db.id_loc };
                claim(db.id, "a Database", db.id_loc);
            }

            if (db.versions_table.set && !is_identifier(db.versions_table.v))
                dp_->error(db.versions_table.loc, "\"" + db.versions_table.v + "\" is a table's name, and "
                                                "the versions table is spliced into SQL, so it has to "
                                                "be an identifier");

            if (db.versions_column.set && !is_identifier(db.versions_column.v))
                dp_->error(db.versions_column.loc, "\"" + db.versions_column.v + "\" is a column's name, "
                                                 "spliced into SQL, so it has to be an identifier");

            // Migrations, in the order they run.
            std::map<int64_t, Loc> versions;
            for (const QryMigration& m : db.migrations)
            {
                auto seen = versions.find(m.version);
                if (seen != versions.end())
                    dp_->error(m.loc, "migration " + std::to_string(m.version) + " is already declared "
                                    "on line " + std::to_string(seen->second.line));
                else
                    versions[m.version] = m.loc;

                std::set<std::string> ensured;
                for (const QryEnsureColumn& e : m.ensures)
                {
                    if (!is_identifier(e.table) || !is_identifier(e.column))
                        dp_->error(e.loc, "`ensure column` names an identifier table and column: both "
                                        "are spliced into ALTER TABLE");
                    if (!ensured.insert(lower_of(e.table) + "." + lower_of(e.column)).second)
                        dp_->error(e.loc, "migration " + std::to_string(m.version) + " already ensures " +
                                            e.table + "." + e.column);
                    bool blank = true;
                    for (char c : e.decl)
                        blank = blank && isspace((unsigned char)c);
                    if (blank)
                        dp_->error(e.loc, "`ensure column " + e.table + "." + e.column + "` needs its "
                                        "declaration, such as \"TEXT\" or \"REAL DEFAULT 0\"");
                }
            }

            if (db.has_baseline)
            {
                const QryBaseline& b = db.baseline;
                if (db.migrations.empty())
                    dp_->error(b.loc, "a Baseline stands for the migrations up to its version, and this "
                                    "Database has none: make its sql migration 1");
                else if (!versions.count(b.version))
                    dp_->error(b.loc, "the Baseline's version " + std::to_string(b.version) +
                                        " is not one of the migrations': it makes the schema the "
                                        "chain has after one of them, and the file is stamped so");
                std::set<std::string> allowed;
                for (const QryAllow& a : b.allows)
                {
                    const std::string key = std::to_string((int)a.kind) + ":" + lower_of(a.table) + "." +
                                            lower_of(a.name);
                    if (!allowed.insert(key).second)
                        dp_->error(a.loc, "this `allow` line is already in the Baseline");
                }
            }
            std::stable_sort(db.migrations.begin(), db.migrations.end(),
                             [](const QryMigration& a, const QryMigration& b) {
                                 return a.version < b.version;
                             });

            std::set<std::string> tables;
            for (const QryTable& t : db.tables)
            {
                if (!tables.insert(t.name).second)
                    dp_->error(t.loc, "table " + t.name + " is already described in this Database");
                if (t.columns.empty())
                    dp_->error(t.loc, "table " + t.name + " describes no column");
                std::set<std::string> cols;
                for (const QryColumn& c : t.columns)
                    if (!cols.insert(c.name).second)
                        dp_->error(c.loc, "table " + t.name + " already has a column called " + c.name);
                for (const QryUnique& u : t.uniques)
                {
                    std::set<std::string> in;
                    for (const std::string& c : u.columns)
                    {
                        if (!cols.count(c))
                            dp_->error(u.loc, "`unique (...)` names " + c + ", which table " + t.name +
                                                  " does not describe" +
                                                  did_you_mean(c, std::vector<std::string>(cols.begin(), cols.end())));
                        if (!in.insert(c).second)
                            dp_->error(u.loc, "`unique (...)` names " + c + " twice");
                    }
                }
            }

            std::set<std::string> fns;
            for (const QryFunction& fn : db.functions)
                if (!fns.insert(fn.name).second)
                    dp_->error(fn.loc, "function " + fn.name + " is already declared in this Database");
            std::set<std::string> colls;
            for (const QryCollation& c : db.collations)
                if (!colls.insert(c.name).second)
                    dp_->error(c.loc, "collation " + c.name + " is already declared in this Database");
        }
    }

    void index_blocks()
    {
        std::map<std::string, Loc> groups;
        for (const QryGroup& g : f_.groups)
        {
            if (!is_identifier(g.name))
                dp_->error(g.loc, "\"" + g.name + "\" is a C++ namespace's name, so a group has to be "
                                "an identifier");
            else if (!cxx_name_problem(g.name, false).empty())
                dp_->error(g.loc, "\"" + g.name + "\" cannot name a group, which is a C++ namespace: " +
                                      cxx_name_problem(g.name, false));
            claim(g.name, "a group", g.loc);
        }

        std::map<std::string, Loc> seen;   // "Group.Name" -> where
        for (QryQuery& q : f_.queries)
        {
            if (!is_identifier(q.name))
                dp_->error(q.loc, "\"" + q.name + "\" is a C++ class name, so it has to be an identifier");
            else if (!cxx_name_problem(q.name, true).empty())
                dp_->error(q.loc, "\"" + q.name + "\" cannot name a block, which is a C++ class: " +
                                      cxx_name_problem(q.name, true) + "; rename the block");

            const std::string key = q.group.empty() ? q.name : q.group + "." + q.name;
            auto              at  = seen.find(key);
            if (at != seen.end())
                dp_->error(q.loc, "a block called " + key + " is already declared on line " +
                                    std::to_string(at->second.line));
            else
                seen[key] = q.loc;

            if (q.group.empty())
                claim(q.name, "a block", q.loc);
            else
                for (const QryEnum& e : f_.enums)
                    if (e.name == q.name)
                        dp_->error(q.loc, q.name + " is also the name of an enum, and inside its own "
                                        "group it would hide the enum from its own properties");

            by_name_[q.name].push_back(&q);
            if (!q.group.empty())
                by_name_[key].push_back(&q);
        }
    }

    const QryGroup* find_group(const std::string& name) const
    {
        for (const QryGroup& g : f_.groups)
            if (g.name == name)
                return &g;
        return nullptr;
    }

    //-- `use` ----------------------------------------------------------------

    static void overlay_prop(std::vector<QryProp>& into, const QryProp& p)
    {
        for (QryProp& e : into)
            if (e.name == p.name)
            {
                e = p;
                return;
            }
        into.push_back(p);
    }

    void resolve(QryQuery& q, int depth)
    {
        if (q.resolved)
            return;
        if (q.resolving)
        {
            // The frame that is resolving q finishes it; marking it resolved
            // here, with its lines half merged, was fragile (dilc review
            // 2026-10-19).
            dp_->error(q.loc, q.name + " uses itself, round a chain of `use`");
            return;
        }
        if (depth > kMaxUseDepth * 4)
        {
            dp_->error(q.loc, "a chain of `use` goes too deep to follow at " + q.name);
            q.resolved = true;
            return;
        }
        q.resolving = true;

        QOpt<std::string>       database, table, sql, entity;
        QOpt<int>               returns;
        QColType                values_key = QColType::String, values_type = QColType::Int;
        bool                    values_optional = false;
        std::vector<QryMap>     maps;
        bool                    entity_from_use = false;
        bool                    boxed = false;   // the entity it hands down is `boxed`
        QTemplate               tmpl;
        bool                    has_query = false;
        bool                    unchecked = false;
        Loc                     unchecked_loc;
        std::vector<QryProp>    props;
        std::vector<QryRequire> reqs;

        // What a generated statement is made of, reused the same way.
        QOpt<int>                kind;
        std::vector<QryClause>   wheres, sets;
        bool                     where_all = false;
        Loc                      where_all_loc;
        QOpt<std::string>        order;
        QTemplate                order_tmpl;
        QOpt<QryLimit>           limit, offset;
        QOpt<std::string>        instance;
        bool                     instance_many = false;
        QOpt<std::string>        instance_as;
        QOpt<std::string>        returning;
        std::vector<std::string> returning_cols;
        QOpt<std::string>        conflict;
        std::vector<std::string> conflict_cols;
        QOpt<std::string>        into_model, model_key;

        // A group's defaults, remembered as defaults: `use G.P` from outside
        // G does not carry them (dilc review 2026-10-19, user's decision), and
        // a default laundered through a sibling's `use` must stay one.
        bool database_gd = false, table_gd = false, entity_gd = false;
        if (const QryGroup* g = find_group(q.group))
        {
            database    = g->database;
            table       = g->table;
            entity      = g->entity;
            boxed       = g->entity_boxed;
            database_gd = database.set;
            table_gd    = table.set;
            entity_gd   = entity.set;
        }
        std::string kind_from, query_from;
        Loc         kind_from_loc, query_from_loc;
        // Lines already taken, by where they were written: a diamond (Q uses
        // Base and Mid, Mid uses Base) brings Base's twice (dilc review
        // 2026-10-19).
        std::set<std::string> taken;
        auto line_key = [](const char* what, Loc l) {
            return std::string(what) + std::to_string(l.line) + ":" + std::to_string(l.col);
        };

        std::map<const QryQuery*, Loc> used;   // a block `use`d once already, and where

        for (const QryUse& u : q.uses)
        {
            auto at = by_name_.find(u.name);
            if (at == by_name_.end())
            {
                if (find_group(u.name))
                    dp_->error(u.loc, u.name + " is a group; `use` a block of it, as " + u.name +
                                        ".Block");
                else
                {
                    std::vector<std::string> names;
                    for (const auto& kv : by_name_)
                        names.push_back(kv.first);
                    dp_->error(u.loc, "there is no block called " + u.name + " in this file" +
                                        did_you_mean(u.name, names));
                }
                continue;
            }
            if (at->second.size() > 1)
            {
                std::string names;
                for (QryQuery* c : at->second)
                    names += (names.empty() ? "" : ", ") + (c->group.empty() ? c->name : c->group + "." + c->name);
                dp_->error(u.loc, u.name + " names more than one block (" + names +
                                    "); say which, as Group." + u.name);
                continue;
            }
            QryQuery& src = *at->second[0];
            if (&src == &q)
            {
                dp_->error(u.loc, q.name + " cannot use itself");
                continue;
            }
            // Twice is a mistake: the second pass would say the block's where
            // and require lines over again (dilc review pass 2, 2026-10-18).
            auto prev = used.find(&src);
            if (prev != used.end())
            {
                dp_->error(u.loc, q.name + " already uses " + u.name + " (line " +
                                    std::to_string(prev->second.line) + "); a second `use` would "
                                    "double its where and require lines");
                continue;
            }
            used[&src] = u.loc;
            used_any_.insert(&src);
            resolve(src, depth + 1);
            if (src.chain + 1 > q.chain)
                q.chain = src.chain + 1;

            for (const QryProp& p : src.props)
            {
                QryProp copy = p;
                if (copy.from.empty())
                    copy.from = src.name;
                // Two used blocks with one property of two types: the last one
                // used to win silently (dilc review 2026-10-19).
                for (const QryProp& have : props)
                    if (have.name == copy.name && have.from != copy.from &&
                        (have.type.kind != copy.type.kind || have.type.en != copy.type.en))
                        dp_->error(u.loc, q.name + " uses " + have.from + " and " + copy.from +
                                              ", which both declare a property " + copy.name + ": " +
                                              (have.type.kind == QType::Enum ? have.type.en
                                                                             : std::string(qtype_name(have.type.kind))) +
                                              " in " + have.from + ", " +
                                              (copy.type.kind == QType::Enum ? copy.type.en
                                                                             : std::string(qtype_name(copy.type.kind))) +
                                              " in " + copy.from + "; declare it in " + q.name +
                                              " to say which");
                overlay_prop(props, copy);
            }
            for (const QryRequire& r : src.requires)
            {
                if (!taken.insert(line_key("r", r.loc)).second)
                    continue;
                QryRequire copy = r;
                if (copy.from.empty())
                    copy.from = src.name;
                reqs.push_back(copy);
            }
            for (const QryMap& m : src.maps)
            {
                if (!taken.insert(line_key("m", m.loc)).second)
                    continue;
                QryMap copy = m;
                if (copy.from.empty())
                    copy.from = src.name;
                maps.push_back(copy);
            }
            // A default of src's own group: carried only to a block of that
            // group (which has the same default anyway).
            const bool same_group = src.group == q.group;
            if (src.database.set && (!src.database_group_default || same_group))
            {
                database    = src.database;
                database_gd = src.database_group_default;
            }
            if (src.table.set && (!src.table_group_default || same_group))
            {
                table    = src.table;
                table_gd = src.table_group_default;
            }
            if (src.entity.set && (!src.entity_group_default || same_group))
            {
                entity          = src.entity;
                boxed           = src.entity_boxed;
                entity_gd       = src.entity_group_default;
                entity_from_use = !src.entity_group_default;
            }
            if (src.has_query)
            {
                sql       = src.sql_text;
                tmpl      = src.tmpl;
                has_query = true;
                if (src.sql_text.set)
                {
                    query_from     = src.query_from.empty() ? src.name : src.query_from;
                    query_from_loc = u.loc;
                }
            }
            if (src.returns.set)
            {
                returns         = src.returns;
                values_key      = src.values_key;
                values_type     = src.values_type;
                values_optional = src.values_optional;
            }
            if (src.unchecked && !unchecked)
            {
                unchecked     = true;
                unchecked_loc = src.unchecked_loc;
            }

            if (src.kind.set)
            {
                kind          = src.kind;
                kind_from     = src.kind_from.empty() ? src.name : src.kind_from;
                kind_from_loc = u.loc;
            }
            for (const QryClause& w : src.wheres)
            {
                if (!taken.insert(line_key("w", w.loc)).second)
                    continue;
                QryClause copy = w;
                if (copy.from.empty())
                    copy.from = src.name;
                wheres.push_back(copy);
            }
            for (const QryClause& s : src.sets)
            {
                if (!taken.insert(line_key("s", s.loc)).second)
                    continue;
                QryClause copy = s;
                if (copy.from.empty())
                    copy.from = src.name;
                sets.push_back(copy);
            }
            if (src.where_all)
            {
                where_all     = true;
                where_all_loc = src.where_all_loc;
            }
            if (src.order.set)
            {
                order      = src.order;
                order_tmpl = src.order_tmpl;
            }
            if (src.limit.set)    limit    = src.limit;
            if (src.offset.set)   offset   = src.offset;
            if (src.instance.set)
            {
                instance      = src.instance;
                instance_many = src.instance_many;
                instance_as   = src.instance_as;
            }
            if (src.returning.set)
            {
                returning      = src.returning;
                returning_cols = src.returning_cols;
            }
            if (src.conflict.set)
            {
                conflict      = src.conflict;
                conflict_cols = src.conflict_cols;
            }
            if (src.into_model.set)
            {
                into_model = src.into_model;
                model_key  = src.model_key;   // the key belongs to the model it was said with
            }
        }

        // The block's own, over everything reused. Two of its own properties
        // by one name is a mistake; one over a reused one is the point.
        std::set<std::string> own;
        for (const QryProp& p : q.props)
        {
            if (!own.insert(p.name).second)
                dp_->error(p.loc, "the property " + p.name + " is already declared in " + q.name);
            for (const QryProp& have : props)
                if (have.name == p.name && !have.from.empty() &&
                    (have.type.kind != p.type.kind || have.type.en != p.type.en))
                    overlaid_[&q][p.name] = have.from;
            overlay_prop(props, p);
        }
        for (const QryRequire& r : q.requires)
            reqs.push_back(r);
        q.props    = std::move(props);
        q.requires = std::move(reqs);
        for (const QryMap& m : q.maps)
            maps.push_back(m);
        q.maps = std::move(maps);
        if (!q.entity.set && entity.set)
        {
            q.entity.put(entity.v, entity.loc);
            q.entity_boxed         = boxed;
            q.entity_group_default = entity_gd && !entity_from_use;
        }

        if (!q.database.set && database.set)
            q.database_group_default = database_gd;
        if (!q.table.set && table.set)
            q.table_group_default = table_gd;
        q.database.inherit(database);
        q.table.inherit(table);
        if (!q.has_query && has_query)
        {
            q.sql_text  = sql;
            q.tmpl      = tmpl;
            q.has_query = true;
            if (q.sql_text.set)
            {
                q.query_from     = query_from;
                q.query_from_loc = query_from_loc;
            }
        }
        if (!q.returns.set && returns.set)
        {
            q.values_key      = values_key;
            q.values_type     = values_type;
            q.values_optional = values_optional;
        }
        q.returns.inherit(returns);
        if (!q.unchecked && unchecked)
        {
            q.unchecked     = true;
            q.unchecked_loc = unchecked_loc;
        }

        // The generated statement: what was reused, then the block's own lines.
        if (!q.kind.set && kind.set)
        {
            q.kind_from     = kind_from;
            q.kind_from_loc = kind_from_loc;
        }
        q.kind.inherit(kind);
        if (q.kind.set)
            q.has_query = true;
        for (const QryClause& w : q.wheres)
            wheres.push_back(w);
        q.wheres = std::move(wheres);
        for (const QryClause& s : q.sets)
            sets.push_back(s);
        q.sets = std::move(sets);
        if (where_all && !q.where_all)
        {
            q.where_all     = true;
            q.where_all_loc = where_all_loc;
        }
        if (!q.order.set && order.set)
        {
            q.order      = order;
            q.order_tmpl = order_tmpl;
        }
        q.limit.inherit(limit);
        q.offset.inherit(offset);
        if (!q.instance.set && instance.set)
        {
            q.instance      = instance;
            q.instance_many = instance_many;
            q.instance_as   = instance_as;
        }
        if (!q.returning.set && returning.set)
        {
            q.returning      = returning;
            q.returning_cols = returning_cols;
        }
        if (!q.conflict.set && conflict.set)
        {
            q.conflict      = conflict;
            q.conflict_cols = conflict_cols;
        }
        if (!q.into_model.set && into_model.set)
        {
            q.into_model = into_model;
            q.model_key  = model_key;
        }

        if (q.chain > kMaxUseDepth)
            dp_->error(q.loc, "a chain of `use` may be " + std::to_string(kMaxUseDepth) +
                                " deep at most, and " + q.name + "'s is " + std::to_string(q.chain));

        q.resolving = false;
        q.resolved  = true;
    }

    //-- a resolved block -----------------------------------------------------

    std::vector<std::string> enum_names() const
    {
        std::vector<std::string> v;
        for (const QryEnum& e : f_.enums)
            v.push_back(e.name);
        return v;
    }

    const QryEnum* find_enum(const std::string& name) const
    {
        for (const QryEnum& e : f_.enums)
            if (e.name == name)
                return &e;
        return nullptr;
    }

    void check_prop(const QryProp& p)
    {
        if (p.type.kind != QType::Enum)
            return;
        const QryEnum* e = find_enum(p.type.en);
        if (!e)
        {
            dp_->error(p.loc, "\"" + p.type.en + "\" is not a property type: int, real, bool, string, "
                            "list<...>, or an enum declared in this file" +
                                did_you_mean(p.type.en, enum_names()));
            return;
        }
        if (p.has_default)
        {
            bool ok = false;
            for (const QryEnumValue& v : e->values)
                ok = ok || v.name == p.def.text;
            if (!ok)
            {
                std::vector<std::string> names;
                for (const QryEnumValue& v : e->values)
                    names.push_back(v.name);
                dp_->error(p.loc, e->name + " has no value called " + p.def.text +
                                    did_you_mean(p.def.text, names));
            }
        }
    }

    // A condition: a bool, or a property that is optional.
    // The rule the expressions' own `and`/`or`/`? :` apply (qry_condition_ok),
    // in its wording: one rule, said one way.
    void expect_condition(const QExpr& e, const QScope& sc, const char* what)
    {
        const QTy t = qry_type_of(e, sc, dp_);
        if (t.k == QTy::Unknown)
            return;
        qry_condition_ok(e, t, dp_, what);
    }

    void check_bind(const QPiece& p, const QScope& sc)
    {
        // `{post.userId}`: a member of the row the query was given; its type is
        // the C++ compiler's to know.
        const size_t dot = p.text.find('.');
        if (dot != std::string::npos)
        {
            const std::string row = p.text.substr(0, dot);
            if (sc.instance.empty())
                // Not "give it instance:" alone -- on a hand-written `query:`
                // that advice runs into its own refusal (dilc review 2026-10-18).
                dp_->error(p.loc, "{" + p.text + "} binds a member of a row, and this query takes "
                                "none; rows come from `instance: " + row + "` on a generated "
                                "statement (`kind:` with an `entity:`) -- a hand-written `query:` "
                                "binds properties");
            else if (row != sc.instance)
                dp_->error(p.loc, "{" + p.text + "}: the row is called " + sc.instance + " here");
            else if (!p.as.empty() && p.as != "text")
                // The emitter binds a member by its C++ type and honours only
                // `:text`; any other suffix was accepted and ignored
                // (dilc review 2026-10-18).
                dp_->error(p.loc, "{" + p.text + ":" + p.as + "}: a row's member binds as its own "
                                "type (`:text` alone forces text); drop the suffix");
            return;
        }
        const QryProp* prop = nullptr;
        for (const QryProp& x : *sc.props)
            if (x.name == p.text)
                prop = &x;
        if (!prop)
        {
            std::vector<std::string> names;
            for (const QryProp& x : *sc.props)
                names.push_back(x.name);
            dp_->error(p.loc, "{" + p.text + "} binds a property, and there is none called " + p.text +
                                did_you_mean(p.text, names));
            return;
        }
        if (p.as.empty())
            return;
        const QType k = prop->type.kind;
        if (p.as == "int" && !(k == QType::Int || k == QType::Bool || k == QType::Enum))
            dp_->error(p.loc, "{" + p.text + ":int}: " + p.text + " is " + qry_a(qtype_name(k)) +
                                (k == QType::String ? ", which binds as text"
                                                    : ", which does not bind as an int"));
        else if (p.as == "text" &&
                 !(k == QType::String || k == QType::Enum || k == QType::Int || k == QType::Real))
            dp_->error(p.loc, "{" + p.text + ":text}: " + p.text + " is " + qry_a(qtype_name(k)) +
                                ", which does not bind as text");
    }

    // The places a hole writes text from: the branches of `? :`, the operands
    // of `+`, and a literal on its own -- never a condition.
    void check_writes(const QExpr& e, const QScope& sc)
    {
        switch (e.kind)
        {
        case QExprKind::Str:
            if (!e.frag_error.empty())
                dp_->error(e.frag_error_loc, e.frag_error);
            else
                for (const QPiece& p : e.frag)
                    if (p.kind == QPiece::Bind)
                        check_bind(p, sc);
            break;
        case QExprKind::Ternary:
            check_writes(*e.b2, sc);
            check_writes(*e.c, sc);
            break;
        case QExprKind::Binary:
            if (e.text == "+")
            {
                check_writes(*e.a, sc);
                check_writes(*e.b2, sc);
            }
            break;
        default:
            break;
        }
    }

    // The properties a condition says are set when it is `yes` (true) or not.
    static void set_when(const QExpr& c, const QScope& sc, bool yes, std::set<std::string>& out)
    {
        auto optional_prop = [&](const QExpr& x) {
            if (x.kind != QExprKind::Name || !sc.props)
                return false;
            for (const QryProp& p : *sc.props)
                if (p.name == x.text)
                    return p.omit;
            return false;
        };
        if (c.kind == QExprKind::Name && optional_prop(c))
        {
            if (yes)
                out.insert(c.text);
            return;
        }
        if (c.kind == QExprKind::Unary && c.text == "!" && c.a)
        {
            set_when(*c.a, sc, !yes, out);
            return;
        }
        if (c.kind == QExprKind::Binary && (c.text == "!=" || c.text == "==") && c.a && c.b2)
        {
            const QExpr* other = c.a->kind == QExprKind::Null ? c.b2.get() : c.b2->kind == QExprKind::Null ? c.a.get() : nullptr;
            if (other && optional_prop(*other) && (yes == (c.text == "!=")))
                out.insert(other->text);
            return;
        }
        if (c.kind == QExprKind::Binary && c.a && c.b2 && ((c.text == "&&" && yes) || (c.text == "||" && !yes)))
        {
            set_when(*c.a, sc, yes, out);
            set_when(*c.b2, sc, yes, out);
        }
    }

    // An optional property (`: null`) whose value a hole writes, where nothing
    // says it is set: unset, it wrote the value numbered 0, "" or 0 (dilc review
    // 2026-10-19, user's decision). Allowed under a `? :` that asks.
    void check_unset(const QExpr& e, const QScope& sc, const std::set<std::string>& set)
    {
        switch (e.kind)
        {
        case QExprKind::Name:
            if (sc.props)
                for (const QryProp& p : *sc.props)
                    if (p.name == e.text && p.omit && !set.count(p.name))
                    {
                        const QryEnum* en = nullptr;
                        if (p.type.kind == QType::Enum && sc.enums)
                            for (const QryEnum& x : *sc.enums)
                                if (x.name == p.type.en)
                                    en = &x;
                        const std::string other =
                            en && !en->values.empty() ? en->name + "." + en->values[0].name
                            : p.type.kind == QType::String ? std::string("'...'")
                                                           : std::string("0");
                        dp_->error(e.loc, "`" + p.name + "` may be unset (`: null`), and a {{ }} writes its "
                                              "value -- unset, that is " +
                                              (p.type.kind == QType::Enum ? "the enum's value numbered 0"
                                               : p.type.kind == QType::String ? "an empty text" : "0") +
                                              ". Say what an unset one writes: `" + p.name + " != null ? " +
                                              p.name + " : " + other + "`");
                    }
            break;
        case QExprKind::Ternary:
        {
            std::set<std::string> yes = set, no = set;
            set_when(*e.a, sc, true, yes);
            set_when(*e.a, sc, false, no);
            check_unset(*e.b2, sc, yes);
            check_unset(*e.c, sc, no);
            break;
        }
        case QExprKind::Binary:
            if (e.text == "&&" || e.text == "||" || e.text == "==" || e.text == "!=" || e.text == "<" ||
                e.text == "<=" || e.text == ">" || e.text == ">=")
                break;   // a condition: its own `null` rules apply
            check_unset(*e.a, sc, set);
            check_unset(*e.b2, sc, set);
            break;
        case QExprKind::Unary:
            if (e.text == "-")
                check_unset(*e.a, sc, set);
            break;
        default:
            break;
        }
    }

    void resolve_database(QryQuery& q)
    {
        std::vector<const QryDatabase*> visible;
        for (const QryDatabase& db : f_.databases)
            visible.push_back(&db);
        for (const std::shared_ptr<QryFile>& c : opt_.context)
            for (const QryDatabase& db : c->databases)
                visible.push_back(&db);

        if (q.database.set)
        {
            for (const QryDatabase* db : visible)
                if (db->has_id && db->id == q.database.v)
                {
                    q.db = db;
                    return;
                }
            std::vector<std::string> names;
            for (const QryDatabase* db : visible)
                names.push_back(db->id);
            dp_->error(q.database.loc, "there is no Database called " + q.database.v +
                                         did_you_mean(q.database.v, names));
            return;
        }
        if (visible.size() == 1)
        {
            q.db = visible[0];
            return;
        }
        if (visible.empty())
        {
            dp_->error(q.loc, q.name + " runs against no Database: none is declared in this file or "
                                     "in the .qry files it is compiled with (`--with`)");
            return;
        }
        std::string names;
        for (const QryDatabase* db : visible)
            names += (names.empty() ? "" : ", ") + db->id;
        dp_->error(q.loc, q.name + " does not say which Database it runs against, and there are " +
                            std::to_string(visible.size()) + " (" + names +
                            "): say `database: <id>`, here or on its group");
    }

    //-- a generated statement ------------------------------------------------

    static bool reserved_run_name(const std::string& s)
    {
        static const char* const kNames[] = { "db", "r", "clk", "a", "run", "st", "e", "q", "cols",
                                              "batch", "back", "i", "Q", "table", "and", "or", "not",
                                              "true", "false", "null", "this" };
        for (const char* n : kNames)
            if (s == n)
                return true;
        return false;
    }

    // What `kind:` and its lines may say together. Table-dependent checks (does
    // a key exist, is there a column of that name) are the checker's.
    void check_generated(QryQuery& q, const QScope& sc)
    {
        auto stray = [&](Loc loc, const char* what) {
            dp_->error(loc, std::string("`") + what + "` belongs to a generated statement -- one that "
                              "says `kind:` -- and " + q.name + " writes its own SQL with `query:`");
        };

        if (!q.kind.set)
        {
            if (!q.wheres.empty())  stray(q.wheres[0].loc, "where");
            if (!q.sets.empty())    stray(q.sets[0].loc, "set");
            if (q.where_all)        stray(q.where_all_loc, "where all");
            if (q.order.set)        stray(q.order.loc, "order:");
            if (q.limit.set)        stray(q.limit.loc, "limit:");
            if (q.offset.set)       stray(q.offset.loc, "offset:");
            if (q.instance.set)     stray(q.instance.loc, q.instance_many ? "instances:" : "instance:");
            if (q.conflict.set)     stray(q.conflict.loc, "conflict:");
            if (q.returning.set)    stray(q.returning.loc, "returning");
            return;
        }

        const QKind kind = (QKind)q.kind.v;
        const std::string what = std::string("a generated ") + qkind_name(kind);
        auto no = [&](Loc loc, const char* word, const char* why) {
            dp_->error(loc, what + " takes no `" + word + "`: " + why);
        };

        if (q.sql_text.set)
        {
            // Either one may have come with a `use`: say which, at the `use`.
            std::string came;
            Loc         at = q.kind.loc;
            if (!q.kind_from.empty())
            {
                came += "; `kind:` came with `use " + q.kind_from + "` (line " +
                        std::to_string(q.kind_from_loc.line) + ")";
                at = q.kind_from_loc;
            }
            if (!q.query_from.empty())
            {
                came += "; `query:` came with `use " + q.query_from + "` (line " +
                        std::to_string(q.query_from_loc.line) + ")";
                if (q.kind_from.empty())
                    at = q.query_from_loc;
            }
            dp_->error(at, q.name + " says both `kind:` and `query:`: `kind:` has dilc write the "
                                    "statement, `query:` is one you wrote" + came);
        }
        if (!q.table.set)
            dp_->error(q.kind.loc, what + " needs a `table:`, here or on its group");

        const bool frag = !q.wheres.empty() || !q.sets.empty() || q.where_all || q.order.set ||
                          q.limit.set || q.offset.set;

        switch (kind)
        {
        case QKind::Select:
            if (!q.sets.empty())  no(q.sets[0].loc, "set", "that is an update's");
            if (q.where_all)      no(q.where_all_loc, "where all", "a select with no `where` reads every row already");
            // A select may take one row, whose members its `where` lines read
            // (`{post.userId}`): rows like it.
            if (q.instance.set && q.instance_many)
                no(q.instance.loc, "instances:", "it reads rows like one row it is given: `instance:`");
            if (q.returning.set)  no(q.returning.loc, "returning", "a select returns its own columns");
            if (q.conflict.set)   no(q.conflict.loc, "conflict:", "that is an upsert's");
            break;
        case QKind::Insert:
        case QKind::Upsert:
            if (!q.wheres.empty()) no(q.wheres[0].loc, "where", "it is written from the table's columns");
            if (!q.sets.empty())   no(q.sets[0].loc, "set", "it is written from the table's columns");
            if (q.where_all)       no(q.where_all_loc, "where all", "it is written from the table's columns");
            if (q.order.set)       no(q.order.loc, "order:", "there are no rows to order");
            if (q.limit.set)       no(q.limit.loc, "limit:", "there are no rows to limit");
            if (q.offset.set)      no(q.offset.loc, "offset:", "there are no rows to skip");
            if (kind == QKind::Insert && q.conflict.set)
                no(q.conflict.loc, "conflict:", "that is an upsert's: say `kind: upsert`");
            break;
        case QKind::Update:
        case QKind::Delete:
            if (q.conflict.set)    no(q.conflict.loc, "conflict:", "that is an upsert's");
            if (q.offset.set)      no(q.offset.loc, "offset:", "that is a select's");
            if (kind == QKind::Delete && !q.sets.empty())
                no(q.sets[0].loc, "set", "that is an update's");
            if (q.order.set && !q.limit.set)
                no(q.order.loc, "order:", "without a `limit:` it changes nothing about which rows");
            if (frag)
            {
                if (kind == QKind::Update && q.sets.empty())
                    dp_->error(q.kind.loc, what + " written with `where` or `limit:` needs its `set` "
                                                 "lines, which say what to change");
                // With an instance and no `where`, the key finds the row.
                if (q.wheres.empty() && !q.where_all && !q.instance.set)
                    dp_->error(q.kind.loc, what + " with no `where` " +
                                             (kind == QKind::Update ? "changes" : "deletes") +
                                             " every row; say `where all` if that is meant");
                if (q.where_all && !q.wheres.empty())
                    dp_->error(q.where_all_loc, "`where all` says there is no condition, and this block "
                                              "also has `where` lines");
            }
            break;
        }

        // Rows go into a model, which fills from selects only -- a write with
        // `returning` does hand rows back, but to C++, not a model (the old
        // reason "it returns no rows" predated `returning`; dilc review
        // 2026-10-18).
        if (kind != QKind::Select && q.into_model.set)
            no(q.into_model.loc, "into model",
               q.returning.set ? "a model fills from a select; `returning` rows go to C++"
                               : "it returns no rows");

        // What it returns.
        if (kind == QKind::Select)
        {
            if (!q.returns.set)
                q.returns.put((int)QReturns::List, q.kind.loc);
            else
            {
                const QReturns r = (QReturns)q.returns.v;
                if (!(qreturns_is_rows(r) || r == QReturns::Exists))
                    dp_->error(q.returns.loc, "a generated select returns rows: `returns: list`, `one` "
                                            "or `exists`, not `" + qreturns_text(q) + "`");
            }
        }
        else if (q.returning.set)
        {
            // `returning`: the columns come back as rows, a list unless it says one.
            if (!q.returns.set)
                q.returns.put((int)QReturns::List, q.returning.loc);
            else if (!qreturns_is_rows((QReturns)q.returns.v))
                dp_->error(q.returns.loc, what + " with `returning` returns rows: `returns: list` or `one`");
            if (q.instance.set && q.instance_many)
                dp_->error(q.returning.loc, "`returning` hands back the row a statement wrote, one at a "
                                          "time: with `instances:` there is a batch; use `instance:`");
            if (qry_sqlite_is_android())
                dp_->error(q.returning.loc, "`returning` needs SQLite 3.35, and an app built `SQLITE system` "
                                          "may meet Android 9's 3.22");
        }
        else if (q.returns.set)
        {
            const QReturns r = (QReturns)q.returns.v;
            if (r != QReturns::None && r != QReturns::Changes)
                dp_->error(q.returns.loc, what + " returns no rows, so not `" + qreturns_text(q) +
                                            "`: `returns:` is `changes` (or leave it out)");
        }

        // The instance.
        if (q.instance.set)
        {
            const std::string kw = q.instance_many ? "instances:" : "instance:";
            if (reserved_run_name(q.instance.v))
                dp_->error(q.instance.loc, "`" + q.instance.v + "` cannot name the row: the generated "
                                         "run() uses it itself");
            for (const QryProp& p : q.props)
            {
                if (p.name == q.instance.v || p.name == q.row_name())
                    dp_->error(q.instance.loc, "`" + p.name + "` is a property of " + q.name +
                                                 " too; the row and the property need two names");
                // run()'s parameter would hide the member that holds the
                // property, `name_` (dilc review 2026-10-19).
                if (p.name + "_" == q.instance.v || p.name + "_" == q.row_name())
                    dp_->error(q.instance.loc, "`" + p.name + "_` cannot name the row: the generated class "
                                                 "holds the property " + p.name + " in a member of that name");
            }
            if (q.instance_as.set && reserved_run_name(q.instance_as.v))
                dp_->error(q.instance_as.loc, "`" + q.instance_as.v + "` cannot name the row: the "
                                            "generated run() uses it itself");
            if (!q.entity.set)
                dp_->error(q.instance.loc, "`" + kw + "` takes an object of the app's own class, and this "
                                         "query names none: add `entity: native \"app::Post\"`");
            // `where`, `set`, `order:` and `limit:` beside an instance read its
            // members as binds, `{post.userId}`.
            (void)frag;
        }
        else if (q.entity.set && !q.entity_group_default && kind != QKind::Select && !q.returning.set)
            dp_->error(q.entity.loc, "`entity:` says what an `instance:` is, or what rows go into, and " +
                                       what + " with no `instance:` returns no rows; give it an "
                                       "`instance:` or take the `entity:` out");

        // limit and offset that name a property.
        for (const QOpt<QryLimit>* l : { &q.limit, &q.offset })
        {
            if (!l->set || !l->v.is_prop)
                continue;
            const char* kw = l == &q.limit ? "limit" : "offset";
            const QryProp* p = nullptr;
            for (const QryProp& x : q.props)
                if (x.name == l->v.prop)
                    p = &x;
            if (!p)
            {
                std::vector<std::string> names;
                for (const QryProp& x : q.props)
                    names.push_back(x.name);
                dp_->error(l->loc, std::string("`") + kw + ": " + l->v.prop + "` names a property, and "
                                     "there is none called " + l->v.prop + did_you_mean(l->v.prop, names));
            }
            else if (p->type.kind != QType::Int)
                dp_->error(l->loc, std::string("`") + kw + ": " + l->v.prop + "`: " + l->v.prop + " is " +
                                     qry_a(qtype_name(p->type.kind)) + " property, and " + qry_a(kw) +
                                     " is an int");
        }

        for (const QryClause& w : q.wheres)
            if (w.when)
                expect_condition(*w.when, sc, "a `when`");
    }

    void check_query(QryQuery& q)
    {
        QScope sc;
        sc.props     = &q.props;
        sc.enums     = &f_.enums;
        sc.has_table = q.table.set;
        sc.table     = q.table.v;
        sc.instance  = q.instance.set && q.kind.set ? q.row_name() : "";

        for (const QryProp& p : q.props)
            check_prop(p);
        for (const QryRequire& r : q.requires)
        {
            const size_t before = dp_->items().size();
            expect_condition(*r.cond, sc, "a `require`");
            // A reused `require` that no longer types: the block declared one
            // of its properties again with another type. Say so.
            auto ov = overlaid_.find(&q);
            if (dp_->items().size() != before && !r.from.empty() && ov != overlaid_.end())
                for (const auto& kv : ov->second)
                    dp_->error(r.loc, "(this `require` came with `use " + r.from + "`; " + q.name +
                                          " declares the property " + kv.first + " again, with another type "
                                          "than " + kv.second + "'s)");
        }

        // A block with no query is a fragment: what other blocks `use`. It has
        // no class, no id and no database.
        if (!q.has_query)
            return;

        resolve_database(q);
        if (q.table.set && q.table.v.empty())
            dp_->error(q.table.loc, "`table:` names a table");
        check_generated(q, sc);
        if (q.kind.set)
            return;   // its template is written by the checker, which has the schema
        if (q.tmpl.empty())
        {
            if (q.sql_text.set && q.sql_text.v.empty())
                dp_->error(q.sql_text.loc, "the query is empty");
            return;   // the parser said why it did not read
        }

        check_template(q, sc);
    }

    //-- a query's template ---------------------------------------------------

    void check_template(QryQuery& q, const QScope& sc)
    {
        // Walk the template.
        const size_t errors_before = dp_->items().size();
        int          holes         = 0;
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind == QPiece::Bind)
                check_bind(p, sc);
            else if (p.kind == QPiece::Hole)
            {
                ++holes;
                if (qry_reads_instance(*p.expr, sc))
                {
                    dp_->error(p.loc, "a {{ }} cannot read a member of the instance: each row would "
                                    "write different text, and a batch runs one statement");
                    continue;
                }
                const QTy t = qry_type_of(*p.expr, sc, dp_);
                if (t.k == QTy::Unknown)
                    continue;
                if (t.k == QTy::Null || t.k == QTy::IntList || t.k == QTy::RealList ||
                    t.k == QTy::StringList)
                {
                    dp_->error(p.loc, "a {{ }} writes text into the statement, and `" +
                                        qry_expr_text(*p.expr) + "` is not text");
                    continue;
                }
                if (t.k == QTy::Bool)
                {
                    dp_->error(p.loc, "a {{ }} writes text into the statement, and `" +
                                        qry_expr_text(*p.expr) + "` is a bool: write a `? :` that "
                                        "says which text");
                    continue;
                }
                check_writes(*p.expr, sc);
                check_unset(*p.expr, sc, std::set<std::string>());
            }
        }
        q.checked.hole_count = holes;

        if (dp_->items().size() != errors_before)
            return;

        // What the holes can come to.
        size_t variants = 1;
        std::vector<std::pair<Loc, size_t>> per_hole;
        std::string why_free;
        bool        free_hole = false;
        for (const QPiece& p : q.tmpl)
        {
            if (p.kind != QPiece::Hole)
                continue;
            std::vector<QAlt> alts;
            std::string       why;
            if (!qry_hole_alts(*p.expr, sc, alts, why))
            {
                if (!free_hole)
                    why_free = "the {{ }} on line " + std::to_string(p.loc.line) + ": " + why;
                free_hole = true;
                continue;
            }
            per_hole.push_back({ p.loc, alts.size() });
            variants = std::min<size_t>(variants * std::max<size_t>(alts.size(), 1), 1u << 20);
        }
        q.checked.free_hole = free_hole;
        q.checked.why_free  = why_free;

        if (q.unchecked)
            return;
        if (free_hole)
        {
            dp_->warn(q.loc, q.name + " is not checked against the schema: " + why_free +
                               "; write `unchecked` in the block to say that is meant");
            return;
        }
        if (variants > (size_t)kMaxVariants)
        {
            std::string which;
            for (const auto& h : per_hole)
                if (h.second > 1)
                    which += (which.empty() ? "" : ", ") + std::string("line ") + std::to_string(h.first.line) +
                             " (" + std::to_string(h.second) + ")";
            dp_->error(q.loc, q.name + " can be written " + std::to_string(variants) +
                                " ways, and the build checks each; the most it will is " +
                                std::to_string(kMaxVariants) + ". The holes that make it grow: " +
                                which + ". Say `unchecked` to skip the check");
        }
    }

    //-- ids ------------------------------------------------------------------

    void check_ids()
    {
        struct Owner
        {
            std::string what;
            Loc         loc;
        };
        std::map<std::string, Owner> ids;

        for (size_t i = 0; i < opt_.context.size(); ++i)
            for (const QryQuery& q : opt_.context[i]->queries)
            {
                if (!q.has_query)
                    continue;
                const std::string id = q.id.set ? q.id.v : qry_infer_id(q.name);
                ids[id] = { std::string(i < opt_.context_names.size() ? opt_.context_names[i] : "?") + ": " +
                                (q.group.empty() ? q.name : q.group + "." + q.name),
                            q.loc };
            }

        for (QryQuery& q : f_.queries)
        {
            if (!q.has_query)
                continue;
            const std::string label = q.group.empty() ? q.name : q.group + "." + q.name;

            q.final_id = q.id.set ? q.id.v : qry_infer_id(q.name);
            if (q.final_id.empty() || q.final_id.find_first_of(" \t\n\"\\") != std::string::npos)
            {
                dp_->error(q.id.set ? q.id.loc : q.loc, "an id is a name, without spaces or quotes");
                continue;
            }

            auto other = ids.find(q.final_id);
            if (other != ids.end())
            {
                dp_->error(q.id.set ? q.id.loc : q.loc,
                         "the id \"" + q.final_id + "\" of " + label + " is also the id of " +
                             other->second.what + " (line " + std::to_string(other->second.loc.line) +
                             ")" +
                             (q.id.set ? std::string()
                                       : "; it was inferred from the block's name, and an "
                                         "explicit `id:` on either one settles it"));
                continue;
            }
            ids[q.final_id] = { opt_.file + ": " + label, q.loc };
        }
    }

public:
    // For a template written after the sema: the same walk, on a Sema that has
    // no file of its own to resolve.
    void template_of(QryQuery& q)
    {
        QScope sc;
        sc.props     = &q.props;
        sc.enums     = &f_.enums;
        sc.has_table = q.table.set;
        sc.table     = q.table.v;
        sc.instance  = q.instance.set && q.kind.set ? q.row_name() : "";
        check_template(q, sc);
    }

private:
    QryFile&                                                  f_;
    Diags&                                                    out_;
    Diags*                                                    dp_ = &out_;   // where diagnostics go now
    const QrySemaOptions&                                     opt_;
    std::map<std::string, std::pair<std::string, Loc>>        ns_;
    std::map<std::string, std::vector<QryQuery*>>             by_name_;
    std::set<const QryQuery*>                                 used_any_;   // a block some `use` names
    // Per block: the properties it declares again with another type than the
    // block it `use`s -> that block's name.
    std::map<const QryQuery*, std::map<std::string, std::string>> overlaid_;
};

} // namespace

void qry_check_template(QryQuery& q, const QryFile& f, Diags& d)
{
    static const QrySemaOptions kNone;
    Sema                        s(const_cast<QryFile&>(f), d, kNone);
    s.template_of(q);
}

std::string qry_infer_id(const std::string& name)
{
    return infer_id(name);
}

bool qry_analyze(QryFile& f, Diags& d, const QrySemaOptions& opt)
{
    Sema s(f, d, opt);
    return s.run();
}

} // namespace dilc
