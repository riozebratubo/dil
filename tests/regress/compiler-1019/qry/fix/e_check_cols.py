EDITS = [
# -- INDEXED BY / NOT INDEXED are not aliases
(r'''                                                     "EXCEPT", "INTERSECT", "RETURNING", "DEFAULT",
                                                     "OFFSET" };''', r'''                                                     "EXCEPT", "INTERSECT", "RETURNING", "DEFAULT",
                                                     "OFFSET", "INDEXED", "NOT" };'''),
# -- F6: a described table's nullability from its source
(r'''        for (const QryTable& t : q.db->tables)
            if (upper_of(t.name) == upper_of(table))
                for (const QryColumn& c : t.columns)
                    if (upper_of(c.name) == upper_of(column))
                    {
                        type     = c.type;
                        nullable = c.null;
                        return true;
                    }''', r'''        for (const QryTable& t : q.db->tables)
            if (upper_of(t.name) == upper_of(table))
                for (const QryColumn& c : t.columns)
                    if (upper_of(c.name) == upper_of(column))
                    {
                        type     = c.type;
                        nullable = c.null;
                        // With a source, `null` is read from the real schema as
                        // the docs say -- it was never consulted, and a NULL
                        // read as 0 or "" (dilc review 2026-10-19).
                        auto src = source_cols_.find(&t);
                        if (src != source_cols_.end())
                            for (const ColInfo& sc : src->second.cols)
                                if (upper_of(sc.name) == upper_of(column))
                                {
                                    bool key_notnull = false;
                                    if (sc.pk)
                                    {
                                        if (!has_rowid(src->second.db, t.name))
                                            key_notnull = true;
                                        else
                                        {
                                            size_t keyed = 0;
                                            for (const ColInfo& k : src->second.cols)
                                                keyed += k.pk ? 1u : 0u;
                                            key_notnull = keyed == 1 && upper_of(sc.decl) == "INTEGER";
                                        }
                                    }
                                    nullable = nullable || (!sc.notnull && !key_notnull);
                                }
                        return true;
                    }'''),
# -- F8 / F9: columns through a view's outer join; compound selects
(r'''    std::vector<QryQuery::ResultCol> result_columns(const QryQuery& q, SchemaDb& s, sqlite3_stmt* st,
                                                    bool outer_join)
    {
        std::vector<QryQuery::ResultCol> cols;
        const int                        n = sqlite3_column_count(st);''', r'''    // Whether a view (by name) has an outer join in its own SQL, or in a view
    // it reads, so that a column SQLite reports through it from the base table
    // may be NULL there whatever the base column says.
    bool view_outer_join(SchemaDb& s, const std::string& name, int depth = 0)
    {
        if (depth > 8)
            return false;
        std::string sql;
        std::string esc = name;
        for (size_t qp = 0; (qp = esc.find('\'', qp)) != std::string::npos; qp += 2)
            esc.insert(qp, 1, '\'');
        sqlite3_stmt* st = nullptr;
        const std::string ask = "SELECT sql FROM sqlite_master WHERE type = 'view' AND name = '" + esc +
                                "' COLLATE NOCASE";
        if (sqlite3_prepare_v2(s.db, ask.c_str(), -1, &st, nullptr) == SQLITE_OK && sqlite3_step(st) == SQLITE_ROW)
        {
            const unsigned char* t = sqlite3_column_text(st, 0);
            sql = t ? (const char*)t : "";
        }
        if (st)
            sqlite3_finalize(st);
        if (sql.empty())
            return false;
        const std::vector<STok> toks = sql_tokens(sql);
        if (has_outer_join(toks))
            return true;
        for (const TableRef& r : tables_of(toks))
            if (upper_of(r.name) != upper_of(name) && view_outer_join(s, r.name, depth + 1))
                return true;
        return false;
    }

    // UNION, EXCEPT or INTERSECT outside any parentheses: a compound SELECT,
    // whose columns SQLite reports from its first SELECT only.
    static bool is_compound(const std::vector<STok>& t)
    {
        int depth = 0;
        for (const STok& x : t)
        {
            if (is_p(x, "("))
                ++depth;
            else if (is_p(x, ")"))
                --depth;
            else if (depth == 0 && (is_kw(x, "UNION") || is_kw(x, "EXCEPT") || is_kw(x, "INTERSECT")))
                return true;
        }
        return false;
    }

    std::vector<QryQuery::ResultCol> result_columns(const QryQuery& q, SchemaDb& s, sqlite3_stmt* st,
                                                    bool outer_join)
    {
        std::vector<QryQuery::ResultCol> cols;
        const int                        n = sqlite3_column_count(st);
        // The tables the statement names itself, and whether one of them is a
        // view with an outer join in it: a column SQLite traces through such a
        // view to a NOT NULL base column can still be NULL (dilc review
        // 2026-10-19).
        std::set<std::string> named;
        bool                  view_join = false;
        {
            const char* text = sqlite3_sql(st);
            for (const TableRef& r : tables_of(sql_tokens(text ? text : "")))
            {
                named.insert(upper_of(r.name));
                view_join = view_join || view_outer_join(s, r.name);
            }
        }'''),
(r'''                    if (origin_type(q, s, tb, og, t, nullable))
                    {
                        c.type       = t;
                        c.type_known = true;
                        c.nullable   = nullable || outer_join;
                    }''', r'''                    if (origin_type(q, s, tb, og, t, nullable))
                    {
                        c.type       = t;
                        c.type_known = true;
                        c.nullable   = nullable || outer_join || (view_join && !named.count(upper_of(tb)));
                    }'''),
(r'''        if (has_star_item(toks))
            q.checked.has_star = true;

        // With a Baseline, an old file's schema too: the''', r'''        if (has_star_item(toks))
            q.checked.has_star = true;
        if (is_compound(toks))
            q.checked.compound = true;

        // With a Baseline, an old file's schema too: the'''),
# -- F11: `returning "*"` reads by name
(r'''                if (rc == SQLITE_OK && st && q.returning.set && one == &sql && !q.checked.has_columns)
                {
                    q.checked.columns     = result_columns(q, s, st, false);
                    q.checked.has_columns = true;
                }''', r'''                if (rc == SQLITE_OK && st && q.returning.set && one == &sql && !q.checked.has_columns)
                {
                    q.checked.columns     = result_columns(q, s, st, false);
                    q.checked.has_columns = true;
                    // `returning "*"` reads by name, as the docs say a `*` does:
                    // the device's table may have more columns (dilc review
                    // 2026-10-19).
                    for (const std::string& c : q.returning_cols)
                        if (c == "*")
                            q.checked.has_star = true;
                }'''),
# -- F13: the source's NOT NULL in the generator's view of a described table
(r'''                    if (upper_of(sc.name) == upper_of(c.name))
                    {
                        g.key         = g.key || sc.pk;
                        g.has_default = g.has_default || sc.has_dflt;''', r'''                    if (upper_of(sc.name) == upper_of(c.name))
                    {
                        g.key         = g.key || sc.pk;
                        g.has_default = g.has_default || sc.has_dflt;
                        g.notnull     = g.notnull || sc.notnull;   // the description carries none'''),
# -- source columns kept only for a table the source has
(r'''            const std::vector<ColInfo> have = SchemaDb::read_columns(sd->db, t.name);
            source_cols_[&t] = SourceCols{ have, sd->db };''', r'''            const std::vector<ColInfo> have = SchemaDb::read_columns(sd->db, t.name);
            // Kept only when the source has the table: with `force` on a missing
            // one, has_rowid() asked the source and called it WITHOUT ROWID.
            if (!have.empty())
                source_cols_[&t] = SourceCols{ have, sd->db };'''),
# -- F12: a context Database that does not build
(r'''        SchemaDb* s = schema_for(*q.db, /*report*/ false);
        if (!s)
            return;   // the Database's own errors say why''', r'''        SchemaDb* s = schema_for(*q.db, /*report*/ false);
        if (!s)
        {
            // This file's own Databases said why when run() built them; one
            // another .qry declares (`--with`) said nothing here, and the query
            // went out unchecked with exit 0 (dilc review 2026-10-19).
            bool own = false;
            for (const QryDatabase& db : f_.databases)
                own = own || &db == q.db;
            if (!own && said_broken_.insert(q.db).second)
                d_.error(q.database.set ? q.database.loc : q.loc,
                         q.name + " runs against the Database " + q.db->id + " of " +
                             (q.db->file.empty() ? std::string("another .qry") : q.db->file) +
                             ", whose schema does not build (its own file says why), so it cannot be checked");
            return;
        }'''),
(r'''    std::map<const QryTable*, SourceCols>                   source_cols_;
};''', r'''    std::map<const QryTable*, SourceCols>                   source_cols_;
    std::set<const QryDatabase*>                            said_broken_;   // a context Database's failure, said once
};'''),
]
