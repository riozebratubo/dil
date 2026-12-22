// DIL Test's runner and the checks' reporting -- see dil_test.h. The output
// keeps the usual plain-text layout (PASS/FAIL!/SKIP/XFAIL/XPASS/QWARN lines,
// "Loc: [file(line)]", "Totals:"), so both sets of eyes read it; JUnit XML,
// TAP and JSON are written beside it for machines.

#include "dil/test/dil_test.h"

#include "dil/runtime/dil_log.h"

#include <algorithm>
#include <chrono>
#include <csignal>
#include <cstdarg>
#include <cstdlib>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <regex>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

#if defined(__cpp_exceptions) || defined(_CPPUNWIND)
#define DIL_TEST_EXCEPTIONS 1
#include <exception>
#else
#define DIL_TEST_EXCEPTIONS 0
#endif

namespace dil {
namespace test {

//=============================================================================
// show() and equal() helpers
//=============================================================================

std::string quote(std::string_view s)
{
    std::string out = "\"";
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20 || c == 0x7F)
            {
                char buf[8];
                snprintf(buf, sizeof buf, "\\x%02X", c);
                out += buf;
            }
            else
                out += (char)c;   // UTF-8 passes through
        }
    }
    return out + "\"";
}

std::string show_double(double d)
{
    if (std::isnan(d))
        return "nan";
    if (std::isinf(d))
        return d < 0 ? "-inf" : "inf";
    char buf[40];
    for (int prec = 6; prec <= 17; ++prec)
    {
        snprintf(buf, sizeof buf, "%.*g", prec, d);
        if (strtod(buf, nullptr) == d)
            break;
    }
    return buf;
}

std::string show_float(float f)
{
    if (std::isnan(f))
        return "nan";
    if (std::isinf(f))
        return f < 0 ? "-inf" : "inf";
    char buf[40];
    for (int prec = 6; prec <= 9; ++prec)
    {
        snprintf(buf, sizeof buf, "%.*g", prec, (double)f);
        if (strtof(buf, nullptr) == f)
            break;
    }
    return buf;
}

namespace detail {

std::string show_color(uint32_t abgr)
{
    // Stored ABGR (dil::Color::rgba); written the way DIL spells a
    // colour, #AARRGGBB.
    char buf[16];
    snprintf(buf, sizeof buf, "#%02X%02X%02X%02X", (abgr >> 24) & 0xFF, abgr & 0xFF, (abgr >> 8) & 0xFF,
             (abgr >> 16) & 0xFF);
    return buf;
}

std::string show_rect(double x, double y, double w, double h)
{
    return "Rect(" + show_double(x) + ", " + show_double(y) + " " + show_double(w) + "x" + show_double(h) + ")";
}

std::string show_pointer(const void* p)
{
    if (!p)
        return "nullptr";
    char buf[32];
    snprintf(buf, sizeof buf, "%p", p);
    return buf;
}

} // namespace detail

bool fuzzy_equal(double a, double b)
{
    if (std::isnan(a) || std::isnan(b))
        return std::isnan(a) && std::isnan(b);
    if (a == b)
        return true;
    if (std::isinf(a) || std::isinf(b))
        return false;
    if (a == 0.0 || b == 0.0)
        return std::fabs(a + b) <= 1e-12;
    return std::fabs(a - b) * 1e12 <= std::fmin(std::fabs(a), std::fabs(b));
}

bool fuzzy_equal(float a, float b)
{
    if (std::isnan(a) || std::isnan(b))
        return std::isnan(a) && std::isnan(b);
    if (a == b)
        return true;
    if (std::isinf(a) || std::isinf(b))
        return false;
    if (a == 0.0f || b == 0.0f)
        return std::fabs(a + b) <= 1e-5f;
    return std::fabs(a - b) * 100000.0f <= std::fmin(std::fabs(a), std::fabs(b));
}

//=============================================================================
// The run's state
//=============================================================================

namespace {

using Clock = std::chrono::steady_clock;

enum class Outcome
{
    Pass,
    Fail,
    Skip,
};

struct Message
{
    enum Kind
    {
        Fail,
        XFail,
        XPass,
        Skip,
        Log,
        Info,
    };
    Kind        kind;
    std::string text;
    std::string file;
    int         line = 0;
};

struct Result
{
    std::string          suite;
    std::string          name;
    std::string          tag;
    std::string          file;
    int                  line = 0;
    Outcome              outcome = Outcome::Pass;
    double               ms = 0;
    std::vector<Message> messages;
    bool                 bench = false;
    double               bench_ns = 0;     // per iteration, the median sample
    long long            bench_iters = 0;  // per sample
    int                  bench_samples = 0;
};

enum class Format
{
    Txt,
    JUnit,
    Tap,
    Json,
};

struct Output
{
    Format      format;
    std::string path;   // "-" is stdout
};

struct Options
{
    std::vector<std::string> include;
    std::vector<std::string> exclude;
    std::vector<Output>      outputs;
    bool                     list_functions = false;
    bool                     list_datatags = false;
    int                      verbosity = 0;   // -1 silent, 0 normal, 1, 2
    int                      repeat = 1;
    bool                     shuffle = false;
    unsigned                 seed = 0;
    bool                     seed_given = false;
    int                      max_warnings = 2000;
    long long                iterations = 0;   // 0: calibrate
    int                      median = 5;
    double                   minimum_total_ms = 20;
    bool                     update_goldens = false;
};

struct ExpectFail
{
    std::string row;
    std::string why;
    bool        abort = false;
    detail::Loc at{ "", 0 };
};

struct ExpectLog
{
    LogLevel    level;
    std::string pattern;
    bool        regex = false;
    std::regex  re;
    detail::Loc at{ "", 0 };
    bool        met = false;
};

struct State
{
    std::recursive_mutex lock;

