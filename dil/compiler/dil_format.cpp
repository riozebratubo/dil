// DIL compiler: the formatter, `dilc --format`.
//
// Canonical, with one knob. Every token is copied out exactly as it was written
// -- a string, a regular expression, a `native { }` block, a comment -- so the
// only things that change are the spaces between tokens and the indentation in
// front of a line. Line breaks are the author's: nothing is joined, split or
// reflowed.
//
// The indentation of a line is its depth in blocks: a `{`, `[` or `(` that ends
// its line opens one, and the bracket that closes it closes it. A line that
// continues a statement -- inside a bracket opened earlier on a line that went
// on, or starting with an operator, or after a line that ended with one -- is
// moved by however far its statement's first line moved, so a ternary lined up
// under its condition stays lined up.
//
// Before anything is handed back, the result is lexed again and compared with
// the source token for token. A difference means a bug here; the source is
// returned unchanged and the error says where.

#include "dil_format.h"

#include "dil_lexer.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#ifdef _WIN32
#include <fcntl.h>
#include <io.h>
#endif

namespace fs = std::filesystem;

namespace dilc {
namespace {

bool is_punct(const Token& t, const char* p)
{
    return t.kind == Tok::Punct && t.text == p;
}

bool is_opener(const Token& t)
{
    return t.kind == Tok::Punct && (t.text == "{" || t.text == "(" || t.text == "[");
}

bool is_closer(const Token& t)
{
    return t.kind == Tok::Punct && (t.text == "}" || t.text == ")" || t.text == "]");
}

// Words after which a `-` is a sign and a `(` is not a call.
const std::set<std::string>& keywords()
{
    static const std::set<std::string> k = { "return", "if",     "else",  "while", "for",   "in",
                                             "of",     "let",    "var",   "const", "case",  "switch",
                                             "typeof", "new",    "delete", "throw", "do",   "catch" };
    return k;
}

// The type words that take `<T>`: `list<string>`, `model<Row>`, `object<app::Tag>`.
const std::set<std::string>& generic_words()
{
    static const std::set<std::string> k = { "list", "model", "object", "map", "table", "tree", "vector",
                                             "set" };
    return k;
}

// Operators that take a value on each side: a space either side of them.
bool binary_op(const std::string& p)
{
    static const std::set<std::string> k = { "&&", "||", "==", "!=", "<=", ">=", "<", ">", "+", "-",
                                             "*",  "/",  "%",  "=",  "+=", "-=", "*=", "/=", "=>", "<=>",
                                             "->", "|",  "&",  "?",  "^",  "<<", "|=", "&=", "^=", "<<=",
                                             // JavaScript's, which the lexer reads since 2026-10-28:
                                             // a line ending with one carries on (dilc review
                                             // 2026-10-28b: the next line lost its indent).
                                             "??", "**", "**=", "%=", "&&=", "||=", "??=" };
    return k.count(p) != 0;
}

// What a line may end with and still be one statement with the next.
bool continues_after(const Token& t)
{
    return t.kind == Tok::Punct && t.text != "," && t.text != ";" && t.text != ":" &&
           (binary_op(t.text) || t.text == ".");
}

// What a line may start with when it carries on the one before.
bool continues_before(const Token& t)
{
    if (t.kind != Tok::Punct)
        return false;
    const std::string& p = t.text;
    return p == "?" || p == ":" || p == "." || p == "&&" || p == "||" || p == "+" || p == "*" ||
           p == "/" || p == "%" || p == "==" || p == "!=" || p == "<" || p == ">" || p == "<=" ||
           p == ">=" || p == "|" || p == "&" || p == "->" || p == "=>" || p == "^" || p == "<<" || p == "??" ||
           p == "**";
}

// Where a token sits, read back: a value has ended and an operator may follow.
bool value_end(const Token& t)
{
    switch (t.kind)
    {
    case Tok::Ident:  return keywords().count(t.text) == 0;
    case Tok::Number:
    case Tok::String:
    case Tok::Regex:  return true;
    case Tok::Punct:  return t.text == ")" || t.text == "]";
    default:          return false;
    }
}

int columns(const std::string& s, size_t from, size_t to)
{
    int c = 0;
    for (size_t k = from; k < to; ++k)
        c += s[k] == '\t' ? 4 - (c % 4) : 1;
    return c;
}

struct Line
{
    std::vector<size_t> toks;           // into the token list, in order
    bool                blank   = false;   // a blank line goes before it
    int                 orig    = 0;       // its indentation in the source
};

// A token as it goes out: its text, the spaces before it, and where it was.
struct Piece
{
    std::string text;
    int         pad      = 0;    // spaces before it: 0 or 1, more once aligned
    int         orig_col = -1;   // its column in the source
    int         orig_gap = -1;   // the spaces before it in the source; -1 after a line break
};

// One line, laid out: the code as pieces, and a comment at its end kept apart
// so that a run of lines whose comments lined up still line up.
struct OutLine
{
    bool               blank  = false;
    int                indent = 0;
    int                orig   = 0;      // its indentation in the source
    std::vector<Piece> pieces;
    std::string        comment;         // a trailing comment, or empty
    int                gap    = 1;      // spaces before the comment in the source
    int                column = -1;     // where the comment started in the source
    bool               multi  = false;  // holds a token that runs over lines

