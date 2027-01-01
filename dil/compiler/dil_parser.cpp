#include "dil_parser.h"

#include "dil_cxx_names.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <set>
#include <map>

namespace dilc {

bool g_make_unused_components = false;

const Type Type::Unknown{ TypeKind::Unknown };
const Type Type::Void{ TypeKind::Void };
const Type Type::Int{ TypeKind::Int };
const Type Type::Real{ TypeKind::Real };
const Type Type::Bool{ TypeKind::Bool };
const Type Type::String{ TypeKind::String };
const Type Type::Color{ TypeKind::Color };
const Type Type::Element{ TypeKind::Element };

Type Type::named(const std::string& n)
{
    Type t(TypeKind::Named);
    t.name = n;
    return t;
}

Type Type::list_of(const Type& element)
{
    Type t(TypeKind::List);
    t.elem = std::make_shared<const Type>(element);
    return t;
}

Type Type::map_of(const Type& key, const Type& value)
{
    Type t(TypeKind::Map);
    t.key  = std::make_shared<const Type>(key);
    t.elem = std::make_shared<const Type>(value);
    return t;
}

Type Type::model_of(const Type& row)
{
    Type t(TypeKind::Model);
    t.elem = std::make_shared<const Type>(row);
    return t;
}

Type Type::table_of(const Type& cell)
{
    Type t(TypeKind::Table);
    t.elem = std::make_shared<const Type>(cell);
    return t;
}

Type Type::tree_of(const Type& node)
{
    Type t(TypeKind::Tree);
    t.elem = std::make_shared<const Type>(node);
    return t;
}

bool operator==(const Type& a, const Type& b)
{
    if (a.kind != b.kind)
        return false;
    switch (a.kind)
    {
    case TypeKind::Handle: return a.name == b.name && a.tmpl == b.tmpl;
    case TypeKind::Native: return a.name == b.name;
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Struct: return a.name == b.name;
    case TypeKind::List:
    case TypeKind::Model:
    case TypeKind::Table:
    case TypeKind::Tree:   return a.elem && b.elem && *a.elem == *b.elem;
    case TypeKind::Map:    return a.key && b.key && a.elem && b.elem &&
                                  *a.key == *b.key && *a.elem == *b.elem;
    default:               return true;
    }
}

bool operator!=(const Type& a, const Type& b)
{
    return !(a == b);
}

std::string type_name(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Void:   return "void";
    case TypeKind::Int:    return "int";
    case TypeKind::Real:   return "real";
    case TypeKind::Bool:   return "bool";
    case TypeKind::String: return "string";
    case TypeKind::Color:  return "color";
    case TypeKind::Element: return t.name.empty() ? std::string("element") : t.name;
    case TypeKind::Named:
    case TypeKind::Enum:
    case TypeKind::Handle:
    case TypeKind::Native:
    case TypeKind::Struct: return t.name;
    case TypeKind::List:   return "list<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    case TypeKind::Map:    return "map<" + (t.key ? type_name(*t.key) : std::string("?")) + ", " +
                                  (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    case TypeKind::Model:  return "model<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    case TypeKind::Table:  return "table<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    case TypeKind::Tree:   return "tree<" + (t.elem ? type_name(*t.elem) : std::string("?")) + ">";
    default:               return "<unknown>";
    }
}

bool type_is_number(const Type& t)
{
    return t.kind == TypeKind::Int || t.kind == TypeKind::Real;
}

bool type_is_heavy(const Type& t)
{
    return t.kind == TypeKind::String || t.kind == TypeKind::Struct || t.kind == TypeKind::List ||
           t.kind == TypeKind::Map;
}

// Shared with the .nav front end (declared in dil_parser.h).
std::string unescape(const std::string& raw, bool js)
{
    std::string out;
    out.reserve(raw.size());
    for (size_t i = 0; i < raw.size(); ++i)
    {
        if (raw[i] != '\\' || i + 1 >= raw.size())
        {
            out.push_back(raw[i]);
            continue;
        }
        switch (raw[++i])
        {
        case 'n':  out.push_back('\n'); break;
        case 't':  out.push_back('\t'); break;
        case 'r':  out.push_back('\r'); break;
        case '0':  out.push_back('\0'); break;
        case '\\': out.push_back('\\'); break;
        case '"':  out.push_back('"');  break;
        case '{':  out.push_back('{');  break;
        case '}':  out.push_back('}');  break;
        case '\'': out.push_back('\''); break;
        case 'u':
        case 'x':
        {
            // JavaScript's \uXXXX -- a surrogate pair of two of them
            // is one code point -- \u{X...} and \xHH, written out as UTF-8:
            // "" is a Font Awesome glyph.
            const char kind = raw[i];
            auto hex = [&](size_t at, size_t n, uint32_t& v) {
                v = 0;
                if (at + n > raw.size())
                    return false;
                for (size_t k = at; k < at + n; ++k)
                {
                    const char c = raw[k];
                    const int  d = c >= '0' && c <= '9' ? c - '0'
                                 : c >= 'a' && c <= 'f' ? c - 'a' + 10
                                 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                    if (d < 0)
                        return false;
                    v = v * 16 + (uint32_t)d;
                }
                return true;
            };
            uint32_t cp   = 0;
            size_t   used = 0;
            if (kind == 'x')
            {
                if (hex(i + 1, 2, cp))
                    used = 2;
            }
            else if (i + 1 < raw.size() && raw[i + 1] == '{')
            {
                const size_t close = raw.find('}', i + 2);
                if (close != std::string::npos && close > i + 2 && close - (i + 2) <= 6 &&
                    hex(i + 2, close - (i + 2), cp) && cp <= 0x10FFFF)
                    used = close - i;
            }
            else if (hex(i + 1, 4, cp))
            {
                used = 4;
                uint32_t lo = 0;
                if (cp >= 0xD800 && cp <= 0xDBFF && i + 10 < raw.size() && raw[i + 5] == '\\' &&
                    raw[i + 6] == 'u' && hex(i + 7, 4, lo) && lo >= 0xDC00 && lo <= 0xDFFF)
                {
                    cp   = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    used = 10;
                }
            }
            if (!used)
            {
                out.push_back('\\');
                out.push_back(kind);
                break;
            }
            i += used;
            if (cp < 0x80)
                out.push_back((char)cp);
            else if (cp < 0x800)
            {
                out.push_back((char)(0xC0 | (cp >> 6)));
                out.push_back((char)(0x80 | (cp & 0x3F)));
            }
            else if (cp < 0x10000)
            {
                out.push_back((char)(0xE0 | (cp >> 12)));
                out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back((char)(0x80 | (cp & 0x3F)));
            }
            else
            {
                out.push_back((char)(0xF0 | (cp >> 18)));
                out.push_back((char)(0x80 | ((cp >> 12) & 0x3F)));
                out.push_back((char)(0x80 | ((cp >> 6) & 0x3F)));
                out.push_back((char)(0x80 | (cp & 0x3F)));
            }
            break;
        }
        default:
            if (!js)
            {
                out.push_back('\\');
                out.push_back(raw[i]);
                break;
            }
            // As JavaScript: \b \f \v, a backslash before a line break joins
            // the lines, and anything else is the character itself -- "\%",
            // "\/" and "\." kept their backslash (review
            // 2026-11-04).
            if (raw[i] == 'b')
                out.push_back('\b');
            else if (raw[i] == 'f')
                out.push_back('\f');
            else if (raw[i] == 'v')
                out.push_back('\v');
            else if (raw[i] == '\r')
            {
                if (i + 1 < raw.size() && raw[i + 1] == '\n')
                    ++i;
            }
            else if (raw[i] != '\n')
                out.push_back(raw[i]);
            break;
        }
    }
    return out;
}

namespace {

// A SplitView's attached properties -- `SplitView.preferredWidth`, its least
// and most, and `fillWidth` -- are the Layout ones under another name: what a
// pane asks of the view that places it. Read as the Layout name, so the two
// never disagree and every place that knows Layout.* knows these.
bool split_view_attached(const std::string& s)
{
    return s == "preferredWidth" || s == "preferredHeight" || s == "minimumWidth" ||
           s == "minimumHeight" || s == "maximumWidth" || s == "maximumHeight" ||
           s == "fillWidth" || s == "fillHeight";
}

Type type_from_name(const std::string& s)
{
    if (s == "int")    return Type::Int;
    if (s == "real")   return Type::Real;
    if (s == "double") return Type::Real;   // another name for it
    if (s == "bool")   return Type::Bool;
    if (s == "string") return Type::String;
    if (s == "color")  return Type::Color;
    if (s == "element") return Type::Element;
    return Type::Unknown;
}

// A handler is any `onXxx:` member. Only onClicked is accepted, but sema is
// where that is decided so the error can name the offender.
// font.pointSize, which on Android is drawn with an em of that many dp
// (measured: `font.pointSize: 17` in Open Sans is 47 device px tall at 2.75),
// the same number font.pixelSize is. So it is font.pixelSize, written and read.
void font_point_size(std::string& name)
{
    if (name == "font.pointSize")
        name = "font.pixelSize";
}

bool looks_like_handler(const std::string& s)
{
    return s.size() > 2 && s[0] == 'o' && s[1] == 'n' && std::isupper((unsigned char)s[2]);
}


// Where a string's body writes half of a surrogate pair on its own --
// "\uD83D" with no "\uDE00" after it, or the low half first, or either as
// \u{...} -- or npos. UTF-8 has no way to write one, so there is nothing
// unescape() could make of it but bytes no text is made of.
size_t lone_surrogate(const std::string& raw)
{
    auto hex4 = [&](size_t at, uint32_t& v) {
        v = 0;
        if (at + 4 > raw.size())
            return false;
        for (size_t k = at; k < at + 4; ++k)
        {
            const char c = raw[k];
            const int  d = c >= '0' && c <= '9' ? c - '0'
                         : c >= 'a' && c <= 'f' ? c - 'a' + 10
                         : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
            if (d < 0)
                return false;
            v = v * 16 + (uint32_t)d;
        }
        return true;
    };
    for (size_t i = 0; i + 1 < raw.size(); ++i)
    {
        if (raw[i] != '\\')
            continue;
        if (raw[i + 1] != 'u')
        {
            ++i;   // some other escape: its second character is not a backslash to read
            continue;
        }
        uint32_t cp = 0;
        if (i + 2 < raw.size() && raw[i + 2] == '{')
        {
            const size_t close = raw.find('}', i + 3);
            if (close == std::string::npos || close - (i + 3) > 6)
                continue;
            for (size_t k = i + 3; k < close; ++k)
            {
                const char c = raw[k];
                const int  d = c >= '0' && c <= '9' ? c - '0'
                             : c >= 'a' && c <= 'f' ? c - 'a' + 10
                             : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1;
                cp = d < 0 ? 0x110000u : cp * 16 + (uint32_t)d;
            }
            if (cp >= 0xD800 && cp <= 0xDFFF)
                return i;
            i = close;
            continue;
        }
        if (!hex4(i + 2, cp))
            continue;
        if (cp >= 0xDC00 && cp <= 0xDFFF)
            return i;   // the low half, with no high half before it
        if (cp >= 0xD800 && cp <= 0xDBFF)
        {
            uint32_t lo = 0;
            if (!(i + 7 < raw.size() && raw[i + 6] == '\\' && raw[i + 7] == 'u' && hex4(i + 8, lo) &&
                  lo >= 0xDC00 && lo <= 0xDFFF))
                return i;
            i += 11;   // both halves
            continue;
        }
        i += 5;
    }
    return std::string::npos;
}

class Parser
{
public:
    Parser(const std::vector<Token>& toks, Diags& d, bool css_colors = false,
           int max_nest = kNestDefault)
        : t_(toks), css_colors_(css_colors), max_nest_(max_nest), d_(d) {}

    File run()
    {
        File f;
        while (!at_end())
        {
            // native type ProfileViewModel class "ns::ProfileViewModel" header "pvm.h"
            if (is_ident("native") && is_ident("type", 1))
            {
                NativeTypeDecl t;
                t.loc = peek().loc;
                next();   // 'native'
                next();   // 'type'
                t.name = expect_ident("the type's name, as in `native type Model class "
                                      "\"ns::Model\" header \"model.h\"`");
                for (const char* word : { "class", "header" })
                {
                    if (!is_ident(word) || peek(1).kind != Tok::String)
                    {
                        err(peek().loc, std::string("expected `") + word + " \"...\"`: a native "
                                        "type names its C++ class and the header declaring it");
                        break;
                    }
                    next();
                    (std::string(word) == "class" ? t.cls : t.header) = unescape(next().text);
                }
                accept_punct(";");
                f.native_types.push_back(std::move(t));
                continue;
            }

            if (is_ident("native") && (is_ident("element", 1) || is_ident("object", 1)))
            {
                f.native_elements.push_back(native_element_decl());
                continue;
            }

            if (is_ident("native") && is_ident("struct", 1))
            {
                f.structs.push_back(native_struct_decl());
                continue;
            }

            if (is_ident("native"))
            {
                next();
                if (peek().kind == Tok::Raw)
                {
                    const Token& raw = next();
                    if (!f.native.empty())
                        f.native += "\n";
                    f.native += raw.text;
                    f.natives.push_back({ raw.loc.line, raw.text });
                }
                else
                {
                    err(peek().loc, "expected '{' after 'native'");
                }
                continue;
            }

            if ((is_ident("enum") || is_ident("struct")) && peek(1).kind == Tok::Ident &&
                is_punct("{", 2))
            {
                if (is_ident("enum"))
                    f.enums.push_back(enum_decl());
                else
                    f.structs.push_back(struct_decl());
                continue;
            }

            if (is_ident("global") && peek(1).kind == Tok::Ident && global_head_ends(2))
            {
                f.globals.push_back(global_decl());
                continue;
            }

            if (is_ident("import"))
            {
                const Loc loc = next().loc;
                if (peek().kind == Tok::String)
                {
                    const Loc         at   = peek().loc;
                    const std::string path = unescape(next().text);
                    if (valid_utf8(path))
                        f.imports.push_back({ loc, path });
                    else
                        err(at, "the import path is not valid UTF-8; save the file as UTF-8 "
                                "or name the file in plain ASCII");
                }
                else
                    err(peek().loc, "expected a quoted path after 'import', as in "
                                    "import \"card.dil\"");
                accept_punct(";");
                continue;
            }

            if (accept_punct(";"))
                continue;

            if (peek().kind != Tok::Ident)
            {
                err(peek().loc, "expected a component declaration, as in `MainScreen : VerticalLayout { ... }`");
                next();
                continue;
            }

            // JavaScript's `class X { }`, said once and skipped whole.
            if (is_ident("class") && peek(1).kind == Tok::Ident)
            {
                err(peek().loc, no_js_word("class"));
                skip_js_construct();
                continue;
            }

            f.components.push_back(component());
        }
        f.unused_components = std::move(unused_);
        return f;
    }

private:
    //-------------------------------------------------------------------------
    // Token helpers
    //-------------------------------------------------------------------------

    const Token& peek(size_t k = 0) const
    {
        const size_t i = i_ + k;
        return i < t_.size() ? t_[i] : t_.back();
    }

    const Token& next() { const Token& t = peek(); if (i_ < t_.size() - 1) ++i_; return t; }

    bool at_end() const { return peek().kind == Tok::End; }

    bool is_punct(const char* p, size_t k = 0) const
    {
        return peek(k).kind == Tok::Punct && peek(k).text == p;
    }

    bool is_ident(const char* s, size_t k = 0) const
    {
        return peek(k).kind == Tok::Ident && peek(k).text == s;
    }

    bool accept_punct(const char* p)
    {
        if (!is_punct(p)) return false;
        next();
        return true;
    }

    void expect_punct(const char* p)
    {
        if (accept_punct(p)) return;
        err(peek().loc, std::string("expected '") + p + "'");
    }

    std::string expect_ident(const char* what)
    {
        if (peek().kind == Tok::Ident)
            return next().text;
        err(peek().loc, std::string("expected ") + what);
        return std::string();
    }

    void err(Loc loc, std::string msg)
    {
        // Past give_up() the rest of the file is unread: every level on the
        // way out finding its '}' missing is not news (dilc review 2026-10-19,
        // 203 errors for one deep literal).
        if (gave_up_)
            return;
        if (!quiet_)
            d_.error(loc, std::move(msg));
        else
            ++quiet_errors_;
    }

    // One level of whatever nests, counted for as long as it is being parsed.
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
        give_up(std::string(what) + " nested more than " + std::to_string(max_nest_) + " deep");
        return true;
    }

    // Past a limit: said once, and the rest of the file left unread.
    void give_up(const std::string& what)
    {
        if (!gave_up_)
        {
            gave_up_ = true;
            d_.error(peek().loc, what + ", which is more than dilc and the C++ compiler after it "
                                 "take; nothing further in this file is read. Split it: a function "
                                 "for part of an expression, a component for part of a tree, a list "
                                 "for a table of values");
        }
        i_ = t_.size() - 1;
    }

    // Skips to the next member boundary so one bad line does not cascade.
    void recover()
    {
        int depth = 0;
        while (!at_end())
        {
            if (is_punct("{")) ++depth;
            if (is_punct("}"))
            {
                if (depth == 0) return;
                --depth;
            }
            if (depth == 0 && is_punct(";")) { next(); return; }
            next();
        }
    }

    //-------------------------------------------------------------------------
    // Declarations
    //-------------------------------------------------------------------------

    // int, real, bool, string, color; list<T>; or a name, which sema resolves to
    // an enum, a struct, or a value type such as point.
    // `eq_ok`: the type is a let's, so an `=` may follow it -- which the lexer
    // joins to a closing '>' when nothing is between them (`list<int>= [1]`).
    Type parse_type(const char* what, bool eq_ok = false)
    {
        const std::string n = expect_ident(what);
        if (n.empty())
            return Type::Unknown;
        if (n == "list" && accept_punct("<"))
        {
            const Type element = parse_type("a list's element type");
            close_angle(eq_ok);
            return Type::list_of(element);
        }
        // model<Contact>: rows app code supplies, as a dil::Model<Contact>.
        if (n == "model" && accept_punct("<"))
        {
            const Type row = parse_type("a model's row type");
            close_angle(eq_ok);
            return Type::model_of(row);
        }
        // tree<Node>: nodes app code supplies, as a dil::TreeModel<Node>.
        if (n == "tree" && accept_punct("<"))
        {
            const Type node = parse_type("a tree's node type");
            close_angle(eq_ok);
            return Type::tree_of(node);
        }
        // table<Cell>: rows and columns app code supplies, as a dil::TableModel<Cell>.
        if (n == "table" && accept_punct("<"))
        {
            const Type cell = parse_type("a table's cell type");
            close_angle(eq_ok);
            return Type::table_of(cell);
        }
        // map<K, V>: int/string/bool keys, sema checks which.
        if (n == "map" && accept_punct("<"))
        {
            const Type key = parse_type("a map's key type");
            expect_punct(",");
            const Type value = parse_type("a map's value type");
            close_angle(eq_ok);
            return Type::map_of(key, value);
        }
        // `Nav.Route`: the enum of a .nav's routes, which dilc declares as
        // NavRoute.
        if (is_punct(".") && peek(1).kind == Tok::Ident && peek(1).text == "Route")
        {
            next();
            next();
            return Type::named(n + "Route");
        }
        const Type t = type_from_name(n);
        return t.kind == TypeKind::Unknown ? Type::named(n) : t;
    }

    // The '>' that ends list<T>. For a let's type it may be the first half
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

