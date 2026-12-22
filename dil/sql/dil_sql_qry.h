// dil::sql::qry -- the thin runtime under a compiled .qry file.
//
// A .qry declares the queries an app runs the way a .dil declares a screen and
// a .req its requests, and dilc turns each block into a class with typed
// setters, a run(db) and a static descriptor. This header is what
// that generated code is written against: the outcome every query gives, the
// assembly of a statement from text and binds, the descriptors, and the four
// things a Database block generates -- migrate(), check_schema() and the
// string-keyed registry beside the typed classes.
//
//     qry::PostsRepository::SearchPosts q;
//     q.set_userId(7).set_order(qry::Order::DESC);
//     auto r = q.run(db);                     // blocking, on this thread's connection
//     if (!r.success) log(r.summary());       // "require: userId must be positive"
//
//     auto m = qry::library::migrate(db);     // the migrations that have not run
//
// Nothing here speaks SQL beyond what dil::sql does: the statement a query comes
// to is text with `?N` marks and a list of values, prepared and stepped through
// dil::sql::Statement. Nothing throws (the runtime is built -fno-exceptions);
// every way a run can go wrong is a Failure on the Outcome.
//
// Pay for what you use: an app that names no query file links none of this, and
// one that only uses the generated classes links only the pieces they call.
// The string-keyed registry (find_query() and run() by id) is the one thing the
// generated file always pulls in, as .req's is -- a table of a pointer per block.
#pragma once

#include <stdint.h>

#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

#include "dil/sql/dil_sql.h"

namespace dil {
namespace sql {
namespace qry {

//-----------------------------------------------------------------------------
// What can go wrong
//-----------------------------------------------------------------------------

enum class Failure
{
    None = 0,

    // before a connection is touched
    MissingField,    // a property with no default was never set
    Require,         // a `require` line was false
    UnknownField,    // the registry was given a property the query does not name
    BadField,        // ...or a string that is not the property's type
    NoQuery,         // the registry knows no query by that id
    Instance,        // ...or one that takes an object, which a string-keyed run() cannot pass

    // the connection's
    NotOpen,
    Busy,            // SQLITE_BUSY / SQLITE_LOCKED
    Constraint,      // a UNIQUE, NOT NULL, FOREIGN KEY or CHECK
    Sql,             // anything else SQLite refuses
    BadColumn,       // the statement returned a different number of columns than
                     // the query was built for (a described table that drifted)

    // Database
    Migration,       // a migration did not run, or cannot run here
    Schema           // check_schema() found the database is not what was described
};

// "require", "constraint", ... -- short, lower case, for a log or a screen.
const char* failure_name(Failure f);

//-----------------------------------------------------------------------------
// What comes back
//-----------------------------------------------------------------------------
//
// Every query gives these facts, whatever its payload. A typed result adds its
// own member (`scalar`).

struct Outcome
{
    bool        success = false;
    Failure     failure = Failure::None;
    int         sqlite_code = 0;         // SQLite's primary code when it refused, else 0
    std::string message;                 // names the clause, the property or SQLite's text
    int         changes = 0;             // rows this statement inserted, updated or deleted
                                         // (migrate(): the migrations it ran)
    int64_t     last_rowid = 0;          // the new rowid of an INSERT; 0 when it inserted none.
                                         // execute() zeroes the connection's own last_insert_rowid
                                         // first, so it is never a stale one from before
    int64_t     elapsed_us = 0;
    int64_t     row_count = 0;           // rows a `returns: list` / `one` came back with, or
                                         // that `into model` merged (which leaves `rows` empty)

    std::string summary() const;         // one line for a screen or a log
};

// What the registry gives back: the facts, and the scalar the query returns (if
// it returns one) as text.
struct TextResult : Outcome
{
    std::string text;
    bool        has_text = false;
    bool        exists = false;  // for `returns: exists`
};

// What check_schema() gives back: `problems` names every difference.
struct CheckResult : Outcome
{
    std::vector<std::string> problems;
};

//-----------------------------------------------------------------------------
// Values, as the generated code reads them
//-----------------------------------------------------------------------------

// A property's value in an expression: what it holds, or its default-constructed
// self when it was never set (test `!= null` first to tell the two apart).
template <class T>
T val(const std::optional<T>& o)
{
    return o ? *o : T();
}

inline int64_t len(const std::optional<std::string>& o)
{
    return o ? (int64_t)o->size() : 0;
}
template <class T>
int64_t len(const std::optional<std::vector<T>>& o)
{
    return o ? (int64_t)o->size() : 0;
}

// Integer division and remainder that cannot fault: by zero, and INT64_MIN / -1,
// answer 0 -- a build tool's arithmetic in a WHERE clause is not worth a crash.
inline int64_t idiv(int64_t a, int64_t b)
{
    return (b == 0 || (b == -1 && a == INT64_MIN)) ? 0 : a / b;
}
inline int64_t imod(int64_t a, int64_t b)
{
    return (b == 0 || b == -1) ? 0 : a % b;
}
// +, - and * of ints, and the minus of one, wrapping as a .dil's ints do: the
// plain operators on int64_t are undefined past its range, which a value from
// the app (a page index times a page size) can reach (dilc review 2026-11-04h).
inline int64_t iadd(int64_t a, int64_t b) { return (int64_t)((uint64_t)a + (uint64_t)b); }
inline int64_t isub(int64_t a, int64_t b) { return (int64_t)((uint64_t)a - (uint64_t)b); }
inline int64_t imul(int64_t a, int64_t b) { return (int64_t)((uint64_t)a * (uint64_t)b); }
inline int64_t ineg(int64_t a) { return (int64_t)(0u - (uint64_t)a); }
inline double rdiv(double a, double b)
{
    return b == 0.0 ? 0.0 : a / b;
}

// A real as SQL text, with a decimal point so SQLite reads it as one.
std::string real_text(double v);

//-----------------------------------------------------------------------------
// A statement, as it is assembled
//-----------------------------------------------------------------------------
//
// The generated run() appends the text of the query and of every hole's branch
// that was taken, and a bind wherever `{x}` stands; each bind writes `?N`, N
// being the order it landed in, and keeps its value beside it.

template <class T>
struct detail_is_optional : std::false_type {};
template <class T>
struct detail_is_optional<std::optional<T>> : std::true_type {};

class Assembly
{
public:
    void text(std::string_view s) { sql_.append(s.data(), s.size()); }
    void text(const std::string& s) { sql_ += s; }
    void text(const char* s) { sql_ += s; }

