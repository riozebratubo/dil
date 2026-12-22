// dil-preview's layout editor. See layout_editor.h.
//
// The document is held as JSON, the way it is saved: every edit changes the
// JSON and builds it again with the real builder (dil::dyn::build), into the
// Host on the canvas. That costs a few milliseconds for a thousand nodes and
// means the editor can never show something the app would not.
//
// A node is named by its path: the indices that lead to it through
// "children" from the root. The builder makes one node of the tree for each
// document node, depth first, and none for a repeat (its copies are trees of
// their own), so the tree's node i and the document's i-th node in that same
// order are one node -- which is how a click on the canvas finds its path.

#include "layout_editor.h"
#include "layout_editor_bridge.h"
#include "panel_bridge.h"
#include "panel.dil.h"

#include "dil/runtime/dil_model.h"
#include "dil/runtime/dil_reflect.h"
#include "dil/support/dil_desktop.h"

#include <algorithm>
#include <cmath>
#include <cctype>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <sstream>

#if DIL_DYNAMIC
#include "layout_canvas.dil.h"
#include "dil/dyn/dil_dyn.h"
#include "dil/dyn/dil_host.h"
#include "dil/json/dil_json.h"
#endif

namespace layout_editor {

#if DIL_DYNAMIC

namespace json = dil::json;
namespace dyn  = dil::dyn;

namespace {

using Path = std::vector<int>;

struct Editor
{
    bool        on = false;
    std::string file, data_file, key_file;
    json::Value doc;
    json::Value data;   // the store's test values, as --layout-data holds them

    std::vector<std::string> undo, redo;   // the document as text, before each edit
    bool        dirty = false;
    std::string status;

    Path sel;   // the selected node; the root when empty

    std::unique_ptr<panelui::LayoutCanvas> canvas;
    dyn::BuildReport                        report;
    std::vector<Path>                       node_paths;   // the tree's node i is document node node_paths[i]
    bool                                    rebuild = true;

    bool        interact = false;   // taps go to the document instead of the editor
    std::string armed;              // a palette kind pressed and not yet dropped

    // A drag on the canvas: moving a node, or its resize handle.
    enum class Drag { None, Pending, Move, Resize } drag = Drag::None;
    dil::Vec2 drag_from{};
    float     start_w = 0, start_h = 0;   // the node's size in dp when the resize began
    Path      drop_target;                // the container a moved node would go into
    bool      has_drop = false;

