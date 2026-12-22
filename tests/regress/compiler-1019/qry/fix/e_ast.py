EDITS = [
(r'''        bool                     has_star = false;     // a `*` in a select list: the device may return more''',
 r'''        bool                     has_star = false;     // a `*` in a select list: the device may return more
        bool                     compound = false;     // a top-level UNION / EXCEPT / INTERSECT'''),
(r'''    std::string             update_first;
    QTemplate               tmpl;''', r'''    std::string             update_first;
    int                     update_first_binds = 0;   // ...and how many of the binds it takes
    QTemplate               tmpl;'''),
(r'''    bool                    entity_group_default = false;   // it came from the group, not this block or a `use`:
                                                            // a default, which a query that returns no rows ignores''',
 r'''    bool                    entity_group_default = false;   // it came from the group, not this block or a `use`:
                                                            // a default, which a query that returns no rows ignores
    // The same for `table:` and `database:`: a group's default, which `use G.P`
    // from outside the group does not carry (dilc review 2026-10-19).
    bool                    table_group_default    = false;
    bool                    database_group_default = false;'''),
]