    // Where piece k starts once laid out, counting the pads given so far.
    int start_of(size_t k) const
    {
        int c = indent;
        for (size_t j = 0; j <= k && j < pieces.size(); ++j)
        {
            c += pieces[j].pad;
            if (j < k)
                c += (int)pieces[j].text.size();
        }
        return c;
    }

    std::string code() const
    {
        std::string s((size_t)indent, ' ');
        for (const Piece& p : pieces)
        {
            s += std::string((size_t)p.pad, ' ');
            s += p.text;
        }
        return s;
    }
};

class Formatter
{
public:
    Formatter(const std::string& s, const std::vector<Token>& toks, const FormatOptions& opt)
        : s_(s), t_(toks), w_(opt.indent < 0 ? 0 : opt.indent) {}

    std::string run()
    {
        split_lines();
        std::vector<OutLine> out;
        out.reserve(lines_.size());
        for (const Line& l : lines_)
            out.push_back(lay_out(l));
        align_columns(out);
        align_comments(out);

        std::string r;
        for (const OutLine& o : out)
        {
            if (o.blank)
                r += "\n";
            const std::string code = o.code();
            r += code;
            if (!o.comment.empty())
            {
                if (!o.pieces.empty())
                    r += std::string((size_t)std::max(1, o.gap), ' ');
                r += o.comment;
            }
            r += "\n";
        }
        return r;
    }

private:
    std::string text(size_t i) const { return s_.substr(t_[i].begin, t_[i].end - t_[i].begin); }

    int end_line(size_t i) const
    {
        const Token& t = t_[i];
        return t.loc.line + (int)std::count(s_.begin() + (long)t.begin, s_.begin() + (long)t.end, '\n');
    }

    void split_lines()
    {
        int last = 0;
        for (size_t i = 0; i < t_.size(); ++i)
        {
            if (t_[i].kind == Tok::End)
                break;
            const int first = t_[i].loc.line;
            if (lines_.empty() || first > last)
            {
                Line l;
                l.blank = !lines_.empty() && first - last > 1;
                size_t b = t_[i].begin;
                while (b > 0 && s_[b - 1] != '\n')
                    --b;
                l.orig = columns(s_, b, t_[i].begin);
                lines_.push_back(l);
            }
            lines_.back().toks.push_back(i);
            last = std::max(last, end_line(i));
        }
    }

    // The tokens of a line that are code: all but a comment at its end.
    size_t code_count(const Line& l) const
    {
        size_t n = l.toks.size();
        while (n > 0 && t_[l.toks[n - 1]].kind == Tok::Comment)
            --n;
        return n;
    }

