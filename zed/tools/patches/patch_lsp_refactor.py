#!/usr/bin/env python3
"""One-off: pulls config discovery and the --check argument list out of
Server in dil/compiler/dil_lsp.cpp into free functions, so `dilc --check-app`
can share them with the language server. Idempotent."""
import os

p = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "..", "dil", "compiler", "dil_lsp.cpp")
s = open(p, encoding="utf8", newline="").read()
if "build_check_args(" in s:
    print("already patched")
    raise SystemExit(0)
lines = s.split("\n")


def idx(pred, start=0):
    for i in range(start, len(lines)):
        if pred(lines[i]):
            return i
    raise SystemExit("not found")


# 1. the check argument list
a = idx(lambda l: l.strip() == 'std::vector<std::string> args = { dilc_, "--check", path };')
b = idx(lambda l: l.strip() == "const std::string tmp = tmp_dir();", a)
body = lines[a:b]
lines[a:b] = ["        std::vector<std::string> args = build_check_args(opt_, dilc_, path, cfg, ov);", ""]

# The body, moved: `args` builds on a fresh vector, `ext` from the path.
fn = [
    "// The argument list for `dilc --check` on one file, against the app's own options.",
    "std::vector<std::string> build_check_args(const LspOptions& opt_, const std::string& dilc_, const std::string& path,",
    "                                          const AppConfig& cfg, const ConfigOverrides& ov)",
    "{",
    "    const std::string ext = ext_of(path);",
] + [l[0:] for l in body] + ["    return args;", "}", ""]

# 2. config discovery
c = idx(lambda l: l.strip() == "AppConfig config_for(const std::string& path)")
d = idx(lambda l: l.strip() == "static std::string tmp_dir()", c)
cfg_fn = [
    "    AppConfig config_for(const std::string& path)",
    "    {",
    "        std::lock_guard<std::mutex> cfg_lock(cfg_mu_);",
    "        return discover_config(path, opt_.default_style, &config_cache_);",
    "    }",
    "",
]
lines[c:d] = cfg_fn

disc = [
    "using ConfigCache = std::map<std::string, std::pair<fs::file_time_type, AppConfig>>;",
    "",
    "// The nearest CMakeLists.txt above `path` that calls dil_android_app(), read.",
    "AppConfig discover_config(const std::string& path, const std::string& default_style, ConfigCache* cache)",
    "{",
    "    std::error_code ec;",
    "    ConfigCache     local;",
    "    ConfigCache&    cc  = cache ? *cache : local;",
    "    fs::path        dir = fs::u8path(path).parent_path();",
    "    for (int depth = 0; depth < 12 && !dir.empty(); ++depth)",
    "    {",
    '        const fs::path cm = dir / "CMakeLists.txt";',
    "        if (fs::exists(cm, ec))",
    "        {",
    "            const fs::file_time_type mt = fs::last_write_time(cm, ec);",
    "            const std::string        k  = cm.generic_u8string();",
    "            auto                     it = cc.find(k);",
    "            if (it == cc.end() || it->second.first != mt)",
    "                it = cc.insert_or_assign(k, std::make_pair(mt, read_app_config(cm, default_style))).first;",
    "            if (it->second.second.found)",
    "                return it->second.second;",
    "        }",
    "        const fs::path up = dir.parent_path();",
    "        if (up == dir)",
    "            break;",
    "        dir = up;",
    "    }",
    "    AppConfig none;",
    "    none.style = default_style;",
    "    return none;",
    "}",
    "",
]

# 3. insert both free functions before `struct Doc`
e = idx(lambda l: l.strip() == "struct Doc")
lines[e:e] = disc + fn

open(p, "w", encoding="utf8", newline="").write("\n".join(lines))
print("patched")