    std::vector<std::string> actions;   // newest first
};

Editor& ed()
{
    static Editor e;
    return e;
}

// The canvas's Host, found through the reflection tables a preview build
// carries (the element is private to the generated class).
dil::Host* canvas_host()
{
    Editor& e = ed();
    if (!e.canvas)
        return nullptr;
    const dil::TypeInfo* t = e.canvas->type_info();
    if (!t || !t->element_at)
        return nullptr;
    for (int i = 0; i < t->element_count; ++i)
        if (t->elements[i].id && std::string(t->elements[i].id) == "host")
            return static_cast<dil::Host*>(t->element_at(e.canvas.get(), i));
    return nullptr;
}

//-- the document ---------------------------------------------------------------

std::string read_file(const std::string& path, bool& ok)
{
    std::ifstream in(std::filesystem::u8path(path), std::ios::binary);   // UTF-8 paths (review 2026-11-04d)
    ok = (bool)in;
    std::ostringstream ss;
    ss << in.rdbuf();
    return ss.str();
}

json::Value* node_at(json::Value& doc, const Path& p)
{
    json::Value* n = &doc;
    for (int i : p)
    {
        json::Value& kids = (*n)["children"];
        if (!kids.is_array() || i < 0 || (size_t)i >= kids.size())
            return nullptr;
        n = &kids[(size_t)i];
    }
    return n;
}

const dyn::KindDef* kind_of(const json::Value& node)
{
    const json::Value& t = node["type"];
    return t.is_string() ? dyn::find_kind(t.str()) : nullptr;
}

bool is_container(const json::Value& node)
{
    const dyn::KindDef* k = kind_of(node);
    return k && k->container;
}

// The children array of `node`, rebuilt with `fn` deciding its new contents:
// dil::json has no insert or erase in the middle of an array.
void rewrite_children(json::Value& node, const std::function<void(std::vector<json::Value>&)>& fn)
{
    std::vector<json::Value> kids;
    const json::Value&       old = node["children"];
    if (old.is_array())
        for (const json::Value& k : old)
            kids.push_back(k);
    fn(kids);
    if (kids.empty())
    {
        node.remove("children");
        return;
    }
    json::Value arr;
    arr.make_array();
    for (json::Value& k : kids)
        arr.push_back(std::move(k));
    node.set("children", std::move(arr));
}

// Keys in the order a person reads a node: its type and id, its properties as
// they were, its handlers, then what it holds.
json::Value canonical(const json::Value& n)
{
    if (n.is_array())
    {
        json::Value a;
        a.make_array();
        for (const json::Value& e : n)
            a.push_back(canonical(e));
        return a;
    }
    if (!n.is_object())
        return n;
    json::Value o;
    o.make_object();
    for (const char* first : { "type", "id", "repeat" })
        if (n.has(first))
            o.set(first, n[first]);
    for (const auto& m : n.members())
        if (m.first != "type" && m.first != "id" && m.first != "repeat" && m.first != "children" &&
            m.first != "template" && m.first.compare(0, 2, "on") != 0)
            o.set(m.first, canonical(m.second));
    for (const auto& m : n.members())
        if (m.first.compare(0, 2, "on") == 0 && m.first.size() > 2 && std::isupper((unsigned char)m.first[2]))
            o.set(m.first, m.second);
    for (const auto& m : n.members())
        if (m.first.compare(0, 2, "on") == 0 && !(m.first.size() > 2 && std::isupper((unsigned char)m.first[2])) &&
            m.first != "type" && m.first != "id")
            o.set(m.first, canonical(m.second));   // a property that happens to start "on"
    if (n.has("template"))
        o.set("template", canonical(n["template"]));
    if (n.has("children"))
        o.set("children", canonical(n["children"]));
    return o;
}

std::string text_of(const json::Value& doc) { return canonical(doc).dump(2) + "\n"; }

void edited(const std::string& what)
{
    Editor& e = ed();
    e.dirty   = true;
    e.rebuild = true;
    e.status  = what;
    dil::wake_host();
}

// Before every edit: what undo goes back to.
void remember()
{
    Editor& e = ed();
    e.undo.push_back(e.doc.dump());
    if (e.undo.size() > 200)
        e.undo.erase(e.undo.begin());
    e.redo.clear();
}

bool parse_doc(const std::string& text, json::Value& out)
{
    json::Options opt;
    opt.comments        = true;
    opt.trailing_commas = true;
    json::Error err;
    return json::parse(text, out, &err, opt);
}

// The tree's nodes in the builder's order, as document paths.
void walk_paths(const json::Value& n, const Path& p, std::vector<Path>& out)
{
    out.push_back(p);
    if (!n.is_object() || !n["type"].is_string())
        return;
    const json::Value& kids = n["children"];
    if (!kids.is_array())
        return;
    for (size_t i = 0; i < kids.size(); ++i)
    {
        if (kids[i].is_object() && kids[i].has("repeat"))
            continue;
        Path c = p;
        c.push_back((int)i);
        walk_paths(kids[i], c, out);
    }
}

std::string describe(const json::Value& n)
{
    std::string s = n["type"].is_string() ? n["type"].str() : std::string("?");
    if (n["id"].is_string() && !n["id"].str().empty())
        s += "  #" + n["id"].str();
    if (n.has("repeat"))
        s = "repeat " + n["repeat"].to_string();
    return s;
}

std::string path_text(const Path& p)
{
    std::string s;
    for (int i : p)
        s += (s.empty() ? "" : ".") + std::string("children[") + std::to_string(i) + "]";
    return s.empty() ? "(root)" : s;
}

void build_canvas()
{
    Editor& e = ed();
    if (!e.canvas || !e.rebuild)
        return;
    e.rebuild = false;
    e.report  = dyn::BuildReport();
    std::unique_ptr<dyn::Tree> t = dyn::build(e.doc, e.report, &dyn::store());
    if (dil::Host* h = canvas_host())
        h->set_content(std::move(t));
    e.node_paths.clear();
    walk_paths(e.doc, Path(), e.node_paths);
    if (!node_at(e.doc, e.sel))
        e.sel.clear();
}

void load_data()
{
    Editor& e = ed();
    if (!e.data.is_object())
        return;
    dyn::Store& st = dyn::store();
    for (const auto& m : e.data.members())
    {
        if (m.second.is_array())
        {
            std::vector<json::Value> rows;
            for (const json::Value& r : m.second)
                rows.push_back(r);
            st.list(m.first).assign(std::move(rows));
        }
        else
            st.set(m.first, m.second);
    }
}

//-- the canvas ------------------------------------------------------------------

dyn::Tree* tree()
{
    Editor& e = ed();
    dil::Host* h = canvas_host();
    return h ? h->content() : nullptr;
}

// The deepest node whose box holds `p`; `containers` asks for one that holds children.
int node_at_point(dil::Vec2 p, bool containers, const Path* not_inside)
{
    Editor&    e = ed();
    dyn::Tree* t = tree();
    if (!t)
        return -1;
    int best = -1;
    for (int i = 0; i < t->size() && (size_t)i < e.node_paths.size(); ++i)
    {
        dil::Item* it = t->item(i);
        if (!it || !it->frame.contains(p))
            continue;
        if (containers && !(t->kind(i) && t->kind(i)->container))
            continue;
        if (not_inside)
        {
            const Path& q = e.node_paths[(size_t)i];
            if (q.size() >= not_inside->size() && std::equal(not_inside->begin(), not_inside->end(), q.begin()))
                continue;   // the node itself, or inside it
        }
        best = i;   // later is deeper (or drawn later): it wins
    }
    return best;
}

dil::Item* selected_item()
{
    Editor&    e = ed();
    dyn::Tree* t = tree();
    if (!t)
        return nullptr;
    for (size_t i = 0; i < e.node_paths.size() && (int)i < t->size(); ++i)
        if (e.node_paths[i] == e.sel)
            return t->item((int)i);
    return nullptr;
}

dil::Rect handle_rect(const dil::Item& it)
{
    const float s = 10.0f;
    return dil::Rect{ it.frame.right() - s * 0.5f, it.frame.bottom() - s * 0.5f, s, s };
}

// `node` moved to be the last child of the container at `into`.
bool move_into(const Path& from, Path into)
{
    Editor& e = ed();
    if (from.empty())
        return false;
    if (into.size() >= from.size() && std::equal(from.begin(), from.end(), into.begin()))
        return false;   // into itself or something inside it
    json::Value* src = node_at(e.doc, from);
    json::Value* dst = node_at(e.doc, into);
    if (!src || !dst || !is_container(*dst))
        return false;
    remember();
    const json::Value moving = *src;
    Path              parent(from.begin(), from.end() - 1);
    const int         idx = from.back();
    rewrite_children(*node_at(e.doc, parent), [&](std::vector<json::Value>& k) { k.erase(k.begin() + idx); });
    // Removing it moved its later siblings up one: the target's path too, when it was one of them.
    if (into.size() >= from.size() && std::equal(parent.begin(), parent.end(), into.begin()) &&
        into[parent.size()] > idx)
        --into[parent.size()];
    json::Value* target = node_at(e.doc, into);
    int          at     = 0;
    rewrite_children(*target, [&](std::vector<json::Value>& k) {
        k.push_back(moving);
        at = (int)k.size() - 1;
    });
    e.sel = into;
    e.sel.push_back(at);
    edited("moved into " + describe(*node_at(e.doc, into)));
    return true;
}

json::Value new_node(const std::string& kind)
{
    json::Value n;
    n.make_object();
    n.set("type", kind);
    if (kind == "Text" || kind == "Label")
        n.set("text", "Text");
    else if (kind == "Button")
        n.set("text", "Button");
    else if (kind == "Rectangle")
    {
        n.set("width", 80);
        n.set("height", 40);
        n.set("color", "#d0d0d8");
    }
    return n;
}

// A new node: into `container` (appended), or after the selection when that
// holds nothing.
void insert_kind(const std::string& kind, const Path& at_container)
{
    Editor& e = ed();
    if (!dyn::find_kind(kind))
        return;
    Path         into = at_container;
    json::Value* c    = node_at(e.doc, into);
    int          pos  = -1;
    if (!c || !is_container(*c))
    {
        if (into.empty())
        {
            e.status = "the root holds nothing; a document's root has to be a container to add to it";
            return;
        }
        pos = into.back() + 1;
        into.pop_back();
        c = node_at(e.doc, into);
        if (!c || !is_container(*c))
            return;
    }
    remember();
    int placed = 0;
    rewrite_children(*node_at(e.doc, into), [&](std::vector<json::Value>& k) {
        if (pos < 0 || pos > (int)k.size())
            pos = (int)k.size();
        k.insert(k.begin() + pos, new_node(kind));
        placed = pos;
    });
    e.sel = into;
    e.sel.push_back(placed);
    edited("added a " + kind);
}

} // namespace

bool available() { return true; }

bool start(const std::string& doc, const std::string& data, std::string& error)
{
    Editor& e   = ed();
    e.file      = doc;
    e.data_file = data;
    bool        ok = false;
    std::string text = read_file(doc, ok);
    if (!ok)
    {
        // A new document: an empty Column to build in.
        e.doc.make_object();
        e.doc.set("type", "Column");
        e.doc.set("spacing", 8);
        e.dirty  = true;
        e.status = "a new document; save writes " + doc;
    }
    else if (!parse_doc(text, e.doc) || !e.doc.is_object())
    {
        error = doc + " is not a JSON object";
        return false;
    }
    if (!data.empty())
    {
        std::string dt = read_file(data, ok);
        if (ok && !parse_doc(dt, e.data))
        {
            error = data + " is not JSON";
            return false;
        }
    }
    if (!e.data.is_object())
        e.data.make_object();
    load_data();
    e.canvas.reset(new panelui::LayoutCanvas());
    e.on      = true;
    e.rebuild = true;
    return true;
}

bool active() { return ed().on; }

void build(dil::Ctx& c)
{
    Editor& e = ed();
    if (!e.canvas)
        return;
    build_canvas();
    e.canvas->build(c);
}

bool takes_mouse() { return active() && !ed().interact; }

void press(dil::Vec2 p)
{
    Editor& e = ed();
    e.drag_from = p;
    e.has_drop  = false;
    if (dil::Item* it = selected_item())
        if (handle_rect(*it).contains(p))
        {
            remember();
            const float s = dil::desktop::scale();
            e.start_w     = it->frame.w / s;
            e.start_h     = it->frame.h / s;
            e.drag        = Editor::Drag::Resize;
            return;
        }
    const int hit = node_at_point(p, false, nullptr);
    if (hit >= 0)
    {
        e.sel = e.node_paths[(size_t)hit];
        dil::wake_host();
    }
    e.drag = Editor::Drag::Pending;
}

void move(dil::Vec2 p)
{
    Editor& e = ed();
    if (e.drag == Editor::Drag::Pending &&
        std::fabs(p.x - e.drag_from.x) + std::fabs(p.y - e.drag_from.y) > 6.0f && !e.sel.empty())
        e.drag = Editor::Drag::Move;
    if (e.drag == Editor::Drag::Resize)
    {
        const float  s = dil::desktop::scale();
        json::Value* n = node_at(e.doc, e.sel);
        if (!n)
            return;
        const int w = std::max(1, (int)std::lround(e.start_w + (p.x - e.drag_from.x) / s));
        const int h = std::max(1, (int)std::lround(e.start_h + (p.y - e.drag_from.y) / s));
        n->set("width", w);
        n->set("height", h);
        e.dirty   = true;
        e.rebuild = true;
        e.status  = "size " + std::to_string(w) + " x " + std::to_string(h) + " dp";
        dil::wake_host();
    }
    if (e.drag == Editor::Drag::Move)
    {
        const int t = node_at_point(p, true, &e.sel);
        e.has_drop  = t >= 0;
        if (t >= 0)
            e.drop_target = e.node_paths[(size_t)t];
        dil::wake_host();
    }
}

void release(dil::Vec2 p)
{
    Editor& e = ed();
    move(p);
    if (e.drag == Editor::Drag::Move && e.has_drop)
        move_into(e.sel, e.drop_target);
    e.drag     = Editor::Drag::None;
    e.has_drop = false;
    dil::wake_host();
}

bool drop_from_panel(dil::Vec2 p)
{
    Editor& e = ed();
    if (!e.on || e.armed.empty())
        return false;
    const std::string kind = e.armed;
    e.armed.clear();
    const int t = node_at_point(p, true, nullptr);
    insert_kind(kind, t >= 0 ? e.node_paths[(size_t)t] : Path());
    return true;
}

void draw_overlay(dil::DrawList& dl, dil::Vec2 mouse, bool mouse_in_device)
{
    Editor& e = ed();
    if (!e.on)
        return;
    dyn::Tree* t = tree();
    if (!t)
        return;
    const uint32_t accent = 0xFFE8A040u;   // ABGR
    if (mouse_in_device && e.drag == Editor::Drag::None && !e.interact)
    {
        const int h = node_at_point(mouse, false, nullptr);
        if (h >= 0)
            if (dil::Item* it = t->item(h))
                dl.add_rect(dil::Vec2(it->frame.x, it->frame.y), dil::Vec2(it->frame.right(), it->frame.bottom()),
                            0x80E8A040u, 0.0f, 1.0f);
    }
    if (e.has_drop)
        for (size_t i = 0; i < e.node_paths.size() && (int)i < t->size(); ++i)
            if (e.node_paths[i] == e.drop_target)
                if (dil::Item* it = t->item((int)i))
                    dl.add_rect_filled(dil::Vec2(it->frame.x, it->frame.y),
                                       dil::Vec2(it->frame.right(), it->frame.bottom()), 0x3040C060u);
    if (dil::Item* it = selected_item())
    {
        dl.add_rect(dil::Vec2(it->frame.x, it->frame.y), dil::Vec2(it->frame.right(), it->frame.bottom()), accent,
                    0.0f, 2.0f);
        const dil::Rect hr = handle_rect(*it);
        dl.add_rect_filled(dil::Vec2(hr.x, hr.y), dil::Vec2(hr.right(), hr.bottom()), accent);
    }
}

namespace {

std::vector<std::string> g_script;
size_t                   g_script_at = 0;
dil::Vec2 (*g_to_window)(float, float) = nullptr;

std::string trim(const std::string& s)
{
    const size_t a = s.find_first_not_of(" \t");
    const size_t b = s.find_last_not_of(" \t");
    return a == std::string::npos ? std::string() : s.substr(a, b - a + 1);
}

std::vector<float> numbers(const std::string& s)
{
    std::vector<float> out;
    std::string        one;
    for (char c : s + ",")
    {
        if (c == ',')
        {
            if (!one.empty())
                out.push_back((float)std::atof(one.c_str()));
            one.clear();
        }
        else
            one.push_back(c);
    }
    return out;
}

} // namespace

void script(const std::string& commands, dil::Vec2 (*to_window)(float, float))
{
    g_script.clear();
    std::string one;
    for (char c : commands + ";")
    {
        if (c == ';')
        {
            if (!trim(one).empty())
                g_script.push_back(trim(one));
            one.clear();
        }
        else
            one.push_back(c);
    }
    g_script_at = 0;
    g_to_window = to_window;
}

bool script_step()
{
    if (g_script_at >= g_script.size())
        return false;
    const std::string cmd  = g_script[g_script_at++];
    const size_t      sp   = cmd.find(' ');
    const std::string verb = cmd.substr(0, sp);
    const std::string arg  = sp == std::string::npos ? std::string() : trim(cmd.substr(sp + 1));
    auto win = [](float x, float y) { return g_to_window ? g_to_window(x, y) : dil::Vec2(x, y); };
    auto kv  = [&](std::string& k, std::string& v) {
        const size_t eq = arg.find('=');
        k               = trim(arg.substr(0, eq));
        v               = eq == std::string::npos ? std::string() : trim(arg.substr(eq + 1));
    };
    printf("dil-preview: edit-do: %s\n", cmd.c_str());
    if (verb == "select")
        panelui::editor_select(std::atoi(arg.c_str()));
    else if (verb == "add")
        panelui::editor_add(arg);
    else if (verb == "set")
    {
        std::string k, v;
        kv(k, v);
        panelui::editor_set_prop(k, v);
    }
    else if (verb == "id")
        panelui::editor_set_id(arg);
    else if (verb == "data")
    {
        std::string k, v;
        kv(k, v);
        panelui::editor_set_data(k, v);
    }
    else if (verb == "delete")   panelui::editor_delete();
    else if (verb == "up")       panelui::editor_up();
    else if (verb == "down")     panelui::editor_down();
    else if (verb == "in")       panelui::editor_indent();
    else if (verb == "out")      panelui::editor_outdent();
    else if (verb == "undo")     panelui::editor_undo();
    else if (verb == "redo")     panelui::editor_redo();
    else if (verb == "save")     panelui::editor_save();
    else if (verb == "interact") panelui::editor_toggle_interact();
    else if (verb == "sign")
    {
        panelui::editor_set_key_path(arg);
        panelui::editor_sign();
    }
    else if (verb == "click" || verb == "drag")
    {
        const std::vector<float> n = numbers(arg);
        if (n.size() < 2)
            return true;
        const dil::Vec2 a = win(n[0], n[1]);
        const dil::Vec2 b = n.size() >= 4 ? win(n[2], n[3]) : a;
        if (ed().interact)
        {
            printf("dil-preview: edit-do: %s is the editor's; turn `interact` off first\n", verb.c_str());
            return true;
        }
        press(a);
        if (verb == "drag")
            for (int k = 1; k <= 8; ++k)
                move(dil::Vec2(a.x + (b.x - a.x) * k / 8.0f, a.y + (b.y - a.y) * k / 8.0f));
        release(b);
    }
    else if (verb == "drop")
    {
        // drop Text@300,400
        const size_t at = arg.find('@');
        if (at == std::string::npos)
            return true;
        const std::vector<float> n = numbers(arg.substr(at + 1));
        if (n.size() < 2)
            return true;
        ed().armed = arg.substr(0, at);
        drop_from_panel(win(n[0], n[1]));
    }
    else
        printf("dil-preview: edit-do: unknown command '%s'\n", verb.c_str());
    if (!ed().status.empty())
        printf("dil-preview: editor: %s\n", ed().status.c_str());
    // What a check reads: the document's problems after the command, as the
    // panel lists them.
    build_canvas();
    for (const std::string& p : ed().report.errors)
        printf("dil-preview: problem: %s\n", p.c_str());
    return true;
}

#else   // no DYNAMIC: nothing to edit

void script(const std::string&, dil::Vec2 (*)(float, float)) {}
bool script_step() { return false; }
bool available() { return false; }
bool start(const std::string&, const std::string&, std::string& error)
{
    error = "a data layout needs an app that says DYNAMIC (dil_app(... DYNAMIC ...)): only its preview has "
            "the builder and the kinds a document names";
    return false;
}
bool active() { return false; }
void build(dil::Ctx&) {}
void draw_overlay(dil::DrawList&, dil::Vec2, bool) {}
bool takes_mouse() { return false; }
void press(dil::Vec2) {}
void move(dil::Vec2) {}
void release(dil::Vec2) {}
bool drop_from_panel(dil::Vec2) { return false; }

#endif

} // namespace layout_editor