    OutLine lay_out(const Line& l)
    {
        OutLine o;
        o.blank = l.blank;

        const size_t ncode = code_count(l);
        const Token& first = t_[l.toks[0]];

        // How deep this line sits: a level inside the innermost block still
        // open once the line's leading closers have shut theirs, counted from
        // the line that block opened on. So a block opened inside a bracket
        // that went on over lines (`Rectangle { height: 40` and then children)
        // is a level in from its own line, wherever that line sits.
        size_t open_now = stack_.size();
        for (size_t k = 0; k < ncode && is_closer(t_[l.toks[k]]) && open_now > 0; ++k)
            --open_now;
        const Open* blk = nullptr;
        for (size_t q = open_now; q-- > 0;)
            if (stack_[q].block)
            {
                blk = &stack_[q];
                break;
            }
        int base = blk ? blk->line_indent + w_ : 0;
        // A `case` sits a level inside its `switch`, and what follows it a
        // level further: `switch (b) {` / `    case Ok:` / `        accept()`.
        if (blk && blk == &stack_.back() && blk->sw && !(ncode > 0 && (case_label(first) || is_closer(first))))
            base += w_;

        // Whether it carries on the statement before it.
        const bool in_inline = !stack_.empty() && !stack_.back().block;
        bool cont = in_inline || after_op_;
        if (!cont && ncode > 0 && continues_before(first))
            cont = true;
        if (ncode > 0 && is_closer(first) && !in_inline)
            cont = false;
        // A brace on a line of its own, after `onClicked:` or `else`, opens its
        // block level with the line it belongs to.
        if (ncode > 0 && is_punct(first, "{") && !in_inline)
            cont = false;
        // `function f() -> int` / `reads(a, b)` / `native { ... }`: a native
        // function's reads, and its body, on lines of their own.
        if (ncode > 0 && first.kind == Tok::Ident && first.text == "reads")
            cont = true;
        if (ncode > 0 && first.kind == Tok::Ident && first.text == "native" && prev_reads_)
            cont = true;
        // `height: a - b` / `- c`: a sign starting a line carries the sum on,
        // unless the line before ended where a value starts (`[`, `,`, ...).
        if (ncode > 0 && first.kind == Tok::Punct && (first.text == "-" || first.text == "+") &&
            have_prev_ && !(prev_end_.kind == Tok::Punct &&
                            (prev_end_.text == "," || prev_end_.text == "[" || prev_end_.text == "(" ||
                             prev_end_.text == "{" || prev_end_.text == ";" || prev_end_.text == ":")))
            cont = true;

        int indent = base;
        // A line that starts by closing brackets is level with the line the
        // outermost of them opened on: `}` under its `Item {`, and `}` under
        // `Text { color: c;` when the members went on below it.
        if (ncode > 0 && is_closer(first) && open_now < stack_.size())
        {
            cont   = false;
            indent = stack_[open_now].line_indent;
        }
        else if (cont && have_anchor_)
        {
            if (l.orig > anchor_orig_)
                indent = std::max(0, l.orig + (anchor_new_ - anchor_orig_));
            else
                indent = anchor_new_ + w_;
        }
        // The body of a braceless `if (x)` / `else` / `for (...)`: a level in
        // from its head, and a statement of its own.
        if (prev_head_ && ncode > 0 && !in_inline && !is_punct(first, "{") && !is_closer(first))
        {
            indent = head_indent_ + w_;
            cont   = false;
        }
        if (!(cont && have_anchor_) && ncode > 0)
        {
            have_anchor_ = true;
            anchor_orig_ = l.orig;
            anchor_new_  = indent;
            pending_.clear();
        }

        // What a block opened on this line counts its level from: this line,
        // unless it carries an expression on (`if a ||` / `   b {`), when the
        // block belongs to the statement and counts from where that starts.
        // A member line inside a `{` that went on (`Rectangle { height: 40` /
        // `Animation {`) is a line of its own for this.
        const bool member_line = in_inline && stack_.back().open == '{';
        cur_indent_ = cont && have_anchor_ && !member_line ? anchor_new_ : indent;
        generic_    = 0;
        line_first_ = l.toks[0];
        o.indent    = indent;
        o.orig      = l.orig;
        for (size_t k = 0; k < ncode; ++k)
        {
            const size_t i = l.toks[k];
            // A line that starts with a sign starts with a value -- unless it
            // carries on the line before, where the sign is the operator.
            if (k == 0 && first.kind == Tok::Punct &&
                (first.text == "!" || ((first.text == "-" || first.text == "+" || first.text == "++" ||
                                        first.text == "--") && !cont)))
                unary_.insert(i);
            // A ternary broken before its `?` or its `:`: the line's first
            // token is never asked about by space_between(), so it is counted here.
            if (k == 0 && first.kind == Tok::Punct && first.text == "?")
                ++pending_here();
            if (k == 0 && first.kind == Tok::Punct && first.text == ":" && pending_here() > 0)
                --pending_here();
            Piece p;
            p.text = text(i);
            if (k > 0 && (space_between(l.toks[k - 1], i, k + 1 < ncode ? l.toks[k + 1] : (size_t)-1) ||
                          would_merge(l.toks[k - 1], i)))
                p.pad = 1;
            if (p.text.find('\n') != std::string::npos)
                o.multi = true;
            size_t b = t_[i].begin;
            while (b > 0 && s_[b - 1] != '\n')
                --b;
            p.orig_col = columns(s_, b, t_[i].begin);
            if (k > 0)
            {
                int    gap = 0;
                size_t q   = t_[l.toks[k - 1]].end;
                for (; q < t_[i].begin && s_[q] != '\n'; ++q)
                    gap += s_[q] == '\t' ? 4 : 1;
                p.orig_gap = q < t_[i].begin ? -1 : gap;
            }
            o.pieces.push_back(std::move(p));
            track(i, k + 1 == ncode);
        }

        // A comment at the end of the line (or the whole line, when that is
        // all it is) is kept apart, with the gap it had.
        if (ncode < l.toks.size())
        {
            std::string c;
            for (size_t k = ncode; k < l.toks.size(); ++k)
            {
                if (!c.empty())
                    c += ' ';
                c += text(l.toks[k]);
            }
            if (c.find('\n') != std::string::npos)
                o.multi = true;
            if (ncode == 0)
            {
                // A line that is only a comment sits where code would.
                o.indent = cont && have_anchor_ ? indent : base;
                Piece p;
                p.text = c;
                o.pieces.push_back(std::move(p));
            }
            else
            {
                o.comment         = c;
                const size_t prev = l.toks[ncode - 1];
                const size_t cmt  = l.toks[ncode];
                int          gap  = 0;
                for (size_t b = t_[prev].end; b < t_[cmt].begin && s_[b] != '\n'; ++b)
                    gap += s_[b] == '\t' ? 4 : 1;
                o.gap = std::max(1, gap);
                size_t b = t_[cmt].begin;
                while (b > 0 && s_[b - 1] != '\n')
                    --b;
                o.column = columns(s_, b, t_[cmt].begin);
            }
        }

        // `list<Mood>` ends with a `>` that closes a type, not one that compares.
        // A binding whose value starts on the next line (`isRow:` and then
        // the value) carries on too -- a `case 1:` does not.
        if (ncode > 0)
        {
            prev_reads_ = first.kind == Tok::Ident && first.text == "reads";
            prev_end_   = t_[l.toks[ncode - 1]];
            have_prev_  = true;
        }
        if (ncode > 0)
        {
            const size_t last = l.toks[ncode - 1];
            after_op_ = (continues_after(t_[last]) && !angle_.count(last)) ||
                        (is_punct(t_[last], ":") && !case_label(first));
            prev_head_   = braceless_head(l, ncode);
            head_indent_ = o.indent;
        }
        return o;
    }

