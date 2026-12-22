// qt2dil - the project reader and the DIL skeleton writer; see qt2dil_project.h.
#include "qt2dil_project.h"

#include <algorithm>
#include <cctype>
#include <functional>
#include <regex>
#include <set>

#include "dil_loader.h"
#include "dil_sema.h"

namespace qt2dil {

namespace ld = dilc::ld;

namespace {

bool skip_dir_name(const std::string& n)
{
    const std::string l = lower(n);
    return l.empty() || l[0] == '.' || starts_with(l, "build") || starts_with(l, "release") ||
           starts_with(l, "debug") || starts_with(l, "cmake-build") || l == "node_modules" || l == "out" ||
           l == "__pycache__" || starts_with(l, "android-build-") || ends_with(l, "-build");
}

// Every file under `root` (relative, generic) that `want` accepts, skipping build trees.
std::vector<std::string> scan_files(const fs::path& root, const std::function<bool(const fs::path&)>& want)
{
    std::vector<std::string> out;
    std::error_code          ec;
    for (fs::recursive_directory_iterator it(root, fs::directory_options::skip_permission_denied, ec), end;
         it != end && !ec; it.increment(ec))
    {
        if (it->is_directory(ec))
        {
            if (skip_dir_name(it->path().filename().string()) ||
                fs::exists(it->path() / "CMakeCache.txt", ec))
                it.disable_recursion_pending();
            continue;
        }
        if (it->is_regular_file(ec) && want(it->path()))
            out.push_back(rel_to(it->path(), root));
    }
    std::sort(out.begin(), out.end());
    return out;
}

void add_unique(std::vector<std::string>& v, const std::string& x)
{
    if (std::find(v.begin(), v.end(), x) == v.end())
        v.push_back(x);
}

std::string attr(const std::string& tag, const std::string& name)
{
    const std::regex re(name + "\\s*=\\s*\"([^\"]*)\"");
    std::smatch      m;
    if (std::regex_search(tag, m, re))
        return m[1];
    return "";
}

std::string normalize_prefix(std::string p)
{
    if (p.empty() || p[0] != '/')
        p = "/" + p;
    while (p.size() > 1 && p.back() == '/')
        p.pop_back();
    return p;
}

//--- main.cpp ----------------------------------------------------------------

std::string unquote(std::string s)
{
    s = trim(s);
    // QStringLiteral("x"), QLatin1String("x"), QString("x"), u"x"_s
    static const std::regex wrap("^(?:QStringLiteral|QLatin1String|QString|QLatin1StringView|QUtf8StringView)\\s*\\((.*)\\)$");
    std::smatch m;
    while (std::regex_match(s, m, wrap))
        s = trim(m[1]);
    if (s.size() >= 2 && s.front() == 'u' && s[1] == '"')
        s = s.substr(1);
    if (ends_with(s, "_s"))
        s = s.substr(0, s.size() - 2);
    if (s.size() >= 2 && s.front() == '"' && s.back() == '"')
        return s.substr(1, s.size() - 2);
    return s;
}

MainInfo scan_main(const std::string& rel, const std::string& text)
{
    MainInfo mi;
    mi.found = true;
    mi.path  = rel;
    const std::vector<CTok> t = lex_cxx(text);
    // find `main (`
    size_t body_b = 0, body_e = 0;
    for (size_t i = 0; i + 1 < t.size(); ++i)
        if (t[i].kind == CK::Ident && t[i].text == "main" && t[i + 1].text == "(")
        {
            size_t j = i + 1;
            int    d = 0;
            for (; j < t.size(); ++j)
            {
                if (t[j].text == "(") ++d;
                else if (t[j].text == ")" && --d == 0) break;
            }
            ++j;
            while (j < t.size() && t[j].text != "{" && t[j].text != ";")
                ++j;
            if (j < t.size() && t[j].text == "{")
            {
                body_b = j + 1;
                d      = 1;
                size_t k = j + 1;
                for (; k < t.size() && d > 0; ++k)
                {
                    if (t[k].kind != CK::Punct) continue;
                    if (t[k].text == "{") ++d;
                    else if (t[k].text == "}") --d;
                }
                body_e = k - 1;
            }
            break;
        }
    if (body_e <= body_b)
    {
        mi.found = false;
        return mi;
    }

    // statements: split at `;` at depth 0 and at `}` that closes a block; preprocessor lines are
    // their own (skipped) items
    std::string cur;
    int         cur_line = 0;
    int         d        = 0;
    std::vector<std::pair<std::string, int>> stmts;
    const auto flush = [&]() {
        const std::string s = trim(cur);
        if (!s.empty())
            stmts.push_back({ s, cur_line });
        cur.clear();
        cur_line = 0;
    };
    for (size_t k = body_b; k < body_e; ++k)
    {
        const CTok& x = t[k];
        if (x.kind == CK::Preproc)
            continue;
        if (cur.empty())
            cur_line = x.line;
        if (!cur.empty() && t[k - 1].end != x.off)
            cur += ' ';
        cur += x.text;
        if (x.kind == CK::Punct)
        {
            if (x.text == "(" || x.text == "[" || x.text == "{") ++d;
            else if (x.text == ")" || x.text == "]" || x.text == "}")
            {
                --d;
                if (x.text == "}" && d == 0)
                    flush();
            }
            else if (x.text == ";" && d == 0)
                flush();
        }
    }
    flush();

    static const std::regex re_set("\\.\\s*(setApplicationName|setApplicationDisplayName|setOrganizationName|"
                                   "setOrganizationDomain|setApplicationVersion)\\s*\\((.*)\\)\\s*;?$");
    static const std::regex re_ctor("^(?:const\\s+)?(?:Q(?:Gui|Core|)Application)\\s+(\\w+)\\s*\\(");
    static const std::regex re_engine("^(?:Q)?QmlApplicationEngine\\s+(\\w+)\\s*;?$|^QQmlApplicationEngine\\s+(\\w+)");
    static const std::regex re_font("addApplicationFont\\s*\\((.*)\\)");
    static const std::regex re_env("qputenv\\s*\\(\\s*\"([^\"]*)\"");
    static const std::regex re_load("\\.\\s*load\\s*\\(\\s*(?:QUrl\\s*\\()?\\s*(.*?)\\)?\\s*\\)\\s*;?$");
    static const std::regex re_module("loadFromModule\\s*\\(\\s*(.*)\\)\\s*;?$");

    for (const auto& st : stmts)
    {
        const std::string& s = st.first;
        std::smatch        m;
        if (std::regex_search(s, m, re_set))
        {
            const std::string v = trim(m[2]);
            if (m[1] == "setApplicationName") mi.app_name = unquote(v);
            else if (m[1] == "setApplicationDisplayName") mi.display_name = unquote(v);
            else if (m[1] == "setOrganizationName") mi.org_name = unquote(v);
            else if (m[1] == "setOrganizationDomain") mi.org_domain = unquote(v);
            else if (m[1] == "setApplicationVersion") mi.version_expr = v;
            continue;
        }
        if (std::regex_search(s, m, re_ctor) && s.find("engine") == std::string::npos)
        {
            std::smatch mm;
            static const std::regex cls("(Q(?:Gui|Core|)Application)");
            if (std::regex_search(s, mm, cls))
                mi.app_class = mm[1];
            continue;
        }
        if (std::regex_search(s, m, std::regex("QQmlApplicationEngine\\s+(\\w+)")))
        {
            mi.engine_var = m[1];
            continue;
        }
        if (s.find("objectCreationFailed") != std::string::npos || s.find("return app.exec") != std::string::npos ||
            s.find("return a.exec") != std::string::npos || s.find(".exec()") != std::string::npos ||
            s.find("QCoreApplication::exit") != std::string::npos)
            continue;
        if (std::regex_search(s, m, re_font))
        {
            const std::string v = trim(m[1]);
            mi.fonts.push_back(unquote(v));
            continue;
        }
        if (std::regex_search(s, m, re_env))
        {
            mi.envs.push_back(m[1]);
            continue;
        }
        if (std::regex_search(s, m, re_module))
        {
            const std::vector<std::string> a = split(m[1], ',');
            if (a.size() >= 2)
            {
                mi.root_uri  = unquote(a[0]);
                mi.root_type = unquote(a[1]);
            }
            continue;
        }
        if (s.find("engine") != std::string::npos && std::regex_search(s, m, re_load) &&
            s.find("rootContext") == std::string::npos)
        {
            mi.root_url = unquote(trim(m[1]));
            continue;
        }
        if (s.find("setContextProperty") != std::string::npos || s.find("qmlRegister") != std::string::npos ||
            s.find("rootContext") != std::string::npos && s.find("=") == std::string::npos)
            continue;   // the surface scan records these as registrations
        if (s.find(".setFont") != std::string::npos)
        {
            mi.font_set = s;
            continue;
        }
        if (s.find("setWindowIcon") != std::string::npos || s.find("setHighDpiScaleFactorRoundingPolicy") != std::string::npos ||
            s.find("QQuickStyle") != std::string::npos || s.find("setAttribute") != std::string::npos)
            continue;   // what DIL does itself
        mi.unhandled.push_back({ s, st.second });
    }
    return mi;
}

// Includes that `file` names with quotes, resolved against its directory, the include directories
// and the project root.
std::vector<std::string> local_includes(const fs::path& root, const std::string& rel, const CmakeInfo& cm,
                                        const std::string& text, const std::vector<std::string>& all_headers)
{
    std::vector<std::string> out;
    const std::vector<CTok>  t = lex_cxx(text);
    for (const CTok& x : t)
    {
        if (x.kind != CK::Preproc)
            continue;
        const size_t q = x.text.find("include");
        if (q == std::string::npos)
            continue;
        const size_t b = x.text.find('"', q);
        if (b == std::string::npos)
            continue;
        const size_t e = x.text.find('"', b + 1);
        if (e == std::string::npos)
            continue;
        const std::string name = x.text.substr(b + 1, e - b - 1);
        std::vector<fs::path> cands;
        cands.push_back(fs::path(root) / fs::path(rel).parent_path() / name);
        for (const std::string& d : cm.include_dirs)
            cands.push_back(fs::path(root) / d / name);
        cands.push_back(fs::path(root) / name);
        cands.push_back(fs::path(root) / "src" / name);
        bool found = false;
        for (const fs::path& c : cands)
        {
            std::error_code ec;
            if (fs::is_regular_file(c, ec))
            {
                out.push_back(rel_to(c, root));
                found = true;
                break;
            }
        }
        if (!found && !name.empty())
        {
            // the build found it through an -I path this reader does not know: any header of the project ending in the name
            const std::string tail = "/" + gen(fs::path(name));
            std::string       best;
            for (const std::string& h : all_headers)
                if (h == gen(fs::path(name)) || ends_with(h, tail))
                {
                    if (best.empty())
                        best = h;
                    // prefer the one that shares the most leading directories with the includer
                    else
                    {
                        const auto common = [&](const std::string& a) {
                            size_t n = 0;
                            while (n < a.size() && n < rel.size() && a[n] == rel[n])
                                ++n;
                            return n;
                        };
                        if (common(h) > common(best))
                            best = h;
                    }
                }
            if (!best.empty())
                out.push_back(best);
        }
    }
    return out;
}

} // namespace

//-----------------------------------------------------------------------------
// .qrc
//-----------------------------------------------------------------------------

std::vector<QrcEntry> read_qrc(const fs::path& in_dir, const std::string& qrc_rel)
{
    std::vector<QrcEntry> out;
    std::string           text;
    if (!read_text(in_dir / qrc_rel, text))
        return out;
    std::string prefix = "/";
    const fs::path qdir = (in_dir / qrc_rel).parent_path();
    const std::regex tag("<(/?)(qresource|file)\\b([^>]*)>([^<]*)");
    for (std::sregex_iterator it(text.begin(), text.end(), tag), end; it != end; ++it)
    {
        const std::smatch& m = *it;
        if (m[2] == "qresource")
        {
            if (m[1] == "/")
                prefix = "/";
            else
                prefix = normalize_prefix(attr(m[3], "prefix"));
        }
        else if (m[2] == "file" && m[1] != "/")
        {
            QrcEntry e;
            e.qrc   = qrc_rel;
            e.prefix = prefix;
            e.alias = attr(m[3], "alias");
            const std::string f = trim(m[4]);
            if (f.empty())
                continue;
            const fs::path full = (qdir / f).lexically_normal();
            e.file     = rel_to(full, in_dir);
            e.res_path = (prefix == "/" ? "" : prefix) + "/" + (e.alias.empty() ? gen(fs::path(f)) : e.alias);
            std::error_code ec;
            e.exists = fs::exists(full, ec);
            out.push_back(e);
        }
    }
    return out;
}

//-----------------------------------------------------------------------------
// The project
//-----------------------------------------------------------------------------

const QmlUnit* Project::unit_by_type(const std::string& type) const
{
    for (const QmlUnit& u : units)
        if (u.type == type || u.orig_type == type)
            return &u;
    return nullptr;
}

const QmlUnit* Project::unit_by_src(const std::string& src) const
{
    for (const QmlUnit& u : units)
        if (u.src == src)
            return &u;
    return nullptr;
}

Project read_project(const Options& opt, Report& rep)
{
    Project p;
    p.in_dir = fs::weakly_canonical(opt.in_dir);
    p.cmake  = read_cmake(p.in_dir, p.cmake_ok);

    // A super-project -- its CMakeLists.txt builds something else, and the Qt Quick app is one directory down -- is
    // read from the app's own directory.
    if (p.cmake_ok && p.cmake.exe_target.empty() && p.cmake.qml_files.empty())
    {
        std::vector<std::string> apps;
        std::error_code ec;
        for (fs::recursive_directory_iterator it(p.in_dir, fs::directory_options::skip_permission_denied, ec), end; it != end && !ec;
             it.increment(ec))
        {
            if (it->is_directory(ec))
            {
                if (skip_dir_name(it->path().filename().string()) || fs::exists(it->path() / "CMakeCache.txt", ec))
                    it.disable_recursion_pending();
                continue;
            }
            if (it->path().filename() != "CMakeLists.txt" || it->path().parent_path() == p.in_dir)
                continue;
            std::string text;
            if (read_text(it->path(), text) && text.find("qt_add_qml_module") != std::string::npos &&
                (text.find("qt_add_executable") != std::string::npos || text.find("add_executable") != std::string::npos))
                apps.push_back(rel_to(it->path().parent_path(), p.in_dir));
        }
        std::string pick;
        if (apps.size() == 1)
            pick = apps[0];
        else
            for (const std::string& a : apps)
                if (lower(a).find("android") != std::string::npos)
                    pick = a;
        if (!pick.empty())
        {
            rep.note("project", "CMakeLists.txt", 0,
                     "the top-level CMakeLists.txt builds no Qt Quick app; the app is in '" + pick + "', which is converted (C++ outside it, such as sibling libraries, is not)");
            p.in_dir = fs::weakly_canonical(p.in_dir / pick);
            p.cmake  = read_cmake(p.in_dir, p.cmake_ok);
        }
    }

    const CmakeInfo& cm = p.cmake;
    if (!p.cmake_ok)
        rep.note("project", "CMakeLists.txt", 0,
                 "no CMakeLists.txt in the project directory: file lists come from scanning the tree");
    for (const std::string& u : cm.unknown)
        rep.note("cmake", "", 0, "CMake not followed: " + u);
    for (const std::string& s : cm.skipped_platform)
        rep.note("cmake", s, 0, "listed only for a platform other than Android: left out");

    // names
    p.name = cm.name.empty() ? p.in_dir.filename().string() : cm.name;
    {
        std::string n;
        for (const char c : p.name)
            n += (std::isalnum((unsigned char)c) || c == '_') ? c : '_';
        p.name = n;
        if (!p.name.empty() && std::isdigit((unsigned char)p.name[0]))
            p.name = "app_" + p.name;
    }
    const auto var = [&](const char* n) {
        const auto it = cm.vars.find(n);
        return it == cm.vars.end() ? std::string() : it->second;
    };
    p.version     = !cm.version.empty() ? cm.version : (!var("APP_VERSION").empty() ? var("APP_VERSION") : "1.0.0");
    p.app_id      = var("APP_ID");
    p.description = cm.description;
    p.components.insert(cm.qt_components.begin(), cm.qt_components.end());
    for (const std::string& d : cm.subdirs)
        if (starts_with(d, "external:"))
            p.external_dirs.push_back(d.substr(9));

    // .qrc
    std::vector<std::string> qrcs = cm.qrc_files;
    {
        const std::vector<std::string> found = scan_files(p.in_dir, [](const fs::path& f) { return f.extension() == ".qrc"; });
        for (const std::string& f : found)
            add_unique(qrcs, f);
    }
    for (const std::string& q : qrcs)
    {
        const std::vector<QrcEntry> es = read_qrc(p.in_dir, q);
        p.qrc.insert(p.qrc.end(), es.begin(), es.end());
        rep.file(q).kind = "qrc";
    }

    // QML and JS files
    std::vector<std::string> qml = cm.qml_files;
    for (const QrcEntry& e : p.qrc)
        if (e.exists && (ends_with(lower(e.file), ".qml") || ends_with(lower(e.file), ".js")))
            add_unique(qml, e.file);
    if (qml.empty())
    {
        const std::vector<std::string> found = scan_files(p.in_dir, [](const fs::path& f) {
            const std::string e = lower(f.extension().string());
            return e == ".qml";
        });
        for (const std::string& f : found)
            qml.push_back(f);
        if (!found.empty())
            rep.note("project", "", 0, "no QML file list in CMake or .qrc: " + std::to_string(found.size()) +
                                           " .qml files found by scanning the tree");
    }
    // JS files next to the QML (imports `import "x.js" as X`) are discovered by the QML pass.
    std::set<std::string> seen_stems;
    std::map<std::string, int> snake_used;
    for (const std::string& f : qml)
    {
        std::error_code ec;
        if (!fs::is_regular_file(p.in_dir / f, ec))
        {
            rep.note("project", f, 0, "listed in the build but missing on disk");
            continue;
        }
        QmlUnit u;
        u.src       = f;
        u.js        = ends_with(lower(f), ".js");
        u.orig_type = fs::path(f).stem().string();
        u.type      = u.orig_type;
        std::string text;
        read_text(p.in_dir / f, text);
        u.singleton = cm.singletons.count(f) != 0;
        if (!u.singleton && !u.js)
        {
            static const std::regex ps("(^|\\n)\\s*pragma\\s+Singleton\\b");
            u.singleton = std::regex_search(text, ps);
        }
        if (u.js)
        {
            if (u.type.empty() || !std::isupper((unsigned char)u.type[0]))
                u.type = pascal_case(u.type);
        }
        p.units.push_back(u);
    }

    // qmldir: `singleton Name 1.0 File.qml`, `Name 1.0 File.qml`
    {
        const std::vector<std::string> qd = scan_files(p.in_dir, [](const fs::path& f) { return f.filename() == "qmldir"; });
        for (const std::string& f : qd)
        {
            std::string text;
            read_text(p.in_dir / f, text);
            for (const std::string& line : split_lines(text))
            {
                std::vector<std::string> w;
                for (const std::string& s : split(trim(line), ' '))
                    if (!s.empty())
                        w.push_back(s);
                if (w.empty() || w[0] == "module" || w[0] == "plugin" || w[0][0] == '#' || w[0] == "typeinfo" ||
                    w[0] == "depends" || w[0] == "import" || w[0] == "optional")
                    continue;
                const bool single = w[0] == "singleton";
                if (single)
                    w.erase(w.begin());
                if (w.size() < 2)
                    continue;
                const std::string file = w.back();
                if (!ends_with(file, ".qml"))
                    continue;
                for (QmlUnit& u : p.units)
                    if (fs::path(u.src).filename() == file)
                    {
                        u.singleton = u.singleton || single;
                        if (w[0] != u.orig_type && !std::isdigit((unsigned char)w[0][0]))
                            u.type = w[0];
                    }
            }
        }
    }

    // collisions with elements and controls DIL already has, and between files
    {
        std::set<std::string> taken;
        for (const std::string& c : ld::control_names())
            taken.insert(c);
        for (QmlUnit& u : p.units)
        {
            if (u.js)
                continue;
            std::string t = u.type;
            if (dilc::runtime_class(t) || taken.count(t) || t == "Item" || t == "Theme")
            {
                std::string alt = "App" + t;
                while (dilc::runtime_class(alt) || taken.count(alt))
                    alt += "Item";
                rep.note("builtin-collision", u.src, 0,
                         "component '" + t + "' is a built-in element or control name in DIL: renamed '" + alt + "'");
                u.type = alt;
            }
        }
        std::set<std::string> used;
        for (QmlUnit& u : p.units)
        {
            std::string base = snake_case(u.type);
            std::string stem = base;
            int         n    = 2;
            while (used.count(stem))
                stem = base + "_" + std::to_string(n++);
            used.insert(stem);
            u.dst = "ui/" + stem + ".dil";
        }
    }

    // main.cpp
    {
        std::string main_rel;
        for (const std::string& s : cm.sources)
            if (fs::path(s).filename() == "main.cpp")
                main_rel = s;
        if (main_rel.empty())
            for (const std::string& s : cm.sources)
            {
                std::string text;
                if (ends_with(s, ".cpp") && read_text(p.in_dir / s, text) &&
                    std::regex_search(text, std::regex("\\bint\\s+main\\s*\\(")))
                {
                    main_rel = s;
                    break;
                }
            }
        if (main_rel.empty() && fs::exists(p.in_dir / "main.cpp"))
            main_rel = "main.cpp";
        if (!main_rel.empty())
        {
            std::string text;
            read_text(p.in_dir / main_rel, text);
            p.main = scan_main(main_rel, text);
        }
        else
            rep.note("project", "", 0, "no main.cpp found: the root component is guessed");
    }

    // the root component main() loads
    {
        std::string root = p.main.root_type;
        if (root.empty() && !p.main.root_url.empty())
        {
            // "qrc:/qml/Main.qml", ":/Main.qml", "qml/Main.qml"
            root = fs::path(p.main.root_url).stem().string();
        }
        if (!root.empty() && !p.unit_by_type(root))
            for (const QmlUnit& u : p.units)
                if (lower(u.orig_type) == lower(root))
                {
                    root = u.orig_type;
                    break;
                }
        if (root.empty() || !p.unit_by_type(root))
        {
            for (const char* guess : { "Main", "main", "App", "ApplicationWindow" })
                if (p.unit_by_type(guess))
                {
                    root = guess;
                    break;
                }
        }
        const QmlUnit* u = p.unit_by_type(root);
        p.root_type      = u ? u->type : "";
    }

    // display name
    p.display_name = !p.main.display_name.empty() ? p.main.display_name
                     : !p.main.app_name.empty()   ? p.main.app_name
                                                  : p.name;
    p.org = !p.main.org_name.empty() ? p.main.org_name : "";

    // C++ files: the listed ones, closed over local includes
    {
        std::set<std::string>    have;
        std::vector<std::string> queue;
        const std::vector<std::string> all_headers = scan_files(p.in_dir, [](const fs::path& f) {
            const std::string e = lower(f.extension().string());
            return e == ".h" || e == ".hpp" || e == ".hh" || e == ".hxx" || e == ".inl";
        });
        for (const std::string& s : cm.sources)
        {
            std::error_code ec;
            if (fs::is_regular_file(p.in_dir / s, ec) && have.insert(s).second)
                queue.push_back(s);
        }
        if (cm.sources.empty())
        {
            const std::vector<std::string> found = scan_files(p.in_dir, [](const fs::path& f) {
                const std::string e = lower(f.extension().string());
                return e == ".cpp" || e == ".h" || e == ".hpp" || e == ".cc";
            });
            for (const std::string& s : found)
                if (have.insert(s).second)
                    queue.push_back(s);
            if (!found.empty())
                rep.note("project", "", 0, "no C++ source list in CMake: " + std::to_string(found.size()) +
                                               " files found by scanning the tree");
        }
        for (size_t i = 0; i < queue.size(); ++i)
        {
            std::string text;
            if (!read_text(p.in_dir / queue[i], text))
                continue;
            for (const std::string& inc : local_includes(p.in_dir, queue[i], cm, text, all_headers))
                if (have.insert(inc).second)
                    queue.push_back(inc);
        }
        // keep a header's own .cpp when it sits beside it and the build did not list either
        p.cpp_files = queue;
        std::sort(p.cpp_files.begin(), p.cpp_files.end());
    }

    p.ts_files = cm.ts_files;
    {
        const std::vector<std::string> found = scan_files(p.in_dir, [](const fs::path& f) { return f.extension() == ".ts"; });
        for (const std::string& f : found)
            add_unique(p.ts_files, f);
    }
    return p;
}

//-----------------------------------------------------------------------------
// Modules
//-----------------------------------------------------------------------------

std::vector<std::string> report_modules(const Project& p, Report& rep)
{
    struct Row { const char* qt; const char* dil; const char* note; bool covered; const char* keyword; };
    static const Row rows[] = {
        { "Core", "", "std C++ and dil::", true, "" },
        { "Gui", "", "dil render/layout", true, "" },
        { "Qml", "", "compiled .dil", true, "" },
        { "Quick", "", "the DIL elements", true, "" },
        { "QuickControls2", "", "the shipped controls and styles", true, "" },
        { "QuickLayouts", "", "layouts", true, "" },
        { "QuickTemplates2", "", "controls", true, "" },
        { "QmlModels", "", "ListModel, Repeater, DelegateModel", true, "" },
        { "QmlWorkerScript", "", "std::thread + dil::post", true, "" },
        { "Network", "dil::net", "HTTP/WebSocket/TCP/UDP; .req for declared requests", true, "" },
        { "WebSockets", "dil::net", "WebSocket", true, "" },
        { "Sql", "dil::sql", "SQLite; .qry for queries", true, "SQL" },
        { "Bluetooth", "dil::bt", "BLE and Classic", true, "" },
        { "Xml", "dil::xml", "xml::Reader", true, "" },
        { "Concurrent", "std::thread", "std::thread + dil::post / dil::SerialWorker", true, "" },
        { "Svg", "", "SVG compiled at build time", true, "" },
        { "SvgWidgets", "", "SVG compiled at build time", true, "" },
        { "Pdf", "dil::pdf", "PDFium module", true, "PDFIUM" },
        { "PdfQuick", "dil::pdf", "PDFium module", true, "PDFIUM" },
        { "Test", "dil::test", "dil::test", true, "" },
        { "QuickTest", "dil::test", "dil::test", true, "" },
        { "LinguistTools", "", "converted: .ts to .po", true, "" },
        { "CorePrivate", "", "private Qt API: not available", false, "" },
        { "QuickPrivate", "", "private Qt API: not available", false, "" },
        { "GuiPrivate", "", "private Qt API: not available", false, "" },
        { "Multimedia", "dil::audio", "audio: MediaPlayer, SoundEffect, AudioRecorder (no video)", true, "AUDIO" },
        { "MultimediaQuick", "dil::audio", "audio: MediaPlayer, SoundEffect, AudioRecorder (no video)", true, "AUDIO" },
        { "MultimediaWidgets", "", "no audio/video/camera stream in DIL", false, "" },
        { "WebEngineQuick", "", "no web view in DIL", false, "" },
        { "WebEngineCore", "", "no web view in DIL", false, "" },
        { "WebView", "", "no web view in DIL", false, "" },
        { "Quick3D", "", "no 3D in DIL", false, "" },
        { "3DCore", "", "no 3D in DIL", false, "" },
        { "Charts", "", "no charts module", false, "" },
        { "DataVisualization", "", "no charts module", false, "" },
        { "Location", "", "no location module", false, "" },
        { "Positioning", "", "no positioning module", false, "" },
        { "Sensors", "", "no sensors module", false, "" },
        { "Nfc", "", "no NFC module", false, "" },
        { "SerialPort", "", "no serial port module", false, "" },
        { "SerialBus", "", "no serial bus module", false, "" },
        { "VirtualKeyboard", "", "the system input method is used", false, "" },
        { "Widgets", "", "Qt Widgets are not supported", false, "" },
        { "OpenGL", "", "no direct OpenGL access", false, "" },
        { "OpenGLWidgets", "", "Qt Widgets are not supported", false, "" },
        { "RemoteObjects", "", "no remote objects", false, "" },
        { "Core5Compat", "", "Qt 5 compatibility classes (QTextCodec ...) have no counterpart", false, "" },
        { "ShaderTools", "", "ShaderEffect takes GLSL fragment source directly", false, "" },
        { "QuickWidgets", "", "Qt Widgets are not supported", false, "" },
        { "StateMachine", "", "no QStateMachine; States/Transitions in QML are supported", false, "" },
        { "TextToSpeech", "", "no text-to-speech", false, "" },
        { "Scxml", "", "no SCXML", false, "" },
        { "PrintSupport", "", "no printing", false, "" },
        { "DBus", "", "no D-Bus", false, "" },
        { "Designer", "", "n/a", false, "" },
        { "UiTools", "", "n/a", false, "" },
        { "Help", "", "n/a", false, "" },
    };
    std::set<std::string>    seen;
    std::vector<std::string> keywords;
    for (const std::string& c : p.components)
    {
        if (!seen.insert(c).second)
            continue;
        ModuleRec m;
        m.qt = c;
        bool found = false;
        for (const Row& r : rows)
            if (c == r.qt)
            {
                m.dil     = r.dil;
                m.note    = r.note;
                m.covered = r.covered;
                if (r.keyword[0])
                    keywords.push_back(r.keyword);
                found = true;
                break;
            }
        if (!found)
        {
            m.note = "no counterpart known for this Qt module";
            m.covered = false;
        }
        if (!m.covered)
            rep.gap("module", c, "", "CMakeLists.txt", 0, "Qt module '" + c + "' has no DIL counterpart: " + m.note);
        rep.module(m);
    }
    std::sort(keywords.begin(), keywords.end());
    keywords.erase(std::unique(keywords.begin(), keywords.end()), keywords.end());
    return keywords;
}

//-----------------------------------------------------------------------------
// Resources
//-----------------------------------------------------------------------------

std::string resolve_resource(const Project& p, const std::string& ref_in, const std::string& from_src)
{
    std::string ref = ref_in;
    if (starts_with(ref, "qrc:///"))
        ref = ref.substr(6);
    else if (starts_with(ref, "qrc://"))
        ref = ref.substr(5);
    else if (starts_with(ref, "qrc:"))
        ref = ref.substr(4);
    else if (starts_with(ref, "file:///"))
        ref = ref.substr(8);
    else if (starts_with(ref, "http:") || starts_with(ref, "https:") || starts_with(ref, "image:") ||
             starts_with(ref, "data:"))
        return "";
    if (starts_with(ref, ":/"))
        ref = ref.substr(1);
    if (!ref.empty() && ref[0] == '/')
    {
        for (const QrcEntry& e : p.qrc)
            if (e.res_path == ref && e.exists)
                return e.file;
        // a resource path that is a project path (qrc prefix "/" + qml/ path)
        std::error_code ec;
        if (fs::is_regular_file(p.in_dir / ref.substr(1), ec))
            return ref.substr(1);
        return "";
    }
    // relative: against the QML file's directory, then as a resource path relative to its own
    const fs::path base = fs::path(from_src).parent_path();
    const fs::path cand = (base / ref).lexically_normal();
    std::error_code ec;
    if (fs::is_regular_file(p.in_dir / cand, ec))
        return gen(cand);
    // the QML file itself lives under a qrc prefix: resolve against the prefix directory
    for (const QrcEntry& e : p.qrc)
    {
        if (e.file == from_src || (e.exists && fs::path(e.file).parent_path() == base))
        {
            const fs::path rp = (fs::path(e.res_path).parent_path() / ref).lexically_normal();
            for (const QrcEntry& f : p.qrc)
                if (f.res_path == "/" + rp.generic_string() || f.res_path == rp.generic_string())
                    return f.file;
        }
    }
    return "";
}

//-----------------------------------------------------------------------------
// The skeleton
//-----------------------------------------------------------------------------

namespace {

std::string cmake_quote(const std::string& s)
{
    std::string o = "\"";
    for (const char c : s)
    {
        if (c == '"' || c == '\\')
            o += '\\';
        o += c;
    }
    return o + "\"";
}

std::string xml_escape(const std::string& s)
{
    std::string o;
    for (const char c : s)
    {
        switch (c)
        {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        default: o += c;
        }
    }
    return o;
}

std::string three_part_version(const std::string& v)
{
    std::vector<std::string> p;
    for (const std::string& s : split(v, '.'))
    {
        std::string d;
        for (const char c : s)
            if (std::isdigit((unsigned char)c))
                d += c;
            else
                break;
        p.push_back(d.empty() ? "0" : d);
    }
    while (p.size() < 3)
        p.push_back("0");
    p.resize(3);
    for (int i = 1; i < 3; ++i)
        if (p[(size_t)i].size() > 2)
            p[(size_t)i] = p[(size_t)i].substr(0, 2);
    return join(p, ".");
}

} // namespace

void write_skeleton(const Project& p, const Options& opt, const SkeletonInput& in, Report& rep)
{
    const fs::path out = opt.out_dir;
    const fs::path dil_root = opt.dil_root.empty() ? fs::path(QT2DIL_DIL_ROOT) : opt.dil_root;
    const std::string dil_rel = rel_to(dil_root, out);
    const bool dil_rel_abs = fs::path(dil_rel).is_absolute();

    std::string display = p.display_name.empty() ? p.name : p.display_name;
    std::string pkg_base = !p.app_id.empty() ? p.app_id : (p.org.empty() ? "org.dil." + lower(p.name) : lower(p.org) + "." + lower(p.name));
    for (char& c : pkg_base)
        if (!std::isalnum((unsigned char)c) && c != '.' && c != '_')
            c = '_';
    const std::string pkg = ends_with(pkg_base, ".dil") ? pkg_base : pkg_base + ".dil";

    //--- CMakeLists.txt ---------------------------------------------------------
    std::string c;
    c += "#\n";
    c += "# " + display + ", converted from Qt/QML to DIL by qt2dil (see CONVERSION.md).\n";
    c += "#\n";
    c += "#     .\\build.ps1 -Project <this directory> -Install\n";
    c += "#     .\\tools\\preview.ps1 -Project <this directory>\n";
    c += "#\n";
    c += "cmake_minimum_required(VERSION 3.22)\n";
    c += "project(" + p.name + " VERSION " + three_part_version(p.version) + " LANGUAGES CXX C)\n\n";
    if (dil_rel_abs)
        c += "include(" + dil_rel + "/CMakeLists.txt)\n\n";
    else
        c += "include(${CMAKE_CURRENT_SOURCE_DIR}/" + dil_rel + "/CMakeLists.txt)\n\n";
    if (p.version != three_part_version(p.version))
        c += "# The Qt app's version was \"" + p.version + "\"; DIL's versionCode wants major.minor.patch.\n\n";

    if (!in.cpp_files.empty())
    {
        c += "# The app's own C++.\nset(_app_cpp\n";
        for (const std::string& f : in.cpp_files)
            c += "    " + f + "\n";
        c += ")\n\n";
        c += "# The preview's harness is built in a tree of its own, so it takes the same\n"
             "# files by absolute path.\n";
        c += "set(_app_cpp_abs)\nforeach(_f ${_app_cpp})\n    list(APPEND _app_cpp_abs ${CMAKE_CURRENT_SOURCE_DIR}/${_f})\nendforeach()\n\n";
    }

    c += "dil_app(\n";
    c += "    SOURCES\n        main.cpp\n";
    if (!in.cpp_files.empty())
        c += "        ${_app_cpp}\n";
    c += "    STYLE     " + opt.style + "\n";
    c += "    DIL       ";
    for (size_t i = 0; i < in.dil_files.size(); ++i)
        c += (i ? "              " : "") + std::string("${CMAKE_CURRENT_SOURCE_DIR}/") + in.dil_files[i] + "\n";
    if (in.dil_files.empty())
        c += "\n";
    c += "    NAMESPACE ui\n";
    if (!in.req_files.empty())
    {
        c += "    REQUESTS  ";
        for (size_t i = 0; i < in.req_files.size(); ++i)
            c += (i ? "              " : "") + std::string("${CMAKE_CURRENT_SOURCE_DIR}/") + in.req_files[i] + "\n";
    }
    if (!in.qry_files.empty())
    {
        c += "    QUERIES   ";
        for (size_t i = 0; i < in.qry_files.size(); ++i)
            c += (i ? "              " : "") + std::string("${CMAKE_CURRENT_SOURCE_DIR}/") + in.qry_files[i] + "\n";
    }
    c += "    INCLUDES  ${CMAKE_CURRENT_SOURCE_DIR}";
    for (const std::string& d : in.include_dirs)
        c += " ${CMAKE_CURRENT_SOURCE_DIR}/" + d;
    c += "\n";
    if (!in.fonts.empty())
    {
        c += "    # The fonts the Qt app registered (QFontDatabase::addApplicationFont), registered\n"
             "    # before the first frame under the family the file gives.\n";
        c += "    FONTS     ";
        for (size_t i = 0; i < in.fonts.size(); ++i)
            c += (i ? "              " : "") + std::string("${CMAKE_CURRENT_SOURCE_DIR}/") + in.fonts[i] + "\n";
    }
    if (!in.icons.empty())
    {
        c += "    # Pictures the QML names while running (\"icons/\" + name + \".svg\"): compiled in, found by path.\n";
        c += "    ICONS     ";
        for (size_t i = 0; i < in.icons.size(); ++i)
            c += (i ? "              " : "") + std::string("${CMAKE_CURRENT_SOURCE_DIR}/") + in.icons[i] + "\n";
    }
    c += "    # QML writes its colours alpha first (\"#FF607D8B\").\n";
    c += "    COLORS    argb\n";
    if (!in.defines.empty())
    {
        c += "    DEFINES   ";
        for (size_t i = 0; i < in.defines.size(); ++i)
            c += (i ? "              " : "") + cmake_quote(in.defines[i]) + "\n";
    }
    if (!in.cpp_files.empty())
        c += "    PREVIEW_HARNESS\n        ${_app_cpp_abs}\n";
    if (in.sql)
        c += "    SQL\n";
    if (in.pdfium)
        c += "    PDFIUM\n";
    if (in.regex)
        c += "    REGEX\n";
    if (in.audio)
    {
        c += "    # QtMultimedia: dil::audio, every format (drop the ones the app does not\n";
        c += "    # play; each costs 24-40 KB), and the microphone.\n";
        c += "    AUDIO     mp3 ogg flac record\n";
    }
    c += ")\n";
    if (!in.include_dirs.empty() || true)
    {
        c += "\n# dil_app()'s INCLUDES reach only the preview harness; the app's own target needs\n# them too.\n";
        c += "target_include_directories(main PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}";
        for (const std::string& d : in.include_dirs)
            c += " ${CMAKE_CURRENT_SOURCE_DIR}/" + d;
        c += ")\n";
    }
    write_text(out / "CMakeLists.txt", c);
    rep.file("CMakeLists.txt").dst = "CMakeLists.txt";
    rep.file("CMakeLists.txt").kind = "project";

    //--- main.cpp ---------------------------------------------------------------
    std::string m;
    m += "// " + display + ": main() of the converted app, written by qt2dil from " +
         (p.main.found ? p.main.path : std::string("(no main.cpp was found)")) + ".\n";
    m += "// What DIL does itself is not carried over: the application object and its names, the\n"
         "// window and its icon, high-DPI rounding, the engine, loading the root component, the\n"
         "// fonts (FONTS in CMakeLists.txt) and the event loop.\n\n";
    m += "#include \"dil/app/dil_app.h\"\n#include \"dil/platform/dil_platform.h\"\n\n";
    if (!in.root_file_stem.empty())
        m += "#include \"" + in.root_file_stem + ".dil.h\"\n";
    for (const std::string& inc : in.main_includes)
        m += "#include \"" + inc + "\"\n";
    m += "\nint dil_main(dil::Application& app)\n{\n";
    for (const std::string& s : in.main_setup)
        m += "    " + s + "\n";
    if (!in.root_component.empty())
        m += "    return app.run<ui::" + in.root_component + ">();\n";
    else
        m += "    // TODO(convert): no root component was found; run one with app.run<ui::Name>().\n    return 0;\n";
    m += "}\n";
    write_text(out / "main.cpp", m);
    rep.file("main.cpp").dst  = "main.cpp";
    rep.file("main.cpp").kind = "source";

    //--- Android manifest -------------------------------------------------------
    std::vector<std::string> perms;
    std::vector<std::string> features;
    {
        // the Qt app's own manifest, wherever it keeps it
        std::vector<std::string> manifests;
        if (!p.cmake.android_pkg_dir.empty())
            manifests.push_back(p.cmake.android_pkg_dir + "/AndroidManifest.xml");
        manifests.push_back("assets/android-build/AndroidManifest.xml");
        manifests.push_back("android/AndroidManifest.xml");
        manifests.push_back("android-sources/AndroidManifest.xml");
        std::string text;
        for (const std::string& mf : manifests)
            if (read_text(p.in_dir / mf, text))
                break;
        if (!text.empty())
        {
            const std::regex up("<uses-permission[^>]*android:name\\s*=\\s*\"([^\"]+)\"");
            for (std::sregex_iterator it(text.begin(), text.end(), up), end; it != end; ++it)
                add_unique(perms, (*it)[1]);
            const std::regex uf("<uses-feature[^>]*android:name\\s*=\\s*\"([^\"]+)\"([^>]*)>");
            for (std::sregex_iterator it(text.begin(), text.end(), uf), end; it != end; ++it)
            {
                std::string f = "<uses-feature android:name=\"" + std::string((*it)[1]) + "\"";
                const std::string rest = (*it)[2];
                const std::regex  rq("android:required\\s*=\\s*\"([^\"]+)\"");
                std::smatch       mm;
                if (std::regex_search(rest, mm, rq))
                    f += " android:required=\"" + std::string(mm[1]) + "\"";
                features.push_back(f + " />");
            }
        }
        if (p.components.count("Network"))
            add_unique(perms, "android.permission.INTERNET");
    }
    std::string a;
    a += "<?xml version=\"1.0\" encoding=\"utf-8\"?>\n<!--\n  " + display + ", converted from Qt/QML to DIL by qt2dil.\n\n"
         "  Package " + pkg + ", so it installs beside the Qt app and the two can be compared on one phone.\n"
         "  android.app.lib_name must stay \"main\": that is the library dil_android_app() builds.\n-->\n";
    a += "<manifest xmlns:android=\"http://schemas.android.com/apk/res/android\"\n    package=\"" + xml_escape(pkg) + "\">\n\n";
    a += "    <!-- GLES 3.0 is what DIL's renderer draws with. -->\n";
    a += "    <uses-feature android:glEsVersion=\"0x00030000\" android:required=\"true\" />\n";
    for (const std::string& f : features)
        if (f.find("glEsVersion") == std::string::npos)
            a += "    " + f + "\n";
    a += "\n";
    for (const std::string& pm : perms)
        a += "    <uses-permission android:name=\"" + xml_escape(pm) + "\" />\n";
    if (!perms.empty())
        a += "\n";
    a += "    <supports-screens android:anyDensity=\"true\" android:largeScreens=\"true\" android:normalScreens=\"true\"\n"
         "        android:smallScreens=\"true\" />\n\n";
    const bool have_icon = [&]() {
        std::error_code ec;
        return fs::exists(out / "res" / "mipmap-xxxhdpi" / "ic_launcher.png", ec) ||
               fs::exists(out / "res" / "mipmap-xhdpi" / "ic_launcher.png", ec);
    }();
    (void)have_icon;
    a += "    <application\n        android:label=\"" + xml_escape(display) + "\"\n";
    a += "        ICON_PLACEHOLDER";
    a += "        android:hasCode=\"false\"\n        android:extractNativeLibs=\"true\"\n        android:allowBackup=\"true\"\n"
         "        android:fullBackupOnly=\"false\">\n\n";
    a += "        <activity\n            android:name=\"android.app.NativeActivity\"\n            android:exported=\"true\"\n"
         "            android:label=\"" + xml_escape(display) + "\"\n            android:launchMode=\"singleTop\"\n"
         "            android:screenOrientation=\"unspecified\"\n            android:theme=\"@android:style/Theme.NoTitleBar\"\n"
         "            android:configChanges=\"orientation|uiMode|screenLayout|screenSize|smallestScreenSize|layoutDirection|locale|fontScale|keyboard|keyboardHidden|navigation|mcc|mnc|density\">\n\n"
         "            <!-- loads lib/<abi>/libmain.so, calls ANativeActivity_onCreate -->\n"
         "            <meta-data android:name=\"android.app.lib_name\" android:value=\"main\" />\n\n"
         "            <intent-filter>\n                <action android:name=\"android.intent.action.MAIN\" />\n"
         "                <category android:name=\"android.intent.category.LAUNCHER\" />\n            </intent-filter>\n"
         "        </activity>\n    </application>\n</manifest>\n";

    // icons: the Qt app's Android res/mipmap-* when it has them
    bool icons = false;
    {
        std::vector<std::string> dirs;
        if (!p.cmake.android_pkg_dir.empty())
            dirs.push_back(p.cmake.android_pkg_dir + "/res");
        dirs.push_back("assets/android-build/res");
        dirs.push_back("android/res");
        dirs.push_back("android-sources/res");
        for (const std::string& d : dirs)
        {
            std::error_code ec;
            const fs::path  base = p.in_dir / d;
            if (!fs::is_directory(base, ec))
                continue;
            for (fs::recursive_directory_iterator it(base, ec), end; it != end && !ec; it.increment(ec))
            {
                if (!it->is_regular_file(ec))
                    continue;
                const std::string parent = it->path().parent_path().filename().string();
                if (!starts_with(parent, "mipmap") && !starts_with(parent, "drawable"))
                    continue;
                const std::string fn = it->path().filename().string();
                if (!starts_with(fn, "ic_launcher") && !starts_with(fn, "icon"))
                    continue;
                copy_file_to(it->path(), out / "res" / parent / fn);
                icons = true;
            }
            if (icons)
                break;
        }
    }
    std::string icon_attr;
    std::string icon_file;   // for the desktop manifests
    if (icons)
    {
        icon_attr = "android:icon=\"@mipmap/ic_launcher\"\n        android:roundIcon=\"@mipmap/ic_launcher\"\n";
        for (const char* d : { "mipmap-xxxhdpi", "mipmap-xxhdpi", "mipmap-xhdpi", "mipmap-hdpi", "mipmap-mdpi" })
        {
            std::error_code ec;
            if (fs::exists(out / "res" / d / "ic_launcher.png", ec))
            {
                icon_file = std::string("res/") + d + "/ic_launcher.png";
                break;
            }
        }
    }
    else
        rep.note("manifest", "", 0, "no Android launcher icon found in the Qt app (assets/android-build/res): the APK gets the default icon; add res/mipmap-*/ic_launcher.png");
    {
        const std::string ph = "        ICON_PLACEHOLDER";
        const size_t at = a.find(ph);
        a.replace(at, ph.size(), icon_attr.empty() ? "" : "        " + icon_attr);
    }
    write_text(out / "AndroidManifest.xml", a);
    rep.file("AndroidManifest.xml").dst  = "AndroidManifest.xml";
    rep.file("AndroidManifest.xml").kind = "manifest";

    //--- desktop manifests ------------------------------------------------------
    const std::string id = "org.dil." + lower(p.name);
    const std::string icon_json = icon_file.empty() ? "" : "  \"icon\": " + json_quote(icon_file) + ",\n";
    const std::string size_json = "  \"min_size\": [\n    320,\n    400\n  ],\n  \"default_size\": [\n    480,\n    820\n  ]\n}\n";
    write_text(out / "WindowsManifest.json",
               "{\n  \"name\": " + json_quote(display) + ",\n  \"id\": " + json_quote(lower(p.name)) +
                   ",\n  \"publisher\": \"\",\n  \"description\": " + json_quote(display) + ",\n" + icon_json + size_json);
    write_text(out / "LinuxManifest.json",
               "{\n  \"name\": " + json_quote(display) + ",\n  \"id\": " + json_quote(id) + ",\n  \"description\": " +
                   json_quote(display) + ",\n" + icon_json + "  \"categories\": \"Utility;\",\n" + size_json);
    write_text(out / "MacManifest.json",
               "{\n  \"name\": " + json_quote(display) + ",\n  \"id\": " + json_quote(id) + ",\n  \"bundle_id\": " +
                   json_quote(id) + ",\n  \"description\": " + json_quote(display) + ",\n" + icon_json +
                   "  \"category\": \"public.app-category.utilities\",\n  \"copyright\": " + json_quote("(c) " + display) + ",\n" + size_json);
    for (const char* f : { "WindowsManifest.json", "LinuxManifest.json", "MacManifest.json" })
    {
        rep.file(f).dst  = f;
        rep.file(f).kind = "manifest";
    }
}

} // namespace qt2dil
