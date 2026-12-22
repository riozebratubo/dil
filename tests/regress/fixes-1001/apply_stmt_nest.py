# One of the 2026-10-01 edits, kept as it was applied: statements nest less
# deep than expressions may, because MSVC counts an `if` and its block as two
# of the 128 nested blocks it takes (C1061).
import os
root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))

def edit(rel, pairs):
    path = os.path.join(root, rel)
    s = open(path, encoding="utf-8", newline="").read()
    nl = "\r\n" if "\r\n" in s else "\n"
    for old, new in pairs:
        old, new = old.replace("\n", nl), new.replace("\n", nl)
        assert s.count(old) == 1, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    open(path, "w", encoding="utf-8", newline="").write(s)

edit("dil/compiler/dil_parser.h", [
    ("""constexpr int kChainLimit    = 5000;
constexpr int kTernaryLimit  = 400;""",
     """constexpr int kChainLimit    = 5000;
constexpr int kTernaryLimit  = 400;
// Statements inside statements: an `if` in an `if` in a `for`. MSVC counts an
// `if` and its block as two of the 128 nested blocks it takes (C1061).
constexpr int kStmtNest      = 60;"""),
])
edit("dil/compiler/dil_parser.cpp", [
    ("""        Nest level(*this);
        if (too_deep("statements are"))
            return s;   // an Expr with no value, which sema skips
""",
     """        Nest level(*this);
        if (too_deep("statements are"))
            return s;   // an Expr with no value, which sema skips
        struct Count
        {
            int& n;
            explicit Count(int& x) : n(x) { ++n; }
            ~Count() { --n; }
        } inside(stmts_);
        if (stmts_ > kStmtNest)
        {
            give_up("statements are nested more than " + std::to_string(kStmtNest) + " deep");
            return s;
        }
"""),
    ("""    int                       ternaries_ = 0;        // `?:` in the else of `?:`, as deep as this one is""",
     """    int                       ternaries_ = 0;        // `?:` in the else of `?:`, as deep as this one is
    int                       stmts_     = 0;        // statements inside statements"""),
])
print("applied")