    // The bracket stack and the ternaries in flight, as a token goes by.
    void track(size_t i, bool last_on_line)
    {
        const Token& t = t_[i];
        if (is_opener(t))
        {
            // `states [ open : { ... } ]`: a state's colon is spaced like a
            // component's, so the bracket that holds them is marked.
            const bool states = t.text == "[" && i > 0 && t_[i - 1].kind == Tok::Ident &&
                                (t_[i - 1].text == "states" || t_[i - 1].text == "transitions");
            Open e{ t.text[0], last_on_line, states };
            e.line_indent = cur_indent_;
            e.sw = t.text == "{" && opens_switch(i);
            stack_.push_back(e);
            return;
        }
        if (is_closer(t))
        {
            if (!stack_.empty())
                stack_.pop_back();
            if (pending_.size() > stack_.size() + 1)
                pending_.resize(stack_.size() + 1);
            return;
        }
        if (t.kind == Tok::Punct && (t.text == ";" || t.text == ","))
        {
            if (pending_.size() > stack_.size())
                pending_[stack_.size()] = 0;
        }
    }

    int& pending_here()
    {
        if (pending_.size() <= stack_.size())
            pending_.resize(stack_.size() + 1, 0);
        return pending_[stack_.size()];
    }

    bool adjacent(size_t a, size_t b) const { return t_[a].end == t_[b].begin; }

    // Two tokens written with nothing between them that the lexer would read
    // as something else: `- -x` as `--x`, `/` and `/` as a comment. Unless
    // they were written that way already, a space keeps them apart.
    bool would_merge(size_t a, size_t b) const
    {
        const Token& A = t_[a];
        const Token& B = t_[b];
        if (A.kind != Tok::Punct || B.kind != Tok::Punct || adjacent(a, b))
            return false;
        const std::string j = A.text + B.text;
        static const char* const kGlue[] = { "<=>", "===", "!==", "&&", "||", "==", "!=", "<=", ">=",
                                             "->",  "..",  "+=",  "-=", "*=", "/=", "=>", "++", "--",
                                             "//",  "/*",  "*/",  "<<", "|=", "&=", "^=", ">>",
                                             "**",  "??",  "?.",  "%=" };
        for (const char* g : kGlue)
        {
            const size_t n = std::char_traits<char>::length(g);
            for (size_t at = A.text.size() > n ? A.text.size() - n + 1 : 0; at < A.text.size(); ++at)
                if (j.compare(at, n, g) == 0)
                    return true;
        }
        return false;
    }

