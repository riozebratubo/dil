EDITS = [
(r'''std::string qry_cxx_value(const QExpr& e, const QScope& sc);
std::string qry_cxx_cond(const QExpr& e, const QScope& sc);''', r'''std::string qry_cxx_value(const QExpr& e, const QScope& sc);
std::string qry_cxx_cond(const QExpr& e, const QScope& sc);

// Whether `e`, of type `t`, is a condition -- a bool, a member of the instance,
// or an optional property on its own (true when set) -- with the diagnostic
// that says why not (`what`: "a `require`", "`and`", ...). The one rule the
// expressions and the sema share.
bool qry_condition_ok(const QExpr& e, const QTy& t, Diags* d, const char* what);

// A real literal as a hole writes it, and as the build checks it: the shortest
// text that reads back as the same double, always with a point or exponent.
std::string qry_real_text(double v);'''),
]
