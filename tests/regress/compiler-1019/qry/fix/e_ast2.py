EDITS = [
(r'''    bool                    table_group_default    = false;
    bool                    database_group_default = false;''', r'''    bool                    table_group_default    = false;
    bool                    database_group_default = false;
    // `kind:` / `query:` that arrived by `use`: the block they came from and
    // the `use` line, for a message about them.
    std::string             kind_from, query_from;
    Loc                     kind_from_loc, query_from_loc;'''),
]
