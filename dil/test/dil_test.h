#pragma once

// DIL Test, the core: test registration, assertions, data rows, fixtures,
// benchmarks and the log checks, for C++ tests of DIL and of DIL apps. See
// A test program links dil_test and dil_test_main (CMake's
// dil_add_test() does both); a release app links none of it.
//
//     #include "dil/test/dil_test.h"
//
//     DIL_TEST(Json, parses_int64)
//     {
//         auto v = dil::json::parse("9007199254740993");
//         VERIFY(v.is_int());
//         COMPARE(v.as_int64(), 9007199254740993LL);   // fails the test and stops it
//         EXPECT_COMPARE(v.dump(), "9007199254740993"); // fails the test, carries on
//     }
//
//     struct DbTest : dil::test::Fixture {
//         void init() override    { ... }   // before each test
//         void cleanup() override { ... }   // after each, even a failed one
//         static void initSuite()  { ... }  // once, before the first (optional)
//     };
//     DIL_TEST_F(DbTest, inserts) { ... }
//
//     struct NumberRow { const char* tag; double in; const char* want; };
//     DIL_TEST_ROWS(Format, number, NumberRow,
//                   { "zero", 0, "0" }, { "neg", -1.5, "-1.5" })
//     {
//         COMPARE(format(row.in), row.want);   // `row` is the current one
//     }
//
//     DIL_BENCH(Layout, thousand_rows)
//     {
//         DIL_BENCH_LOOP { layout(); }   // repeated until the timing is stable
//     }
//
// The assertions end the test with `return`, as GoogleTest's do,
// so the stopping ones (VERIFY, COMPARE, ...) belong in a function returning
// void; the EXPECT_ ones can go anywhere. A helper that checks can be followed
// by `if (dil::test::failed()) return;`.
//
// Each check has a DIL_-prefixed name (DIL_VERIFY, DIL_COMPARE, ...) and,
// unless DIL_TEST_PREFIXED_ONLY is defined, the short one. compat/qtest.h and
// compat/gtest.h add the converter's and GoogleTest's names on top.
//
// Printing a value on a failure goes through dil::test::show(v). It knows the
// scalars, strings, pointers, enums, optionals, pairs, tuples, containers,
// dil::Color and dil::Rect, and anything with a dump() or to_string() member.
// For a type of an app's own, write `std::string dil_show(const T&)` in that
// type's namespace; show() finds it by argument-dependent lookup.
//
// Checks run on the thread that runs the tests. Log lines (dil::log) may come
// from any thread.

#include "dil/runtime/dil_log.h"

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <functional>
#include <limits>
#include <optional>
#include <string>
#include <string_view>
#include <tuple>
#include <type_traits>
#include <utility>
#include <vector>

#define DIL_TEST_VERSION_STR "1.0"

