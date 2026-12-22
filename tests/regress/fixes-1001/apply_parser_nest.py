# One of the 2026-10-01 edits, kept as it was applied: the parser counts how
# deep it is and how long one chain of operators runs, and says so in words
# when a file goes past what the rest of dilc has stack for -- where there was
# a stack overflow and no message before. See dil/compiler/dil_stack.h.
#
#   python tests/regress/fixes-1001/apply_parser_nest.py
import os

root = os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..", ".."))


def edit(rel, pairs):
    path = os.path.join(root, rel)
    s = open(path, encoding="utf-8", newline="").read()
    nl = "\r\n" if "\r\n" in s else "\n"
    for old, new, n in pairs:
        old, new = old.replace("\n", nl), new.replace("\n", nl)
        assert s.count(old) == n, (rel, old[:70], s.count(old))
        s = s.replace(old, new)
    open(path, "w", encoding="utf-8", newline="").write(s)


edit("dil/compiler/dil_parser.h", [
    ('''// `css_colors`: the file is one of the controls DIL ships; see Expr::css_color.
File parse(const std::vector<Token>& toks, Diags& d, bool css_colors = false);''',
     '''// How deep a file may nest -- parentheses, `?:` in `?:`, blocks, `else if`,
// elements inside elements -- and how many operators one chain may string
// together (a + b + c + ...), before the parser refuses it. Sema and the
// emitter recurse as deep as the tree is, so these are what their stack has
// to hold: dilc's own run is on a thread made for kNestCompiling
// (dil_stack.h); anything else that parses -- the language server's own look
// at a file, on an ordinary thread -- gets the smaller default.
constexpr int kNestDefault   = 400;
constexpr int kNestCompiling = 2000;
constexpr int kChainLimit    = 20000;

// `css_colors`: the file is one of the controls DIL ships; see Expr::css_color.
File parse(const std::vector<Token>& toks, Diags& d, bool css_colors = false,
           int max_nest = kNestDefault);''', 1),
])

edit("dil/compiler/dil_parser.cpp", [
    ('''    Parser(const std::vector<Token>& toks, Diags& d, bool css_colors = false)
        : t_(toks), css_colors_(css_colors), d_(d) {}''',
     '''    Parser(const std::vector<Token>& toks, Diags& d, bool css_colors = false,
           int max_nest = kNestDefault)
        : t_(toks), css_colors_(css_colors), max_nest_(max_nest), d_(d) {}''', 1),

    # the counter and what happens past the limit
    ('''    // Skips to the next member boundary so one bad line does not cascade.
    void recover()''',
     '''    // One level of whatever nests, counted for as long as it is being parsed.
    struct Nest
    {
        Parser& p;
        explicit Nest(Parser& parser) : p(parser) { ++p.nest_; }
        ~Nest() { --p.nest_; }
    };

    // Whether this level is one too many. Said once, and then the rest of
    // the file is given up: every caller on the way back out finds the end
    // of the tokens and returns what it has.
    bool too_deep(const char* what)
    {
        if (nest_ <= max_nest_)
            return false;
        if (!gave_up_)
        {
            gave_up_ = true;
            d_.error(peek().loc, std::string(what) + " nested more than " + std::to_string(max_nest_) +
                                 " deep; dilc reads no further into this file. Split it: a function "
                                 "for part of an expression, a component for part of a tree");
        }
        i_ = t_.size() - 1;
        return true;
    }

    // Skips to the next member boundary so one bad line does not cascade.
    void recover()''', 1),

    ('''    void body(Element& el, Component* comp)
    {
        while (!at_end() && !is_punct("}"))''',
     '''    void body(Element& el, Component* comp)
    {
        Nest level(*this);
        if (too_deep("elements are"))
            return;
        while (!at_end() && !is_punct("}"))''', 1),

    ('''    StmtPtr stmt(Block* more = nullptr)
    {
        auto s = std::make_unique<Stmt>();
        s->loc = peek().loc;
''',
     '''    StmtPtr stmt(Block* more = nullptr)
    {
        auto s = std::make_unique<Stmt>();
        s->loc = peek().loc;

        Nest level(*this);
        if (too_deep("statements are"))
            return s;   // an Expr with no value, which sema skips
''', 1),

    ('''    ExprPtr expr() { return ternary(); }''',
     '''    ExprPtr expr()
    {
        Nest level(*this);
        if (too_deep("an expression is"))
            return make(ExprKind::Number, peek().loc);
        return ternary();
    }''', 1),

    ('''    ExprPtr binary(int min_prec)
    {
        ExprPtr lhs = unary();
        for (;;)
        {''',
     '''    ExprPtr binary(int min_prec)
    {
        ExprPtr lhs = unary();
        for (int chain = 0;; ++chain)
        {
            // a + b + c + ...: each operator is one more level of the tree
            // sema and the emitter walk, however flat it reads.
            if (chain > kChainLimit)
            {
                if (!gave_up_)
                {
                    gave_up_ = true;
                    d_.error(peek().loc, "one expression strings more than " + std::to_string(kChainLimit) +
                                         " operators together; dilc reads no further into this file. "
                                         "Build it in steps: a function, or a list joined");
                }
                i_ = t_.size() - 1;
                return lhs;
            }''', 1),

    ('''    ExprPtr unary()
    {
        if (is_punct("!") || is_punct("-"))
        {''',
     '''    ExprPtr unary()
    {
        Nest level(*this);
        if (too_deep("an expression is"))
            return make(ExprKind::Number, peek().loc);
        if (is_punct("!") || is_punct("-"))
        {''', 1),

    ('''        Parser  p(toks, d_, css_colors_);
        p.quiet_         = quiet_;''',
     '''        Parser  p(toks, d_, css_colors_, max_nest_);
        p.nest_          = nest_;   // a string in a hole in a string in a hole: still nesting
        p.quiet_         = quiet_;''', 1),

    ('''    bool                      css_colors_ = false;   // a control DIL ships: Expr::css_color''',
     '''    bool                      css_colors_ = false;   // a control DIL ships: Expr::css_color
    int                       max_nest_ = kNestDefault;   // see dil_parser.h
    int                       nest_     = 0;
    bool                      gave_up_  = false;     // too deep: said, and the file abandoned''', 1),

    ('''File parse(const std::vector<Token>& toks, Diags& d, bool css_colors)
{
    return Parser(toks, d, css_colors).run();
}''',
     '''File parse(const std::vector<Token>& toks, Diags& d, bool css_colors, int max_nest)
{
    return Parser(toks, d, css_colors, max_nest).run();
}''', 1),
])

edit("dil/compiler/dil_main.cpp", [
    ('''    out  = dilc::parse(toks, own, under_controls(path));''',
     '''    out  = dilc::parse(toks, own, under_controls(path), dilc::kNestCompiling);''', 1),
    ('''    dilc::File               file = dilc::parse(toks, own, under_controls(path));''',
     '''    dilc::File               file = dilc::parse(toks, own, under_controls(path), dilc::kNestCompiling);''', 1),
    ('''        const dilc::File file = dilc::parse(toks, diags);''',
     '''        const dilc::File file = dilc::parse(toks, diags, false, dilc::kNestCompiling);''', 1),
])
print("applied")
