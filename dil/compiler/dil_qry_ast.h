// dilc's third front end: the AST of a .qry file.
//
// A .qry declares the queries an app runs over dil::sql the way a .req declares
// its requests -- a block per query, saying what it takes, what it runs and
// what comes back -- and dilc turns each one into a C++ class with typed
// setters, a run(db), and a static descriptor. The app carries no parser and no
// .qry text; what it does carry is the SQL, assembled from pieces dilc already
// checked against the schema the file describes.
//
// Like .req's, the AST is flat: a file is a list of enums, databases, groups
// and blocks; a block is properties, `require` lines, a few settings and one
// SQL template. The one thing with a shape of its own is an expression, which
// `require` conditions and `{{ }}` holes are written in (dil_qry_expr.cpp).
//
// The lexer is shared with .dil unchanged, apart from strings being allowed to
// run over lines -- SQL is written that way.
#pragma once

#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <vector>

#include "dil_ast.h"     // Loc, Diags, NativeBlock
#include "dil_lexer.h"   // Token

namespace dilc {

// The nearest known name for a "did you mean", defined with dil_sema.cpp's.
std::string did_you_mean(const std::string& name, const std::vector<std::string>& candidates);

// A C identifier, ASCII only: a letter or `_`, then letters, digits and `_`.
// The one definition the parser, the expressions, the sema and the map pass
// share (they used to carry four, one of them locale-sensitive).
inline bool qry_is_identifier(const std::string& s)
{
    auto start = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; };
    if (s.empty() || !start(s[0]))
        return false;
    for (char c : s)
        if (!(start(c) || (c >= '0' && c <= '9')))
            return false;
    return true;
}

// `int` -> "an int", `string` -> "a string": a type's name with its article,
// for messages.
inline std::string qry_a(const std::string& w)
{
    const char c = w.empty() ? 'x' : w[0];
    return (c == 'a' || c == 'e' || c == 'i' || c == 'o' || c == 'u' ? "an " : "a ") + w;
}