namespace dil {
namespace test {

//-----------------------------------------------------------------------------
// show(): a value as text, for failure messages
//-----------------------------------------------------------------------------

std::string quote(std::string_view s);          // "..." with C escapes
std::string show_double(double d);              // the shortest text that reads back the same
std::string show_float(float f);

namespace detail {

template <typename...>
using void_t = void;

template <typename T, typename = void>
struct has_dil_show : std::false_type {};
template <typename T>
struct has_dil_show<T, void_t<decltype(dil_show(std::declval<const T&>()))>> : std::true_type {};

template <typename T, typename = void>
struct has_dump : std::false_type {};
template <typename T>
struct has_dump<T, void_t<decltype(std::string(std::declval<const T&>().dump()))>> : std::true_type {};

template <typename T, typename = void>
struct has_to_string : std::false_type {};
template <typename T>
struct has_to_string<T, void_t<decltype(std::string(std::declval<const T&>().to_string()))>> : std::true_type {};

// dil::Rect's shape: x, y, w, h.
template <typename T, typename = void>
struct is_rect_like : std::false_type {};
template <typename T>
struct is_rect_like<T, void_t<decltype(std::declval<const T&>().x), decltype(std::declval<const T&>().y),
                              decltype(std::declval<const T&>().w), decltype(std::declval<const T&>().h)>>
    : std::true_type {};

// dil::Color's shape: a packed ABGR `v` and a static rgba().
template <typename T, typename = void>
struct is_color_like : std::false_type {};
template <typename T>
struct is_color_like<T, void_t<decltype(T::rgba(0, 0, 0, 0)), decltype(std::declval<const T&>().u32())>>
    : std::true_type {};

template <typename T, typename = void>
struct is_range : std::false_type {};
template <typename T>
struct is_range<T, void_t<decltype(std::begin(std::declval<const T&>())),
                          decltype(std::end(std::declval<const T&>()))>> : std::true_type {};

template <typename T>
struct is_optional : std::false_type {};
template <typename T>
struct is_optional<std::optional<T>> : std::true_type {};

template <typename T>
struct is_pair : std::false_type {};
template <typename A, typename B>
struct is_pair<std::pair<A, B>> : std::true_type {};

template <typename T>
struct is_tuple : std::false_type {};
template <typename... A>
struct is_tuple<std::tuple<A...>> : std::true_type {};

template <typename T>
constexpr bool is_char_ptr_v =
    std::is_same_v<std::decay_t<T>, const char*> || std::is_same_v<std::decay_t<T>, char*>;

template <typename T>
constexpr bool is_stringish_v = is_char_ptr_v<T> || std::is_same_v<std::decay_t<T>, std::string> ||
                                std::is_same_v<std::decay_t<T>, std::string_view>;

inline std::string_view as_view(const char* s) { return s ? std::string_view(s) : std::string_view(); }
inline std::string_view as_view(const std::string& s) { return s; }
inline std::string_view as_view(std::string_view s) { return s; }

std::string show_color(uint32_t abgr);
std::string show_rect(double x, double y, double w, double h);
std::string show_pointer(const void* p);

} // namespace detail

template <typename T>
std::string show(const T& v);

namespace detail {
template <typename Tuple, size_t... I>
std::string show_tuple(const Tuple& t, std::index_sequence<I...>)
{
    std::string out = "(";
    ((out += (I ? ", " : "") + show(std::get<I>(t))), ...);
    return out + ")";
}
} // namespace detail

template <typename T>
std::string show(const T& v)
{
    using D = std::decay_t<T>;
    if constexpr (detail::is_stringish_v<D>)
    {
        if constexpr (detail::is_char_ptr_v<D>)
            if (!v)
                return "nullptr";
        return quote(detail::as_view(v));
    }
    else if constexpr (std::is_same_v<D, bool>)
        return v ? "true" : "false";
    else if constexpr (std::is_same_v<D, char>)
    {
        const std::string q = quote(std::string_view(&v, 1));
        return "'" + q.substr(1, q.size() - 2) + "'";
    }
    else if constexpr (std::is_same_v<D, std::nullptr_t>)
        return "nullptr";
    else if constexpr (std::is_same_v<D, float>)
        return show_float(v);
    else if constexpr (std::is_floating_point_v<D>)
        return show_double((double)v);
    else if constexpr (std::is_integral_v<D>)
        return std::to_string(v);
    else if constexpr (detail::has_dil_show<D>::value)
        return dil_show(v);
    else if constexpr (std::is_enum_v<D>)
        return std::to_string((long long)v);
    else if constexpr (std::is_pointer_v<D>)
        return detail::show_pointer((const void*)v);
    else if constexpr (detail::is_optional<D>::value)
        return v ? show(*v) : std::string("nullopt");
    else if constexpr (detail::is_pair<D>::value)
        return "(" + show(v.first) + ", " + show(v.second) + ")";
    else if constexpr (detail::is_tuple<D>::value)
        return detail::show_tuple(v, std::make_index_sequence<std::tuple_size_v<D>>());
    else if constexpr (detail::is_color_like<D>::value)
        return detail::show_color(v.u32());
    else if constexpr (detail::is_rect_like<D>::value)
        return detail::show_rect(v.x, v.y, v.w, v.h);
    else if constexpr (detail::has_dump<D>::value)
        return std::string(v.dump());
    else if constexpr (detail::has_to_string<D>::value)
        return std::string(v.to_string());
    else if constexpr (detail::is_range<D>::value)
    {
        std::string out = "[";
        size_t      n = 0;
        for (const auto& e : v)
        {
            if (n == 64)
            {
                out += ", ...";
                break;
            }
            out += (n++ ? ", " : "") + show(e);
        }
        return out + "]";
    }
    else
        return "<no dil_show() for this type>";
}

//-----------------------------------------------------------------------------
// equal(): what COMPARE compares with
//-----------------------------------------------------------------------------

// Floating point compares fuzzily: relative to the
// smaller of the two at the type's precision (12 digits for double, 5 for
// float), NaN equals NaN, and a zero equals anything within 1e-12 (1e-5).
bool fuzzy_equal(double a, double b);
bool fuzzy_equal(float a, float b);

template <typename A, typename B>
bool equal(const A& a, const B& b);

namespace detail {
template <typename A, typename B>
bool equal_ints(A a, B b)
{
    if constexpr (std::is_signed_v<A> == std::is_signed_v<B>)
        return a == b;
    else if constexpr (std::is_signed_v<A>)
        return a >= 0 && (std::make_unsigned_t<A>)a == b;
    else
        return b >= 0 && a == (std::make_unsigned_t<B>)b;
}
} // namespace detail

template <typename A, typename B>
bool equal(const A& a, const B& b)
{
    using DA = std::decay_t<A>;
    using DB = std::decay_t<B>;
    if constexpr (detail::is_stringish_v<DA> && detail::is_stringish_v<DB>)
    {
        if constexpr (detail::is_char_ptr_v<DA> && detail::is_char_ptr_v<DB>)
            if (!a || !b)
                return a == b;
        return detail::as_view(a) == detail::as_view(b);
    }
    else if constexpr (std::is_same_v<DA, float> && std::is_same_v<DB, float>)
        return fuzzy_equal(a, b);
    else if constexpr (std::is_arithmetic_v<DA> && std::is_arithmetic_v<DB> &&
                       (std::is_floating_point_v<DA> || std::is_floating_point_v<DB>))
        return fuzzy_equal((double)a, (double)b);
    else if constexpr (std::is_integral_v<DA> && std::is_integral_v<DB> && !std::is_same_v<DA, bool> &&
                       !std::is_same_v<DB, bool>)
        return detail::equal_ints(a, b);
    else if constexpr (detail::is_range<DA>::value && detail::is_range<DB>::value &&
                       !detail::is_stringish_v<DA> && !detail::is_stringish_v<DB>)
    {
        auto ia = std::begin(a), ea = std::end(a);
        auto ib = std::begin(b), eb = std::end(b);
        for (; ia != ea && ib != eb; ++ia, ++ib)
            if (!equal(*ia, *ib))
                return false;
        return ia == ea && ib == eb;
    }
    else
        return a == b;
}

//-----------------------------------------------------------------------------
// What the checks report to
//-----------------------------------------------------------------------------

// Runs the tests the command line selects and returns the number that failed
// (at most 127). dil_test_main.cpp's main() is just this; a program with a
// main() of its own calls it. -help lists the options.
int run(int argc, char** argv);

// true once the running test has failed.
bool failed();

// -update-goldens was given: dil_test_grab.h's Bitmap::matches() writes the
// grab as the golden instead of comparing against it.
bool update_goldens();

// -layout-check was given, or DIL_LAYOUT_CHECK=1 is set: a Screen<T> turns on
// dil::set_layout_check() and fails the test on whatever it finds. Asked by
// the Screen rather than set here, so a suite with no screen links no layout.
bool layout_check_requested();

// Names the data row the checks that follow are in, for tests that loop over
// their rows themselves (ported suites); a DIL_TEST_ROWS row is named for you.
void set_row(const std::string& tag);

// Makes a warning or error logged by the running suite fail its test (
// fail-on-warning). Per suite; DIL_FAIL_ON_WARNING(Suite) turns it on
// from the start.
void fail_on_warning(bool on = true);

namespace detail {

struct Loc
{
    const char* file;
    int         line;
};

// Each check calls one of these; the return value says whether the test may
// go on (false: stop it now).
bool verify(bool ok, const char* text, const char* msg, Loc at);
bool verify_msg(bool ok, const char* text, const std::string& msg, Loc at);
bool compared(bool ok, const char* actual_text, const char* expected_text, const std::string& actual,
              const std::string& expected, Loc at);
bool ordered(bool ok, const char* op_words, const char* actual_text, const char* expected_text,
             const std::string& actual, const std::string& expected, Loc at);
bool compared_near(bool ok, const char* actual_text, const char* expected_text, const std::string& actual,
          const std::string& expected, const std::string& eps, Loc at);
void fail(const std::string& msg, Loc at);
void note(const std::string& text, Loc at);   // an INFO line in the current test
void skip(const std::string& why, Loc at);
void expect_fail(const std::string& row, const std::string& why, bool abort, Loc at);
void expect_log(LogLevel level, const std::string& pattern, bool regex, Loc at);

// Whether a check needs its values printed: false when it passed and nothing
// waits on it (EXPECT_FAIL, -v2), which spares show() on the passing path.
bool quiet_pass();

template <typename A, typename B>
bool compare(const A& a, const B& b, const char* ta, const char* tb, Loc at)
{
    const bool ok = equal(a, b);
    if (ok && quiet_pass())
        return true;
    return compared(ok, ta, tb, show(a), show(b), at);
}

template <typename A, typename B>
bool compare_near(const A& a, const B& b, double eps, const char* ta, const char* tb, Loc at)
{
    const bool ok = std::fabs((double)a - (double)b) <= eps;
    if (ok && quiet_pass())
        return true;
    return compared_near(ok, ta, tb, show(a), show(b), show_double(eps), at);
}

enum class Op
{
    Lt,
    Le,
    Gt,
    Ge,
    Ne,
};

template <typename A, typename B>
bool compare_op(Op op, const A& a, const B& b, const char* ta, const char* tb, Loc at)
{
    bool        ok = false;
    const char* words = "";
    switch (op)
    {
    case Op::Lt: ok = a < b; words = "less than"; break;
    case Op::Le: ok = a <= b; words = "less than or equal to"; break;
    case Op::Gt: ok = a > b; words = "greater than"; break;
    case Op::Ge: ok = a >= b; words = "greater than or equal to"; break;
    case Op::Ne: ok = !equal(a, b); words = "different from"; break;
    }
    if (ok && quiet_pass())
        return true;
    return ordered(ok, words, ta, tb, show(a), show(b), at);
}

//-----------------------------------------------------------------------------
// Registration
//-----------------------------------------------------------------------------

struct Test
{
    std::string suite;
    std::string name;
    const char* file = "";
    int         line = 0;
    bool        bench = false;
    // One entry per data row; a test without rows has one untagged.
    std::vector<std::string>          tags;
    std::function<void(size_t row)>  run;
};

struct SuiteHooks
{
    void (*init_suite)() = nullptr;
    void (*cleanup_suite)() = nullptr;
    void (*init)() = nullptr;
    void (*cleanup)() = nullptr;
    bool fail_on_warning = false;
};

void        add(Test t);
SuiteHooks& hooks(const std::string& suite);
std::string suite_from_file(const char* file);   // "path/tst_x.cpp" -> "tst_x"

struct Registrar
{
    explicit Registrar(Test t) { add(std::move(t)); }
};

struct HooksRegistrar
{
    HooksRegistrar(const std::string& suite, void (*init_suite)(), void (*cleanup_suite)(), void (*init)(),
                   void (*cleanup)())
    {
        SuiteHooks& h = hooks(suite);
        h.init_suite = init_suite;
        h.cleanup_suite = cleanup_suite;
        h.init = init;
        h.cleanup = cleanup;
    }
};

struct FailOnWarningRegistrar
{
    explicit FailOnWarningRegistrar(const std::string& suite) { hooks(suite).fail_on_warning = true; }
};

inline Test plain_test(std::string suite, const char* name, const char* file, int line, void (*fn)(),
                       bool bench = false)
{
    Test t;
    t.suite = std::move(suite);
    t.name = name;
    t.file = file;
    t.line = line;
    t.bench = bench;
    t.tags.emplace_back();
    t.run = [fn](size_t) { fn(); };
    return t;
}

template <typename Row>
Test rows_test(const char* suite, const char* name, const char* file, int line, std::vector<Row> rows,
               void (*fn)(const Row&))
{
    Test t;
    t.suite = suite;
    t.name = name;
    t.file = file;
    t.line = line;
    for (const Row& r : rows)
        t.tags.emplace_back(std::string(as_view(r.tag)));
    t.run = [rows = std::move(rows), fn](size_t i) { fn(rows[i]); };
    return t;
}

} // namespace detail

//-----------------------------------------------------------------------------
// Fixtures
//-----------------------------------------------------------------------------

// A fresh one is made for each test (and each row): init(), the body,
// cleanup(). The suite is the fixture's name; initSuite() and cleanupSuite(),
// if the fixture declares its own, run once around all of its tests.
struct Fixture
{
    virtual ~Fixture() = default;
    virtual void init() {}
    virtual void cleanup() {}
    static void initSuite() {}
    static void cleanupSuite() {}
};

namespace detail {

void run_fixture(Fixture& f, const std::function<void()>& body);

template <typename T, typename F>
Test fixture_test(const char* suite, const char* name, const char* file, int line)
{
    static_assert(std::is_base_of_v<Fixture, F>, "DIL_TEST_F's fixture must derive from dil::test::Fixture");
    SuiteHooks& h = hooks(suite);
    if (&F::initSuite != &Fixture::initSuite)
        h.init_suite = &F::initSuite;
    if (&F::cleanupSuite != &Fixture::cleanupSuite)
        h.cleanup_suite = &F::cleanupSuite;
    Test t;
    t.suite = suite;
    t.name = name;
    t.file = file;
    t.line = line;
    t.tags.emplace_back();
    t.run = [](size_t) {
        T f;
        run_fixture(f, [&f] { f.dil_test_body(); });
    };
    return t;
}

//-----------------------------------------------------------------------------
// Benchmarks
//-----------------------------------------------------------------------------

// DIL_BENCH_LOOP's state: first grows the iteration count until one sample
// takes long enough to time (-minimumtotal, 20 ms by default), then takes
// -median samples (5) and reports the median time per iteration.
class BenchLoop
{
public:
    BenchLoop(Loc at);
    ~BenchLoop();
    bool next();

private:
    void finish_sample();