    // An unset optional binds NULL.
    void bind_null() { push(Bind()); }
    void bind_int(const std::optional<int64_t>& v);
    void bind_int_as_text(const std::optional<int64_t>& v);
    void bind_real(const std::optional<double>& v);
    void bind_real_as_text(const std::optional<double>& v);
    void bind_bool(const std::optional<bool>& v);
    void bind_text(const std::optional<std::string>& v);

    // `IN ({ids})`: one mark per element, so an empty list writes none (SQLite
    // reads `IN ()` as false). An unset list binds a single NULL.
    void bind_ints(const std::optional<std::vector<int64_t>>& v);
    void bind_reals(const std::optional<std::vector<double>>& v);
    void bind_texts(const std::optional<std::vector<std::string>>& v);

    // An enum, as the integer it is or as its name -- by the column it meets.
    template <class E>
    void bind_enum_int(const std::optional<E>& v)
    {
        if (v)
            bind_int(std::optional<int64_t>((int64_t)*v));
        else
            bind_null();
    }
    template <class E>
    void bind_enum_text(const std::optional<E>& v, const char* (*name)(E))
    {
        if (v)
            bind_text(std::optional<std::string>(std::string(name(*v))));
        else
            bind_null();
    }

    // A member read off an instance (`{post.userId}`), bound by
    // its C++ type: a bool, an integer or an enum as an int, a floating point
    // value as a real, a string as text, a std::vector<uint8_t> as a blob, and
    // a std::optional as its value or NULL.
    template <class T>
    void bind_value(const T& v)
    {
        using U = std::decay_t<T>;
        if constexpr (detail_is_optional<U>::value)
        {
            if (v)
                bind_value(*v);
            else
                bind_null();
        }
        else if constexpr (std::is_same_v<U, bool>)
            bind_bool(std::optional<bool>(v));
        else if constexpr (std::is_enum_v<U> || std::is_integral_v<U>)
            bind_int(std::optional<int64_t>((int64_t)v));
        else if constexpr (std::is_floating_point_v<U>)
            bind_real(std::optional<double>((double)v));
        else if constexpr (std::is_same_v<U, std::vector<uint8_t>>)
        {
            Bind b;
            b.kind = Bind::Blob;
            b.s.assign(v.begin(), v.end());
            push(std::move(b));
        }
        else if constexpr (std::is_convertible_v<const U&, std::string>)
            bind_text(std::optional<std::string>(std::string(v)));
        else
            static_assert(sizeof(U) == 0, "a {row.member} bind reads a member of a type the database "
                                          "cannot hold: a number, a bool, an enum, a string, bytes or "
                                          "an optional of one");
    }
    // `{post.kind:text}`: an enum by its name (name_of, found by argument-
    // dependent lookup), a number as text.
    template <class T>
    void bind_value_text(const T& v)
    {
        using U = std::decay_t<T>;
        if constexpr (detail_is_optional<U>::value)
        {
            if (v)
                bind_value_text(*v);
            else
                bind_null();
        }
        else if constexpr (std::is_enum_v<U>)
            bind_text(std::optional<std::string>(std::string(name_of(v))));
        else if constexpr (std::is_integral_v<U> && !std::is_same_v<U, bool>)
            bind_int_as_text(std::optional<int64_t>((int64_t)v));
        else if constexpr (std::is_floating_point_v<U>)
            bind_real_as_text(std::optional<double>((double)v));
        else
            bind_value(v);
    }

    const std::string& sql() const { return sql_; }
    size_t             bind_count() const { return binds_.size(); }
    // Whether a list bind wrote its values here as marks: the text then
    // changes with the list's length, so the statement cache must not pin it
    // (it kept one prepared statement per length, for as long as the
    // connection lived).
    bool               varies() const { return varies_; }

    struct Bind
    {
        enum Kind : uint8_t { Null, Int, Real, Text, Blob } kind = Null;
        int64_t     i = 0;
        double      r = 0;
        std::string s;      // Text, and a Blob's bytes
    };
    const std::vector<Bind>& binds() const { return binds_; }

    // A bind whose `?N` is already in the text that was written (a generated
    // column statement's, made by dil_sql_gen.h): the value alone.
    void add_bind_raw(Bind b) { binds_.push_back(std::move(b)); }

    // A generated upsert on SQLite 3.22 (gen::upsert_sql_322, DIL_SQL_322): an
    // UPDATE run first, with the same binds, the text above run only when it
    // changed no row. Empty for every other statement, and always in a build
    // on the bundled engine; there whatever is in the class is in it whichever
    // translation unit includes this, so its layout never depends on the define.
    //
    // `binds`: how many of the binds (the first ones) the UPDATE takes, as dilc
    // counted them for a hand-written upsert it rewrote; -1 has the runtime
    // count the ?N in the text itself (the generated form's, whose text it made).
    void update_first(std::string s, int binds = -1)
    {
        update_first_       = std::move(s);
        update_first_binds_ = binds;
    }
    const std::string& update_first() const { return update_first_; }
    int                update_first_binds() const { return update_first_binds_; }

private:
    void push(Bind b);