    Options     opt;
    std::string program = "tests";

    // The txt output's destinations: stdout unless -o sent it elsewhere.
    std::vector<FILE*> txt;
    bool               stdout_txt = true;

    // What is running.
    Result*                 cur = nullptr;
    std::string             suite;
    std::string             fn;    // "name", "initTestCase", ...
    std::string             row;
    bool                    failed = false;
    bool                    skipped = false;
    bool                    fail_on_warning = false;
    std::optional<ExpectFail> xfail;
    std::vector<ExpectLog>  expect_logs;
    int                     warnings_printed = 0;
    bool                    warnings_capped = false;

    std::vector<Result> results;
    int                 passed = 0;
    int                 failed_count = 0;
    int                 skipped_count = 0;
    Clock::time_point   started;
};

State& st()
{
    static State s;
    return s;
}

std::vector<detail::Test>& registry()
{
    static std::vector<detail::Test> r;
    return r;
}

std::map<std::string, detail::SuiteHooks>& suite_hooks()
{
    static std::map<std::string, detail::SuiteHooks> h;
    return h;
}

const char* base_name(const char* path)
{
    const char* b = path;
    for (const char* p = path; *p; ++p)
        if (*p == '/' || *p == '\\')
            b = p + 1;
    return b;
}

std::string display_name()
{
    State& s = st();
    std::string n = s.suite + "::" + s.fn + "(";
    n += s.row;
    return n + ")";
}

void txt_write(const std::string& text)
{
    State& s = st();
    for (FILE* f : s.txt)
    {
        fwrite(text.data(), 1, text.size(), f);
        fflush(f);
    }
}

std::string loc_line(detail::Loc at)
{
    return "   Loc: [" + std::string(base_name(at.file)) + "(" + std::to_string(at.line) + ")]\n";
}

void record(Message::Kind kind, const std::string& text, detail::Loc at)
{
    State& s = st();
    if (s.cur)
        s.cur->messages.push_back({ kind, text, at.file ? at.file : "", at.line });
}

// A failure: printed at once (so a crash after it still shows it) and kept
// for the machine-readable outputs.
void report_failure(const std::string& text, detail::Loc at, const char* prefix = "FAIL!  : ")
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    s.failed = true;
    record(strcmp(prefix, "XPASS  : ") == 0 ? Message::XPass : Message::Fail, text, at);
    txt_write(prefix + display_name() + " " + text + "\n" + loc_line(at));
}

bool row_matches(const std::string& want)
{
    return want.empty() || want == st().row;
}

// The common tail of every check. `fail_text` is what a failure says;
// `xpass_text` what an unexpected pass says.
bool finish_check(bool ok, const std::string& fail_text, const std::string& pass_text, detail::Loc at)
{
    State& s = st();
    if (s.xfail && row_matches(s.xfail->row))
    {
        const ExpectFail xf = *s.xfail;
        s.xfail.reset();
        if (!ok)
        {
            std::lock_guard<std::recursive_mutex> hold(s.lock);
            record(Message::XFail, xf.why, at);
            if (s.opt.verbosity >= 0)
                txt_write("XFAIL  : " + display_name() + " " + xf.why + "\n" + loc_line(at));
            return !xf.abort;
        }
        report_failure(pass_text + " returned TRUE unexpectedly. (" + xf.why + ")", at, "XPASS  : ");
        return false;
    }
    if (!ok)
    {
        report_failure(fail_text, at);
        return false;
    }
    if (s.opt.verbosity >= 2)
    {
        std::lock_guard<std::recursive_mutex> hold(s.lock);
        txt_write("INFO   : " + display_name() + " " + pass_text + "\n" + loc_line(at));
    }
    return true;
}

// Align the colons of the two lines under a failed comparison.
std::string two_lines(const char* label_a, const std::string& expr_a, const std::string& value_a,
                      const char* label_b, const std::string& expr_b, const std::string& value_b)
{
    std::string a = std::string(label_a) + " (" + expr_a + ")";
    std::string b = std::string(label_b) + " (" + expr_b + ")";
    const size_t w = std::max(a.size(), b.size());
    a.resize(w, ' ');
    b.resize(w, ' ');
    return "\n   " + a + ": " + value_a + "\n   " + b + ": " + value_b;
}

} // namespace

bool failed()
{
    return st().failed;
}

bool update_goldens()
{
    return st().opt.update_goldens;
}

namespace {
bool g_layout_check = false;   // -layout-check, or DIL_LAYOUT_CHECK=1
}

bool layout_check_requested()
{
    return g_layout_check;
}

void set_row(const std::string& tag)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    s.row = tag;
}

void fail_on_warning(bool on)
{
    State& s = st();
    s.fail_on_warning = on;
    if (!s.suite.empty())
        suite_hooks()[s.suite].fail_on_warning = on;
}

//=============================================================================
// The checks
//=============================================================================

