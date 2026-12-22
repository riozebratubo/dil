// qt2dil - the CMake subset reader; see qt2dil_cmake.h.
#include "qt2dil_cmake.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <functional>

namespace qt2dil {

//-----------------------------------------------------------------------------
// Tokenizer
//-----------------------------------------------------------------------------

namespace {

bool is_name_char(char c)
{
    return std::isalnum((unsigned char)c) || c == '_';
}

} // namespace

std::vector<CmakeCommand> parse_cmake(const std::string& s)
{
    std::vector<CmakeCommand> out;
    size_t                    i    = 0;
    int                       line = 1;
    const size_t              n    = s.size();

    const auto bracket_len = [&](size_t at) -> int {
        // [=*[ ... ]=*]: the number of '=' signs, or -1 when `at` does not open one.
        if (at >= n || s[at] != '[')
            return -1;
        size_t j = at + 1;
        int    eq = 0;
        while (j < n && s[j] == '=')
        {
            ++eq;
            ++j;
        }
        return (j < n && s[j] == '[') ? eq : -1;
    };
    const auto skip_bracket = [&](size_t at, int eq) -> size_t {
        const std::string close = "]" + std::string((size_t)eq, '=') + "]";
        const size_t      end   = s.find(close, at);
        const size_t      stop  = end == std::string::npos ? n : end + close.size();
        for (size_t k = at; k < stop; ++k)
            if (s[k] == '\n')
                ++line;
        return stop;
    };

    while (i < n)
    {
        const char c = s[i];
        if (c == '\n')
        {
            ++line;
            ++i;
        }
        else if (std::isspace((unsigned char)c))
            ++i;
        else if (c == '#')
        {
            const int eq = bracket_len(i + 1);
            if (eq >= 0)
                i = skip_bracket(i + 1, eq);
            else
                while (i < n && s[i] != '\n')
                    ++i;
        }
        else if (is_name_char(c))
        {
            CmakeCommand cmd;
            cmd.line     = line;
            const size_t b = i;
            while (i < n && is_name_char(s[i]))
                ++i;
            cmd.name = lower(s.substr(b, i - b));
            // whitespace (and comments) then '('
            size_t j = i;
            while (j < n && (s[j] == ' ' || s[j] == '\t'))
                ++j;
            if (j >= n || s[j] != '(')
            {
                // not a command invocation: skip the line
                while (i < n && s[i] != '\n')
                    ++i;
                continue;
            }
            i = j + 1;
            int depth = 1;
            while (i < n && depth > 0)
            {
                const char d = s[i];
                if (d == '\n')
                {
                    ++line;
                    ++i;
                }
                else if (std::isspace((unsigned char)d))
                    ++i;
                else if (d == '#')
                {
                    const int eq = bracket_len(i + 1);
                    if (eq >= 0)
                        i = skip_bracket(i + 1, eq);
                    else
                        while (i < n && s[i] != '\n')
                            ++i;
                }
                else if (d == '(')
                {
                    ++depth;
                    cmd.args.push_back({ "(", false });
                    ++i;
                }
                else if (d == ')')
                {
                    --depth;
                    if (depth > 0)
                        cmd.args.push_back({ ")", false });
                    ++i;
                }
                else if (d == '"')
                {
                    ++i;
                    std::string a;
                    while (i < n && s[i] != '"')
                    {
                        if (s[i] == '\\' && i + 1 < n)
                        {
                            const char e = s[i + 1];
                            if (e == 'n') a += '\n';
                            else if (e == 't') a += '\t';
                            else if (e == '\n') { ++line; }
                            else a += e;
                            i += 2;
                            continue;
                        }
                        if (s[i] == '\n')
                            ++line;
                        a += s[i++];
                    }
                    ++i;
                    cmd.args.push_back({ a, true });
                }
                else if (bracket_len(i) >= 0)
                {
                    const int    eq   = bracket_len(i);
                    const size_t open = i + 2 + (size_t)eq;
                    const size_t stop = skip_bracket(i, eq);
                    const size_t endp = stop >= (size_t)(eq + 2) ? stop - (size_t)(eq + 2) : stop;
                    cmd.args.push_back({ s.substr(open, endp > open ? endp - open : 0), true });
                    i = stop;
                }
                else
                {
                    std::string a;
                    int         gdepth = 0;   // ${...} and $<...> may hold spaces in no way; parens inside are the arg's
                    while (i < n)
                    {
                        const char e = s[i];
                        if (e == '$' && i + 1 < n && (s[i + 1] == '{' || s[i + 1] == '<'))
                        {
                            a += e;
                            a += s[i + 1];
                            i += 2;
                            ++gdepth;
                            continue;
                        }
                        if (gdepth > 0 && (e == '}' || e == '>'))
                        {
                            --gdepth;
                            a += e;
                            ++i;
                            continue;
                        }
                        if (gdepth == 0 && (std::isspace((unsigned char)e) || e == '(' || e == ')' || e == '#'))
                            break;
                        if (e == '\\' && i + 1 < n)
                        {
                            a += s[i + 1];
                            i += 2;
                            continue;
                        }
                        if (e == '\n')
                            ++line;
                        a += e;
                        ++i;
                    }
                    if (!a.empty())
                        cmd.args.push_back({ a, false });
                }
            }
            out.push_back(std::move(cmd));
        }
        else
            ++i;
    }
    return out;
}

//-----------------------------------------------------------------------------
// The evaluator
//-----------------------------------------------------------------------------

namespace {

enum class Tri { No, Yes, Maybe };

Tri tri_and(Tri a, Tri b)
{
    if (a == Tri::No || b == Tri::No)
        return Tri::No;
    if (a == Tri::Maybe || b == Tri::Maybe)
        return Tri::Maybe;
    return Tri::Yes;
}

Tri tri_or(Tri a, Tri b)
{
    if (a == Tri::Yes || b == Tri::Yes)
        return Tri::Yes;
    if (a == Tri::Maybe || b == Tri::Maybe)
        return Tri::Maybe;
    return Tri::No;
}

Tri tri_not(Tri a)
{
    return a == Tri::Maybe ? Tri::Maybe : (a == Tri::Yes ? Tri::No : Tri::Yes);
}

bool is_false_constant(const std::string& v)
{
    const std::string l = lower(v);
    return v.empty() || l == "0" || l == "off" || l == "no" || l == "false" || l == "n" || l == "ignore" ||
           l == "notfound" || ends_with(l, "-notfound");
}

bool is_true_constant(const std::string& v)
{
    const std::string l = lower(v);
    if (l == "1" || l == "on" || l == "yes" || l == "true" || l == "y")
        return true;
    char* end = nullptr;
    const double d = std::strtod(v.c_str(), &end);
    return end && *end == '\0' && end != v.c_str() && d != 0.0;
}

bool is_source_name(const std::string& f)
{
    const std::string l = lower(f);
    for (const char* e : { ".cpp", ".cc", ".cxx", ".c", ".h", ".hpp", ".hh", ".hxx", ".inl", ".mm", ".m" })
        if (ends_with(l, e))
            return true;
    return false;
}

class Evaluator
{
public:
    Evaluator(const fs::path& root, CmakeInfo& info) : root_(fs::weakly_canonical(root)), info_(info)
    {
        vars_["ANDROID"]            = "1";
        vars_["UNIX"]               = "1";
        vars_["CMAKE_SYSTEM_NAME"]  = "Android";
        vars_["QT_VERSION_MAJOR"]   = "6";
        vars_["QT_VERSION"]         = "6.7.0";
        vars_["Qt6_FOUND"]          = "1";
        vars_["CMAKE_VERSION"]      = "3.28.0";
        vars_["CMAKE_CXX_COMPILER_ID"] = "Clang";
        vars_["CMAKE_BUILD_TYPE"]   = "Release";
        vars_["CMAKE_HOST_SYSTEM_NAME"] = "Windows";
    }