    // Whether a space goes between tokens a and b, which are next to each
    // other on one line; n is the token after b, or -1.
    bool space_between(size_t a, size_t b, size_t n)
    {
        const Token& A = t_[a];
        const Token& B = t_[b];
        const bool   pa = A.kind == Tok::Punct, pb = B.kind == Tok::Punct;
        const std::string& x = A.text;
        const std::string& y = B.text;

        if (A.kind == Tok::Comment || B.kind == Tok::Comment)
            return true;

        // `ease-in-out`: a word with hyphens, which the lexer reads as names
        // and minus signs and the parser puts back together from how close
        // they sit. Written tight between two names, a `-` stays tight.
        if (pb && y == "-" && A.kind == Tok::Ident && adjacent(a, b) && n != (size_t)-1 &&
            t_[n].kind == Tok::Ident && adjacent(b, n))
        {
            hyphen_.insert(b);
            return false;
        }
        if (pa && x == "-" && hyphen_.count(a))
            return false;

        // A sign, a `!` or a prefix `++`: tight against what it applies to,
        // decided before anything returns, since `(-5)` asks about the sign
        // on its way out of the `(` rule below.
        bool postfix = false;
        if (pb && (y == "!" || y == "~" || y == "-" || y == "+" || y == "++" || y == "--"))
        {
            postfix = (y == "++" || y == "--") && value_end(A);
            if (!postfix && (y == "!" || y == "~" || !value_end(A)))
                unary_.insert(b);
        }

        // `a >> b`, `a >>> b`, `x >>= 1`: the lexer's separate '>'s, written
        // tight, are one operator (outside a type's angle brackets).
        if (pa && pb && x == ">" && (y == ">" || y == ">=") && adjacent(a, b) && generic_ == 0)
            return false;

        // `app::Tag`: C++'s scope, two colons the lexer reads apart.
        if (pa && pb && x == ":" && y == ":" && adjacent(a, b))
        {
            scope_.insert(a);
            scope_.insert(b);
            return false;
        }
        // Two colons written apart stay apart: put together they would read as
        // the scope above on the next run, which then tightened what follows
        // (`a: : b` came out `a:: b`, then `a::b`; dilc review 2026-10-28).
        if (pa && pb && x == ":" && y == ":")
            return true;
        if (pa && x == ":" && scope_.count(a))
            return false;
        if (pb && y == ":" && n != (size_t)-1 && is_punct(t_[n], ":") && adjacent(b, n))
            return false;

        // `list<string>`: a type's angle brackets.
        if (pb && y == "<" && A.kind == Tok::Ident && generic_words().count(x) && adjacent(a, b))
        {
            ++generic_;
            angle_.insert(b);
            return false;
        }
        if (pa && x == "<" && angle_.count(a))
            return false;
        if (pb && y == ">" && generic_ > 0)
        {
            --generic_;
            angle_.insert(b);
            return false;
        }

        // A sign or a `!`: tight against what it applies to.
        if (unary_.count(a))
            return false;

        if (pb && (y == ")" || y == "]" || y == "," || y == ";" || y == "." || y == ".."))
            return false;
        if (pa && (x == "(" || x == "[" || x == "." || x == ".."))
            return false;
        // `a?.b` and `a?.[i]`: the lexer's one `?.` token, tight on both sides
        // like a `.`; `a ?? b` is spaced like any binary operator (the parser
        // reads both since 2026-10-19).
        if ((pb && y == "?.") || (pa && x == "?."))
            return false;
        // The same written as two tokens by an older lexer: kept tight.
        if (pb && y == "?" && n != (size_t)-1 && is_punct(t_[n], ".") && adjacent(b, n))
            return false;
        if (pa && pb && x == "?" && y == "?" && adjacent(a, b))
            return false;
        if (pa && x == "?" && pb && y == "." && adjacent(a, b))
            return false;

        if (pb && y == ":")
        {
            // The second half of a ternary, or a binding's colon.
            int& p = pending_here();
            if (p > 0)
            {
                --p;
                return true;
            }
            // `Card : Rectangle {`, a component's own line, at the top.
            if (stack_.empty() && a == line_first_ && A.kind == Tok::Ident)
                return true;
            // ...and a state's, `open : {` and `ringing when root.alarm : {`.
            if (!stack_.empty() && stack_.back().states)
                return true;
            return false;
        }
        if (pb && y == "?")
        {
            ++pending_here();
            return true;
        }

        if (postfix)
            return false;
        if (pa && pb && x == "{" && y == "}")
            return false;   // `{}`

        if (pb && y == "(")
            return !(value_end(A) || (A.kind == Tok::Ident && !keywords().count(x)));
        if (pb && y == "[")
            return !value_end(A) || (A.kind == Tok::Ident && (x == "states" || x == "transitions"));

        // Two operators side by side with nothing between could read as one.
        return true;
    }

    // Alignment the author wrote: consecutive lines, at one indentation, that
    // each have a token in the same source column, at least one of them with
    // more than one space before it. Such a run stays lined up, at the
    // tightest column that lines it up; a lone token with extra spaces before
    // it gets one. Columns are taken left to right, so what an earlier column
    // moved is counted when a later one is lined up.
    void align_columns(std::vector<OutLine>& out)
    {
        std::set<int> cols;
        for (const OutLine& o : out)
            if (!o.multi)
                for (size_t k = 1; k < o.pieces.size(); ++k)
                    if (o.pieces[k].pad == 1 && o.pieces[k].orig_gap >= 2)
                        cols.insert(o.pieces[k].orig_col);

        auto at_column = [](const OutLine& o, int col) -> int {
            for (size_t k = 1; k < o.pieces.size(); ++k)
                if (o.pieces[k].orig_col == col && o.pieces[k].orig_gap >= 1 && o.pieces[k].pad >= 1)
                    return (int)k;
            return -1;
        };

        for (const int col : cols)
        {
            size_t i = 0;
            while (i < out.size())
            {
                const int ki = out[i].multi ? -1 : at_column(out[i], col);
                if (ki < 0)
                {
                    ++i;
                    continue;
                }
                size_t j = i + 1;
                while (j < out.size() && !out[j].blank && !out[j].multi && out[j].orig == out[i].orig &&
                       out[j].indent == out[i].indent && at_column(out[j], col) >= 0)
                    ++j;

                bool wide   = false;
                int  target = 0;
                for (size_t k = i; k < j; ++k)
                {
                    const int    kk = at_column(out[k], col);
                    const Piece& p  = out[k].pieces[(size_t)kk];
                    wide = wide || p.orig_gap >= 2;
                    // Never left of where the author put it (moved with its
                    // line), and never so far left that it touches its neighbour.
                    target = std::max(target, out[k].start_of((size_t)kk) - p.pad + 1);
                    target = std::max(target, col + (out[k].indent - out[k].orig));
                }
                if (wide && j - i > 1)
                    for (size_t k = i; k < j; ++k)
                    {
                        const int kk = at_column(out[k], col);
                        Piece&    p  = out[k].pieces[(size_t)kk];
                        p.pad        = target - (out[k].start_of((size_t)kk) - p.pad);
                    }
                i = j;
            }
        }
    }