namespace detail {

bool quiet_pass()
{
    const State& s = st();
    return !s.xfail && s.opt.verbosity < 2;
}

bool verify(bool ok, const char* text, const char* msg, Loc at)
{
    if (ok && quiet_pass())
        return true;
    const std::string q = "'" + std::string(text) + "'";
    return finish_check(ok, q + " returned FALSE. (" + (msg ? msg : "") + ")", q, at);
}

bool verify_msg(bool ok, const char* text, const std::string& msg, Loc at)
{
    if (ok && quiet_pass())
        return true;
    const std::string q = "'" + std::string(text) + "'";
    return finish_check(ok, q + " returned FALSE. (" + msg + ")", q, at);
}

bool compared(bool ok, const char* ta, const char* tb, const std::string& a, const std::string& b, Loc at)
{
    return finish_check(ok, "Compared values are not the same" + two_lines("Actual  ", ta, a, "Expected", tb, b),
                        "COMPARE(" + std::string(ta) + ", " + tb + ")", at);
}

bool ordered(bool ok, const char* words, const char* ta, const char* tb, const std::string& a,
             const std::string& b, Loc at)
{
    return finish_check(ok,
                        "The computed value is expected to be " + std::string(words) +
                            " the baseline, but is not" + two_lines("Computed", ta, a, "Baseline", tb, b),
                        "COMPARE " + std::string(words) + " (" + ta + ", " + tb + ")", at);
}

bool compared_near(bool ok, const char* ta, const char* tb, const std::string& a, const std::string& b,
          const std::string& eps, Loc at)
{
    return finish_check(ok,
                        "Compared values differ by more than " + eps + two_lines("Actual  ", ta, a, "Expected", tb, b),
                        "COMPARE_NEAR(" + std::string(ta) + ", " + tb + ", " + eps + ")", at);
}

void fail(const std::string& msg, Loc at)
{
    report_failure(msg, at);
}

void note(const std::string& text, Loc at)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    record(Message::Info, text, at);
    if (s.opt.verbosity >= 0)
        txt_write("INFO   : " + display_name() + " " + text + "\n" + loc_line(at));
}

void skip(const std::string& why, Loc at)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    s.skipped = true;
    record(Message::Skip, why, at);
    if (s.opt.verbosity >= 0 && !s.failed)
        txt_write("SKIP   : " + display_name() + " " + why + "\n" + loc_line(at));
}

void expect_fail(const std::string& row, const std::string& why, bool abort, Loc at)
{
    ExpectFail xf;
    xf.row = row;
    xf.why = why;
    xf.abort = abort;
    xf.at = at;
    st().xfail = xf;
}

void expect_log(LogLevel level, const std::string& pattern, bool regex, Loc at)
{
    State& s = st();
    ExpectLog e;
    e.level = level;
    e.pattern = pattern;
    e.regex = regex;
    e.at = at;
    if (regex)
    {
#if DIL_TEST_EXCEPTIONS
        try
        {
            e.re = std::regex(pattern, std::regex::ECMAScript);
        }
        catch (const std::regex_error&)
        {
            report_failure("EXPECT_LOG's pattern is not a regular expression: " + quote(pattern), at);
            return;
        }
#else
        e.re = std::regex(pattern, std::regex::ECMAScript);
#endif
    }
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    s.expect_logs.push_back(std::move(e));
}

//=============================================================================
// Registration
//=============================================================================

void add(Test t)
{
    registry().push_back(std::move(t));
}

SuiteHooks& hooks(const std::string& suite)
{
    return suite_hooks()[suite];
}

std::string suite_from_file(const char* file)
{
    std::string b = base_name(file);
    const size_t dot = b.find('.');
    return dot == std::string::npos ? b : b.substr(0, dot);
}

void run_fixture(Fixture& f, const std::function<void()>& body)
{
    f.init();
    if (!st().failed && !st().skipped)
        body();
    f.cleanup();
}

//=============================================================================
// Benchmarks
//=============================================================================

namespace {
double now_ns()
{
    return (double)std::chrono::duration_cast<std::chrono::nanoseconds>(Clock::now().time_since_epoch()).count();
}

std::string with_commas(long long n)
{
    std::string d = std::to_string(n < 0 ? -n : n);
    std::string out;
    for (size_t i = 0; i < d.size(); ++i)
    {
        if (i && (d.size() - i) % 3 == 0)
            out += ',';
        out += d[i];
    }
    return n < 0 ? "-" + out : out;
}

std::string show_ns(double ns)
{
    char buf[48];
    if (ns >= 100)
        snprintf(buf, sizeof buf, "%.0f", ns);
    else if (ns >= 10)
        snprintf(buf, sizeof buf, "%.1f", ns);
    else
        snprintf(buf, sizeof buf, "%.3g", ns);
    return buf;
}
} // namespace

BenchLoop::BenchLoop(Loc at) : at_(at)
{
    const Options& o = st().opt;
    samples_wanted_ = o.median > 0 ? o.median : 1;
    min_total_ns_ = o.minimum_total_ms * 1e6;
    if (o.iterations > 0)
    {
        per_sample_ = o.iterations;
        calibrating_ = false;
    }
    left_ = per_sample_;
    started_ns_ = now_ns();
}

BenchLoop::~BenchLoop() = default;

bool BenchLoop::next()
{
    if (done_)
        return false;
    if (left_ > 0)
    {
        --left_;
        return true;
    }
    finish_sample();
    if (done_)
        return false;
    left_ = per_sample_ - 1;
    started_ns_ = now_ns();
    return true;
}

void BenchLoop::finish_sample()
{
    const double elapsed = now_ns() - started_ns_;
    if (calibrating_)
    {
        if (elapsed < min_total_ns_ && per_sample_ < 1000000000LL)
        {
            double grow = elapsed <= 0 ? 10.0 : (min_total_ns_ * 1.2) / elapsed;
            grow = std::min(std::max(grow, 2.0), 10.0);
            per_sample_ = (long long)((double)per_sample_ * grow);
            return;   // the samples start after this
        }
        calibrating_ = false;
    }
    ns_per_iter_.push_back(elapsed / (double)per_sample_);
    if ((int)ns_per_iter_.size() < samples_wanted_)
        return;

    done_ = true;
    std::vector<double> sorted = ns_per_iter_;
    std::sort(sorted.begin(), sorted.end());
    const double median = sorted[sorted.size() / 2];
    State&       s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    if (s.cur)
    {
        s.cur->bench = true;
        s.cur->bench_ns = median;
        s.cur->bench_iters = per_sample_;
        s.cur->bench_samples = (int)ns_per_iter_.size();
    }
    const std::string text = show_ns(median) + " ns per iteration (total: " +
                             with_commas((long long)(median * (double)per_sample_)) +
                             " ns, iterations: " + with_commas(per_sample_) + ", samples: " +
                             std::to_string(ns_per_iter_.size()) + ")";
    record(Message::Info, text, at_);
    if (s.opt.verbosity >= 0)
        txt_write("RESULT : " + display_name() + ":\n     " + text + "\n");
}

} // namespace detail

