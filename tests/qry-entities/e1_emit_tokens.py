# Hand the accessor spellings to every DIL_QRY_* macro dilc writes.
import sys
sys.path.insert(0, 'tools/gaps2')
from edlib import edit


def replace_once(p, o, n):
    edit(p, [(o, n)])


E = 'dil/compiler/dil_qry_emit.cpp'
replace_once(E,
 r'''            const std::string read = "DIL_QRY_READ(" + piece.text.substr(0, dot) + ", " +
                                     piece.text.substr(dot + 1) + ")";''',
 r'''            const std::string read = "DIL_QRY_READ(" + piece.text.substr(0, dot) + ", " +
                                     qry_read_tokens(piece.text.substr(dot + 1)) + ")";''')
replace_once(E,
 r'''                  << q.row_name() << ", " << g.member << ", " << spec << ", " << dflt << ", Conv);\n";''',
 r'''                  << q.row_name() << ", " << qry_read_tokens(g.member) << ", " << spec << ", " << dflt
                  << ", Conv);\n";''')
replace_once(E,
 r'''                   "(" + target + ", " + back->member + ", " + value + ");";''',
 r'''                   "(" + target + ", " + qry_write_tokens(back->member) + ", " + value + ");";''')
replace_once(E,
 r'''            return std::string("DIL_QRY_PUT_VALUE") + (maybe ? "_MAYBE" : "") + "(e, " + r.member +''',
 r'''            return std::string("DIL_QRY_PUT_VALUE") + (maybe ? "_MAYBE" : "") + "(e, " + qry_write_tokens(r.member) +''')
replace_once(E,
 r'''        return std::string(macro) + "(e, " + r.member + ", " + cell + ", " + dflt + ");";''',
 r'''        return std::string(macro) + "(e, " + qry_write_tokens(r.member) + ", " + cell + ", " + dflt + ");";''')
replace_once(E,
 r'''              << "        [](const Row& row_) { return DIL_QRY_READ(row_, " << q.model_key.v << "); });\n";''',
 r'''              << "        [](const Row& row_) { return DIL_QRY_READ(row_, " << qry_read_tokens(q.model_key.v)
              << "); });\n";''')

X = 'dil/compiler/dil_qry_expr.cpp'
replace_once(X,
 r'''            return "DIL_QRY_READ(" + e.text + ", " + e.member + ")";''',
 r'''            return "DIL_QRY_READ(" + e.text + ", " + qry_read_tokens(e.member) + ")";''')
replace_once(X,
 r'''                    has = "::dil::sql::qry::map::is_set(DIL_QRY_READ(" + other.text + ", " +
                          other.member + "))";''',
 r'''                    has = "::dil::sql::qry::map::is_set(DIL_QRY_READ(" + other.text + ", " +
                          qry_read_tokens(other.member) + "))";''')
print('ok')
