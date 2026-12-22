# `returns: list T[?]` and `returns: map K -> V[?]` --
# the AST, the parser, the names, and `use` handing them down.
import sys
sys.path.insert(0, 'tools/gaps2')
from edlib import edit

A = 'dil/compiler/dil_qry_ast.h'
edit(A, [
 ('''    Exists,        // bool exists: did the statement return a row
    Changes        // nothing but the outcome's `changes`, said out loud
};''',
  '''    Exists,        // bool exists: did the statement return a row
    Changes,       // nothing but the outcome's `changes`, said out loud
    Values,        // `list T`: std::vector<T> values, the first column of each row
    Pairs          // `map K -> V`: std::map<K, V> values, the first two columns
};'''),
 ('''bool        qreturns_is_rows(QReturns r);    // List or One
''',
  '''bool        qreturns_is_rows(QReturns r);    // List or One
bool        qreturns_is_values(QReturns r);  // Values or Pairs (the plan decisions 9-12)
'''),
 ('''    QOpt<int>               returns;     // QReturns
''',
  '''    QOpt<int>               returns;     // QReturns
    // `returns: list T?` / `returns: map K -> V?`: the types, beside `returns`.
    QColType                values_key = QColType::String;
    QColType                values_type = QColType::Int;
    bool                    values_optional = false;
'''),
])

P = 'dil/compiler/dil_qry_parser.cpp'
edit(P, [
 ('''    case QReturns::Changes:      return "changes";
    }''',
  '''    case QReturns::Changes:      return "changes";
    case QReturns::Values:       return "list T";
    case QReturns::Pairs:        return "map K -> V";
    }'''),
 ('''bool qreturns_is_rows(QReturns r)
{
    return r == QReturns::List || r == QReturns::One;
}''',
  '''bool qreturns_is_rows(QReturns r)
{
    return r == QReturns::List || r == QReturns::One;
}

bool qreturns_is_values(QReturns r)
{
    return r == QReturns::Values || r == QReturns::Pairs;
}

std::string qreturns_text(const QryQuery& q)
{
    const QReturns r = q.returns.set ? (QReturns)q.returns.v : QReturns::None;
    if (r == QReturns::Values)
        return std::string("list ") + qcol_type_name(q.values_type) + (q.values_optional ? "?" : "");
    if (r == QReturns::Pairs)
        return std::string("map ") + qcol_type_name(q.values_key) + " -> " + qcol_type_name(q.values_type) +
               (q.values_optional ? "?" : "");
    return qreturns_name(r);
}'''),
 ('''                const std::string shape = cur().text;
                const Loc         sloc  = cur().loc;
                next();
                if (shape != "scalar")
                {''',
  '''                const std::string shape = cur().text;
                const Loc         sloc  = cur().loc;
                next();

                // `list T[?]` and `map K -> V[?]`: `list`
                // alone is still rows.
                auto value_type = [&](QColType& t) {
                    if (cur().kind != Tok::Ident)
                        return false;
                    const std::string& n = cur().text;
                    if (n == "int")         t = QColType::Int;
                    else if (n == "real")   t = QColType::Real;
                    else if (n == "string") t = QColType::String;
                    else if (n == "bool")   t = QColType::Bool;
                    else if (n == "bytes")  t = QColType::Bytes;
                    else                    return false;
                    next();
                    return true;
                };
                if (shape == "list" && value_type(q.values_type))
                {
                    q.values_optional = eat_punct("?");
                    set_once(q.returns, (int)QReturns::Values, loc, kw);
                    continue;
                }
                if (shape == "map")
                {
                    if (!value_type(q.values_key))
                    {
                        err(cur().loc, "`returns: map` takes a key and a value type: `map string -> "
                                       "string`, the first two columns (int, real, string, bool or bytes)");
                        skip_item();
                        continue;
                    }
                    if (eat_punct("?"))
                    {
                        err(sloc, "a map's key cannot be optional: a NULL key reads as the type's zero");
                        skip_item();
                        continue;
                    }
                    if (!eat_punct("->") || !value_type(q.values_type))
                    {
                        err(cur().loc, "`returns: map K -> V`: expected -> and the value's type (int, real, "
                                       "string, bool or bytes, with ? for one that may be NULL)");
                        skip_item();
                        continue;
                    }
                    q.values_optional = eat_punct("?");
                    set_once(q.returns, (int)QReturns::Pairs, loc, kw);
                    continue;
                }
                if (shape != "scalar")
                {'''),
 ('''                        err(sloc, "`" + shape + "` is not a result shape; `returns:` is `list`, `one`, "
                                      "`exists`, `changes`, `none`, or `scalar int`, `scalar real`, "
                                      "`scalar string`, `scalar bool`");''',
  '''                        err(sloc, "`" + shape + "` is not a result shape; `returns:` is `list`, `one`, "
                                      "`exists`, `changes`, `none`, `scalar int`, `scalar real`, "
                                      "`scalar string`, `scalar bool`, `list T` or `map K -> V`");'''),
])

S = 'dil/compiler/dil_qry_sema.cpp'
edit(S, [
 ('''            if (src.returns.set)  returns = src.returns;''',
  '''            if (src.returns.set)
            {
                returns         = src.returns;
                values_key      = src.values_key;
                values_type     = src.values_type;
                values_optional = src.values_optional;
            }'''),
 ('''        q.returns.inherit(returns);''',
  '''        if (!q.returns.set && returns.set)
        {
            q.values_key      = values_key;
            q.values_type     = values_type;
            q.values_optional = values_optional;
        }
        q.returns.inherit(returns);'''),
 ('''        QOpt<int>               returns;''',
  '''        QOpt<int>               returns;
        QColType                values_key = QColType::String, values_type = QColType::Int;
        bool                    values_optional = false;'''),
])
print('ok')
