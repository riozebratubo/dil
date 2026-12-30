// dilc - the file loader; see dil_loader.h.
#include "dil_loader.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <iostream>
#include <set>
#include <sstream>

#include "dil_inherit.h"
#include "dil_lexer.h"
#include "dil_parser.h"
#include "dil_sema.h"

namespace dilc::ld {

// --overlay: files whose contents an editor holds unsaved, read from a copy
// instead. Keyed by the path as weakly_canonical spells it, so an import
// written `../a.dil` finds the buffer opened as `D:/x/a.dil`.
std::map<std::string, std::string>& overlays()
{
    static std::map<std::string, std::string> m;
    return m;
}

std::string overlay_key(const fs::path& p)
{
    std::error_code ec;
    std::string     k = fs::weakly_canonical(p, ec).generic_string();
#ifdef _WIN32
    for (char& c : k)
        c = (char)std::tolower((unsigned char)c);
#endif
    return k;
}

// Two spellings of one file, compared the way the filesystem does: Windows
// paths are case-insensitive, and `Util.dil` imported beside `util.dil` is one
// file, not two declarations of everything (dilc review 2026-10-18).
static bool same_path(const fs::path& a, const fs::path& b)
{
#ifdef _WIN32
    const std::string x = a.generic_string(), y = b.generic_string();
    if (x.size() != y.size())
        return false;
    for (size_t i = 0; i < x.size(); ++i)
        if (std::tolower((unsigned char)x[i]) != std::tolower((unsigned char)y[i]))
            return false;
    return true;
#else
    return a == b;
#endif
}

bool read_file(const fs::path& p, std::string& out)
{
    if (!overlays().empty())
    {
        const auto it = overlays().find(overlay_key(p));
        if (it != overlays().end())
        {
            out = it->second;
            return true;
        }
    }
    std::ifstream in(p, std::ios::binary);
    if (!in)
        return false;
    std::ostringstream ss;
    ss << in.rdbuf();
    out = ss.str();
    // A UTF-8 byte order mark, which Windows editors and PowerShell's
    // `-Encoding UTF8` put in front, is not part of the source.
    if (out.size() >= 3 && (unsigned char)out[0] == 0xEF && (unsigned char)out[1] == 0xBB &&
        (unsigned char)out[2] == 0xBF)
        out.erase(0, 3);
    return true;
}

// Leaves the file alone when nothing changed, so Ninja does not see a newer
// timestamp and relink the world after a cosmetic edit to a .dil.
bool write_if_changed(const fs::path& p, const std::string& content)
{
    std::string old;
    if (read_file(p, old) && old == content)
        return true;

    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);

    // Written beside it and renamed over it, so a dilc stopped half-way (a
    // build cancelled) never leaves a cut-off file newer than its source,
    // which the next build would take as up to date (dilc review 2026-10-28).
    // Where the rename is refused -- the file open elsewhere on Windows -- it
    // is written in place, as it always was.
    const auto write = [&](const fs::path& to) {
        std::ofstream out(to, std::ios::binary | std::ios::trunc);
        if (!out)
            return false;
        out << content;
        // close() flushes what the buffer still holds; testing before it
        // misses a tail that fails at destruction.
        out.close();
        return !out.fail();
    };
    fs::path tmp = p;
    tmp += ".dilc-tmp";
    if (write(tmp))
    {
        fs::rename(tmp, p, ec);
        if (!ec)
            return true;
        fs::remove(tmp, ec);
    }
    else
        fs::remove(tmp, ec);
    if (!write(p))
    {
        std::cerr << "dilc: cannot write " << p.string() << "\n";
        return false;
    }
    return true;
}

std::string control_file(const std::string& kind);

// Where the controls DIL ships with live. Baked in by dil/compiler/CMakeLists.txt
// -- dilc is a build tool that never leaves the machine it was built on, so an
// absolute path is the honest answer -- and overridable with --controls.
#ifndef DILC_CONTROLS_DIR
#define DILC_CONTROLS_DIR ""
#endif

std::string g_controls = DILC_CONTROLS_DIR;

// The style whose controls an app gets. Its directory is searched first, so
// a style may ship a whole control of its own; what it does not ship comes from
// common/, which holds the behaviour every style shares.
std::string g_style = "material";

// --no-app-font: this file's text is never in the app font
// (font::set_app_font). A shipped control's never is anyway -- it is found by
// being under --controls -- and this is for the rest of what is not the app's
// own: the preview's panel.
bool g_no_app_font = false;

// --argb-colors: the alpha-first colour order (#aarrggbb) in the app's own files.
bool g_argb_colors = false;

// --em-font-sizes: a font size is the em, not DIL's line height.
bool g_em_font_sizes = false;

// --accessibility: dil_app(... ACCESSIBILITY). Accessibility is opt-in: an app
// that does not ask for it pays nothing for it -- no AccessibleAttached beside
// any element, no binding feeding one, in its own files or in the controls.
bool g_accessibility = false;

// --no-tips: none of the app's own files writes ToolTip.* (dil_app read them),
// so the shared tips of the shipped windows are left out (strip_tips()).
bool g_no_tips = false;
bool g_bake_images = false;

// --image-formats: dil_app(... IMAGE_WEBP IMAGE_AVIF IMAGE_HEIC).
std::vector<std::string> g_image_formats;