    // Runs the file as the directory `dir` (a CMakeLists.txt, or an included module).
    void run_file(const fs::path& file, const fs::path& dir)
    {
        if (++depth_ > 24)
        {
            --depth_;
            return;
        }
        std::string text;
        if (!read_text(file, text))
        {
            --depth_;
            return;
        }
        const fs::path saved_dir  = cur_dir_;
        const std::string saved_file = cur_file_;
        cur_dir_  = fs::weakly_canonical(dir);
        cur_file_ = rel_to(file, root_);
        if (cur_dir_ == root_ || vars_.find("CMAKE_SOURCE_DIR") == vars_.end())
            vars_["CMAKE_SOURCE_DIR"] = gen(root_);
        set_dir_vars();
        const std::vector<CmakeCommand> cmds = parse_cmake(text);
        run(cmds, 0, cmds.size());
        cur_dir_  = saved_dir;
        cur_file_ = saved_file;
        if (!cur_dir_.empty())
            set_dir_vars();
        --depth_;
    }

    CmakeInfo& info() { return info_; }
    std::map<std::string, std::string>& vars() { return vars_; }
    std::set<std::string>               external_dirs;

private:
    fs::path                            root_;
    CmakeInfo&                          info_;
    std::map<std::string, std::string>  vars_;
    fs::path                            cur_dir_;
    std::string                         cur_file_;
    int                                 depth_ = 0;

    void set_dir_vars()
    {
        const std::string d = gen(cur_dir_);
        vars_["CMAKE_CURRENT_SOURCE_DIR"] = d;
        vars_["CMAKE_CURRENT_LIST_DIR"]   = d;
        vars_["CMAKE_CURRENT_BINARY_DIR"] = d + "/build";
        vars_["CMAKE_BINARY_DIR"]         = gen(root_) + "/build";
        vars_["PROJECT_SOURCE_DIR"]       = vars_["CMAKE_SOURCE_DIR"];
        vars_["PROJECT_BINARY_DIR"]       = vars_["CMAKE_BINARY_DIR"];
    }

    //--- variables ------------------------------------------------------------

    std::string get(const std::string& name) const
    {
        const auto it = vars_.find(name);
        return it == vars_.end() ? std::string() : it->second;
    }

