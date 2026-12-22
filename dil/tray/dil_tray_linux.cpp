// dil::tray on Linux: a StatusNotifierItem and its dbusmenu, over the session
// bus the host already has (dil::platform::linuxsvc, DIL's own D-Bus client).
// See dil_tray.h.
//
//   /StatusNotifierItem   org.kde.StatusNotifierItem: the icon (by name and as
//                         pixels), the tooltip, Activate / SecondaryActivate /
//                         ContextMenu; NewIcon, NewToolTip, NewTitle signals
//   /MenuBar              com.canonical.dbusmenu: GetLayout, GetGroupProperties,
//                         Event ("clicked"), AboutToShow; LayoutUpdated
//
// The item owns org.kde.StatusNotifierItem-<pid>-1 and registers it with
// org.kde.StatusNotifierWatcher; hidden, it gives the name up, which every
// watcher takes as the item going. A watcher that starts later (the panel
// restarted) is heard through NameOwnerChanged and registered with again.
// Messages are org.freedesktop.Notifications, whose ActionInvoked says a
// message was clicked.

#include "dil/tray/dil_tray.h"

#include "dil/platform/dil_platform.h"
#include "dil/platform/dil_platform_linux.h"
#include "dil/runtime/dil_png.h"
#include "dil/support/dil_dbus.h"

#include <unistd.h>

#include <cstdio>
#include <cstdlib>
#include <string>
#include <vector>

