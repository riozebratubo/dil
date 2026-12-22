EDITS = [
(r'''    bool check_migration_text(const QryMigration& m, const std::string& what, Diags& out)
    {
        const std::vector<STok> toks = sql_tokens(m.sql);''', r'''    bool check_migration_text(const QryMigration& m, const std::string& what, Diags& out)
    {
        // SQLite 3.22 (Android 9's) reads a bare TRUE or FALSE after DEFAULT as
        // a name -- the text 'TRUE' -- where a newer engine reads 1 or 0; the
        // two files would hold different defaults (dilc review 2026-10-19).
        if (qry_sqlite_is_android())
        {
            auto bool_default = [&](const std::string& sql, Loc at) {
                const std::vector<STok> t = sql_tokens(sql);
                for (size_t i = 0; i + 1 < t.size(); ++i)
                    if (is_kw(t[i], "DEFAULT") && !t[i + 1].quoted &&
                        (is_kw(t[i + 1], "TRUE") || is_kw(t[i + 1], "FALSE")))
                    {
                        out.error(at, what + " says DEFAULT " + t[i + 1].up + ", which SQLite 3.22 (Android 9's, "
                                             "for an app built `SQLITE system`) reads as the text '" +
                                             t[i + 1].up + "' and newer engines as " +
                                             (is_kw(t[i + 1], "TRUE") ? "1" : "0") + ": write DEFAULT " +
                                             (is_kw(t[i + 1], "TRUE") ? "1" : "0"));
                        return false;
                    }
                return true;
            };
            for (const QryEnsureColumn& e : m.ensures)
                if (!bool_default(e.decl, e.loc))
                    return false;
            if (!bool_default(m.sql, m.loc))
                return false;
        }
        const std::vector<STok> toks = sql_tokens(m.sql);'''),
]