//=============================================================================
// The log hook: EXPECT_LOG, FailOnWarning and the QWARN lines
//=============================================================================

namespace {

const char* level_prefix(LogLevel l)
{
    switch (l)
    {
    case LogLevel::Debug: return "QDEBUG : ";
    case LogLevel::Info: return "QINFO  : ";
    case LogLevel::Warning: return "QWARN  : ";
    case LogLevel::Error: return "QCRITICAL: ";
    }
    return "QINFO  : ";
}

const char* level_word(LogLevel l)
{
    switch (l)
    {
    case LogLevel::Debug: return "a debug message";
    case LogLevel::Info: return "an info message";
    case LogLevel::Warning: return "a warning";
    case LogLevel::Error: return "an error";
    }
    return "a message";
}

bool on_log(LogLevel level, const char* tag, const char* text)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    const std::string t = text ? text : "";

    for (ExpectLog& e : s.expect_logs)
    {
        if (e.met || e.level != level)
            continue;
        const bool hit = e.regex ? std::regex_search(t, e.re) : t == e.pattern;
        if (hit)
        {
            e.met = true;
            return true;
        }
    }

    const std::string line = std::string(tag ? tag : "") + ": " + t;
    if (s.cur)
        s.cur->messages.push_back({ Message::Log, std::string(level_prefix(level)) + line, "", 0 });

    if (s.cur && s.fail_on_warning && level >= LogLevel::Warning)
    {
        report_failure("Received " + std::string(level_word(level)) + " that resulted in a failure:\n   " + line,
                       detail::Loc{ s.cur->file.c_str(), s.cur->line });
        return true;
    }

    if (s.opt.verbosity < 0)
        return true;
    if (s.opt.max_warnings > 0 && s.warnings_printed >= s.opt.max_warnings)
    {
        if (!s.warnings_capped)
        {
            s.warnings_capped = true;
            txt_write("QSYSTEM: " + (s.cur ? display_name() + " " : std::string()) +
                      "Maximum amount of warnings exceeded. Use -maxwarnings to override.\n");
        }
        return true;
    }
    ++s.warnings_printed;
    txt_write(level_prefix(level) + (s.cur ? display_name() + " " : std::string()) + line + "\n");
    return true;
}

//=============================================================================
// Running
//=============================================================================

bool glob(const char* p, const char* s)
{
    // '*' any run, '?' one character.
    const char* star = nullptr;
    const char* resume = nullptr;
    while (*s)
    {
        if (*p == '?' || (*p && *p == *s))
        {
            ++p;
            ++s;
        }
        else if (*p == '*')
        {
            star = p++;
            resume = s;
        }
        else if (star)
        {
            p = star + 1;
            s = ++resume;
        }
        else
            return false;
    }
    while (*p == '*')
        ++p;
    return !*p;
}

// "suite/name:tag", "name:tag", "suite", "name" -- globs each.
bool matches(const std::string& pattern, const detail::Test& t, const std::string& tag)
{
    std::string p = pattern;
    std::string tag_p;
    const size_t colon = p.find(':');
    if (colon != std::string::npos)
    {
        tag_p = p.substr(colon + 1);
        p = p.substr(0, colon);
    }
    if (!tag_p.empty() && !glob(tag_p.c_str(), tag.c_str()))
        return false;
    const size_t slash = p.find('/');
    if (slash != std::string::npos)
        return glob(p.substr(0, slash).c_str(), t.suite.c_str()) &&
               glob(p.substr(slash + 1).c_str(), t.name.c_str());
    return glob(p.c_str(), t.name.c_str()) || (tag_p.empty() && glob(p.c_str(), t.suite.c_str()));
}

bool selected(const detail::Test& t, const std::string& tag)
{
    const Options& o = st().opt;
    bool in = o.include.empty();
    for (const std::string& p : o.include)
        if (matches(p, t, tag))
        {
            in = true;
            break;
        }
    if (!in)
        return false;
    for (const std::string& p : o.exclude)
        if (matches(p, t, tag))
            return false;
    return true;
}

// The code under test threw: a failure.
template <typename F>
void guarded(F&& f, detail::Loc at)
{
#if DIL_TEST_EXCEPTIONS
    try
    {
        f();
    }
    catch (const std::exception& e)
    {
        report_failure(std::string("Caught unhandled exception: ") + e.what(), at);
    }
    catch (...)
    {
        report_failure("Caught unhandled exception of unknown type", at);
    }
#else
    (void)at;
    f();
#endif
}

void begin(Result& r, const std::string& suite, const std::string& fn, const std::string& tag)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    s.cur = &r;
    s.suite = suite;
    s.fn = fn;
    s.row = tag;
    s.failed = false;
    s.skipped = false;
    s.xfail.reset();
    s.expect_logs.clear();
    r.suite = suite;
    r.name = fn;
    r.tag = tag;
    if (s.opt.verbosity >= 1)
        txt_write("INFO   : " + display_name() + " entering\n");
}