    std::string       sql_;
    std::vector<Bind> binds_;
    std::string       update_first_;
    int               update_first_binds_ = -1;
    bool              varies_ = false;
};

//-----------------------------------------------------------------------------
// Running one
//-----------------------------------------------------------------------------

// Started when run() begins, read when it ends.
class Clock
{
public:
    Clock();
    int64_t elapsed_us() const;

private:
    int64_t start_;
};

enum class ScalarKind : uint8_t { None, Int, Real, Text, Bool };

struct Scalar
{
    bool        has = false;     // a row, and a value in it that is not NULL
    int64_t     i = 0;
    double      r = 0;
    std::string s;
};

// A failure before or instead of running: fills `o` and gives it back.
void set_failure(Outcome& o, const Clock& c, Failure why, std::string message);

// Moved out: the caller returns at once, and a `boxed` Result cannot be copied.
template <class R>
R fail(R& r, const Clock& c, Failure why, std::string message)
{
    set_failure(r, c, why, std::move(message));
    return std::move(r);
}

// Prepares the assembled statement on `db`, binds it, steps it to the end and
// reads the first column of the first row into `sc` when `kind` asks for one.
// `pinned` and `owner` are the statement cache's (see Run).
void execute(Database& db, const Assembly& a, Outcome& o, const Clock& c, ScalarKind kind,
             Scalar* sc, bool pinned = false, const void* owner = nullptr);

//-----------------------------------------------------------------------------
// Reading a row
//-----------------------------------------------------------------------------

// One column of the row a Run is on.
class Cell
{
public:
    Cell(const Statement& st, int col)
        : st_(&st)
        , col_(col)
    {
    }
    bool             null() const { return st_->is_null(col_); }
    Type             type() const { return st_->type(col_); }
    int64_t          int64() const { return st_->int64(col_); }
    double           real() const { return st_->real(col_); }
    std::string      string() const { return st_->string(col_); }
    std::string_view blob() const { return st_->blob(col_); }

private:
    const Statement* st_;
    int              col_;
};

// What dilc's generated mapping is written with. A column goes into a member of
// the entity by the member's own type -- a bool from an integer, an enum from
// its integer or its name, an optional from a column that may be NULL -- so the
// same line serves a struct dilc wrote and a class the app did.
namespace map {

// An unqualified from_name(text, enum&) in read_enum() below finds the one dilc
// wrote beside a .qry enum (through the enum's own namespace); this is only so
// that there is a name to look up when the app's enum has none.
void from_name();

template <class>
inline constexpr bool always_false = false;

template <class T> struct is_optional : std::false_type {};
template <class T> struct is_optional<std::optional<T>> : std::true_type {};

template <class T> struct is_bytes : std::false_type {};
template <> struct is_bytes<std::vector<uint8_t>> : std::true_type {};
template <> struct is_bytes<std::vector<char>> : std::true_type {};

// Whether read_value<T>() has a way to read a column into a T. A mapping that
// is only a guess (a `map natural` rule for a column this query may not return)
// leaves out a member of any other type; one that is not a guess is an error.
template <class T>
struct readable
    : std::bool_constant<std::is_same_v<T, bool> || std::is_enum_v<T> || std::is_integral_v<T> ||
                         std::is_floating_point_v<T> || std::is_same_v<T, std::string> ||
                         is_bytes<T>::value>
{
};
template <class T> struct readable<std::optional<T>> : readable<T> {};

template <class E, class = void> struct has_from_name : std::false_type {};
template <class E>
struct has_from_name<E, std::void_t<decltype(from_name(std::declval<const std::string&>(),
                                                       std::declval<E&>()))>> : std::true_type {};

// `on null <value>`: what a NULL column becomes. No clause is NoNull.
struct NoNull {};
template <class T> struct OnNull { T value; };
template <class T> OnNull<T> on_null(T v) { return OnNull<T>{ v }; }

template <class T, class L>
T convert(const L& v)
{
    if constexpr (std::is_constructible_v<T, L> && !std::is_arithmetic_v<T> && !std::is_enum_v<T>)
        return T(v);
    else
        return static_cast<T>(v);
}

template <class E>
E read_enum(const Cell& c)
{
    if (c.type() == Type::Text)
    {
        if constexpr (has_from_name<E>::value)
        {
            E                 out{};
            const std::string s = c.string();
            if (from_name(s, out))
                return out;
        }
        return E{};   // a name the enum does not have: its zero value
    }
    return static_cast<E>(c.int64());
}

template <class T>
T read_value(const Cell& c)
{
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (std::is_same_v<U, bool>)
        return c.int64() != 0;
    else if constexpr (std::is_enum_v<U>)
        return read_enum<U>(c);
    else if constexpr (std::is_integral_v<U>)
        return static_cast<U>(c.int64());
    else if constexpr (std::is_floating_point_v<U>)
        return static_cast<U>(c.real());
    else if constexpr (std::is_same_v<U, std::string>)
        return c.string();
    else if constexpr (is_bytes<U>::value)
    {
        const std::string_view b = c.blob();
        return U(b.begin(), b.end());
    }
    else
        static_assert(always_false<U>,
                      "a column cannot be read into a member of this type: use bool, an integer, "
                      "a floating-point type, an enum, std::string, std::vector<uint8_t> or a "
                      "std::optional of one of them -- or convert it with `via`");
}

// The column as a T, or what `on null` says when it is NULL.
template <class T, class D>
T read(const Cell& c, const D& on_null)
{
    if constexpr (is_optional<T>::value)
    {
        using V = typename T::value_type;
        if (c.null())
        {
            if constexpr (std::is_same_v<D, NoNull>)
                return T();
            else
                return T(convert<V>(on_null.value));
        }
        return T(read_value<V>(c));
    }
    else
    {
        if (c.null())
        {
            if constexpr (!std::is_same_v<D, NoNull>)
                return convert<T>(on_null.value);
            else
                return T();
        }
        return read_value<T>(c);
    }
}

// What `via "app::Codec"` names: a class with a static from_db(In) that turns
// what the column holds into what the member holds.
template <class F> struct fn_arg;
template <class R, class P> struct fn_arg<R (*)(P)> { using type = std::decay_t<P>; };
template <class R, class P> struct fn_arg<R (*)(P) noexcept> { using type = std::decay_t<P>; };

template <class Codec, class D>
auto via(const Cell& c, const D& on_null)
{
    using In = typename fn_arg<decltype(&Codec::from_db)>::type;
    return Codec::from_db(read<In>(c, on_null));
}

// A member's setter takes one parameter; its type is what the column is read as.
template <class F> struct setter_arg;
template <class R, class C, class P> struct setter_arg<R (C::*)(P)> { using type = std::decay_t<P>; };
template <class R, class C, class P> struct setter_arg<R (C::*)(P) noexcept> { using type = std::decay_t<P>; };

// A setter when there is one, the field when there is not, and -- for a
// `map natural` line, where a column with no member is not a mistake -- nothing
// when there is neither. dilc does not parse C++, so the compiler decides at the
// point the generated code writes a member (the trick .req uses). For a member
// `is_deleted` the setters tried are set_is_deleted() and then setIsDeleted(),
// so a class with camelCase accessors needs no `map` line:
//
//     struct Post { int64_t id; };                          e.id = ...
//     class  Post { public: void set_id(int64_t); };        e.set_id(...)
//     class  Post { public: void setUserId(int); };         e.setUserId(...)
//
// A setter has to be one plain public function: an overloaded, templated or
// private one is not seen, and reads as absent (so does a private field). Two
// setters for one member is an error the macro names (DIL_QRY_PUT below); a
// setter beside its own field is not, and the setter wins.
template <bool Ignore, class Obj, class Cellx, class D, class S1, class S2, class F>
void put(Obj& o, const Cellx& c, const D& d, S1 s1, S2 s2, F f)
{
    if constexpr (std::is_invocable_v<S1&, Obj&, const Cellx&, const D&>)
        s1(o, c, d);
    else if constexpr (std::is_invocable_v<S2&, Obj&, const Cellx&, const D&>)
        s2(o, c, d);
    else if constexpr (std::is_invocable_v<F&, Obj&, const Cellx&, const D&>)
        f(o, c, d);
    else
        static_assert(Ignore, "this entity has neither set_<name>(), set<Name>() nor a public member "
                              "<name>, which a `map` line names (see the .qry line in the message)");
}

// The same for a value that is already the member's (what `via` made).
template <bool Ignore, class Obj, class V, class S1, class S2, class F>
void put_value(Obj& o, V&& v, S1 s1, S2 s2, F f)
{
    if constexpr (std::is_invocable_v<S1&, Obj&, V&&>)
        s1(o, (V &&) v);
    else if constexpr (std::is_invocable_v<S2&, Obj&, V&&>)
        s2(o, (V &&) v);
    else if constexpr (std::is_invocable_v<F&, Obj&, V&&>)
        f(o, (V &&) v);
    else
        static_assert(Ignore, "this entity has neither set_<name>(), set<Name>() nor a public member "
                              "<name>, which a `map` line names (see the .qry line in the message)");
}

// How many of a member's accessors exist, for the "two setters" / "two
// getters" errors the macros raise with the member's name in them.
template <class... A> struct args {};
template <class Args, class... L> struct accessor_count;
template <class... A, class... L>
struct accessor_count<args<A...>, L...>
    : std::integral_constant<int, (0 + ... + (std::is_invocable_v<L&, A...> ? 1 : 0))>
{
};
// What the macros read. MSVC in conformance mode (/permissive-, which CMake's
// projects build with) parsed `map::accessor_count<...>::value` inside the
// macros' generic lambdas as `map::value`, and every .qry build stopped there.
template <class Args, class... L>
constexpr int accessor_count_v = accessor_count<Args, L...>::value;

//-- writing: the other direction ---------------------------------------------
//
// A generated insert, update or delete reads the members of an instance (or the
// properties of its own class) where a query reads columns into them.

// As from_name() above: an unqualified name_of(enum) in to_bind() finds, through
// the enum's own namespace, the one dilc wrote beside a .qry enum -- or the
// app's, for an enum of its own that a member is written as its name.
void name_of();

// How a write reads the member a `map` line names: the first of a getter
// obj.<name>(), its lowerCamel spelling (timeStop() for time_stop), the camel
// getters is<Name>() and get<Name>(), and the public field (.req's DIL_REQ_GET has the first
// and the last). Two getters for one member is
// an error the macro names (DIL_QRY_READ below).
template <class Obj, class G1, class G2, class G3, class G4, class F>
decltype(auto) read_member(const Obj& o, G1 g1, G2 g2, G3 g3, G4 g4, F f)
{
    if constexpr (std::is_invocable_v<G1&, const Obj&>)
        return g1(o);
    else if constexpr (std::is_invocable_v<G2&, const Obj&>)
        return g2(o);
    else if constexpr (std::is_invocable_v<G3&, const Obj&>)
        return g3(o);
    else if constexpr (std::is_invocable_v<G4&, const Obj&>)
        return g4(o);
    else if constexpr (std::is_invocable_v<F&, const Obj&>)
        return f(o);
    else
        static_assert(always_false<Obj>, "this entity has no getter <name>(), <lowerCamel>(), is<Name>() "
                                         "or get<Name>() and no public member <name>, which the .qry "
                                         "names (see the line in the message)");
}

// Whether a member holds "nothing yet": what leaves a key or a `default` column
// out of an insert (0, "", false, an empty optional or list).
template <class T>
bool is_default(const T& v)
{
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    if constexpr (is_optional<U>::value)
        return !v.has_value();
    else if constexpr (std::is_same_v<U, std::string> || is_bytes<U>::value)
        return v.empty();
    else if constexpr (std::is_arithmetic_v<U> || std::is_enum_v<U>)
        return v == U{};
    else
        return false;
}

// `member != null` in a `require`: an optional is set when it holds a value.
template <class T>
bool is_set(const std::optional<T>& v)
{
    return v.has_value();
}
template <class T>
bool is_set(const T&)
{
    return true;
}

template <class V, class L>
bool value_equals(const V& v, const L& lit)
{
    return v == convert<V>(lit);
}

// `on null 0` the other way round: a member equal to the value is written as NULL.
template <class V, class L>
bool matches_null(const V& v, const L& lit)
{
    if constexpr (is_optional<V>::value)
        return !v.has_value() || value_equals<typename V::value_type>(*v, lit);
    else
        return value_equals<V>(v, lit);
}

// How an enum is written: the integer it is, or its name -- by the column's type,
// which dilc knows, so it is a template argument and an enum with no name_of()
// is only an error where its name is wanted.
enum class EnumAs : uint8_t { Int, Text };

template <class E, class = void> struct has_name_of : std::false_type {};
template <class E>
struct has_name_of<E, std::void_t<decltype(name_of(std::declval<E>()))>> : std::true_type {};

// A value as a bind, by its own type.
template <EnumAs As, class T>
Assembly::Bind to_bind(const T& v)
{
    using U = std::remove_cv_t<std::remove_reference_t<T>>;
    Assembly::Bind b;
    if constexpr (is_optional<U>::value)
    {
        if (!v.has_value())
            return b;
        return to_bind<As>(*v);
    }
    else if constexpr (std::is_same_v<U, bool>)
    {
        b.kind = Assembly::Bind::Int;
        b.i    = v ? 1 : 0;
    }
    else if constexpr (std::is_enum_v<U>)
    {
        if constexpr (As == EnumAs::Text)
        {
            static_assert(has_name_of<U>::value,
                          "an enum written to a TEXT column is written as its name: it needs a "
                          "name_of(enum) in its namespace (dilc writes one for an enum of the .qry)");
            b.kind = Assembly::Bind::Text;
            b.s    = name_of(v);
        }
        else
        {
            b.kind = Assembly::Bind::Int;
            b.i    = static_cast<int64_t>(v);
        }
    }
    else if constexpr (std::is_integral_v<U>)
    {
        b.kind = Assembly::Bind::Int;
        b.i    = static_cast<int64_t>(v);
    }
    else if constexpr (std::is_floating_point_v<U>)
    {
        b.kind = Assembly::Bind::Real;
        b.r    = static_cast<double>(v);
    }
    else if constexpr (std::is_convertible_v<const U&, std::string_view>)
    {
        b.kind = Assembly::Bind::Text;
        b.s    = std::string(std::string_view(v));
    }
    else if constexpr (is_bytes<U>::value)
    {
        b.kind = Assembly::Bind::Blob;
        b.s.assign(reinterpret_cast<const char*>(v.data()), v.size());
    }
    else
        static_assert(always_false<U>,
                      "a member cannot be written as a column of this type: use bool, an integer, a "
                      "floating-point type, an enum, std::string, std::vector<uint8_t> or a "
                      "std::optional of one of them -- or convert it with `via`");
    return b;
}

// What a value goes through before it is bound: itself, or `via "app::Codec"`'s
// static to_db(Member), which returns what the column holds.
struct Identity
{
    template <class V>
    static const V& apply(const V& v)
    {
        return v;
    }
};
template <class Codec>
struct Via
{
    template <class V>
    static auto apply(const V& v)
    {
        return Codec::to_db(v);
    }
};

// Both, for one column: how the value is converted and how an enum in it is
// written. What dilc names as a column's `Conv`.
template <class Base, EnumAs As>
struct Conv
{
    static constexpr EnumAs as = As;
    template <class V>
    static decltype(auto) apply(const V& v)
    {
        return Base::apply(v);
    }
};

} // namespace map

// One column of a generated statement: what dilc worked out of the table.
struct ColSpec
{
    const char* name;
    bool        key;         // names the row (an update's or delete's WHERE)
    bool        omit;        // left out while the member holds its default
    bool        text_enum;   // an enum is written as its name
    bool        writeback;   // ...and the new rowid goes back into the member
    bool        pk;          // a column of the table's key: an upsert never updates it
};

enum class GenKind : uint8_t { Insert, Upsert, Update, Delete };

// The columns a generated write has values for this run, in the order dilc
// paired them; build() writes the statement they come to.
class Columns
{
public:
    // A member's (or a property's) value under `spec`: left out when it holds
    // its default and the column may be, NULL when it holds the `on null` value,
    // else bound.
    template <class Conv, class V, class D>
    void put(const ColSpec& spec, const V& v, const D& on_null)
    {
        if (spec.omit && map::is_default(v))
        {
            if (spec.writeback)
                key_left_out_ = true;
            return;
        }
        Item it;
        it.name = spec.name;
        it.key  = spec.key;
        it.pk   = spec.pk;
        bool null = false;
        if constexpr (!std::is_same_v<D, map::NoNull>)
            null = map::matches_null(v, on_null.value);
        if (!null)
            it.bind = map::to_bind<Conv::as>(Conv::apply(v));
        items_.push_back(std::move(it));
    }

