EDITS = [
(r'''        if (!keys.empty())
            sql += ", PRIMARY KEY (" + keys + ")";
        sql += ")";
        char* msg = nullptr;
        if (sqlite3_exec(s.db, sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
        {
            out.error(t.loc, "table " + t.name + " cannot be created from its description: " +
                                 (msg ? msg : ""));
            sqlite3_free(msg);
            s.ok = false;
        }
    }''', r'''        if (!keys.empty())
            sql += ", PRIMARY KEY (" + keys + ")";
        // `unique` on a column and `unique (a, b)` lines: UNIQUE constraints an
        // upsert's `conflict:` can name (dilc review 2026-10-19).
        for (const QryColumn& c : t.columns)
            if (c.unique)
                sql += ", UNIQUE (" + quote_ident(c.name) + ")";
        for (const QryUnique& u : t.uniques)
        {
            std::string cols;
            for (const std::string& c : u.columns)
                cols += (cols.empty() ? "" : ", ") + quote_ident(c);
            sql += ", UNIQUE (" + cols + ")";
        }
        sql += ")";
        char* msg = nullptr;
        if (sqlite3_exec(s.db, sql.c_str(), nullptr, nullptr, &msg) != SQLITE_OK)
        {
            out.error(t.loc, "table " + t.name + " cannot be created from its description: " +
                                 (msg ? msg : ""));
            sqlite3_free(msg);
            s.ok = false;
        }
    }

    // A source table's UNIQUE indexes (not partial, not on an expression), each
    // as its columns upper-cased and sorted.
    static std::vector<std::vector<std::string>> unique_sets(sqlite3* h, const std::string& table,
                                                             std::vector<std::string>* names = nullptr)
    {
        std::vector<std::vector<std::string>> out;
        std::vector<std::string>              idx;
        each_row(h, "PRAGMA index_list(" + quote_ident(table) + ")", [&](sqlite3_stmt* st) {
            // seq, name, unique, origin, partial
            if (sqlite3_column_int(st, 2) && !sqlite3_column_int(st, 4) && text_at(st, 3) != "pk")
                idx.push_back(text_at(st, 1));
        });
        for (const std::string& i : idx)
        {
            std::vector<std::string> cols;
            bool                     expr = false;
            each_row(h, "PRAGMA index_info(" + quote_ident(i) + ")", [&](sqlite3_stmt* st) {
                const std::string n = text_at(st, 2);
                if (n.empty())
                    expr = true;
                else
                    cols.push_back(n);
            });
            if (expr || cols.empty())
                continue;
            out.push_back(cols);
            if (names)
                names->push_back(i);
        }
        return out;
    }

    static std::vector<std::string> upper_sorted(std::vector<std::string> v)
    {
        for (std::string& x : v)
            x = upper_of(x);
        std::sort(v.begin(), v.end());
        return v;
    }

    // The source's unique indexes onto the described table (dilc review
    // 2026-10-19, user's decision): an upsert on one of them is valid on the
    // device. One over a column the description leaves out is skipped.
    void copy_unique_indexes(SchemaDb& s, const QryTable& t, sqlite3* src, int& made)
    {
        std::set<std::vector<std::string>> have;
        for (const auto& u : unique_sets(s.db, t.name))
            have.insert(upper_sorted(u));
        for (const auto& u : unique_sets(src, t.name))
        {
            bool described = true;
            for (const std::string& c : u)
            {
                bool found = false;
                for (const QryColumn& dc : t.columns)
                    found = found || upper_of(dc.name) == upper_of(c);
                described = described && found;
            }
            if (!described || !have.insert(upper_sorted(u)).second)
                continue;
            std::string cols;
            for (const std::string& c : u)
                cols += (cols.empty() ? "" : ", ") + quote_ident(c);
            const std::string make = "CREATE UNIQUE INDEX " + quote_ident("dilc_src_" + std::to_string(made++)) +
                                     " ON " + quote_ident(t.name) + " (" + cols + ")";
            sqlite3_exec(s.db, make.c_str(), nullptr, nullptr, nullptr);
            if (s.chain)
                sqlite3_exec(s.chain->db, make.c_str(), nullptr, nullptr, nullptr);
        }
    }'''),
(r'''            if (have.empty())
            {
                report("the source " + src.v + " has no table called " + t.name);
                continue;
            }''', r'''            if (have.empty())
            {
                report("the source " + src.v + " has no table called " + t.name);
                continue;
            }
            copy_unique_indexes(s, t, sd->db, unique_made_);
            // A `unique` the description says and the source does not have: the
            // device would take the duplicate the build expects to conflict.
            {
                std::set<std::vector<std::string>> src_sets;
                for (const auto& u : unique_sets(sd->db, t.name))
                    src_sets.insert(upper_sorted(u));
                std::vector<std::string> pk;
                for (const ColInfo& h : have)
                    if (h.pk)
                        pk.push_back(h.name);
                if (!pk.empty())
                    src_sets.insert(upper_sorted(pk));
                auto check = [&](const std::vector<std::string>& cols, const std::string& said) {
                    if (!src_sets.count(upper_sorted(cols)))
                        report("table " + t.name + " says " + said + ", and the source has no unique index "
                               "over exactly those columns");
                };
                for (const QryColumn& c : t.columns)
                    if (c.unique)
                        check({ c.name }, "`unique` on " + c.name);
                for (const QryUnique& u : t.uniques)
                {
                    std::string list;
                    for (const std::string& c : u.columns)
                        list += (list.empty() ? "" : ", ") + c;
                    check(u.columns, "`unique (" + list + ")`");
                }
            }'''),
(r'''    std::set<const QryDatabase*>                            said_broken_;   // a context Database's failure, said once''',
 r'''    std::set<const QryDatabase*>                            said_broken_;   // a context Database's failure, said once
    int                                                     unique_made_ = 0;   // dilc_src_<n> indexes made'''),
]