namespace {

// Takes every `Accessible.*` assignment out of an element and everything it
// holds (slots such as `delegate:` and `swipe.right:` are children too).
// Answers the first one removed, for the warning.
const dilc::Assignment* strip_element(dilc::Element& e, dilc::Assignment& first, bool& found)
{
    // A name Accessible does not have stays, so sema still refuses the typo in
    // a build without accessibility (dil_sema.cpp's kAccessible; keep in step).
    static const char* const kKnown[] = { "role", "name", "description", "checkable", "checked", "ignored" };
    const auto known = [](const std::string& n) {
        for (const char* k : kKnown)
            if (n.compare(11, std::string::npos, k) == 0)
                return true;
        return false;
    };
    auto& props = e.props;
    for (auto it = props.begin(); it != props.end();)
    {
        if (it->name.compare(0, 11, "Accessible.") == 0 && known(it->name))
        {
            // The element DID name itself: the linter must not tell its author
            // to write what was written (dilc review 2026-10-18). Kept apart
            // from has_accessible so a non-accessibility build emits nothing.
            e.stripped_accessible = true;
            if (!found)
            {
                first.loc  = it->loc;
                first.name = it->name;
                found      = true;
            }
            it = props.erase(it);
        }
        else
            ++it;
    }
    // ...and its handlers (`Accessible.onPressAction:`), which hang on the
    // same attached object.
    for (auto it = e.handlers.begin(); it != e.handlers.end();)
    {
        if (it->name.compare(0, 11, "Accessible.") == 0)
        {
            e.stripped_accessible = true;
            if (!found)
            {
                first.loc  = it->loc;
                first.name = it->name;
                found      = true;
            }
            it = e.handlers.erase(it);
        }
        else
            ++it;
    }
    // ...and wherever else an `Accessible.*` is named: a DIL state's change
    // (`box.Accessible.name: "wide"` -- left in, it wrote through the null
    // AccessibleAttached the build never made, a start-up crash), an
    // `animate Accessible.x`, `Behavior on Accessible.x`, and a
    // `Binding { property: "Accessible.x" }` (dilc review 2026-10-19).
    const auto names_accessible = [&](const std::vector<std::string>& path) {
        for (size_t k = 0; k + 1 < path.size(); ++k)
            if (path[k] == "Accessible")
                return known("Accessible." + path[k + 1]);
        return false;
    };
    const auto note = [&](dilc::Loc loc, const std::vector<std::string>& path) {
        e.stripped_accessible = true;
        if (!found)
        {
            first.loc = loc;
            for (const std::string& p : path)
                first.name += (first.name.empty() ? "" : ".") + p;
            found = true;
        }
    };
    for (dilc::StateDecl& st : e.states)
    {
        for (auto it = st.changes.begin(); it != st.changes.end();)
            if (names_accessible(it->path))
            {
                note(it->loc, it->path);
                it = st.changes.erase(it);
            }
            else
                ++it;
        for (std::vector<dilc::AnimateDecl>* anims : { &st.in, &st.out })
            for (dilc::AnimateDecl& a : *anims)
                for (auto it = a.targets.begin(); it != a.targets.end();)
                    if (names_accessible(it->path))
                    {
                        note(it->loc, it->path);
                        it = a.targets.erase(it);
                    }
                    else
                        ++it;
    }
    for (auto ai = e.animates.begin(); ai != e.animates.end();)
    {
        for (auto it = ai->targets.begin(); it != ai->targets.end();)
            if (names_accessible(it->path))
            {
                note(it->loc, it->path);
                it = ai->targets.erase(it);
            }
            else
                ++it;
        ai = ai->targets.empty() ? e.animates.erase(ai) : ai + 1;
    }
    for (auto it = e.children.begin(); it != e.children.end();)
    {
        const dilc::Element* c = it->get();
        bool                 drop = false;
        if (c && c->on_prop.compare(0, 11, "Accessible.") == 0 && known(c->on_prop))
            drop = true;   // Behavior on Accessible.x
        if (c && c->kind == "Binding")
            for (const dilc::Assignment& a : c->props)
                if (a.name == "property" && a.value && a.value->kind == dilc::ExprKind::StringLit &&
                    a.value->text.compare(0, 11, "Accessible.") == 0 && known(a.value->text))
                    drop = true;
        if (drop)
        {
            note(c->loc, { c->kind == "Binding" ? std::string("Binding") : c->on_prop });
            it = e.children.erase(it);
        }
        else
            ++it;
    }
    for (auto it = e.children.begin(); it != e.children.end();)
    {
        dilc::Element* c = it->get();
        if (c)
            strip_element(*c, first, found);
        // A PropertyChanges that changed only Accessible.* changes nothing now:
        // gone with them, under the same warning, rather than refused as one
        // written empty (dilc review 2026-10-21d #2).
        bool emptied = c && c->kind == "PropertyChanges" && c->stripped_accessible && c->handlers.empty();
        if (emptied)
            for (const dilc::Assignment& a : c->props)
                if (a.name != "target" && a.name != "restoreEntryValues" && a.name != "explicit")
                    emptied = false;
        it = emptied ? e.children.erase(it) : it + 1;
    }
    return found ? &first : nullptr;
}

// Without --accessibility: the file's `Accessible.*` gone, before anything
// reads it. An app's own file that wrote some is told once; a shipped
// control's never is -- every control writes them, for the apps that ask.
void strip_accessible(dilc::File& file, const fs::path& path, bool warn)
{
    if (g_accessibility)
        return;
    dilc::Assignment first;
    bool             found = false;
    for (dilc::Component& c : file.components)
        if (c.root)
            strip_element(*c.root, first, found);
    if (found && warn)
        std::cerr << path.generic_string() << ":" << first.loc.line << ":" << first.loc.col
                  << ": warning: '" << first.name << "' and the file's other Accessible.* are "
                  << "left out: the app does not ask for accessibility (dil_app(... ACCESSIBILITY))\n";
}

} // namespace

// `--module audio` and kin: controls/<name>/, searched after common/.
std::vector<std::string> g_modules;

std::vector<std::string> style_dirs(const std::string& controls, const std::string& style)
{
    std::vector<std::string> d = { style };
    // (a chain, each read once: a style naming itself, or two each other, ends it)
    for (size_t i = 0; i < d.size() && d.size() < 8; ++i)
    {
        std::ifstream in(fs::path(controls) / d[i] / "base.txt");
        std::string   base;
        if (in && (in >> base) && !base.empty() && std::find(d.begin(), d.end(), base) == d.end())
            d.push_back(base);
    }
    return d;
}