    // The key the database is to fill was left out: the new rowid is the
    // instance's to be told.
    bool key_left_out() const { return key_left_out_; }

    // Writes the statement into `a`, which is empty. False when there is nothing
    // to write (an update with no column to set, a delete with no key).
    bool build(Assembly& a, GenKind kind, const char* table, const char* const* conflict,
               size_t conflict_count) const;

private:
    struct Item
    {
        const char*    name = "";
        bool           key = false;
        bool           pk = false;
        Assembly::Bind bind;
    };
    std::vector<Item> items_;
    bool              key_left_out_ = false;
};

namespace map {

// The member `name_` of `obj_`, put where the Columns list wants it. A member
// the entity does not have is an error, except for DIL_QRY_COL_MAYBE (a
// `map natural` pairing): as a read ignores a column with no member, a write
// leaves out a column with no member.
template <bool Ignore, class Conv, class Obj, class G1, class G2, class G3, class G4, class F, class D>
void col(Columns& c, const Obj& o, G1 g1, G2 g2, G3 g3, G4 g4, F f, const ColSpec& s, const D& d)
{
    if constexpr (std::is_invocable_v<G1&, const Obj&> || std::is_invocable_v<G2&, const Obj&> ||
                  std::is_invocable_v<G3&, const Obj&> || std::is_invocable_v<G4&, const Obj&> ||
                  std::is_invocable_v<F&, const Obj&>)
        c.put<Conv>(s, read_member(o, g1, g2, g3, g4, f), d);
    else
        static_assert(Ignore, "this entity has no getter <name>(), <lowerCamel>(), is<Name>() or "
                              "get<Name>() and no public member <name>, which a `map` line (or the key "
                              "of an update or delete) names (see the .qry line in the message)");
}

} // namespace map

// The getters of the member `name_` are tried under its own name, its
// lowerCamel and its UpperCamel spellings, which dilc writes beside it
// (`time_stop, TimeStop, timeStop`); more than one of them is an error.
#define DIL_QRY_GETTER_CHECK_(x_, name_, Camel_, lower_)                                       \
    static_assert(::dil::sql::qry::map::accessor_count_v<                                        \
                      ::dil::sql::qry::map::args<const std::remove_reference_t<decltype(x_)>&>, \
                      decltype(g1__), decltype(g2__), decltype(g3__), decltype(g4__)> <= 1, \
                  "the entity has two getters for the member `" #name_ "` (two of " #name_     \
                  "(), " #lower_ "(), is" #Camel_ "() and get" #Camel_ "()): drop or rename one")

// The member `name_` of `obj_`, read by its getter or as its field.
#define DIL_QRY_READ(obj_, name_, Camel_, lower_)                                              \
    [&](const auto& x__) -> decltype(auto) {                                                   \
        auto g1__ = [](const auto& o__) -> decltype(o__.name_()) { return o__.name_(); };      \
        auto g2__ = [](const auto& o__) -> decltype(o__.lower_()) { return o__.lower_(); };    \
        auto g3__ = [](const auto& o__) -> decltype(o__.is##Camel_()) { return o__.is##Camel_(); }; \
        auto g4__ = [](const auto& o__) -> decltype(o__.get##Camel_()) { return o__.get##Camel_(); }; \
        auto f__  = [](const auto& o__) -> decltype((o__.name_)) { return o__.name_; };        \
        DIL_QRY_GETTER_CHECK_(x__, name_, Camel_, lower_);                                     \
        return ::dil::sql::qry::map::read_member(x__, g1__, g2__, g3__, g4__, f__);            \
    }(obj_)

#define DIL_QRY_COL_IMPL_(ignore_, cols_, obj_, name_, Camel_, lower_, spec_, dflt_, conv_)    \
    [&](const auto& x__) {                                                                     \
        auto g1__ = [](const auto& o__) -> decltype(o__.name_()) { return o__.name_(); };      \
        auto g2__ = [](const auto& o__) -> decltype(o__.lower_()) { return o__.lower_(); };    \
        auto g3__ = [](const auto& o__) -> decltype(o__.is##Camel_()) { return o__.is##Camel_(); }; \
        auto g4__ = [](const auto& o__) -> decltype(o__.get##Camel_()) { return o__.get##Camel_(); }; \
        auto f__  = [](const auto& o__) -> decltype((o__.name_)) { return o__.name_; };        \
        DIL_QRY_GETTER_CHECK_(x__, name_, Camel_, lower_);                                     \
        ::dil::sql::qry::map::col<ignore_, conv_>((cols_), x__, g1__, g2__, g3__, g4__, f__, (spec_), \
                                                  (dflt_));                                    \
    }(obj_)
#define DIL_QRY_COL(cols_, obj_, name_, Camel_, lower_, spec_, dflt_, conv_) \
    DIL_QRY_COL_IMPL_(false, cols_, obj_, name_, Camel_, lower_, spec_, dflt_, conv_)
#define DIL_QRY_COL_MAYBE(cols_, obj_, name_, Camel_, lower_, spec_, dflt_, conv_) \
    DIL_QRY_COL_IMPL_(true, cols_, obj_, name_, Camel_, lower_, spec_, dflt_, conv_)

// Many rows in one transaction: the statement is run once for each, the first
// failure rolls the lot back, and the outcome is the sum.
class Batch
{
public:
    Batch(Database& db, Outcome& o, const Clock& c);
    ~Batch();
    Batch(const Batch&) = delete;
    Batch& operator=(const Batch&) = delete;

    bool ok() const { return ok_; }

    // Runs `a`. False -- the outcome holds why, and the row it was -- when it
    // failed.
    bool step(const Assembly& a, bool pinned, const void* owner);

    // Ends the batch by hand: the outcome fails, and finish() rolls back.
    void fail(Failure why, std::string message);

    int64_t last_rowid() const { return last_rowid_; }

    // The rowid the last step() inserted, 0 when it inserted none (an upsert
    // that took its UPDATE branch, an UPDATE): what a row's own write-back
    // reads -- last_rowid() keeps the last one that was not 0.
    int64_t step_rowid() const { return step_rowid_; }

    // Commits (or rolls back after a failure) and fills the outcome. Idempotent.
    void finish();

private:
    Database&    db_;
    Outcome&     o_;
    const Clock& clk_;
    bool         ok_   = false;
    bool         open_ = false;   // a transaction is open
    bool         done_ = false;
    int          row_  = 0;
    int          changes_ = 0;
    int64_t      last_rowid_ = 0;
    int64_t      step_rowid_ = 0;
};

// The column `cell` into the member `name` of `obj`, by the member's type:
// through set_<name>(), set<Camel>() (`Camel_` is the UpperCamel spelling dilc
// writes beside the name) or the public field. DIL_QRY_PUT_MAYBE is for
// `map natural`: a column the entity has no member for is left out.
#define DIL_QRY_SETTER_(tok_, quiet_)                                                             \
    [](auto& o__, const ::dil::sql::qry::Cell& c__, const auto& d__)                              \
        -> decltype(&std::remove_reference_t<decltype(o__)>::tok_, void()) {                      \
        using P__ = typename ::dil::sql::qry::map::setter_arg<                                    \
            decltype(&std::remove_reference_t<decltype(o__)>::tok_)>::type;                       \
        (void)c__;                                                                                \
        (void)d__;                                                                                \
        if constexpr (!quiet_ || ::dil::sql::qry::map::readable<P__>::value)                      \
            o__.tok_(::dil::sql::qry::map::read<P__>(c__, d__));                                  \
    }

#define DIL_QRY_SETTER_CHECK_(x_, name_, Camel_, ...)                                             \
    static_assert(::dil::sql::qry::map::accessor_count_v<                                           \
                      ::dil::sql::qry::map::args<std::remove_reference_t<decltype(x_)>&, __VA_ARGS__>, \
                      decltype(s1__), decltype(s2__)> <= 1,                                \
                  "the entity has two setters for the member `" #name_ "`, set_" #name_          \
                  "() and set" #Camel_ "(): drop or rename one")

#define DIL_QRY_PUT_IMPL_(ignore_, quiet_, obj_, name_, Camel_, cell_, dflt_)                     \
    [&](auto& x__) {                                                                              \
        auto s1__ = DIL_QRY_SETTER_(set_##name_, quiet_);                                         \
        auto s2__ = DIL_QRY_SETTER_(set##Camel_, quiet_);                                         \
        auto f__  = [](auto& o__, const ::dil::sql::qry::Cell& c__, const auto& d__)              \
            -> decltype((o__.name_), void()) {                                                    \
            using F__ = std::remove_cv_t<std::remove_reference_t<decltype(o__.name_)>>;           \
            (void)c__;                                                                            \
            (void)d__;                                                                            \
            if constexpr (!quiet_ || ::dil::sql::qry::map::readable<F__>::value)                  \
                o__.name_ = ::dil::sql::qry::map::read<F__>(c__, d__);                            \
        };                                                                                        \
        const auto& dflt__ = (dflt_);                                                             \
        DIL_QRY_SETTER_CHECK_(x__, name_, Camel_, const ::dil::sql::qry::Cell&, decltype(dflt__)); \
        ::dil::sql::qry::map::put<ignore_>(x__, (cell_), dflt__, s1__, s2__, f__);                \
    }(obj_)
#define DIL_QRY_PUT(obj_, name_, Camel_, cell_, dflt_) \
    DIL_QRY_PUT_IMPL_(false, false, obj_, name_, Camel_, cell_, dflt_)
#define DIL_QRY_PUT_MAYBE(obj_, name_, Camel_, cell_, dflt_) \
    DIL_QRY_PUT_IMPL_(true, false, obj_, name_, Camel_, cell_, dflt_)
// A guess: no member of that name, or one this cannot read into, is left out.
#define DIL_QRY_PUT_GUESS(obj_, name_, Camel_, cell_, dflt_) \
    DIL_QRY_PUT_IMPL_(true, true, obj_, name_, Camel_, cell_, dflt_)

// A value that is already the member's type.
#define DIL_QRY_VALUE_SETTER_(tok_)                                                               \
    [](auto& o__, auto&& v__) -> decltype(o__.tok_(static_cast<decltype(v__)>(v__)), void()) {    \
        o__.tok_(static_cast<decltype(v__)>(v__));                                                \
    }
#define DIL_QRY_PUT_VALUE_IMPL_(ignore_, obj_, name_, Camel_, value_)                             \
    [&](auto& x__) {                                                                              \
        auto s1__ = DIL_QRY_VALUE_SETTER_(set_##name_);                                           \
        auto s2__ = DIL_QRY_VALUE_SETTER_(set##Camel_);                                           \
        auto f__  = [](auto& o__, auto&& v__)                                                     \
            -> decltype(o__.name_ = static_cast<decltype(v__)>(v__), void()) {                    \
            o__.name_ = static_cast<decltype(v__)>(v__);                                          \
        };                                                                                        \
        auto&& v__ = (value_);                                                                    \
        DIL_QRY_SETTER_CHECK_(x__, name_, Camel_, decltype(v__));                                 \
        ::dil::sql::qry::map::put_value<ignore_>(x__, static_cast<decltype(v__)>(v__), s1__, s2__, f__); \
    }(obj_)
#define DIL_QRY_PUT_VALUE(obj_, name_, Camel_, value_) DIL_QRY_PUT_VALUE_IMPL_(false, obj_, name_, Camel_, value_)
#define DIL_QRY_PUT_VALUE_MAYBE(obj_, name_, Camel_, value_) \
    DIL_QRY_PUT_VALUE_IMPL_(true, obj_, name_, Camel_, value_)

//-----------------------------------------------------------------------------
// Which column feeds which member, when the columns are known only at run time
//-----------------------------------------------------------------------------
//
// A query that dilc could not fix the columns of -- unchecked, or with a `*` in
// its select list, where the device's table may have columns the build did not
// see -- maps by name. dilc writes a table of rules (a column's name, and the
// member it feeds, as a slot the generated assign function switches on); the
// first time a statement is run its result columns are matched against it, and
// the answer is kept with the prepared statement.

struct NameRule
{
    const char* column;   // lower case, without a `:type` suffix
    int16_t     slot;     // the generated assign function's case
    int16_t     member;   // rules with the same member compete: the highest order wins
    int16_t     order;    // the position of the `map` line the rule came from
    bool        natural;  // a `map natural` rule: set before every explicit line's
};

struct Assign
{
    int16_t column;
    int16_t slot;
};

//-----------------------------------------------------------------------------
// One run of a statement
//-----------------------------------------------------------------------------
//
// The statement comes from a small cache on the connection (it lives on the
// Database, and goes when the connection closes): a `pinned` one is a checked
// query's, which has at most a few dozen forms and keeps them all; the rest are
// the unchecked queries', whose text can be anything, and are kept least
// recently used first up to a cap. `owner` says whose plan a cached statement
// carries, so two blocks with the same SQL and different entities do not share.
//
//     Run run(db, assembly, outcome, clock, pinned, &descriptor);
//     if (!run.ok()) return;                  // `outcome` says why
//     while (run.step()) use(run.statement());
//     run.finish();                           // success, and the facts
//
// Every path out leaves the statement reset, so a cached one holds no lock.

struct CachedStatement;

class Run
{
public:
    Run(Database& db, const Assembly& a, Outcome& o, const Clock& c, bool pinned,
        const void* owner);
    ~Run();
    Run(const Run&) = delete;
    Run& operator=(const Run&) = delete;

    // Prepared and bound. False leaves `o` holding the failure.
    bool ok() const { return ok_; }

    // The next row: false at the end, or when the statement failed (finish()
    // says which).
    bool step();

    const Statement& statement() const;
    int              columns() const;

    // False -- with Failure::BadColumn on `o` -- when the statement does not
    // return `n` columns.
    bool expect_columns(int n);

    // False -- with Failure::BadColumn -- when it returns fewer than `n`: what
    // an unchecked `returns: list T` (1) or `map K -> V` (2) needs.
    bool expect_at_least(int n);

    // Matches the result columns against `rules` (once per cached statement).
    // The assignments come in the order the members are set: what `map natural`
    // pairs, by column, then the explicit `map` lines in the order written.
    const std::vector<Assign>& plan(const NameRule* rules, size_t n);

    // Ends the run: the facts on success, or the failure of a step. Idempotent.
    void finish();

private:
    Database&       db_;
    Outcome&        o_;
    const Clock&    clk_;
    CachedStatement* cached_ = nullptr;   // in the cache, or null
    Statement       own_;                 // when it is not (or is busy already)
    Statement*      st_ = nullptr;
    bool            ok_ = false;
    bool            held_ = false;        // a statement is in use, and to be reset
    bool            done_ = false;
    bool            finished_ = false;
    int64_t         total_before_ = 0;
    bool            local_planned_ = false;
    std::vector<Assign> local_plan_;
};

// A lower-cased column name with a trailing `:int`, `:real`, `:string`, `:bool`
// or `:bytes` (and an optional `?`) taken off: the name the mapping knows it by.
std::string base_column_name(const char* name);

//-----------------------------------------------------------------------------
// Parsing what the registry is given
//-----------------------------------------------------------------------------

bool parse_int(const std::string& s, int64_t& out);
bool parse_real(const std::string& s, double& out);
bool parse_bool(const std::string& s, bool& out);
// A list is its elements separated by commas (a comma inside a string is `\,`).
bool parse_int_list(const std::string& s, std::vector<int64_t>& out);
bool parse_real_list(const std::string& s, std::vector<double>& out);
void parse_text_list(const std::string& s, std::vector<std::string>& out);

using Fields = std::vector<std::pair<std::string, std::string>>;

//-----------------------------------------------------------------------------
// Threads (dil_sql_qry_async.cpp)
//-----------------------------------------------------------------------------
//
// Two things, both opt-in, and linked only by an app that calls them (the
// generated classes define run_async() in the header, so a query that is never
// run asynchronously costs nothing).
//
// A Home is what a `Database` block with `connection: per_thread` compiles to:
// where the database is, remembered once by open(), and one connection for each
// thread that runs a query on it -- opened on that thread's first use, closed
// when the thread ends. A connection is never shared between threads, which is
// how SQLite is meant to be used.
//
// run_async() runs a query on a worker: one thread for each database file, with
// a queue, so queries on one file run in the order they were asked for and never
// find their own app's writer holding a lock. The worker has a connection of its
// own to the same file (the app's Database is not touched from another thread),
// closed when the worker has been idle a while. The answer is handed to the
// caller's `done` on the frame thread, from the frame-task hook -- or by
// pump(), for a program with no frame.

class Home
{
public:
    Home();
    ~Home();
    Home(const Home&) = delete;
    Home& operator=(const Home&) = delete;

    // Remembers the file and opens this thread's connection to it, so that
    // whatever is wrong with the path is said here. Call it once, before the
    // first query; calling it again re-points every thread (each notices on its
    // next use). Nothing else is done: migrate() is the app's to call.
    Outcome open(const char* path, const Options& options = Options());

    // Forgets the file and closes this thread's connection; the others close
    // theirs the next time they look, or when their thread ends.
    void close();

    bool is_open() const;

    // This thread's connection, opened on first use. Null when the Home is not
    // open, or when the file would not open; `why` then says.
    Database* connection(std::string* why = nullptr);

    // Where it is pointed, and how it was opened. False when it is not open.
    bool where(std::string& path, Options& options) const;

private:
    struct Impl;
    Impl* impl_;
};

// What a query is to run on: the file to open a connection to.
struct Target
{
    std::string path;
    Options     options;
    bool        closed = false;   // a per_thread database nobody has open()ed

    static Target of(const Database& db)
    {
        Target t;
        t.path    = db.path();
        t.options = db.options();
        return t;
    }
    static Target of(Home& h)
    {
        Target t;
        t.closed = !h.where(t.path, t.options);
        return t;
    }
};

// One unit of work for the worker.
struct Job
{
    std::function<void(Database&)>            work;      // on the worker, on its connection
    std::function<void(Failure, std::string)> fail;      // on the worker, when it has none to give
    std::function<void()>                     deliver;   // on the frame thread, unless cancelled
};

namespace detail { struct JobState; }

// What run_async() gives back.
class Handle
{
public:
    Handle() = default;

    // Submitted, and not yet delivered or cancelled.
    bool active() const;

    // Drops the answer -- `done` is not called, `into model` not touched -- and,
    // if the statement is running, interrupts it (Database::interrupt()). One that
    // is a write may or may not have happened: an interrupted transaction is rolled
    // back, a statement that had already finished is not undone. On Android's own
    // engine (SQLITE system) only a read is stopped where it is; a write runs to
    // its end, and its answer is dropped all the same. Idempotent.
    void cancel();

    bool valid() const { return static_cast<bool>(s_); }

private:
    friend Handle submit(const Target&, Job);
    std::shared_ptr<detail::JobState> s_;
};

// Queues `job` for the worker of `target`'s file.
Handle submit(const Target& target, Job job);

// Delivers what workers finished, on the calling thread. dil::Application does
// it through its frame-task hook (installed by the first submit()); a program
// with no frame calls it in a loop.
void pump();

// Jobs submitted and neither delivered nor cancelled.
int in_flight();

// How long an idle worker waits before letting its connection go.
void set_worker_idle_ms(int ms);

// Makes the workers let go of their connections to `path` (every file when it is
// null), between jobs, and waits a moment for them to. Call it before replacing
// or deleting a database file the app has run_async() queries on -- restoring a
// backup, say -- or a worker keeps reading the file that was there. A Home's
// close() does it for its own file. What is queued afterwards opens a fresh one.
void release_connections(const char* path = nullptr);

// Fills an outcome with a failure, for a job that never ran.
void fail_outcome(Outcome& o, Failure why, std::string message);

//-----------------------------------------------------------------------------
// The descriptor: what the .qry said, as static const data
//-----------------------------------------------------------------------------

enum class FieldType : uint8_t { Int, Real, Bool, String, IntList, RealList, StringList, Enum };

const char* field_type_name(FieldType t);

struct FieldDesc
{
    const char* name;
    FieldType   type;
    bool        required;   // no default, and not `: null`
    bool        omit;       // `: null`
    const char* enum_name;  // for Enum, else ""
};

struct QueryDesc
{
    const char*      id;        // the registry key
    const char*      name;      // the block's name, which is also the C++ class
    const char*      group;     // "" at the top
    const char*      database;  // the Database's id
    const char*      file;      // the .qry it came from, for a message
    int              line;
    const FieldDesc* fields;
    uint16_t         field_count;
    bool             checked;   // prepared against the schema at build time

    // The string-keyed way in: builds the class, fills it from `params` (the
    // typing thrown away, so Failure::UnknownField and BadField stand in for
    // the compiler) and runs it.
    TextResult (*run)(Database& db, const Fields& params);

    // The Home of a `connection: per_thread` database, or null.
    Home& (*home)();
};

enum class ColType : uint8_t { Int, Real, String, Bool, Bytes };

struct ColumnDesc
{
    const char* name;
    ColType     type;
};

struct TableDesc
{
    const char*       name;
    const ColumnDesc* columns;
    uint16_t          column_count;
};

// `ensure column t.c "decl"`: added only when PRAGMA table_info lacks it.
struct EnsureColumnDesc
{
    const char* table;
    const char* column;
    const char* decl;
};

struct MigrationDesc
{
    int64_t                 version;
    const char*             sql;
    const EnsureColumnDesc* ensures;        // run before sql
    uint16_t                ensure_count;
};

struct FunctionDesc
{
    const char* name;
    int         nargs;    // -1 for any number
};

// What a Database block compiled to.
struct DatabaseDesc
{
    const char*          id;
    const MigrationDesc* migrations;      // ascending by version
    uint16_t             migration_count;
    const char*          versions_table;  // null: PRAGMA user_version
    const TableDesc*     tables;          // the described ones; a migrated table is not here
    uint16_t             table_count;
    const FunctionDesc*  functions;
    uint16_t             function_count;
    const char* const*   collations;
    uint16_t             collation_count;
    // With versions_table: the app's own table, the version its MAX(column),
    // a bump replacing its rows with one. Null: DIL's (id = 1, version) table.
    const char*          versions_column;
    // What an empty file (no table of its own) runs instead of the
    // migrations up to baseline->version. Null: none.
    const MigrationDesc* baseline;
};

//-----------------------------------------------------------------------------
// A Database
//-----------------------------------------------------------------------------

// Runs the migrations `db` has not had, in order, each in a transaction of its
// own with foreign keys off around it (a table rebuild would otherwise cascade
// deletes) and the version bumped inside it. A migration that leaves the
// database with a foreign-key violation it did not have before is rolled back.
// Cannot be called inside a transaction: PRAGMA foreign_keys does nothing there.
// An empty file at version 0 runs the Baseline, when there is one, in place of
// the migrations it stands for.
Outcome migrate(Database& db, const DatabaseDesc& d);

// Compares the described tables with the database's own by SQLite's affinity,
// and checks that the functions and collations the Database names were
// registered. Every difference is in `problems`.
CheckResult check_schema(Database& db, const DatabaseDesc& d);

//-----------------------------------------------------------------------------
// The registry: the same query, made by its id
//-----------------------------------------------------------------------------

// The generated .cpp registers its file's blocks at start-up: a pointer per
// block.
void register_queries(const QueryDesc* const* descs, size_t n);

// Null when no .qry declared that id.
const QueryDesc* find_query(const char* id);

// Builds the query, fills it from `params` and runs it.
TextResult run(Database& db, const char* id, const Fields& params);

// The same on this thread's connection, for a query of a `connection: per_thread`
// database. Failure::NotOpen when the database is not per_thread or not open.
TextResult run(const char* id, const Fields& params);

// The same on the worker of `db`'s file (it opens its own connection to it),
// `done` called on the frame thread -- or from pump() -- with what came back;
// an unknown id is Failure::NoQuery, a `:memory:` database NotOpen.
// (dil_sql_qry_async.cpp.)
Handle run_async(Database& db, const char* id, const Fields& params,
                 std::function<void(const TextResult&)> done);

// ...and on a `connection: per_thread` database's worker.
Handle run_async(const char* id, const Fields& params, std::function<void(const TextResult&)> done);

} // namespace qry
} // namespace sql
} // namespace dil