//-----------------------------------------------------------------------------
// The panel's side (panel_bridge.h)
//-----------------------------------------------------------------------------

namespace panelui {

#if DIL_DYNAMIC

namespace {

using layout_editor::ed;
namespace json = dil::json;
namespace dyn  = dil::dyn;

template <class Row>
dil::Model<Row>* keep(dil::VecModel<Row>& m, std::vector<Row> rows)
{
    if (rows != m.rows())
        m.assign(std::move(rows));
    return &m;
}

json::Value* selected_node() { return layout_editor::node_at(ed().doc, ed().sel); }

// What a field typed into the inspector becomes in the document: a number
// where the property takes one and the text is one, true/false for a bool,
// text otherwise ("fill", "50% - 8", "#3366ff", "12px", "@key").
json::Value value_from(const dyn::PropDef* def, const std::string& text)
{
    char*        end = nullptr;
    const double d   = std::strtod(text.c_str(), &end);
    const bool   num = !text.empty() && end && *end == '\0';
    if (def && def->type == dyn::VType::Bool && (text == "true" || text == "false"))
        return json::Value(text == "true");
    if (num && def &&
        (def->type == dyn::VType::Real || def->type == dyn::VType::Int || def->type == dyn::VType::Size))
    {
        if (d == std::floor(d) && std::fabs(d) < 1e15)
            return json::Value((long long)d);
        return json::Value(d);
    }
    return json::Value(text);
}

const char* vtype_name(dyn::VType t)
{
    switch (t)
    {
    case dyn::VType::Real:   return "real";
    case dyn::VType::Int:    return "int";
    case dyn::VType::Bool:   return "bool";
    case dyn::VType::String: return "string";
    case dyn::VType::Color:  return "color";
    case dyn::VType::Size:   return "size";
    case dyn::VType::Enum:   return "enum";
    case dyn::VType::Image:  return "image";
    }
    return "?";
}

} // namespace

dil::Model<EdNodeRow>* editor_nodes()
{
    static dil::VecModel<EdNodeRow> m;
    std::vector<EdNodeRow>          rows;
    layout_editor::Editor&          e = ed();
    if (e.on)
    {
        std::function<void(const json::Value&, const layout_editor::Path&)> walk =
            [&](const json::Value& n, const layout_editor::Path& p) {
                EdNodeRow r;
                r.depth    = (int)p.size();
                r.label    = layout_editor::describe(n);
                r.selected = p == e.sel;
                rows.push_back(r);
                const json::Value& kids = n["children"];
                if (kids.is_array())
                    for (size_t i = 0; i < kids.size(); ++i)
                    {
                        layout_editor::Path c = p;
                        c.push_back((int)i);
                        walk(kids[i], c);
                    }
            };
        walk(e.doc, layout_editor::Path());
    }
    return keep(m, std::move(rows));
}

// The outline's row i, as a path: the same walk.
static bool row_path(int row, layout_editor::Path& out)
{
    int                                                                  n = 0;
    bool                                                                 found = false;
    std::function<void(const json::Value&, const layout_editor::Path&)> walk =
        [&](const json::Value& node, const layout_editor::Path& p) {
            if (found)
                return;
            if (n++ == row)
            {
                out   = p;
                found = true;
                return;
            }
            const json::Value& kids = node["children"];
            if (kids.is_array())
                for (size_t i = 0; i < kids.size() && !found; ++i)
                {
                    layout_editor::Path c = p;
                    c.push_back((int)i);
                    walk(kids[i], c);
                }
        };
    walk(ed().doc, layout_editor::Path());
    return found;
}

dil::Model<EdPropRow>* editor_props()
{
    static dil::VecModel<EdPropRow> m;
    std::vector<EdPropRow>          rows;
    const json::Value*              n = ed().on ? selected_node() : nullptr;
    const dyn::KindDef*             k = n ? layout_editor::kind_of(*n) : nullptr;
    std::vector<std::string>        seen;
    for (const dyn::KindDef* kd = k; kd; kd = kd->base)
        for (int i = 0; i < kd->count; ++i)
        {
            const dyn::PropDef& p = kd->props[i];
            if (std::find(seen.begin(), seen.end(), p.name) != seen.end())
                continue;
            seen.push_back(p.name);
            EdPropRow r;
            r.name = p.name;
            r.kind = vtype_name(p.type);
            if (p.type == dyn::VType::Enum)
            {
                for (int j = 0; j < p.enum_count; ++j)
                    r.hint += (j ? " | " : "") + std::string(p.enum_names[j]);
            }
            else if (p.type == dyn::VType::Size)
                r.hint = "dp, fill, content, 50% - 8";
            else if (p.type == dyn::VType::Color)
                r.hint = "#rrggbb";
            const json::Value& v = (*n)[p.name];
            r.set                = !v.is_null();
            r.value              = v.is_null() ? "" : v.is_string() ? v.str() : v.dump();
            rows.push_back(r);
        }
    // Handlers: what a node's signals can name.
    if (k)
        for (int i = 0; i < k->signal_count; ++i)
        {
            std::string h = std::string("on") + (char)std::toupper((unsigned char)k->signals[i].name[0]) +
                            (k->signals[i].name + 1);
            EdPropRow r;
            r.name                = h;
            r.kind                = "action";
            r.hint                = "an action's name";
            const json::Value& v  = (*n)[h];
            r.set                 = v.is_string();
            r.value               = v.is_string() ? v.str() : "";
            rows.push_back(r);
        }
    // What the node sets first, then what it could: a kind has dozens.
    std::stable_partition(rows.begin(), rows.end(), [](const EdPropRow& r) { return r.set; });
    return keep(m, std::move(rows));
}

dil::Model<EdKindRow>* editor_kinds()
{
    static dil::VecModel<EdKindRow> m;
    std::vector<EdKindRow>          rows;
    if (ed().on)
        for (const dyn::KindDef* k : dyn::kinds())
        {
            EdKindRow r;
            r.name      = k->name;
            r.container = k->container;
            r.armed     = ed().armed == k->name;
            rows.push_back(r);
        }
    return keep(m, std::move(rows));
}

dil::Model<EdDataRow>* editor_data()
{
    static dil::VecModel<EdDataRow> m;
    std::vector<EdDataRow>          rows;
    if (ed().on && ed().data.is_object())
        for (const auto& kv : ed().data.members())
        {
            EdDataRow r;
            r.key   = kv.first;
            r.value = kv.second.dump();
            rows.push_back(r);
        }
    return keep(m, std::move(rows));
}

dil::Model<LogRow>* editor_errors()
{
    static dil::VecModel<LogRow> m;
    std::vector<LogRow>          rows;
    if (ed().on)
        for (const std::string& s : ed().report.errors)
        {
            LogRow r;
            r.text = s;
            rows.push_back(r);
        }
    return keep(m, std::move(rows));
}

dil::Model<LogRow>* editor_actions()
{
    static dil::VecModel<LogRow> m;
    std::vector<LogRow>          rows;
    for (const std::string& s : ed().actions)
    {
        LogRow r;
        r.text = s;
        rows.push_back(r);
    }
    return keep(m, std::move(rows));
}

bool        editor_on() { return ed().on; }
std::string editor_file() { return ed().file; }
bool        editor_dirty() { return ed().dirty; }
std::string editor_status() { return ed().status; }
bool        editor_interact() { return ed().interact; }
std::string editor_key_path() { return ed().key_file; }
int         editor_node_count() { return (int)ed().node_paths.size(); }
int         editor_error_count() { return (int)ed().report.errors.size(); }
int         editor_action_count() { return (int)ed().actions.size(); }
bool        editor_can_undo() { return !ed().undo.empty(); }
bool        editor_can_redo() { return !ed().redo.empty(); }

std::string editor_selected()
{
    const json::Value* n = ed().on ? selected_node() : nullptr;
    return n ? layout_editor::describe(*n) + "   " + layout_editor::path_text(ed().sel) : std::string();
}

std::string editor_node_id()
{
    const json::Value* n = ed().on ? selected_node() : nullptr;
    return n && (*n)["id"].is_string() ? (*n)["id"].str() : std::string();
}

void editor_select(int row)
{
    layout_editor::Path p;
    if (row_path(row, p))
    {
        ed().sel = p;
        dil::wake_host();
    }
}

void editor_set_prop(std::string name, std::string value)
{
    json::Value* n = selected_node();
    if (!n)
        return;
    const dyn::KindDef* k   = layout_editor::kind_of(*n);
    const dyn::PropDef* def = k ? dyn::find_prop(*k, name) : nullptr;
    layout_editor::remember();
    if (value.empty())
        n->remove(name);
    else
        n->set(name, value_from(def, value));
    layout_editor::edited(name + (value.empty() ? " cleared" : " set"));
}

void editor_set_id(std::string id)
{
    json::Value* n = selected_node();
    if (!n)
        return;
    layout_editor::remember();
    if (id.empty())
        n->remove("id");
    else
        n->set("id", id);
    layout_editor::edited(id.empty() ? "id cleared" : "id set");
}

void editor_arm(std::string kind)
{
    ed().armed = kind;
}

void editor_add(std::string kind)
{
    ed().armed.clear();
    layout_editor::insert_kind(kind, ed().sel);
}

void editor_delete()
{
    layout_editor::Editor& e = ed();
    if (e.sel.empty())
    {
        e.status = "the root cannot be deleted";
        return;
    }
    layout_editor::remember();
    layout_editor::Path parent(e.sel.begin(), e.sel.end() - 1);
    const int           idx = e.sel.back();
    layout_editor::rewrite_children(*layout_editor::node_at(e.doc, parent),
                                    [&](std::vector<json::Value>& k) { k.erase(k.begin() + idx); });
    e.sel = parent;
    layout_editor::edited("deleted");
}

static void shift(int by)
{
    layout_editor::Editor& e = ed();
    if (e.sel.empty())
        return;
    layout_editor::Path parent(e.sel.begin(), e.sel.end() - 1);
    json::Value*        p   = layout_editor::node_at(e.doc, parent);
    const int           idx = e.sel.back();
    const int           to  = idx + by;
    if (!p || to < 0 || (size_t)to >= p->get("children").size())
        return;
    layout_editor::remember();
    layout_editor::rewrite_children(*p, [&](std::vector<json::Value>& k) { std::swap(k[(size_t)idx], k[(size_t)to]); });
    e.sel.back() = to;
    layout_editor::edited(by < 0 ? "moved up" : "moved down");
}

void editor_up() { shift(-1); }
void editor_down() { shift(1); }

void editor_indent()
{
    layout_editor::Editor& e = ed();
    if (e.sel.empty() || e.sel.back() == 0)
        return;
    layout_editor::Path into = e.sel;
    --into.back();   // the sibling before it
    const json::Value* t = layout_editor::node_at(e.doc, into);
    if (!t || !layout_editor::is_container(*t))
    {
        e.status = "the node before it holds nothing";
        return;
    }
    layout_editor::move_into(e.sel, into);
}

void editor_outdent()
{
    layout_editor::Editor& e = ed();
    if (e.sel.size() < 2)
        return;
    layout_editor::remember();
    layout_editor::Path parent(e.sel.begin(), e.sel.end() - 1);
    layout_editor::Path grand(parent.begin(), parent.end() - 1);
    const json::Value   moving = *layout_editor::node_at(e.doc, e.sel);
    const int           idx    = e.sel.back();
    layout_editor::rewrite_children(*layout_editor::node_at(e.doc, parent),
                                    [&](std::vector<json::Value>& k) { k.erase(k.begin() + idx); });
    const int at = parent.back() + 1;
    layout_editor::rewrite_children(*layout_editor::node_at(e.doc, grand),
                                    [&](std::vector<json::Value>& k) { k.insert(k.begin() + at, moving); });
    e.sel = grand;
    e.sel.push_back(at);
    layout_editor::edited("moved out");
}

void editor_undo()
{
    layout_editor::Editor& e = ed();
    if (e.undo.empty())
        return;
    e.redo.push_back(e.doc.dump());
    layout_editor::parse_doc(e.undo.back(), e.doc);
    e.undo.pop_back();
    layout_editor::edited("undone");
}

void editor_redo()
{
    layout_editor::Editor& e = ed();
    if (e.redo.empty())
        return;
    e.undo.push_back(e.doc.dump());
    layout_editor::parse_doc(e.redo.back(), e.doc);
    e.redo.pop_back();
    layout_editor::edited("redone");
}

void editor_save()
{
    layout_editor::Editor& e = ed();
    const std::string      text = layout_editor::text_of(e.doc);
    std::ofstream          o(std::filesystem::u8path(e.file), std::ios::binary);
    o << text;
    if (!o)
    {
        e.status = "cannot write " + e.file;
        return;
    }
    e.dirty = false;
    // The store's values beside it, when there are any and a file to put them in.
    if (!e.data_file.empty())
    {
        std::ofstream d(std::filesystem::u8path(e.data_file), std::ios::binary);
        d << e.data.dump(2) << "\n";
    }
    e.status = "saved " + std::to_string(text.size()) + " bytes";
}

void editor_set_key_path(std::string path)
{
    ed().key_file = path;
}

void editor_sign()
{
    layout_editor::Editor& e = ed();
    if (e.key_file.empty())
    {
        e.status = "name the private key's file first";
        return;
    }
    editor_save();
    bool              ok  = false;
    const std::string key = layout_editor::read_file(e.key_file, ok);
    if (!ok)
    {
        e.status = "cannot read " + e.key_file;
        return;
    }
    const std::string bytes = layout_editor::read_file(e.file, ok);
    std::string       sig, pub, err;
    if (!dyn::sign_document(bytes, key, sig, pub, err))
    {
        e.status = "not signed: " + err;
        return;
    }
    std::ofstream o(std::filesystem::u8path(e.file + ".sig"), std::ios::binary);
    o << sig << "\n";
    e.status = "signed: " + e.file + ".sig. The app trusts it with dil::dyn::set_trusted_key(\"" + pub + "\")";
    printf("dil-preview: %s\n", e.status.c_str());
}

void editor_toggle_interact()
{
    ed().interact = !ed().interact;
    ed().status   = ed().interact ? "taps reach the document; its actions are logged" : "editing";
}

void editor_set_data(std::string key, std::string value)
{
    layout_editor::Editor& e = ed();
    if (key.empty())
        return;
    json::Value v;
    if (!layout_editor::parse_doc(value, v))
        v = json::Value(value);   // not JSON: the text itself
    e.data.set(key, v);
    layout_editor::load_data();
    e.status = "@" + key + " set";
    dil::wake_host();
}

void editor_action(std::string name, std::string node_id)
{
    layout_editor::Editor& e = ed();
    e.actions.insert(e.actions.begin(), name + (node_id.empty() ? "" : "   from #" + node_id));
    printf("dil-preview: action %s\n", e.actions.front().c_str());
    if (e.actions.size() > 100)
        e.actions.pop_back();
    dil::wake_host();
}

#else   // no DYNAMIC: an empty editor the panel can still bind to

template <class Row>
static dil::Model<Row>* empty_model()
{
    static dil::VecModel<Row> m;
    return &m;
}
dil::Model<EdNodeRow>* editor_nodes() { return empty_model<EdNodeRow>(); }
dil::Model<EdPropRow>* editor_props() { return empty_model<EdPropRow>(); }
dil::Model<EdKindRow>* editor_kinds() { return empty_model<EdKindRow>(); }
dil::Model<EdDataRow>* editor_data() { return empty_model<EdDataRow>(); }
dil::Model<LogRow>*    editor_errors() { return empty_model<LogRow>(); }
dil::Model<LogRow>*    editor_actions() { return empty_model<LogRow>(); }
bool        editor_on() { return false; }
std::string editor_file() { return std::string(); }
bool        editor_dirty() { return false; }
std::string editor_status() { return std::string(); }
std::string editor_selected() { return std::string(); }
std::string editor_node_id() { return std::string(); }
bool        editor_interact() { return false; }
std::string editor_key_path() { return std::string(); }
int         editor_node_count() { return 0; }
int         editor_error_count() { return 0; }
int         editor_action_count() { return 0; }
bool        editor_can_undo() { return false; }
bool        editor_can_redo() { return false; }
void editor_select(int) {}
void editor_set_prop(std::string, std::string) {}
void editor_set_id(std::string) {}
void editor_arm(std::string) {}
void editor_add(std::string) {}
void editor_delete() {}
void editor_up() {}
void editor_down() {}
void editor_indent() {}
void editor_outdent() {}
void editor_undo() {}
void editor_redo() {}
void editor_save() {}
void editor_sign() {}
void editor_set_key_path(std::string) {}
void editor_toggle_interact() {}
void editor_set_data(std::string, std::string) {}
void editor_action(std::string, std::string) {}

#endif

} // namespace panelui
