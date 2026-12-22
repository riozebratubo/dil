EDITS = [
(r'''            if (is_kw(toks[i], "PRAGMA") && i + 1 < toks.size() &&
                (toks[i + 1].up == "JOURNAL_MODE" || toks[i + 1].up == "MAIN" ||
                 toks[i + 1].up == "TEMP"))
            {
                size_t j = i + 1;
                if (toks[j].up == "MAIN" || toks[j].up == "TEMP")
                    j += 2;   // schema '.' name
                if (j < toks.size() && toks[j].up == "JOURNAL_MODE")
                {
                    out.error(m.loc, what + " sets PRAGMA journal_mode, which does nothing inside a "
                                            "transaction, and every migration runs in one");
                    return false;
                }
            }''', r'''            if (is_kw(toks[i], "PRAGMA") && i + 1 < toks.size() &&
                (toks[i + 1].up == "JOURNAL_MODE" || toks[i + 1].up == "FOREIGN_KEYS" ||
                 toks[i + 1].up == "MAIN" || toks[i + 1].up == "TEMP"))
            {
                size_t j = i + 1;
                if (toks[j].up == "MAIN" || toks[j].up == "TEMP")
                    j += 2;   // schema '.' name
                if (j < toks.size() && toks[j].up == "JOURNAL_MODE")
                {
                    out.error(m.loc, what + " sets PRAGMA journal_mode, which does nothing inside a "
                                            "transaction, and every migration runs in one");
                    return false;
                }
                // Just as dead: SQLite ignores it inside a transaction, and
                // migrate() turns foreign keys off around each step and back on
                // after (dilc review 2026-10-19).
                if (j < toks.size() && toks[j].up == "FOREIGN_KEYS")
                {
                    out.error(m.loc, what + " sets PRAGMA foreign_keys, which does nothing inside a "
                                            "transaction, and every migration runs in one (migrate() turns "
                                            "foreign keys off around each step itself; the app turns them on "
                                            "when it opens the database)");
                    return false;
                }
            }'''),
]
