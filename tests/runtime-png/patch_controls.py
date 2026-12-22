# The controls DIL ships with, loaded because a screen used one.
#
# A .dil that writes `Button { }` gets dil/controls/button.dil without saying
# anything; one that never mentions it never opens the file. A component the app
# declares itself, or imports, wins over the built-in of the same name.
import io

p = 'dil/compiler/dil_main.cpp'
s = io.open(p, encoding='utf-8').read()

anchor = """// Loads `path` and everything it imports, transitively, into one File: the"""
assert anchor in s, 'load_file anchor'

block = '''// Where the controls DIL ships with live. Baked in by dil/compiler/CMakeLists.txt
// -- dilc is a build tool that never leaves the machine it was built on, so an
// absolute path is the honest answer -- and overridable with --controls.
#ifndef DILC_CONTROLS_DIR
#define DILC_CONTROLS_DIR ""
#endif

std::string g_controls = DILC_CONTROLS_DIR;

// "Button" -> "button.dil", "SpinBox" -> "spin_box.dil".
std::string control_file(const std::string& kind)
{
    std::string out;
    for (size_t i = 0; i < kind.size(); ++i)
    {
        const char c = kind[i];
        if (i && c >= 'A' && c <= 'Z')
            out += '_';
        out += (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c;
    }
    return out + ".dil";
}

// Every element kind written anywhere in a component, so the loader can tell
// which names it has not seen declared.
void collect_kinds(const dilc::Element& e, std::vector<std::string>& out)
{
    bool seen = false;
    for (const std::string& k : out)
        seen = seen || k == e.kind;
    if (!seen)
        out.push_back(e.kind);

    for (const dilc::ElementPtr& kid : e.children)
        if (kid)
            collect_kinds(*kid, out);
}

// Loads `path` and everything it imports, transitively, into one File: the'''

s = s.replace(anchor, block, 1)

old = """    stack.push_back(path);
    for (const dilc::ImportDecl& imp : file.imports)
    {
        const fs::path target = path.parent_path() / imp.path;
        if (!load_file(target, out, diags, stack, true))
            return false;
        out.headers.push_back(fs::path(imp.path).stem().string() + ".dil.h");
    }
    stack.pop_back();"""
assert old in s, 'imports anchor'

new = """    stack.push_back(path);
    for (const dilc::ImportDecl& imp : file.imports)
    {
        const fs::path target = path.parent_path() / imp.path;
        if (!load_file(target, out, diags, stack, true))
            return false;
        out.headers.push_back(fs::path(imp.path).stem().string() + ".dil.h");
    }

    // Controls this file uses and nobody has declared. After the explicit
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
    }
    stack.pop_back();"""
s = s.replace(old, new, 1)

# --- the flag (applied separately with sed; see the session log) -------------
io.open(p, 'w', encoding='utf-8', newline='\n').write(s)
print('main ok')