    // A comment run: consecutive lines whose comments started in one column
    // keep starting in one column, the narrowest gap of the run after the
    // longest code. A lone comment keeps the gap it had.
    void align_comments(std::vector<OutLine>& out)
    {
        auto   code_size = [](const OutLine& o) { return o.code().size(); };
        size_t i         = 0;
        while (i < out.size())
        {
            if (out[i].comment.empty() || out[i].multi || out[i].pieces.empty())
            {
                ++i;
                continue;
            }
            size_t j = i + 1;
            while (j < out.size() && !out[j].blank && !out[j].comment.empty() && !out[j].multi &&
                   !out[j].pieces.empty() && out[j].column == out[i].column)
                ++j;
            if (j - i > 1)
            {
                size_t longest = 0;
                int    gap     = 1 << 20;
                for (size_t k = i; k < j; ++k)
                {
                    longest = std::max(longest, code_size(out[k]));
                    gap     = std::min(gap, out[k].gap);
                }
                for (size_t k = i; k < j; ++k)
                    out[k].gap = (int)(longest - code_size(out[k])) + std::max(1, gap);
            }
            i = j;
        }
    }

    struct Open
    {
        char open;
        bool block;            // it ended its line: what follows is indented a level
        bool states = false;   // the `[` of `states [ ... ]`
        bool sw     = false;   // the `{` of `switch (x) { ... }`
        int  line_indent = 0;  // where the line it opened on starts, laid out
    };

    // `if (x)`, `for (...)`, `while (x)` or `else` with no brace: the next line
    // is its body, a level in.
    bool braceless_head(const Line& l, size_t ncode) const
    {
        size_t k = 0;
        while (k < ncode && is_closer(t_[l.toks[k]]))
            ++k;
        if (k >= ncode)
            return false;
        const Token& head = t_[l.toks[k]];
        const Token& last = t_[l.toks[ncode - 1]];
        if (head.kind != Tok::Ident)
            return false;
        if (head.text == "else" && last.kind == Tok::Ident && last.text == "else")
            return true;
        size_t cond = k + 1;   // where the condition's `(` must be
        if (head.text == "else")
        {
            if (ncode - k < 2 || t_[l.toks[k + 1]].text != "if")
                return false;
            cond = k + 2;
        }
        else if (head.text != "if" && head.text != "for" && head.text != "while")
            return false;
        // The line has to end with the `)` that closes the head's own `(`:
        // `if (a) b()` ends with b's, and has its body already.
        if (!is_punct(last, ")") || cond >= ncode || !is_punct(t_[l.toks[cond]], "("))
            return false;
        int depth = 0;
        for (size_t q = cond; q < ncode; ++q)
        {
            const Token& t = t_[l.toks[q]];
            if (is_opener(t))
                ++depth;
            else if (is_closer(t) && --depth == 0)
                return q == ncode - 1;
        }
        return false;
    }

    static bool case_label(const Token& t)
    {
        return t.kind == Tok::Ident && (t.text == "case" || t.text == "default");
    }

    // Whether the `{` at i is a switch's: `switch (x) {`, or `switch x {`.
    bool opens_switch(size_t i) const
    {
        int depth = 0;
        for (size_t k = i; k-- > 0;)
        {
            const Token& t = t_[k];
            if (t.kind == Tok::Punct && (t.text == ")" || t.text == "]"))
                ++depth;
            else if (t.kind == Tok::Punct && (t.text == "(" || t.text == "["))
                --depth;
            else if (depth == 0 && t.kind == Tok::Punct && (t.text == "{" || t.text == "}" || t.text == ";"))
                return false;
            if (depth == 0 && t.kind == Tok::Ident && t.text == "switch")
                return true;
            if (depth < 0 || t.loc.line < t_[i].loc.line - 2)
                return false;
        }
        return false;
    }

