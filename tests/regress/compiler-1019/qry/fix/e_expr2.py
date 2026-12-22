EDITS = [
(r'''QTy fail_ty()
{
    return QTy();
}

} // namespace
''', r'''QTy fail_ty()
{
    return QTy();
}

} // namespace

bool qry_condition_ok(const QExpr& e, const QTy& t, Diags* d, const char* what)
{
    return condition_ok(e, QScope(), t, d, what);
}

std::string qry_real_text(double v)
{
    // The shortest spelling that reads back as the same double: what a hole
    // writes for a real literal, and what the build checks it as.
    char buf[64];
    for (int prec = 1; prec <= 17; ++prec)
    {
        snprintf(buf, sizeof(buf), "%.*g", prec, v);
        if (strtod(buf, nullptr) == v)
            break;
    }
    std::string s = buf;
    // `1e+20` is SQL too, but `5` would read as an integer: keep it a real.
    if (s.find_first_of(".eEn") == std::string::npos)
        s += ".0";
    return s;
}
'''),
(r'''    case QExprKind::Int:
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", (long long)e.i);
        out.push_back(QAlt{ text_only(buf) });
        return true;
    }

    case QExprKind::Name:
    {
        if (e.text == "table" && sc.has_table && !find_prop(sc, "table"))''', r'''    case QExprKind::Int:
    {
        char buf[32];
        snprintf(buf, sizeof(buf), "%lld", (long long)e.i);
        out.push_back(QAlt{ text_only(buf) });
        return true;
    }

    case QExprKind::Real:
        out.push_back(QAlt{ text_only(qry_real_text(e.r)) });
        return true;

    case QExprKind::Name:
    {
        if (e.text == "table" && sc.has_table && !find_prop(sc, "table"))'''),
(r'''    case QExprKind::Binary:
    {
        if (e.text != "+")
        {
            why = "an expression with `" + e.text + "` is not text";
            return false;
        }''', r'''    case QExprKind::Binary:
    {
        // Arithmetic writes a number the app's values make: known at run time
        // only. (`2 + 3` used to list "2" then "3", as if it were text.)
        if (e.text != "+" || qry_type_of(e, sc, nullptr).k != QTy::String)
        {
            why = "`" + qry_expr_text(e) + "` is arithmetic: the hole writes the number it comes to, "
                  "which is not known at build time";
            return false;
        }'''),
]