    Loc                 at_;
    long long           per_sample_ = 1;
    long long           left_ = 0;
    bool                calibrating_ = true;
    bool                done_ = false;
    int                 samples_wanted_ = 5;
    double              min_total_ns_ = 0;
    double              started_ns_ = 0;
    std::vector<double> ns_per_iter_;
};

} // namespace detail
} // namespace test
} // namespace dil

//-----------------------------------------------------------------------------
// Macros
//-----------------------------------------------------------------------------

#define DIL_TEST_CAT2_(a, b) a##b
#define DIL_TEST_CAT_(a, b) DIL_TEST_CAT2_(a, b)
#define DIL_TEST_LOC_ ::dil::test::detail::Loc{ __FILE__, __LINE__ }
#define DIL_TEST_UNIQUE_(base) DIL_TEST_CAT_(base, __LINE__)

#define DIL_TEST(suite, name)                                                                     \
    static void dil_test_##suite##__##name();                                                     \
    static ::dil::test::detail::Registrar DIL_TEST_UNIQUE_(dil_test_reg_##suite##__##name)(       \
        ::dil::test::detail::plain_test(#suite, #name, __FILE__, __LINE__, &dil_test_##suite##__##name)); \
    static void dil_test_##suite##__##name()

#define DIL_BENCH(suite, name)                                                                    \
    static void dil_test_##suite##__##name();                                                     \
    static ::dil::test::detail::Registrar DIL_TEST_UNIQUE_(dil_test_reg_##suite##__##name)(       \
        ::dil::test::detail::plain_test(#suite, #name, __FILE__, __LINE__, &dil_test_##suite##__##name, true)); \
    static void dil_test_##suite##__##name()

#define DIL_TEST_F(fixture, name)                                                                 \
    struct fixture##__##name##_DilTest : fixture                                                  \
    {                                                                                             \
        void dil_test_body();                                                                     \
    };                                                                                            \
    static ::dil::test::detail::Registrar DIL_TEST_UNIQUE_(dil_test_reg_##fixture##__##name)(     \
        ::dil::test::detail::fixture_test<fixture##__##name##_DilTest, fixture>(#fixture, #name,  \
                                                                                 __FILE__, __LINE__)); \
    void fixture##__##name##_DilTest::dil_test_body()

// The rows follow the row type, each a braced initialiser of it. The row type
// needs a `tag` member (a const char* or std::string) naming the row.
#define DIL_TEST_ROWS(suite, name, RowType, ...)                                                  \
    static void dil_test_##suite##__##name(const RowType& row);                                   \
    static ::dil::test::detail::Registrar DIL_TEST_UNIQUE_(dil_test_reg_##suite##__##name)(       \
        ::dil::test::detail::rows_test<RowType>(#suite, #name, __FILE__, __LINE__,                \
                                                std::vector<RowType>{ __VA_ARGS__ },              \
                                                &dil_test_##suite##__##name));                    \
    static void dil_test_##suite##__##name(const RowType& row)

// Hooks for a suite of plain DIL_TESTs (a fixture has its own).
#define DIL_TEST_SUITE_HOOKS(suite, init_suite, cleanup_suite, init, cleanup)                     \
    static ::dil::test::detail::HooksRegistrar DIL_TEST_UNIQUE_(dil_test_hooks_##suite)(          \
        #suite, init_suite, cleanup_suite, init, cleanup)

#define DIL_FAIL_ON_WARNING(suite)                                                                \
    static ::dil::test::detail::FailOnWarningRegistrar DIL_TEST_UNIQUE_(dil_test_fow_##suite)(#suite)

#define DIL_BENCH_LOOP                                                                            \
    for (::dil::test::detail::BenchLoop dil_bench_loop_(DIL_TEST_LOC_); dil_bench_loop_.next();)

// -- the checks ---------------------------------------------------------------

#define DIL_VERIFY(cond)                                                                          \
    do                                                                                            \
    {                                                                                             \
        if (!::dil::test::detail::verify(static_cast<bool>(cond), #cond, nullptr, DIL_TEST_LOC_)) \
            return;                                                                               \
    } while (0)

#define DIL_VERIFY2(cond, msg)                                                                    \
    do                                                                                            \
    {                                                                                             \
        if (!::dil::test::detail::verify_msg(static_cast<bool>(cond), #cond, (msg), DIL_TEST_LOC_)) \
            return;                                                                               \
    } while (0)

#define DIL_COMPARE(actual, expected)                                                             \
    do                                                                                            \
    {                                                                                             \
        if (!::dil::test::detail::compare((actual), (expected), #actual, #expected, DIL_TEST_LOC_)) \
            return;                                                                               \
    } while (0)

#define DIL_COMPARE_NEAR(actual, expected, eps)                                                   \
    do                                                                                            \
    {                                                                                             \
        if (!::dil::test::detail::compare_near((actual), (expected), (eps), #actual, #expected,   \
                                               DIL_TEST_LOC_))                                    \
            return;                                                                               \
    } while (0)

#define DIL_COMPARE_OP_(op, actual, expected)                                                     \
    do                                                                                            \
    {                                                                                             \
        if (!::dil::test::detail::compare_op(::dil::test::detail::Op::op, (actual), (expected),   \
                                             #actual, #expected, DIL_TEST_LOC_))                  \
            return;                                                                               \
    } while (0)
#define DIL_COMPARE_LT(a, b) DIL_COMPARE_OP_(Lt, a, b)
#define DIL_COMPARE_LE(a, b) DIL_COMPARE_OP_(Le, a, b)
#define DIL_COMPARE_GT(a, b) DIL_COMPARE_OP_(Gt, a, b)
#define DIL_COMPARE_GE(a, b) DIL_COMPARE_OP_(Ge, a, b)
#define DIL_COMPARE_NE(a, b) DIL_COMPARE_OP_(Ne, a, b)

// The EXPECT_ forms report and carry on.
#define DIL_EXPECT(cond) (void)::dil::test::detail::verify(static_cast<bool>(cond), #cond, nullptr, DIL_TEST_LOC_)
#define DIL_EXPECT2(cond, msg)                                                                    \
    (void)::dil::test::detail::verify_msg(static_cast<bool>(cond), #cond, (msg), DIL_TEST_LOC_)
#define DIL_EXPECT_COMPARE(actual, expected)                                                      \
    (void)::dil::test::detail::compare((actual), (expected), #actual, #expected, DIL_TEST_LOC_)
#define DIL_EXPECT_NEAR(actual, expected, eps)                                                    \
    (void)::dil::test::detail::compare_near((actual), (expected), (eps), #actual, #expected, DIL_TEST_LOC_)
#define DIL_EXPECT_OP_(op, a, b)                                                                  \
    (void)::dil::test::detail::compare_op(::dil::test::detail::Op::op, (a), (b), #a, #b, DIL_TEST_LOC_)
#define DIL_EXPECT_LT(a, b) DIL_EXPECT_OP_(Lt, a, b)
#define DIL_EXPECT_LE(a, b) DIL_EXPECT_OP_(Le, a, b)
#define DIL_EXPECT_GT(a, b) DIL_EXPECT_OP_(Gt, a, b)
#define DIL_EXPECT_GE(a, b) DIL_EXPECT_OP_(Ge, a, b)
#define DIL_EXPECT_NE(a, b) DIL_EXPECT_OP_(Ne, a, b)

// TRY_: keep the loop turning (dil_test_loop.h) until the condition holds or
// the time is up, then check it once more as the plain form does.
#define DIL_TRY_VERIFY_TIMEOUT(cond, ms)                                                          \
    do                                                                                            \
    {                                                                                             \
        ::dil::test::wait_until([&] { return static_cast<bool>(cond); }, (ms));                   \
        DIL_VERIFY(cond);                                                                         \
    } while (0)
#define DIL_TRY_VERIFY(cond) DIL_TRY_VERIFY_TIMEOUT(cond, 5000)
#define DIL_TRY_COMPARE_TIMEOUT(actual, expected, ms)                                             \
    do                                                                                            \
    {                                                                                             \
        ::dil::test::wait_until([&] { return ::dil::test::equal((actual), (expected)); }, (ms));  \
        DIL_COMPARE(actual, expected);                                                            \
    } while (0)
#define DIL_TRY_COMPARE(actual, expected) DIL_TRY_COMPARE_TIMEOUT(actual, expected, 5000)

// The next check is a known failure in row `row` ("" for every row): XFAIL
// when it fails, and an XPASS -- a failure -- when it passes. The test goes on.
#define DIL_EXPECT_FAIL(row, why) ::dil::test::detail::expect_fail((row), (why), false, DIL_TEST_LOC_)

#define DIL_SKIP(why)                                                                             \
    do                                                                                            \
    {                                                                                             \
        ::dil::test::detail::skip((why), DIL_TEST_LOC_);                                          \
        return;                                                                                   \
    } while (0)

#define DIL_FAIL(msg)                                                                             \
    do                                                                                            \
    {                                                                                             \
        ::dil::test::detail::fail((msg), DIL_TEST_LOC_);                                          \
        return;                                                                                   \
    } while (0)

// The test fails unless a line at `level` (Debug, Info, Warning, Error) whose
// text matches the regular expression (anywhere in it) is logged before it
// ends. The line matched is swallowed, not printed.
#define DIL_EXPECT_LOG(level, pattern)                                                            \
    ::dil::test::detail::expect_log(::dil::LogLevel::level, (pattern), true, DIL_TEST_LOC_)
// ...the same with the whole text given exactly (ignore message).
#define DIL_EXPECT_LOG_TEXT(level, text)                                                          \
    ::dil::test::detail::expect_log(::dil::LogLevel::level, (text), false, DIL_TEST_LOC_)

#ifndef DIL_TEST_PREFIXED_ONLY
#define VERIFY DIL_VERIFY
#define VERIFY2 DIL_VERIFY2
#define COMPARE DIL_COMPARE
#define COMPARE_NEAR DIL_COMPARE_NEAR
#define COMPARE_LT DIL_COMPARE_LT
#define COMPARE_LE DIL_COMPARE_LE
#define COMPARE_GT DIL_COMPARE_GT
#define COMPARE_GE DIL_COMPARE_GE
#define COMPARE_NE DIL_COMPARE_NE
#define EXPECT DIL_EXPECT
#define EXPECT2 DIL_EXPECT2
#define EXPECT_COMPARE DIL_EXPECT_COMPARE
#define EXPECT_NEAR DIL_EXPECT_NEAR
#define EXPECT_LT DIL_EXPECT_LT
#define EXPECT_LE DIL_EXPECT_LE
#define EXPECT_GT DIL_EXPECT_GT
#define EXPECT_GE DIL_EXPECT_GE
#define EXPECT_NE DIL_EXPECT_NE
#define TRY_VERIFY DIL_TRY_VERIFY
#define TRY_VERIFY_TIMEOUT DIL_TRY_VERIFY_TIMEOUT
#define TRY_COMPARE DIL_TRY_COMPARE
#define TRY_COMPARE_TIMEOUT DIL_TRY_COMPARE_TIMEOUT
#define EXPECT_FAIL DIL_EXPECT_FAIL
#define SKIP DIL_SKIP
#define FAIL DIL_FAIL
#define EXPECT_LOG DIL_EXPECT_LOG
#define EXPECT_LOG_TEXT DIL_EXPECT_LOG_TEXT
#endif

// The loop the TRY_ checks turn.
#include "dil/test/dil_test_loop.h"