namespace dil {
namespace tray {
namespace detail {

namespace {

using dbus::Message;
using dbus::Value;

const char* const kItemPath    = "/StatusNotifierItem";
const char* const kMenuPath    = "/MenuBar";
const char* const kItemIface   = "org.kde.StatusNotifierItem";
const char* const kMenuIface   = "com.canonical.dbusmenu";
const char* const kWatcher     = "org.kde.StatusNotifierWatcher";
const char* const kWatcherPath = "/StatusNotifierWatcher";
const char* const kProps       = "org.freedesktop.DBus.Properties";

bool        g_setup      = false;
bool        g_owned      = false;     // the item's name is ours (the icon is up, or on its way)
std::string g_name;
uint32_t    g_menu_rev   = 1;
uint32_t    g_last_rev   = 0;         // the State revision last published
uint32_t    g_note_id    = 0;         // the last message's id
bool        g_watcher_up = false;

// The app's own icon as pixels, found once.
bool                 g_app_icon_tried = false;
std::vector<uint8_t> g_app_rgba;
int                  g_app_w = 0, g_app_h = 0;

dbus::Connection* bus()
{
    platform::linuxsvc::Services* s = platform::linuxsvc::installed();
    return s && s->running() ? &s->bus() : nullptr;
}

std::string exe_dir()
{
    char      buf[4096];
    const ssize_t n = readlink("/proc/self/exe", buf, sizeof buf - 1);
    if (n <= 0)
        return std::string();
    buf[n] = 0;
    std::string p = buf;
    const size_t slash = p.rfind('/');
    return slash == std::string::npos ? std::string() : p.substr(0, slash);
}

bool load_png(const std::string& path, std::vector<uint8_t>& rgba, int& w, int& h)
{
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    std::vector<uint8_t> bytes;
    char                 buf[65536];
    size_t               n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0)
        bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    std::string err;
    return !bytes.empty() && decode_png(bytes.data(), bytes.size(), rgba, w, h, err);
}

// The PNG the build put beside the binary (out/<app>-linux-<arch>/icons/...), or
// the one --install-desktop copied to the user's icon theme.
void find_app_icon()
{
    if (g_app_icon_tried)
        return;
    g_app_icon_tried = true;
    const std::string id  = platform::app_id();
    const std::string dir = exe_dir();
    std::string       data = std::getenv("XDG_DATA_HOME") ? std::getenv("XDG_DATA_HOME") : "";
    if (data.empty() && std::getenv("HOME"))
        data = std::string(std::getenv("HOME")) + "/.local/share";
    const char* sizes[] = { "64x64", "48x48", "128x128", "96x96", "256x256", "32x32" };
    for (const char* sz : sizes)
    {
        const std::string rel = std::string("/icons/hicolor/") + sz + "/apps/" + id + ".png";
        for (const std::string& base : { dir, dir + "/../share", data })
            if (!base.empty() && load_png(base + rel, g_app_rgba, g_app_w, g_app_h))
                return;
    }
}

// a(iiay): ARGB32 in network byte order, as the specification asks.
Value pixmaps(const std::vector<uint8_t>& rgba, int w, int h)
{
    Value arr = Value::Array("(iiay)");
    if (rgba.empty() || w <= 0 || h <= 0)
        return arr;
    std::string argb((size_t)w * h * 4, '\0');
    for (size_t i = 0, n = (size_t)w * h; i < n; ++i)
    {
        argb[i * 4 + 0] = (char)rgba[i * 4 + 3];
        argb[i * 4 + 1] = (char)rgba[i * 4 + 0];
        argb[i * 4 + 2] = (char)rgba[i * 4 + 1];
        argb[i * 4 + 3] = (char)rgba[i * 4 + 2];
    }
    arr.items.push_back(Value::Struct({ Value::Int32(w), Value::Int32(h), Value::Bytes(argb) }));
    return arr;
}

Value icon_pixmap()
{
    const State& s = state();
    if (!s.rgba.empty())
        return pixmaps(s.rgba, s.w, s.h);
    find_app_icon();
    return pixmaps(g_app_rgba, g_app_w, g_app_h);
}

std::string title()
{
    const State& s = state();
    return !s.title.empty() ? s.title : platform::app_id();
}

// One property of the item, or a Value with no type for one it does not have.
Value item_property(const std::string& name)
{
    const State& s = state();
    if (name == "Category")
        return Value::String("ApplicationStatus");
    if (name == "Id")
        return Value::String(platform::app_id());
    if (name == "Title")
        return Value::String(title());
    if (name == "Status")
        return Value::String("Active");
    if (name == "WindowId")
        return Value::Int32(0);
    if (name == "IconName")
        return Value::String(s.rgba.empty() ? platform::app_id() : std::string());
    if (name == "IconThemePath")
        return Value::String(exe_dir() + "/icons");
    if (name == "IconPixmap")
        return icon_pixmap();
    if (name == "OverlayIconName" || name == "AttentionIconName" || name == "AttentionMovieName")
        return Value::String(std::string());
    if (name == "OverlayIconPixmap" || name == "AttentionIconPixmap")
        return Value::Array("(iiay)");
    if (name == "ToolTip")
        return Value::Struct({ Value::String(std::string()), Value::Array("(iiay)"), Value::String(title()),
                               Value::String(s.tooltip) });
    if (name == "ItemIsMenu")
        return Value::Bool(false);
    if (name == "Menu")
        return Value::Path(kMenuPath);
    return Value();
}

const char* const kItemProps[] = { "Category", "Id", "Title", "Status", "WindowId", "IconName", "IconThemePath",
                                   "IconPixmap", "OverlayIconName", "OverlayIconPixmap", "AttentionIconName",
                                   "AttentionIconPixmap", "AttentionMovieName", "ToolTip", "ItemIsMenu", "Menu" };

//-----------------------------------------------------------------------------
// The menu: ids are the items' index + 1; 0 is the root.
//-----------------------------------------------------------------------------

std::string parent_id_of(int id)
{
    const std::vector<MenuItem>& m = state().menu;
    return id >= 1 && id <= (int)m.size() ? m[(size_t)id - 1].id : std::string();
}

bool has_children(const std::vector<MenuItem>& m, const MenuItem& it)
{
    if (it.id.empty())
        return false;
    for (const MenuItem& c : m)
        if (c.parent == it.id)
            return true;
    return false;
}

Value node_props(int id)
{
    Value p = Value::Dict();
    if (id == 0)
    {
        p.dict_set("children-display", Value::String("submenu"));
        return p;
    }
    const std::vector<MenuItem>& m = state().menu;
    if (id < 1 || id > (int)m.size())
        return p;
    const MenuItem& it = m[(size_t)id - 1];
    if (it.separator)
    {
        p.dict_set("type", Value::String("separator"));
        return p;
    }
    p.dict_set("label", Value::String(it.text));
    p.dict_set("enabled", Value::Bool(it.enabled));
    p.dict_set("visible", Value::Bool(true));
    if (it.checkable)
    {
        p.dict_set("toggle-type", Value::String("checkmark"));
        p.dict_set("toggle-state", Value::Int32(it.checked ? 1 : 0));
    }
    if (has_children(m, it))
        p.dict_set("children-display", Value::String("submenu"));
    return p;
}

// A menu nests only so deep, and an item whose id is already a submenu above
// it opens none: an item listed as its own parent (or a ring of them) would
// otherwise recurse for as long as a host asks with depth -1, and two items
// sharing such an id doubled the layout at every level (2^16 nodes).
constexpr int kMaxMenuLevels = 16;

Value node(int id, int depth, int level = 0, std::vector<std::string>* above = nullptr)
{
    std::vector<std::string> root;
    if (!above)
        above = &root;
    Value children = Value::Array("v");
    if (depth != 0 && level < kMaxMenuLevels)
    {
        const std::vector<MenuItem>& m   = state().menu;
        const std::string            pid = id == 0 ? std::string() : parent_id_of(id);
        bool                         seen = false;
        for (const std::string& a : *above)
            seen = seen || a == pid;
        if (id == 0 || (!pid.empty() && !seen))
        {
            if (id != 0)
                above->push_back(pid);
            for (size_t i = 0; i < m.size(); ++i)
                if (m[i].parent == pid)
                    children.items.push_back(
                        Value::Variant(node((int)i + 1, depth < 0 ? -1 : depth - 1, level + 1, above)));
            if (id != 0)
                above->pop_back();
        }
    }
    return Value::Struct({ Value::Int32(id), node_props(id), children });
}

//-----------------------------------------------------------------------------
// The two objects
//-----------------------------------------------------------------------------

const char* kItemXml =
    "<node><interface name=\"org.kde.StatusNotifierItem\">"
    "<method name=\"Activate\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"SecondaryActivate\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"ContextMenu\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/></method>"
    "<method name=\"Scroll\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/></method>"
    "<property name=\"Category\" type=\"s\" access=\"read\"/><property name=\"Id\" type=\"s\" access=\"read\"/>"
    "<property name=\"Title\" type=\"s\" access=\"read\"/><property name=\"Status\" type=\"s\" access=\"read\"/>"
    "<property name=\"WindowId\" type=\"i\" access=\"read\"/><property name=\"IconName\" type=\"s\" access=\"read\"/>"
    "<property name=\"IconThemePath\" type=\"s\" access=\"read\"/>"
    "<property name=\"IconPixmap\" type=\"a(iiay)\" access=\"read\"/>"
    "<property name=\"ToolTip\" type=\"(sa(iiay)ss)\" access=\"read\"/>"
    "<property name=\"ItemIsMenu\" type=\"b\" access=\"read\"/><property name=\"Menu\" type=\"o\" access=\"read\"/>"
    "<signal name=\"NewIcon\"/><signal name=\"NewToolTip\"/><signal name=\"NewTitle\"/>"
    "<signal name=\"NewStatus\"><arg type=\"s\"/></signal>"
    "</interface></node>";

const char* kMenuXml =
    "<node><interface name=\"com.canonical.dbusmenu\">"
    "<method name=\"GetLayout\"><arg type=\"i\" direction=\"in\"/><arg type=\"i\" direction=\"in\"/>"
    "<arg type=\"as\" direction=\"in\"/><arg type=\"u\" direction=\"out\"/>"
    "<arg type=\"(ia{sv}av)\" direction=\"out\"/></method>"
    "<method name=\"GetGroupProperties\"><arg type=\"ai\" direction=\"in\"/><arg type=\"as\" direction=\"in\"/>"
    "<arg type=\"a(ia{sv})\" direction=\"out\"/></method>"
    "<method name=\"GetProperty\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>"
    "<arg type=\"v\" direction=\"out\"/></method>"
    "<method name=\"Event\"><arg type=\"i\" direction=\"in\"/><arg type=\"s\" direction=\"in\"/>"
    "<arg type=\"v\" direction=\"in\"/><arg type=\"u\" direction=\"in\"/></method>"
    "<method name=\"EventGroup\"><arg type=\"a(isvu)\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/></method>"
    "<method name=\"AboutToShow\"><arg type=\"i\" direction=\"in\"/><arg type=\"b\" direction=\"out\"/></method>"
    "<method name=\"AboutToShowGroup\"><arg type=\"ai\" direction=\"in\"/><arg type=\"ai\" direction=\"out\"/>"
    "<arg type=\"ai\" direction=\"out\"/></method>"
    "<property name=\"Version\" type=\"u\" access=\"read\"/><property name=\"TextDirection\" type=\"s\" access=\"read\"/>"
    "<property name=\"Status\" type=\"s\" access=\"read\"/><property name=\"IconThemePath\" type=\"as\" access=\"read\"/>"
    "<signal name=\"LayoutUpdated\"><arg type=\"u\"/><arg type=\"i\"/></signal>"
    "<signal name=\"ItemsPropertiesUpdated\"><arg type=\"a(ia{sv})\"/><arg type=\"a(ias)\"/></signal>"
    "</interface></node>";

Value menu_property(const std::string& name)
{
    if (name == "Version")
        return Value::Uint32(3);
    if (name == "TextDirection")
        return Value::String("ltr");
    if (name == "Status")
        return Value::String("normal");
    if (name == "IconThemePath")
        return Value::StringArray({});
    return Value();
}

bool properties_call(const Message& call, Value (*prop)(const std::string&), const char* const* names, size_t count,
                     std::vector<Value>& out, std::string& en, std::string& et)
{
    if (call.member == "Get" && call.body.size() >= 2)
    {
        const Value v = prop(call.body[1].str());
        if (!v.type)
        {
            en = "org.freedesktop.DBus.Error.UnknownProperty";
            et = call.body[1].str();
            return false;
        }
        out.push_back(Value::Variant(v));
        return true;
    }
    if (call.member == "GetAll")
    {
        Value d = Value::Dict();
        for (size_t i = 0; i < count; ++i)
            d.dict_set(names[i], prop(names[i]));
        out.push_back(d);
        return true;
    }
    en = "org.freedesktop.DBus.Error.PropertyReadOnly";
    et = "read only";
    return false;
}

const char* const kMenuProps[] = { "Version", "TextDirection", "Status", "IconThemePath" };

bool item_call(const Message& call, std::vector<Value>& out, std::string& en, std::string& et)
{
    if (call.interface == kProps)
        return properties_call(call, &item_property, kItemProps, sizeof kItemProps / sizeof kItemProps[0], out, en, et);
    if (call.interface == "org.freedesktop.DBus.Introspectable")
    {
        out.push_back(Value::String(kItemXml));
        return true;
    }
    if (call.member == "Activate")
        activated(Reason::Trigger);
    else if (call.member == "SecondaryActivate")
        activated(Reason::MiddleClick);
    else if (call.member == "ContextMenu")
        activated(Reason::Context);   // the host shows the dbusmenu itself
    else if (call.member == "Scroll")
        ;
    else
    {
        en = "org.freedesktop.DBus.Error.UnknownMethod";
        et = call.member;
        return false;
    }
    return true;
}

bool menu_call(const Message& call, std::vector<Value>& out, std::string& en, std::string& et)
{
    if (call.interface == kProps)
        return properties_call(call, &menu_property, kMenuProps, sizeof kMenuProps / sizeof kMenuProps[0], out, en, et);
    if (call.interface == "org.freedesktop.DBus.Introspectable")
    {
        out.push_back(Value::String(kMenuXml));
        return true;
    }
    const std::string& m = call.member;
    if (m == "GetLayout")
    {
        const int parent = call.body.size() > 0 ? (int)call.body[0].sint() : 0;
        const int depth  = call.body.size() > 1 ? (int)call.body[1].sint() : -1;
        out.push_back(Value::Uint32(g_menu_rev));
        out.push_back(node(parent, depth));
        return true;
    }
    if (m == "GetGroupProperties")
    {
        Value arr = Value::Array("(ia{sv})");
        if (!call.body.empty())
            for (const Value& id : call.body[0].items)
                arr.items.push_back(Value::Struct({ Value::Int32((int32_t)id.sint()), node_props((int)id.sint()) }));
        out.push_back(arr);
        return true;
    }
    if (m == "GetProperty")
    {
        const int   id = call.body.size() > 0 ? (int)call.body[0].sint() : 0;
        const Value p  = node_props(id);
        const Value* v = call.body.size() > 1 ? p.dict_find(call.body[1].str()) : nullptr;
        out.push_back(Value::Variant(v ? *v : Value::String(std::string())));
        return true;
    }
    auto event = [](int id, const std::string& what) {
        const std::vector<MenuItem>& items = state().menu;
        if (what == "clicked" && id >= 1 && id <= (int)items.size() && !items[(size_t)id - 1].separator &&
            items[(size_t)id - 1].enabled)
        {
            const std::string key = items[(size_t)id - 1].id;   // copy: the handler may replace the menu
            triggered(key);
        }
    };
    if (m == "Event")
    {
        if (call.body.size() >= 2)
            event((int)call.body[0].sint(), call.body[1].str());
        return true;
    }
    if (m == "EventGroup")
    {
        if (!call.body.empty())
            for (const Value& e : call.body[0].items)
                if (e.items.size() >= 2)
                    event((int)e.items[0].sint(), e.items[1].str());
        out.push_back(Value::Array("i"));
        return true;
    }
    if (m == "AboutToShow")
    {
        out.push_back(Value::Bool(false));
        return true;
    }
    if (m == "AboutToShowGroup")
    {
        out.push_back(Value::Array("i"));
        out.push_back(Value::Array("i"));
        return true;
    }
    en = "org.freedesktop.DBus.Error.UnknownMethod";
    et = m;
    return false;
}

void register_with_watcher()
{
    dbus::Connection* c = bus();
    if (!c || !g_owned)
        return;
    c->call_async(Message::method_call(kWatcher, kWatcherPath, kWatcher, "RegisterStatusNotifierItem",
                                       { Value::String(g_name) }),
                  [](const Message& reply) {
                      if (reply.is_error())
                          std::fprintf(stderr, "dil.tray: the StatusNotifierWatcher refused the icon: %s\n",
                                       reply.error_text().c_str());
                  });
}

bool setup()
{
    if (g_setup)
        return true;
    dbus::Connection* c = bus();
    if (!c)
        return false;
    g_setup = true;
    g_name  = "org.kde.StatusNotifierItem-" + std::to_string((long)getpid()) + "-1";
    c->export_object(kItemPath, &item_call);
    c->export_object(kMenuPath, &menu_call);

    // Is there a watcher now, and when does one come or go?
    Message     reply;
    std::string err;
    if (c->call(Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                     "NameHasOwner", { Value::String(kWatcher) }),
                reply, err, 2000) &&
        !reply.is_error() && !reply.body.empty())
        g_watcher_up = reply.body[0].boolean();
    c->add_match("type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                 "member='NameOwnerChanged',arg0='org.kde.StatusNotifierWatcher'",
                 [](const Message& m) {
                     const bool up = m.body.size() >= 3 && !m.body[2].str().empty();
                     g_watcher_up  = up;
                     if (up)
                         register_with_watcher();   // the panel came back
                 });
    c->add_match("type='signal',interface='org.freedesktop.Notifications',member='ActionInvoked'",
                 [](const Message& m) {
                     if (m.body.size() >= 1 && g_note_id != 0 && (uint32_t)m.body[0].uint() == g_note_id)
                         message_clicked();
                 });
    return true;
}

} // namespace

bool backend_available() { return setup() && g_watcher_up; }

void backend_update(const State& s)
{
    dbus::Connection* c = bus();
    if (!setup() || !c)
        return;
    if (!s.visible)
    {
        if (g_owned)
        {
            c->release_name(g_name);   // the watcher sees the name go, and the icon with it
            g_owned = false;
        }
        return;
    }
    if (!g_owned)
    {
        const uint32_t r = c->request_name(g_name);
        g_owned          = r == dbus::kNamePrimaryOwner || r == dbus::kNameAlreadyOwner;
        if (g_owned)
            register_with_watcher();
        g_last_rev = s.revision;
        return;
    }
    if (g_last_rev == s.revision)
        return;
    g_last_rev = s.revision;
    // What changed is not tracked finely: each signal is cheap and the host
    // re-reads only what it is told.
    c->send_signal(kItemPath, kItemIface, "NewIcon");
    c->send_signal(kItemPath, kItemIface, "NewToolTip");
    c->send_signal(kItemPath, kItemIface, "NewTitle");
    ++g_menu_rev;
    c->send_signal(kMenuPath, kMenuIface, "LayoutUpdated", { Value::Uint32(g_menu_rev), Value::Int32(0) });
}

bool backend_message(const std::string& title, const std::string& text, int kind)
{
    dbus::Connection* c = bus();
    if (!c)
        return false;
    Value hints = Value::Dict();
    hints.dict_set("urgency", Value::Byte((uint8_t)(kind == 2 ? 2 : 1)));
    c->call_async(Message::method_call("org.freedesktop.Notifications", "/org/freedesktop/Notifications",
                                       "org.freedesktop.Notifications", "Notify",
                                       { Value::String(platform::app_id()), Value::Uint32(g_note_id),
                                         // No icon (kind 3) is an empty app_icon, the spec's "none".
                                         Value::String(kind == 3 ? std::string() : platform::app_id()),
                                         Value::String(title), Value::String(text),
                                         Value::StringArray({ "default", "Open" }), hints, Value::Int32(-1) }),
                  [](const Message& reply) {
                      if (!reply.is_error() && !reply.body.empty())
                          g_note_id = (uint32_t)reply.body[0].uint();
                  });
    return true;
}

} // namespace detail
} // namespace tray
} // namespace dil
