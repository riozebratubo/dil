"""v10 stage 1: dilc looks for controls in <controls>/<style> and then
<controls>/common, loads a global such as Theme when a file reads `Theme.x`,
and loads each control file once."""
import os, sys
sys.path.insert(0, os.path.dirname(__file__))
from patchlib import Patch

ROOT = os.path.join(os.path.dirname(__file__), '..', '..')
C = os.path.join(ROOT, 'dil', 'compiler')

p = Patch(os.path.join(C, 'dil_main.cpp'))
p.rep(r'''        "       dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]\n"''',
      r'''        "                                    [--controls <dir>] [--style <name>]\n"
        "       dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]\n"''')
p.rep(r'''        "  --registry <out.cpp>     instead of code, write a table of every component\n"''',
      r'''        "  --controls <dir>         where the controls DIL ships with live (default: the\n"
        "                           dil/controls this dilc was built from)\n"
        "  --style <name>           which style's controls to use: material (the default)\n"
        "                           or simple; <controls>/<style> is searched before\n"
        "                           <controls>/common\n"
        "  --registry <out.cpp>     instead of code, write a table of every component\n"''')

p.rep(r'''std::string g_controls = DILC_CONTROLS_DIR;
''', r'''std::string g_controls = DILC_CONTROLS_DIR;

// v10: the style whose controls an app gets. Its directory is searched first, so
// a style may ship a whole control of its own; what it does not ship comes from
// common/, which holds the behaviour every style shares.
std::string g_style = "material";

// Every control file loaded into this run, so one that several controls use --
// theme.dil, say -- is read once.
std::vector<fs::path> g_loaded_controls;

// Where the control or global called `kind` is declared, or an empty path.
fs::path find_control(const std::string& kind)
{
    if (g_controls.empty())
        return {};
    std::error_code ec;
    for (const char* sub : { g_style.c_str(), "common" })
    {
        const fs::path target = fs::path(g_controls) / sub / control_file(kind);
        if (fs::exists(target, ec))
            return target;
    }
    return {};
}
''')
# control_file is defined after g_controls; move the declaration up.
p.rep(r'''// Where the controls DIL ships with live. Baked in by dil/compiler/CMakeLists.txt''',
      r'''std::string control_file(const std::string& kind);

// Where the controls DIL ships with live. Baked in by dil/compiler/CMakeLists.txt''')

p.rep(r'''    // Controls this file uses and nobody has declared. After the explicit
    // imports, so a component the file imported shadows the built-in, and
    // before this file's own components go into `out`, so a control is always
    // declared before whatever instantiates it.
    if (!g_controls.empty())
    {
        std::vector<std::string> kinds;
        for (const dilc::Component& c : file.components)
            if (c.root)
                collect_kinds(*c.root, kinds);

        for (const std::string& kind : kinds)
        {
            if (dilc::runtime_class(kind))
                continue;

            bool declared = false;
            for (const dilc::Component& c : file.components)
                declared = declared || c.name == kind;
            for (const dilc::Component& c : out.components)
                declared = declared || c.name == kind;
            if (declared)
                continue;

            const fs::path target = fs::path(g_controls) / control_file(kind);
            std::error_code ec;
            if (!fs::exists(target, ec))
                continue;   // not a control either; sema says what it is

            if (!load_file(target, out, diags, stack, true))
                return false;
            out.headers.push_back(target.stem().string() + ".dil.h");
        }
    }''', r'''    // Controls this file uses and nobody has declared. After the explicit
    // imports, so a component the file imported shadows the built-in, and
    // before this file's own components go into `out`, so a control is always
    // declared before whatever instantiates it.
    //
    // v10: a name read with a dot -- `Theme.accent` -- is looked for too, which
    // is how a file gets the style's Theme global without importing it.
    if (!g_controls.empty())
    {
        std::vector<std::string> kinds;
        for (const dilc::Component& c : file.components)
            if (c.root)
                collect_kinds(*c.root, kinds);
        for (size_t i = 0; i + 1 < toks.size(); ++i)
        {
            const dilc::Token& t = toks[i];
            if (t.kind != dilc::Tok::Ident || t.text.empty() || t.text[0] < 'A' || t.text[0] > 'Z')
                continue;
            if (toks[i + 1].kind != dilc::Tok::Punct || toks[i + 1].text != ".")
                continue;
            if (i > 0 && toks[i - 1].kind == dilc::Tok::Punct && toks[i - 1].text == ".")
                continue;   // a member, as in `x.Theme.y`
            bool seen = false;
            for (const std::string& k : kinds)
                seen = seen || k == t.text;
            if (!seen)
                kinds.push_back(t.text);
        }

        const auto declared_in = [](const dilc::File& f, const std::string& name) {
            for (const dilc::Component& c : f.components)
                if (c.name == name) return true;
            for (const dilc::GlobalDecl& g : f.globals)
                if (g.name == name) return true;
            for (const dilc::EnumDecl& e : f.enums)
                if (e.name == name) return true;
            for (const dilc::StructDecl& s : f.structs)
                if (s.name == name) return true;
            return false;
        };

        for (const std::string& kind : kinds)
        {
            if (dilc::runtime_class(kind))
                continue;
            if (declared_in(file, kind) || declared_in(out, kind))
                continue;

            const fs::path target = find_control(kind);
            if (target.empty())
                continue;   // not a control either; sema says what it is

            const std::string header = target.stem().string() + ".dil.h";
            bool loaded = false;
            for (const fs::path& seen : g_loaded_controls)
                loaded = loaded || seen == target;
            if (!loaded)
            {
                g_loaded_controls.push_back(target);
                if (!load_file(target, out, diags, stack, true))
                    return false;
            }
            bool listed = false;
            for (const std::string& h : out.headers)
                listed = listed || h == header;
            if (!listed)
                out.headers.push_back(header);
        }
    }''')

p.rep(r'''        else if (a == "--controls")  g_controls = value("--controls");''',
      r'''        else if (a == "--controls")  g_controls = value("--controls");
        else if (a == "--style")     g_style    = value("--style");''')
p.save()
print('ok')