namespace {
// The directories a control is looked for in, in order.
std::vector<std::string> control_dirs()
{
    std::vector<std::string> d = style_dirs(g_controls, g_style);
    d.push_back("common");
    for (const std::string& m : g_modules)
        d.push_back(m);
    return d;
}
} // namespace

// Every file loaded into this run beside the one being compiled -- a control,
// a theme, anything imported -- so that what several of them use is read once.
std::vector<fs::path> g_loaded_files;

namespace {
// What find_control() answered, per run: every capitalised `Name.` in every
// file loaded asks (Math., Dil., Component. ...), and each answer costs a
// file-system probe per directory searched. Keyed by the switches that change
// the answer, so a different --controls, --style or --module starts afresh.
std::map<std::string, fs::path>& control_memo()
{
    static std::map<std::string, fs::path> m;
    return m;
}
std::string& control_memo_key()
{
    static std::string k;
    return k;
}

// A file's top-level names and imports, per run, for component_file(): what
// it searches is which file declares a name, which needs no fresh parse of
// the same import for every component and every base level.
struct FileIndex
{
    bool                     ok = false;
    std::vector<std::string> components;
    std::vector<std::string> bases;   // what each of `components` is based on
    std::vector<std::string> imports;
};
std::map<std::string, FileIndex>& file_index()
{
    static std::map<std::string, FileIndex> m;
    return m;
}
} // namespace

// Forgets what one run learnt about files: the start of each compiled file
// (load_file), as --extract-strings and an editor's overlays may read the
// same paths again with other contents.
void forget_run_caches()
{
    control_memo().clear();
    file_index().clear();
}

// Where the control or global called `kind` is declared, or an empty path.
fs::path find_control(const std::string& kind)
{
    if (g_controls.empty())
        return {};
    std::string key = g_controls + "|" + g_style;
    for (const std::string& m : g_modules)
        key += "|" + m;
    if (key != control_memo_key())
    {
        control_memo().clear();
        control_memo_key() = key;
    }
    const auto known = control_memo().find(kind);
    if (known != control_memo().end())
        return known->second;
    fs::path& out = control_memo()[kind];
    std::error_code ec;
    for (const std::string& sub : control_dirs())
    {
        // Spelled as load_file() spells every path: the directory baked into
        // dilc is `<compiler>/../controls`.
        const fs::path target = (fs::path(g_controls) / sub / control_file(kind)).lexically_normal();
        if (fs::exists(target, ec))
            return out = target;
    }
    return out;   // empty: none, remembered as such
}

// Every control the style ships, by the name a .dil writes: "spin_box.dil" ->
// "SpinBox". The style's own directory and common/, as find_control() searches
// them; theme.dil holds a global, not a control, and is left out.
std::vector<std::string> control_names()
{
    std::vector<std::string> out;
    if (g_controls.empty())
        return out;
    std::error_code ec;
    for (const std::string& sub : control_dirs())
    {
        const fs::path dir = fs::path(g_controls) / sub;
        if (!fs::is_directory(dir, ec))
            continue;
        for (const fs::directory_entry& f : fs::directory_iterator(dir, ec))
        {
            if (f.path().extension() != ".dil" || f.path().stem() == "theme")
                continue;
            std::string name;
            bool        up = true;
            for (const char c : f.path().stem().string())
            {
                if (c == '_') { up = true; continue; }
                name += up && c >= 'a' && c <= 'z' ? (char)(c - 'a' + 'A') : c;
                up = false;
            }
            if (std::find(out.begin(), out.end(), name) == out.end())
                out.push_back(name);
        }
    }
    std::sort(out.begin(), out.end());
    return out;
}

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

// `label: CheckBox { ... }` written on an element: a slot's value parses as a
// struct literal, so collect_kinds() does not see the control in it. Every
// capitalised literal name, nested ones too -- a struct's name among them,
// which is why these are looked up as names rather than as elements.
void collect_literal_kinds(const dilc::Expr& x, std::vector<std::string>& out)
{
    if (x.kind == dilc::ExprKind::StructLit && !x.text.empty() && x.text[0] >= 'A' && x.text[0] <= 'Z' &&
        std::find(out.begin(), out.end(), x.text) == out.end())
        out.push_back(x.text);
    for (const dilc::ExprPtr& a : x.a)
        if (a)
            collect_literal_kinds(*a, out);
}

void collect_literal_kinds(const dilc::Element& e, std::vector<std::string>& out)
{
    for (const dilc::Assignment& a : e.props)
        if (a.value)
            collect_literal_kinds(*a.value, out);
    for (const dilc::ElementPtr& kid : e.children)
        if (kid)
            collect_literal_kinds(*kid, out);
}

// Every capitalised name an expression reads a member of or calls through --
// `Theme.accent`, `Dil.rgba(...)` -- walked over the AST, so a name read only
// inside a string's hole or a template literal is found too: the token scan
// saw a hole as one String token, and `"{Theme.accent}"` reached sema with
// Theme never loaded (dilc review 2026-10-19).
void collect_qualifiers(const dilc::Expr& x, std::vector<std::string>& out);

void collect_qualifiers(const dilc::Block& b, std::vector<std::string>& out)
{
    for (const dilc::StmtPtr& s : b)
    {
        if (!s)
            continue;
        for (const dilc::ExprPtr* x : { &s->target, &s->value, &s->end })
            if (*x)
                collect_qualifiers(**x, out);
        collect_qualifiers(s->body, out);
        collect_qualifiers(s->else_body, out);
    }
}

