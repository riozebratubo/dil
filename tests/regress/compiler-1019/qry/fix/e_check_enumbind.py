EDITS = [
(r'''    struct ColRef
    {
        bool        known = false;
        std::string qual, name;
    };''', r'''    struct ColRef
    {
        bool        known = false;
        std::string qual, name;
        std::string table;   // the table it is written to, when that is certain (UPDATE ... SET, INSERT INTO)
    };'''),
(r'''        auto is_cmp = [&](const STok& x) {
            return x.k == STok::Punct && (x.text == "=" || x.text == "==" || x.text == "!=" ||
                                          x.text == "<>" || x.text == "<" || x.text == ">" ||
                                          x.text == "<=" || x.text == ">=");
        };

        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i].k != STok::Param || t[i].param <= 0)
                continue;
            ColRef c;

            // column <op> ?N
            if (i >= 2 && is_cmp(t[i - 1]) && col_before(i - 2, c))
            {
                out[t[i].param] = c;
                continue;
            }''', r'''        auto is_cmp = [&](const STok& x) {
            return x.k == STok::Punct && (x.text == "=" || x.text == "==" || x.text == "!=" ||
                                          x.text == "<>" || x.text == "<" || x.text == ">" ||
                                          x.text == "<=" || x.text == ">=");
        };

        // The SET list of the statement's own UPDATE: an assignment there names
        // a column of the UPDATE's table, whatever a subquery elsewhere reads
        // (dilc review 2026-10-19: `SET state = {st} WHERE id IN (SELECT ...
        // FROM u WHERE state = ...)` looked `state` up in both tables).
        std::string upd_table;
        size_t      set_from = t.size(), set_to = t.size();
        {
            int depth = 0;
            for (size_t k = 0; k < t.size(); ++k)
            {
                if (is_p(t[k], "("))
                    ++depth;
                else if (is_p(t[k], ")"))
                    --depth;
                else if (depth == 0 && is_kw(t[k], "UPDATE"))
                {
                    size_t j = k + 1;
                    if (j < t.size() && is_kw(t[j], "OR"))
                        j += 2;
                    if (j < t.size() && t[j].k == STok::Ident)
                    {
                        upd_table = t[j].text;
                        if (j + 2 < t.size() && is_p(t[j + 1], ".") && t[j + 2].k == STok::Ident)
                            upd_table = t[j + 2].text;
                    }
                    int d2 = 0;
                    for (size_t m = j; m < t.size(); ++m)
                    {
                        if (is_p(t[m], "("))
                            ++d2;
                        else if (is_p(t[m], ")"))
                            --d2;
                        else if (d2 == 0 && set_from == t.size() && is_kw(t[m], "SET"))
                            set_from = m;
                        else if (d2 == 0 && set_from != t.size() &&
                                 (is_kw(t[m], "WHERE") || is_kw(t[m], "FROM") || is_kw(t[m], "RETURNING") ||
                                  is_kw(t[m], "ORDER") || is_kw(t[m], "LIMIT")))
                        {
                            set_to = m;
                            break;
                        }
                    }
                    break;
                }
            }
        }
        auto in_set = [&](size_t i) {
            if (upd_table.empty() || i <= set_from || i >= set_to)
                return false;
            int depth = 0;   // at the SET list's own level, not inside a value's parentheses
            for (size_t k = set_from; k < i; ++k)
            {
                if (is_p(t[k], "("))
                    ++depth;
                else if (is_p(t[k], ")"))
                    --depth;
            }
            return depth == 0;
        };

        for (size_t i = 0; i < t.size(); ++i)
        {
            if (t[i].k != STok::Param || t[i].param <= 0)
                continue;
            ColRef c;

            // column <op> ?N
            if (i >= 2 && is_cmp(t[i - 1]) && col_before(i - 2, c))
            {
                if (t[i - 1].text == "=" && c.qual.empty() && in_set(i))
                    c.table = upd_table;
                out[t[i].param] = c;
                continue;
            }'''),
(r'''            if (!is_kw(t[i], "INTO"))
                continue;
            size_t j = i + 1;
            if (j < t.size() && t[j].k == STok::Ident)
                ++j;
            if (j + 1 < t.size() && is_p(t[j], ".") && t[j + 1].k == STok::Ident)
                j += 2;''', r'''            if (!is_kw(t[i], "INTO"))
                continue;
            size_t      j = i + 1;
            std::string into;
            if (j < t.size() && t[j].k == STok::Ident)
            {
                into = t[j].text;
                ++j;
            }
            if (j + 1 < t.size() && is_p(t[j], ".") && t[j + 1].k == STok::Ident)
            {
                into = t[j + 1].text;
                j += 2;
            }'''),
(r'''                        if (only_param && param && idx < cols.size())
                        {
                            ColRef r;
                            r.known = true;
                            r.name  = cols[idx];
                            out[param->param] = r;
                        }''', r'''                        if (only_param && param && idx < cols.size())
                        {
                            ColRef r;
                            r.known = true;
                            r.name  = cols[idx];
                            r.table = into;
                            out[param->param] = r;
                        }'''),
(r'''                if (only_param && param && idx < cols.size())
                {
                    ColRef r;
                    r.known = true;
                    r.name  = cols[idx];
                    out[param->param] = r;
                }''', r'''                if (only_param && param && idx < cols.size())
                {
                    ColRef r;
                    r.known = true;
                    r.name  = cols[idx];
                    r.table = into;
                    out[param->param] = r;
                }'''),
(r'''        if (!c.known)
            return -1;
        std::set<int> seen;
        for (const TableRef& t : tabs)
        {''', r'''        if (!c.known)
            return -1;
        std::set<int> seen;
        // The table it is written to, when the statement says: only that one.
        std::vector<TableRef> only;
        if (!c.table.empty())
        {
            TableRef r;
            r.name = c.table;
            only.push_back(r);
        }
        for (const TableRef& t : c.table.empty() ? tabs : only)
        {'''),
]