// A whole-number token as the int64 it spells, `neg` when a `-` came before
// it. The lexer's value is a double, which rounds past 2^53 and goes on past
// what an int64 holds, so the digits are read again here; false when the
// number does not fit (or is not whole).
inline bool qry_whole_number(const Token& t, bool neg, int64_t& out)
{
    if (t.kind != Tok::Number || !t.is_int)
        return false;
    const std::string& s = t.text;
    const unsigned long long lim = neg ? 9223372036854775808ull : 9223372036854775807ull;
    unsigned long long v = 0;
    bool digits_only = !s.empty();
    for (char c : s)
        if (c < '0' || c > '9')
            digits_only = false;
    if (s.size() > 2 && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
    {
        for (size_t i = 2; i < s.size(); ++i)
        {
            const char c = s[i];
            const int  d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c - 'A' + 10;
            if (v > (lim - (unsigned)d) / 16)
                return false;
            v = v * 16 + (unsigned)d;
        }
    }
    else if (digits_only)
    {
        for (char c : s)
        {
            const unsigned d = (unsigned)(c - '0');
            if (v > (lim - d) / 10)
                return false;
            v = v * 10 + d;
        }
    }
    else
    {
        // `1e3`: whole, and exact while it is no more than 2^53.
        const double a = t.num < 0 ? -t.num : t.num;
        if (a > 9007199254740992.0)
            return false;
        v = (unsigned long long)a;
    }
    if (neg)
        out = v == 9223372036854775808ull ? INT64_MIN : -(int64_t)v;
    else
        out = (int64_t)v;
    return true;
}

//-----------------------------------------------------------------------------
// Settings, and what a property is
//-----------------------------------------------------------------------------

// A `name: value` line remembers whether it was said, so that resolution can
// tell a declared value from a default and "own beats reused" means something
// for a value that happens to equal the default. (dil_req_ast.h's ReqOpt, kept
// apart so the two front ends stay two.)
template <class T>
struct QOpt
{
    bool set = false;
    T    v{};
    Loc  loc;

    void put(const T& x, Loc l)
    {
        set = true;
        v   = x;
        loc = l;
    }

    // Take the other only if this block did not say.
    void inherit(const QOpt<T>& other)
    {
        if (!set && other.set)
            *this = other;
    }
};

enum class QType
{
    Int,
    Real,
    Bool,
    String,
    IntList,      // list<int>
    RealList,     // list<real>
    StringList,   // list<string>
    Enum          // one of the file's enums; the name is in QTypeRef::en
};

struct QTypeRef
{
    QType       kind = QType::Int;
    std::string en;    // the enum's name, for QType::Enum
};

const char* qtype_name(QType t);
bool        qtype_is_list(QType t);
QType       qtype_elem(QType list);    // IntList -> Int, ...

// A literal, as text, in the form the emitter prints it.
struct QLiteral
{
    QType       kind = QType::Int;
    std::string text;                   // an int or real's digits; a string's decoded text;
                                        // "true"/"false"; an enum value's name
    std::vector<QLiteral> items;        // a list's elements
};

struct QryProp
{
    Loc         loc;
    std::string name;
    QTypeRef    type;

    bool     has_default = false;
    bool     omit        = false;       // `: null` -- optional, and unset until set
    QLiteral def;

    std::string from;    // the block it was reused from; empty when it is the block's own
};

// `require <condition> "<message>"`
struct QExpr;
using QExprPtr = std::shared_ptr<QExpr>;

struct QryRequire
{
    Loc         loc;
    QExprPtr    cond;
    std::string message;
    std::string text;    // the condition as written, for --dump-qry
    std::string from;
};

//-----------------------------------------------------------------------------
// SQL text with holes in it
//-----------------------------------------------------------------------------
//
// `SELECT id FROM {{table}} WHERE user_id = {userId}` is four pieces: the text
// up to the first hole, the hole, the text between, and a bind. A fragment
// inside a hole ('AND user_id = {userId}') is the same list, holes excluded.

struct QPiece
{
    enum Kind { Text, Bind, Hole };

    Kind        kind = Text;
    Loc         loc;
    std::string text;    // Text: the text.  Bind: the property's name.
    std::string as;      // Bind: "int" or "text" when `{x:int}` said so
    QExprPtr    expr;    // Hole: what to write
    int         id = 0;  // Bind and Hole: unique in the file, keys per-query annotations
};

using QTemplate = std::vector<QPiece>;

//-----------------------------------------------------------------------------
// Expressions
//-----------------------------------------------------------------------------

enum class QExprKind
{
    Int,
    Real,
    Bool,
    Str,
    Null,
    Name,      // a property, `table`, or an enum's name (only before a '.')
    Member,    // Name.member: an enum value, or .length
    Unary,     // ! - not
    Binary,
    Ternary
};

struct QExpr
{
    QExprKind kind = QExprKind::Int;
    Loc       loc;

    std::string text;      // Str: the raw body; Name: the name; Member: the object;
                           // Unary / Binary: the operator ("!", "&&", "==", ...)
    std::string member;    // Member: what follows the dot
    int64_t     i = 0;
    double      r = 0;
    bool        b = false;

    QExprPtr a, b2, c;     // operands; a ? b2 : c for a Ternary

    // Str: the body read as SQL text with binds, for where it is a fragment. A
    // literal that is only ever compared has no use for it, so a body that will
    // not read that way is remembered rather than reported.
    QTemplate   frag;
    std::string frag_error;
    Loc         frag_error_loc;
};

// What an expression is, as far as the type checker can say.
struct QTy
{
    // Native: what is read off an instance (`post.userId`), a C++ value dilc has
    // no type for. It is let through wherever a value fits, and the C++ compiler
    // has the last word.
    enum K { Unknown, Int, Real, Bool, String, Null, Enum, IntList, RealList, StringList, Native };
    K           k = Unknown;
    std::string en;        // Enum: the name
    bool        optional = false;   // a property that may be unset
};

//-----------------------------------------------------------------------------
// Enums and databases
//-----------------------------------------------------------------------------

struct QryEnumValue
{
    Loc         loc;
    std::string name;
    int64_t     value = 0;
    bool        explicit_value = false;
};

struct QryEnum
{
    Loc                       loc;
    std::string               name;
    std::vector<QryEnumValue> values;
};

enum class QColType
{
    Int,
    Real,
    String,
    Bool,
    Bytes
};

const char* qcol_type_name(QColType t);

struct QryColumn
{
    Loc         loc;
    std::string name;
    QColType    type = QColType::Int;
    bool        key         = false;
    bool        null        = false;
    bool        has_default = false;   // `default`: the database fills it
    bool        readonly    = false;   // a generated column
    bool        unique      = false;   // `unique`: a UNIQUE index of its own (an upsert's target)
};

// `unique (a, b)` in a table description: a UNIQUE index over those columns.
struct QryUnique
{
    Loc                      loc;
    std::vector<std::string> columns;
};

struct QryTable
{
    Loc                    loc;
    std::string            name;
    bool                   force     = false;   // errors of comparing with the source only warn
    Loc                    force_loc;
    bool                   unchecked = false;   // silences this table's warnings
    Loc                    unchecked_loc;
    QOpt<std::string>      source;
    std::vector<QryColumn> columns;
    std::vector<QryUnique> uniques;
};

// `ensure column t.c "decl"` in a Migration: the column is
// added only when the table lacks it. They run before the migration's sql.
struct QryEnsureColumn
{
    Loc         loc;
    std::string table;
    std::string column;
    std::string decl;
};

struct QryMigration
{
    Loc                          loc;
    int64_t                      version = 0;
    std::string                  sql;          // may be empty when there are ensures
    std::vector<QryEnsureColumn> ensures;
};

// `allow extra column t.c` / `allow extra index n` / `allow extra table t` in
// a Baseline: what the replayed chain may have and the baseline lacks.
struct QryAllow
{
    enum Kind { Column, Index, Table };
    Loc         loc;
    Kind        kind = Column;
    std::string table;    // Column, Table
    std::string name;     // Column: the column; Index: the index
    mutable bool used = false;   // the proof met it
};

// `Baseline { version: N; sql: ... }`: what an empty file
// runs instead of the chain, stamped N.
struct QryBaseline
{
    Loc                   loc;
    int64_t               version = 0;
    std::string           sql;
    std::vector<QryAllow> allows;
};

struct QryFunction
{
    Loc         loc;
    std::string name;
    int         nargs = 0;     // -1 for any number
};

struct QryCollation
{
    Loc         loc;
    std::string name;
};

struct QryDatabase
{
    Loc         loc;
    std::string id;
    bool        has_id = false;
    Loc         id_loc;

    QOpt<std::string> connection;     // "app" or "per_thread"
    QOpt<std::string> source;         // the default for the described tables
    QOpt<std::string> versions_table; // `versions: table "dil_schema"`; user_version when unset
    QOpt<std::string> versions_column; // `... column "version"`: an app-owned table, MAX(column)

    std::vector<QryMigration>  migrations;    // sorted by version once sema has run
    bool                       has_baseline = false;
    QryBaseline                baseline;
    std::vector<QryTable>      tables;
    std::vector<QryFunction>   functions;
    std::vector<QryCollation>  collations;

    std::string file;          // the .qry it was declared in, for a message
    std::string dir;           // ...and the directory `source:` paths are relative to
};

//-----------------------------------------------------------------------------
// Queries
//-----------------------------------------------------------------------------

enum class QReturns
{
    None,          // no `returns:`: the statement runs, and the facts are the outcome
    ScalarInt,
    ScalarReal,
    ScalarString,
    ScalarBool,
    List,          // std::vector<Row> rows
    One,           // std::optional<Row> row
    Exists,        // bool exists: did the statement return a row
    Changes,       // nothing but the outcome's `changes`, said out loud
    Values,        // `list T`: std::vector<T> values, the first column of each row
    Pairs          // `map K -> V`: std::map<K, V> values, the first two columns
};

const char* qreturns_name(QReturns r);
bool        qreturns_is_scalar(QReturns r);
bool        qreturns_is_rows(QReturns r);    // List or One
bool        qreturns_is_values(QReturns r);  // Values or Pairs

// `map natural`, `map natural camel`, and `map column -> member`. Lines run top
// to bottom; a later one wins over an earlier one for the same member.
struct QryMap
{
    enum Kind { Natural, NaturalCamel, Column };

    Loc         loc;
    Kind        kind = Natural;
    std::string column;         // Column: the column, as written
    std::string member;         // Column: the member of the entity
    bool        has_on_null = false;
    QLiteral    on_null;        // what a NULL column becomes (`on null 0`)
    std::string on_null_enum;   // the enum's name, when the literal is one
    std::string via;            // `via "app::Codec"`: a class with a static from_db(In)
    std::string from;           // the block it was reused from
};

struct QryUse
{
    Loc         loc;
    std::string name;      // "Block" or "Group.Block"
};

// What `kind:` says to generate, when there is no `query:`.
enum class QKind
{
    Select,
    Insert,
    Update,
    Upsert,
    Delete
};

const char* qkind_name(QKind k);

// A `where "..." [when cond]` or a `set "..."` line of a generated statement.
struct QryClause
{
    Loc         loc;
    std::string text;      // the fragment as written (escapes intact), for --dump-qry
    QTemplate   frag;      // ...read: text and binds
    QExprPtr    when;      // `where` only; null = always
    std::string when_text;
    std::string from;      // the block it was reused from
};

// `limit: 20` or `limit: count` (an int property); the same for `offset:`.
struct QryLimit
{
    bool        is_prop = false;
    int64_t     value   = 0;
    std::string prop;
};

// One table column paired with the property or instance member that feeds it
// -- or, for the columns that say which row, that names it. What a "column
// statement" is written from (insert, upsert, and update/delete with no `set` or
// `where` line): decided by the generator in dil_qry_check.cpp, which is where
// the schema is.
struct GenCol
{
    Loc         loc;
    std::string column;           // as the table spells it
    std::string member;           // the property, or the instance's member
    bool        key      = false; // names the row (a WHERE), else a value written
    bool        table_key = false; // a column of the table's key (an upsert never updates it)
    bool        natural  = false; // paired by `map natural`: an instance without the member
                                  // leaves the column out, as a read ignores a column with no member
    bool        omit     = false; // left out while the member holds its default (a key that
                                  // the database fills, or a `default` column)
    bool        writeback = false; // ...and the new rowid goes back into the member
    bool        text_enum = false; // an enum member is written as its name: the column is TEXT
    bool        has_on_null = false;
    QLiteral    on_null;
    std::string on_null_enum;
    std::string via;
};

struct QryQuery
{
    Loc         loc;
    std::string name;      // the block's name: the C++ class
    std::string group;     // the group it sits in; empty at the top

    std::vector<QryUse>     uses;
    QOpt<std::string>       id;
    QOpt<std::string>       database;
    QOpt<std::string>       table;
    QOpt<std::string>       sql_text;    // `query: "..."`, as written, for --dump-qry
    QOpt<int>               returns;     // QReturns
    // `returns: list T?` / `returns: map K -> V?`: the types, beside `returns`.
    QColType                values_key = QColType::String;
    QColType                values_type = QColType::Int;
    bool                    values_optional = false;
    QOpt<std::string>       entity;      // `entity: native "app::Post"`; absent: dilc writes a struct
    bool                    entity_group_default = false;   // it came from the group, not this block or a `use`:
                                                            // a default, which a query that returns no rows ignores
    // The same for `table:` and `database:`: a group's default, which `use G.P`
    // from outside the group does not carry (dilc review 2026-10-19).
    bool                    table_group_default    = false;
    bool                    database_group_default = false;
    // `kind:` / `query:` that arrived by `use`: the block they came from and
    // the `use` line, for a message about them.
    std::string             kind_from, query_from;
    Loc                     kind_from_loc, query_from_loc;
    bool                    entity_boxed = false;   // `entity: native "T" boxed`: rows and instances are
                                                    // std::unique_ptr<T>
    bool                    unchecked = false;
    Loc                     unchecked_loc;
    std::vector<QryProp>    props;
    std::vector<QryRequire> requires;
    std::vector<QryMap>     maps;        // in the order they run

    // A generated statement (`kind:` and no `query:`): what it is made of. Any
    // of these next to a `query:` is an error, and they are all one statement
    // -- `use` carries every one.
    QOpt<int>               kind;        // QKind
    std::vector<QryClause>  wheres;
    std::vector<QryClause>  sets;
    bool                    where_all = false;    // `where all`: no condition, on purpose
    Loc                     where_all_loc;
    QOpt<std::string>       order;       // `order: "id DESC"`, as written
    QTemplate               order_tmpl;  // ...read: it may hold a {{ }} and binds
    QOpt<QryLimit>          limit;
    QOpt<QryLimit>          offset;
    QOpt<std::string>       instance;    // `instance: post` / `instances: post`: the row's name
    bool                    instance_many = false;
    // `instances: posts as post`: what one row is called in `require` lines and
    // binds, apart from the parameter's own name.
    QOpt<std::string>       instance_as;
    // `returning "id, created_at"` on a generated write: the columns the
    // statement hands back, read as a select's rows.
    QOpt<std::string>       returning;
    std::vector<std::string> returning_cols;

    // The name a row is read by: the `as` word, else the instance's own.
    const std::string& row_name() const { return instance_as.set ? instance_as.v : instance.v; }
    QOpt<std::string>       conflict;    // `conflict: "a, b"`
    std::vector<std::string> conflict_cols;

    // `into model "app::recent_posts()" [key "id"]`: the rows of a list go into
    // the model that expression names, merged by the key member when there is one
    // (a row that is still there keeps its delegate), else replacing every row.
    QOpt<std::string>       into_model;
    QOpt<std::string>       model_key;

    // Under --sqlite android, a hand-written upsert rewritten for SQLite 3.22:
    // the UPDATE run first -- its ?N are the template's -- and
    // the template the INSERT left when it changed no row. Empty otherwise.
    std::string             update_first;
    int                     update_first_binds = 0;   // ...and how many of the binds it takes
    QTemplate               tmpl;        // sql_text, read into pieces (a generated statement's
                                         // is written by the checker, once it has the schema)
    bool                    has_query = false;   // a `query:` or a `kind:`: a class of its own

    // A statement written from the table's columns and their members, run by
    // the generator's plan rather than a template.
    struct Plan
    {
        bool                     column_mode = false;
        std::string              table;
        std::vector<GenCol>      cols;      // in the order they are written
        std::vector<std::string> conflict;  // an upsert's target columns
        bool                     limit_form = false;   // a fragment update/delete that says `limit`
    } plan;

    bool is_generated() const { return kind.set; }

    // Filled in by sema.
    bool        resolved  = false;
    bool        resolving = false;
    int         chain     = 0;
    std::string final_id;
    const QryDatabase* db = nullptr;

    // Filled in by the check.
    struct ResultCol
    {
        std::string raw;             // the name SQLite gave it: `n:int`
        std::string name;            // ...without the `:type` suffix
        bool        has_suffix = false;
        QColType    suffix_type = QColType::Int;
        bool        suffix_optional = false;
        bool        type_known = false;   // a suffix, or a table column behind it
        QColType    type = QColType::Int;
        bool        nullable = false;
    };

    struct Checked
    {
        bool                     ran        = false;   // the prepare pass happened
        bool                     free_hole  = false;   // a hole can write text nobody knows
        std::string              why_free;             // ...and which one
        std::vector<std::string> variants;             // the statement of each combination
        std::map<int, int>       bind_as;              // Bind piece id -> 0 int, 1 text
        int                      hole_count = 0;

        // What the statement returns, when it was prepared: the same in every
        // form of the query, or the query is refused for a row payload.
        bool                     has_columns = false;
        std::vector<ResultCol>   columns;
        bool                     has_star = false;     // a `*` in a select list: the device may return more
        bool                     compound = false;     // a top-level UNION / EXCEPT / INTERSECT
        bool                     columns_agree = true; // every form returns the same columns
        std::string              columns_differ;       // ...and if not, how
        bool                     prepare_failed = false;
    } checked;

    // The row mapping, filled in by the mapping pass (dil_qry_map.cpp) for a
    // query with a row payload.
    struct MapRule
    {
        std::string column;          // lower case, without a suffix: what a result column is matched by
        std::string member;          // the member it feeds
        bool        natural = false; // a `map natural` rule: a missing member is not a mistake
        int         order = 0;       // the map line it came from
        int         slot = 0;        // a case of the by-name assign function
        int         member_id = 0;   // rules with one member compete
        bool        has_on_null = false;
        QLiteral    on_null;
        std::string on_null_enum;
        std::string via;
        Loc         loc;
    };
    struct GenMember
    {
        std::string name;
        QColType    type = QColType::Int;
        bool        optional = false;
    };
    struct Mapping
    {
        bool                   rows = false;        // this query fills an entity
        QReturns               shape = QReturns::None;   // List or One
        std::string            entity;              // its C++ name (`Row` for a generated one)
        bool                   generated = false;   // dilc writes the struct
        bool                   fixed = false;       // columns by position, else by name
        std::vector<MapRule>   rules;
        std::vector<GenMember> members;             // a generated struct's
        std::vector<int>       hit_rules;           // checked: the rules that land on a column the build
        std::vector<int>       hit_at;              //   knows, and the column each is on (`fixed` writes these)
    } mapping;
};

struct QryGroup
{
    Loc               loc;
    std::string       name;
    QOpt<std::string> database;
    QOpt<std::string> table;
    QOpt<std::string> entity;
    bool              entity_boxed = false;
};

struct QryFile
{
    std::string              native;    // the `native { }` bodies, pasted into the generated header
    std::vector<NativeBlock> natives;
    std::vector<QryEnum>     enums;
    std::vector<QryDatabase> databases;
    std::vector<QryGroup>    groups;
    std::vector<QryQuery>    queries;   // every block, grouped or not, in file order
    int                      next_id = 1;
};

//-----------------------------------------------------------------------------
// The passes
//-----------------------------------------------------------------------------

// dil_qry_parser.cpp. `lex()` has to have been called with multiline strings.
QryFile qry_parse(const std::vector<Token>& toks, Diags& d);

// dil_qry_expr.cpp
struct QScope
{
    const std::vector<QryProp>* props = nullptr;
    const std::vector<QryEnum>* enums = nullptr;
    bool                        has_table = false;   // `table` names a string
    std::string                 table;
    std::string                 instance;            // `post`, when the query takes one: `post.x` reads a member
};

// Whether an expression reads a member of the instance (which a hole may not:
// every row would write different text).
bool qry_reads_instance(const QExpr& e, const QScope& sc);

// Parses the expression in toks[from..to); `to` is one past its last token.
// Returns null (with a diagnostic) when it does not read.
QExprPtr qry_parse_expr(const std::vector<Token>& toks, size_t from, size_t& to,
                        Diags& d, QryFile& f);

// Reads SQL text (a query, or a fragment) into pieces. `holes` says whether
// `{{ }}` is allowed; false for a fragment. Errors go to `d`, or to `err` when
// `d` is null.
bool qry_parse_template(const std::string& raw, Loc loc, bool holes, Diags* d,
                        QryFile& f, QTemplate& out, std::string* err, Loc* err_loc);

// The text of an expression, back as written, for --dump-qry.
std::string qry_expr_text(const QExpr& e);

// The type of an expression, with the diagnostics of a type that does not work
// (`d` may be null: the emitter asks again, quietly).
QTy qry_type_of(const QExpr& e, const QScope& sc, Diags* d);

// What a hole may write. `table` and every value of an enum are known now; a
// string property, or a number, are not. `alts` is every text the hole can
// come to, each as pieces (Text and Bind); false in `known` means at least one
// branch writes something unknowable, and `why` says what.
struct QAlt
{
    QTemplate pieces;
};
bool qry_hole_alts(const QExpr& e, const QScope& sc, std::vector<QAlt>& alts, std::string& why);

// C++ for an expression's value (a number, a string), reading properties as
// `<name>_` members of the generated class; and for a condition, where an
// optional property on its own means "is set".
std::string qry_cxx_value(const QExpr& e, const QScope& sc);
std::string qry_cxx_cond(const QExpr& e, const QScope& sc);

// Whether `e`, of type `t`, is a condition -- a bool, a member of the instance,
// or an optional property on its own (true when set) -- with the diagnostic
// that says why not (`what`: "a `require`", "`and`", ...). The one rule the
// expressions and the sema share.
bool qry_condition_ok(const QExpr& e, const QTy& t, Diags* d, const char* what);

// A real literal as a hole writes it, and as the build checks it: the shortest
// text that reads back as the same double, always with a point or exponent.
std::string qry_real_text(double v);
// A whole number as a C++ expression of int64_t: the least one has no literal
// of its own (`-9223372036854775808` is a minus applied to an unsigned one).
std::string qry_int64_cxx(int64_t v);

// dil_qry_sema.cpp -- `use`, defaults, ids, types, binds, holes: everything
// that can be said without opening a database.
struct QrySemaOptions
{
    std::string dir;   // the directory the .qry sits in
    std::string file;  // its path, for a message
    // The other .qry files the app compiles: their Databases are visible here
    // and their ids and enums must not collide with this file's.
    std::vector<std::shared_ptr<QryFile>> context;
    std::vector<std::string>              context_names;
    std::vector<std::string>              context_dirs;
};

bool qry_analyze(QryFile& f, Diags& d, const QrySemaOptions& opt);

// The part of the sema that reads a query's template -- every bind pointed at a
// property, every hole typed and worked out for what it can write, the variant
// cap -- for a template that exists only once the checker has written it (a
// generated statement's).
void qry_check_template(QryQuery& q, const QryFile& f, Diags& d);

// dil_qry_check.cpp -- the schema, in SQLite, and every query prepared against it.
bool qry_check(QryFile& f, Diags& d, const QrySemaOptions& sema);

// Which SQLite qry_check() prepares against (--sqlite): "bundled",
// the amalgamation DIL links into an app (the default), or "android", 3.22.0 --
// what Android 9 ships, the oldest engine an app built `SQLITE system` meets.
// False for any other name. Set before the first check; process-wide.
bool        qry_use_sqlite(const std::string& engine);
const char* qry_sqlite_version();
bool        qry_sqlite_is_android();

// dil_qry_map.cpp -- what a query's rows go into. `known` is every column the
// schema knows of the tables the query reads (or of the whole Database when it
// is not checked), which is what `map natural` has to have a name for.
struct QryMapContext
{
    std::vector<std::string>    known;
    const std::vector<QryEnum>* enums = nullptr;
};
void qry_resolve_mapping(QryQuery& q, const QryMapContext& ctx, Diags& d);

// `user_id` -> `userId`.
std::string qry_camel(const std::string& snake);

// The accessor spellings the generated code hands DIL_QRY_PUT / DIL_QRY_READ /
// DIL_QRY_COL beside a member's own name:
// "member, Upper" for a write (set_member, setUpper, the field) and
// "member, Upper, lower" for a read (member(), lower(), isUpper(), getUpper(),
// the field). `time_stop` gives "time_stop, TimeStop, timeStop"; where the
// lowerCamel spelling is the member's own, a name nothing has stands in.
// The order the members of a row are set in:
// the indexes into `hit_rules` / `hit_at`, the natural assignments first by
// column, then the explicit `map` lines in the order they are written.
struct QryMapRuleOrder
{
    bool natural;
    int  column;   // where it lands (by position) -- or -1 by name
    int  order;    // its map line
};
bool qry_sets_before(const QryMapRuleOrder& a, const QryMapRuleOrder& b);

// `returns:` as it was written, with the types of `list T` / `map K -> V`.
std::string qreturns_text(const QryQuery& q);

std::string qry_upper_camel(const std::string& member);
std::string qry_write_tokens(const std::string& member);
std::string qry_read_tokens(const std::string& member);

// The generated struct's member type, as C++.
const char* qry_col_cxx(QColType t);

// The resolved file, printed back: `dilc --dump-qry`.
std::string qry_dump(const QryFile& f);

// dil_qry_emit.cpp
struct QryEmitOptions
{
    std::string ns = "qry";
    std::string header_name;    // "posts.qry.h"
    std::string source_name;    // "app/posts.qry", for the banner and #line
    std::string cpp_name;
};

struct QryOutput
{
    std::string header;
    std::string source;
};

QryOutput qry_emit(const QryFile& f, const QryEmitOptions& opt);

// The inferred id of a block: its name, with a leading acronym lower-cased.
std::string qry_infer_id(const std::string& name);

//-----------------------------------------------------------------------------
// The queries a .dil is compiled against
//-----------------------------------------------------------------------------
//
// `--queries app.qry` puts each .qry through the same parse, resolve and check
// that compiling it does, and keeps the runnable blocks by their id. Nothing is
// emitted from here -- the .qry's own dilc run writes its code -- but the .dil
// front end can now say, where it is written, that a `Query` names a query that
// exists and sets properties that query has. The same shape as ReqCatalog.

struct QryCatalogEntry
{
    const QryQuery*    q  = nullptr;
    const QryDatabase* db = nullptr;
    std::string        header;   // "app.qry.h", as the generated screen includes it
    std::string        ns;       // the namespace its classes went into, "qry" by default
    std::string        source;   // "app/app.qry", for a message

    // The class, as C++ spells it from outside: "qry::Store::AllNotes".
    std::string cxx() const;
};

struct QryCatalog
{
    // Kept alive here: the .qry files the catalog points into.
    std::vector<std::shared_ptr<QryFile>> files;
    std::vector<QryCatalogEntry>          entries;

    const QryCatalogEntry* find(const std::string& id) const;

    // Every id, for "did you mean".
    std::vector<std::string> ids() const;

    bool empty() const { return entries.empty(); }
};

// What a .dil can read of a Query's answer, after `result.`: the scalar of a
// scalar query, whether a `one` or a scalar found something, whether an `exists`
// did, and the members of a row dilc wrote from the columns (the app's own class
// is C++'s to read: dilc cannot see its members).
struct QryResultRead
{
    enum Kind { Value, Found, Exists, Member };

    std::string name;                 // what the .dil writes after `result.`
    Kind        kind = Value;
    QType       type = QType::Int;    // Int, Real, Bool or String: what DIL sees
    std::string member;               // Member: the member of the row
    bool        optional = false;     // Member: an std::optional<T>
    bool        boxed = false;        // Found: the row is a `boxed` std::unique_ptr
};

std::vector<QryResultRead> qry_result_reads(const QryQuery& q);

// The C++ that reads one of them off a Result held in `r`, cast to what DIL holds
// (an int where the row holds an int64_t; a double is a real as it is).
std::string qry_result_cxx(const QryResultRead& rd, const std::string& r);

// Whether a `Query` can run this block from DIL, and if not, why not: it needs a
// Database with `connection: per_thread` (the worker's, and this thread's, are
// the layer's to open), and takes no object.
bool qry_element_runnable(const QryQuery& q, std::string& why);

// A property, as the DIL type of the field a `Query` sets it through -- or false
// when DIL cannot give one (an enum, a list of numbers).
bool qry_prop_settable(const QryProp& p);

} // namespace dilc