// Ends the current one; true if it counts (a suite hook that passed does not).
void end(Result& r, Clock::time_point t0, bool count_pass)
{
    State& s = st();
    std::lock_guard<std::recursive_mutex> hold(s.lock);
    for (const ExpectLog& e : s.expect_logs)
        if (!e.met)
            report_failure("Expected " + std::string(level_word(e.level)) + (e.regex ? " matching " : " ") +
                               quote(e.pattern) + ", and none was logged",
                           e.at);
    s.expect_logs.clear();
    s.xfail.reset();
    r.ms = std::chrono::duration<double, std::milli>(Clock::now() - t0).count();
    r.outcome = s.failed ? Outcome::Fail : s.skipped ? Outcome::Skip : Outcome::Pass;
    if (r.outcome == Outcome::Fail)
        ++s.failed_count;
    else if (r.outcome == Outcome::Skip)
        ++s.skipped_count;
    else if (count_pass)
    {
        ++s.passed;
        s.row = r.tag;   // not the last set_row(): the pass is the whole test's
        if (s.opt.verbosity >= 0)
            txt_write("PASS   : " + display_name() + "\n");
    }
    if (r.outcome != Outcome::Pass || count_pass)
        s.results.push_back(r);
    s.cur = nullptr;
}

// A suite's initTestCase/cleanupTestCase: reported only when it fails or skips.
Outcome run_suite_hook(const std::string& suite, const char* fn, void (*hook)(), const detail::Test& first)
{
    Result r;
    r.file = first.file;
    r.line = first.line;
    const auto t0 = Clock::now();
    begin(r, suite, fn, "");
    guarded(hook, detail::Loc{ first.file, first.line });
    end(r, t0, false);
    return r.outcome;
}

void run_one(const detail::Test& t, size_t row)
{
    const detail::SuiteHooks& h = suite_hooks()[t.suite];
    Result r;
    r.file = t.file;
    r.line = t.line;
    const auto t0 = Clock::now();
    begin(r, t.suite, t.name, t.tags[row]);
    const detail::Loc at{ t.file, t.line };
    if (h.init)
        guarded(h.init, at);
    if (!st().failed && !st().skipped)
        guarded([&] { t.run(row); }, at);
    if (h.cleanup)
    {
        // cleanup() runs even after a failure; its own checks name the row.
        guarded(h.cleanup, at);
    }
    end(r, t0, true);
}

//-----------------------------------------------------------------------------
// The machine-readable outputs
//-----------------------------------------------------------------------------

std::string xml_escape(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        case '\'': out += "&apos;"; break;
        default:
            if (c < 0x20 && c != '\n' && c != '\t' && c != '\r')
                out += "?";
            else
                out += (char)c;
        }
    }
    return out;
}

std::string json_escape(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
    {
        switch (c)
        {
        case '"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default:
            if (c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof buf, "\\u%04x", c);
                out += buf;
            }
            else
                out += (char)c;
        }
    }
    return out;
}

std::string seconds(double ms)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%.3f", ms / 1000.0);
    return buf;
}

std::string full_name(const Result& r)
{
    return r.suite + "::" + r.name + "(" + r.tag + ")";
}

std::string where(const Message& m)
{
    return m.file.empty() ? std::string() : std::string(base_name(m.file.c_str())) + ":" + std::to_string(m.line);
}

void write_junit(FILE* f, double total_ms)
{
    const State& s = st();
    std::vector<std::string> suites;
    for (const Result& r : s.results)
        if (std::find(suites.begin(), suites.end(), r.suite) == suites.end())
            suites.push_back(r.suite);
    fprintf(f, "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n");
    fprintf(f, "<testsuites name=\"%s\" tests=\"%d\" failures=\"%d\" skipped=\"%d\" time=\"%s\">\n",
            xml_escape(s.program).c_str(), s.passed + s.failed_count + s.skipped_count, s.failed_count,
            s.skipped_count, seconds(total_ms).c_str());
    for (const std::string& suite : suites)
    {
        int    n = 0, fails = 0, skips = 0;
        double ms = 0;
        for (const Result& r : s.results)
            if (r.suite == suite)
            {
                ++n;
                fails += r.outcome == Outcome::Fail;
                skips += r.outcome == Outcome::Skip;
                ms += r.ms;
            }
        fprintf(f, "  <testsuite name=\"%s\" tests=\"%d\" failures=\"%d\" skipped=\"%d\" time=\"%s\">\n",
                xml_escape(suite).c_str(), n, fails, skips, seconds(ms).c_str());
        for (const Result& r : s.results)
        {
            if (r.suite != suite)
                continue;
            std::string name = r.name + (r.tag.empty() ? "" : "(" + r.tag + ")");
            fprintf(f, "    <testcase name=\"%s\" classname=\"%s\" time=\"%s\"", xml_escape(name).c_str(),
                    xml_escape(suite).c_str(), seconds(r.ms).c_str());
            std::string body, out;
            for (const Message& m : r.messages)
            {
                const std::string first = m.text.substr(0, m.text.find('\n'));
                if (m.kind == Message::Fail || m.kind == Message::XPass)
                    body += "      <failure type=\"" + std::string(m.kind == Message::XPass ? "xpass" : "fail") +
                            "\" message=\"" + xml_escape(first) + "\">" + xml_escape(m.text + "\nat " + where(m)) +
                            "</failure>\n";
                else if (m.kind == Message::Skip)
                    body += "      <skipped message=\"" + xml_escape(m.text) + "\"/>\n";
                else
                    out += (m.kind == Message::XFail ? "XFAIL: " : "") + m.text + "\n";
            }
            if (r.bench)
                body += "      <properties><property name=\"ns_per_iteration\" value=\"" + show_double(r.bench_ns) +
                        "\"/><property name=\"iterations\" value=\"" + std::to_string(r.bench_iters) +
                        "\"/></properties>\n";
            if (!out.empty())
                body += "      <system-out>" + xml_escape(out) + "</system-out>\n";
            if (body.empty())
                fprintf(f, "/>\n");
            else
                fprintf(f, ">\n%s    </testcase>\n", body.c_str());
        }
        fprintf(f, "  </testsuite>\n");
    }
    fprintf(f, "</testsuites>\n");
}

