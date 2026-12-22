CHECK = [
(r'''                else if (depth == 0 && is_kw(t[k], "UPDATE"))
                {
                    size_t j = k + 1;
                    if (j < t.size() && is_kw(t[j], "OR"))
                        j += 2;
                    if (j < t.size() && t[j].k == STok::Ident)
                    {
                        upd_table = t[j].text;
                        if (j + 2 < t.size() && is_p(t[j + 1], ".") && t[j + 2].k == STok::Ident)
                            upd_table = t[j + 2].text;
                    }''', r'''                else if (depth == 0 && is_kw(t[k], "UPDATE"))
                {
                    size_t j = k + 1;
                    if (k > 0 && is_kw(t[k - 1], "DO"))
                    {
                        // ON CONFLICT ... DO UPDATE SET: the INSERT's table.
                        for (size_t b = 0; b + 1 < k; ++b)
                            if (is_kw(t[b], "INTO") && t[b + 1].k == STok::Ident)
                            {
                                upd_table = t[b + 1].text;
                                if (b + 3 < k && is_p(t[b + 2], ".") && t[b + 3].k == STok::Ident)
                                    upd_table = t[b + 3].text;
                                break;
                            }
                    }
                    else
                    {
                        if (j < t.size() && is_kw(t[j], "OR"))
                            j += 2;
                        if (j < t.size() && t[j].k == STok::Ident)
                        {
                            upd_table = t[j].text;
                            if (j + 2 < t.size() && is_p(t[j + 1], ".") && t[j + 2].k == STok::Ident)
                                upd_table = t[j + 2].text;
                        }
                    }'''),
(r'''            if (ta.without_rowid != tb.without_rowid)
                differ(ta.name + " is " + (ta.without_rowid ? "" : "not ") + "WITHOUT ROWID by the migrations "
                       "and " + (tb.without_rowid ? "" : "not ") + "by the Baseline");
            if (ta.strict != tb.strict)
                differ(ta.name + " is " + (ta.strict ? "" : "not ") + "STRICT by the migrations and " +
                       (tb.strict ? "" : "not ") + "by the Baseline");''', r'''            if (ta.without_rowid != tb.without_rowid)
                differ(ta.name + " is " + (ta.without_rowid ? "" : "not ") + "WITHOUT ROWID by the migrations "
                       "and " + (tb.without_rowid ? "is" : "is not") + " by the Baseline");
            if (ta.strict != tb.strict)
                differ(ta.name + " is " + (ta.strict ? "" : "not ") + "STRICT by the migrations and " +
                       (tb.strict ? "is" : "is not") + " by the Baseline");'''),
]
EXPR = [
(r'''QExprPtr qry_parse_expr(const std::vector<Token>& toks, size_t from, size_t& to, Diags& d,
                        QryFile& f)
{
    ExprParser p(toks, from, d, f);
    QExprPtr   e = p.run();
    to           = p.at();
    return e;
}''', r'''namespace {

// How deep an expression's tree goes (parentheses add nothing).
int expr_depth(const QExpr& e)
{
    int d = 0;
    for (const QExprPtr* p : { &e.a, &e.b2, &e.c })
        if (*p)
            d = std::max(d, expr_depth(**p));
    return d + 1;
}

const int kMaxExprDepth = 128;

} // namespace

QExprPtr qry_parse_expr(const std::vector<Token>& toks, size_t from, size_t& to, Diags& d,
                        QryFile& f)
{
    ExprParser p(toks, from, d, f);
    QExprPtr   e = p.run();
    to           = p.at();
    // Each level is a level of generated C++ (and of work for every pass):
    // 20 000 `!` wrote C++ no compiler takes (256 brackets at most), and a
    // 5 000-term `+` took seconds (dilc review 2026-10-19).
    if (e && expr_depth(*e) > kMaxExprDepth)
    {
        d.error(e->loc, "this expression nests more than " + std::to_string(kMaxExprDepth) +
                            " operators deep, which the generated C++ cannot hold; split it, or compute "
                            "the value in C++ and set a property");
        return nullptr;
    }
    return e;
}'''),
]
