EDITS = [
(r'''    bool rewrite_upsert_322(QryQuery& q, SchemaDb& s)
    {
        bool holes = false;
        for (const QPiece& p : q.tmpl)
            holes = holes || p.kind == QPiece::Hole;
        Rendered r;''', r'''    bool rewrite_upsert_322(QryQuery& q, SchemaDb& s)
    {
        // A hole with one text known now -- `{{table}}`, the shape every app's
        // upserts have -- is written in before
        // anything else looks: it is fixed text (dilc review 2026-10-19). A
        // statement that turns out not to be an upsert keeps its template.
        const QTemplate as_written = q.tmpl;
        {
            QScope sc;
            sc.props     = &q.props;
            sc.enums     = &f_.enums;
            sc.has_table = q.table.set;
            sc.table     = q.table.v;
            QTemplate flat;
            bool      all_fixed = true;
            for (const QPiece& p : q.tmpl)
            {
                if (p.kind != QPiece::Hole || !p.expr)
                {
                    flat.push_back(p);
                    continue;
                }
                std::vector<QAlt> alts;
                std::string       why;
                if (qry_hole_alts(*p.expr, sc, alts, why) && alts.size() == 1)
                    for (const QPiece& x : alts[0].pieces)
                        flat.push_back(x);
                else
                {
                    all_fixed = false;
                    flat.push_back(p);
                }
            }
            if (all_fixed)
                q.tmpl = std::move(flat);
        }
        bool holes = false;
        for (const QPiece& p : q.tmpl)
            holes = holes || p.kind == QPiece::Hole;
        Rendered r;'''),
(r'''        if (!u.upsert && !in_hole)
            return true;
        const Loc at = q.sql_text.set ? q.sql_text.loc : q.loc;
        const char* const why_322 = " -- SQLite 3.22 (Android 9's, for an app built `SQLITE system`) has no "
                                    "ON CONFLICT, and dilc rewrites an upsert into what it does have only when ";
        if (holes)
        {
            d_.error(at, q.name + ": an upsert with a {{ }} hole" + why_322 + "its text is fixed");
            return false;
        }''', r'''        if (!u.upsert && !in_hole)
        {
            q.tmpl = as_written;
            return true;
        }
        const Loc at = q.sql_text.set ? q.sql_text.loc : q.loc;
        const char* const why_322 = " -- SQLite 3.22 (Android 9's, for an app built `SQLITE system`) has no "
                                    "ON CONFLICT, and dilc rewrites an upsert into what it does have only when ";
        if (holes)
        {
            d_.error(at, q.name + ": an upsert with a {{ }} hole that can write more than one text (or text "
                                  "not known at build time)" + why_322 +
                             "every {{ }} has one fixed text, as `{{table}}` does");
            return false;
        }'''),
(r'''        q.update_first = u.update_first;
        if (!q.update_first.empty())
        {''', r'''        q.update_first = u.update_first;
        // How many binds the UPDATE takes: the highest ?N in it, counted here
        // where the text is known, not on the device.
        q.update_first_binds = 0;
        for (const RTok& tk : rtokens(q.update_first, 0, q.update_first.size()))
            if (tk.k == RTok::Param && q.update_first[tk.at] == '?')
                q.update_first_binds = std::max(q.update_first_binds, atoi(q.update_first.c_str() + tk.at + 1));
        if (!q.update_first.empty())
        {'''),
]