void write_tap(FILE* f)
{
    const State& s = st();
    fprintf(f, "TAP version 13\n1..%d\n", (int)s.results.size());
    int i = 0;
    for (const Result& r : s.results)
    {
        ++i;
        std::string directive;
        for (const Message& m : r.messages)
            if (m.kind == Message::Skip && r.outcome == Outcome::Skip)
                directive = " # SKIP " + m.text;
        fprintf(f, "%s %d - %s%s\n", r.outcome == Outcome::Fail ? "not ok" : "ok", i, full_name(r).c_str(),
                directive.c_str());
        if (r.outcome == Outcome::Fail)
        {
            fprintf(f, "  ---\n");
            for (const Message& m : r.messages)
                if (m.kind == Message::Fail || m.kind == Message::XPass)
                {
                    std::string text = m.text;
                    for (size_t p = 0; (p = text.find('\n', p)) != std::string::npos; p += 5)
                        text.replace(p, 1, "\n    ");
                    fprintf(f, "  message: |\n    %s\n  at: %s\n", text.c_str(), where(m).c_str());
                }
            fprintf(f, "  ...\n");
        }
        if (r.bench)
            fprintf(f, "# %s: %s ns per iteration\n", full_name(r).c_str(), show_double(r.bench_ns).c_str());
    }
}

void write_json(FILE* f, double total_ms)
{
    const State& s = st();
    fprintf(f, "{\n  \"program\": \"%s\",\n  \"passed\": %d,\n  \"failed\": %d,\n  \"skipped\": %d,\n"
               "  \"ms\": %s,\n  \"tests\": [",
            json_escape(s.program).c_str(), s.passed, s.failed_count, s.skipped_count, show_double(total_ms).c_str());
    bool first = true;
    for (const Result& r : s.results)
    {
        const char* outcome = r.outcome == Outcome::Fail ? "fail" : r.outcome == Outcome::Skip ? "skip" : "pass";
        fprintf(f, "%s\n    { \"suite\": \"%s\", \"name\": \"%s\", \"tag\": \"%s\", \"result\": \"%s\", \"ms\": %s",
                first ? "" : ",", json_escape(r.suite).c_str(), json_escape(r.name).c_str(), json_escape(r.tag).c_str(),
                outcome, show_double(r.ms).c_str());
        first = false;
        if (r.bench)
            fprintf(f, ", \"ns_per_iteration\": %s, \"iterations\": %lld", show_double(r.bench_ns).c_str(),
                    r.bench_iters);
        fprintf(f, ", \"messages\": [");
        bool mfirst = true;
        for (const Message& m : r.messages)
        {
            static const char* const kinds[] = { "fail", "xfail", "xpass", "skip", "log", "info" };
            fprintf(f, "%s{ \"type\": \"%s\", \"text\": \"%s\", \"file\": \"%s\", \"line\": %d }", mfirst ? "" : ", ",
                    kinds[m.kind], json_escape(m.text).c_str(), json_escape(base_name(m.file.c_str())).c_str(), m.line);
            mfirst = false;
        }
        fprintf(f, "] }");
    }
    fprintf(f, "\n  ]\n}\n");
}

//-----------------------------------------------------------------------------
// Crashes
//-----------------------------------------------------------------------------

void crashed(const char* what)
{
    // Not async-signal-safe; the process is going down anyway, and naming the
    // test it went down in is worth the risk.
    State& s = st();
    const std::string name = s.cur ? display_name() : std::string("(between tests)");
    fprintf(stdout, "FAIL!  : %s Received a fatal error: %s\n", name.c_str(), what);
    fprintf(stdout, "Totals: %d passed, %d failed, %d skipped (crashed)\n", s.passed, s.failed_count + 1,
            s.skipped_count);
    fflush(stdout);
    _Exit(std::min(s.failed_count + 1, 127));
}

void on_signal(int sig)
{
    crashed(sig == SIGSEGV ? "SIGSEGV" : sig == SIGABRT ? "SIGABRT" : sig == SIGFPE ? "SIGFPE" : sig == SIGILL ? "SIGILL" : "signal");
}

#ifdef _WIN32
LONG WINAPI on_seh(EXCEPTION_POINTERS* e)
{
    char buf[64];
    snprintf(buf, sizeof buf, "exception 0x%08lX", (unsigned long)e->ExceptionRecord->ExceptionCode);
    crashed(buf);
    return EXCEPTION_EXECUTE_HANDLER;
}
#endif

void install_crash_handlers()
{
    std::signal(SIGSEGV, on_signal);
    std::signal(SIGABRT, on_signal);
    std::signal(SIGFPE, on_signal);
    std::signal(SIGILL, on_signal);
#ifdef _WIN32
    SetUnhandledExceptionFilter(on_seh);
    // No "abort() has been called" dialog box, no Windows Error Reporting.
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
    SetErrorMode(SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX);
#endif
}

//-----------------------------------------------------------------------------
// The command line
//-----------------------------------------------------------------------------