    // ${...} and $ENV{...} in `s`; $<...> generator expressions are left for the caller.
    std::string expand(const std::string& s, int guard = 0) const
    {
        if (guard > 16)
            return s;
        std::string out;
        for (size_t i = 0; i < s.size();)
        {
            if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{')
            {
                int    depth = 1;
                size_t j     = i + 2;
                while (j < s.size() && depth > 0)
                {
                    if (s[j] == '{')
                        ++depth;
                    else if (s[j] == '}')
                        --depth;
                    ++j;
                }
                if (depth != 0)
                {
                    out += s.substr(i);
                    break;
                }
                const std::string name = expand(s.substr(i + 2, j - i - 3), guard + 1);
                out += expand(get(name), guard + 1);
                i = j;
            }
            else if (s.compare(i, 5, "$ENV{") == 0)
            {
                const size_t e = s.find('}', i);
                if (e == std::string::npos)
                {
                    out += s.substr(i);
                    break;
                }
                i = e + 1;
            }
            else
                out += s[i++];
        }
        return out;
    }

    // Arguments after expansion: an unquoted one that came out as a list is several.
    std::vector<std::string> args(const CmakeCommand& c, size_t from = 0) const
    {
        std::vector<std::string> out;
        for (size_t i = from; i < c.args.size(); ++i)
        {
            const CmakeArg& a = c.args[i];
            if (a.text.find("$<") != std::string::npos)
                continue;   // a generator expression: not evaluated
            const std::string v = expand(a.text);
            if (a.quoted)
                out.push_back(v);
            else
            {
                if (v.empty())
                    continue;
                for (const std::string& p : split(v, ';'))
                    if (!p.empty())
                        out.push_back(p);
            }
        }
        return out;
    }

    // A file name as a path under the project, spelled relative to it.
    std::string path_of(const std::string& p) const
    {
        fs::path q(p);
        if (q.is_relative())
            q = cur_dir_ / q;
        q = q.lexically_normal();
        std::error_code ec;
        const fs::path  rel = q.lexically_relative(root_);
        if (!rel.empty() && *rel.begin() != "..")
            return rel.generic_string();
        return q.generic_string();
    }

    //--- conditions -----------------------------------------------------------

    struct Cond
    {
        std::vector<std::string> t;
        size_t                   i = 0;
        bool                     mentions_platform = false;
    };

    bool is_platform_name(const std::string& n) const
    {
        return n == "WIN32" || n == "APPLE" || n == "IOS" || n == "MSVC" || n == "MINGW" || n == "LINUX" ||
               n == "CMAKE_SYSTEM_NAME" || n == "ANDROID" || n == "UNIX" || n == "EMSCRIPTEN" || n == "WASM";
    }

    Tri constant_or_var(const std::string& tok) const
    {
        if (is_true_constant(tok))
            return Tri::Yes;
        if (is_false_constant(tok))
            return Tri::No;
        const auto it = vars_.find(tok);
        if (it == vars_.end())
            return Tri::No;
        if (is_true_constant(it->second))
            return Tri::Yes;
        if (is_false_constant(it->second))
            return Tri::No;
        return Tri::Yes;   // a non-empty string that is no false constant is true
    }

    std::string value_of(const std::string& tok) const
    {
        // A bare word in a comparison is a variable name when one is defined, else itself.
        const auto it = vars_.find(tok);
        return it == vars_.end() ? tok : it->second;
    }

    Tri parse_or(Cond& c) const
    {
        Tri v = parse_and(c);
        while (c.i < c.t.size() && c.t[c.i] == "OR")
        {
            ++c.i;
            v = tri_or(v, parse_and(c));
        }
        return v;
    }

    Tri parse_and(Cond& c) const
    {
        Tri v = parse_not(c);
        while (c.i < c.t.size() && c.t[c.i] == "AND")
        {
            ++c.i;
            v = tri_and(v, parse_not(c));
        }
        return v;
    }

    Tri parse_not(Cond& c) const
    {
        if (c.i < c.t.size() && c.t[c.i] == "NOT")
        {
            ++c.i;
            return tri_not(parse_not(c));
        }
        return parse_cmp(c);
    }

    Tri parse_cmp(Cond& c) const
    {
        Tri lhs = parse_unary(c, nullptr);
        (void)lhs;
        return lhs;
    }

    Tri parse_unary(Cond& c, std::string* word) const
    {
        if (c.i >= c.t.size())
            return Tri::No;
        const std::string tok = c.t[c.i];
        if (tok == "(")
        {
            ++c.i;
            const Tri v = parse_or(c);
            if (c.i < c.t.size() && c.t[c.i] == ")")
                ++c.i;
            return v;
        }
        if (tok == "EXISTS" || tok == "IS_DIRECTORY" || tok == "IS_ABSOLUTE")
        {
            ++c.i;
            const std::string p = c.i < c.t.size() ? expand(c.t[c.i++]) : "";
            if (tok == "IS_ABSOLUTE")
                return fs::path(p).is_absolute() ? Tri::Yes : Tri::No;
            fs::path q(p);
            if (q.is_relative())
                q = cur_dir_ / q;
            std::error_code ec;
            return (tok == "EXISTS" ? fs::exists(q, ec) : fs::is_directory(q, ec)) ? Tri::Yes : Tri::No;
        }
        if (tok == "DEFINED")
        {
            ++c.i;
            const std::string n = c.i < c.t.size() ? c.t[c.i++] : "";
            return vars_.count(n) ? Tri::Yes : Tri::No;
        }
        if (tok == "COMMAND" || tok == "TARGET" || tok == "POLICY" || tok == "TEST")
        {
            ++c.i;
            if (c.i < c.t.size())
                ++c.i;
            return Tri::Maybe;
        }
        // operand, maybe followed by a binary comparison
        ++c.i;
        if (is_platform_name(tok))
            c.mentions_platform = true;
        if (c.i < c.t.size())
        {
            const std::string op = c.t[c.i];
            const auto is_cmp = [&](const std::string& o) {
                return o == "STREQUAL" || o == "EQUAL" || o == "LESS" || o == "GREATER" || o == "LESS_EQUAL" ||
                       o == "GREATER_EQUAL" || o == "VERSION_LESS" || o == "VERSION_GREATER" ||
                       o == "VERSION_EQUAL" || o == "VERSION_LESS_EQUAL" || o == "VERSION_GREATER_EQUAL" ||
                       o == "MATCHES" || o == "IN_LIST" || o == "STRLESS" || o == "STRGREATER" ||
                       o == "PATH_EQUAL";
            };
            if (is_cmp(op) && c.i + 1 < c.t.size())
            {
                const std::string rhs_tok = c.t[c.i + 1];
                c.i += 2;
                const std::string a = value_of(expand(tok));
                const std::string b = op == "MATCHES" ? expand(rhs_tok) : value_of(expand(rhs_tok));
                if (op == "STREQUAL")
                    return a == b ? Tri::Yes : Tri::No;
                if (op == "EQUAL")
                    return std::atof(a.c_str()) == std::atof(b.c_str()) ? Tri::Yes : Tri::No;
                if (op == "LESS")
                    return std::atof(a.c_str()) < std::atof(b.c_str()) ? Tri::Yes : Tri::No;
                if (op == "GREATER")
                    return std::atof(a.c_str()) > std::atof(b.c_str()) ? Tri::Yes : Tri::No;
                if (op == "LESS_EQUAL")
                    return std::atof(a.c_str()) <= std::atof(b.c_str()) ? Tri::Yes : Tri::No;
                if (op == "GREATER_EQUAL")
                    return std::atof(a.c_str()) >= std::atof(b.c_str()) ? Tri::Yes : Tri::No;
                if (op == "IN_LIST")
                {
                    for (const std::string& e : split(get(rhs_tok), ';'))
                        if (e == a)
                            return Tri::Yes;
                    return Tri::No;
                }
                if (op == "MATCHES")
                    return Tri::Maybe;
                if (starts_with(op, "VERSION_"))
                    return Tri::Maybe;
                return Tri::Maybe;
            }
        }
        if (word)
            *word = tok;
        // quoted variable expansion forms like "${X}" arrive already expanded by the caller
        return constant_or_var(tok);
    }

    Tri eval_cond(const CmakeCommand& c, size_t from, bool* mentions_platform) const
    {
        Cond cond;
        for (size_t i = from; i < c.args.size(); ++i)
        {
            if (c.args[i].text.find("$<") != std::string::npos)
                return Tri::Maybe;
            // A quoted argument or ${X} is a value, not a name: leave as written so that
            // constant_or_var() sees the expansion.
            if (c.args[i].quoted || c.args[i].text.find("${") != std::string::npos)
            {
                // An empty value stays empty: constant_or_var() reads it as false, and
                // `"${X}" STREQUAL ""` must not turn into `"0" STREQUAL "0"`.
                cond.t.push_back(expand(c.args[i].text));
            }
            else
                cond.t.push_back(c.args[i].text);
        }
        const Tri r = parse_or(cond);
        if (mentions_platform)
            *mentions_platform = cond.mentions_platform;
        return r;
    }

    //--- control flow ---------------------------------------------------------

    static bool opens_block(const std::string& n)
    {
        return n == "if" || n == "foreach" || n == "while" || n == "function" || n == "macro" || n == "block";
    }
    static bool closes_block(const std::string& n)
    {
        return n == "endif" || n == "endforeach" || n == "endwhile" || n == "endfunction" || n == "endmacro" ||
               n == "endblock";
    }

    // Index of the command that closes the block opened at `at`.
    size_t block_end(const std::vector<CmakeCommand>& cmds, size_t at, size_t end) const
    {
        int depth = 0;
        for (size_t i = at; i < end; ++i)
        {
            if (opens_block(cmds[i].name))
                ++depth;
            else if (closes_block(cmds[i].name))
            {
                if (--depth == 0)
                    return i;
            }
        }
        return end;
    }

    void note_skipped_platform(const std::vector<CmakeCommand>& cmds, size_t b, size_t e)
    {
        for (size_t i = b; i < e && i < cmds.size(); ++i)
            for (const CmakeArg& a : cmds[i].args)
            {
                const std::string v = expand(a.text);
                if (is_source_name(v) && v.find("${") == std::string::npos)
                    info_.skipped_platform.push_back(path_of(v));
            }
    }

    void run(const std::vector<CmakeCommand>& cmds, size_t b, size_t e)
    {
        for (size_t i = b; i < e; ++i)
        {
            const CmakeCommand& c = cmds[i];
            if (c.name == "if")
            {
                const size_t end = block_end(cmds, i, e);
                // branches: [i, ...) split at elseif/else at depth 1
                struct Branch { size_t cond_at; size_t body_b, body_e; bool is_else; };
                std::vector<Branch> branches;
                size_t cur = i;
                int    depth = 0;
                for (size_t k = i; k <= end && k < e; ++k)
                {
                    const std::string& nm = cmds[k].name;
                    if (opens_block(nm))
                        ++depth;
                    else if (closes_block(nm))
                    {
                        --depth;
                        if (depth == 0)
                        {
                            branches.push_back({ cur, cur + 1, k, cmds[cur].name == "else" });
                            break;
                        }
                    }
                    else if (depth == 1 && (nm == "elseif" || nm == "else"))
                    {
                        branches.push_back({ cur, cur + 1, k, cmds[cur].name == "else" });
                        cur = k;
                    }
                }
                bool taken_for_sure = false;
                for (const Branch& br : branches)
                {
                    Tri  t        = Tri::Yes;
                    bool platform = false;
                    if (!br.is_else)
                        t = eval_cond(cmds[br.cond_at], 0, &platform);
                    if (taken_for_sure)
                        t = Tri::No;
                    if (t == Tri::Yes)
                    {
                        run(cmds, br.body_b, br.body_e);
                        taken_for_sure = true;
                    }
                    else if (t == Tri::Maybe)
                        run(cmds, br.body_b, br.body_e);
                    else if (platform)
                        note_skipped_platform(cmds, br.body_b, br.body_e);
                }
                i = end;
                continue;
            }
            if (c.name == "foreach")
            {
                const size_t end = block_end(cmds, i, e);
                std::vector<std::string> a = args(c);
                if (!a.empty())
                {
                    const std::string var = a[0];
                    std::vector<std::string> items;
                    size_t k = 1;
                    if (k < a.size() && a[k] == "IN")
                    {
                        ++k;
                        std::string mode;
                        for (; k < a.size(); ++k)
                        {
                            if (a[k] == "ITEMS" || a[k] == "LISTS" || a[k] == "ZIP_LISTS")
                            {
                                mode = a[k];
                                continue;
                            }
                            if (mode == "LISTS")
                                for (const std::string& p : split(get(a[k]), ';'))
                                {
                                    if (!p.empty())
                                        items.push_back(p);
                                }
                            else if (mode == "ITEMS")
                                items.push_back(a[k]);
                        }
                    }
                    else if (k < a.size() && a[k] == "RANGE")
                        items.clear();
                    else
                        for (; k < a.size(); ++k)
                            items.push_back(a[k]);
                    for (const std::string& it : items)
                    {
                        vars_[var] = it;
                        run(cmds, i + 1, end);
                    }
                }
                i = end;
                continue;
            }
            if (c.name == "while" || c.name == "function" || c.name == "macro" || c.name == "block")
            {
                if (c.name == "function" || c.name == "macro")
                    info_.unknown.push_back(cur_file_ + ":" + std::to_string(c.line) + " " + c.name + "(" +
                                            (c.args.empty() ? "" : c.args[0].text) + ") body skipped");
                i = block_end(cmds, i, e);
                continue;
            }
            command(c);
        }
    }

    //--- commands -------------------------------------------------------------

    void add_unique(std::vector<std::string>& v, const std::string& x)
    {
        if (std::find(v.begin(), v.end(), x) == v.end())
            v.push_back(x);
    }

    void note_file(const std::string& rel)
    {
        const std::string l = lower(rel);
        if (ends_with(l, ".qrc"))
            add_unique(info_.qrc_files, rel);
        else if (ends_with(l, ".ts"))
            add_unique(info_.ts_files, rel);
        else if (is_source_name(rel))
            add_unique(info_.sources, rel);
    }

    void add_component(const std::string& comp)
    {
        std::string c = comp;
        for (const char* pre : { "Qt6::", "Qt5::", "Qt::" })
            if (starts_with(c, pre))
                c = c.substr(std::strlen(pre));
        if (c.empty() || c.find("::") != std::string::npos || c.find('$') != std::string::npos)
            return;
        add_unique(info_.qt_components, c);
    }

    static bool is_keyword(const std::string& a, const std::set<std::string>& kws)
    {
        return kws.count(a) != 0;
    }

    void glob(const CmakeCommand& c, bool recurse)
    {
        std::vector<std::string> a = args(c);
        if (a.size() < 2)
            return;
        const std::string var = a[1];
        fs::path          rel_base;
        bool              has_rel = false;
        std::vector<std::string> pats;
        for (size_t k = 2; k < a.size(); ++k)
        {
            if (a[k] == "CONFIGURE_DEPENDS" || a[k] == "LIST_DIRECTORIES" || a[k] == "FOLLOW_SYMLINKS")
            {
                if (a[k] == "LIST_DIRECTORIES")
                    ++k;
                continue;
            }
            if (a[k] == "RELATIVE" && k + 1 < a.size())
            {
                rel_base = a[++k];
                has_rel  = true;
                continue;
            }
            pats.push_back(a[k]);
        }
        std::vector<std::string> found;
        for (const std::string& pat : pats)
        {
            fs::path pp(pat);
            if (pp.is_relative())
                pp = cur_dir_ / pp;
            pp = pp.lexically_normal();
            const fs::path dir = pp.parent_path();
            const std::string fname_pat = pp.filename().generic_string();
            std::error_code ec;
            if (!fs::is_directory(dir, ec))
                continue;
            const auto match = [&](const std::string& name) {
                // * and ? only
                std::function<bool(size_t, size_t)> m = [&](size_t pi, size_t ni) -> bool {
                    if (pi == fname_pat.size())
                        return ni == name.size();
                    if (fname_pat[pi] == '*')
                    {
                        for (size_t k = ni; k <= name.size(); ++k)
                            if (m(pi + 1, k))
                                return true;
                        return false;
                    }
                    if (ni < name.size() && (fname_pat[pi] == '?' || fname_pat[pi] == name[ni]))
                        return m(pi + 1, ni + 1);
                    return false;
                };
                return m(0, 0);
            };
            const auto consider = [&](const fs::path& f) {
                if (match(f.filename().generic_string()))
                {
                    std::string s = f.generic_string();
                    if (has_rel)
                    {
                        fs::path rb(rel_base);
                        if (rb.is_relative())
                            rb = cur_dir_ / rb;
                        s = f.lexically_relative(rb.lexically_normal()).generic_string();
                    }
                    found.push_back(s);
                }
            };
            if (recurse)
            {
                for (fs::recursive_directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec))
                    if (it->is_regular_file(ec))
                        consider(it->path());
            }
            else
            {
                for (fs::directory_iterator it(dir, ec), end; it != end && !ec; it.increment(ec))
                    if (it->is_regular_file(ec))
                        consider(it->path());
            }
        }
        std::sort(found.begin(), found.end());
        vars_[var] = join(found, ";");
    }