void collect_qualifiers(const dilc::Expr& x, std::vector<std::string>& out)
{
    const auto add = [&](const std::string& n) {
        if (!n.empty() && n[0] >= 'A' && n[0] <= 'Z' && std::find(out.begin(), out.end(), n) == out.end())
            out.push_back(n);
    };
    if (x.kind == dilc::ExprKind::Member && !x.a.empty() && x.a[0] && x.a[0]->kind == dilc::ExprKind::Ident)
        add(x.a[0]->text);
    if (x.kind == dilc::ExprKind::Call && x.object && x.object->kind == dilc::ExprKind::Ident)
        add(x.object->text);
    if (x.object)
        collect_qualifiers(*x.object, out);
    for (const dilc::ExprPtr& a : x.a)
        if (a)
            collect_qualifiers(*a, out);
    for (const dilc::InterpPart& p : x.parts)
        if (p.expr)
            collect_qualifiers(*p.expr, out);
    if (x.block)
        collect_qualifiers(x.block->stmts, out);
}

void collect_qualifiers(const dilc::FuncDecl& f, std::vector<std::string>& out)
{
    for (const dilc::Param& p : f.params)
        if (p.def)
            collect_qualifiers(*p.def, out);
    for (const dilc::ExprPtr& r : f.reads)
        if (r)
            collect_qualifiers(*r, out);
    collect_qualifiers(f.body.stmts, out);
}

void collect_qualifiers(const dilc::PropDecl& p, std::vector<std::string>& out)
{
    for (const dilc::ExprPtr* x : { &p.init, &p.twoway, &p.persist_by })
        if (*x)
            collect_qualifiers(**x, out);
}

void collect_qualifiers(const dilc::Element& e, std::vector<std::string>& out)
{
    for (const std::vector<dilc::Assignment>* list : { &e.props, &e.material })
        for (const dilc::Assignment& a : *list)
            if (a.value)
                collect_qualifiers(*a.value, out);
    for (const dilc::Handler& h : e.handlers)
        collect_qualifiers(h.body.stmts, out);
    for (const dilc::PropDecl& p : e.block_props)
        collect_qualifiers(p, out);
    for (const dilc::FuncDecl& f : e.local_func_decls)
        collect_qualifiers(f, out);
    for (const dilc::StateDecl& st : e.states)
    {
        if (st.when)
            collect_qualifiers(*st.when, out);
        for (const dilc::StateChange& ch : st.changes)
            if (ch.value)
                collect_qualifiers(*ch.value, out);
    }
    for (const dilc::ExprPtr* x : { &e.repeat_from, &e.repeat_to, &e.repeat_model, &e.repeat_cond,
                                    &e.repeat_active })
        if (*x)
            collect_qualifiers(**x, out);
    for (const dilc::ElementPtr& kid : e.children)
        if (kid)
            collect_qualifiers(*kid, out);
}

void collect_qualifiers(const dilc::File& f, std::vector<std::string>& out)
{
    for (const dilc::Component& c : f.components)
    {
        for (const dilc::PropDecl& p : c.props)
            collect_qualifiers(p, out);
        for (const dilc::FuncDecl& fn : c.funcs)
            collect_qualifiers(fn, out);
        if (c.root)
            collect_qualifiers(*c.root, out);
    }
    for (const dilc::GlobalDecl& g : f.globals)
    {
        for (const dilc::PropDecl& p : g.props)
            collect_qualifiers(p, out);
        for (const dilc::FuncDecl& fn : g.funcs)
            collect_qualifiers(fn, out);
    }
}

//-----------------------------------------------------------------------------
// A component that is another component: `Name : Dialog { }`
//-----------------------------------------------------------------------------

// Whether a file is one of the controls DIL ships (under --controls): what it
// writes is DIL's own -- its colour strings are CSS's whatever the app's are,
// and it may name things dil_*.
bool under_controls(const fs::path& p)
{
    if (g_controls.empty())
        return false;
    std::error_code ec;
    const fs::path  rel = fs::relative(fs::weakly_canonical(p, ec), fs::weakly_canonical(fs::path(g_controls), ec), ec);
    return !ec && !rel.empty() && rel.begin()->string() != "..";
}

namespace {

// `ToolTip { shared: true }`: a window's tip for the attached ToolTip.*.
bool is_shared_tip(const dilc::Element& e)
{
    if (e.kind != "ToolTip")
        return false;
    for (const dilc::Assignment& a : e.props)
        if (a.name == "shared" && a.value && a.value->kind == dilc::ExprKind::BoolLit && a.value->bval)
            return true;
    return false;
}

void strip_shared_tips(dilc::Element& e)
{
    for (auto it = e.children.begin(); it != e.children.end();)
    {
        dilc::Element* c = it->get();
        if (c && is_shared_tip(*c))
        {
            it = e.children.erase(it);
            continue;
        }
        if (c)
            strip_shared_tips(*c);
        ++it;
    }
}

// The first `ToolTip.*` an element (or one under it) writes, null for none.
const dilc::Assignment* first_tip(const dilc::Element& e)
{
    for (const dilc::Assignment& a : e.props)
        if (a.name.compare(0, 8, "ToolTip.") == 0)
            return &a;
    for (const dilc::ElementPtr& c : e.children)
        if (c)
            if (const dilc::Assignment* a = first_tip(*c))
                return a;
    return nullptr;
}

// Without tips (--no-tips: none of the app's own files writes ToolTip.*, as
// dil_app() found by reading them): the tips the shipped windows hold -- the
// ApplicationWindow's, each Window element's -- are left out, so an app with
// no tip links no ToolTip. An app file that writes one all the same (dil_app
// read it before the edit: CMake has not run since) is told how to get it.
void strip_tips(dilc::File& file, const fs::path& path, bool warn)
{
    if (!g_no_tips)
        return;
    if (under_controls(path))
    {
        for (dilc::Component& c : file.components)
            if (c.root)
                strip_shared_tips(*c.root);
        return;
    }
    if (!warn)
        return;
    for (dilc::Component& c : file.components)
        if (c.root)
            if (const dilc::Assignment* a = first_tip(*c.root))
            {
                std::cerr << path.generic_string() << ":" << a->loc.line << ":" << a->loc.col
                          << ": warning: '" << a->name << "' shows nothing: the app was configured with no "
                          << "ToolTip.* in its files (dilc --no-tips); run CMake again\n";
                return;
            }
}

} // namespace

