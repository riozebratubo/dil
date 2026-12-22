EDITS = [
(r'''    struct Rendered
    {
        std::string                sql;
        std::vector<const QPiece*> binds;   // in the order of ?1, ?2, ...
    };

    // Text and Bind pieces only; a Hole is the caller's to fill. The pointer a
    // bind keeps is to the piece it was given, so it must not be a temporary.
    static void render_piece(const QPiece& p, Rendered& r)
    {
        if (p.kind == QPiece::Text)
            r.sql += p.text;''', r'''    struct Rendered
    {
        std::string                sql;
        std::vector<const QPiece*> binds;   // in the order of ?1, ?2, ...
        // Where each Text piece starts in `sql`: an SQL error's place, mapped
        // back to the .qry (dilc review 2026-10-19).
        std::vector<std::pair<size_t, const QPiece*>> texts;
    };

    // Text and Bind pieces only; a Hole is the caller's to fill. The pointer a
    // bind keeps is to the piece it was given, so it must not be a temporary.
    static void render_piece(const QPiece& p, Rendered& r)
    {
        if (p.kind == QPiece::Text)
        {
            r.texts.push_back({ r.sql.size(), &p });
            r.sql += p.text;
        }'''),
(r'''    void prepare_variant(QryQuery& q, SchemaDb& s, const Rendered& r, std::set<std::string>& errors,
                         bool first)
    {
        auto say = [&](const std::string& msg) {''', r'''    // Where in the .qry the text SQLite's message names is: `near "X"`, or the
    // name after the last ": " (no such column: X). The query's own line when it
    // cannot be found -- the whole statement used to be reported at `query:`.
    static Loc sql_error_loc(const Rendered& r, const std::string& msg, Loc fallback)
    {
        std::string word;
        const size_t near = msg.find("near \"");
        if (near != std::string::npos)
        {
            const size_t end = msg.find('"', near + 6);
            if (end != std::string::npos)
                word = msg.substr(near + 6, end - near - 6);
        }
        else
        {
            const size_t colon = msg.rfind(": ");
            if (colon != std::string::npos)
                word = msg.substr(colon + 2);
        }
        if (word.empty())
            return fallback;
        // The word on its own, not inside a longer name.
        size_t at = std::string::npos;
        for (size_t from = 0; (from = r.sql.find(word, from)) != std::string::npos; ++from)
        {
            const bool alnum_before = from > 0 && (isalnum((unsigned char)r.sql[from - 1]) || r.sql[from - 1] == '_');
            const size_t after = from + word.size();
            const bool alnum_after = after < r.sql.size() && (isalnum((unsigned char)r.sql[after]) || r.sql[after] == '_');
            if (!((isalnum((unsigned char)word[0]) && alnum_before) ||
                  (isalnum((unsigned char)word.back()) && alnum_after)))
            {
                at = from;
                break;
            }
        }
        if (at == std::string::npos)
            return fallback;
        for (size_t i = r.texts.size(); i-- > 0;)
        {
            const size_t   start = r.texts[i].first;
            const QPiece*  p     = r.texts[i].second;
            if (start > at || at >= start + p->text.size())
                continue;
            if (p->loc.line <= 0)
                return fallback;
            Loc l = p->loc;
            for (size_t k = start; k < at; ++k)
            {
                if (r.sql[k] == '\n')
                {
                    ++l.line;
                    l.col = 1;
                }
                else
                    ++l.col;
            }
            return l;
        }
        return fallback;
    }

    void prepare_variant(QryQuery& q, SchemaDb& s, const Rendered& r, std::set<std::string>& errors,
                         bool first)
    {
        Loc where = q.sql_text.set ? q.sql_text.loc : q.loc;
        auto say = [&](const std::string& msg) {'''),
(r'''            d_.error(q.sql_text.set ? q.sql_text.loc : q.loc,
                     q.name + ": " + msg + (q.checked.hole_count > 0
                                                ? "\n    in the form: " + squeezed
                                                : "\n    the statement: " + squeezed));
        };''', r'''            d_.error(where, q.name + ": " + msg + (q.checked.hole_count > 0
                                                       ? "\n    in the form: " + squeezed
                                                       : "\n    the statement: " + squeezed));
            where = q.sql_text.set ? q.sql_text.loc : q.loc;
        };'''),
(r'''        const int     rc   = sqlite3_prepare_v2(s.db, r.sql.c_str(), -1, &st, &tail);
        if (rc != SQLITE_OK)
        {
            say(std::string("SQLite says: ") + sql_error(s.db));
            return;
        }''', r'''        const int     rc   = sqlite3_prepare_v2(s.db, r.sql.c_str(), -1, &st, &tail);
        if (rc != SQLITE_OK)
        {
            const std::string msg = sql_error(s.db);
            where = sql_error_loc(r, msg, where);
            say(std::string("SQLite says: ") + msg);
            return;
        }'''),
]