    const std::string&        s_;
    const std::vector<Token>& t_;
    int                       w_;
    std::vector<Line>         lines_;
    std::vector<Open>         stack_;
    std::vector<int>          pending_;   // ternaries waiting for their ':', per depth
    std::set<size_t>          unary_, scope_, angle_, hyphen_;
    int                       generic_     = 0;
    size_t                    line_first_  = 0;
    int                       cur_indent_  = 0;       // the line being laid out
    bool                      prev_reads_  = false;   // the line before was a `reads(...)`
    bool                      prev_head_   = false;   // ...a braceless `if (x)`, `else`, `for (...)`
    int                       head_indent_ = 0;       // ...and where it was laid out
    bool                      have_prev_   = false;
    Token                     prev_end_;              // the last code token of the line before
    bool                      after_op_    = false;
    bool                      have_anchor_ = false;
    int                       anchor_orig_ = 0;
    int                       anchor_new_  = 0;
};

bool same_tokens(const std::vector<Token>& a, const std::vector<Token>& b, std::string* where)
{
    size_t i = 0, j = 0;
    for (;;)
    {
        const bool ea = i >= a.size() || a[i].kind == Tok::End;
        const bool eb = j >= b.size() || b[j].kind == Tok::End;
        if (ea || eb)
        {
            if (ea != eb && where)
                *where = "the token count changed";
            return ea == eb;
        }
        if (a[i].kind != b[j].kind || a[i].text != b[j].text || a[i].unit != b[j].unit ||
            a[i].flags != b[j].flags)
        {
            if (where)
                *where = "line " + std::to_string(a[i].loc.line) + ": '" + a[i].text + "' became '" +
                         b[j].text + "'";
            return false;
        }
        ++i;
        ++j;
    }
}

bool read_file(const fs::path& p, std::string& out)
{
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    return true;
}

} // namespace

FormatKind format_kind_of(const std::string& path)
{
    // The extension by hand: fs::u8path threw (and dilc aborted) on a path in
    // the process's code page that is not UTF-8 (dilc review 2026-10-19 T-14).
    const size_t slash = path.find_last_of("/\\");
    const size_t dot   = path.find_last_of('.');
    std::string  ext   = dot != std::string::npos && (slash == std::string::npos || dot > slash)
                             ? path.substr(dot) : std::string();
    for (char& c : ext)
        c = (char)std::tolower((unsigned char)c);
    if (ext == ".req")
        return FormatKind::Req;
    if (ext == ".qry")
        return FormatKind::Qry;
    if (ext == ".nav")
        return FormatKind::Nav;
    return FormatKind::Dil;
}

std::string format_text(const std::string& src, FormatKind kind, const FormatOptions& opt, std::string* error)
{
    // Worked on without the carriage returns and the byte order mark, both put
    // back at the end exactly as they were.
    const bool  bom  = src.size() >= 3 && (unsigned char)src[0] == 0xEF && (unsigned char)src[1] == 0xBB &&
                       (unsigned char)src[2] == 0xBF;

    // Deleting every '\r' and putting one back before every '\n' is only
    // byte-exact when the file's endings are uniform. A bare CR inside a
    // string literal, or one stray CRLF in an otherwise-LF file, would have
    // string VALUES rewritten -- a silent data change the token round-trip
    // guard below cannot see, because it compares the CR-stripped texts
    // (dilc review 2026-10-18). Such a file is left exactly as it is.
    bool has_crlf = false, has_bare_lf = false, has_lone_cr = false;
    for (size_t k = bom ? 3 : 0; k < src.size(); ++k)
    {
        if (src[k] == '\r')
        {
            if (k + 1 < src.size() && src[k + 1] == '\n')
                has_crlf = true;
            else
                has_lone_cr = true;
        }
        else if (src[k] == '\n' && (k == (bom ? 3u : 0u) || src[k - 1] != '\r'))
            has_bare_lf = true;
    }
    if (has_lone_cr || (has_crlf && has_bare_lf))
    {
        if (error)
            *error = "it mixes line endings, or holds a carriage return outside one; "
                     "formatting would rewrite string contents, so it is left as it is";
        return src;
    }
    const bool  crlf = has_crlf;
    std::string s;
    s.reserve(src.size());
    for (size_t k = bom ? 3 : 0; k < src.size(); ++k)
        if (src[k] != '\r')
            s.push_back(src[k]);

    const bool         multiline = kind == FormatKind::Qry;
    Diags              d("<format>");
    std::vector<Token> toks = lex(s, d, multiline, true);
    if (d.failed())
    {
        if (error)
            *error = "it does not lex cleanly, so it is left as it is";
        return src;
    }
    if (toks.empty() || toks[0].kind == Tok::End)
        return src;

    Formatter   f(s, toks, opt);
    std::string out = f.run();

    Diags              d2("<format>");
    std::vector<Token> again = lex(out, d2, multiline, true);
    std::string        where;
    if (d2.failed() || !same_tokens(toks, again, &where))
    {
        if (error)
            *error = "the formatter would have changed what the file says (" +
                     (where.empty() ? std::string("a lexical error") : where) + "); left as it is";
        return src;
    }

    std::string r;
    r.reserve(out.size() + out.size() / 16 + 3);
    if (bom)
        r += "\xEF\xBB\xBF";
    for (const char c : out)
    {
        if (c == '\n' && crlf)
            r += '\r';
        r += c;
    }
    return r;
}

FormatOptions format_options_for(const std::string& path)
{
    FormatOptions   o;
    std::error_code ec;
    fs::path        dir = fs::absolute(fs::path(path), ec).parent_path();   // the code page's, as argv (T-14)
    for (int depth = 0; depth < 32 && !dir.empty(); ++depth)
    {
        const fs::path cfg = dir / ".dilformat";
        std::string    text;
        if (fs::exists(cfg, ec) && read_file(cfg, text))
        {
            std::istringstream in(text);
            std::string        line;
            while (std::getline(in, line))
            {
                const size_t c = line.find(':');
                if (c == std::string::npos)
                    continue;
                std::string key = line.substr(0, c);
                key.erase(0, key.find_first_not_of(" \t"));
                key.erase(key.find_last_not_of(" \t\r") + 1);
                if (key == "indent")
                {
                    const int n = std::atoi(line.c_str() + c + 1);
                    if (n >= 0 && n <= 16)
                        o.indent = n;
                }
            }
            return o;
        }
        const fs::path up = dir.parent_path();
        if (up == dir)
            break;
        dir = up;
    }
    return o;
}

int format_main(const std::vector<std::string>& args)
{
    bool                     write = false, check = false;
    FormatKind               stdin_kind = FormatKind::Dil;
    std::string              stdin_path = "./x";
    std::vector<std::string> files;
    for (size_t k = 0; k < args.size(); ++k)
    {
        const std::string& a = args[k];
        if (a == "--write" || a == "-i")
            write = true;
        else if (a == "--check")
            check = true;
        else if (a == "--kind" && k + 1 < args.size())
            stdin_kind = format_kind_of("x." + args[++k]);
        else if (a == "--path" && k + 1 < args.size())
        {
            // Standard input formatted as if it were this file: its kind, and
            // the .dilformat above it. What an editor piping a buffer wants.
            stdin_path = args[++k];
            stdin_kind = format_kind_of(stdin_path);
        }
        else if (a.size() > 1 && a[0] == '-')
        {
            // `--bogus` was read as a file name: "cannot read --bogus", and the
            // rest formatted anyway (dilc review 2026-10-19 T-23).
            std::cerr << "dilc: --format: unknown option " << a
                      << " (it takes --write, --check, --kind <ext>, --path <file>)\n";
            return 2;
        }
        else
            files.push_back(a);
    }

    // Both at once: --check wins, and nothing is written -- the files used to
    // be rewritten AND the exit still said 1 (dilc review pass 2, 2026-10-18).
    if (check)
        write = false;

#ifdef _WIN32
    // What is written is the file, line endings and all: a text-mode stdout
    // would turn each CRLF into CR CR LF.
    _setmode(_fileno(stdin), _O_BINARY);
    _setmode(_fileno(stdout), _O_BINARY);
#endif
    if (files.empty())
    {
        std::ostringstream ss;
        ss << std::cin.rdbuf();
        std::string       err;
        const std::string out = format_text(ss.str(), stdin_kind, format_options_for(stdin_path), &err);
        if (!err.empty())
            std::cerr << "dilc: <stdin>: " << err << "\n";
        std::cout << out;
        return err.empty() ? 0 : 2;
    }

    int changed = 0, failed = 0;
    for (const std::string& f : files)
    {
        std::string text;
        if (!read_file(fs::path(f), text))
        {
            std::cerr << "dilc: cannot read " << f << "\n";
            ++failed;
            continue;
        }
        std::string       err;
        const std::string out = format_text(text, format_kind_of(f), format_options_for(f), &err);
        if (!err.empty())
        {
            std::cerr << f << ": " << err << "\n";
            ++failed;
        }
        if (out == text)
        {
            if (!write && !check)
                std::cout << out;
            continue;
        }
        ++changed;
        if (write)
        {
            // Through a sibling temp file and a rename: truncating the user's
            // source in place left nothing behind a crash or a full disk, and
            // testing the stream before close() missed a tail that failed at
            // flush (dilc review 2026-10-18).
            const fs::path target = fs::path(f);
            fs::path       tmp    = target;
            tmp += ".dilformat-tmp";
            bool ok = false;
            {
                std::ofstream o(tmp, std::ios::binary | std::ios::trunc);
                if (o)
                {
                    o << out;
                    o.close();
                    ok = !o.fail();
                }
            }
            if (ok)
            {
                std::error_code ec;
                fs::rename(tmp, target, ec);
                ok = !ec;
            }
            if (!ok)
            {
                std::error_code ec;
                fs::remove(tmp, ec);
                std::cerr << "dilc: cannot write " << f << "\n";
                ++failed;
            }
        }
        else if (check)
            std::cout << f << ": would be reformatted\n";
        else
            std::cout << out;
    }
    if (failed)
        return 2;
    return check && changed ? 1 : 0;
}

} // namespace dilc