const char kUsage[] =
    "Usage: %s [options] [filters]\n"
    "\n"
    "Filters (globs, * and ?):\n"
    "  Suite/name       a test; Suite/* a suite; name alone matches any suite's\n"
    "  Suite/name:tag   one data row\n"
    "  -Suite/name      excludes (a '-' filter needs a '/', ':', '*' or '?')\n"
    "\n"
    "Options:\n"
    "  -functions       list the tests, don't run them\n"
    "  -datatags        list the tests with their data rows\n"
    "  -o file,format   write results to a file (\"-\" is stdout); format is\n"
    "                   txt, junit (junitxml), tap or json; the txt goes to\n"
    "                   stdout as well unless -o sends stdout another format\n"
    "  -silent          only failures and the totals\n"
    "  -v1              also say when each test starts\n"
    "  -v2              also every check that passes\n"
    "  -repeat n        run everything n times\n"
    "  -shuffle         run the suites and their tests in a random order\n"
    "  -seed n          ...this one (the seed used is printed)\n"
    "  -maxwarnings n   print at most n log lines (0: no limit; 2000)\n"
    "  -iterations n    benchmarks: n iterations a sample, no calibration\n"
    "  -median n        benchmarks: samples taken, median reported (5)\n"
    "  -minimumtotal ms benchmarks: the shortest sample calibration accepts (20)\n"
    "  -update-goldens  write picture checks' grabs as their goldens instead\n"
    "                   of comparing (dil_test_grab.h's Bitmap::matches())\n"
    "  -layout-check    after every incremental layout pass, lay out the whole\n"
    "                   tree again and fail the test on any item the two place\n"
    "                   differently (also DIL_LAYOUT_CHECK=1 in the environment)\n"
    "  -help            this\n"
    "\n"
    "Exits with the number of failed tests, at most 127.\n";

bool parse_format(const std::string& s, Format& f)
{
    if (s == "txt")
        f = Format::Txt;
    else if (s == "junit" || s == "junitxml" || s == "xml")
        f = Format::JUnit;
    else if (s == "tap")
        f = Format::Tap;
    else if (s == "json")
        f = Format::Json;
    else
        return false;
    return true;
}

// -1: bad command line; 1: done (listed, help); 0: run.
int parse(int argc, char** argv)
{
    State&   s = st();
    Options& o = s.opt;
    auto     number = [&](int& i, const char* opt, long long& out) -> bool {
        if (i + 1 >= argc)
        {
            fprintf(stderr, "%s needs a number\n", opt);
            return false;
        }
        char*           end = nullptr;
        const long long v = strtoll(argv[++i], &end, 10);
        if (!end || *end)
        {
            fprintf(stderr, "%s needs a number, not \"%s\"\n", opt, argv[i]);
            return false;
        }
        out = v;
        return true;
    };
    if (const char* v = getenv("DIL_LAYOUT_CHECK"))
        if (*v && strcmp(v, "0") != 0)
            g_layout_check = true;
    for (int i = 1; i < argc; ++i)
    {
        const std::string a = argv[i];
        long long         n = 0;
        if (a == "-help" || a == "--help" || a == "-h")
        {
            printf(kUsage, s.program.c_str());
            return 1;
        }
        else if (a == "-functions")
            o.list_functions = true;
        else if (a == "-datatags")
            o.list_datatags = true;
        else if (a == "-silent")
            o.verbosity = -1;
        else if (a == "-v1")
            o.verbosity = 1;
        else if (a == "-v2")
            o.verbosity = 2;
        else if (a == "-shuffle")
            o.shuffle = true;
        else if (a == "-update-goldens")
            o.update_goldens = true;
        else if (a == "-layout-check")
            g_layout_check = true;
        else if (a == "-seed")
        {
            if (!number(i, "-seed", n))
                return -1;
            o.seed = (unsigned)n;
            o.seed_given = true;
            o.shuffle = true;
        }
        else if (a == "-repeat")
        {
            if (!number(i, "-repeat", n) || n < 1)
                return -1;
            o.repeat = (int)n;
        }
        else if (a == "-maxwarnings")
        {
            if (!number(i, "-maxwarnings", n))
                return -1;
            o.max_warnings = (int)n;
        }
        else if (a == "-iterations")
        {
            if (!number(i, "-iterations", n))
                return -1;
            o.iterations = n;
        }
        else if (a == "-median")
        {
            if (!number(i, "-median", n))
                return -1;
            o.median = (int)n;
        }
        else if (a == "-minimumtotal")
        {
            if (!number(i, "-minimumtotal", n))
                return -1;
            o.minimum_total_ms = (double)n;
        }
        else if (a == "-o")
        {
            if (i + 1 >= argc)
            {
                fprintf(stderr, "-o needs file,format\n");
                return -1;
            }
            const std::string v = argv[++i];
            const size_t      comma = v.rfind(',');
            Output            out{ Format::Txt, v };
            if (comma != std::string::npos)
            {
                const std::string l = v.substr(0, comma), r = v.substr(comma + 1);
                Format            f;
                if (parse_format(r, f))
                    out = { f, l };
                else if (parse_format(l, f))
                    out = { f, r };   // -o format,file works too
                else
                {
                    fprintf(stderr, "-o %s: the format is txt, junit, tap or json\n", v.c_str());
                    return -1;
                }
            }
            o.outputs.push_back(out);
        }
        else if (a.size() > 1 && a[0] == '-')
        {
            if (a.find_first_of("/:*?") == std::string::npos)
            {
                fprintf(stderr, "unknown option %s (-help lists them; an exclusion needs a '/', ':', '*' or '?')\n",
                        a.c_str());
                return -1;
            }
            o.exclude.push_back(a.substr(1));
        }
        else
            o.include.push_back(a);
    }
    return 0;
}

} // namespace

//=============================================================================
// run()
//=============================================================================

