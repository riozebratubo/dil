import sys
H = [
(r'''    void               update_first(std::string s) { update_first_ = std::move(s); }
    const std::string& update_first() const { return update_first_; }

private:
    void push(Bind b);

    std::string       sql_;
    std::vector<Bind> binds_;
    std::string       update_first_;
};''', r'''    //
    // `binds`: how many of the binds (the first ones) the UPDATE takes, as dilc
    // counted them for a hand-written upsert it rewrote; -1 has the runtime
    // count the ?N in the text itself (the generated form's, whose text it made).
    void update_first(std::string s, int binds = -1)
    {
        update_first_       = std::move(s);
        update_first_binds_ = binds;
    }
    const std::string& update_first() const { return update_first_; }
    int                update_first_binds() const { return update_first_binds_; }

private:
    void push(Bind b);

    std::string       sql_;
    std::vector<Bind> binds_;
    std::string       update_first_;
    int               update_first_binds_ = -1;
};'''),
(r'''    int64_t last_rowid() const { return last_rowid_; }''', r'''    int64_t last_rowid() const { return last_rowid_; }

    // The rowid the last step() inserted, 0 when it inserted none (an upsert
    // that took its UPDATE branch, an UPDATE): what a row's own write-back
    // reads -- last_rowid() keeps the last one that was not 0.
    int64_t step_rowid() const { return step_rowid_; }'''),
(r'''    int64_t      last_rowid_ = 0;
};''', r'''    int64_t      last_rowid_ = 0;
    int64_t      step_rowid_ = 0;
};'''),
]
C = [
(r'''// The highest ?N in a generated statement's text (quoted names skipped).
static size_t highest_mark(const std::string& sql)
{
    size_t top = 0;
    bool   quoted = false;
    for (size_t i = 0; i < sql.size(); ++i)
    {
        if (sql[i] == '"')
            quoted = !quoted;
        else if (!quoted && sql[i] == '?')''', r'''// The highest ?N in a statement's text: quoted names and string literals
// skipped (a `"` inside '5" tall' used to stop the count; dilc review
// 2026-10-19). A doubled quote inside either closes and reopens it, which
// comes to the same.
static size_t highest_mark(const std::string& sql)
{
    size_t top = 0;
    char   quote = 0;
    for (size_t i = 0; i < sql.size(); ++i)
    {
        if (quote)
        {
            if (sql[i] == quote)
                quote = 0;
        }
        else if (sql[i] == '"' || sql[i] == '\'')
            quote = sql[i];
        else if (sql[i] == '?')'''),
(r'''    const size_t marks = highest_mark(a.update_first());''', r'''    const size_t marks = a.update_first_binds() >= 0 ? (size_t)a.update_first_binds()
                                                     : highest_mark(a.update_first());'''),
(r'''    if (!ok_)
        return false;
    Outcome one;
    execute(db_, a, one, clk_, ScalarKind::None, nullptr, pinned, owner);''', r'''    step_rowid_ = 0;
    if (!ok_)
        return false;
    Outcome one;
    execute(db_, a, one, clk_, ScalarKind::None, nullptr, pinned, owner);'''),
(r'''    changes_ += one.changes;
    if (one.last_rowid)
        last_rowid_ = one.last_rowid;
    return true;''', r'''    changes_ += one.changes;
    step_rowid_ = one.last_rowid;
    if (one.last_rowid)
        last_rowid_ = one.last_rowid;
    return true;'''),
]