// A file's declarations alone: no imports followed, nothing checked.
// `fid`: the file id to stamp, when it is a file already loaded under one --
// the compiled file itself (0), read again for a base declared in it -- or -1
// for its own (dilc review 2026-10-19: the re-read stamped the compiled file
// as another, and its errors came out twice, spelled two ways).
bool parse_only(const fs::path& path, dilc::File& out, std::vector<dilc::Token>& toks,
                dilc::Diags& diags, int fid)
{
    std::string src;
    if (!read_file(path, src))
    {
        std::cerr << "dilc: cannot read " << path.generic_string() << "\n";
        return false;
    }
    dilc::Diags own(path.generic_string());
    toks = dilc::lex(src, own);
    // Stamped with their own file before parsing, so the AST built from them
    // -- merged into another file's components, checked under that file's
    // Diags -- still knows where it was written (dilc review pass 2,
    // 2026-10-18).
    if (fid < 0)
        fid = dilc::register_loc_file(path.generic_string());
    for (dilc::Token& t : toks)
        t.loc.file = fid;
    out = dilc::parse(toks, own, under_controls(path), dilc::kNestCompiling);
    strip_accessible(out, path, false);
    strip_tips(out, path, false);
    if (own.failed())
    {
        for (const dilc::Diag& it : own.items())
        {
            // Named in the message, as it always was; the stamp comes off so
            // the printer does not name the file twice.
            dilc::Loc loc = it.loc;
            loc.file      = 0;
            diags.error(loc, path.generic_string() + ":" + std::to_string(it.loc.line) + ": " +
                                 it.msg);
        }
        return false;
    }
    return true;
}

fs::path component_in_imports(const std::string& name, const fs::path& path,
                              const std::vector<std::string>& imports, std::vector<fs::path>& seen);

// The file that declares a component called `name`, as seen from `path`: that
// file itself, what it imports (transitively), or a control the style ships.
fs::path component_file(const std::string& name, const fs::path& path, const dilc::File& file,
                        std::vector<fs::path>& seen)
{
    for (const dilc::Component& c : file.components)
        if (c.name == name)
            return path;
    std::vector<std::string> imports;
    for (const dilc::ImportDecl& imp : file.imports)
        imports.push_back(imp.path);
    return component_in_imports(name, path, imports, seen);
}

// A file's key in file_index(), as same_path() compares: case-insensitively
// on Windows.
std::string index_key(const fs::path& p)
{
    std::string key = p.generic_string();
#ifdef _WIN32
    for (char& ch : key)
        ch = (char)std::tolower((unsigned char)ch);
#endif
    return key;
}

// The same search through `path`'s imports, read from the run's index.
fs::path component_in_imports(const std::string& name, const fs::path& path,
                              const std::vector<std::string>& imports, std::vector<fs::path>& seen)
{
    for (const std::string& imp : imports)
    {
        const fs::path target = (path.parent_path() / imp).lexically_normal();
        bool           done   = false;
        for (const fs::path& s : seen)
            done = done || same_path(s, target);
        if (done)
            continue;
        seen.push_back(target);
        const std::string key = index_key(target);
        auto              at  = file_index().find(key);
        if (at == file_index().end())
        {
            FileIndex                 ix;
            dilc::File                theirs;
            std::vector<dilc::Token>  toks;
            dilc::Diags               quiet(key);
            ix.ok = parse_only(target, theirs, toks, quiet);
            for (const dilc::Component& c : theirs.components)
            {
                ix.components.push_back(c.name);
                ix.bases.push_back(c.base);
            }
            for (const dilc::ImportDecl& i : theirs.imports)
                ix.imports.push_back(i.path);
            at = file_index().emplace(key, std::move(ix)).first;
        }
        const FileIndex& ix = at->second;
        if (!ix.ok)
            continue;
        if (std::find(ix.components.begin(), ix.components.end(), name) != ix.components.end())
            return target;
        const fs::path found = component_in_imports(name, target, ix.imports, seen);
        if (!found.empty())
            return found;
    }
    return {};
}

// Puts `native { }` blocks at the top of `file`'s, in their order, skipping
// any whose text the file already holds: the same block reached twice, through
// two bases from one file, is one block. `File::native` is the same blocks as
// one text, kept in step.
void prepend_natives(dilc::File& file, std::vector<dilc::NativeBlock>::const_iterator from,
                     std::vector<dilc::NativeBlock>::const_iterator to)
{
    std::vector<dilc::NativeBlock> fresh;
    for (auto it = from; it != to; ++it)
    {
        bool have = false;
        for (const dilc::NativeBlock& nb : file.natives)
            have = have || nb.text == it->text;
        for (const dilc::NativeBlock& nb : fresh)
            have = have || nb.text == it->text;
        if (!have)
            fresh.push_back(*it);
    }
    if (fresh.empty())
        return;
    file.natives.insert(file.natives.begin(), fresh.begin(), fresh.end());
    file.native.clear();
    for (const dilc::NativeBlock& nb : file.natives)
    {
        if (!file.native.empty())
            file.native += "\n";
        file.native += nb.text;
    }
}

