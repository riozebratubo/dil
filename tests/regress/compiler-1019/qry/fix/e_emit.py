EDITS = [
# -- write_expr
(r'''    // The statements that write what a hole's expression comes to: the branch
    // of `? :` that is taken, each side of `+`, and the text of a literal.
    void write_expr(std::ostringstream& o, const QryQuery& q, const QExpr& e, const QScope& sc,
                    const std::string& pad)
    {
        switch (e.kind)
        {
        case QExprKind::Str:
            write_pieces(o, q, e.frag, pad);
            break;
        case QExprKind::Int:
            o << pad << "a.text(\"" << e.i << "\");\n";
            break;
        case QExprKind::Ternary:
        {
            // A branch that writes nothing (the '' of `c ? '...' : ''`) is
            // left out, rather than emitted as an empty block.
            std::ostringstream yes, no;
            write_expr(yes, q, *e.b2, sc, pad + "    ");
            write_expr(no, q, *e.c, sc, pad + "    ");
            if (yes.str().empty() && no.str().empty())
                break;
            if (yes.str().empty())
            {
                o << pad << "if (!" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n"
                  << no.str() << pad << "}\n";
                break;
            }
            o << pad << "if (" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n" << yes.str()
              << pad << "}\n";
            if (!no.str().empty())
                o << pad << "else\n" << pad << "{\n" << no.str() << pad << "}\n";
            break;
        }
        case QExprKind::Binary:   // '+', which sema checked
            write_expr(o, q, *e.a, sc, pad);
            write_expr(o, q, *e.b2, sc, pad);
            break;
        case QExprKind::Member:   // Enum.Value
            o << pad << "a.text(" << cxx_string(e.member) << ");\n";
            break;''', r'''    // Whether a hole's expression writes nothing at all: the '' of
    // `c ? '...' : ''`, which is left out rather than emitted as an empty block.
    static bool writes_nothing(const QExpr& e)
    {
        if (e.kind == QExprKind::Str)
            return e.frag.empty();
        if (e.kind == QExprKind::Ternary)
            return writes_nothing(*e.b2) && writes_nothing(*e.c);
        return false;
    }

    // A hole the sema let through and this cannot write: the build stops in
    // the C++ compiler, with the expression named, rather than the statement
    // silently missing its text (dilc review 2026-10-19).
    static void internal_error(std::ostringstream& o, const QExpr& e)
    {
        std::string text = one_line(qry_expr_text(e));
        for (char& c : text)
            if (c == '"' || c == '\\')
                c = '\'';
        o << "#error \"dilc internal error: a {{ " << text << " }} it has no way to write\"\n";
    }

    // A number a hole writes: the value qry_cxx_value() computes (idiv, imod,
    // len() and the rest), as text, at run time.
    static bool write_number(std::ostringstream& o, const QExpr& e, const QScope& sc, const std::string& pad)
    {
        const QTy t = qry_type_of(e, sc, nullptr);
        if (t.k == QTy::Int)
            o << pad << "a.text(std::to_string(static_cast<long long>(" << qry_cxx_value(e, sc) << ")));\n";
        else if (t.k == QTy::Real)
            o << pad << "a.text(::dil::sql::qry::real_text(double(" << qry_cxx_value(e, sc) << ")));\n";
        else
            return false;
        return true;
    }

    // The statements that write what a hole's expression comes to: the branch
    // of `? :` that is taken, each side of a string `+`, the text of a literal,
    // and the value of arithmetic (dilc review 2026-10-19: `{{ n + 1 }}` wrote
    // n's text and then "1"; `{{ -n }}` and `{{ 1.5 }}` wrote nothing).
    void write_expr(std::ostringstream& o, const QryQuery& q, const QExpr& e, const QScope& sc,
                    const std::string& pad)
    {
        switch (e.kind)
        {
        case QExprKind::Str:
            write_pieces(o, q, e.frag, pad);
            break;
        case QExprKind::Int:
            o << pad << "a.text(\"" << e.i << "\");\n";
            break;
        case QExprKind::Real:
            o << pad << "a.text(" << cxx_string(qry_real_text(e.r)) << ");\n";
            break;
        case QExprKind::Ternary:
        {
            const bool        yes_empty = writes_nothing(*e.b2), no_empty = writes_nothing(*e.c);
            const std::string in        = pad + "    ";
            if (yes_empty && no_empty)
                break;
            if (yes_empty)
            {
                o << pad << "if (!" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n";
                write_expr(o, q, *e.c, sc, in);
                o << pad << "}\n";
                break;
            }
            o << pad << "if (" << qry_cxx_cond(*e.a, sc) << ")\n" << pad << "{\n";
            write_expr(o, q, *e.b2, sc, in);
            o << pad << "}\n";
            if (!no_empty)
            {
                o << pad << "else\n" << pad << "{\n";
                write_expr(o, q, *e.c, sc, in);
                o << pad << "}\n";
            }
            break;
        }
        case QExprKind::Binary:
            // Text `+` is written piece by piece; arithmetic is one number.
            if (e.text == "+" && qry_type_of(e, sc, nullptr).k == QTy::String)
            {
                write_expr(o, q, *e.a, sc, pad);
                write_expr(o, q, *e.b2, sc, pad);
            }
            else if (!write_number(o, e, sc, pad))
                internal_error(o, e);
            break;
        case QExprKind::Unary:
            if (!write_number(o, e, sc, pad))
                internal_error(o, e);
            break;
        case QExprKind::Member:
            if (sc.enums && std::any_of(sc.enums->begin(), sc.enums->end(),
                                        [&](const QryEnum& en) { return en.name == e.text; }))
                o << pad << "a.text(" << cxx_string(e.member) << ");\n";   // Enum.Value
            else if (!write_number(o, e, sc, pad))                          // x.length
                internal_error(o, e);
            break;'''),
(r'''                case QType::Bool:
                    o << pad << "a.text(::dil::sql::qry::val(" << m << ") ? \"1\" : \"0\");\n";
                    break;
                default:
                    break;
                }
            }
            else
                o << pad << "a.text(" << cxx_string(sc.table) << ");\n";   // `table`
            break;
        }
        default:
            break;
        }
    }''', r'''                case QType::Bool:
                    o << pad << "a.text(::dil::sql::qry::val(" << m << ") ? \"1\" : \"0\");\n";
                    break;
                default:
                    internal_error(o, e);
                    break;
                }
            }
            else if (e.text == "table" && sc.has_table)
                o << pad << "a.text(" << cxx_string(sc.table) << ");\n";   // `table`
            else
                internal_error(o, e);
            break;
        }
        default:
            internal_error(o, e);
            break;
        }
    }'''),
# -- update_first with its bind count (Q2-14)
(r'''        if (!q.update_first.empty())
            o << "    a.update_first(" << cxx_string(q.update_first) << ");\n";''', r'''        if (!q.update_first.empty())
            // With how many of the binds it takes: the runtime no longer
            // counts the ?N in the text (an odd `"` in a literal stopped it;
            // dilc review 2026-10-19).
            o << "    a.update_first(" << cxx_string(q.update_first) << ", " << q.update_first_binds << ");\n";'''),
# -- returning: the key goes back too (Q2-3)
(r'''                o << "    a.text(" << cxx_string(ret) << ");\n";
                rows_source(o, q, cache);
                o << "    return r;\n";
                return;''', r'''                o << "    a.text(" << cxx_string(ret) << ");\n";
                rows_source(o, q, cache);
                // The key the database gave goes back here too: `returning`
                // used to turn the write-back off (dilc review 2026-10-19).
                if (back && inst)
                    o << "    if (r.success && cols.key_left_out() && r.last_rowid != 0)\n        "
                      << put_back(row, "static_cast<int64_t>(r.last_rowid)") << "\n";
                o << "    return r;\n";
                return;'''),
# -- batch: each row's own rowid (Q2-2)
(r'''        if (back)
            o << "        if (cols.key_left_out())\n            back.push_back({ i, batch.last_rowid() });\n";''', r'''        // The rowid of THIS row's step, 0 when it inserted nothing (an upsert
        // that took the UPDATE branch): batch.last_rowid() kept the last
        // non-zero one, and handed it to the next row (dilc review 2026-10-19).
        if (back)
            o << "        if (cols.key_left_out() && batch.step_rowid() != 0)\n"
                 "            back.push_back({ i, batch.step_rowid() });\n";'''),
# -- Q2-15: a rewritten upsert's pair, on every path
(r'''        const QryQuery::Mapping& m = q.mapping;
        const Payload            p = payload(q);

        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";
        o << "    if (!run.ok())\n        return r;\n";
        if (p == Payload::Exists)''', r'''        const QryQuery::Mapping& m = q.mapping;
        const Payload            p = payload(q);

        if (!q.update_first.empty())
        {
            // A hand-written upsert rewritten for SQLite 3.22: its UPDATE and
            // INSERT run as a pair in execute() -- a Run of its own ran the
            // INSERT alone (dilc review 2026-10-19). Neither returns a row on
            // 3.22, which has no RETURNING.
            o << "\n    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
            if (p == Payload::Exists)
                o << "    r.exists = false;\n";
            return;
        }

        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";
        o << "    if (!run.ok())\n        return r;\n";
        if (p == Payload::Exists)'''),
(r'''        const bool        pairs = payload(q) == Payload::Pairs;
        const std::string nn    = "::dil::sql::qry::map::NoNull()";
        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";''', r'''        const bool        pairs = payload(q) == Payload::Pairs;
        const std::string nn    = "::dil::sql::qry::map::NoNull()";
        if (!q.update_first.empty())
        {
            // As rows_source(): the 3.22 pair, which returns no values.
            o << "\n    DilQ_::execute(db, a, r, clk, DilQ_::ScalarKind::None, nullptr, " << cache << ");\n";
            return;
        }
        o << "\n    DilQ_::Run run(db, a, r, clk, " << cache << ");\n";'''),
# -- Q1-5: run_text names the class from outside
(r'''        o << "    " << q.name << " q;\n";
        o << "    DilQ_::TextResult    out;\n";''', r'''        // Qualified: a block called like something run_text() declares (`q`,
        // the `DilQ_` alias) would otherwise not name the class (dilc review
        // 2026-10-19).
        o << "    ::" << opt_.ns << "::" << (q.group.empty() ? "" : q.group + "::") << q.name << " q;\n";
        o << "    DilQ_::TextResult    out;\n";'''),
]