    void command(const CmakeCommand& c)
    {
        const std::string& n = c.name;
        std::vector<std::string> a = args(c);

        if (n == "project")
        {
            if (!a.empty())
            {
                info_.name = a[0];
                vars_["PROJECT_NAME"]       = a[0];
                vars_["CMAKE_PROJECT_NAME"] = a[0];
            }
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (a[k] == "VERSION" && k + 1 < a.size())
                {
                    info_.version = a[++k];
                    vars_["PROJECT_VERSION"] = info_.version;
                    const std::vector<std::string> p = split(info_.version, '.');
                    if (p.size() > 0) vars_["PROJECT_VERSION_MAJOR"] = p[0];
                    if (p.size() > 1) vars_["PROJECT_VERSION_MINOR"] = p[1];
                    if (p.size() > 2) vars_["PROJECT_VERSION_PATCH"] = p[2];
                }
                else if (a[k] == "DESCRIPTION" && k + 1 < a.size())
                    info_.description = a[++k];
                else if (a[k] == "LANGUAGES" || a[k] == "HOMEPAGE_URL")
                    ++k;
            }
            vars_[a.empty() ? "PROJECT_NAME" : a[0] + "_SOURCE_DIR"] = gen(cur_dir_);
            return;
        }
        if (n == "set")
        {
            if (a.empty())
                return;
            if (starts_with(c.args[0].text, "ENV{"))
                return;
            std::vector<std::string> vals;
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (a[k] == "CACHE")
                    break;
                if (a[k] == "PARENT_SCOPE")
                    break;
                vals.push_back(a[k]);
            }
            vars_[a[0]] = join(vals, ";");
            return;
        }
        if (n == "unset")
        {
            if (!a.empty())
                vars_.erase(a[0]);
            return;
        }
        if (n == "option")
        {
            if (!a.empty() && !vars_.count(a[0]))
                vars_[a[0]] = a.size() > 2 ? a[2] : "OFF";
            return;
        }
        if (n == "list")
        {
            if (a.size() < 2)
                return;
            const std::string& op  = a[0];
            const std::string& var = a[1];
            std::vector<std::string> cur;
            for (const std::string& p : split(get(var), ';'))
                if (!p.empty())
                    cur.push_back(p);
            if (op == "APPEND")
                for (size_t k = 2; k < a.size(); ++k)
                    cur.push_back(a[k]);
            else if (op == "PREPEND")
                cur.insert(cur.begin(), a.begin() + 2, a.end());
            else if (op == "REMOVE_ITEM")
            {
                for (size_t k = 2; k < a.size(); ++k)
                    cur.erase(std::remove(cur.begin(), cur.end(), a[k]), cur.end());
            }
            else if (op == "REMOVE_DUPLICATES")
            {
                std::vector<std::string> u;
                for (const std::string& p : cur)
                    if (std::find(u.begin(), u.end(), p) == u.end())
                        u.push_back(p);
                cur = u;
            }
            else if (op == "LENGTH" && a.size() > 2)
            {
                vars_[a[2]] = std::to_string(cur.size());
                return;
            }
            else if (op == "GET" && a.size() > 3)
            {
                // list(GET var idx... out): negative indexes count from the end.
                std::vector<std::string> got;
                for (size_t k = 2; k + 1 < a.size(); ++k)
                {
                    long idx = std::atol(a[k].c_str());
                    if (idx < 0)
                        idx += (long)cur.size();
                    if (idx >= 0 && (size_t)idx < cur.size())
                        got.push_back(cur[(size_t)idx]);
                }
                vars_[a.back()] = join(got, ";");
                return;
            }
            else
                return;
            vars_[var] = join(cur, ";");
            return;
        }
        if (n == "string")
        {
            if (a.size() < 2)
                return;
            const std::string& op = a[0];
            if (op == "PREPEND" && a.size() >= 3)
                vars_[a[1]] = join(std::vector<std::string>(a.begin() + 2, a.end()), "") + get(a[1]);
            else if (op == "APPEND" && a.size() >= 3)
                vars_[a[1]] = get(a[1]) + join(std::vector<std::string>(a.begin() + 2, a.end()), "");
            else if (op == "CONCAT" && a.size() >= 3)
                vars_[a[1]] = join(std::vector<std::string>(a.begin() + 2, a.end()), "");
            else if (op == "REPLACE" && a.size() >= 5)
                vars_[a[3]] = replace_all(join(std::vector<std::string>(a.begin() + 4, a.end()), ""), a[1], a[2]);
            else if (op == "TOLOWER" && a.size() >= 3)
                vars_[a[2]] = lower(a[1]);
            else if (op == "TOUPPER" && a.size() >= 3)
            {
                std::string u = a[1];
                for (char& ch : u)
                    ch = (char)std::toupper((unsigned char)ch);
                vars_[a[2]] = u;
            }
            else if (op == "STRIP" && a.size() >= 3)
                vars_[a[2]] = trim(a[1]);
            return;
        }
        if (n == "get_filename_component")
        {
            if (a.size() >= 3)
            {
                fs::path p(a[1]);
                if (p.is_relative())
                    p = cur_dir_ / p;
                p = p.lexically_normal();
                const std::string& mode = a[2];
                if (mode == "DIRECTORY" || mode == "PATH")
                    vars_[a[0]] = gen(p.parent_path());
                else if (mode == "NAME")
                    vars_[a[0]] = p.filename().generic_string();
                else if (mode == "NAME_WE" || mode == "EXT")
                {
                    // CMake cuts at the FIRST dot: foo.tar.gz is "foo" and ".tar.gz".
                    const std::string nm  = p.filename().generic_string();
                    const size_t      dot = nm.find('.');
                    if (mode == "NAME_WE")
                        vars_[a[0]] = dot == std::string::npos ? nm : nm.substr(0, dot);
                    else
                        vars_[a[0]] = dot == std::string::npos ? std::string() : nm.substr(dot);
                }
                else
                    vars_[a[0]] = gen(p);
            }
            return;
        }
        if (n == "file")
        {
            if (!a.empty() && a[0] == "GLOB")
                glob(c, false);
            else if (!a.empty() && a[0] == "GLOB_RECURSE")
                glob(c, true);
            return;
        }
        if (n == "find_package")
        {
            if (a.empty())
                return;
            if (a[0] == "Qt6" || a[0] == "Qt5" || a[0] == "Qt")
            {
                static const std::set<std::string> kws = { "REQUIRED", "QUIET", "NO_MODULE", "CONFIG", "EXACT",
                                                          "COMPONENTS", "OPTIONAL_COMPONENTS", "NAMES",
                                                          "GLOBAL", "MODULE" };
                bool in_comps = false;
                bool any_kw   = false;
                for (size_t k = 1; k < a.size(); ++k)
                {
                    if (a[k] == "COMPONENTS" || a[k] == "OPTIONAL_COMPONENTS")
                    {
                        in_comps = true;
                        any_kw   = true;
                        continue;
                    }
                    if (kws.count(a[k]))
                    {
                        if (a[k] == "REQUIRED")
                            in_comps = true;
                        continue;
                    }
                    if (std::isdigit((unsigned char)a[k][0]))
                        continue;   // a version
                    if (in_comps || any_kw)
                        add_component(a[k]);
                    else if (a[0] != "Qt")
                        add_component(a[k]);
                }
            }
            return;
        }
        if (n == "qt_add_executable" || n == "add_executable" || n == "qt_add_library" || n == "add_library")
        {
            if (a.empty())
                return;
            const bool exe = n.find("executable") != std::string::npos;
            if (exe && info_.exe_target.empty())
                info_.exe_target = a[0];
            if (exe || info_.exe_target == a[0] || n == "qt_add_library" || n == "add_library")
                for (size_t k = 1; k < a.size(); ++k)
                {
                    if (a[k] == "WIN32" || a[k] == "MACOSX_BUNDLE" || a[k] == "STATIC" || a[k] == "SHARED" ||
                        a[k] == "OBJECT" || a[k] == "INTERFACE" || a[k] == "MANUAL_FINALIZATION" ||
                        a[k] == "EXCLUDE_FROM_ALL" || a[k] == "IMPORTED" || a[k] == "MODULE")
                        continue;
                    note_file(path_of(a[k]));
                }
            return;
        }
        if (n == "qt_add_qml_module")
        {
            static const std::set<std::string> multi = {
                "SOURCES", "QML_FILES", "RESOURCES", "IMPORTS", "OPTIONAL_IMPORTS", "DEFAULT_IMPORTS",
                "DEPENDENCIES", "IMPORT_PATH", "PAST_MAJOR_VERSIONS", "OUTPUT_TARGETS" };
            static const std::set<std::string> single = {
                "URI", "VERSION", "PLUGIN_TARGET", "OUTPUT_DIRECTORY", "RESOURCE_PREFIX", "CLASS_NAME",
                "TYPEINFO", "TARGET_PATH", "NO_GENERATE_PLUGIN_SOURCE", "GENERATE_PLUGIN_SOURCE" };
            std::string mode;
            for (size_t k = 1; k < a.size(); ++k)
            {
                const std::string& t = a[k];
                if (single.count(t))
                {
                    if (t == "URI" && k + 1 < a.size())
                        info_.qml_uri = a[k + 1];
                    if (t == "VERSION" && k + 1 < a.size())
                        info_.qml_version = a[k + 1];
                    ++k;
                    mode.clear();
                    continue;
                }
                if (multi.count(t))
                {
                    mode = t;
                    continue;
                }
                {
                    // a flag such as DISCARD_QML_CONTENTS, STATIC, NO_PLUGIN ends the list before it
                    bool flag = t.size() >= 3;
                    for (const char ch : t)
                        flag = flag && (std::isupper((unsigned char)ch) || std::isdigit((unsigned char)ch) || ch == '_');
                    if (flag)
                    {
                        mode.clear();
                        continue;
                    }
                }
                if (mode.empty())
                    continue;
                if (mode == "QML_FILES")
                    add_unique(info_.qml_files, path_of(t));
                else if (mode == "SOURCES")
                    note_file(path_of(t));
                else if (mode == "RESOURCES")
                    add_unique(info_.qml_resources, path_of(t));
            }
            return;
        }
        if (n == "target_sources")
        {
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (a[k] == "PRIVATE" || a[k] == "PUBLIC" || a[k] == "INTERFACE" || a[k] == "FILE_SET" ||
                    a[k] == "BASE_DIRS" || a[k] == "FILES" || a[k] == "TYPE")
                    continue;
                note_file(path_of(a[k]));
            }
            return;
        }
        if (n == "qt_add_resources" || n == "qt5_add_resources" || n == "qt6_add_resources")
        {
            for (size_t k = 0; k < a.size(); ++k)
                if (ends_with(lower(a[k]), ".qrc"))
                    add_unique(info_.qrc_files, path_of(a[k]));
            return;
        }
        if (n == "qt_add_translations" || n == "qt_add_lupdate" || n == "qt6_add_translations")
        {
            bool ts = false;
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (a[k] == "TS_FILES")
                {
                    ts = true;
                    continue;
                }
                if (a[k].size() && std::isupper((unsigned char)a[k][0]) && a[k].find('.') == std::string::npos &&
                    a[k].find('/') == std::string::npos)
                {
                    ts = false;
                    continue;
                }
                if (ts)
                    add_unique(info_.ts_files, path_of(a[k]));
            }
            return;
        }
        if (n == "set_source_files_properties")
        {
            std::vector<std::string> files;
            size_t k = 0;
            for (; k < a.size() && a[k] != "PROPERTIES"; ++k)
                files.push_back(path_of(a[k]));
            for (++k; k + 1 < a.size(); k += 2)
                if (a[k] == "QT_QML_SINGLETON_TYPE" && is_true_constant(a[k + 1]))
                    for (const std::string& f : files)
                        info_.singletons.insert(f);
            return;
        }
        if (n == "set_target_properties")
        {
            size_t k = 0;
            while (k < a.size() && a[k] != "PROPERTIES")
                ++k;
            for (++k; k + 1 < a.size(); k += 2)
                if (a[k] == "QT_ANDROID_PACKAGE_SOURCE_DIR")
                    info_.android_pkg_dir = path_of(a[k + 1]);
            return;
        }
        if (n == "target_link_libraries")
        {
            for (size_t k = 1; k < a.size(); ++k)
            {
                if (a[k] == "PRIVATE" || a[k] == "PUBLIC" || a[k] == "INTERFACE")
                    continue;
                add_unique(info_.link_libs, a[k]);
                if (starts_with(a[k], "Qt6::") || starts_with(a[k], "Qt5::"))
                    add_component(a[k]);
            }
            return;
        }
        if (n == "include_directories" || n == "target_include_directories")
        {
            for (size_t k = (n == "target_include_directories" ? 1 : 0); k < a.size(); ++k)
            {
                if (a[k] == "PRIVATE" || a[k] == "PUBLIC" || a[k] == "INTERFACE" || a[k] == "SYSTEM" ||
                    a[k] == "BEFORE" || a[k] == "AFTER")
                    continue;
                add_unique(info_.include_dirs, path_of(a[k]));
            }
            return;
        }
        if (n == "target_compile_definitions" || n == "add_compile_definitions")
        {
            for (size_t k = (n == "target_compile_definitions" ? 1 : 0); k < a.size(); ++k)
            {
                if (a[k] == "PRIVATE" || a[k] == "PUBLIC" || a[k] == "INTERFACE")
                    continue;
                add_unique(info_.defines, a[k]);
            }
            return;
        }
        if (n == "add_subdirectory")
        {
            if (a.empty())
                return;
            fs::path d(a[0]);
            if (d.is_relative())
                d = cur_dir_ / d;
            d = fs::weakly_canonical(d);
            const std::string rel = path_of(a[0]);
            std::error_code   ec;
            const fs::path    cm = d / "CMakeLists.txt";
            const fs::path    r  = d.lexically_relative(root_);
            const bool inside = !r.empty() && *r.begin() != "..";
            add_unique(info_.subdirs, rel);
            if (inside && fs::exists(cm, ec))
            {
                // Evaluate it into a scratch info; its sources are the app's own only when it
                // is Qt code (it names a Qt target or module), otherwise it is a vendored library.
                CmakeInfo scratch;
                Evaluator sub(root_, scratch);
                sub.vars_  = vars_;
                sub.depth_ = depth_;   // a directory that adds itself again ends at run_file's limit
                sub.run_file(cm, d);
                std::string text;
                read_text(cm, text);
                const bool qt_code = text.find("qt_add_") != std::string::npos || text.find("Qt6::") != std::string::npos ||
                                     text.find("Qt5::") != std::string::npos || text.find("AUTOMOC") != std::string::npos ||
                                     text.find("find_package(Qt") != std::string::npos;
                if (qt_code)
                {
                    for (const std::string& s : scratch.sources) add_unique(info_.sources, s);
                    for (const std::string& s : scratch.qml_files) add_unique(info_.qml_files, s);
                    for (const std::string& s : scratch.qrc_files) add_unique(info_.qrc_files, s);
                    for (const std::string& s : scratch.ts_files) add_unique(info_.ts_files, s);
                    for (const std::string& s : scratch.qt_components) add_unique(info_.qt_components, s);
                    for (const std::string& s : scratch.include_dirs) add_unique(info_.include_dirs, s);
                    for (const std::string& s : scratch.singletons) info_.singletons.insert(s);
                    for (const std::string& s : scratch.defines) add_unique(info_.defines, s);
                    if (info_.qml_uri.empty())
                        info_.qml_uri = scratch.qml_uri;
                }
                else
                    external_dirs.insert(rel);
            }
            else if (!inside)
                external_dirs.insert(gen(d));
            return;
        }
        if (n == "include")
        {
            if (a.empty())
                return;
            fs::path f(a[0]);
            if (f.is_relative())
                f = cur_dir_ / f;
            std::error_code ec;
            if (!f.has_extension())
                return;   // a module name: GNUInstallDirs, ...
            f = fs::weakly_canonical(f);
            const fs::path r = f.lexically_relative(root_);
            if (!r.empty() && *r.begin() != "..")
            {
                if (fs::exists(f, ec))
                    run_file(f, cur_dir_);
            }
            return;
        }
        if (n == "qt_standard_project_setup" || n == "cmake_minimum_required" || n == "cmake_policy" ||
            n == "qt_policy" || n == "message" || n == "install" || n == "set_property" ||
            n == "target_compile_options" || n == "target_link_options" || n == "add_custom_command" ||
            n == "add_custom_target" || n == "qt_import_plugins" || n == "qt_finalize_target" ||
            n == "find_program" || n == "find_library" || n == "find_path" || n == "configure_file" ||
            n == "execute_process" || n == "math" || n == "separate_arguments" || n == "enable_testing" ||
            n == "add_test" || n == "add_dependencies" || n == "add_definitions" || n == "link_directories" ||
            n == "link_libraries" || n == "mark_as_advanced" || n == "set_directory_properties" ||
            n == "target_precompile_headers" || n == "target_compile_features" || n == "qt_android_generate_deployment_settings" ||
            n == "qt_android_add_apk_target" || n == "qt_generate_deploy_qml_app_script" || n == "qt_deploy_qml_imports" ||
            n == "qt_add_android_permission" || n == "qt_add_ios_ffmpeg_libraries" || n == "get_property" ||
            n == "get_target_property" || n == "cmake_path" || n == "return" || n == "break" || n == "continue" ||
            n == "include_guard" || n == "find_file" || n == "check_cxx_source_compiles" || n == "export" ||
            n == "qt_generate_deploy_app_script" || n == "set_tests_properties" || n == "source_group")
            return;

        info_.unknown.push_back(cur_file_ + ":" + std::to_string(c.line) + " " + n);
    }
};

} // namespace

CmakeInfo read_cmake(const fs::path& root, bool& ok)
{
    CmakeInfo info;
    const fs::path cm = root / "CMakeLists.txt";
    std::error_code ec;
    ok = fs::exists(cm, ec);
    if (!ok)
        return info;
    Evaluator ev(root, info);
    ev.run_file(cm, root);
    info.vars = ev.vars();
    for (const std::string& d : ev.external_dirs)
        info.subdirs.push_back("external:" + d);
    return info;
}

} // namespace qt2dil