// "Menu" or "MenuBar" when that is what an element of `kind`, written in
// `file` at `path`, is or is based on, through however many components; ""
// when it is neither.
std::string menu_family(std::string kind, const fs::path& path, const dilc::File& file)
{
    const auto menu = [](const std::string& k) { return k == "Menu" || k == "MenuBar"; };
    // Through this file's own components first. One whose bases are merged
    // already says them in `ancestors`.
    for (int depth = 0; depth <= 16; ++depth)
    {
        if (menu(kind))
            return kind;
        if (kind.empty() || dilc::runtime_class(kind))
            return {};
        const dilc::Component* own = nullptr;
        for (const dilc::Component& c : file.components)
            if (c.name == kind)
                own = &c;
        if (!own)
            break;
        for (const std::string& a : own->ancestors)
            if (menu(a))
                return a;
        if (own->base == kind)
            return {};
        kind = own->base;
    }
    // ...then the files it imports, each name looked up from the file that
    // says it.
    std::vector<std::string> imports;
    for (const dilc::ImportDecl& imp : file.imports)
        imports.push_back(imp.path);
    fs::path from = path;
    for (int depth = 0; depth <= 16; ++depth)
    {
        if (menu(kind))
            return kind;
        if (kind.empty() || dilc::runtime_class(kind))
            return {};
        // In the file the last one was found in, else in what that imports.
        fs::path at_file = from;
        auto     at      = depth ? file_index().find(index_key(from)) : file_index().end();
        if (at == file_index().end() ||
            std::find(at->second.components.begin(), at->second.components.end(), kind) == at->second.components.end())
        {
            std::vector<fs::path> seen;
            at_file = component_in_imports(kind, from, imports, seen);
            if (at_file.empty())
                return {};
            at = file_index().find(index_key(at_file));
            if (at == file_index().end())
                return {};
        }
        const FileIndex& ix = at->second;
        const size_t     n  = (size_t)(std::find(ix.components.begin(), ix.components.end(), kind) - ix.components.begin());
        if (n >= ix.bases.size() || ix.bases[n] == kind)
            return {};
        kind    = ix.bases[n];
        imports = ix.imports;
        from    = at_file;
    }
    return {};
}

// What the parser does for elements written `Menu`, for components based on
// one, which only the loader can tell: `BarMenu : Menu { }`, `PowerMenu : Menu
// { }`.
//   - A menu with a title in a menu is a submenu, and in a MenuBar an entry,
//     whichever of the two is a component. It had no entry: nothing showed it.
//   - An Instantiator in a menu is a Repeater (Element::in_menu). Its copies
//     were nobody's children, and the menu showed none of them.
// Before the component's bases are merged in: its root is still written as
// what it is based on.
void nest_derived_menus(dilc::Element& el, const fs::path& path, const dilc::File& file,
                        const std::string& ids, std::map<std::string, std::string>& known, int& made)
{
    const auto family = [&](const std::string& kind) -> const std::string& {
        auto at = known.find(kind);
        if (at == known.end())
            at = known.emplace(kind, menu_family(kind, path, file)).first;
        return at->second;
    };
    for (dilc::ElementPtr& child : el.children)
    {
        if (!child)
            continue;
        const bool plain = child->slot_name.empty() && child->attached_as.empty();
        if (plain && child->kind == "Instantiator")
            child->in_menu = family(el.kind) == "Menu";
        else if (plain && dilc::has_title(*child) && !family(el.kind).empty() && family(child->kind) == "Menu")
            // (`ids` names the component: a base's ids and its derived one's
            // become one tree, where no two may be the same.)
            dilc::wrap_titled_menu(child, family(el.kind) == "MenuBar",
                                   child->id.empty() ? ids + std::to_string(made++) : std::string());
        nest_derived_menus(*child, path, file, ids, known, made);
    }
}

// Merges the component each of `file`'s components is based on into it, for
// every component whose base is not an element DIL has built in. `bases` gets
// the files the merged bodies came from: they are loaded as imports too, for
// what those bodies use. The natives of a base's file go to the top of this one's,
// since the merged code is compiled here. `chain` is the components being
// merged, outermost first, so that one based on itself through others is
// named as such.
bool merge_bases(dilc::Component& c, const fs::path& path, dilc::File& file, dilc::Diags& own,
                 std::vector<fs::path>& bases, int depth, std::vector<std::string>& chain)
{
    for (const std::string& seen : chain)
        if (seen == c.name)
        {
            std::string ring;
            for (const std::string& n : chain)
                ring += n + " -> ";
            own.error(c.loc, "'" + c.name + "' is based on itself: " + ring + c.name);
            return false;
        }
    if (depth > 16)
    {
        own.error(c.loc, "'" + c.name + "' is based on a chain of more than 16 components");
        return false;
    }
    chain.push_back(c.name);
    struct Pop { std::vector<std::string>& v; ~Pop() { v.pop_back(); } } pop{ chain };
    if (c.root)
    {
        std::map<std::string, std::string> known;
        int                                made = 0;
        nest_derived_menus(*c.root, path, file, "dil_submenu_" + c.name + "_", known, made);
    }
    while (dilc::runtime_class(c.base) == nullptr)
    {
        std::vector<fs::path> seen;
        fs::path              src = component_file(c.base, path, file, seen);
        if (src.empty() && !(c.base == c.name))
            src = find_control(c.base);
        if (src.empty())
            return true;   // sema says what it is not

        dilc::File               bf;
        std::vector<dilc::Token> toks;
        // A base declared in this same file is stamped as this file is.
        if (!parse_only(src, bf, toks, own, same_path(src, path) ? c.loc.file : -1))
            return false;

        dilc::Component* base = nullptr;
        for (dilc::Component& b : bf.components)
            if (b.name == c.base)
                base = &b;
        if (!base)
            return true;   // sema says what it is not
        if (src == path && base->name == c.name)
        {
            // The only definition of c.base is c itself: saying "resolved"
            // here left the caller's while loop spinning forever on
            // `B : B { }` reached through an import (dilc review 2026-10-18).
            own.error(c.loc, "'" + c.name + "' is based on itself");
            return false;
        }

        const size_t text_before   = bf.native.size();
        const size_t blocks_before = bf.natives.size();
        if (!merge_bases(*base, src, bf, own, bases, depth + 1, chain))
            return false;

        std::set<std::string> structs;
        for (const dilc::StructDecl& s : file.structs)
            structs.insert(s.name);
        for (const dilc::StructDecl& s : bf.structs)
            structs.insert(s.name);

        if (!dilc::inherit(c, *base, structs, own))
            return false;

        // What the base's own bases put on top of its file's natives is needed
        // here whichever file it came from; its file's own are needed unless
        // that is this file. Each block once: two components of this file
        // based on two of the same other file would otherwise paste that
        // file's natives twice, and a function defined in them twice over.
        (void)text_before;
        const size_t added_blocks = bf.natives.size() - blocks_before;
        if (src != path)
        {
            bool listed = false;
            for (const fs::path& b : bases)
                listed = listed || same_path(b, src);
            if (!listed)
                bases.push_back(src);
            prepend_natives(file, bf.natives.begin(), bf.natives.end());
        }
        else
        {
            prepend_natives(file, bf.natives.begin(), bf.natives.begin() + (long)added_blocks);
        }
    }
    return true;
}