int run(int argc, char** argv)
{
    State& s = st();
    if (argc > 0 && argv[0])
    {
        s.program = base_name(argv[0]);
        const size_t dot = s.program.rfind('.');
        if (dot != std::string::npos && dot > 0)
            s.program.resize(dot);
    }
    const int parsed = parse(argc, argv);
    if (parsed < 0)
        return 127;
    if (parsed > 0)
        return 0;
    const Options& o = s.opt;

    // The suites in the order they were first registered; their tests in
    // registration order (source order within a file).
    std::vector<std::string> suite_order;
    std::map<std::string, std::vector<const detail::Test*>> by_suite;
    for (const detail::Test& t : registry())
    {
        if (!by_suite.count(t.suite))
            suite_order.push_back(t.suite);
        by_suite[t.suite].push_back(&t);
    }

    if (o.list_functions || o.list_datatags)
    {
        for (const std::string& suite : suite_order)
            for (const detail::Test* t : by_suite[suite])
            {
                if (o.list_datatags && !(t->tags.size() == 1 && t->tags[0].empty()))
                {
                    for (const std::string& tag : t->tags)
                        if (selected(*t, tag))
                            printf("%s/%s:%s\n", suite.c_str(), t->name.c_str(), tag.c_str());
                }
                else
                {
                    bool any = false;
                    for (const std::string& tag : t->tags)
                        any = any || selected(*t, tag);
                    if (any)
                        printf("%s/%s%s\n", suite.c_str(), t->name.c_str(), t->bench ? "  (benchmark)" : "");
                }
            }
        return 0;
    }

    // Where the output goes.
    std::vector<std::pair<Output, FILE*>> files;
    for (const Output& out : o.outputs)
    {
        FILE* f = nullptr;
        if (out.path == "-")
        {
            f = stdout;
            if (out.format != Format::Txt)
                s.stdout_txt = false;
        }
        else
        {
            f = fopen(out.path.c_str(), out.format == Format::Txt ? "w" : "wb");
            if (!f)
            {
                fprintf(stderr, "cannot write %s\n", out.path.c_str());
                return 127;
            }
        }
        files.emplace_back(out, f);
        if (out.format == Format::Txt && f != stdout)
            s.txt.push_back(f);
    }
    if (s.stdout_txt)
        s.txt.insert(s.txt.begin(), stdout);

    setvbuf(stdout, nullptr, _IONBF, 0);   // a crash still shows where it was
#ifdef _WIN32
    SetConsoleOutputCP(CP_UTF8);           // the checks' values are UTF-8
#endif
    install_crash_handlers();
    const LogHook previous_hook = set_log_hook(&on_log);

    unsigned seed = o.seed;
    if (o.shuffle && !o.seed_given)
        seed = (unsigned)std::random_device{}() ^ (unsigned)Clock::now().time_since_epoch().count();
    std::mt19937 rng(seed);

    txt_write("********* Start testing of " + s.program + " *********\n");
    txt_write("Config: Using DIL Test " DIL_TEST_VERSION_STR "\n");
    if (o.shuffle)
        txt_write("Config: shuffled, -seed " + std::to_string(seed) + "\n");
    s.started = Clock::now();

    for (int round = 0; round < o.repeat; ++round)
    {
        std::vector<std::string> suites = suite_order;
        if (o.shuffle)
            std::shuffle(suites.begin(), suites.end(), rng);
        for (const std::string& suite : suites)
        {
            // What of this suite runs, as (test, row) pairs.
            std::vector<const detail::Test*> tests = by_suite[suite];
            if (o.shuffle)
                std::shuffle(tests.begin(), tests.end(), rng);
            std::vector<std::pair<const detail::Test*, size_t>> todo;
            for (const detail::Test* t : tests)
                for (size_t r = 0; r < t->tags.size(); ++r)
                    if (selected(*t, t->tags[r]))
                        todo.emplace_back(t, r);
            if (todo.empty())
                continue;

            const detail::SuiteHooks h = suite_hooks()[suite];
            s.fail_on_warning = h.fail_on_warning;
            if (h.init_suite)
            {
                s.suite = suite;
                const Outcome oc = run_suite_hook(suite, "initTestCase", h.init_suite, *todo.front().first);
                if (oc == Outcome::Fail)
                    continue;   // nothing else in the suite runs
                if (oc == Outcome::Skip)
                {
                    // Every test in it counts as skipped, each with the
                    // hook's reason, in place of the hook's own entry.
                    const Result hook = s.results.back();
                    s.results.pop_back();
                    --s.skipped_count;
                    for (const auto& [t, r] : todo)
                    {
                        Result x = hook;
                        x.name = t->name;
                        x.tag = t->tags[r];
                        x.ms = 0;
                        s.results.push_back(x);
                        ++s.skipped_count;
                    }
                    continue;
                }
            }
            for (const auto& [t, r] : todo)
                run_one(*t, r);
            if (h.cleanup_suite)
                run_suite_hook(suite, "cleanupTestCase", h.cleanup_suite, *todo.front().first);
            s.fail_on_warning = false;
        }
    }

    const double total_ms = std::chrono::duration<double, std::milli>(Clock::now() - s.started).count();
    char         totals[160];
    snprintf(totals, sizeof totals, "Totals: %d passed, %d failed, %d skipped, %.0fms\n", s.passed, s.failed_count,
             s.skipped_count, total_ms);
    txt_write(totals);
    txt_write("********* Finished testing of " + s.program + " *********\n");

    set_log_hook(previous_hook);
    for (auto& [out, f] : files)
    {
        switch (out.format)
        {
        case Format::Txt: break;
        case Format::JUnit: write_junit(f, total_ms); break;
        case Format::Tap: write_tap(f); break;
        case Format::Json: write_json(f, total_ms); break;
        }
        if (f != stdout)
            fclose(f);
    }
    return std::min(s.failed_count, 127);
}

} // namespace test
} // namespace dil