    // Between two enum items, struct fields or struct-literal fields: a ',' or
    // ';', or a line break. `enum Mode { Idle Busy Done }` was three values
    // with nothing between them (dilc review 2026-10-19).
    void item_separator(const char* what)
    {
        if (accept_punct(",") || accept_punct(";") || is_punct("}") || at_end())
            return;
        if (i_ > 0 && t_[i_ - 1].loc.line == peek().loc.line)
            err(peek().loc, std::string("expected ',' or a new line between ") + what);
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
    EnumDecl enum_decl()
    {
        EnumDecl d;
        d.loc = peek().loc;
        next();   // 'enum'
        d.name = next().text;
        next();   // '{'
        while (!at_end() && !is_punct("}"))
        {
            if (peek().kind != Tok::Ident)
            {
                err(peek().loc, "expected the name of an enum value");
                next();
                continue;
            }
            EnumItem it;
            it.loc  = peek().loc;
            it.name = next().text;
            if (accept_punct("="))
            {
                const bool negative = accept_punct("-");
                if (peek().kind == Tok::Number && peek().is_int && peek().unit == Unit::None)
                {
                    const Token& n = next();
                    it.has_value = true;
                    // Range-checked before the cast: a double past 2^63 made
                    // a long long is undefined behaviour (dilc review 2026-10-19).
                    if (n.num > (negative ? 2147483648.0 : 2147483647.0))
                    {
                        err(n.loc, "enum value " + std::string(negative ? "-" : "") + n.text +
                                   " is out of range; an enum value is an int, -2147483648 to 2147483647");
                        it.value = 0;
                    }
                    else
                        it.value = (long long)n.num;
                    if (negative)
                        it.value = -it.value;
                }
                else
                {
                    err(peek().loc, "expected a whole number after '='");
                }
            }
            d.items.push_back(std::move(it));
            item_separator("enum values");
        }
        expect_punct("}");
        return d;
    }

    // struct Pair { a: int, b: string }
    StructDecl struct_decl()
    {
        StructDecl d;
        d.loc = peek().loc;
        next();   // 'struct'
        d.name = next().text;
        d.cxx  = d.name;
        next();   // '{'
        while (!at_end() && !is_punct("}"))
        {
            if (peek().kind != Tok::Ident || !is_punct(":", 1))
            {
                err(peek().loc, "expected a field, as in count: int");
                next();
                continue;
            }
            FieldDecl fd;
            fd.loc  = peek().loc;
            fd.name = next().text;
            fd.cxx  = fd.name;
            next();   // ':'
            fd.type = parse_type("a field type");
            d.fields.push_back(std::move(fd));
            item_separator("fields");
        }
        expect_punct("}");
        return d;
    }

    // native struct ParamMeta class "osy::ParamMeta" header "ble/synthprotocol.h"
    // { exists: bool, name: string, min: real }
    StructDecl native_struct_decl()
    {
        StructDecl d;
        d.loc = peek().loc;
        next();   // 'native'
        next();   // 'struct'
        d.native = true;
        d.name = expect_ident("the struct's name, as in `native struct Model class "
                              "\"ns::Model\" header \"model.h\"`");
        for (const char* word : { "class", "header" })
        {
            if (!is_ident(word) || peek(1).kind != Tok::String)
            {
                err(peek().loc, std::string("expected `") + word + " \"...\"`: a native "
                                "struct names its C++ type and the header declaring it");
                break;
            }
            next();
            (std::string(word) == "class" ? d.cxx : d.header) = unescape(next().text);
        }
        expect_punct("{");
        while (!at_end() && !is_punct("}"))
        {
            if (peek().kind != Tok::Ident || !is_punct(":", 1))
            {
                err(peek().loc, "expected a field, as in count: int");
                next();
                continue;
            }
            FieldDecl fd;
            fd.loc  = peek().loc;
            fd.name = next().text;
            fd.cxx  = fd.name;
            next();   // ':'
            fd.type = parse_type("a field type");
            d.fields.push_back(std::move(fd));
            item_separator("fields");
        }
        expect_punct("}");
        return d;
    }

    // What may come between a global's name and its `{`, in any order:
    // `reflect` (its reflection table in every build), `controller` (its
    // body-less functions go to an object the app registers) and
    // `native "app::jobs"` (they call the app's C++ functions of that
    // namespace directly). How many tokens the one at `k` takes; 0 for none.
    int global_modifier(int k) const
    {
        const Token& t = peek(k);
        if (t.kind != Tok::Ident)
            return 0;
        if (t.text == "reflect" || t.text == "controller")
            return 1;
        if (t.text == "native" && peek(k + 1).kind == Tok::String)
            return 2;
        return 0;
    }

    // From token `k` on, modifiers and then the global's `{`.
    bool global_head_ends(int k)
    {
        while (const int n = global_modifier(k))
            k += n;
        return is_punct("{", k);
    }

    // `nextName` as C++ written in snake case spells it: next_name. A run of
    // capitals is one word (`nextURL` next_url, `URLNext` url_next).
    static std::string snake_name(const std::string& n)
    {
        std::string s;
        for (size_t i = 0; i < n.size(); ++i)
        {
            const unsigned char ch = (unsigned char)n[i];
            if (std::isupper(ch))
            {
                const bool after_small = i > 0 && (std::islower((unsigned char)n[i - 1]) ||
                                                   std::isdigit((unsigned char)n[i - 1]));
                const bool word_start  = i > 0 && std::isupper((unsigned char)n[i - 1]) && i + 1 < n.size() &&
                                         std::islower((unsigned char)n[i + 1]);
                if (after_small || word_start)
                    s += '_';
                s += (char)std::tolower(ch);
            }
            else
                s += (char)ch;
        }
        return s;
    }

    // A function whose C++ is one call of the app's own function with its
    // parameters, in order: `to` says which. "app::jobs" is a namespace (or a
    // class with statics): the function of the .dil's name in it. With a
    // placeholder it is a pattern -- "app::jobs::{snake}" calls next_name for
    // `nextName`, "app::store().{name}" a member of what store() returns.
    // `whole` (a function's own `native "app::jobs::resume_cut"`): what is
    // called, as written. The call is the function's native body, so a C++
    // error in it -- no such function, a parameter of another type -- is
    // reported at the function's line in the .dil.
    // What `name` is in the app's C++, given a global's `native "..."` text
    // (or, `whole`, the text that names it outright).
    std::string native_callee(const std::string& name, const std::string& to, const Loc& at, bool whole)
    {
        std::string callee;
        bool        placed = false;
        for (size_t i = 0; i < to.size();)
        {
            if (to.compare(i, 6, "{name}") == 0)
            {
                callee += name;
                i      += 6;
                placed  = true;
            }
            else if (to.compare(i, 7, "{snake}") == 0)
            {
                callee += snake_name(name);
                i      += 7;
                placed  = true;
            }
            else
                callee += to[i++];
        }
        if (!placed && !whole)
            callee += "::" + name;
        // What a callee is made of: names, ::, ., ->, and the () of a call
        // that answers the object. Anything else would be C++ of its own,
        // which is what a `native { }` body is for.
        bool ok = !callee.empty();
        for (const char ch : callee)
            ok = ok && (std::isalnum((unsigned char)ch) || ch == '_' || ch == ':' || ch == '.' || ch == '-' ||
                        ch == '>' || ch == '(' || ch == ')' || ch == '<' || ch == ',' || ch == ' ');
        // (A space is for what is inside < > and ( ), not between two names:
        // "app::put f" is no callee.)
        for (size_t i = 1; ok && i + 1 < callee.size(); ++i)
            if (callee[i] == ' ')
            {
                size_t a = i, b = i;
                while (a > 0 && callee[a] == ' ')
                    --a;
                while (b + 1 < callee.size() && callee[b] == ' ')
                    ++b;
                const auto word = [](char ch) { return std::isalnum((unsigned char)ch) || ch == '_'; };
                ok = !(word(callee[a]) && word(callee[b]));
            }
        if (!ok)
        {
            err(at, "native \"" + to + "\" names what is called -- a namespace (\"app::jobs\"), a function "
                    "(\"app::jobs::cancel\") or a pattern with {name} or {snake} (\"app::jobs::{snake}\"); "
                    "for other C++ write a native { } body");
            callee = "dil_bad_native_";
        }
        return callee;
    }

    // `property int total read`, in a `global Jobs native "app::jobs"`: the
    // property is what app::jobs::total() answers, taken again by the
    // global's refresh(). `read getTotal` names the getter (the pattern is
    // applied to it); `read "app::state().total"` is the C++ expression
    // read, a call or a member, as written. `write`
    // adds a setter -- setTotal (set_total under {snake}) unless named --
    // that an assignment in a .dil calls; without it nothing in a .dil may
    // assign the property.
    void native_prop(const GlobalDecl& g, PropDecl& p)
    {
        // `readonly` says no .dil assigns it, `write` how one does.
        if (p.readonly && p.has_write)
            err(p.loc, "'" + p.name + "' is readonly and has 'write': leave one of them out (a 'read' "
                       "property with no 'write' is readonly already)");
        if (!p.has_read)
        {
            err(p.loc, "'write' goes with 'read': a property the app's C++ holds is read from it too, as in "
                       "property int " + p.name + " read write");
            return;
        }
        if (!g.has_native_to && (!p.read_whole || (p.has_write && !p.write_whole)))
        {
            err(p.read_loc, "'read' with no quoted function needs the global to say where its C++ is: "
                            "global " + g.name + " native \"app::" + snake_name(g.name) + "\" { ... }");
            return;
        }
        if (p.init || p.twoway || !p.bind_native.empty() || p.persist)
            err(p.read_loc, "'" + p.name + "' is read from the app's C++, so it takes no value, link, bind "
                            "or persist of its own");
        if (p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table)
            err(p.read_loc, "a model is given with bind \"...\": 'read' is for a value");
        std::string setter = p.write_word;
        if (setter.empty() && !p.name.empty())
            setter = "set" + std::string(1, (char)std::toupper((unsigned char)p.name[0])) + p.name.substr(1);
        // A quoted one is the C++ expression that is read, as `bind "..."`
        // takes one: a call, or a member (`"app::state().total"`).
        if (p.read_whole)
            p.native_get = p.read_word;
        else
            p.native_get = native_callee(p.read_word.empty() ? p.name : p.read_word, g.native_to, p.read_loc,
                                         false) + "()";
        if (p.has_write)
            p.native_set = native_callee(setter, p.write_whole ? p.write_word : g.native_to, p.read_loc,
                                         p.write_whole);
        else
            p.readonly = true;
    }

    void bind_native(FuncDecl& f, const std::string& to, const Loc& at, bool whole)
    {
        std::string callee = native_callee(f.name, to, at, whole);
        // The last name in it, when it is the .dil's: one C++ keeps for itself
        // is said here rather than as an error in generated code.
        if (!whole)
        {
            // (The name as C++ reads it: under "app::do_{name}" `delete` is
            // do_delete, which is no word of C++'s.)
            size_t from = callee.size();
            while (from > 0 && (std::isalnum((unsigned char)callee[from - 1]) || callee[from - 1] == '_'))
                --from;
            const std::string called = callee.substr(from);
            if (dil::cxx::is_keyword(called))
                err(f.loc, "'" + f.name + "' would call " + callee + ", and '" + called +
                               "' is a C++ word: name the function otherwise, or give it its own native \"...\"");
        }
        std::string args;
        for (size_t i = 0; i < f.params.size(); ++i)
            args += (i ? ", " : "") + f.params[i].name;
        f.is_native    = true;
        f.native       = std::string(f.ret == Type::Void ? " " : " return ") + callee + "(" + args + ");";
        f.native_line  = at.line;
    }

    // global Theme { property color accent: "#7a5af0" }
    GlobalDecl global_decl()
    {
        GlobalDecl g;
        g.loc = peek().loc;
        next();   // 'global'
        g.name = next().text;
        Loc native_at;
        while (global_modifier(0))
        {
            const Token& t = next();
            if (t.text == "native")
            {
                if (g.has_native_to)
                    err(t.loc, "'native' is written twice");
                g.has_native_to = true;
                g.native_to     = unescape(next().text);
                native_at       = t.loc;
                continue;
            }
            bool& flag = t.text == "reflect" ? g.reflect : g.controller;
            if (flag)
                err(t.loc, "'" + t.text + "' is written twice");
            flag = true;
        }
        if (g.controller && g.has_native_to)
            err(native_at, "a global is 'controller' or 'native \"...\"', not both: each says where its "
                           "body-less functions go");
        next();   // '{'
        while (!at_end() && !is_punct("}"))
        {
            if (accept_punct(";"))
                continue;
            // `readonly property`, as a singleton writes one: nothing in a
            // .dil may assign it; the app's C++ still sets it.
            if ((is_ident("property") && peek(1).kind == Tok::Ident) ||
                (is_ident("readonly") && peek(1).kind == Tok::Ident && peek(1).text == "property"))
            {
                in_global_ = true;
                g.props.push_back(property_decl());
                in_global_ = false;
                if (g.props.back().has_read || g.props.back().has_write)
                    native_prop(g, g.props.back());
                continue;
            }
            if (is_ident("function") && peek(1).kind == Tok::Ident)
            {
                in_global_fn_ = true;
                g.funcs.push_back(func_decl(g.controller, g.has_native_to ? &g.native_to : nullptr));
                in_global_fn_ = false;
                continue;
            }
            if ((is_ident("signal") || is_ident("callback")) && peek(1).kind == Tok::Ident)
            {
                in_global_ = true;
                g.signals.push_back(callback_decl());
                in_global_ = false;
                // `signal finished(ok: bool) native`: the app's own
                // dil::Signal of that name, which attach() connects to it.
                CallbackDecl& k = g.signals.back();
                if (k.has_native)
                {
                    if (!k.native_whole && !g.has_native_to)
                        err(k.native_loc, "'native' with no quoted signal needs the global to say where its C++ "
                                          "is: global " + g.name + " native \"app::" + snake_name(g.name) +
                                          "\" { ... }");
                    else
                        k.native_sig = native_callee(k.name, k.native_whole ? k.native_word : g.native_to,
                                                     k.native_loc, k.native_whole);
                }
                continue;
            }
            err(peek().loc, "a global holds only properties, functions and signals");
            recover();
        }
        expect_punct("}");
        take_lambdas(g.funcs);
        if (g.controller)
            check_controller(g);
        return g;
    }

    // A controller global's body-less functions become methods of the
    // XController interface, named as the .dil names them and their
    // parameters too, and the global gains a static controller(): names C++
    // cannot take there are said here, not as errors in generated code.
    void check_controller(const GlobalDecl& g)
    {
        // (The one list every front end shares: dil_cxx_names.h. This had a copy of its own.)
        const auto keyword = [](const std::string& n) { return dil::cxx::is_keyword(n); };
        for (const PropDecl& p : g.props)
            if (p.name == "controller")
                err(p.loc, "a controller global's property cannot be named 'controller': " + g.name +
                               "::controller() is its controller");
        for (const FuncDecl& f : g.funcs)
        {
            if (!f.dispatched)
                continue;
            if (keyword(f.name))
                err(f.loc, "'" + f.name + "' is a C++ word, and this function becomes a method of " + g.name +
                               "Controller: name it otherwise");
            for (const Param& pm : f.params)
                if (keyword(pm.name))
                    err(f.loc, "the parameter '" + pm.name + "' of " + f.name + " is a C++ word, and " + g.name +
                                   "Controller's method takes it by that name: name it otherwise");
        }
    }

    // The arrows written as values since the last call, as functions of the
    // component or global that holds them.
    void take_lambdas(std::vector<FuncDecl>& into)
    {
        for (FuncDecl& f : lambdas_)
            into.push_back(std::move(f));
        lambdas_.clear();
    }

    // native element LogDrawer : PaintedItem class "LogDrawer" header "logdrawer.h"
    // {
    //     property bool showRor: false
    //     signal imageSaved(string path)
    //     function saveToImage(path: string) -> bool
    // }
    NativeElementDecl native_element_decl()
    {
        NativeElementDecl d;
        d.loc = peek().loc;
        next();   // 'native'
        d.object = next().text == "object";
        if (d.object)
        {
            // native object ProfileEditModel : ProfileViewModel class "..." header "..."
            d.name = expect_ident("the object's name, as in `native object Model class "
                                  "\"ns::Model\" header \"model.h\"`");
            if (accept_punct(":"))
                d.base = expect_ident("the native type or native object it derives from");
        }
        else
        {
            d.name = expect_ident("the element's name, as in `native element Graph : PaintedItem ...`");
            if (accept_punct(":"))
                d.base = expect_ident("what it is, PaintedItem");
            else
                err(peek().loc, "expected ': PaintedItem' after the element's name");
        }

        auto quoted = [&](const char* word, std::string& out) {
            if (!is_ident(word))
            {
                err(peek().loc, std::string("expected `") + word + " \"...\"`: a native element "
                                "names its C++ class and the header declaring it, as in "
                                "`class \"Graph\" header \"graph.h\"`");
                return;
            }
            next();
            if (peek().kind == Tok::String)
                out = unescape(next().text);
            else
                err(peek().loc, std::string("expected a quoted name after '") + word + "'");
        };
        quoted("class", d.cls);
        quoted("header", d.header);

        expect_punct("{");
        while (!at_end() && !is_punct("}"))
        {
            if (accept_punct(";"))
                continue;
            if ((is_ident("property") && peek(1).kind == Tok::Ident) ||
                (is_ident("readonly") && peek(1).kind == Tok::Ident && peek(1).text == "property"))
            {
                d.props.push_back(property_decl());
                // A native object's property names the C++ that reads and
                // writes it: `property int crackTime read getCrackTime write setCrackTime`.
                NativeElementDecl::Access acc;
                while (is_ident("read") || is_ident("write"))
                {
                    const bool rd = next().text == "read";
                    (rd ? acc.getter : acc.setter) = expect_ident("a C++ member function's name");
                }
                accept_punct(";");
                if (!d.object && (!acc.getter.empty() || !acc.setter.empty()))
                    err(d.props.back().loc, "`read`/`write` belong to a native object's property; "
                                            "a native element's is storage its base class keeps");
                d.access.push_back(std::move(acc));
                continue;
            }
            if ((is_ident("signal") || is_ident("callback")) && peek(1).kind == Tok::Ident)
            {
                d.signals.push_back(callback_decl());
                continue;
            }
            // The C++ class's enum, restated: its values are the class's own.
            if (is_ident("enum") && peek(1).kind == Tok::Ident && is_punct("{", 2))
            {
                EnumDecl ed = enum_decl();
                long long nextv = 0;
                for (EnumItem& it : ed.items)
                {
                    if (!it.has_value)
                        it.value = nextv;
                    nextv = it.value + 1;
                    d.consts.push_back(std::move(it));
                }
                continue;
            }
            if (is_ident("function") && peek(1).kind == Tok::Ident)
            {
                // A declaration: the app's class defines it.
                FuncDecl fn;
                fn.loc = peek().loc;
                next();   // 'function'
                fn.name = expect_ident("a function name");
                expect_punct("(");
                while (!at_end() && !is_punct(")"))
                {
                    Param pm;
                    pm.name = expect_ident("a parameter name");
                    expect_punct(":");
                    pm.type = parse_type("a parameter type");
                    fn.params.push_back(std::move(pm));
                    if (!accept_punct(","))
                        break;
                }
                expect_punct(")");
                if (accept_punct("->"))
                    fn.ret = parse_type("a return type");
                // `reads()`: a native object's function a binding may call,
                // re-evaluated only when its arguments or the object change.
                if (is_ident("reads") && peek(1).kind == Tok::Punct && peek(1).text == "(")
                {
                    next();
                    next();
                    if (!accept_punct(")"))
                    {
                        err(peek().loc, "a native function's reads list is empty: `reads()` says "
                                        "a binding may call it, and it reads nothing DIL can see");
                        while (!at_end() && !accept_punct(")"))
                            next();
                    }
                    fn.has_reads = true;
                }
                if (is_punct("{") || is_ident("native"))
                {
                    err(peek().loc, "a native element's function has no body here: the class "
                                    "'" + d.cls + "' defines it");
                    recover();
                }
                accept_punct(";");
                d.funcs.push_back(std::move(fn));
                continue;
            }
            err(peek().loc, "a native element declares only properties, signals and functions");
            recover();
        }
        expect_punct("}");
        return d;
    }

    Component component()
    {
        Component c;
        c.loc  = peek().loc;
        c.name = expect_ident("a component name");

        // `Card { }` is `Card : Item { }`, as a file whose root is an Item.
        if (accept_punct(":"))
            c.base = expect_ident("a base element type, such as VerticalLayout");
        else
            c.base = "Item";

        c.root       = std::make_unique<Element>();
        c.root->loc  = c.loc;
        c.root->kind = c.base;

        expect_punct("{");
        body(*c.root, &c);
        expect_punct("}");
        expand_components(*c.root, 0);
        split_packages(*c.root);
        take_lambdas(c.funcs);
        return c;
    }

    // The first model declaration inside a part that sema would hoist to the
    // component -- a DelegateModel, or a ListModel with an id. Two copies of
    // one part holding one would both declare its id.
    static const Element* hoisted_model_in(const Element& e)
    {
        if ((e.kind == "DelegateModel" || e.kind == "ListModel") && !e.id.empty())
            return &e;
        for (const ElementPtr& ch : e.children)
            if (ch)
                if (const Element* found = hoisted_model_in(*ch))
                    return found;
        return nullptr;
    }

    // `delegate: Package { Item { Package.name: "list" } ... }` on a DelegateModel,
    // and views whose model is `dm.parts.list`: each such view
    // gets the Package's part of that name as its own delegate, parsed again from
    // its tokens, and the DelegateModel itself as its model. The parts share
    // one delegate object among the views; here each view has its own copy.
    void split_packages(Element& root)
    {
        // One DelegateModel at a time, found fresh each round: serving one
        // erases its Package child, which frees that whole subtree -- a list
        // collected up front would keep dangling pointers to DelegateModels
        // the erase destroyed (dilc review 2026-10-18). A Package part may
        // hold a DelegateModel of its own; the next round sees it.
        //
        // Every round retires one DelegateModel's Package for good, so the
        // rounds only outrun the DelegateModels written in the file when a
        // copy of a part materialises new ones without end. A flat cap of 256
        // called 300 innocent siblings endless (dilc review pass 2,
        // 2026-10-18): the budget starts from how many there are.
        int budget = 256;
        {
            std::function<void(const Element&)> count = [&](const Element& e) {
                if (e.kind == "DelegateModel")
                    ++budget;
                for (const ElementPtr& ch : e.children)
                    if (ch)
                        count(*ch);
            };
            count(root);
        }
        bool gave_up = false;
        for (int rounds = 0;; ++rounds)
        {
            if (rounds > budget)
            {
                err(root.loc, "DelegateModel Packages nest without end");
                gave_up = true;
                break;
            }
            Element* dm = nullptr;
            size_t   at = 0;
            std::function<void(Element&)> find = [&](Element& e) {
                if (dm)
                    return;
                if (e.kind == "DelegateModel" && !e.id.empty())
                    for (size_t i = 0; i < e.children.size(); ++i)
                        if (e.children[i] && e.children[i]->attached_as == "delegate" &&
                            e.children[i]->kind == "Package")
                        {
                            dm = &e;
                            at = i;
                            return;
                        }
                for (ElementPtr& ch : e.children)
                    if (ch)
                        find(*ch);
            };
            find(root);
            if (!dm)
                break;
            Element* const pkg = dm->children[at].get();

            // Two parts under one name: the lookup below would quietly keep
            // the last, where the first should be kept (dilc review pass 2,
            // 2026-10-18). Neither silence serves the writer.
            {
                std::map<std::string, Loc> named;
                for (const ElementPtr& ch : pkg->children)
                    if (ch)
                        for (const Assignment& pa : ch->props)
                            if (pa.name == "Package.name" && pa.value &&
                                pa.value->kind == ExprKind::StringLit)
                            {
                                const auto first = named.emplace(pa.value->text, pa.loc);
                                if (!first.second)
                                    err(pa.loc, "two of '" + dm->id + "'s Package's elements are "
                                                "named '" + pa.value->text + "' (the other is on "
                                                "line " + std::to_string(first.first->second.line) +
                                                "); give each part its own Package.name");
                            }
            }

            // A part that is itself a view of this DelegateModel's parts would
            // receive a copy of itself holding another such view, without end:
            // refused, and the Package is dropped so nothing replicates.
            bool self_ref = false;
            std::function<void(const Element&)> scan = [&](const Element& e) {
                for (const Assignment& a : e.props)
                {
                    const Expr* v = a.value.get();
                    if (a.name == "model" && v && v->kind == ExprKind::Member && v->a.size() == 1 &&
                        v->a[0]->kind == ExprKind::Member && v->a[0]->text == "parts" &&
                        v->a[0]->a.size() == 1 && v->a[0]->a[0]->kind == ExprKind::Ident &&
                        v->a[0]->a[0]->text == dm->id)
                    {
                        err(a.loc, "a Package part of '" + dm->id + "' cannot be a view of '" +
                                   dm->id + ".parts': each copy of the part would hold another");
                        self_ref = true;
                    }
                }
                for (const ElementPtr& ch : e.children)
                    if (ch)
                        scan(*ch);
            };
            scan(*pkg);
            if (self_ref)
            {
                dm->children.erase(dm->children.begin() + (long)at);
                continue;
            }
            int                        reads  = 0;   // views whose model is dm.parts.<anything>
            int                        direct = 0;   // ...and whose model is the DelegateModel itself
            std::map<std::string, int> served;       // per part, for the ones that exist
            std::function<void(Element&)> use = [&](Element& u) {
                for (Assignment& a : u.props)
                {
                    const Expr* v = a.value.get();
                    if (a.name == "model" && v && v->kind == ExprKind::Ident && v->text == dm->id)
                        ++direct;
                    if (a.name != "model" || !v || v->kind != ExprKind::Member || v->a.size() != 1 ||
                        v->a[0]->kind != ExprKind::Member || v->a[0]->text != "parts" || v->a[0]->a.size() != 1 ||
                        v->a[0]->a[0]->kind != ExprKind::Ident || v->a[0]->a[0]->text != dm->id)
                        continue;
                    ++reads;
                    const std::string part = v->text;
                    Element*          src  = nullptr;
                    for (ElementPtr& ch : pkg->children)
                        if (ch)
                            for (const Assignment& pa : ch->props)
                                if (pa.name == "Package.name" && pa.value &&
                                    pa.value->kind == ExprKind::StringLit && pa.value->text == part)
                                    src = ch.get();
                    if (!src || src->tok_begin < 0)
                    {
                        err(a.loc, "'" + dm->id + "' has no part '" + part + "': its Package's elements name "
                                   "theirs with Package.name");
                        continue;
                    }
                    // The parts share one delegate object; these copies do
                    // not, and a model or DelegateModel the part holds would be
                    // declared once per view -- a cascade of duplicate-id
                    // errors said it badly (dilc review pass 2, 2026-10-18).
                    if (++served[part] == 2)
                    {
                        const Element* held = hoisted_model_in(*src);
                        if (held)
                        {
                            err(a.loc, "part '" + part + "' of '" + dm->id + "' serves two views, "
                                       "and it holds '" + held->id + "': give each view its own part");
                            continue;
                        }
                    }
                    else if (served[part] > 2 && hoisted_model_in(*src))
                        continue;   // said once, on the second view
                    ElementPtr copy = reparse(src->tok_begin);
                    copy->props.erase(std::remove_if(copy->props.begin(), copy->props.end(),
                                                     [](const Assignment& x) { return x.name == "Package.name"; }),
                                      copy->props.end());
                    copy->attached_as = "delegate";
                    u.children.push_back(std::move(copy));
                    auto id   = make(ExprKind::Ident, a.loc);
                    id->text  = dm->id;
                    a.value   = std::move(id);
                }
                for (size_t i = 0; i < u.children.size(); ++i)
                    if (u.children[i])
                        use(*u.children[i]);
            };
            use(root);
            // A Package nothing asks for would simply vanish with the erase
            // below, the view over `model: dm` left wondering where its
            // delegate went (dilc review pass 2, 2026-10-18). A DelegateModel
            // nothing reads at all harms no one; its Package goes with it.
            if (reads == 0 && direct > 0)
                err(pkg->loc, "nothing uses the Package delegate of '" + dm->id + "': a view "
                              "takes a part of it as its model, as in `model: " + dm->id +
                              ".parts.list`");
            dm->children.erase(dm->children.begin() + (long)at);
        }

        // Whatever Package the rounds above did not retire -- the delegate of
        // a DelegateModel without an id, a plain view delegate, a stray child
        // -- used to fall through to sema, which knows no such element (dilc
        // review pass 2, 2026-10-18). Said here, where the word means something.
        if (!gave_up)
        {
            std::function<void(const Element&)> strays = [&](const Element& e) {
                if (e.kind == "Package")
                    err(e.loc, "a Package goes on the delegate of a DelegateModel with an id; "
                               "each view then takes a part of it as its model, as in "
                               "`model: dm.parts.list`");
                for (const ElementPtr& ch : e.children)
                    if (ch)
                        strays(*ch);
            };
            strays(root);
        }
    }

    //-------------------------------------------------------------------------
    // Inline Components
    //-------------------------------------------------------------------------

    // The element a Component holds, parsed again from its tokens: a tree of
    // its own for each place that uses it. Anything wrong in it was said the
    // first time.
    ElementPtr reparse(int at)
    {
        const size_t saved   = i_;
        const bool   was     = quiet_;
        i_     = (size_t)at;
        quiet_ = true;
        auto e       = std::make_unique<Element>();
        e->loc       = peek().loc;
        e->tok_begin = at;
        e->kind      = next().text;
        next();   // '{'
        body(*e, nullptr);
        expect_punct("}");
        quiet_ = was;
        i_     = saved;
        return e;
    }

    static void collect_components(Element& e, std::map<std::string, Element*>& out)
    {
        if (e.kind == "Component" && !e.id.empty())
            out.emplace(e.id, &e);
        for (ElementPtr& ch : e.children)
            if (ch)
                collect_components(*ch, out);
    }

    // The element a Component is a template for, or null.
    static Element* component_content(Element& comp)
    {
        for (ElementPtr& ch : comp.children)
            if (ch && ch->kind != "Component" && ch->attached_as.empty() && ch->tok_begin >= 0)
                return ch.get();
        return nullptr;
    }

    // The names a choice between Components can end in: `a`, and each side of
    // `c ? a : b`, once.
    static void leaf_names(const Expr& e, std::vector<std::string>& out)
    {
        if (e.kind == ExprKind::Ident)
        {
            for (const std::string& n : out)
                if (n == e.text)
                    return;
            out.push_back(e.text);
            return;
        }
        if (e.kind == ExprKind::Ternary && e.a.size() == 3)
        {
            leaf_names(*e.a[1], out);
            leaf_names(*e.a[2], out);
        }
    }

    // `delegate: note`, where note is a Component written in this component:
    // a copy of what the Component holds, as if written there.
    // Whether `name.create(` is written anywhere in the file.
    bool created_anywhere(const std::string& name) const
    {
        for (size_t i = 0; i + 3 < t_.size(); ++i)
        {
            // `name.create(`, and `name.createObject(`.
            if (t_[i].kind == Tok::Ident && t_[i].text == name && t_[i + 1].kind == Tok::Punct &&
                t_[i + 1].text == "." && t_[i + 2].kind == Tok::Ident &&
                (t_[i + 2].text == "create" || t_[i + 2].text == "createObject") &&
                t_[i + 3].kind == Tok::Punct && t_[i + 3].text == "(")
                return true;
            // `.push(name`, `.replace(name` and `.pushImmediate(name`: a page a
            // StackView makes of it.
            if (t_[i].kind == Tok::Punct && t_[i].text == "." && t_[i + 1].kind == Tok::Ident &&
                (t_[i + 1].text == "push" || t_[i + 1].text == "replace" || t_[i + 1].text == "pushImmediate") &&
                t_[i + 2].kind == Tok::Punct && t_[i + 2].text == "(" && t_[i + 3].kind == Tok::Ident &&
                t_[i + 3].text == name)
                return true;
            // `initialItem: name`: the page a StackView starts on, made of it
            // (stack_initial_items() pushes it).
            if (t_[i].kind == Tok::Ident && t_[i].text == "initialItem" && t_[i + 1].kind == Tok::Punct &&
                t_[i + 1].text == ":" && t_[i + 2].kind == Tok::Ident && t_[i + 2].text == name &&
                !(t_[i + 3].kind == Tok::Punct && (t_[i + 3].text == "." || t_[i + 3].text == "(")))
                return true;
        }
        return false;
    }

    // Whether a Component's id is named anywhere but where it is declared:
    // a Component nothing names is never made (File::unused_components).
    bool named_anywhere(const Element& comp) const
    {
        for (size_t i = 0; i < t_.size(); ++i)
        {
            if (t_[i].kind != Tok::Ident || t_[i].text != comp.id)
                continue;
            const bool declared = i >= 2 && t_[i - 1].kind == Tok::Punct && t_[i - 1].text == ":" &&
                                  t_[i - 2].kind == Tok::Ident && t_[i - 2].text == "id";
            if (!declared)
                return true;
        }
        return false;
    }

    // Records a Component nothing names, once however many copies of a
    // template hold it: where it is written, from its kind to its '}'.
    void note_unused(const Element& comp)
    {
        if (comp.tok_begin < 0 || !unused_seen_.insert(comp.tok_begin).second)
            return;
        UnusedComponent u;
        u.id    = comp.id;
        u.begin = t_[(size_t)comp.tok_begin].loc;
        u.end   = u.begin;
        int depth = 0;
        for (size_t i = (size_t)comp.tok_begin; i < t_.size(); ++i)
        {
            if (t_[i].kind != Tok::Punct)
                continue;
            if (t_[i].text == "{")
                ++depth;
            else if (t_[i].text == "}" && --depth == 0)
            {
                u.end = t_[i].loc;
                break;
            }
        }
        unused_.push_back(std::move(u));
    }

    // `StackView { initialItem: comp }`, comp a Component: this makes the first
    // page of it. Lowered to what a screen writes for that itself --
    // `Component.onCompleted: stack.pushImmediate(comp)` on the StackView,
    // ahead of a handler it has already -- so the page is made the way
    // push(comp) makes one (dilc review 2026-10-28: the C++ named a member
    // the Component never has).
    void stack_initial_items(Element& root, const std::map<std::string, Element*>& comps)
    {
        std::function<void(Element&)> walk = [&](Element& e) {
            if (e.kind == "Component")
                return;   // a template's own are rewritten in each copy
            for (size_t i = 0; i < e.props.size(); ++i)
            {
                const Assignment& a = e.props[i];
                if (a.name != "initialItem" || !a.value || a.value->kind != ExprKind::Ident ||
                    !comps.count(a.value->text))
                    continue;
                if (e.id.empty())
                {
                    e.id      = "dilStack" + std::to_string(stacks_made_++) + "_";
                    e.made_id = true;
                }
                auto call  = make(ExprKind::Call, a.loc);
                call->text = "pushImmediate";
                call->qual = e.id;
                call->object       = make(ExprKind::Ident, a.loc);
                call->object->text = e.id;
                call->a.push_back(make(ExprKind::Ident, a.value->loc));
                call->a.back()->text = a.value->text;
                auto st   = std::make_unique<Stmt>();
                st->kind  = StmtKind::Expr;
                st->loc   = a.loc;
                st->value = std::move(call);

                Handler* done = nullptr;
                for (Handler& h : e.handlers)
                    if (h.name == "Component.onCompleted" && !h.is_native)
                        done = &h;
                if (!done)
                {
                    Handler h;
                    h.loc  = a.loc;
                    h.name = "Component.onCompleted";
                    e.handlers.push_back(std::move(h));
                    done = &e.handlers.back();
                }
                done->initial_item = true;
                done->body.stmts.insert(done->body.stmts.begin(), std::move(st));
                e.props.erase(e.props.begin() + (long)i);
                --i;
            }
            for (ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch);
        };
        walk(root);
    }

    void expand_components(Element& root, int depth,
                           const std::map<std::string, Element*>* around = nullptr)
    {
        std::map<std::string, Element*> comps;
        if (around)
            comps = *around;   // a copy can use a Component written outside it
        collect_components(root, comps);
        if (comps.empty())
            return;
        stack_initial_items(root, comps);

        // A Component created while running is compiled once, where
        // it is written, as a block beside it that never has copies of its own.
        if (depth <= 8)
        {
            std::vector<std::pair<Element*, Element*>> made;   // (where, Component)
            std::function<void(Element&)> find = [&](Element& e) {
                for (ElementPtr& ch : e.children)
                {
                    if (!ch)
                        continue;
                    if (ch->kind == "Component")
                    {
                        if (!ch->id.empty() && created_anywhere(ch->id))
                            made.push_back({ &e, ch.get() });
                        else if (!ch->id.empty() && !named_anywhere(*ch))
                        {
                            note_unused(*ch);
                            if (g_make_unused_components)
                                made.push_back({ &e, ch.get() });
                        }
                        continue;   // what is inside a template is the template's
                    }
                    find(*ch);
                }
            };
            find(root);
            for (const auto& m : made)
            {
                Element* content = component_content(*m.second);
                if (!content)
                    continue;
                auto blk              = std::make_unique<Element>();
                blk->loc              = m.second->loc;
                blk->repeat           = true;
                blk->kind             = "for";
                blk->detached         = true;
                blk->creatable        = m.second->id;
                blk->repeat_model_loc = m.second->loc;
                blk->repeat_from      = make(ExprKind::Number, m.second->loc);
                blk->repeat_from->is_int = true;
                blk->repeat_to        = make(ExprKind::Number, m.second->loc);
                blk->repeat_to->is_int   = true;
                ElementPtr copy     = reparse(content->tok_begin);
                copy->from_component = m.second->id;
                expand_components(*copy, depth + 1, &comps);
                blk->children.push_back(std::move(copy));
                m.first->children.push_back(std::move(blk));
            }
        }
        std::vector<Element*> all;
        std::function<void(Element&)> walk = [&](Element& e) {
            all.push_back(&e);
            if (e.kind == "Component")
                return;   // a template is used where it is named, not where it is written
            for (ElementPtr& ch : e.children)
                if (ch)
                    walk(*ch);
        };
        walk(root);
        for (Element* e : all)
        {
            // A Loader's sourceComponent can name several: each is made ready,
            // and sema decides when each is the one shown.
            for (const Assignment& a : e->props)
            {
                if (a.name != "sourceComponent" || !a.value)
                    continue;
                std::vector<std::string> named;
                leaf_names(*a.value, named);
                for (const std::string& n : named)
                {
                    const auto it = comps.find(n);
                    if (it == comps.end())
                        continue;
                    if (depth > 8)
                    {
                        if (!deep_said_++)
                            err(a.loc, "'" + n + "' is used inside Components nested more than 8 "
                                       "deep; make the innermost a component of its own");
                        continue;
                    }
                    Element* content = component_content(*it->second);
                    if (!content)
                        continue;
                    ElementPtr copy     = reparse(content->tok_begin);
                    copy->attached_as    = "choice";
                    copy->from_component = n;
                    expand_components(*copy, depth + 1, &comps);
                    e->children.push_back(std::move(copy));
                }
            }
            for (size_t i = 0; i < e->props.size(); ++i)
            {
                Assignment& a = e->props[i];
                const bool element_valued = a.name == "delegate" || a.name == "highlight" ||
                                            a.name == "header" || a.name == "footer" ||
                                            a.name == "section.delegate";
                if (!element_valued || !a.value || a.value->kind != ExprKind::Ident)
                    continue;
                const auto it = comps.find(a.value->text);
                if (it == comps.end())
                    continue;
                Element* content = component_content(*it->second);
                if (!content)
                    continue;
                if (depth > 8)
                {
                    // Left as a name, `delegate: comp` reached sema as an
                    // unknown property's value (dilc review 2026-10-19).
                    if (!deep_said_++)
                        err(a.loc, "'" + a.value->text + "' is used inside Components nested more "
                                   "than 8 deep; make the innermost a component of its own");
                    continue;
                }
                ElementPtr copy     = reparse(content->tok_begin);
                copy->attached_as    = a.name;
                copy->from_component = it->first;
                expand_components(*copy, depth + 1, &comps);
                e->children.push_back(std::move(copy));
                e->props.erase(e->props.begin() + (long)i);
                --i;
            }
        }
    }

    // Members common to a component and a plain element. `comp` is null inside
    // a child element, where declarations are not allowed.
    void body(Element& el, Component* comp)
    {
        Nest level(*this);
        if (too_deep("elements are"))
            return;
        while (!at_end() && !is_punct("}"))
        {
            // A `;` after a handler's `{ }` or a child element -- `onX: { };
            // text: "a"` on one line -- separates members as it does after a
            // value (dilc review 2026-10-19).
            if (accept_punct(";"))
                continue;

            const Token& t = peek();

            if (t.kind != Tok::Ident)
            {
                err(t.loc, "expected a property, a handler, or a child element");
                recover();
                continue;
            }

            if (t.text == "id" && is_punct(":", 1))
            {
                next(); next();
                if (!el.id.empty())
                    err(t.loc, "this " + el.kind + " already has the id '" + el.id +
                               "'; an element has one id");
                el.id = expect_ident("an id");
                accept_punct(";");
                continue;
            }

            // `fragment { ... }` -- a ShaderEffect's GLSL, swallowed whole by
            // the lexer and recorded as its `fragmentShader`. Written this way
            // rather than as a string because GLSL is mostly braces and every
            // one of them would otherwise have to be escaped.
            if ((t.text == "fragment" || t.text == "vertex") && peek(1).kind == Tok::Raw)
            {
                Assignment a;
                a.loc  = t.loc;
                // `vertex { }` is its vertexShader the same way.
                a.name = t.text == "vertex" ? "vertexShader" : "fragmentShader";
                next();
                const Token& raw = next();
                a.value = make(ExprKind::StringLit, raw.loc);
                a.value->text = raw.text;
                el.props.push_back(std::move(a));
                accept_punct(";");
                continue;
            }

            // A repeated block: `for i in 0..count { Rectangle { ... } }`, and
            // over a model, `for c[i] in contacts { ... }`.
            if (t.text == "for" && peek(1).kind == Tok::Ident &&
                (is_ident("in", 2) ||
                 (is_punct("[", 2) && peek(3).kind == Tok::Ident && is_punct("]", 4) &&
                  is_ident("in", 5))))
            {
                el.children.push_back(repeat_block());
                continue;
            }

            // `if cond { Elem { } } else { Elem { } }`, whose branches each
            // have a copy while their condition holds.
            if (t.text == "if" && !is_punct(":", 1) && !is_punct("{", 1) && !is_punct(".", 1))
            {
                if_blocks(el);
                continue;
            }

            // `readonly property`, `required property`, `default property`,
            // and `persist property`.
            // `persist(key: expr) property` too.
            const bool modified = ((t.text == "readonly" || t.text == "required" ||
                                    t.text == "default"  || t.text == "persist") &&
                                   is_ident("property", 1)) ||
                                  (t.text == "persist" && is_punct("(", 1));

            // `property function name(p: T) -> R { ... }`: a function an
            // instance may replace.
            if (t.text == "property" && is_ident("function", 1))
            {
                next();   // 'property'
                FuncDecl f   = func_decl();
                f.replaceable = true;
                if (comp)
                    comp->funcs.push_back(std::move(f));
                else
                    err(t.loc, "a property function belongs to the component, on its root "
                               "element; '" + f.name + "' is written on a child element");
                continue;
            }

            // `property var f: (x) => x * 2`, `property var g: function(a) { ... }`:
            // A function held in a property, which is DIL's property
            // function -- an instance may give it another body as is given
            // the property another function (dilc review 2026-10-19).
            if (t.text == "property" && peek(1).kind == Tok::Ident && peek(1).text != "alias" &&
                peek(2).kind == Tok::Ident && is_punct(":", 3) &&
                (arrow_at(4) || (is_ident("function", 4) && is_punct("(", 5))))
            {
                next();   // 'property'
                next();   // the type: var, or whatever was written
                FuncDecl f;
                f.loc         = peek().loc;
                f.name        = next().text;
                f.replaceable = true;
                next();   // ':'
                f.body.stmts  = arrow_value(f.params, &f.ret, &f.ret_declared);
                if (comp)
                    comp->funcs.push_back(std::move(f));
                else
                    err(t.loc, "a function held in a property belongs to the component, on its root "
                               "element; '" + f.name + "' is written on a child element");
                continue;
            }

            if ((t.text == "property" && peek(1).kind == Tok::Ident) || modified)
            {
                // On a child, sema decides: the element a repeated block makes
                // may declare its own.
                if (comp) comp->props.push_back(property_decl());
                else el.block_props.push_back(property_decl());
                continue;
            }

            // `slot background: bgHolder`, a part an instance may replace.
            if (t.text == "slot" && peek(1).kind == Tok::Ident &&
                (is_punct(":", 2) || (is_punct(".", 2) && peek(3).kind == Tok::Ident && is_punct(":", 4))))
            {
                SlotDecl s;
                s.loc = t.loc;
                next();   // 'slot'
                s.name = next().text;
                // `slot swipe.left: leftHolder`, a slot of a group, as a
                // grouped property is.
                if (is_punct(".") && peek(1).kind == Tok::Ident)
                {
                    next();
                    s.name += "." + next().text;
                }
                s.cxx = s.name;
                for (char& ch : s.cxx)
                    if (ch == '.')
                        ch = '_';
                next();   // ':'
                s.holder = expect_ident("the id of the element holding the slot");
                // `slot delegate: rowHolder clicked pick`: a slot inside a
                // repeated block whose element's `clicked` runs pick(index).
                if (peek().kind == Tok::Ident && peek().text == "clicked" && peek(1).kind == Tok::Ident)
                {
                    s.click_loc = next().loc;
                    s.click_fn  = next().text;
                }
                accept_punct(";");
                if (comp) comp->slots.push_back(std::move(s));
                else err(t.loc, "slots may only be declared on a component");
                continue;
            }

            // `enum ClosePolicy { NoAutoClose = 0, CloseOnEscape = 16 }` inside a
            // component, written inside a type. The values become the
            // component's whole-number constants, so `Popup.CloseOnEscape` reads as
            // and they join with `|` and `&`.
            if (t.text == "enum" && peek(1).kind == Tok::Ident && is_punct("{", 2))
            {
                if (!comp)
                {
                    err(t.loc, "an enum may only be declared on a component");
                    recover();
                    continue;
                }
                EnumDecl d = enum_decl();
                long long next = 0;
                for (EnumItem& it : d.items)
                {
                    if (!it.has_value)
                        it.value = next;
                    next = it.value + 1;
                    comp->consts.push_back(std::move(it));
                }
                continue;
            }

            // `signal` and `callback` are one thing under two names.
            if ((t.text == "callback" || t.text == "signal") && peek(1).kind == Tok::Ident)
            {
                if (comp) comp->callbacks.push_back(callback_decl());
                else { err(t.loc, "signals may only be declared on a component"); recover(); }
                continue;
            }

            // `Component.onCompleted: { ... }`, which is a handler rather than
            // an assignment, so it comes before the dotted-name branch below.
            // `Keys.onPressed: { ... }` is one too; `Keys.enabled: false` is not.
            if ((t.text == "Component" ||
                 ((t.text == "Keys" || t.text == "ListView" || t.text == "GridView" ||
                   t.text == "TableView" || t.text == "TreeView" || t.text == "StackView" ||
                   t.text == "Drag") &&
                  looks_like_handler(peek(2).text))) &&
                is_punct(".", 1) && peek(2).kind == Tok::Ident && is_punct(":", 3))
            {
                Handler h;
                h.loc = t.loc;
                const std::string group = next().text;
                next();   // '.'
                h.name = group + "." + next().text;
                next();   // ':'
                handler_body(h);
                el.handlers.push_back(std::move(h));
                continue;
            }

            // `animate width, color { duration: 200ms; easing: ease-out }`
            if (t.text == "animate" && peek(1).kind == Tok::Ident)
            {
                el.animates.push_back(animate_decl());
                continue;
            }

            // `states [ open when root.expanded : { band.width: 240 } ]`
            if (t.text == "states" && is_punct("[", 1))
            {
                states_block(el);
                continue;
            }

            // The way of writing a handler in a Connections:
            // `function onPicked(index, text) { ... }`. The names are the
            // signal's parameters in order, typed or not.
            if (t.text == "function" && peek(1).kind == Tok::Ident &&
                looks_like_handler(peek(1).text) && el.kind == "Connections")
            {
                Handler h;
                h.loc = t.loc;
                next();   // 'function'
                h.name           = next().text;
                h.has_param_list = true;
                expect_punct("(");
                while (!at_end() && !is_punct(")"))
                {
                    h.param_names.push_back(expect_ident("a parameter name"));
                    if (accept_punct(":"))
                        (void)parse_type("a parameter type");   // checked against the signal's
                    if (!accept_punct(","))
                        break;
                }
                expect_punct(")");
                handler_body(h);
                el.handlers.push_back(std::move(h));
                continue;
            }

            // `override function name(...) { }`: on the root of a component
            // based on another, in place of the base's function of that name.
            if (t.text == "override" && is_ident("function", 1) && peek(2).kind == Tok::Ident)
            {
                const Loc at = t.loc;
                next();   // 'override'
                FuncDecl f    = func_decl();
                f.is_override = true;
                if (comp) comp->funcs.push_back(std::move(f));
                else err(at, "'override function' belongs on a component's root, not on an element inside it");
                continue;
            }

            if (t.text == "function" && peek(1).kind == Tok::Ident)
            {
                // On a child: sema lowers it onto the component.
                if (comp) comp->funcs.push_back(func_decl());
                else el.local_func_decls.push_back(func_decl());
                continue;
            }

            // `rows test_add { ... }` (TestCase): component-level only.
            if (t.text == "rows" && peek(1).kind == Tok::Ident && is_punct("{", 2))
            {
                if (comp) comp->rows.push_back(rows_decl());
                else { err(peek().loc, "rows may only be declared on a component"); recover(); }
                continue;
            }

            if (looks_like_handler(t.text) && is_punct(":", 1))
            {
                el.handlers.push_back(handler());
                continue;
            }

            // A grouped property in block form: `border { color: ...; width: 1 }`.
            // Element kinds and component names are capitalised, so a lower-case
            // name before a '{' is always a group.
            if (is_punct("{", 1) && islower((unsigned char)t.text[0]))
            {
                const std::string group = next().text;
                next();   // '{'
                while (!at_end() && !is_punct("}"))
                {
                    if (peek().kind != Tok::Ident || !is_punct(":", 1))
                    {
                        err(peek().loc, "expected a property, as in " + group + " { color: \"#444\" }");
                        recover();
                        continue;
                    }
                    Assignment a;
                    a.loc  = peek().loc;
                    a.name = group + "." + next().text;
                    font_point_size(a.name);
                    next();   // ':'
                    a.value = expr();
                    accept_punct(";");
                    el.props.push_back(std::move(a));
                }
                expect_punct("}");
                continue;
            }

            if (is_punct("{", 1))
            {
                ElementPtr child = std::make_unique<Element>();
                child->loc       = t.loc;
                child->tok_begin = (int)i_;
                child->kind      = next().text;
                next();   // '{'
                body(*child, nullptr);
                expect_punct("}");
                el.children.push_back(std::move(child));
                continue;
            }

            // `NumberAnimation on x { ... }`, and `Behavior on x { ... }`: a
            // child that moves a property of the element it is written in.
            if (is_ident("on", 1) && peek(2).kind == Tok::Ident && isupper((unsigned char)t.text[0]))
            {
                size_t k = 3;
                while (is_punct(".", k) && peek(k + 1).kind == Tok::Ident)
                    k += 2;
                if (is_punct("{", k))
                {
                    ElementPtr child = std::make_unique<Element>();
                    child->loc  = t.loc;
                    child->kind = next().text;
                    next();   // 'on'
                    child->on_loc  = peek().loc;
                    child->on_prop = next().text;
                    while (is_punct("."))
                    {
                        next();
                        child->on_prop += "." + next().text;
                    }
                    next();   // '{'
                    body(*child, nullptr);
                    expect_punct("}");
                    el.children.push_back(std::move(child));
                    continue;
                }
            }

            // A ScriptAction's `script`: statements, written as a handler's are.
            if (t.text == "script" && is_punct(":", 1) &&
                (el.kind == "ScriptAction" || el.kind == "StateChangeScript"))
            {
                Handler h;
                h.loc  = t.loc;
                h.name = next().text;
                next();   // ':'
                handler_body(h);
                el.handlers.push_back(std::move(h));
                continue;
            }

            // `transform: [ Rotation { }, Translate { } ]` -- several elements
            // as one property's value, in the order they are written, which is
            // the order the matrices multiply in. `states: [ State { } ]`
            // and `transitions: [ Transition { } ]` are read the same way.
            if ((t.text == "transform" || t.text == "states" || t.text == "transitions" ||
                 t.text == "groups") &&
                is_punct(":", 1) && is_punct("[", 2))
            {
                const std::string name = next().text;
                next();   // ':'
                next();   // '['
                while (!is_punct("]", 0))
                {
                    if (peek(0).kind != Tok::Ident || !is_punct("{", 1))
                    {
                        err(peek(0).loc, name == "transform"
                            ? std::string("'transform' takes a list of Rotation, Scale and "
                                          "Translate blocks")
                            : name == "states" ? std::string("'states' takes a list of State blocks")
                            : name == "groups" ? std::string("'groups' takes a list of "
                                                             "DelegateModelGroup blocks")
                                               : std::string("'transitions' takes a list of "
                                                             "Transition blocks"));
                        break;
                    }
                    ElementPtr step = std::make_unique<Element>();
                    step->loc  = peek(0).loc;
                    step->kind = next().text;
                    next();   // '{'
                    body(*step, nullptr);
                    expect_punct("}");
                    step->attached_as = name;
                    el.children.push_back(std::move(step));
                    if (!accept_punct(","))
                        break;
                }
                expect_punct("]");
                accept_punct(";");
                continue;
            }

            // An element as a property's value, as for a validator:
            // `validator: IntValidator { bottom: 0 }`, and a single-entry
            // `transform:`. Anything else that looks like it is a struct
            // literal.
            // `transform:` takes whatever is written and lets sema say what is
            // wrong with it, so `transform: Rectangle { }` is answered with the
            // three that are allowed rather than "no property 'transform'".
            if (is_punct(":", 1) && peek(2).kind == Tok::Ident && is_punct("{", 3) &&
                (t.text == "transform" || t.text == "gradient" || t.text == "fillGradient" || t.text == "mesh" ||
                 t.text == "states" || t.text == "transitions" ||
                 t.text == "add" || t.text == "move" || t.text == "populate" ||
                 t.text == "remove" || t.text == "displaced" || t.text == "addDisplaced" ||
                 t.text == "removeDisplaced" || t.text == "moveDisplaced" ||
                 t.text == "delegate" || t.text == "sourceComponent" || peek(2).text == "ListModel" ||
                 peek(2).text == "DelegateModel" || peek(2).text == "ObjectModel" || t.text == "groups" ||
                 t.text == "path" ||
                 t.text == "highlight" || t.text == "header" || t.text == "footer" ||
                 peek(2).text == "IntValidator" ||
                 peek(2).text == "DoubleValidator" ||
                 peek(2).text == "RegularExpressionValidator"))
            {
                ElementPtr child = std::make_unique<Element>();
                child->loc = t.loc;
                const std::string name = next().text;
                next();   // ':'
                child->tok_begin = (int)i_;
                child->kind      = next().text;
                next();   // '{'
                body(*child, nullptr);
                expect_punct("}");
                child->attached_as = name;
                el.children.push_back(std::move(child));
                continue;
            }

            // `contentItem: Text { ... }`, an element as the value of a
            // slot. What reads as a struct literal is left as one, and sema
            // turns it into an element when the name is a slot; anything a
            // struct literal cannot hold -- a child, a dotted name, a handler --
            // is an element.
            if (is_punct(":", 1) && peek(2).kind == Tok::Ident && is_punct("{", 3) &&
                !t.text.empty() && std::islower((unsigned char)t.text[0]) &&
                std::isupper((unsigned char)peek(2).text[0]))
            {
                const size_t at     = i_;
                const bool   was    = quiet_;
                const int    before = quiet_errors_;
                quiet_ = true;
                next();   // the name
                next();   // ':'
                const Token& kind = peek();
                next();   // the kind, leaving us on its '{'
                ExprPtr lit = struct_lit(kind);
                quiet_ = was;
                // A Transition is an element whatever it holds: `popEnter:
                // Transition { }`, empty, read as a struct literal and never
                // reached StackView's transitions (dilc review 2026-10-19).
                const bool clean = quiet_errors_ == before && kind.text != "Transition";
                quiet_errors_ = before;
                i_ = at;
                if (!clean)
                {
                    ElementPtr child = std::make_unique<Element>();
                    child->loc = t.loc;
                    const std::string name = next().text;
                    next();   // ':'
                    child->tok_begin = (int)i_;
                    child->kind      = next().text;
                    next();   // '{'
                    body(*child, nullptr);
                    expect_punct("}");
                    accept_punct(";");
                    child->slot_name = name;
                    el.children.push_back(std::move(child));
                    continue;
                }
            }

            // A function-valued property: `textFromValue: function(v, l) { }`
            // or an arrow. The body is a handler's, given to the function.
            if (is_punct(":", 1) && ((is_ident("function", 2) && is_punct("(", 3)) || arrow_at(2)))
            {
                Handler h;
                h.loc            = t.loc;
                h.name           = next().text;
                next();   // ':'
                h.function_value = true;
                handler_body(h);
                el.handlers.push_back(std::move(h));
                continue;
            }

            if (is_punct(":", 1))
            {
                Assignment a;
                a.loc  = t.loc;
                a.name = next().text;
                next();   // ':'
                a.value = expr();
                accept_punct(";");
                el.props.push_back(std::move(a));
                continue;
            }

            // `currentIndex <=> root.page`: a two-way binding. This property
            // starts as the other side is, and each follows the other.
            if (is_punct("<=>", 1))
            {
                Assignment a;
                a.loc    = t.loc;
                a.name   = next().text;
                next();   // '<=>'
                a.twoway = true;
                a.value  = expr();
                accept_punct(";");
                el.props.push_back(std::move(a));
                continue;
            }

            // An attached property whose value is an element, which attaches a
            // scroll bar: `ScrollBar.vertical: ScrollBar { ... }`.
            if (is_punct(".", 1) && peek(2).kind == Tok::Ident && is_punct(":", 3) &&
                peek(4).kind == Tok::Ident && is_punct("{", 5))
            {
                ElementPtr child = std::make_unique<Element>();
                child->loc = t.loc;
                std::string name = next().text;   // the attaching type
                next();                           // '.'
                name += "." + next().text;
                next();                           // ':'
                child->kind = next().text;
                next();                           // '{'
                body(*child, nullptr);
                expect_punct("}");
                child->attached_as = name;
                el.children.push_back(std::move(child));
                continue;
            }

            // A grouped or attached property in dot form: `border.color: ...`,
            // `font.pixelSize: 14`, `Layout.columnSpan: 2`, and a group inside an
            // attached type, as `Drag.hotSpot.x: 30` is.
            if (is_punct(".", 1) && peek(2).kind == Tok::Ident &&
                (is_punct(":", 3) ||
                 (is_punct(".", 3) && peek(4).kind == Tok::Ident && is_punct(":", 5))))
            {
                Assignment a;
                a.loc = t.loc;
                a.name = next().text;   // the group or the attaching type
                next();                 // '.'
                if (a.name == "SplitView" && split_view_attached(peek().text))
                    a.name = "Layout";
                a.name += "." + next().text;
                if (is_punct(".", 0))
                {
                    next();             // '.'
                    a.name += "." + next().text;
                }
                next();                 // ':'
                font_point_size(a.name);
                a.value = expr();
                accept_punct(";");
                el.props.push_back(std::move(a));
                continue;
            }

            err(t.loc, "expected ':' or '{' after '" + t.text + "'");
            recover();
        }

        // A property given twice, or a signal handled twice, in one element
        // body: both are refused ("Property value set multiple times"), and so
        // does DIL, since only one of the two values could win and every part
        // of dilc would have to agree on which.
        for (size_t i = 0; i < el.props.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                if (el.props[k].name == el.props[i].name)
                {
                    err(el.props[i].loc, "'" + el.props[i].name + "' is given twice on this " +
                                         el.kind + " (the other is on line " +
                                         std::to_string(el.props[k].loc.line) + "); write it once");
                    break;
                }
        // ...and a slot given two elements, or a literal and an element: the
        // derived root kept only the last in silence (dilc review 2026-10-19).
        for (size_t i = 0; i < el.children.size(); ++i)
        {
            const Element* ci = el.children[i].get();
            if (!ci || ci->slot_name.empty())
                continue;
            Loc  other{};
            bool twice = false;
            for (size_t k = 0; k < i && !twice; ++k)
                if (el.children[k] && el.children[k]->slot_name == ci->slot_name)
                {
                    other = el.children[k]->loc;
                    twice = true;
                }
            for (const Assignment& pa : el.props)
                if (!twice && pa.name == ci->slot_name)
                {
                    other = pa.loc;
                    twice = true;
                }
            if (twice)
                err(ci->loc, "'" + ci->slot_name + "' is given twice on this " + el.kind +
                             " (the other is on line " + std::to_string(other.line) + "); write it once");
        }
        for (size_t i = 0; i < el.handlers.size(); ++i)
            for (size_t k = 0; k < i; ++k)
                if (el.handlers[k].name == el.handlers[i].name)
                {
                    err(el.handlers[i].loc, "'" + el.handlers[i].name + "' is written twice on this " +
                                            el.kind + " (the other is on line " +
                                            std::to_string(el.handlers[k].loc.line) +
                                            "); put both in one handler");
                    break;
                }

        if (el.kind == "Menu")
            nest_submenus(el);
        else if (el.kind == "MenuBar")
            nest_bar_menus(el);
    }

    // The id a wrapped menu is given when it was written without one: its
    // entry opens it by name.
    std::string submenu_id(const Element& menu)
    {
        return menu.id.empty() ? "dil_submenu_" + std::to_string(submenus_++) : std::string();
    }

    // MenuBar takes Menus: `MenuBar { Menu { title: "&File" ... } }`
    // is an entry named by the title that opens the menu. Written here as what
    // DIL's MenuBar holds -- a MenuBarItem with the Menu inside it, opening it
    // when clicked -- so sema, the controls and a host's own menu bar (the
    // Mac's, which reads MenuBarItem and the Menu inside it) see ordinary
    // elements:
    //
    //     MenuBarItem { text: "&File"; onClicked: m.open(); Menu { id: m ... } }
    //
    // A Menu with no title is left alone, as a submenu's is.
    void nest_bar_menus(Element& el)
    {
        for (ElementPtr& child : el.children)
            if (child && child->kind == "Menu" && has_title(*child))
                wrap_titled_menu(child, true, submenu_id(*child));
    }

    // A submenu: a `Menu { title: "Save" ... }` written inside a Menu is a
    // row of the outer menu that opens the inner one. Written here as what DIL
    // has already -- a MenuItem with the inner Menu inside it, the row saying
    // it is a submenu's (its arrow, and no closing of its own) and opening the
    // inner menu when picked -- so sema and the controls see ordinary
    // elements:
    //
    //     MenuItem { text: "Save"; dil_submenu: true
    //                onTriggered: sub.dil_openSubmenu()
    //                Menu { id: sub ... } }
    //
    // A Menu inside a Menu with no title is left alone.
    //
    // Only what is written `Menu` is known here, one file being read: a
    // component based on Menu (`BarMenu : Menu`), on either side, is the
    // loader's (nest_derived_menus()).
    void nest_submenus(Element& el)
    {
        for (ElementPtr& child : el.children)
            if (child && child->kind == "Menu" && has_title(*child))
                wrap_titled_menu(child, false, submenu_id(*child));
    }

    // `for i in 0..count { <one element> }`. The block itself is not an element;
    // it stands for however many copies of its child exist at run time.
    ElementPtr repeat_block()
    {
        auto rep = std::make_unique<Element>();
        rep->loc        = peek().loc;
        rep->repeat     = true;
        rep->kind       = "for";
        next();                                        // 'for'
        const std::string first = expect_ident("a loop variable");
        std::string       index;
        if (accept_punct("["))
        {
            index = expect_ident("the name of the index");
            expect_punct("]");
        }
        next();                                        // 'in'
        rep->repeat_model_loc = peek().loc;
        ExprPtr from = header_expr();
        if (accept_punct(".."))
        {
            // A range: the one name is the index.
            if (!index.empty())
                err(rep->loc, "a range gives each copy its number, as in for i in 0..n; "
                              "`" + first + "[" + index + "]` is for a model");
            rep->repeat_var  = first;
            rep->repeat_from = std::move(from);
            rep->repeat_to   = header_expr();
        }
        else
        {
            // A model: the first name is the row, the one in brackets the index.
            rep->repeat_row   = first;
            rep->repeat_var   = index;
            rep->repeat_model = std::move(from);
        }

        if (!is_punct("{"))
        {
            err(peek().loc, "expected '{' after the for header");
            return rep;
        }
        next();
        while (!at_end() && !is_punct("}"))
        {
            if (accept_punct(";"))
                continue;
            if (peek().kind != Tok::Ident || !is_punct("{", 1))
            {
                err(peek().loc, "a repeated block holds one element");
                recover();
                continue;
            }
            auto child = std::make_unique<Element>();
            child->loc       = peek().loc;
            child->tok_begin = (int)i_;
            child->kind      = next().text;
            next();   // '{'
            body(*child, nullptr);
            expect_punct("}");
            rep->children.push_back(std::move(child));
        }
        expect_punct("}");
        return rep;
    }

    // `if a { A { } } else if b { B { } } else { C { } }`: a block per branch,
    // each with a condition that holds only when the ones before it do not.
    void if_blocks(Element& el)
    {
        std::vector<Element*> made;    // the branches, in order
        std::vector<ExprPtr>  conds;   // each one's own condition; null for the `else`
        if_branches(el, made, conds);

        // Two branches -- `if`, `if / else` -- carry their whole condition,
        // `a` and `!a`. A longer chain keeps each branch's own (Element::
        // if_chain): one that carried a clone of every condition before it
        // lowered n branches to n*n/2 expressions (dilc review 2026-11-01).
        if (made.size() >= 3)
        {
            for (size_t i = 0; i < made.size(); ++i)
            {
                made[i]->if_chain    = true;
                made[i]->repeat_cond = std::move(conds[i]);
            }
            return;
        }
        for (size_t i = 0; i < made.size(); ++i)
        {
            // !a && !b && c
            ExprPtr all = conds[i] ? clone(*conds[i]) : nullptr;
            for (size_t k = i; k-- > 0;)
            {
                ExprPtr no = make(ExprKind::Unary, conds[k]->loc);
                no->op     = "!";
                no->a.push_back(clone(*conds[k]));
                if (!all)
                {
                    all = std::move(no);
                    continue;
                }
                ExprPtr both = make(ExprKind::Binary, conds[k]->loc);
                both->op     = "&&";
                both->a.push_back(std::move(no));
                both->a.push_back(std::move(all));
                all = std::move(both);
            }
            made[i]->repeat_cond = std::move(all);
        }
    }

    void if_branches(Element& el, std::vector<Element*>& made, std::vector<ExprPtr>& conds)
    {
        int branch = 0;
        for (;;)
        {
            auto rep = std::make_unique<Element>();
            rep->loc    = peek().loc;
            rep->repeat = true;
            rep->kind   = "if";
            rep->branch = branch++;

            ExprPtr cond;
            if (is_ident("if"))
            {
                next();   // 'if'
                rep->repeat_model_loc = peek().loc;
                cond = header_expr();
            }
            else
            {
                rep->repeat_model_loc = rep->loc;
            }

            if (!is_punct("{"))
            {
                err(peek().loc, "expected '{' after the if condition");
                return;
            }
            next();
            while (!at_end() && !is_punct("}"))
            {
                if (accept_punct(";"))
                    continue;
                if (peek().kind != Tok::Ident || !is_punct("{", 1))
                {
                    err(peek().loc, "an if block holds one element");
                    recover();
                    continue;
                }
                auto child = std::make_unique<Element>();
                child->loc       = peek().loc;
                child->tok_begin = (int)i_;
                child->kind      = next().text;
                next();   // '{'
                body(*child, nullptr);
                expect_punct("}");
                rep->children.push_back(std::move(child));
            }
            expect_punct("}");
            made.push_back(rep.get());
            const bool last = !cond;   // `else { }` ends it
            conds.push_back(std::move(cond));
            el.children.push_back(std::move(rep));
            if (last)
                return;

            if (!is_ident("else"))
                return;
            next();   // 'else'
            if (!is_ident("if") && !is_punct("{"))
            {
                err(peek().loc, "expected 'if' or '{' after 'else'");
                return;
            }
        }
    }

    // `animate width, border.color { duration: 200ms; easing: ease-out }`. What
    // the names mean is sema's business; here they are only dotted paths.
    AnimateDecl animate_decl()
    {
        AnimateDecl a;
        a.loc = next().loc;   // 'animate'
        do
        {
            AnimTarget t;
            t.loc = peek().loc;
            t.path.push_back(expect_ident("a property to animate"));
            while (is_punct(".") && peek(1).kind == Tok::Ident)
            {
                next();
                t.path.push_back(next().text);
            }
            a.targets.push_back(std::move(t));
        } while (accept_punct(","));

        if (!is_punct("{"))
        {
            err(peek().loc, "expected '{' after what to animate, as in "
                            "animate width { duration: 200ms }");
            return a;
        }
        next();

        while (!at_end() && !is_punct("}"))
        {
            if (peek().kind != Tok::Ident)
            {
                err(peek().loc, "an animation takes `duration`, `easing`, `delay`, "
                                "`iteration-count` and `direction`, as in "
                                "{ duration: 200ms; easing: ease-out }");
                recover();
                continue;
            }
            const Token key  = next();
            std::string name = key.text;   // Slint's names have dashes: iteration-count
            while (is_punct("-") && peek(1).kind == Tok::Ident)
            {
                next();
                name += "-" + next().text;
            }
            if (!accept_punct(":"))
            {
                err(peek().loc, "expected ':' after '" + name + "'");
                recover();
                continue;
            }

            if (name == "duration" || name == "delay")
            {
                double ms = 0.0;
                if (peek().kind == Tok::Number && (peek().unit == Unit::Ms || peek().unit == Unit::Sec))
                {
                    const Token n = next();
                    ms = n.unit == Unit::Sec ? n.num * 1000.0 : n.num;
                }
                else if (peek().kind == Tok::Number)
                {
                    err(peek().loc, "a duration needs a unit, ms or s, as in 200ms or 0.3s; "
                                    "a bare number could mean either");
                    next();
                }
                else
                {
                    err(peek().loc, "a duration is written as a number with a unit, as in "
                                    "200ms or 0.3s");
                    ExprPtr skipped = expr();
                }
                if (name == "duration")
                {
                    a.has_duration = true;
                    a.ms           = ms;
                }
                else
                {
                    a.delay = ms;
                }
            }
            else if (name == "easing")
            {
                easing_value(a);
            }
            else if (name == "iteration-count")
            {
                const bool negative = accept_punct("-");
                if (peek().kind == Tok::Number && peek().is_int && peek().unit == Unit::None)
                {
                    // Range-checked before the cast, which is undefined past
                    // an int (dilc review 2026-11-04h).
                    const Token& nt = next();
                    if (nt.num > 2147483647.0)
                        err(nt.loc, "'iteration-count' " + nt.text + " is out of range; -1 runs for ever");
                    const int n  = nt.num > 2147483647.0 ? 1 : (int)nt.num;
                    a.iterations = negative ? -n : n;
                }
                else
                {
                    err(peek().loc, "'iteration-count' is a whole number, or -1 for ever");
                    ExprPtr skipped = expr();
                }
            }
            else if (name == "direction")
            {
                const Loc   at  = peek().loc;
                std::string dir = expect_ident("a direction");
                while (is_punct("-") && peek(1).kind == Tok::Ident)
                {
                    next();
                    dir += "-" + next().text;
                }
                if (dir == "normal")                 a.direction = 0;
                else if (dir == "reverse")           a.direction = 1;
                else if (dir == "alternate")         a.direction = 2;
                else if (dir == "alternate-reverse") a.direction = 3;
                else if (!dir.empty())
                    err(at, "'direction' is normal, reverse, alternate or alternate-reverse, not '" +
                            dir + "'");
            }
            else
            {
                err(key.loc, "an animation takes `duration`, `easing`, `delay`, `iteration-count` "
                             "and `direction`, not '" + name + "'");
                ExprPtr skipped = expr();
            }
            accept_punct(";");
        }
        expect_punct("}");

        if (!a.has_duration)
            err(a.loc, "an animation needs a duration, as in animate width { duration: 200ms }");
        return a;
    }

    // An `animate`'s easing: Slint's names -- linear, ease, ease-in-out,
    // ease-out-bounce and the rest -- `cubic-bezier(x1, y1, x2, y2)`, or the named
    // `Easing.OutBack`. ease-in, ease-out and ease-in-out are CSS's curves.
    void easing_value(AnimateDecl& a)
    {
        const Loc   at   = peek().loc;
        std::string name = expect_ident("an easing curve");
        if (name.empty())
            return;

        if (name == "Easing" && accept_punct("."))
        {
            const std::string q = expect_ident("an easing curve's name, as in Easing.OutBack");
            if (easing_name_known(q) && q != "Bezier")
                a.easing = q;
            else if (!q.empty())
                err(at, "'Easing." + q + "' is not an easing curve; for a bezier write "
                        "cubic-bezier(x1, y1, x2, y2)");
            return;
        }

        while (is_punct("-") && peek(1).kind == Tok::Ident)
        {
            next();
            name += "-" + next().text;
        }

        if (name == "cubic-bezier")
        {
            expect_punct("(");
            std::vector<double> nums;
            while (!at_end() && !is_punct(")"))
            {
                const bool negative = accept_punct("-");
                if (peek().kind != Tok::Number || peek().unit != Unit::None)
                {
                    err(peek().loc, "cubic-bezier takes four numbers, as in cubic-bezier(0.4, 0, 0.2, 1)");
                    break;
                }
                const double n = next().num;
                nums.push_back(negative ? -n : n);
                if (!accept_punct(","))
                    break;
            }
            expect_punct(")");
            if (nums.size() != 4)
                err(at, "cubic-bezier takes four numbers: x1, y1, x2, y2");
            else if (nums[0] < 0.0 || nums[0] > 1.0 || nums[2] < 0.0 || nums[2] > 1.0)
                err(at, "a cubic-bezier's x values, its first and third numbers, are between 0 and 1");
            a.easing = "CubicBezier";
            a.points = nums;
            return;
        }

        static const struct { const char* slint; const char* dil; } kNames[] = {
            { "linear", "Linear" }, { "ease", "Ease" }, { "ease-in", "EaseIn" },
            { "ease-out", "EaseOut" }, { "ease-in-out", "EaseInOut" },
        };
        for (const auto& k : kNames)
            if (name == k.slint)
            {
                a.easing = k.dil;
                return;
            }

        // ease-in-quad, ease-out-bounce, ease-in-out-elastic, ...
        static const char* const kFamilies[] = { "quad", "cubic", "quart", "quint", "expo",
                                                 "sine", "back", "elastic", "bounce", "circ" };
        static const struct { const char* prefix; const char* dil; } kWays[] = {
            { "ease-in-out-", "InOut" }, { "ease-in-", "In" }, { "ease-out-", "Out" },
        };
        for (const auto& w : kWays)
        {
            const std::string p = w.prefix;
            if (name.compare(0, p.size(), p) != 0)
                continue;
            const std::string fam = name.substr(p.size());
            for (const char* f : kFamilies)
                if (fam == f)
                {
                    std::string cap = fam;
                    cap[0] = (char)toupper((unsigned char)cap[0]);
                    a.easing = std::string(w.dil) + cap;
                    return;
                }
            break;
        }

        err(at, "unknown easing '" + name + "'; DIL has linear, ease, ease-in, ease-out, "
                "ease-in-out, ease-in-quad to ease-in-out-circ for quad, cubic, quart, quint, "
                "expo, sine, back, elastic, bounce and circ, cubic-bezier(x1, y1, x2, y2), and "
                "Easing.OutBack and the rest");
    }

    // `states [ open when root.expanded : { band.width: 240; in { ... } } ... ]`
    void states_block(Element& el)
    {
        if (el.has_states)
            err(peek().loc, "one `states [ ]` per component; put every state in it");
        el.has_states = true;
        el.states_loc = next().loc;   // 'states'
        next();                       // '['

        while (!at_end() && !is_punct("]"))
        {
            StateDecl st;
            st.loc = peek().loc;
            if (peek().kind != Tok::Ident)
            {
                err(peek().loc, "expected a state, as in open when root.expanded : { band.width: 240 }");
                // A '}' here is almost always the states' missing ']'. It is
                // also the one token recover() stops in front of without
                // eating, and this loop ends on ']', not '}': staying re-erred
                // on the same token forever (dilc review pass 2, 2026-10-18).
                // Give the brace back to the element body instead.
                if (is_punct("}"))
                    break;
                recover();
                continue;
            }
            st.name = next().text;
            if (is_ident("extends"))
            {
                st.extends_loc = next().loc;
                st.extends     = expect_ident("the state this one extends");
            }
            if (is_ident("when"))
            {
                next();
                st.when     = expr();
                st.has_when = true;
            }
            expect_punct(":");
            expect_punct("{");

            while (!at_end() && !is_punct("}"))
            {
                // `in { animate ... }` and `out { animate ... }`
                if ((is_ident("in") || is_ident("out")) && is_punct("{", 1))
                {
                    const bool entering = next().text == "in";
                    next();   // '{'
                    while (!at_end() && !is_punct("}"))
                    {
                        if (!is_ident("animate") || peek(1).kind != Tok::Ident)
                        {
                            err(peek().loc, std::string("a transition holds animations, as in ") +
                                            (entering ? "in" : "out") +
                                            " { animate band.width { duration: 200ms } }");
                            recover();
                            continue;
                        }
                        (entering ? st.in : st.out).push_back(animate_decl());
                        accept_punct(";");
                    }
                    expect_punct("}");
                    continue;
                }

                if (peek().kind != Tok::Ident)
                {
                    err(peek().loc, "expected a property this state changes, as in "
                                    "band.color: \"#7a5af0\"");
                    recover();
                    continue;
                }
                StateChange ch;
                ch.loc = peek().loc;
                ch.path.push_back(next().text);
                while (is_punct(".") && peek(1).kind == Tok::Ident)
                {
                    next();
                    ch.path.push_back(next().text);
                }
                if (!accept_punct(":"))
                {
                    err(peek().loc, "expected ':' after the property, as in band.width: 240");
                    recover();
                    continue;
                }
                ch.value = expr();
                accept_punct(";");
                st.changes.push_back(std::move(ch));
            }
            expect_punct("}");
            accept_punct(",");
            accept_punct(";");
            el.states.push_back(std::move(st));
        }
        expect_punct("]");
    }

    PropDecl property_decl()
    {
        PropDecl p;
        p.loc = peek().loc;

        while (is_ident("readonly") || is_ident("required") || is_ident("default") ||
               is_ident("persist"))
        {
            const Loc         mloc = peek().loc;
            const std::string mod  = next().text;
            if (mod == "readonly") p.readonly = true;
            if (mod == "required") p.required = true;
            if (mod == "persist")
            {
                p.persist = true;
                // `persist(key: expr)`: what tells a repeated block's copies
                // apart in the store.
                if (accept_punct("("))
                {
                    if (!is_ident("key"))
                        err(peek().loc, "persist(...) takes key: the value that tells the copies apart, "
                                        "as in persist(key: model.id)");
                    else
                        next();
                    expect_punct(":");
                    p.persist_by = expr();
                    expect_punct(")");
                }
            }
            if (mod == "default")
                p.is_default = true;
            (void)mloc;
        }
        const int line = next().loc.line;   // 'property'

        // A declaration's pieces are on its own line: a type or name left out
        // took the next line's element in its place, and every error then
        // landed there (dilc review 2026-10-19).
        if (peek().kind != Tok::Ident || peek().loc.line != line)
        {
            err(p.loc, "expected a type and a name after 'property', as in property int count: 0");
            return p;
        }

        // `property alias name: target.prop`
        if (is_ident("alias") && peek(1).kind == Tok::Ident && peek(1).loc.line == line)
        {
            next();
            p.is_alias = true;
            p.name     = expect_ident("an alias name");
            // `property alias icon.source: b.icon.source` -- an alias that
            // is part of a group, as the property it points at is.
            if (is_punct(".") && peek(1).kind == Tok::Ident)
            {
                next();
                p.dotted = p.name + "." + next().text;
                p.name   = p.dotted;
                for (char& ch : p.name)
                    if (ch == '.')
                        ch = '_';
            }
            expect_punct(":");
            if (peek().kind != Tok::Ident || peek().loc.line != line || !is_punct(".", 1) ||
                peek(2).kind != Tok::Ident)
            {
                err(p.loc, "an alias names an element and its property, as in property alias " +
                           (p.name.empty() ? std::string("a") : p.name) + ": box.width");
                if (peek().kind == Tok::Ident && peek().loc.line == line)
                    next();
                accept_punct(";");
                return p;
            }
            p.alias_obj = next().text;
            next();   // '.'
            p.alias_prop = next().text;
            // `property alias iconSource: b.icon.source`, an alias of a
            // grouped property of what it points at.
            if (is_punct(".") && peek(1).kind == Tok::Ident)
            {
                next();
                p.alias_prop += "." + next().text;
            }
            accept_punct(";");
            return p;
        }

        p.type = parse_type("a type: int, real, bool, string, color, list<T>, or an enum's or a struct's name");

        if (peek().kind != Tok::Ident || peek().loc.line != line)
        {
            err(p.loc, "expected a name after the property's type, as in property " +
                       (p.type.kind == TypeKind::Unknown ? std::string("int") : type_name(p.type)) +
                       " count: 0");
            return p;
        }
        p.name = next().text;

        // `property string icon.source`, a property of a group.
        if (is_punct(".") && peek(1).kind == Tok::Ident)
        {
            next();
            p.dotted = p.name + "." + next().text;
            p.name   = p.dotted;
            for (char& ch : p.name)
                if (ch == '.')
                    ch = '_';
        }

        if (accept_punct(":"))
            p.init = expr();

        // `property int page <=> bar.currentIndex`: a property of its own,
        // starting as what it is linked to is and following it both ways.
        if (is_punct("<=>"))
        {
            const Loc at = peek().loc;
            next();
            if (p.init)
                err(at, "a two-way property starts as what it is linked to is, so it takes "
                        "no value of its own: write `property T " + p.name + " <=> ...` alone");
            p.twoway = expr();
        }

        if (is_ident("bind"))
        {
            next();
            if (peek().kind == Tok::String)
                p.bind_native = unescape(next().text);
            else
                err(peek().loc, "expected a quoted C++ lvalue after 'bind', as in bind \"app::state.counter\"");
        }

        // `read`, `read getTotal`, `read "app::jobs::total()"`, and `write` the
        // same way: a global's property that the app's C++ holds
        // (native_prop). On the declaration's own line. (A native object's
        // and a native element's are read by their own declaration.)
        while (in_global_ && (is_ident("read") || is_ident("write")) && peek().loc.line == line)
        {
            const Loc  at = peek().loc;
            const bool rd = next().text == "read";
            if (rd ? p.has_read : p.has_write)
                err(at, std::string("'") + (rd ? "read" : "write") + "' is written twice");
            (rd ? p.has_read : p.has_write) = true;
            if (rd)
                p.read_loc = at;
            const bool same = peek().loc.line == line;
            if (same && peek().kind == Tok::String)
            {
                (rd ? p.read_word : p.write_word)   = unescape(next().text);
                (rd ? p.read_whole : p.write_whole) = true;
            }
            else if (same && peek().kind == Tok::Ident && !is_ident("read") && !is_ident("write"))
                (rd ? p.read_word : p.write_word) = next().text;
        }

        accept_punct(";");
        return p;
    }

    // `native` or `native "app::jobs::done"` after a global's signal.
    void signal_native(CallbackDecl& c)
    {
        if (!is_ident("native") || peek().loc.line != c.loc.line)
            return;
        c.native_loc = peek().loc;
        next();
        if (!in_global_)
        {
            err(c.native_loc, "a signal that is the app's own C++ signal belongs to a global: a component hears "
                              "C++ through one, or through a native object");
            return;
        }
        c.has_native = true;
        if (peek().kind == Tok::String && peek().loc.line == c.loc.line)
        {
            c.native_word  = unescape(next().text);
            c.native_whole = true;
        }
    }

    CallbackDecl callback_decl()
    {
        CallbackDecl c;
        c.loc = peek().loc;
        next();   // 'callback'
        // A declaration's pieces are on its own line: `signal` alone took the
        // next line's element as its name (dilc review 2026-10-19).
        if (peek().kind != Tok::Ident || peek().loc.line != c.loc.line)
        {
            err(c.loc, "expected the signal's name after 'signal', as in signal picked(index: int)");
            return c;
        }
        c.name = next().text;

        // `signal changed`, with no parameters, needs no parentheses.
        if (!is_punct("(") || peek().loc.line != c.loc.line)
        {
            signal_native(c);
            accept_punct(";");
            return c;
        }
        expect_punct("(");
        while (!at_end() && !is_punct(")"))
        {
            Param pm;
            // `int x`, or `x: int`. The name is
            // for the reader; the type is what counts.
            if (peek().kind == Tok::Ident && is_punct(":", 1))
            {
                pm.name = next().text;
                next();   // ':'
                pm.type = parse_type("a parameter type");
            }
            else
            {
                pm.type = parse_type("a parameter type");
                if (peek().kind == Tok::Ident)
                    pm.name = next().text;
            }
            c.params.push_back(std::move(pm));
            if (!accept_punct(",")) break;
        }
        expect_punct(")");
        signal_native(c);
        accept_punct(";");
        return c;
    }

    // `bodyless`: in a `global X controller`, a function may end after its
    // signature (and reads list): its C++ is the controller's method.
    // `native_to`: in a `global X native "app::jobs"`, such a function calls
    // the app's C++ function that names (bind_native).
    FuncDecl func_decl(bool bodyless = false, const std::string* native_to = nullptr)
    {
        FuncDecl f;
        f.loc = peek().loc;
        next();   // 'function'
        f.name = expect_ident("a function name");

        expect_punct("(");
        while (!at_end() && !is_punct(")"))
        {
            Param pm;
            pm.name = expect_ident("a parameter name");
            // `a: int`, or bare `a`: sema then takes the type from the
            // first call.
            if (accept_punct(":"))
                pm.type = parse_type("a parameter type");
            else
                pm.inferred = true;
            // `= literal`: the value a call that leaves it out passes. Every
            // parameter after one with a default needs one too.
            if (accept_punct("="))
            {
                const Loc at = peek().loc;
                ExprPtr d    = expr();
                const Expr* lit = d.get();
                if (lit && lit->kind == ExprKind::Unary && lit->op == "-" && !lit->a.empty())
                    lit = lit->a[0].get();
                // An enum's value (`Mood.Calm`) and an empty struct (`Filter {}`)
                // mean the same at every call too.
                const bool enum_value = lit && lit->kind == ExprKind::Member && lit->a.size() == 1 &&
                                        lit->a[0] && lit->a[0]->kind == ExprKind::Ident;
                const bool empty_struct = lit && lit->kind == ExprKind::StructLit && lit->a.empty();
                if (!lit || (lit->kind != ExprKind::Number && lit->kind != ExprKind::StringLit &&
                             lit->kind != ExprKind::BoolLit && !enum_value && !empty_struct))
                    err(at, "a parameter's default is a literal -- a number, a string, a bool, "
                            "a colour, an enum's value or an empty struct -- so it means the same at "
                            "every call");
                pm.def = std::shared_ptr<Expr>(d.release());
            }
            else if (!f.params.empty() && f.params.back().def)
                err(peek().loc, "'" + pm.name + "' comes after a parameter with a default, so it "
                                "needs one too");
            f.params.push_back(std::move(pm));
            if (!accept_punct(",")) break;
        }
        expect_punct(")");

        // Without `-> type` a function returns what its body returns, as a
        // function does -- nothing, when it returns nothing.
        if (accept_punct("->"))
        {
            f.ret_declared = true;
            f.ret          = parse_type("a return type");
        }

        // `property function f(): null`: no body until an instance gives one.
        if (is_punct(":") && is_ident("null", 1))
        {
            next();
            next();
            accept_punct(";");
            f.nullable = true;
            return f;
        }

        // reads(title, list.offset): what a native body reads besides its
        // parameters. Names only; sema resolves each as it would a read.
        //
        // reads(key id) notify paramChanged (F4): a global's
        // function only, in place of the plain list above -- a binding that
        // calls it depends on `paramChanged` firing with this call's `id`,
        // not on every firing of it. sema resolves both names.
        if (is_ident("reads") && is_punct("(", 1) && is_ident("key", 2))
        {
            next();   // 'reads'
            next();   // '('
            next();   // 'key'
            f.key_reads      = true;
            f.key_param_name = expect_ident("the parameter reads(key ...) names");
            expect_punct(")");
            if (is_ident("notify"))
            {
                next();
                f.notify_name = expect_ident("the signal notify names");
            }
            else
            {
                err(peek().loc, "expected 'notify <signal>' after reads(key ...)");
            }
        }
        else if (is_ident("reads") && is_punct("(", 1))
        {
            next();
            next();
            f.has_reads = true;
            while (!at_end() && !is_punct(")"))
            {
                f.reads.push_back(postfix());
                if (!accept_punct(","))
                    break;
            }
            expect_punct(")");
        }

        if (is_ident("native") && peek(1).kind == Tok::Raw)
        {
            next();
            const Token& raw = next();
            f.is_native   = true;
            f.native      = raw.text;
            f.native_line = raw.loc.line;
            return f;
        }

        // `function resume(id: int) native "app::jobs::resume_cut"`: its C++
        // is that function, called with its parameters.
        if (is_ident("native") && peek(1).kind == Tok::String)
        {
            next();
            const Token& to = next();
            accept_punct(";");
            bind_native(f, unescape(to.text), to.loc, true);
            return f;
        }

        // In a `global X native "app::jobs"`, a function with no body: the
        // app's function of its name there.
        if (native_to && !is_punct("{"))
        {
            accept_punct(";");
            bind_native(f, *native_to, f.loc, false);
            return f;
        }

        // A controller global's function with no body: the controller's.
        if (bodyless && !is_punct("{"))
        {
            accept_punct(";");
            f.is_native   = true;
            f.dispatched  = true;
            f.native_line = f.loc.line;
            return f;
        }

        // No body where one is owed: said as that, once. "expected '{'" went on
        // to read the next declaration as the body, and to two more errors
        // (dilc review 2027-01-01).
        // `function f(a: int): int { }`, as TypeScript writes a result: said,
        // and read as the `-> int` it stands for.
        if (is_punct(":") && peek(1).kind == Tok::Ident)
        {
            err(peek().loc, "a function's result is written with ->, as in function " + f.name +
                            "(...) -> " + peek(1).text + " { ... }");
            next();
            f.ret          = parse_type("a return type");
            f.ret_declared = true;
        }
        if (!is_punct("{"))
        {
            err(peek().loc, in_global_fn_
                                ? "function '" + f.name + "' has no body: a global's function with none "
                                  "belongs to a global that is 'controller' or 'native \"...\"'; here write "
                                  "native { ... } after it"
                                : "function '" + f.name + "' has no body: write { ... } after it");
            accept_punct(";");
            if (in_global_fn_)
                f.is_native = true;   // what it was meant to be: sema says nothing more of it
            return f;
        }
        expect_punct("{");
        block_items(f.body.stmts);
        expect_punct("}");

        // `{ on ? a : b }`: a body that is one expression is shorthand for
        // returning it.
        if (f.ret != Type::Void && f.body.stmts.size() == 1 &&
            f.body.stmts[0]->kind == StmtKind::Expr && f.body.stmts[0]->value)
            f.body.stmts[0]->kind = StmtKind::Return;
        return f;
    }

    // `rows test_add { row "zero" { a: 0; want: 1 } row "neg" { a: -2; want: -1 } }`
    // (TestCase). Field values are plain expressions here;
    // sema requires them to be literals, since they become one C++ static
    // initialiser per row.
    RowsDecl rows_decl()
    {
        RowsDecl r;
        r.loc = peek().loc;
        next();             // 'rows'
        r.func = expect_ident("the test function these rows belong to");
        expect_punct("{");
        while (!at_end() && !is_punct("}"))
        {
            if (!is_ident("row") || peek(1).kind != Tok::String || !is_punct("{", 2))
            {
                err(peek().loc, "expected 'row \"tag\" { ... }' inside a rows block");
                recover();
                continue;
            }
            RowEntry row;
            row.loc = peek().loc;
            next();               // 'row'
            row.tag = unescape(next().text);   // the tag, as the string says it
            next();               // '{'
            while (!at_end() && !is_punct("}"))
            {
                if (peek().kind != Tok::Ident || !is_punct(":", 1))
                {
                    err(peek().loc, "expected a field, as in a: 0");
                    recover();
                    continue;
                }
                RowField f;
                f.loc  = peek().loc;
                f.name = next().text;
                next();           // ':'
                f.value = expr();
                accept_punct(";");
                accept_punct(",");
                row.fields.push_back(std::move(f));
            }
            expect_punct("}");
            accept_punct(",");
            r.rows.push_back(std::move(row));
        }
        expect_punct("}");
        return r;
    }

    Handler handler()
    {
        Handler h;
        h.loc  = peek().loc;
        h.name = next().text;
        next();   // ':'
        handler_body(h);
        return h;
    }

    // A handler written as a function that names the signal's parameters:
    // `(link) => { ... }`, `(x, y) => expr`, `function(link) { ... }`. The
    // names go where Connections' `function onPicked(i, text)` puts them.
    // Whether `( names ) =>` starts `k` tokens ahead.
    bool arrow_at(size_t k) const
    {
        if (peek(k).kind == Tok::Ident && is_punct("=>", k + 1))
            return true;   // `value => ...`
        if (!is_punct("(", k))
            return false;
        size_t j = k + 1;
        if (is_punct(")", j))
            return is_punct("=>", j + 1);
        while (peek(j).kind == Tok::Ident && (is_punct(",", j + 1) || is_punct(")", j + 1)))
        {
            if (is_punct(")", j + 1))
                return is_punct("=>", j + 2);
            j += 2;
        }
        return false;
    }

    bool arrow_params(Handler& h)
    {
        if (is_ident("function") && is_punct("(", 1))
        {
            next();   // 'function'
            next();   // '('
            h.has_param_list = true;
            while (!at_end() && !is_punct(")"))
            {
                h.param_names.push_back(expect_ident("a parameter name"));
                if (accept_punct(":"))
                    (void)parse_type("a parameter type");
                if (!accept_punct(","))
                    break;
            }
            expect_punct(")");
            return true;
        }
        // `value => ...`: one parameter, unparenthesised, as JavaScript allows.
        if (peek().kind == Tok::Ident && is_punct("=>", 1))
        {
            h.has_param_list = true;
            h.param_names.push_back(next().text);
            next();   // '=>'
            return true;
        }
        if (!is_punct("("))
            return false;
        // `(` names `)` `=>`, and nothing else: a parenthesised expression
        // statement is not one.
        size_t k = 1;
        while (peek(k).kind == Tok::Ident && (is_punct(",", k + 1) || is_punct(")", k + 1)))
        {
            if (is_punct(")", k + 1))
            {
                k += 2;
                break;
            }
            k += 2;
        }
        if (k == 1)
        {
            if (!(is_punct(")", 1) && is_punct("=>", 2)))
                return false;
            k = 2;
        }
        if (!is_punct("=>", k))
            return false;
        next();   // '('
        h.has_param_list = true;
        while (!at_end() && !is_punct(")"))
        {
            h.param_names.push_back(expect_ident("a parameter name"));
            if (!accept_punct(","))
                break;
        }
        expect_punct(")");
        expect_punct("=>");
        return true;
    }

    // A function written as a value -- `(a, b) => a + b`, `x => { ... }`,
    // `function(a) { ... }` -- at the cursor: its parameters (untyped, so the
    // first call types them) into `params`, and its body. An arrow's body that
    // is one expression returns it.
    Block arrow_value(std::vector<Param>& params, Type* ret = nullptr, bool* ret_declared = nullptr)
    {
        // `function(who: string) { }` may type its parameters, as a DIL
        // function does; an arrow's are typed by the first call.
        if (is_ident("function") && is_punct("(", 1))
        {
            next();   // 'function'
            next();   // '('
            while (!at_end() && !is_punct(")"))
            {
                Param pm;
                pm.name = expect_ident("a parameter name");
                if (accept_punct(":"))
                    pm.type = parse_type("a parameter type");
                else
                    pm.inferred = true;
                params.push_back(std::move(pm));
                if (!accept_punct(","))
                    break;
            }
            expect_punct(")");
            if (accept_punct("->") && ret)
            {
                *ret          = parse_type("a return type");
                *ret_declared = true;
            }
        }
        else
        {
            Handler h;
            arrow_params(h);
            for (const std::string& n : h.param_names)
            {
                Param pm;
                pm.name     = n;
                pm.inferred = true;
                params.push_back(std::move(pm));
            }
        }
        Block body;
        if (accept_punct("{"))
        {
            block_items(body);
            expect_punct("}");
            return body;
        }
        auto back   = std::make_unique<Stmt>();
        back->kind  = StmtKind::Return;
        back->name  = "=>";   // an arrow's: a call returning nothing returns nothing (sema's ret())
        back->loc   = peek().loc;
        back->value = expr();
        body.push_back(std::move(back));
        return body;
    }

    // An arrow or `function(...) { }` where a value goes: DIL has no function
    // values while running, so it becomes a function of the component, named
    // here, and the value is its name -- what Dil.callLater(f), `h.sig.connect(f)`
    // and a `property function` take. It reads what a function of the
    // component reads; a handler's locals are not there (no closures).
    ExprPtr arrow_expr()
    {
        const Loc    at  = peek().loc;
        const size_t tok = i_;
        FuncDecl     f;
        f.loc        = at;
        f.body.stmts = arrow_value(f.params, &f.ret, &f.ret_declared);
        // A Component's template is parsed again for every copy: one
        // function for the arrow, however many times it is read.
        auto known = lambda_names_.find(tok);
        // A quiet probe (body()'s struct-literal test) may be thrown away:
        // what it reads becomes no function. A Component's copy is quiet too,
        // but its arrows were read, and named, the first time.
        if (known == lambda_names_.end() && quiet_)
        {
            ExprPtr e = make(ExprKind::Ident, at);
            e->text   = "dil_arrow";
            return e;
        }
        if (known == lambda_names_.end())
        {
            f.name = "dil_arrow" + std::to_string(at.file) + "_" + std::to_string(at.line) + "_" +
                     std::to_string(at.col);
            known  = lambda_names_.emplace(tok, f.name).first;
            lambdas_.push_back(std::move(f));
        }
        ExprPtr e = make(ExprKind::Ident, at);
        e->text   = known->second;
        return e;
    }

    void handler_body(Handler& h)
    {
        arrow_params(h);

        // `function onAsked(pane, text) when (pane == win.pane) { ... }`, and
        // `onAsked: when (pane == win.pane) { ... }`: the handler runs only
        // when the test holds -- how one of many listeners of a global's
        // signal takes the events meant for it. It is the body inside an
        // `if`, no more. Only `when (...)` followed by a `{` is one: a
        // statement that calls a function named `when` stays a statement.
        ExprPtr   guard;
        const Loc guard_at = peek().loc;
        if (is_ident("when") && is_punct("(", 1))
        {
            const size_t back = i_;
            next();   // 'when'
            next();   // '('
            ExprPtr test = expr();
            if (is_punct(")") && (is_punct("{", 1) || (is_ident("native", 1) && peek(2).kind == Tok::Raw)))
            {
                next();   // ')'
                guard = std::move(test);
            }
            else
                i_ = back;
        }

        if (is_ident("native") && peek(1).kind == Tok::Raw)
        {
            if (guard)
                err(guard_at, "a native handler makes its test in its own C++: 'when (...)' goes with a "
                              "handler written in DIL");
            next();
            const Token& raw = next();
            h.is_native   = true;
            h.native      = raw.text;
            h.native_line = raw.loc.line;
            return;
        }

        if (accept_punct("{"))
        {
            block_items(h.body.stmts);
            expect_punct("}");
        }
        else
        {
            h.body.stmts.push_back(stmt());
            accept_punct(";");
        }

        if (guard)
        {
            auto s   = std::make_unique<Stmt>();
            s->loc   = guard_at;
            s->kind  = StmtKind::If;
            s->value = std::move(guard);
            s->body  = std::move(h.body.stmts);
            h.body.stmts.clear();
            h.body.stmts.push_back(std::move(s));
        }
    }

    //-------------------------------------------------------------------------
    // Statements
    //-------------------------------------------------------------------------

    // One statement into `out` -- or several, for `let a = 1, b = 2`, which
    // is one statement per variable.
    void stmt_into(Block& out)
    {
        Block   extra;
        StmtPtr s = stmt(&extra);
        out.push_back(std::move(s));
        for (StmtPtr& x : extra)
            out.push_back(std::move(x));
    }

    // Statements up to, not including, the closing '}'.
    void block_items(Block& out)
    {
        while (!at_end() && !is_punct("}"))
        {
            const size_t before = i_;
            stmt_into(out);
            accept_punct(";");
            if (i_ == before)   // nothing was consumed: skip it rather than spin
                next();
        }
    }

    // The `{ ... }` a keyword requires after it.
    void braced(Block& out, const char* after)
    {
        if (!is_punct("{"))
        {
            err(peek().loc, std::string("expected '{' after ") + after);
            return;
        }
        next();
        block_items(out);
        expect_punct("}");
    }

    static bool has_call(const Expr& e)
    {
        if (e.kind == ExprKind::Call)
            return true;
        if (e.object && has_call(*e.object))
            return true;
        for (const ExprPtr& a : e.a)
            if (a && has_call(*a))
                return true;
        for (const InterpPart& p : e.parts)
            if (p.expr && has_call(*p.expr))
                return true;
        return false;
    }

    // `xs[f()] += 1` and `xs[f()]++` read the target and write it, and the
    // copy the read is made of called f() a second time -- reading one element
    // and writing the next (dilc review 2026-10-28). Each index with a call in
    // it is evaluated once, first, into a `let` of its own, in the order
    // JavaScript evaluates them (outermost object first); the target then
    // names the `let`. The lets go in `lets`.
    void hoist_indexes(Expr& target, Block& lets)
    {
        for (Expr* e = &target; e;)
        {
            if (e->kind == ExprKind::Index && e->a.size() == 2 && e->a[1])
            {
                if (has_call(*e->a[1]))
                {
                    auto let   = std::make_unique<Stmt>();
                    let->kind  = StmtKind::Let;
                    let->loc   = e->a[1]->loc;
                    let->name  = "dil_ix" + std::to_string(++indexes_);
                    ExprPtr id = make(ExprKind::Ident, e->a[1]->loc);
                    id->text   = let->name;
                    let->value = std::move(e->a[1]);
                    e->a[1]    = std::move(id);
                    lets.insert(lets.begin(), std::move(let));
                }
                e = e->a[0].get();
            }
            else if (e->kind == ExprKind::Member && !e->a.empty())
                e = e->a[0].get();
            else
                break;
        }
    }

    // `s` after the lets hoist_indexes() made for it, in a block of their own.
    static StmtPtr after_lets(Block& lets, StmtPtr s)
    {
        if (lets.empty())
            return s;
        auto blk  = std::make_unique<Stmt>();
        blk->kind = StmtKind::Block;
        blk->loc  = s->loc;
        for (StmtPtr& l : lets)
            blk->body.push_back(std::move(l));
        blk->body.push_back(std::move(s));
        return blk;
    }

    // `t++` or `t--` as the assignment `t = t + 1`: one kind of statement
    // for sema and the emitter. `t` is whatever a statement may assign -- a
    // name, `a.b`, `xs[i]`.
    void incr_stmt(Stmt& s, ExprPtr t, const char op)
    {
        s.kind    = StmtKind::Assign;
        s.op      = "=";
        ExprPtr b = make(ExprKind::Binary, s.loc);
        b->op     = std::string(1, op);
        b->a.push_back(clone(*t));
        ExprPtr one = make(ExprKind::Number, s.loc);
        one->num    = 1;
        one->is_int = true;
        b->a.push_back(std::move(one));
        s.target = std::move(t);
        s.value  = std::move(b);
    }

    // What `continue` does in a three-part for: the step, then on.
    static void continue_steps(Block& b, const Stmt& step)
    {
        for (StmtPtr& s : b)
        {
            if (!s)
                continue;
            if (s->kind == StmtKind::Continue)
            {
                auto blk  = std::make_unique<Stmt>();
                blk->kind = StmtKind::Block;
                blk->loc  = s->loc;
                // The whole step: one whose index calls a function is a block
                // of lets around the assignment (hoist_indexes()), and a copy
                // of only its target and value ran nothing (dilc review
                // 2026-10-29 #4).
                blk->body.push_back(clone_stmt(step));
                blk->body.push_back(std::move(s));
                s = std::move(blk);
                continue;
            }
            if (s->kind == StmtKind::For || s->kind == StmtKind::While || s->kind == StmtKind::DoWhile)
                continue;   // its continue is its own
            continue_steps(s->body, step);
            continue_steps(s->else_body, step);
        }
    }

    StmtPtr c_for()
    {
        const Loc at = next().loc;   // for
        next();                      // (
        auto outer  = std::make_unique<Stmt>();
        outer->kind = StmtKind::Block;
        outer->loc  = at;
        if (!is_punct(";"))
            stmt_into(outer->body);   // `var i = 0, n = xs.length` declares two
        expect_punct(";");
        ExprPtr cond;
        if (!is_punct(";"))
            cond = expr();
        else
        {
            cond       = make(ExprKind::BoolLit, at);
            cond->bval = true;
        }
        expect_punct(";");
        StmtPtr step;
        if (!is_punct(")"))
            step = stmt();
        expect_punct(")");

        auto loop   = std::make_unique<Stmt>();
        loop->kind  = StmtKind::While;
        loop->loc   = at;
        loop->value = std::move(cond);
        if (is_punct("{"))
        {
            next();
            block_items(loop->body);
            expect_punct("}");
        }
        else
        {
            loop->body.push_back(stmt());
            accept_punct(";");
        }
        if (step)
        {
            continue_steps(loop->body, *step);
            // Not after a body that always leaves -- by a continue, which now
            // runs the step itself, a break or a return: there it could never
            // run, and sema would call it unreachable (dilc review 2026-10-29 #5).
            if (!ends_leaving(loop->body))
                loop->body.push_back(std::move(step));
        }
        outer->body.push_back(std::move(loop));
        return outer;
    }

    bool prev_is_punct(const char* p) const
    {
        return i_ > 0 && t_[i_ - 1].kind == Tok::Punct && t_[i_ - 1].text == p;
    }

    // A block, or -- JavaScript's way, after a parenthesized condition or an
    // `else` -- one statement on its own.
    void body_or_one(Block& out, const char* after, bool one_allowed)
    {
        if (is_punct("{") || !one_allowed)
        {
            braced(out, after);
            return;
        }
        out.push_back(stmt());
        if (is_punct(";") && is_ident("else", 1))
            return;   // the if's own `else` takes the ';'
        accept_punct(";");
    }

    // switch (v) { case a: ... }.
    StmtPtr switch_stmt()
    {
        const Loc at = next().loc;   // switch
        ExprPtr   v  = header_expr();

        struct Group
        {
            Loc                  loc;
            std::vector<ExprPtr> labels;   // none: default
            bool                 is_default = false;
            Block                body;
        };
        std::vector<Group> groups;
        if (!accept_punct("{"))
        {
            err(peek().loc, "expected '{' after a switch value");
            return std::make_unique<Stmt>();
        }
        while (!at_end() && !is_punct("}"))
        {
            if (is_ident("case") || is_ident("default"))
            {
                if ((int)groups.size() > kChainLimit)
                {
                    give_up("a switch has more than " + std::to_string(kChainLimit) + " cases");
                    break;
                }
                // Labels with nothing between them share a group.
                if (groups.empty() || !groups.back().body.empty())
                    groups.push_back(Group{ peek().loc, {}, false, {} });
                if (next().text == "case")
                    groups.back().labels.push_back(expr());
                else
                    groups.back().is_default = true;
                expect_punct(":");
                continue;
            }
            if (groups.empty())
            {
                err(peek().loc, "expected 'case' or 'default' in a switch");
                next();
                continue;
            }
            const size_t before = i_;
            stmt_into(groups.back().body);
            accept_punct(";");
            if (i_ == before)
                next();
        }
        expect_punct("}");

        const std::string tmp = "dil_switch" + std::to_string(++switches_);
        auto block  = std::make_unique<Stmt>();
        block->loc  = at;
        block->kind = StmtKind::Block;
        auto let    = std::make_unique<Stmt>();
        let->loc    = at;
        let->kind   = StmtKind::Let;
        let->name   = tmp;
        let->value  = std::move(v);
        block->body.push_back(std::move(let));

        const Block* default_body = nullptr;
        Block        default_copy;
        Stmt*        tail = nullptr;   // the last if, whose else the next one goes in
        for (size_t gi = 0; gi < groups.size(); ++gi)
        {
            Group& g = groups[gi];
            // A trailing break ends the group; a return, a continue (of the
            // loop the switch is in) or the last group needs none.
            bool ends = gi + 1 == groups.size();
            if (!g.body.empty() && g.body.back() && g.body.back()->kind == StmtKind::Break)
            {
                g.body.pop_back();
                ends = true;
            }
            else if (always_leaves(g.body))
                ends = true;
            if (!ends)
                err(g.loc, "this switch case goes on into the next one; end it with 'break'");
            check_no_break(g.body);
            if (g.is_default)
            {
                // Its labels, if it has any, change nothing: it runs for any value.
                default_copy = std::move(g.body);
                default_body = &default_copy;
                continue;
            }
            ExprPtr cond;
            for (ExprPtr& l : g.labels)
            {
                ExprPtr eq = make(ExprKind::Binary, l->loc);
                eq->op     = "==";
                ExprPtr id = make(ExprKind::Ident, l->loc);
                id->text   = tmp;
                eq->a.push_back(std::move(id));
                eq->a.push_back(std::move(l));
                if (!cond)
                    cond = std::move(eq);
                else
                {
                    ExprPtr o = make(ExprKind::Binary, g.loc);
                    o->op     = "||";
                    o->a.push_back(std::move(cond));
                    o->a.push_back(std::move(eq));
                    cond = std::move(o);
                }
            }
            auto s   = std::make_unique<Stmt>();
            s->loc   = g.loc;
            s->kind  = StmtKind::If;
            s->value = std::move(cond);
            s->body  = std::move(g.body);
            Stmt* raw = s.get();
            if (tail)
                tail->else_body.push_back(std::move(s));
            else
                block->body.push_back(std::move(s));
            tail = raw;
        }
        if (default_body)
        {
            if (tail)
                tail->else_body = std::move(default_copy);
            else
                for (StmtPtr& d : default_copy)
                    block->body.push_back(std::move(d));
        }
        return block;
    }

    // Whether running `b` always leaves it by a return or a continue: its last
    // statement is one, or an if whose branches all do, or a block (a switch
    // lowered by switch_stmt() included) that does. A switch case ending so
    // does not go on into the next (dilc review 2026-10-28: `case 1: if (x)
    // { return 1 } else { return 2 }` was said to).
    static bool always_leaves(const Block& b)
    {
        const Stmt* last = nullptr;
        for (const StmtPtr& s : b)
            if (s)
                last = s.get();
        if (!last)
            return false;
        switch (last->kind)
        {
        case StmtKind::Return:
        case StmtKind::Continue:
            return true;
        case StmtKind::If:
            return always_leaves(last->body) && always_leaves(last->else_body);
        case StmtKind::Block:
            return last->name != "benchmark" && always_leaves(last->body);
        default:
            return false;
        }
    }

    // Whether a loop's body always leaves its pass: always_leaves(), or by a
    // break of that loop.
    static bool ends_leaving(const Block& b)
    {
        const Stmt* last = nullptr;
        for (const StmtPtr& s : b)
            if (s)
                last = s.get();
        if (!last)
            return false;
        switch (last->kind)
        {
        case StmtKind::Break:
            return true;
        case StmtKind::If:
            return ends_leaving(last->body) && ends_leaving(last->else_body);
        case StmtKind::Block:
            return last->name != "benchmark" && ends_leaving(last->body);
        default:
            return always_leaves(b);
        }
    }

    // A break the lowered switch would hand to an enclosing loop.
    void check_no_break(const Block& b)
    {
        for (const StmtPtr& s : b)
        {
            if (!s)
                continue;
            if (s->kind == StmtKind::Break)
                err(s->loc, "a switch case breaks before its end; DIL's switch has only a trailing 'break'");
            if (s->kind == StmtKind::For || s->kind == StmtKind::While || s->kind == StmtKind::DoWhile)
                continue;   // a break there is the loop's
            check_no_break(s->body);
            check_no_break(s->else_body);
        }
    }

    // One statement. `more`, when given, takes the statements after the first
    // that one piece of syntax stands for: `let a = 1, b = 2` is two.
    StmtPtr stmt(Block* more = nullptr)
    {
        auto s = std::make_unique<Stmt>();
        s->loc = peek().loc;

        Nest level(*this);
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

        // `++i` and `--i`: JavaScript's increment, as a statement.
        if (is_punct("++") || is_punct("--"))
        {
            const char op = next().text[0];
            ExprPtr    t  = postfix();
            Block      lets;
            hoist_indexes(*t, lets);
            incr_stmt(*s, std::move(t), op);
            return after_lets(lets, std::move(s));
        }

        if (accept_punct("{"))
        {
            s->kind = StmtKind::Block;
            block_items(s->body);
            expect_punct("}");
            return s;
        }

        // `do { ... } while (c)`: the body first, then the test, as JavaScript
        // runs it -- a `continue` in the body goes to the test.
        if (is_ident("do") && is_punct("{", 1))
        {
            next();   // 'do'
            s->kind = StmtKind::DoWhile;
            braced(s->body, "do");
            accept_punct(";");
            if (!is_ident("while"))
            {
                err(peek().loc, "expected 'while (condition)' after a do block's '}'");
                return s;
            }
            next();   // 'while'
            s->value = header_expr();
            return s;
        }

        // JavaScript's statements DIL has no rule for: one "DIL has no X"
        // each, and the construct skipped whole, so nothing after it cascades
        // (dilc review 2026-10-19).
        if ((is_ident("try") && is_punct("{", 1)) ||
            ((is_ident("throw") || is_ident("delete")) && peek(1).loc.line == peek().loc.line &&
             !is_punct("}", 1) && !is_punct(";", 1) && !is_punct("=", 1) && !is_punct(".", 1)) ||
            (is_ident("with") && is_punct("(", 1)) ||
            (is_ident("class") && peek(1).kind == Tok::Ident && peek(1).loc.line == peek().loc.line))
        {
            err(peek().loc, no_js_word(peek().text));
            if (is_ident("throw") || is_ident("delete"))
            {
                const bool was = quiet_;
                quiet_ = true;
                next();
                ExprPtr skipped = expr();
                quiet_ = was;
                return s;   // an Expr with no value, which sema skips
            }
            skip_js_construct();
            return s;
        }

        // `for (const x of xs) { }`: JavaScript's loop over a list's values,
        // which is DIL's `for x in xs { }`. Its `for (k in o)` walks keys,
        // which DIL has no such loop for.
        if (is_ident("for") && is_punct("(", 1))
        {
            size_t k = 2;
            if (is_ident("var", k) || is_ident("let", k) || is_ident("const", k))
                ++k;
            if (peek(k).kind == Tok::Ident && (is_ident("of", k + 1) || is_ident("in", k + 1)))
            {
                const bool of = is_ident("of", k + 1);
                if (!of)
                    err(peek(k + 1).loc, "JavaScript's for-in walks an object's keys, which DIL has no "
                                         "loop for; over a list's values write for (x of xs) or "
                                         "for x in xs { }, over a map's keys for k in m.keys() { }");
                next();   // 'for'
                next();   // '('
                if (k == 3)
                    next();   // var / let / const
                s->kind = StmtKind::For;
                s->name = next().text;
                next();   // 'of' / 'in'
                s->value = expr();
                expect_punct(")");
                body_or_one(s->body, "the for header", true);
                return s;
            }
        }

        // `var` and `const` are `let`, as a binding's JavaScript writes them.
        // `var x;` declares with no value, and takes the type of what is first
        // assigned to it; `let a = 1, b = 2` declares two.
        if (is_ident("let") || ((is_ident("var") || is_ident("const")) && peek(1).kind == Tok::Ident))
        {
            // `const` is never assigned again (sema refuses it, S3-15).
            s->is_const = is_ident("const");
            next();
            s->kind = StmtKind::Let;
            s->name = expect_ident("a variable name");
            if (accept_punct(":"))
                s->decl = parse_type("a type", true);
            if (accept_assign())
                s->value = expr();
            while (is_punct(",") && peek(1).kind == Tok::Ident)
            {
                next();   // ','
                auto d  = std::make_unique<Stmt>();
                d->loc  = peek().loc;
                d->kind = StmtKind::Let;
                d->is_const = s->is_const;
                d->name = next().text;
                if (accept_punct(":"))
                    d->decl = parse_type("a type", true);
                if (accept_assign())
                    d->value = expr();
                if (more)
                    more->push_back(std::move(d));
                else
                    err(d->loc, "one variable per let here; declare '" + d->name +
                                "' on a line of its own");
            }
            return s;
        }

        if (is_ident("if"))
        {
            // if ... else if ... else if ...: read in a row, each `else if`
            // hung in the else of the one before. A chain is not nesting --
            // the emitter writes it in a row too -- so it is counted as one,
            // against kChainLimit and not against the nesting limit.
            Stmt* cur = s.get();
            for (int chain = 0;; ++chain)
            {
                next();   // 'if'
                cur->kind = StmtKind::If;
                const bool paren = is_punct("(");
                cur->value = header_expr();
                body_or_one(cur->body, "an if condition", paren && prev_is_punct(")"));
                if (!(is_ident("else") || (is_punct(";") && is_ident("else", 1))))
                    break;
                accept_punct(";");
                next();   // 'else'
                if (!is_ident("if"))
                {
                    body_or_one(cur->else_body, "else", true);
                    break;
                }
                if (chain >= kChainLimit)
                {
                    give_up("an if has more than " + std::to_string(kChainLimit) + " `else if`s");
                    break;
                }
                auto more_if = std::make_unique<Stmt>();
                more_if->loc = peek().loc;
                Stmt* raw    = more_if.get();
                cur->else_body.push_back(std::move(more_if));
                cur = raw;
            }
            return s;
        }

        if (is_ident("switch") && is_punct("(", 1))
            return switch_stmt();

        // JavaScript's three-part for.
        if (is_ident("for") && is_punct("(", 1))
            return c_for();

        if (is_ident("for"))
        {
            next();
            s->kind = StmtKind::For;
            s->name = expect_ident("a loop variable");
            if (is_ident("in"))
                next();
            else
                err(peek().loc, "expected 'in', as in for i in 0..n");
            s->value = header_expr();
            if (accept_punct(".."))
                s->end = header_expr();
            braced(s->body, "the for header");
            return s;
        }

        // `benchmark { ... }` (a TestCase's): a block the
        // harness runs again and again and times. A Block named "benchmark".
        if (is_ident("benchmark") && is_punct("{", 1))
        {
            next();
            s->kind = StmtKind::Block;
            s->name = "benchmark";
            braced(s->body, "benchmark");
            return s;
        }

        if (is_ident("while"))
        {
            next();
            s->kind  = StmtKind::While;
            const bool paren = is_punct("(");
            s->value = header_expr();
            body_or_one(s->body, "a while condition", paren && prev_is_punct(")"));
            return s;
        }

        if (is_ident("return"))
        {
            const int line = next().loc.line;
            s->kind = StmtKind::Return;
            // A value only on the same line, so a bare `return` ending a line
            // never swallows the statement below it.
            if (!at_end() && peek().loc.line == line && !is_punct("}") && !is_punct(";"))
                s->value = expr();
            return s;
        }

        if (is_ident("break") || is_ident("continue"))
        {
            s->kind = next().text == "break" ? StmtKind::Break : StmtKind::Continue;
            return s;
        }

        if (is_ident("else"))
        {
            err(s->loc, "'else' without an 'if'");
            next();
            return s;   // an Expr with no value, which sema skips
        }

        ExprPtr e = expr();

        // `i++`, `a.b--`, `xs[i]++`: the increment as a statement. On the
        // same line as what it increments, as JavaScript has it: a `++` that
        // starts the next line is that line's own `++n`.
        if ((is_punct("++") || is_punct("--")) && i_ > 0 && t_[i_ - 1].loc.line == peek().loc.line)
        {
            const char op = next().text[0];
            Block      lets;
            hoist_indexes(*e, lets);
            incr_stmt(*s, std::move(e), op);
            return after_lets(lets, std::move(s));
        }

        static const char* const kAssign[] = { "=", "+=", "-=", "*=", "/=", "%=", "**=", "|=", "&=", "^=",
                                               "<<=", "&&=", "||=", "??=" };
        size_t            shift_n = 0;
        const std::string shift   = shift_op(&shift_n);
        for (const char* op : kAssign)
        {
            const bool by_shift = shift == ">>=" || shift == ">>>=";
            if (by_shift)
            {
                for (size_t k = 0; k < shift_n; ++k)
                    next();
                op = shift.c_str();
            }
            else if (!is_punct(op))
                continue;
            else
                next();
            s->kind   = StmtKind::Assign;
            s->op     = op;
            Block lets;
            if (s->op != "=")
                hoist_indexes(*e, lets);
            ExprPtr v = expr();
            if (s->op != "=")
            {
                // `x += e` is `x = x + e`: one kind of assignment for sema and
                // the emitter, with the type rules of `+` for free. `x &&= e`,
                // `x ||= e` and `x ??= e` are `x = x && e` and so on: writing x
                // back unchanged is no change, as JavaScript's not writing it is.
                v = binary_of(s->op.substr(0, s->op.size() - 1), clone(*e), std::move(v), s->loc);
            }
            s->target = std::move(e);
            s->value  = std::move(v);
            return after_lets(lets, std::move(s));
        }

        s->kind  = StmtKind::Expr;
        s->value = std::move(e);
        return s;
    }

    // An if or while condition, or a for header. The `{` that follows belongs to
    // the statement, so a struct literal in one needs parentheses:
    // `if p == (Pair { a: 1 }) { ... }`.
    ExprPtr header_expr()
    {
        const bool saved = no_struct_;
        no_struct_ = true;
        ExprPtr e = expr();
        no_struct_ = saved;
        return e;
    }

    // Pair { a: 1, b: "x" }, positioned on its `{`.
    ExprPtr struct_lit(const Token& name)
    {
        const bool saved = no_struct_;
        no_struct_ = false;
        ExprPtr e = make(ExprKind::StructLit, name.loc);
        e->text   = name.text;
        next();   // '{'
        while (!at_end() && !is_punct("}"))
        {
            // A key may be quoted, as JavaScript's may: { "a": 1 }.
            if ((peek().kind != Tok::Ident && peek().kind != Tok::String) || !is_punct(":", 1))
            {
                err(peek().loc, "expected a field, as in " + name.text + " { a: 1 }");
                next();
                continue;
            }
            e->fields.push_back(next().text);
            next();   // ':'
            // `onTextChanged: () => { }` inside `contentItem: Text { }`: a
            // handler, so what holds it is an element and not a struct
            // literal -- in the quiet probe (body()) this error says so.
            if (looks_like_handler(e->fields.back()) &&
                (arrow_at(0) || (is_ident("function") && is_punct("(", 1))))
                err(peek().loc, "a struct literal's field takes a value; '" + e->fields.back() +
                                "' is a handler, written in an element");
            e->a.push_back(expr());
            item_separator("fields");
        }
        expect_punct("}");
        no_struct_ = saved;
        return e;
    }

    // A copy of an expression as parsed, before sema has filled anything in.
    static ExprPtr clone(const Expr& e)
    {
        return dilc::clone_expr(e);   // dil_ast.h: the one copier
    }

    // A copy of a statement as parsed, for clone().
    static StmtPtr clone_stmt(const Stmt& s)
    {
        return dilc::clone_stmt(s);
    }

    //-------------------------------------------------------------------------
    // Expressions
    //-------------------------------------------------------------------------

    ExprPtr make(ExprKind k, Loc loc)
    {
        auto e  = std::make_unique<Expr>();
        e->kind = k;
        e->loc  = loc;
        e->css_color = css_colors_;
        return e;
    }

    ExprPtr expr()
    {
        Nest level(*this);
        if (too_deep("an expression is"))
            return make(ExprKind::Number, peek().loc);
        return ternary();
    }

    ExprPtr ternary()
    {
        ExprPtr cond = binary(0);
        if (!is_punct("?"))
            return cond;

        const Loc loc = peek().loc;
        next();
        ExprPtr a = expr();
        expect_punct(":");
        // c ? a : d ? b : ... -- the else side is the rest of a chain, not a
        // level of nesting (the emitter writes it in a row): read by this
        // function again rather than through expr(), which counts a level.
        ExprPtr b;
        if (++ternaries_ > kTernaryLimit)
        {
            give_up("one expression chains more than " + std::to_string(kTernaryLimit) + " `?:` together");
            b = make(ExprKind::Number, peek().loc);
        }
        else
            b = ternary();
        --ternaries_;

        ExprPtr e = make(ExprKind::Ternary, loc);
        e->a.push_back(std::move(cond));
        e->a.push_back(std::move(a));
        e->a.push_back(std::move(b));
        return e;
    }

    // Precedence, loosest first. Kept as a table so adding an operator is a
    // one-line change.
    static int prec_of(const std::string& op)
    {
        if (op == "||") return 1;
        if (op == "??") return 1;   // JavaScript's nullish coalescing; sema lowers it
        if (op == "&&") return 2;
        if (op == "|")  return 3;   // joins flags: alignment's, enums, and whole numbers
        if (op == "^")  return 4;
        if (op == "&")  return 5;   // looser than `==`, so a mask is parenthesised
        if (op == "==" || op == "!=") return 6;
        if (op == "<" || op == ">" || op == "<=" || op == ">=") return 7;
        if (op == "<<" || op == ">>" || op == ">>>") return 8;
        if (op == "+" || op == "-") return 9;
        if (op == "*" || op == "/" || op == "%") return 10;
        if (op == "**") return 11;   // right to left: 2 ** 3 ** 2 is 2 ** 9
        return 0;
    }

    // `a op b`. JavaScript's `a ** b` is Math.pow(a, b), written as that
    // call so sema and the emitter need nothing of their own for it.
    ExprPtr binary_of(const std::string& op, ExprPtr a, ExprPtr b, Loc loc)
    {
        if (op == "**")
        {
            ExprPtr call       = make(ExprKind::Call, loc);
            call->text         = "pow";
            call->qual         = "Math";
            call->object       = make(ExprKind::Ident, loc);
            call->object->text = "Math";
            call->a.push_back(std::move(a));
            call->a.push_back(std::move(b));
            return call;
        }
        ExprPtr e = make(ExprKind::Binary, loc);
        e->op     = op;
        e->a.push_back(std::move(a));
        e->a.push_back(std::move(b));
        return e;
    }

    // `>>`, `>>>`, `>>=` and `>>>=` at the cursor: the lexer leaves each '>'
    // a token of its own, since `list<list<int>>` closes two brackets with
    // the same characters, and here the ones written tight together are one
    // operator. The operator's text, and how many tokens it took; "" if the
    // cursor is not at one.
    std::string shift_op(size_t* ntok) const
    {
        const Token& a = peek();
        if (a.kind != Tok::Punct || a.text != ">")
            return "";
        std::string op = ">";
        size_t      n  = 1;
        while (n < 4)
        {
            const Token& prev = peek(n - 1);
            const Token& t    = peek(n);
            if (t.kind != Tok::Punct || prev.end == 0 || t.begin != prev.end ||
                (t.text != ">" && t.text != ">="))
                break;
            op += t.text;
            ++n;
            if (t.text == ">=")
                break;
        }
        if (op != ">>" && op != ">>>" && op != ">>=" && op != ">>>=")
            return "";
        *ntok = n;
        return op;
    }

    ExprPtr binary(int min_prec)
    {
        ExprPtr lhs = unary();
        for (int chain = 0;; ++chain)
        {
            // a + b + c + ...: each operator is one more level of the tree
            // sema and the emitter walk, however flat it reads.
            if (chain > kChainLimit)
            {
                give_up("one expression strings more than " + std::to_string(kChainLimit) +
                        " operators together");
                return lhs;
            }
            // `h as Card`, a handle typed; the type is a name.
            if (peek().kind == Tok::Ident && peek().text == "as" && min_prec <= 11)
            {
                const Loc loc = peek().loc;
                next();
                ExprPtr ty = make(ExprKind::Ident, peek().loc);
                ty->text   = expect_ident("a type after 'as'");
                ExprPtr e  = make(ExprKind::Binary, loc);
                e->op      = "as";
                e->a.push_back(std::move(lhs));
                e->a.push_back(std::move(ty));
                lhs = std::move(e);
                continue;
            }
            // `a instanceof B`, `"k" in m`: JavaScript's, which DIL has not.
            // On the value's own line and before a value, so a state's `in {`
            // on the next line stays the state's (dilc review 2026-10-19).
            if (peek().kind == Tok::Ident && (peek().text == "instanceof" || peek().text == "in") &&
                i_ > 0 && t_[i_ - 1].loc.line == peek().loc.line && !is_punct("{", 1) &&
                (peek(1).kind == Tok::Ident || peek(1).kind == Tok::String ||
                 peek(1).kind == Tok::Number || is_punct("(", 1) || is_punct("[", 1)))
            {
                err(peek().loc, no_js_word(peek().text));
                next();
                ExprPtr skipped = unary();
                continue;
            }
            if (peek().kind != Tok::Punct)
                return lhs;
            size_t            ntok  = 1;
            const std::string shift = shift_op(&ntok);
            // `x >>= 2` is an assignment, which the statement reads.
            if (!shift.empty() && shift.back() == '=')
                return lhs;
            const int p = prec_of(shift.empty() ? peek().text : shift);
            if (p == 0 || p < min_prec)
                return lhs;

            const Loc   loc = peek().loc;
            std::string op  = next().text;
            if (!shift.empty())
            {
                for (size_t k = 1; k < ntok; ++k)
                    next();
                op = shift;
            }
            ExprPtr rhs = binary(op == "**" ? p : p + 1);
            lhs = binary_of(op, std::move(lhs), std::move(rhs), loc);
        }
    }

    ExprPtr unary()
    {
        Nest level(*this);
        if (too_deep("an expression is"))
            return make(ExprKind::Number, peek().loc);
        // `+x`: JavaScript's unary plus, a number as it is (sema drops it, a
        // string becoming the number it reads as).
        if (is_punct("!") || is_punct("-") || is_punct("~") || is_punct("+"))
        {
            const Loc         loc = peek().loc;
            const std::string op  = next().text;
            ExprPtr           e   = make(ExprKind::Unary, loc);
            e->op = op;
            e->a.push_back(unary());
            return e;
        }
        return postfix();
    }

    ExprPtr postfix()
    {
        ExprPtr e = primary();
        bool optional_index = false;   // `a?.[i]`: the '[' next is optional
        for (int chain = 0;; ++chain)
        {
            // a.b.c.d..., s.trim().trim()...: each link is one more level of
            // the tree, as each operator of a + b + c is (binary()). Without
            // this a chain of some 15 000 links ran sema off the end of its
            // stack with no word (review 2026-11-16).
            if (chain > kChainLimit)
            {
                give_up("one expression strings more than " + std::to_string(kChainLimit) +
                        " members, calls and indexes together");
                return e;
            }
            // `a?.b`, `a?.f()`, `a?.[i]`: JavaScript's optional chaining.
            // Every value DIL reads through that can be null -- a handle, a
            // native object, a Loader's item -- already reads as its type's
            // default when it is, so these read as the plain forms do; the
            // node is marked for `a?.b ?? c` (sema's nullish()).
            if (is_punct("?.") && is_punct("[", 1))
            {
                next();
                optional_index = true;
                continue;   // the '[' below
            }
            if (is_punct(".") || (is_punct("?.") && peek(1).kind == Tok::Ident))
            {
                const Loc  loc      = peek().loc;
                const bool optional = next().text == "?.";
                ExprPtr m = make(ExprKind::Member, loc);
                m->optional_chain = optional;
                m->text   = expect_ident("a member name");
                if (m->text == "SplitView" && is_punct(".") && peek(1).kind == Tok::Ident &&
                    split_view_attached(peek(1).text))
                    m->text = "Layout";
                // `x.font.pointSize` reads font.pixelSize: see font_point_size().
                if (m->text == "pointSize" && e->kind == ExprKind::Member && e->text == "font")
                    m->text = "pixelSize";
                m->a.push_back(std::move(e));
                e = std::move(m);
                continue;
            }
            if (is_punct("("))
            {
                const Loc loc = peek().loc;
                next();
                ExprPtr call = make(ExprKind::Call, loc);
                // The callee is a name, or `<something>.<name>`: a qualified
                // function such as Math.floor, or a method such as xs.append.
                // Sema decides which.
                if (e->kind == ExprKind::Ident)
                {
                    call->text = e->text;
                }
                else if (e->kind == ExprKind::Member)
                {
                    call->text = e->text;
                    if (e->a[0]->kind == ExprKind::Ident)
                        call->qual = e->a[0]->text;
                    call->object         = std::move(e->a[0]);
                    call->optional_chain = e->optional_chain;   // `a?.f()`
                }
                if (call->text.empty())
                    err(loc, "only a named function may be called");
                const bool saved = no_struct_;
                no_struct_ = false;
                while (!at_end() && !is_punct(")"))
                {
                    call->a.push_back(expr());
                    if (!accept_punct(",")) break;
                }
                no_struct_ = saved;
                expect_punct(")");
                e = std::move(call);
                continue;
            }
            if (is_punct("["))
            {
                const Loc loc = peek().loc;
                next();
                const bool saved = no_struct_;
                no_struct_ = false;
                ExprPtr ix = make(ExprKind::Index, loc);
                ix->optional_chain = optional_index;
                optional_index     = false;
                ix->a.push_back(std::move(e));
                ix->a.push_back(expr());
                no_struct_ = saved;
                expect_punct("]");
                e = std::move(ix);
                continue;
            }
            return e;
        }
    }

    // What starts a statement, rather than a value, after a `{`.
    bool stmt_start(size_t k) const
    {
        static const char* const kStart[] = { "return", "if", "var", "let", "const", "for", "while",
                                              "switch" };
        if (peek(k).kind != Tok::Ident)
            return false;
        for (const char* w : kStart)
            if (peek(k).text == w)
                return true;
        return false;
    }

    ExprPtr primary()
    {
        const Token& t = peek();

        // `(a, b) => a + b` and `function(a) { }` as a value.
        if (arrow_at(0) || (is_ident("function") && is_punct("(", 1)))
            return arrow_expr();

        // A binding written as a block: `{ if (x) return 1; return 2 }`. An
        // object literal is `{}` or starts `name:`; anything else is a block.
        if (is_punct("{") &&
            (stmt_start(1) ||
             (!is_punct("}", 1) &&
              !((peek(1).kind == Tok::Ident || peek(1).kind == Tok::String) && is_punct(":", 2)))))
        {
            ExprPtr e = make(ExprKind::Stmts, t.loc);
            e->block  = std::make_shared<Body>();
            next();   // '{'
            const bool saved = no_struct_;
            no_struct_ = false;
            block_items(e->block->stmts);
            no_struct_ = saved;
            expect_punct("}");
            return e;
        }

        if (t.kind == Tok::Number)
        {
            next();
            ExprPtr e = make(ExprKind::Number, t.loc);
            e->num    = t.num;
            e->unit   = t.unit;
            e->is_int = t.is_int && t.unit == Unit::None;
            return e;
        }

        if (t.kind == Tok::String)
        {
            next();
            return string_expr(t);
        }

        // `/[0-9]+/i`: kept verbatim, never interpolated, for dilc to compile.
        // `op` says it was one, and carries its flags.
        if (t.kind == Tok::Regex)
        {
            next();
            ExprPtr e = make(ExprKind::StringLit, t.loc);
            e->text   = t.text;
            e->op     = "/" + t.flags;
            return e;
        }

        // JavaScript's words DIL has no rule for, before a value: one message
        // saying so, and the operand read on, rather than a cascade (dilc
        // review 2026-10-19).
        if (t.kind == Tok::Ident &&
            (t.text == "typeof" || t.text == "void" || t.text == "new" || t.text == "delete" ||
             t.text == "await" || t.text == "yield") &&
            (peek(1).kind == Tok::Ident || peek(1).kind == Tok::Number || peek(1).kind == Tok::String ||
             is_punct("(", 1) || is_punct("[", 1)) &&
            peek(1).loc.line == t.loc.line)
        {
            err(t.loc, no_js_word(t.text));
            next();
            return unary();
        }

        if (t.kind == Tok::Ident)
        {
            next();
            if (t.text == "true" || t.text == "false")
            {
                ExprPtr e = make(ExprKind::BoolLit, t.loc);
                e->bval   = (t.text == "true");
                return e;
            }
            // Pair { a: 1 }. In a statement header the `{` is the statement's,
            // unless what follows it can only be a field.
            if (is_punct("{") && (!no_struct_ || (peek(1).kind == Tok::Ident && is_punct(":", 2))))
            {
                if (no_struct_)
                    err(t.loc, "a struct literal in an if, while or for header needs parentheses, "
                               "as in (" + t.text + " { ... })");
                return struct_lit(t);
            }
            ExprPtr e = make(ExprKind::Ident, t.loc);
            e->text   = t.text;
            return e;
        }

        if (is_punct("("))
        {
            next();
            const bool saved = no_struct_;
            no_struct_ = false;
            ExprPtr e = expr();
            // `(a, b)`: JavaScript's comma operator, said once and read past.
            if (is_punct(","))
            {
                // `(a, b = 5) => ...`, `(f, ...xs) => ...`: an arrow whose
                // parameters are more than names is no arrow DIL reads, and
                // was told about the comma operator (dilc review 2027-01-01).
                bool arrow = false;
                {
                    int depth = 1;
                    int k     = 0;
                    for (; peek(k).kind != Tok::End && depth > 0; ++k)
                        if (is_punct("(", k) || is_punct("[", k) || is_punct("{", k))
                            ++depth;
                        else if (is_punct(")", k) || is_punct("]", k) || is_punct("}", k))
                            --depth;
                    arrow = depth == 0 && is_punct("=>", k);
                }
                if (arrow)
                    err(peek().loc, "an arrow's parameters are names, as in (a, b) => a + b: DIL has no "
                                    "default values and no rest parameters there");
                else
                    err(peek().loc, "DIL has no comma operator; write each expression as a statement "
                                    "of its own");
                while (accept_punct(","))
                {
                    while (is_punct(".") || is_punct(".."))   // a rest parameter's dots
                        next();
                    ExprPtr skipped = expr();
                    if (arrow && accept_punct("="))           // ...and a default's value
                        ExprPtr value = expr();
                }
                no_struct_ = saved;
                expect_punct(")");
                // ...and its body is read past, so the one mistake is said once.
                if (arrow && accept_punct("=>"))
                {
                    if (is_punct("{"))
                    {
                        int depth = 0;
                        do
                        {
                            if (is_punct("{"))
                                ++depth;
                            else if (is_punct("}"))
                                --depth;
                            next();
                        } while (!at_end() && depth > 0);
                    }
                    else
                        ExprPtr skipped = expr();
                }
                return e;
            }
            no_struct_ = saved;
            expect_punct(")");
            return e;
        }

        // `{ name: "Fig", cost: 3 }`: a struct literal whose type comes from
        // where it goes, as ListModel.append() writes one.
        if (is_punct("{") && !no_struct_ &&
            (is_punct("}", 1) ||
             ((peek(1).kind == Tok::Ident || peek(1).kind == Tok::String) && is_punct(":", 2))))
        {
            Token anon = t;
            anon.text.clear();
            return struct_lit(anon);
        }

        if (is_punct("["))
        {
            next();
            const bool saved = no_struct_;
            no_struct_ = false;
            ExprPtr e = make(ExprKind::ListLit, t.loc);
            while (!at_end() && !is_punct("]"))
            {
                e->a.push_back(expr());
                if (!accept_punct(","))
                    break;
            }
            expect_punct("]");
            no_struct_ = saved;
            return e;
        }

        err(t.loc, "expected a value");
        // A closing bracket is the caller's: `n = }` and `width: }` -- what an
        // editor holds on every keystroke -- would otherwise take the body's
        // '}' and re-parent everything after it (dilc review 2026-10-19).
        if (!is_punct("}") && !is_punct(")") && !is_punct("]"))
            next();
        return make(ExprKind::Number, t.loc);
    }

    // Past a JavaScript construct DIL does not take -- `try { } catch (e) { }
    // finally { }`, `with (o) { }`, `class X { }` -- whole: its keyword, a
    // header up to its '{', the braces, and a try's catch and finally.
    // Stops at a '}' or ';' of the enclosing code, or at a line break before
    // any '{', so a construct written without braces costs one line.
    void skip_js_construct()
    {
        next();   // the keyword
        for (;;)
        {
            int paren = 0;
            int line  = i_ > 0 ? t_[i_ - 1].loc.line : peek().loc.line;
            while (!at_end() && !(paren == 0 && is_punct("{")))
            {
                if (paren == 0 && (is_punct("}") || is_punct(";") || peek().loc.line > line))
                    return;
                if (is_punct("("))
                    ++paren;
                else if (is_punct(")"))
                    --paren;
                line = peek().loc.line;
                next();
            }
            if (at_end())
                return;
            int depth = 0;
            do
            {
                if (is_punct("{"))
                    ++depth;
                else if (is_punct("}"))
                    --depth;
                next();
            } while (!at_end() && depth > 0);
            if (!is_ident("catch") && !is_ident("finally"))
                return;
            next();   // and on to its `(e)` and braces
        }
    }

    // "DIL has no X; write ..." for the JavaScript keywords DIL does not take.
    static std::string no_js_word(const std::string& w)
    {
        if (w == "typeof")
            return "DIL has no typeof: every value's type is known when compiling; compare the "
                   "value itself (a string with \"\", a handle with .valid)";
        if (w == "void")
            return "DIL has no void; write the value, or `undefined` where an anchor is cleared";
        if (w == "new")
            return "DIL has no new; a struct is written Pair { a: 1 }, a list [1, 2], a date "
                   "Date.ymd(y, m, d), and a component is made with Card.create(container, { ... })";
        if (w == "delete")
            return "DIL has no delete; a list drops an element with removeAt(i), a map with "
                   "remove(k), and a created instance goes with h.destroy()";
        if (w == "instanceof")
            return "DIL has no instanceof; cast a handle with `h as Card`, which names nothing "
                   "(h.valid is false) when it is another type";
        if (w == "in")
            return "DIL has no 'in' operator; a map asks m.contains(k), a list xs.includes(v), "
                   "a string s.includes(t)";
        if (w == "try" || w == "catch" || w == "finally")
            return "DIL has no try/catch/finally: nothing in DIL throws; write the statements "
                   "without it, and test what can fail (re.exec(s) != null, x.valid)";
        if (w == "throw")
            return "DIL has no throw; return early, or report the problem with console.error(...)";
        if (w == "with")
            return "DIL has no with; name the object each time, as in box.width";
        if (w == "class")
            return "DIL has no class; declare a struct for data, a component for an element, or "
                   "a global for shared state";
        if (w == "await" || w == "yield" || w == "async")
            return "DIL has no " + w + "; work that finishes later reports through a signal handler "
                   "(a Request's onFinished, a Timer's onTriggered)";
        return "DIL has no " + w;
    }

    // Splits a string body on unescaped `{ ... }` holes. With no holes this is
    // a plain literal; otherwise it becomes an Interp whose parts alternate
    // between literal runs and sub-parsed expressions.
    ExprPtr string_expr(const Token& t)
    {
        const std::string& raw = t.text;

        {
            const size_t bad = lone_surrogate(raw);
            if (bad != std::string::npos)
                err(in_string(t, bad), "'" + raw.substr(bad, raw.compare(bad, 3, "\\u{") == 0 ? raw.find('}', bad) - bad + 1 : 6) +
                                           "' is half of a surrogate pair on its own, which is no "
                                           "character; write both halves, or the character as \\u{1F600}");
        }

        // Inside a hole, a string is plain, as JavaScript's are: `"{ok ? '{' :
        // '}'}"` picks a brace, and interpolation happens once, outside. A
        // template literal is not: `${`inner ${a}`}` interpolates its own
        // holes, as JavaScript's does (dilc review 2026-10-19).
        if (plain_strings_ && t.quote != '`')
        {
            ExprPtr e = make(ExprKind::StringLit, t.loc);
            e->text   = unescape(raw, true);
            return e;
        }

        std::vector<InterpPart> parts;
        std::string             lit;

        for (size_t i = 0; i < raw.size(); ++i)
        {
            if (raw[i] == '\\' && i + 1 < raw.size())
            {
                lit.push_back(raw[i]);
                lit.push_back(raw[i + 1]);
                ++i;
                // The braces of a \u{1F600} escape belong to it: copying only
                // the `\u` pair read the `{` as an interpolation hole and the
                // code point as an expression (dilc review pass 2, 2026-10-18).
                // Taken exactly when unescape() would: hex digits, up to six,
                // then '}'.
                if (raw[i] == 'u' && i + 1 < raw.size() && raw[i + 1] == '{')
                {
                    const size_t close = raw.find('}', i + 2);
                    if (close != std::string::npos && close > i + 2 && close - (i + 2) <= 6 &&
                        raw.find_first_not_of("0123456789abcdefABCDEF", i + 2) == close)
                    {
                        lit.append(raw, i + 1, close - i);
                        i = close;
                    }
                }
                continue;
            }
            if (raw[i] != '{')
            {
                lit.push_back(raw[i]);
                continue;
            }

            // The hole, up to the brace that closes it. A brace inside a
            // string nested in the hole is text. The nested string's quotes
            // and backslashes were written escaped for the outer string --
            // `"{ok ? \"yes\" : \"no\"}"` -- and are undone here, so what the
            // hole's own lexer sees is the expression as JavaScript would
            // write it. Every character keeps the column it has in the file.
            //
            // Which quote is which depends on the one the string was opened
            // with (`own`): a nested string in that quote is written escaped,
            // and one in the other quote as it is -- '{ok ? "}" : "{"}' holds
            // two of those, whose braces are text.
            const char       own   = t.quote == '\'' ? '\'' : '"';
            const char       other = own == '"' ? '\'' : '"';
            std::string      inner;
            std::vector<Loc> cols;
            size_t           j      = i + 1;
            int              depth  = 1;
            char             quote  = 0;
            bool             closed = false;
            // Inside a nested string, whether its own backslash escapes the
            // character after it: `"{ok ? \"\\\"\" : \"}\"}"` holds the nested
            // "\"", whose escaped quote does not close it (dilc review
            // 2026-10-28b: it did, and the hole ended at the next '}').
            bool             esc    = false;
            auto take = [&](char c, size_t at) {
                inner.push_back(c);
                cols.push_back(in_string(t, at));
            };
            while (j < raw.size())
            {
                const char c = raw[j];
                if (c == '\\' && j + 1 < raw.size())
                {
                    const char n = raw[j + 1];
                    if (n == own)
                    {
                        if (quote && esc)
                            esc = false;   // the nested string's escaped quote
                        else if (!quote)
                            quote = own;
                        else if (quote == own)
                            quote = 0;
                        take(own, j);
                    }
                    else if (n == '\\')
                    {
                        if (quote)
                            esc = !esc;
                        take('\\', j);
                    }
                    else
                    {
                        // A backslash of the nested string's and the character
                        // after it -- or, after an escaped backslash, the quote
                        // that closes it.
                        if (quote && esc && n == quote)
                            quote = 0;
                        esc = false;
                        take(c, j);
                        take(n, j + 1);
                    }
                    j += 2;
                    continue;
                }
                if (quote)
                {
                    if (esc)
                        esc = false;
                    else if (c == quote)
                        quote = 0;
                }
                else if (c == other || c == '`')
                    quote = c;
                else if (c == '{')
                    ++depth;
                else if (c == '}' && --depth == 0)
                {
                    closed = true;
                    break;
                }
                take(c, j);
                ++j;
            }
            if (!closed)
            {
                err(in_string(t, i), "unterminated '{' in an interpolated string");
                lit.push_back('{');
                continue;
            }

            if (!lit.empty())
            {
                InterpPart p;
                p.literal = unescape(lit, true);
                parts.push_back(std::move(p));
                lit.clear();
            }

            InterpPart p;
            p.is_expr = true;
            p.expr    = sub_expr(inner, t.loc, cols);
            parts.push_back(std::move(p));

            i = j;
        }

        if (parts.empty())
        {
            ExprPtr e = make(ExprKind::StringLit, t.loc);
            e->text   = unescape(lit, true);
            return e;
        }

        if (!lit.empty())
        {
            InterpPart p;
            p.literal = unescape(lit, true);
            parts.push_back(std::move(p));
        }

        ExprPtr e = make(ExprKind::Interp, t.loc);
        e->parts  = std::move(parts);
        return e;
    }

    // Where a byte of a string literal's body is in the file. A string is
    // always on one line and its body is kept verbatim -- escapes are undone
    // later -- so a byte's column is the opening quote's, plus one for the
    // quote, plus how far into the body it is. `at` is the quote.
    //
    // A template literal's body was rewritten (a backslash before a brace, an
    // escape for a line break), so its offsets drift from the file: the lexer keeps where
    // each byte came from (dilc review 2026-10-19).
    static Loc in_string(const Token& t, size_t off)
    {
        if (off < t.src_locs.size())
            return { t.src_locs[off].line, t.src_locs[off].col, t.loc.file };
        return { t.loc.line, t.loc.col + 1 + (int)off, t.loc.file };
    }

    // Parses the contents of one `{ }` hole. `cols` gives, for each byte of
    // `src`, the column it has in the file, so every token it produces can be
    // given the column it really has: an error inside an interpolated string
    // points at the name that is wrong, not at the quote.
    ExprPtr sub_expr(const std::string& src, Loc at, const std::vector<Loc>& cols)
    {
        // A hole is one line (the lexer stops a string at its end), so a
        // token's column in `src` says which byte it starts at.
        auto loc_at = [&](int col) -> Loc {
            const size_t k = col > 0 ? (size_t)col - 1 : 0;
            if (k < cols.size())
                return { cols[k].line, cols[k].col, at.file };
            if (cols.empty())
                return { at.line, at.col + 1, at.file };
            return { cols.back().line, cols.back().col + 1, at.file };
        };
        // Lexical errors come out of lex() with columns counted from the hole,
        // so they are collected apart and moved into place with the rest.
        Diags              sub(d_.file());
        std::vector<Token> toks = lex(src, sub);
        for (Token& tk : toks)
        {
            tk.loc = loc_at(tk.loc.col);
            for (Loc& l : tk.src_locs)   // a template nested in the hole
                l = loc_at(l.col);
        }
        if (!quiet_)
            for (const Diag& dg : sub.items())
                d_.error(loc_at(dg.loc.col), dg.msg);

        Parser  p(toks, d_, css_colors_, max_nest_);
        p.nest_          = nest_;   // a string in a hole in a string in a hole: still nesting
        p.quiet_         = quiet_;
        p.plain_strings_ = true;
        ExprPtr e = p.expr();
        for (FuncDecl& f : p.lambdas_)   // an arrow in a hole is the component's too
            lambdas_.push_back(std::move(f));
        if (!p.at_end())
            err(p.t_[p.i_].loc, "trailing tokens in an interpolated expression");
        return e;
    }

    const std::vector<Token>& t_;
    bool                      css_colors_ = false;   // a control DIL ships: Expr::css_color
    int                       max_nest_ = kNestDefault;   // see dil_parser.h
    int                       nest_     = 0;
    int                       ternaries_ = 0;        // `?:` in the else of `?:`, as deep as this one is
    int                       stmts_     = 0;        // statements inside statements
    bool                      gave_up_  = false;     // too deep: said, and the file abandoned
    bool                      in_global_ = false;   // a global's property or signal is being read
    bool                      in_global_fn_ = false;   // ...or one of its functions
    bool                      quiet_ = false;   // parsing again what was parsed once
    int                       quiet_errors_ = 0;   // what quiet_ kept to itself
    int                       submenus_ = 0;       // ids nest_submenus() gave submenus written without one
    int                       stacks_made_ = 0;    // ids stack_initial_items() gave StackViews written without one
    int                       indexes_     = 0;    // lets hoist_indexes() made
    std::vector<UnusedComponent> unused_;          // Components nothing names, for File::unused_components
    std::set<int>             unused_seen_;        // ...by the token each starts at
    int                       deep_said_ = 0;      // Components nested past 8: said once
    std::vector<FuncDecl>     lambdas_;            // arrows written as values, for the component
    std::map<size_t, std::string> lambda_names_;   // ...by the token each starts at
    Diags&                    d_;
    size_t                    i_ = 0;
    bool                      no_struct_ = false;   // inside a statement header; see header_expr()
    int                       switches_  = 0;       // switch statements lowered, for their temporaries
    bool                      plain_strings_ = false;   // parsing a hole: its strings do not interpolate
    bool                      split_eq_ = false;        // a let type's '>' was a `>=`: its `=` is read
};

} // namespace

bool has_title(const Element& el)
{
    return std::any_of(el.props.begin(), el.props.end(), [](const Assignment& a) { return a.name == "title"; });
}

void wrap_titled_menu(ElementPtr& child, bool bar, const std::string& id)
{
    auto title = std::find_if(child->props.begin(), child->props.end(),
                              [](const Assignment& a) { return a.name == "title"; });
    if (title == child->props.end())
        return;

    ElementPtr entry = std::make_unique<Element>();
    entry->loc       = child->loc;
    entry->kind      = bar ? "MenuBarItem" : "MenuItem";
    entry->tok_begin = child->tok_begin;

    Assignment text;
    text.loc   = title->loc;
    text.name  = "text";
    text.value = std::move(title->value);
    child->props.erase(title);
    entry->props.push_back(std::move(text));

    if (!bar)
    {
        Assignment sub;
        sub.loc         = child->loc;
        sub.name        = "dil_submenu";
        sub.value       = std::make_unique<Expr>();
        sub.value->kind = ExprKind::BoolLit;
        sub.value->loc  = child->loc;
        sub.value->bval = true;
        entry->props.push_back(std::move(sub));
    }

    // `visible` and `enabled` written on the menu are its entry's.
    for (auto it = child->props.begin(); it != child->props.end();)
    {
        if (it->name == "visible" || it->name == "enabled")
        {
            entry->props.push_back(std::move(*it));
            it = child->props.erase(it);
        }
        else
            ++it;
    }

    // (sema exempts the dil_submenu_ prefix from the reserved-name rule.)
    if (child->id.empty())
        child->id = id;

    Handler h;
    h.loc  = child->loc;
    h.name = bar ? "onClicked" : "onTriggered";
    StmtPtr call = std::make_unique<Stmt>();
    call->kind   = StmtKind::Expr;
    call->loc    = child->loc;
    call->value  = std::make_unique<Expr>();
    call->value->kind = ExprKind::Call;
    call->value->loc  = child->loc;
    call->value->text = bar ? "open" : "dil_openSubmenu";
    call->value->qual = child->id;
    call->value->object       = std::make_unique<Expr>();
    call->value->object->kind = ExprKind::Ident;
    call->value->object->loc  = child->loc;
    call->value->object->text = child->id;
    h.body.stmts.push_back(std::move(call));
    entry->handlers.push_back(std::move(h));

    entry->children.push_back(std::move(child));
    child = std::move(entry);
}

File parse(const std::vector<Token>& toks, Diags& d, bool css_colors, int max_nest)
{
    return Parser(toks, d, css_colors, max_nest).run();
}

} // namespace dilc