// Loads `path` and everything it imports, transitively, into one File: the
// importing file's own declarations, with the imported ones marked. Imported
// components are checked here too, because instantiating one needs to know what
// it costs -- how many layout passes it needs, and which of its properties can
// change its size -- and that is what sema works out. They are not emitted: each
// file's own run compiles its own components, and this one includes their
// headers.
bool load_file(const fs::path& path_as_written, dilc::File& out, dilc::Diags& diags,
               std::vector<fs::path>& stack, bool imported)
{
    // One spelling for one file: `ui/../card.dil` is `card.dil`. Paths are
    // compared as written everywhere below -- what is already loaded, what is
    // being loaded -- and a file reached by two spellings was loaded twice, and
    // an import cycle through a `..` never recognised as one.
    const fs::path path = path_as_written.lexically_normal();

    // What is loaded once is loaded once per compiled file: --extract-strings
    // takes several inputs, each into a File of its own, and the second must
    // not find its imports and controls already "loaded" into the first.
    if (!imported)
    {
        g_loaded_files.clear();
        forget_run_caches();
    }

    for (const fs::path& seen : stack)
        if (same_path(seen, path))
        {
            std::string ring;
            for (const fs::path& s : stack)
                ring += s.filename().generic_string() + " -> ";
            std::cerr << path.generic_string() << ": error: import cycle: " << ring
                      << path.filename().generic_string() << "\n";
            return false;
        }

    std::string src;
    if (!read_file(path, src))
    {
        std::cerr << "dilc: cannot read " << path.generic_string() << "\n";
        return false;
    }

    dilc::Diags own(path.generic_string());
    std::vector<dilc::Token> toks = dilc::lex(src, own);
    // An imported file's tokens carry their file, so an error sema finds in
    // its components -- it checks them merged into the importing File, under
    // that file's Diags -- is reported against this file, not the importing
    // one (dilc review pass 2, 2026-10-18).
    if (imported)
    {
        const int fid = dilc::register_loc_file(path.generic_string());
        for (dilc::Token& t : toks)
            t.loc.file = fid;
    }
    dilc::File file = dilc::parse(toks, own, under_controls(path), dilc::kNestCompiling);
    strip_accessible(file, path, !imported && !under_controls(path));
    // Told for an imported file too: one dil_app was not given was not read.
    strip_tips(file, path, !under_controls(path));

    // `Name : Dialog { }`: what a component is based on is merged into it now,
    // so the rest of the compiler sees an ordinary one.
    std::vector<fs::path> bases;
    if (!own.failed())
        for (dilc::Component& c : file.components)
        {
            std::vector<std::string> chain;
            if (!merge_bases(c, path, file, own, bases, 0, chain))
                break;
        }

    if (own.failed())
    {
        // The importing file's own errors are already reported against it; only
        // an imported file's need saying which file they came from. That stays
        // in the message, as it always was, so the stamp comes off: the printer
        // would name the file a second time.
        for (const dilc::Diag& it : own.items())
        {
            dilc::Loc loc = it.loc;
            if (imported)
            {
                loc.file = 0;
                diags.error(loc, path.generic_string() + ":" + std::to_string(it.loc.line) +
                                     ": " + it.msg);
            }
            else
                diags.error(loc, it.msg);
        }
        return false;
    }

    stack.push_back(path);
    for (const dilc::ImportDecl& imp : file.imports)
    {
        const fs::path    target = (path.parent_path() / imp.path).lexically_normal();
        const std::string header = fs::path(imp.path).stem().string() + ".dil.h";

        // Two files can import the same one -- several controls import
        // icon_label.dil -- and what it declares must land here once.
        bool loaded = false;
        for (const fs::path& seen : g_loaded_files)
            loaded = loaded || same_path(seen, target);

        // ...but two different files with one name would both be written
        // as <stem>.dil.h, one over the other, and the C++ includes one of
        // them for both (dilc review 2026-10-19). Among the app's own files:
        // a control a style ships is replaced on purpose by a file of the
        // same name (samples/customstyleguide's brand style).
        if (!loaded && !under_controls(target))
        {
            const auto same_stem = [](const fs::path& a, const fs::path& b) {
                return same_path(a.stem(), b.stem());
            };
            std::vector<fs::path> others(stack.begin(), stack.end());
            for (const fs::path& seen : g_loaded_files)
                others.push_back(seen);
            for (const fs::path& other : others)
                if (!same_path(other, target) && same_stem(other, target) && !under_controls(other))
                {
                    dilc::Loc loc = imp.loc;
                    loc.file      = 0;
                    diags.error(loc, (imported ? path.generic_string() + ":" + std::to_string(imp.loc.line) + ": "
                                               : std::string()) +
                                         other.generic_string() + " and " + target.generic_string() +
                                         " would both be " + header + "; rename one");
                    return false;
                }
        }
        if (!loaded)
        {
            g_loaded_files.push_back(target);
            if (!load_file(target, out, diags, stack, true))
                return false;
        }
        bool listed = false;
        for (const std::string& h : out.headers)
            listed = listed || h == header;
        if (!listed)
            out.headers.push_back(header);
    }

    // The files the merged components' bodies were written in: what they use
    // has to be loaded here as well.
    for (const fs::path& target : bases)
    {
        const std::string header = target.stem().string() + ".dil.h";
        bool loaded = false;
        for (const fs::path& seen : g_loaded_files)
            loaded = loaded || same_path(seen, target);
        if (!loaded)
        {
            g_loaded_files.push_back(target);
            if (!load_file(target, out, diags, stack, true))
                return false;
        }
        bool listed = false;
        for (const std::string& h : out.headers)
            listed = listed || h == header;
        if (!listed)
            out.headers.push_back(header);
    }

    // Controls this file uses and nobody has declared. After the explicit
    // imports, so a component the file imported shadows the built-in, and
    // before this file's own components go into `out`, so a control is always
    // declared before whatever instantiates it.
    //
    // A name read with a dot -- `Theme.accent` -- is looked for too, which
    // is how a file gets the style's Theme global without importing it.
    if (!g_controls.empty())
    {
        std::vector<std::string> kinds;
        for (const dilc::Component& c : file.components)
            if (c.root)
                collect_kinds(*c.root, kinds);
        // Names written as elements: only a component or a native element
        // declares one of those, not a global of the same name -- `Window { }`
        // is window.dil's control, `Window.FullScreen` application_window.dil's
        // global.
        const std::vector<std::string> element_kinds = kinds;
        {
            std::vector<std::string> lits;
            for (const dilc::Component& c : file.components)
                if (c.root)
                    collect_literal_kinds(*c.root, lits);
            for (const std::string& k : lits)
                if (std::find(kinds.begin(), kinds.end(), k) == kinds.end())
                    kinds.push_back(k);
        }
        // What the expressions read through -- holes included -- and then,
        // for the names outside an expression (an attached property's
        // `Material.accent:`, a type's `Nav.Route`), the tokens.
        {
            std::vector<std::string> quals;
            collect_qualifiers(file, quals);
            for (const std::string& q : quals)
                if (std::find(kinds.begin(), kinds.end(), q) == kinds.end())
                    kinds.push_back(q);
        }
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
            for (const dilc::NativeElementDecl& n : f.native_elements)
                if (n.name == name) return true;
            for (const dilc::NativeTypeDecl& n : f.native_types)
                if (n.name == name) return true;
            for (const dilc::EnumDecl& e : f.enums)
                if (e.name == name) return true;
            for (const dilc::StructDecl& s : f.structs)
                if (s.name == name) return true;
            return false;
        };

        const auto declared_as_element = [](const dilc::File& f, const std::string& name) {
            for (const dilc::Component& c : f.components)
                if (c.name == name) return true;
            for (const dilc::NativeElementDecl& n : f.native_elements)
                if (n.name == name) return true;
            return false;
        };

        for (const std::string& kind : kinds)
        {
            if (dilc::runtime_class(kind))
                continue;
            const bool as_element =
                std::find(element_kinds.begin(), element_kinds.end(), kind) != element_kinds.end();
            if (as_element ? (declared_as_element(file, kind) || declared_as_element(out, kind))
                           : (declared_in(file, kind) || declared_in(out, kind)))
                continue;

            const fs::path target = find_control(kind);
            if (target.empty())
                continue;   // not a control either; sema says what it is

            const std::string header = target.stem().string() + ".dil.h";
            bool loaded = false;
            for (const fs::path& seen : g_loaded_files)
                loaded = loaded || same_path(seen, target);
            if (!loaded)
            {
                g_loaded_files.push_back(target);
                if (!load_file(target, out, diags, stack, true))
                    return false;
            }
            bool listed = false;
            for (const std::string& h : out.headers)
                listed = listed || h == header;
            if (!listed)
                out.headers.push_back(header);
        }
    }
    stack.pop_back();

    const std::string header = path.stem().string() + ".dil.h";

    for (dilc::EnumDecl& e : file.enums)
    {
        e.imported = imported;
        out.enums.push_back(std::move(e));
    }
    for (dilc::StructDecl& s : file.structs)
    {
        s.imported = imported;
        out.structs.push_back(std::move(s));
    }
    for (dilc::GlobalDecl& g : file.globals)
    {
        g.imported = imported;
        out.globals.push_back(std::move(g));
    }
    for (dilc::NativeTypeDecl& n : file.native_types)
    {
        n.imported = imported;
        out.native_types.push_back(std::move(n));
    }
    for (dilc::NativeElementDecl& n : file.native_elements)
    {
        n.imported = imported;
        out.native_elements.push_back(std::move(n));
    }
    // Two files declaring one component name both reach the C++, which then
    // redefines the class; said here instead, naming both (dilc review pass 2,
    // 2026-10-18). A component's file is undone from the header it was filed
    // under: <file stem>.dil.h. Duplicates inside one file are sema's to call.
    bool twice = false;
    const auto declared_file = [](const dilc::Component& c) {
        return (fs::path(c.dir) / fs::path(c.header).stem()).generic_string();
    };
    for (dilc::Component& c : file.components)
    {
        c.imported = imported;
        c.header   = header;
        c.dir      = path.parent_path().generic_string();
        for (const dilc::Component& have : out.components)
            if (have.name == c.name && !same_path(declared_file(have), path))
            {
                diags.error(c.loc, "component '" + c.name + "' is declared in " +
                                       declared_file(have) + " and in " + path.generic_string());
                twice = true;
                break;
            }
        out.components.push_back(std::move(c));
    }
    if (twice)
        return false;

    // An imported file's `native { }` belongs to its own generated .cpp.
    // ...and so are the Components it never uses: its own run says so.
    if (!imported)
    {
        out.native  = std::move(file.native);
        out.natives = std::move(file.natives);
        out.unused_components = std::move(file.unused_components);
    }
    return true;
}

} // namespace dilc::ld
