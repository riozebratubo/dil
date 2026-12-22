# One of the 2026-10-01 parser edits, kept as it was applied: `let xs:
# list<int>= [1]`, where the lexer reads `>=` as one token. The '>' that closes
# a type may be the first half of it when the type is a let's, and the `=`
# that follows is then already taken.
#
#   python tests/regress/fixes-1001/apply_parser_type_eq.py
import os

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))
path = os.path.join(root, "dil", "compiler", "dil_parser.cpp")
s = open(path, encoding="utf-8", newline="").read()
nl = "\r\n" if "\r\n" in s else "\n"


def once(old, new):
    global s
    old, new = old.replace("\n", nl), new.replace("\n", nl)
    assert s.count(old) == 1, (old[:60], s.count(old))
    s = s.replace(old, new)


def each(old, new, n):
    global s
    old, new = old.replace("\n", nl), new.replace("\n", nl)
    assert s.count(old) == n, (old[:60], s.count(old))
    s = s.replace(old, new)


once('''    Type parse_type(const char* what)
    {
        const std::string n = expect_ident(what);''',
     '''    // `eq_ok`: the type is a let's, so an `=` may follow it -- which the lexer
    // joins to a closing '>' when nothing is between them (`list<int>= [1]`).
    Type parse_type(const char* what, bool eq_ok = false)
    {
        const std::string n = expect_ident(what);''')
each('''            expect_punct(">");''', '''            close_angle(eq_ok);''', 5)
once('''    // enum Direction { Up, Down = 4 }
    EnumDecl enum_decl()''',
     '''    // The '>' that ends list<T>. For a let's type it may be the first half
    // of a `>=`: the `=` is then remembered as read, for accept_assign().
    void close_angle(bool eq_ok)
    {
        if (accept_punct(">"))
            return;
        if (eq_ok && is_punct(">="))
        {
            next();
            split_eq_ = true;
            return;
        }
        err(peek().loc, "expected '>'");
    }

    // The `=` before a let's value.
    bool accept_assign()
    {
        if (split_eq_)
        {
            split_eq_ = false;
            return true;
        }
        return accept_punct("=");
    }

    // enum Direction { Up, Down = 4 }
    EnumDecl enum_decl()''')
once('''                s->decl = parse_type("a type");
            if (accept_punct("="))''',
     '''                s->decl = parse_type("a type", true);
            if (accept_assign())''')
once('''                    d->decl = parse_type("a type");
                if (accept_punct("="))''',
     '''                    d->decl = parse_type("a type", true);
                if (accept_assign())''')
once('''    bool                      plain_strings_ = false;   // parsing a hole: its strings do not interpolate''',
     '''    bool                      plain_strings_ = false;   // parsing a hole: its strings do not interpolate
    bool                      split_eq_ = false;        // a let type's '>' was a `>=`: its `=` is read''')

open(path, "w", encoding="utf-8", newline="").write(s)
print("applied")
