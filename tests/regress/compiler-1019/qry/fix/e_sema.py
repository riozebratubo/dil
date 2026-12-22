EDITS = [
# -- includes, helpers
(r'''#include "dil_qry_ast.h"
#include "dil_infer_id.h"
''', r'''#include "dil_qry_ast.h"
#include "dil_cxx_names.h"
#include "dil_infer_id.h"
'''),
(r'''bool ident_char(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

bool is_identifier(const std::string& s)
{
    if (s.empty() || (s[0] >= '0' && s[0] <= '9'))
        return false;
    for (char c : s)
        if (!ident_char(c))
            return false;
    return true;
}''', r'''bool is_identifier(const std::string& s)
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
    if (::dil::cxx::is_keyword(n))
        return "it is a C++ keyword";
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
}'''),
# -- enum names and values
(r'''            if (!is_identifier(e.name))
            {
                dp_->error(e.loc, "\"" + e.name + "\" is a C++ enum's name, so it has to be an identifier");
                continue;
            }''', r'''            if (!is_identifier(e.name))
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
                if (::dil::cxx::is_keyword(v.name))
                    dp_->error(v.loc, "\"" + v.name + "\" cannot be a value of enum " + e.name +
                                          ": it is a C++ keyword, and the value is an enumerator of "
                                          "the C++ enum; rename it");'''),
# -- Database ids
(r'''            else if (!is_identifier(db.id))
                dp_->error(db.id_loc, "\"" + db.id + "\" is a C++ namespace's name, so a Database's "
                                    "id has to be an identifier");''', r'''            else if (!is_identifier(db.id))
                dp_->error(db.id_loc, "\"" + db.id + "\" is a C++ namespace's name, so a Database's "
                                    "id has to be an identifier");
            else if (!cxx_name_problem(db.id, false).empty())
                dp_->error(db.id_loc, "\"" + db.id + "\" cannot be a Database's id, which names a C++ "
                                      "namespace: " + cxx_name_problem(db.id, false));'''),
# -- groups and blocks
(r'''            if (!is_identifier(g.name))
                dp_->error(g.loc, "\"" + g.name + "\" is a C++ namespace's name, so a group has to be "
                                "an identifier");''', r'''            if (!is_identifier(g.name))
                dp_->error(g.loc, "\"" + g.name + "\" is a C++ namespace's name, so a group has to be "
                                "an identifier");
            else if (!cxx_name_problem(g.name, false).empty())
                dp_->error(g.loc, "\"" + g.name + "\" cannot name a group, which is a C++ namespace: " +
                                      cxx_name_problem(g.name, false));'''),
(r'''            if (!is_identifier(q.name))
                dp_->error(q.loc, "\"" + q.name + "\" is a C++ class name, so it has to be an identifier");''',
 r'''            if (!is_identifier(q.name))
                dp_->error(q.loc, "\"" + q.name + "\" is a C++ class name, so it has to be an identifier");
            else if (!cxx_name_problem(q.name, true).empty())
                dp_->error(q.loc, "\"" + q.name + "\" cannot name a block, which is a C++ class: " +
                                      cxx_name_problem(q.name, true) + "; rename the block");'''),
# -- run(): a block's diagnostics once each; unused fragments
(r'''        for (QryQuery& q : f_.queries)
            resolve(q, 0);
        for (QryQuery& q : f_.queries)
            check_query(q);
        check_ids();
        return !dp_->failed();''', r'''        for (QryQuery& q : f_.queries)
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
        return !dp_->failed();'''),
# -- resolve: group defaults remembered as defaults
(r'''        if (const QryGroup* g = find_group(q.group))
        {
            database = g->database;
            table    = g->table;
            entity   = g->entity;
            boxed    = g->entity_boxed;
        }''', r'''        // A group's defaults, remembered as defaults: `use G.P` from outside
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
        };'''),
(r'''            used[&src] = u.loc;
            resolve(src, depth + 1);
            if (src.chain + 1 > q.chain)
                q.chain = src.chain + 1;

            for (const QryProp& p : src.props)
            {
                QryProp copy = p;
                if (copy.from.empty())
                    copy.from = src.name;
                overlay_prop(props, copy);
            }
            for (const QryRequire& r : src.requires)
            {
                QryRequire copy = r;
                if (copy.from.empty())
                    copy.from = src.name;
                reqs.push_back(copy);
            }
            for (const QryMap& m : src.maps)
            {
                QryMap copy = m;
                if (copy.from.empty())
                    copy.from = src.name;
                maps.push_back(copy);
            }
            if (src.database.set) database = src.database;
            if (src.table.set)    table    = src.table;
            if (src.entity.set)
            {
                entity          = src.entity;
                boxed           = src.entity_boxed;
                entity_from_use = true;
            }
            if (src.has_query)
            {
                sql       = src.sql_text;
                tmpl      = src.tmpl;
                has_query = true;
            }''', r'''            used[&src] = u.loc;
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
            }'''),
(r'''            if (src.kind.set)
                kind = src.kind;
            for (const QryClause& w : src.wheres)
            {
                QryClause copy = w;
                if (copy.from.empty())
                    copy.from = src.name;
                wheres.push_back(copy);
            }
            for (const QryClause& s : src.sets)
            {
                QryClause copy = s;
                if (copy.from.empty())
                    copy.from = src.name;
                sets.push_back(copy);
            }''', r'''            if (src.kind.set)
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
            }'''),
(r'''        std::set<std::string> own;
        for (const QryProp& p : q.props)
        {
            if (!own.insert(p.name).second)
                dp_->error(p.loc, "the property " + p.name + " is already declared in " + q.name);
            overlay_prop(props, p);
        }''', r'''        std::set<std::string> own;
        for (const QryProp& p : q.props)
        {
            if (!own.insert(p.name).second)
                dp_->error(p.loc, "the property " + p.name + " is already declared in " + q.name);
            for (const QryProp& have : props)
                if (have.name == p.name && !have.from.empty() &&
                    (have.type.kind != p.type.kind || have.type.en != p.type.en))
                    overlaid_[&q][p.name] = have.from;
            overlay_prop(props, p);
        }'''),
(r'''        if (!q.entity.set && entity.set)
        {
            q.entity.put(entity.v, entity.loc);
            q.entity_boxed         = boxed;
            q.entity_group_default = !entity_from_use;
        }

        q.database.inherit(database);
        q.table.inherit(table);
        if (!q.has_query && has_query)
        {
            q.sql_text  = sql;
            q.tmpl      = tmpl;
            q.has_query = true;
        }''', r'''        if (!q.entity.set && entity.set)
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
        }'''),
(r'''        // The generated statement: what was reused, then the block's own lines.
        q.kind.inherit(kind);''', r'''        // The generated statement: what was reused, then the block's own lines.
        if (!q.kind.set && kind.set)
        {
            q.kind_from     = kind_from;
            q.kind_from_loc = kind_from_loc;
        }
        q.kind.inherit(kind);'''),
# -- check_generated: kind + query names where each came from
(r'''        if (q.sql_text.set)
            dp_->error(q.kind.loc, q.name + " says both `kind:` and `query:`: `kind:` has dilc write the "
                                          "statement, `query:` is one you wrote");''', r'''        if (q.sql_text.set)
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
        }'''),
# -- instance shadowing a member
(r'''            for (const QryProp& p : q.props)
                if (p.name == q.instance.v || p.name == q.row_name())
                    dp_->error(q.instance.loc, "`" + p.name + "` is a property of " + q.name +
                                                 " too; the row and the property need two names");''', r'''            for (const QryProp& p : q.props)
            {
                if (p.name == q.instance.v || p.name == q.row_name())
                    dp_->error(q.instance.loc, "`" + p.name + "` is a property of " + q.name +
                                                 " too; the row and the property need two names");
                // run()'s parameter would hide the member that holds the
                // property, `name_` (dilc review 2026-10-19).
                if (p.name + "_" == q.instance.v || p.name + "_" == q.row_name())
                    dp_->error(q.instance.loc, "`" + p.name + "_` cannot name the row: the generated class "
                                                 "holds the property " + p.name + " in a member of that name");
            }'''),
# -- the condition rule: one wording
(r'''    void expect_condition(const QExpr& e, const QScope& sc, const char* what)
    {
        const QTy t = qry_type_of(e, sc, dp_);
        if (t.k == QTy::Unknown)
            return;
        if (t.k == QTy::Bool || t.k == QTy::Native || (e.kind == QExprKind::Name && t.optional))
            return;
        dp_->error(e.loc, std::string(what) + " needs a bool, and `" + qry_expr_text(e) +
                            "` is not one" +
                            (e.kind == QExprKind::Name
                                 ? "; compare it with something (`" + e.text + " != null` asks whether an optional property is set)"
                                 : ""));
    }''', r'''    // The rule the expressions' own `and`/`or`/`? :` apply (qry_condition_ok),
    // in its wording: one rule, said one way.
    void expect_condition(const QExpr& e, const QScope& sc, const char* what)
    {
        const QTy t = qry_type_of(e, sc, dp_);
        if (t.k == QTy::Unknown)
            return;
        qry_condition_ok(e, t, dp_, what);
    }'''),
# -- the require of a used block that stops typing after an overlay
(r'''        for (const QryProp& p : q.props)
            check_prop(p);
        for (const QryRequire& r : q.requires)
            expect_condition(*r.cond, sc, "a `require`");''', r'''        for (const QryProp& p : q.props)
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
        }'''),
# -- holes: arithmetic is fine (the emitter writes its value); an optional
#    property alone is not
(r'''                if (t.k == QTy::Bool)
                {
                    dp_->error(p.loc, "a {{ }} writes text into the statement, and `" +
                                        qry_expr_text(*p.expr) + "` is a bool: write a `? :` that "
                                        "says which text");
                    continue;
                }
                check_writes(*p.expr, sc);''', r'''                if (t.k == QTy::Bool)
                {
                    dp_->error(p.loc, "a {{ }} writes text into the statement, and `" +
                                        qry_expr_text(*p.expr) + "` is a bool: write a `? :` that "
                                        "says which text");
                    continue;
                }
                check_writes(*p.expr, sc);
                check_unset(*p.expr, sc, std::set<std::string>());'''),
(r'''    void resolve_database(QryQuery& q)
    {''', r'''    // The properties a condition says are set when it is `yes` (true) or not.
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
                        dp_->error(e.loc, "`" + p.name + "` may be unset (`: null`), and a {{ }} writes its "
                                              "value -- unset, that is " +
                                              (p.type.kind == QType::Enum ? "the enum's value numbered 0"
                                               : p.type.kind == QType::String ? "an empty text" : "0") +
                                              ". Say what an unset one writes: `" + p.name + " != null ? " +
                                              p.name + " : '...'`");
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
    {'''),
(r'''    std::map<std::string, std::vector<QryQuery*>>             by_name_;''', r'''    std::map<std::string, std::vector<QryQuery*>>             by_name_;
    std::set<const QryQuery*>                                 used_any_;   // a block some `use` names
    // Per block: the properties it declares again with another type than the
    // block it `use`s -> that block's name.
    std::map<const QryQuery*, std::map<std::string, std::string>> overlaid_;'''),
]
