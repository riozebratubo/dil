EDITS = [
(r'''    // A name written bare or quoted.''', r'''    // A `...` template string where SQL with binds goes: the lexer rewrites
    // its {x} into escaped braces, so every bind would be lost (dilc review
    // 2026-10-19). True (with the error) when it is one.
    bool backtick_sql(const char* what)
    {
        if (cur().kind != Tok::String || cur().quote != '`')
            return false;
        err(cur().loc, std::string(what) + " is written in \"...\" or '...': a `...` string reads its {x} "
                                           "as literal braces, so its binds would be lost");
        return true;
    }

    // A name written bare or quoted.'''),
(r'''        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (is_ident("when"))''', r'''        if (backtick_sql("a `where`"))
        {
            skip_item();
            return;
        }
        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (is_ident("when"))'''),
(r'''        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (ok)
            q.sets.push_back(std::move(c));''', r'''        if (backtick_sql("a `set`"))
        {
            skip_item();
            return;
        }
        QryClause    c;
        const Token& s = cur();
        c.loc          = loc;
        c.text         = s.text;
        const bool ok  = qry_parse_template(s.text, s.loc, /*holes*/ false, &d_, *f_, c.frag, nullptr,
                                           nullptr);
        next();
        if (ok)
            q.sets.push_back(std::move(c));'''),
(r'''            const Token& s = cur();
            QTemplate    tmpl;
            const bool   ok = qry_parse_template(s.text, s.loc, /*holes*/ true, &d_, *f_, tmpl, nullptr,
                                               nullptr);
            const std::string plain = unescape(s.text);''', r'''            if (backtick_sql("`order:`"))
            {
                skip_item();
                return true;
            }
            const Token& s = cur();
            QTemplate    tmpl;
            const bool   ok = qry_parse_template(s.text, s.loc, /*holes*/ true, &d_, *f_, tmpl, nullptr,
                                               nullptr);
            const std::string plain = unescape(s.text);'''),
(r'''                    err(cur().loc, "a query is a quoted string of SQL");
                    skip_item();
                    continue;
                }
                const Token& s = cur();''', r'''                    err(cur().loc, "a query is a quoted string of SQL");
                    skip_item();
                    continue;
                }
                if (backtick_sql("a query"))
                {
                    skip_item();
                    continue;
                }
                const Token& s = cur();'''),
]
