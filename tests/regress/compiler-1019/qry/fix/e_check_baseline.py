EDITS = [
(r'''    struct ColFact
    {
        std::string name, decl, dflt;   // decl and dflt normalized; dflt "" for none
        bool        notnull = false;
        int         pk      = 0;
    };
    struct TableFact
    {
        std::string            name;    // as the schema spells it
        std::vector<ColFact>   cols;
        bool                   autoinc = false, without_rowid = false;
        std::set<std::string>  fks;     // one line per foreign key
        std::set<std::string>  keys;    // the UNIQUE and PRIMARY KEY constraints' indexes
    };''', r'''    struct ColFact
    {
        std::string name, decl, dflt;   // decl and dflt normalized; dflt "" for none
        bool        notnull = false;
        int         pk      = 0;
        int         hidden  = 0;        // table_xinfo: 2 a VIRTUAL generated column, 3 a STORED one
        // Read off the CREATE TABLE text, which table_info does not show (dilc
        // review 2026-10-19): COLLATE, the column's CHECKs, GENERATED's expression.
        std::string collate, checks, generated;
    };
    struct TableFact
    {
        std::string            name;    // as the schema spells it
        std::vector<ColFact>   cols;
        bool                   autoinc = false, without_rowid = false, strict = false;
        std::set<std::string>  fks;     // one line per foreign key
        std::set<std::string>  keys;    // the UNIQUE and PRIMARY KEY constraints' indexes
        std::set<std::string>  checks;  // the table's own CHECK constraints, normalized
    };

    // What a CREATE TABLE's text says that the pragmas do not: per column its
    // COLLATE, CHECK and GENERATED expression; the table's CHECKs; STRICT.
    struct TableText
    {
        struct Col
        {
            std::string collate, checks, generated;
        };
        std::map<std::string, Col> cols;   // by upper-cased name
        std::set<std::string>      checks;
        bool                       strict = false;
    };
    static TableText table_text(const std::string& sql)
    {
        TableText               out;
        const std::vector<STok> t = sql_tokens(sql);
        size_t                  open = 0;
        while (open < t.size() && !is_p(t[open], "("))
            ++open;
        if (open >= t.size())
            return out;
        // The items between the outer parentheses, split at depth-1 commas.
        int    depth = 0;
        size_t start = open + 1, close = t.size();
        std::vector<std::pair<size_t, size_t>> items;
        for (size_t i = open; i < t.size(); ++i)
        {
            if (is_p(t[i], "("))
                ++depth;
            else if (is_p(t[i], ")"))
            {
                if (--depth == 0)
                {
                    items.emplace_back(start, i);
                    close = i;
                    break;
                }
            }
            else if (depth == 1 && is_p(t[i], ","))
            {
                items.emplace_back(start, i);
                start = i + 1;
            }
        }
        for (size_t i = close; i < t.size(); ++i)
            out.strict = out.strict || is_kw(t[i], "STRICT");
        auto span = [&](size_t a, size_t b) {
            std::string o;
            for (size_t i = a; i < b; ++i)
                o += (o.empty() ? "" : " ") + (t[i].k == STok::Ident && !t[i].quoted ? t[i].up
                                               : t[i].k == STok::Str ? "'" + t[i].text + "'" : t[i].text);
            return o;
        };
        // The parenthesised group that opens at t[i]: one past its `)`.
        auto group_end = [&](size_t i, size_t b) {
            int d = 0;
            for (size_t k = i; k < b; ++k)
            {
                if (is_p(t[k], "("))
                    ++d;
                else if (is_p(t[k], ")") && --d == 0)
                    return k + 1;
            }
            return b;
        };
        for (const auto& it : items)
        {
            const size_t a = it.first, b = it.second;
            if (a >= b)
                continue;
            const STok& first = t[a];
            if (!first.quoted && (is_kw(first, "CONSTRAINT") || is_kw(first, "PRIMARY") || is_kw(first, "UNIQUE") ||
                                  is_kw(first, "CHECK") || is_kw(first, "FOREIGN")))
            {
                for (size_t k = a; k < b; ++k)
                    if (is_kw(t[k], "CHECK") && k + 1 < b && is_p(t[k + 1], "("))
                    {
                        const size_t e = group_end(k + 1, b);
                        out.checks.insert(span(k + 1, e));
                        k = e - 1;
                    }
                continue;
            }
            TableText::Col c;
            for (size_t k = a + 1; k < b; ++k)
            {
                if (is_kw(t[k], "COLLATE") && k + 1 < b)
                    c.collate = upper_of(t[k + 1].text);
                else if (is_kw(t[k], "CHECK") && k + 1 < b && is_p(t[k + 1], "("))
                {
                    const size_t e = group_end(k + 1, b);
                    c.checks += (c.checks.empty() ? "" : "; ") + span(k + 1, e);
                    k = e - 1;
                }
                else if (is_kw(t[k], "AS") && k + 1 < b && is_p(t[k + 1], "("))
                {
                    const size_t e = group_end(k + 1, b);
                    c.generated = span(k + 1, e);
                    for (size_t g = e; g < b; ++g)
                        if (is_kw(t[g], "STORED") || is_kw(t[g], "VIRTUAL"))
                            c.generated += " " + t[g].up;
                    k = e - 1;
                }
            }
            out.cols[upper_of(first.text)] = c;
        }
        return out;
    }'''),
(r'''                         for (size_t k = 1; k < toks.size(); ++k)
                             t.without_rowid = t.without_rowid ||
                                               (is_kw(toks[k - 1], "WITHOUT") && is_kw(toks[k], "ROWID"));
                         f.tables[upper_of(name)] = std::move(t);''', r'''                         for (size_t k = 1; k < toks.size(); ++k)
                             t.without_rowid = t.without_rowid ||
                                               (is_kw(toks[k - 1], "WITHOUT") && is_kw(toks[k], "ROWID"));
                         const TableText& tt = f.texts[upper_of(name)] = table_text(sql);
                         t.strict = tt.strict;
                         t.checks = tt.checks;
                         f.tables[upper_of(name)] = std::move(t);'''),
(r'''        std::map<std::string, std::string> others;    // "view V" / "trigger T" -> normalized sql
    };''', r'''        std::map<std::string, std::string> others;    // "view V" / "trigger T" -> normalized sql
        std::map<std::string, TableText>   texts;     // what each table's CREATE says
    };'''),
(r'''            each_row(d, "PRAGMA table_info(" + quote_ident(t.name) + ")", [&](sqlite3_stmt* st) {
                ColFact c;
                c.name    = text_at(st, 1);
                c.decl    = normal_sql(text_at(st, 2));
                c.notnull = sqlite3_column_int(st, 3) != 0;
                if (sqlite3_column_type(st, 4) != SQLITE_NULL)
                    c.dflt = normal_sql(text_at(st, 4));
                c.pk = sqlite3_column_int(st, 5);
                t.cols.push_back(std::move(c));
            });''', r'''            // table_xinfo, not table_info: a generated column shows (hidden 2/3).
            // 3.22 has no table_xinfo (nor generated columns): table_info then.
            const TableText& tt = f.texts[kv.first];
            bool xinfo = false;
            auto col_row = [&](sqlite3_stmt* st) {
                xinfo = true;
                ColFact c;
                c.name    = text_at(st, 1);
                c.decl    = normal_sql(text_at(st, 2));
                c.notnull = sqlite3_column_int(st, 3) != 0;
                if (sqlite3_column_type(st, 4) != SQLITE_NULL)
                    c.dflt = normal_sql(text_at(st, 4));
                c.pk     = sqlite3_column_int(st, 5);
                c.hidden = sqlite3_column_count(st) > 6 ? sqlite3_column_int(st, 6) : 0;
                auto tc  = tt.cols.find(upper_of(c.name));
                if (tc != tt.cols.end())
                {
                    c.collate   = tc->second.collate;
                    c.checks    = tc->second.checks;
                    c.generated = tc->second.generated;
                }
                if (c.collate == "BINARY")
                    c.collate.clear();
                t.cols.push_back(std::move(c));
            };
            each_row(d, "PRAGMA table_xinfo(" + quote_ident(t.name) + ")", col_row);
            if (!xinfo)
                each_row(d, "PRAGMA table_info(" + quote_ident(t.name) + ")", col_row);'''),
(r'''                if (ca.pk != cb->pk)
                    differ(col + " is " + (ca.pk ? "column " + std::to_string(ca.pk) + " of the primary key"
                                                 : "not in the primary key") +
                           " by the migrations and " +
                           (cb->pk ? "column " + std::to_string(cb->pk) + " of it" : "not in it") +
                           " by the Baseline");''', r'''                if (ca.pk != cb->pk)
                    differ(col + " is " + (ca.pk ? "column " + std::to_string(ca.pk) + " of the primary key"
                                                 : "not in the primary key") +
                           " by the migrations and " +
                           (cb->pk ? "column " + std::to_string(cb->pk) + " of it" : "not in it") +
                           " by the Baseline");
                // What table_info does not show: matching and UNIQUE follow the
                // collation, a CHECK refuses rows on one side only, a generated
                // column is computed on one side only (dilc review 2026-10-19).
                if (ca.collate != cb->collate)
                    differ(col + " is COLLATE " + (ca.collate.empty() ? "BINARY" : ca.collate) +
                           " by the migrations and COLLATE " + (cb->collate.empty() ? "BINARY" : cb->collate) +
                           " by the Baseline");
                if (ca.checks != cb->checks)
                    differ(col + "'s CHECK is " + (ca.checks.empty() ? "none" : "(" + ca.checks + ")") +
                           " by the migrations and " + (cb->checks.empty() ? "none" : "(" + cb->checks + ")") +
                           " by the Baseline");
                if (ca.hidden != cb->hidden || ca.generated != cb->generated)
                    differ(col + " is " + (ca.generated.empty() ? "a plain column" : "GENERATED AS " + ca.generated) +
                           " by the migrations and " +
                           (cb->generated.empty() ? "a plain column" : "GENERATED AS " + cb->generated) +
                           " by the Baseline");'''),
(r'''            if (ta.without_rowid != tb.without_rowid)
                differ(ta.name + " is " + (ta.without_rowid ? "" : "not ") + "WITHOUT ROWID by the migrations "
                       "and " + (tb.without_rowid ? "" : "not ") + "by the Baseline");''', r'''            if (ta.without_rowid != tb.without_rowid)
                differ(ta.name + " is " + (ta.without_rowid ? "" : "not ") + "WITHOUT ROWID by the migrations "
                       "and " + (tb.without_rowid ? "" : "not ") + "by the Baseline");
            if (ta.strict != tb.strict)
                differ(ta.name + " is " + (ta.strict ? "" : "not ") + "STRICT by the migrations and " +
                       (tb.strict ? "" : "not ") + "by the Baseline");'''),
(r'''            sets(ta.keys, tb.keys, "key constraint");''', r'''            sets(ta.keys, tb.keys, "key constraint");
            sets(ta.checks, tb.checks, "CHECK constraint");'''),
]
