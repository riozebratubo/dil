// AT-SPI2 over dil::a11y: see dil_a11y_atspi.h.

#include "dil/support/linux/dil_a11y_atspi.h"

// Only for an app with ACCESSIBILITY; the header has the no-ops otherwise.
#if DIL_ACCESSIBILITY

#include "dil/dil_version.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_log.h"
#include "dil/support/dil_dbus.h"

#include <cmath>
#include <cstring>
#include <map>

namespace dil {
namespace desktop {
namespace lx {
namespace atspi {
namespace {

using dbus::Message;
using dbus::Value;

// The registry on the accessibility bus, and the object every application is a child of.
const char* const kRegistry = "org.a11y.atspi.Registry";
const char* const kFolder   = "/org/a11y/atspi/accessible/";
const char* const kRoot     = "/org/a11y/atspi/accessible/root";
const char* const kWindow   = "/org/a11y/atspi/accessible/window";
const char* const kNull     = "/org/a11y/atspi/null";
// Where a client asks for everything at once (org.a11y.atspi.Cache). Answered with nothing, which sends it
// to the objects themselves.
const char* const kCache    = "/org/a11y/atspi/cache";

const char* const kAccessible  = "org.a11y.atspi.Accessible";
const char* const kApplication = "org.a11y.atspi.Application";
const char* const kComponent   = "org.a11y.atspi.Component";
const char* const kAction      = "org.a11y.atspi.Action";
const char* const kProperties  = "org.freedesktop.DBus.Properties";
const char* const kEventObject = "org.a11y.atspi.Event.Object";
const char* const kEventWindow = "org.a11y.atspi.Event.Window";

const char* const kUnknownMethod   = "org.freedesktop.DBus.Error.UnknownMethod";
const char* const kUnknownObject   = "org.freedesktop.DBus.Error.UnknownObject";
const char* const kUnknownProperty = "org.freedesktop.DBus.Error.UnknownProperty";

// AtspiRole's numbers, for the roles DIL's map to.
enum : uint32_t
{
    kRoleAlert = 2,
    kRoleCheckBox = 7,
    kRoleComboBox = 11,
    kRoleDialog = 16,
    kRoleFrame = 23,
    kRoleImage = 27,
    kRoleLabel = 29,
    kRoleList = 31,
    kRoleListItem = 32,
    kRoleMenuItem = 35,
    kRolePageTab = 37,
    kRolePanel = 39,
    kRoleProgressBar = 42,
    kRolePushButton = 43,
    kRoleRadioButton = 44,
    kRoleSlider = 51,
    kRoleToggleButton = 62,
    kRoleApplication = 75,
    kRoleEntry = 79,
    kRoleHeading = 83,
    kRoleLink = 88,
    kRoleNotification = 101,
};

// A role's name as AT-SPI spells it (atspi_role_get_name).
const char* role_text(uint32_t r)
{
    switch (r)
    {
    case kRoleAlert:        return "alert";
    case kRoleCheckBox:     return "check box";
    case kRoleComboBox:     return "combo box";
    case kRoleDialog:       return "dialog";
    case kRoleFrame:        return "frame";
    case kRoleImage:        return "image";
    case kRoleLabel:        return "label";
    case kRoleList:         return "list";
    case kRoleListItem:     return "list item";
    case kRoleMenuItem:     return "menu item";
    case kRolePageTab:      return "page tab";
    case kRolePanel:        return "panel";
    case kRoleProgressBar:  return "progress bar";
    case kRolePushButton:   return "push button";
    case kRoleRadioButton:  return "radio button";
    case kRoleSlider:       return "slider";
    case kRoleToggleButton: return "toggle button";
    case kRoleApplication:  return "application";
    case kRoleEntry:        return "entry";
    case kRoleHeading:      return "heading";
    case kRoleLink:         return "link";
    case kRoleNotification: return "notification";
    default:                return "unknown";
    }
}

// AtspiStateType's bits (the state set is 64 bits, sent as two words).
const uint64_t kActive     = 1ull << 1;
const uint64_t kChecked    = 1ull << 4;
const uint64_t kEditable   = 1ull << 7;
const uint64_t kEnabled    = 1ull << 8;
const uint64_t kFocusable  = 1ull << 11;
const uint64_t kFocused    = 1ull << 12;
const uint64_t kModal      = 1ull << 16;
const uint64_t kSelectable = 1ull << 22;
const uint64_t kSelected   = 1ull << 23;
const uint64_t kSensitive  = 1ull << 24;
const uint64_t kShowing    = 1ull << 25;
const uint64_t kVisible    = 1ull << 30;
const uint64_t kCheckable  = 1ull << 41;

// AtspiCoordType.
const uint64_t kCoordScreen = 0;
const uint64_t kCoordParent = 2;

// One published node, parents before children: what a client is answered from.
struct Pub
{
    uint32_t         id = 0;        // its number in its object path, kept while its item is in the tree
    uint32_t         role = kRolePanel;
    std::string      name, description;
    int              parent = -1;   // index into the same list, or -1 for one the window holds
    std::vector<int> children;
    bool             checkable = false, checked = false, enabled = true, focused = false;
    bool             pressable = false;    // "click" is offered
    bool             adjustable = false;   // "increment" and "decrement" are offered
    Rect             bounds{};             // the window's pixels
    const Item*      item = nullptr;       // never dereferenced here: dil::input::adjust() checks it
};

struct Bridge
{
    dbus::Connection bus;
    bool        up      = false;   // connected and registered
    bool        enabled = false;   // the desktop said something reads (a screen reader ran as the app started)
    bool        asked   = false;   // a client has asked one of the objects something
    bool        acted   = false;   // ...the app to do something, since the last dispatch()
    bool        published = false;
    std::string app_name;
    std::string desktop_bus = kRegistry, desktop_path = kRoot;   // the desktop, as the registry named it
    int32_t     app_id = -1;                                     // what the registry numbered the application
    std::vector<a11y::Node> tree;                                // dil::a11y's own snapshot
    std::vector<Pub>        nodes;
    std::map<const Item*, uint32_t> ids;
    uint32_t    next_id = 1;
    WindowInfo  window;
    std::vector<Vec2> taps;
};

Bridge& g()
{
    static Bridge* b = new Bridge;   // never destroyed: the socket goes with the process
    return *b;
}

enum class Kind { None, Root, Window, Node };
struct Obj
{
    Kind kind = Kind::None;
    int  index = -1;
};

Value reference(const std::string& bus, const std::string& path)
{
    return Value::Struct({ Value::String(bus), Value::Path(path) });
}

std::string node_path(uint32_t id) { return kFolder + std::to_string(id); }

Value me(const std::string& path) { return reference(g().bus.unique_name(), path); }

std::string path_of(Obj o)
{
    switch (o.kind)
    {
    case Kind::Root:   return kRoot;
    case Kind::Window: return kWindow;
    case Kind::Node:   return node_path(g().nodes[(size_t)o.index].id);
    case Kind::None:   break;
    }
    return kNull;
}

Obj resolve(const std::string& path)
{
    if (path == kRoot)
        return { Kind::Root, -1 };
    if (path == kWindow)
        return { Kind::Window, -1 };
    const size_t n = strlen(kFolder);
    if (path.size() <= n || path.size() > n + 10 || path.compare(0, n, kFolder) != 0)
        return {};
    uint64_t id = 0;
    for (size_t i = n; i < path.size(); ++i)
    {
        if (path[i] < '0' || path[i] > '9')
            return {};
        id = id * 10 + (uint64_t)(path[i] - '0');
    }
    const std::vector<Pub>& nodes = g().nodes;
    for (size_t i = 0; i < nodes.size(); ++i)
        if (nodes[i].id == id)
            return { Kind::Node, (int)i };
    return {};
}

bool valid(int i) { return i >= 0 && i < (int)g().nodes.size(); }

// The nodes the window itself holds.
std::vector<int> top()
{
    std::vector<int> out;
    const std::vector<Pub>& nodes = g().nodes;
    for (size_t i = 0; i < nodes.size(); ++i)
        if (!valid(nodes[i].parent))
            out.push_back((int)i);
    return out;
}

std::vector<Obj> children(Obj o)
{
    std::vector<Obj> out;
    switch (o.kind)
    {
    case Kind::Root:
        out.push_back({ Kind::Window, -1 });
        break;
    case Kind::Window:
        for (int i : top())
            out.push_back({ Kind::Node, i });
        break;
    case Kind::Node:
        for (int c : g().nodes[(size_t)o.index].children)
            if (valid(c))
                out.push_back({ Kind::Node, c });
        break;
    case Kind::None:
        break;
    }
    return out;
}

Value parent_of(Obj o)
{
    switch (o.kind)
    {
    case Kind::Root:
        return reference(g().desktop_bus, g().desktop_path);
    case Kind::Window:
        return me(kRoot);
    case Kind::Node:
    {
        const int p = g().nodes[(size_t)o.index].parent;
        return valid(p) ? me(node_path(g().nodes[(size_t)p].id)) : me(kWindow);
    }
    case Kind::None:
        break;
    }
    return reference("", kNull);
}

int index_in_parent(Obj o)
{
    if (o.kind == Kind::Window)
        return 0;
    if (o.kind != Kind::Node)
        return -1;
    const int        p    = g().nodes[(size_t)o.index].parent;
    std::vector<int> sibs = valid(p) ? g().nodes[(size_t)p].children : top();
    for (size_t k = 0; k < sibs.size(); ++k)
        if (sibs[k] == o.index)
            return (int)k;
    return -1;
}

uint32_t role_of(Obj o)
{
    switch (o.kind)
    {
    case Kind::Root:   return kRoleApplication;
    case Kind::Window: return kRoleFrame;
    case Kind::Node:   return g().nodes[(size_t)o.index].role;
    case Kind::None:   break;
    }
    return kRolePanel;
}

std::string name_of(Obj o)
{
    switch (o.kind)
    {
    case Kind::Root:   return g().app_name;
    case Kind::Window: return g().window.title;
    case Kind::Node:   return g().nodes[(size_t)o.index].name;
    case Kind::None:   break;
    }
    return std::string();
}

std::string description_of(Obj o)
{
    return o.kind == Kind::Node ? g().nodes[(size_t)o.index].description : std::string();
}

uint64_t node_states(const Pub& n)
{
    uint64_t s = kVisible | kShowing;
    if (n.enabled)
        s |= kEnabled | kSensitive;
    if (n.pressable || n.adjustable || n.checkable || n.role == kRoleEntry)
        s |= kFocusable;
    if (n.focused)
        s |= kFocused;
    if (n.checkable)
        s |= kCheckable;
    if (n.checked)
        s |= kChecked;
    if (n.role == kRolePageTab || n.role == kRoleListItem)
    {
        s |= kSelectable;
        if (n.checked)
            s |= kSelected;
    }
    if (n.role == kRoleEntry)
        s |= kEditable;
    if (n.role == kRoleDialog)
        s |= kModal;
    return s;
}

uint64_t states_of(Obj o)
{
    switch (o.kind)
    {
    case Kind::Window: return kEnabled | kSensitive | kShowing | kVisible | (g().window.active ? kActive : 0);
    case Kind::Node:   return node_states(g().nodes[(size_t)o.index]);
    default:           break;
    }
    return 0;
}

// The actions a node offers, in the order their numbers are.
std::vector<const char*> actions(const Pub& n)
{
    std::vector<const char*> a;
    if (n.pressable || n.checkable)
        a.push_back("click");
    if (n.adjustable)
    {
        a.push_back("increment");
        a.push_back("decrement");
    }
    return a;
}

std::vector<std::string> interfaces(Obj o)
{
    std::vector<std::string> out{ kAccessible };
    if (o.kind == Kind::Root)
        out.push_back(kApplication);
    else
        out.push_back(kComponent);
    if (o.kind == Kind::Node && !actions(g().nodes[(size_t)o.index]).empty())
        out.push_back(kAction);
    return out;
}

float unit() { return g().window.scale > 0.0f ? g().window.scale : 1.0f; }

// In the window's pixels.
Rect rect_px(Obj o)
{
    if (o.kind == Kind::Node)
        return g().nodes[(size_t)o.index].bounds;
    return { 0.0f, 0.0f, g().window.width, g().window.height };
}

// An object's extents as a client asked for them: x, y, w, h.
void extents(Obj o, uint64_t coord, int32_t out[4])
{
    const float s = unit();
    const Rect  r = rect_px(o);
    float       x = r.x / s, y = r.y / s;
    if (coord == kCoordParent)
    {
        const int p = o.kind == Kind::Node ? g().nodes[(size_t)o.index].parent : -1;
        if (valid(p))
        {
            x -= g().nodes[(size_t)p].bounds.x / s;
            y -= g().nodes[(size_t)p].bounds.y / s;
        }
    }
    else if (coord == kCoordScreen && g().window.has_origin)
    {
        x += (float)g().window.x;
        y += (float)g().window.y;
    }
    out[0] = (int32_t)lroundf(x);
    out[1] = (int32_t)lroundf(y);
    out[2] = (int32_t)lroundf(r.w / s);
    out[3] = (int32_t)lroundf(r.h / s);
}

// A point a client gave, as the window's pixels.
Vec2 point_px(int64_t x, int64_t y, uint64_t coord)
{
    float fx = (float)x, fy = (float)y;
    if (coord == kCoordScreen && g().window.has_origin)
    {
        fx -= (float)g().window.x;
        fy -= (float)g().window.y;
    }
    return Vec2(fx * unit(), fy * unit());
}

bool holds(Obj o, Vec2 p)
{
    const Rect r = rect_px(o);
    return p.x >= r.x && p.x < r.x + r.w && p.y >= r.y && p.y < r.y + r.h;
}

// Whether node `i` is `top` or inside it.
bool inside(int i, int top)
{
    for (int at = i, guard = 0; valid(at) && guard < 4096; at = g().nodes[(size_t)at].parent, ++guard)
        if (at == top)
            return true;
    return false;
}

int64_t  arg_int(const Message& m, size_t i) { return i < m.body.size() ? m.body[i].sint() : 0; }
uint64_t arg_uint(const Message& m, size_t i) { return i < m.body.size() ? m.body[i].uint() : 0; }
std::string arg_str(const Message& m, size_t i) { return i < m.body.size() ? m.body[i].str() : std::string(); }

bool no_method(const Message& m, std::string& en, std::string& et)
{
    en = kUnknownMethod;
    et = m.interface + "." + m.member;
    return false;
}

//-----------------------------------------------------------------------------
// The calls
//-----------------------------------------------------------------------------

bool accessible(const Message& m, Obj o, std::vector<Value>& out, std::string& en, std::string& et)
{
    const std::string& f = m.member;
    if (f == "GetChildAtIndex")
    {
        const std::vector<Obj> kids = children(o);
        const int64_t          i    = arg_int(m, 0);
        out.push_back(i >= 0 && i < (int64_t)kids.size() ? me(path_of(kids[(size_t)i])) : reference("", kNull));
    }
    else if (f == "GetChildren")
    {
        std::vector<Value> refs;
        for (Obj k : children(o))
            refs.push_back(me(path_of(k)));
        out.push_back(Value::Array("(so)", std::move(refs)));
    }
    else if (f == "GetIndexInParent")
        out.push_back(Value::Int32(index_in_parent(o)));
    else if (f == "GetRelationSet")
        out.push_back(Value::Array("(ua(so))"));
    else if (f == "GetRole")
        out.push_back(Value::Uint32(role_of(o)));
    else if (f == "GetRoleName" || f == "GetLocalizedRoleName")
        out.push_back(Value::String(role_text(role_of(o))));
    else if (f == "GetState")
    {
        const uint64_t s = states_of(o);
        out.push_back(Value::Array("u", { Value::Uint32((uint32_t)s), Value::Uint32((uint32_t)(s >> 32)) }));
    }
    else if (f == "GetAttributes")
        out.push_back(Value::Array("{ss}", { Value::DictEntry(Value::String("toolkit"), Value::String("DIL")) }));
    else if (f == "GetApplication")
        out.push_back(me(kRoot));
    else if (f == "GetInterfaces")
        out.push_back(Value::StringArray(interfaces(o)));
    else
        return no_method(m, en, et);
    return true;
}

bool application(const Message& m, std::vector<Value>& out, std::string& en, std::string& et)
{
    if (m.member == "GetLocale")
        out.push_back(Value::String("en_US.UTF-8"));
    else if (m.member == "RegisterEventListener" || m.member == "DeregisterEventListener")
        ;   // deprecated, and still called by some: nothing to do
    else
        return no_method(m, en, et);
    return true;
}

bool component(const Message& m, Obj o, std::vector<Value>& out, std::string& en, std::string& et)
{
    const std::string& f = m.member;
    if (f == "Contains")
        out.push_back(Value::Bool(holds(o, point_px(arg_int(m, 0), arg_int(m, 1), arg_uint(m, 2)))));
    else if (f == "GetAccessibleAtPoint")
    {
        // The deepest node that holds the point: later nodes are deeper, or drawn above. Asked of a node,
        // only what is inside it.
        const Vec2 p   = point_px(arg_int(m, 0), arg_int(m, 1), arg_uint(m, 2));
        int        hit = -1;
        for (int i = (int)g().nodes.size() - 1; i >= 0 && hit < 0; --i)
            if ((o.kind != Kind::Node || inside(i, o.index)) && holds({ Kind::Node, i }, p))
                hit = i;
        if (hit >= 0)
            out.push_back(me(node_path(g().nodes[(size_t)hit].id)));
        else if (holds(o, p))
            out.push_back(me(path_of(o)));
        else
            out.push_back(reference("", kNull));
    }
    else if (f == "GetExtents")
    {
        int32_t e[4];
        extents(o, arg_uint(m, 0), e);
        out.push_back(Value::Struct({ Value::Int32(e[0]), Value::Int32(e[1]), Value::Int32(e[2]), Value::Int32(e[3]) }));
    }
    else if (f == "GetPosition")
    {
        int32_t e[4];
        extents(o, arg_uint(m, 0), e);
        out.push_back(Value::Int32(e[0]));
        out.push_back(Value::Int32(e[1]));
    }
    else if (f == "GetSize")
    {
        int32_t e[4];
        extents(o, 1, e);
        out.push_back(Value::Int32(e[2]));
        out.push_back(Value::Int32(e[3]));
    }
    else if (f == "GetLayer")
        out.push_back(Value::Uint32(o.kind == Kind::Window ? 7u : 3u));   // ATSPI_LAYER_WINDOW, ATSPI_LAYER_WIDGET
    else if (f == "GetMDIZOrder")
        out.push_back(Value::Int16(0));
    else if (f == "GetAlpha")
        out.push_back(Value::Double(1.0));
    else if (f == "GrabFocus")
    {
        // The keyboard's focus, on the next frame: for what dil::a11y::adjust_item gives it to (a slider).
        bool ok = false;
        if (o.kind == Kind::Node)
        {
            const Pub& n = g().nodes[(size_t)o.index];
            if (n.enabled && n.adjustable)
            {
                dil::input::adjust(n.item, 0, 0.0);
                g().acted = ok = true;
            }
        }
        out.push_back(Value::Bool(ok));
    }
    else if (f == "SetExtents" || f == "SetPosition" || f == "SetSize" || f == "ScrollTo" || f == "ScrollToPoint")
        out.push_back(Value::Bool(false));
    else
        return no_method(m, en, et);
    return true;
}

bool action(const Message& m, Obj o, std::vector<Value>& out, std::string& en, std::string& et)
{
    const Pub&                     n     = g().nodes[(size_t)o.index];
    const std::vector<const char*> names = actions(n);
    if (names.empty())
        return no_method(m, en, et);   // it has no Action interface (GetInterfaces)
    const int64_t      i    = arg_int(m, 0);
    const char*        name = i >= 0 && i < (int64_t)names.size() ? names[(size_t)i] : "";
    const std::string& f    = m.member;
    if (f == "GetName" || f == "GetLocalizedName")
        out.push_back(Value::String(name));
    else if (f == "GetDescription" || f == "GetKeyBinding")
        out.push_back(Value::String(""));
    else if (f == "GetActions")
    {
        std::vector<Value> all;
        for (const char* a : names)
            all.push_back(Value::Struct({ Value::String(a), Value::String(""), Value::String("") }));
        out.push_back(Value::Array("(sss)", std::move(all)));
    }
    else if (f == "DoAction")
    {
        const bool ok = n.enabled && *name;
        if (ok)
        {
            // A click is a tap at the node's centre, as a press anywhere else is; a step is the slider's own
            // keys (dil::a11y::adjust_item). Both on the next frame.
            if (!strcmp(name, "increment"))
                dil::input::adjust(n.item, 1, 0.0);
            else if (!strcmp(name, "decrement"))
                dil::input::adjust(n.item, -1, 0.0);
            else
                g().taps.push_back(Vec2(n.bounds.x + n.bounds.w * 0.5f, n.bounds.y + n.bounds.h * 0.5f));
            g().acted = true;
        }
        out.push_back(Value::Bool(ok));
    }
    else
        return no_method(m, en, et);
    return true;
}

// One property; false when the object has none of that name.
bool property(Obj o, const std::string& iface, const std::string& name, Value& v)
{
    if (iface == kAccessible)
    {
        if (name == "Name")
            v = Value::String(name_of(o));
        else if (name == "Description" || name == "HelpText")
            v = Value::String(description_of(o));
        else if (name == "Parent")
            v = parent_of(o);
        else if (name == "ChildCount")
            v = Value::Int32((int32_t)children(o).size());
        else if (name == "Locale")
            v = Value::String("en_US.UTF-8");
        else if (name == "AccessibleId")
            v = Value::String("");
        else
            return false;
        return true;
    }
    if (iface == kApplication && o.kind == Kind::Root)
    {
        if (name == "ToolkitName")
            v = Value::String("DIL");
        else if (name == "Version")
            v = Value::String(DIL_VERSION_STRING);
        else if (name == "AtspiVersion")
            v = Value::String("2.1");
        else if (name == "Id")
            v = Value::Int32(g().app_id);
        else
            return false;
        return true;
    }
    if (iface == kAction && o.kind == Kind::Node && name == "NActions")
    {
        v = Value::Int32((int32_t)actions(g().nodes[(size_t)o.index]).size());
        return true;
    }
    return false;
}

bool properties(const Message& m, Obj o, std::vector<Value>& out, std::string& en, std::string& et)
{
    const std::string iface = arg_str(m, 0);
    if (m.member == "Get")
    {
        Value v;
        if (!property(o, iface, arg_str(m, 1), v))
        {
            en = kUnknownProperty;
            et = arg_str(m, 1);
            return false;
        }
        out.push_back(Value::Variant(v));
        return true;
    }
    if (m.member == "GetAll")
    {
        static const char* const kOfAccessible[]  = { "Name", "Description", "Parent", "ChildCount", "Locale",
                                                      "AccessibleId", "HelpText", nullptr };
        static const char* const kOfApplication[] = { "ToolkitName", "Version", "AtspiVersion", "Id", nullptr };
        static const char* const kOfAction[]      = { "NActions", nullptr };
        static const char* const kOfNothing[]     = { nullptr };
        const char* const* names = iface == kAccessible ? kOfAccessible : iface == kApplication ? kOfApplication
                                   : iface == kAction ? kOfAction : kOfNothing;
        Value all = Value::Dict();
        for (; *names; ++names)
        {
            Value v;
            if (property(o, iface, *names, v))
                all.dict_set(*names, v);
        }
        out.push_back(all);
        return true;
    }
    if (m.member == "Set")
    {
        // The registry numbers the application; nothing else is written.
        if (o.kind == Kind::Root && iface == kApplication && arg_str(m, 1) == "Id")
        {
            g().app_id = (int32_t)arg_int(m, 2);
            return true;
        }
        en = "org.freedesktop.DBus.Error.PropertyReadOnly";
        et = arg_str(m, 1);
        return false;
    }
    return no_method(m, en, et);
}

// A method call to one of the objects: the values to return, or the error.
bool handle(const Message& m, std::vector<Value>& out, std::string& en, std::string& et)
{
    const Obj o = resolve(m.path);
    if (o.kind == Kind::None)
    {
        en = kUnknownObject;
        et = m.path;
        return false;
    }
    // Something reads the tree once it asks past the application itself: the registry numbers every
    // application as it registers (Set Id), and a desktop may list their names, without anything being read
    // to anyone.
    if (o.kind != Kind::Root)
        g().asked = true;
    const std::string& iface = m.interface;
    if (iface == kAccessible)
        return accessible(m, o, out, en, et);
    if (iface == kApplication && o.kind == Kind::Root)
        return application(m, out, en, et);
    if (iface == kComponent && o.kind != Kind::Root)
        return component(m, o, out, en, et);
    if (iface == kAction && o.kind == Kind::Node)
        return action(m, o, out, en, et);
    if (iface == kProperties)
        return properties(m, o, out, en, et);
    if (iface == "org.freedesktop.DBus.Introspectable" && m.member == "Introspect")
    {
        out.push_back(Value::String("<node/>"));
        return true;
    }
    if (iface.empty())
    {
        // A call that names no interface: by its member, as the bus allows.
        for (const char* named : { kAccessible, kComponent, kAction, kApplication })
        {
            Message again   = m;
            again.interface = named;
            out.clear();
            if (handle(again, out, en, et))
                return true;
        }
        out.clear();
    }
    return no_method(m, en, et);
}

//-----------------------------------------------------------------------------
// The events
//-----------------------------------------------------------------------------

void event(const std::string& path, const char* iface, const char* member, const char* detail, int32_t d1,
           const Value& any)
{
    g().bus.send_signal(path, iface, member,
                        { Value::String(detail), Value::Int32(d1), Value::Int32(0), Value::Variant(any),
                          Value::Array("{sv}") });
}

void state_changed(const std::string& path, const char* what, bool on)
{
    event(path, kEventObject, "StateChanged", what, on ? 1 : 0, Value::Int32(0));
}

// The ids of what `parent` holds in `list` (-1: the window).
std::vector<uint32_t> kids_of(const std::vector<Pub>& list, int parent)
{
    std::vector<uint32_t> out;
    if (parent < 0)
    {
        for (const Pub& n : list)
            if (n.parent < 0 || n.parent >= (int)list.size())
                out.push_back(n.id);
    }
    else
        for (int c : list[(size_t)parent].children)
            if (c >= 0 && c < (int)list.size())
                out.push_back(list[(size_t)c].id);
    return out;
}

bool has(const std::vector<uint32_t>& v, uint32_t id)
{
    for (uint32_t x : v)
        if (x == id)
            return true;
    return false;
}

void children_changed(const std::string& path, const std::vector<uint32_t>& was, const std::vector<uint32_t>& now)
{
    if (was == now)
        return;
    for (size_t k = was.size(); k-- > 0;)
        if (!has(now, was[k]))
            event(path, kEventObject, "ChildrenChanged", "remove", (int32_t)k, me(node_path(was[k])));
    for (size_t k = 0; k < now.size(); ++k)
        if (!has(was, now[k]))
            event(path, kEventObject, "ChildrenChanged", "add", (int32_t)k, me(node_path(now[k])));
}

// The tree as it is after a frame: replaces what was published and says what changed. `announce` is what a
// screen reader should say now without moving (a toast), empty for nothing.
void publish(std::vector<Pub> fresh, const WindowInfo& window, const std::string& announce)
{
    Bridge& b = g();
    // Each node its number: the one its item had, or the next.
    std::map<const Item*, uint32_t> ids;
    for (Pub& n : fresh)
    {
        std::map<const Item*, uint32_t>::const_iterator had = b.ids.find(n.item);
        if (had != b.ids.end() && !ids.count(n.item))
            n.id = had->second;
        else
        {
            n.id = b.next_id;
            b.next_id = b.next_id == 0xFFFFFFFFu ? 1 : b.next_id + 1;
        }
        ids[n.item] = n.id;
    }
    std::vector<Pub> old = std::move(b.nodes);
    const WindowInfo was = b.window;
    b.nodes  = std::move(fresh);
    b.ids    = std::move(ids);
    b.window = window;

    std::map<uint32_t, int> old_at;   // a number -> where it was in the old list
    for (size_t i = 0; i < old.size(); ++i)
        old_at[old[i].id] = (int)i;

    // Children that went and came, parent by parent: the window's, then each node's that stayed.
    children_changed(kWindow, kids_of(old, -1), kids_of(b.nodes, -1));
    for (size_t i = 0; i < b.nodes.size(); ++i)
    {
        std::map<uint32_t, int>::const_iterator o = old_at.find(b.nodes[i].id);
        if (o != old_at.end())
            children_changed(node_path(b.nodes[i].id), kids_of(old, o->second), kids_of(b.nodes, (int)i));
    }

    // What the nodes that stayed say differently.
    std::vector<std::string> lost, won;
    for (const Pub& n : b.nodes)
    {
        const std::string                       path = node_path(n.id);
        std::map<uint32_t, int>::const_iterator at   = old_at.find(n.id);
        if (at == old_at.end())
        {
            if (n.focused)
                won.push_back(path);
            continue;
        }
        const Pub& o = old[(size_t)at->second];
        if (n.name != o.name)
            event(path, kEventObject, "PropertyChange", "accessible-name", 0, Value::String(n.name));
        if (n.description != o.description)
            event(path, kEventObject, "PropertyChange", "accessible-description", 0, Value::String(n.description));
        if (n.checked != o.checked)
        {
            state_changed(path, "checked", n.checked);
            if (n.role == kRolePageTab || n.role == kRoleListItem)
                state_changed(path, "selected", n.checked);
        }
        if (n.enabled != o.enabled)
        {
            state_changed(path, "enabled", n.enabled);
            state_changed(path, "sensitive", n.enabled);
        }
        if (n.focused != o.focused)
            (n.focused ? won : lost).push_back(path);
    }
    // The window before what is in it, a focus lost before the one won.
    if (b.window.title != was.title)
        event(kWindow, kEventObject, "PropertyChange", "accessible-name", 0, Value::String(b.window.title));
    if (b.window.active != was.active)
    {
        event(kWindow, kEventWindow, b.window.active ? "Activate" : "Deactivate", "", 0, Value::String(b.window.title));
        state_changed(kWindow, "active", b.window.active);
    }
    for (const std::string& p : lost)
        state_changed(p, "focused", false);
    for (const std::string& p : won)
        state_changed(p, "focused", true);
    if (!announce.empty())
        event(kWindow, kEventObject, "Announcement", "", 2, Value::String(announce));   // ATSPI_LIVE_ASSERTIVE
}

bool same(const WindowInfo& a, const WindowInfo& b)
{
    return a.title == b.title && a.active == b.active && a.width == b.width && a.height == b.height &&
           a.has_origin == b.has_origin && a.x == b.x && a.y == b.y && a.scale == b.scale;
}

// One property of the session bus's org.a11y.Status.
bool status(dbus::Connection& session, const char* name)
{
    Message     reply;
    std::string err;
    Message     get = Message::method_call("org.a11y.Bus", "/org/a11y/bus", kProperties, "Get",
                                           { Value::String("org.a11y.Status"), Value::String(name) });
    return session.call(get, reply, err, 1000) && !reply.is_error() && !reply.body.empty() && reply.body[0].boolean();
}

} // namespace

uint32_t atspi_role(AccessibleRole role)
{
    switch (role)
    {
    case AccessibleRole::Button:       return kRolePushButton;
    case AccessibleRole::CheckBox:     return kRoleCheckBox;
    case AccessibleRole::RadioButton:  return kRoleRadioButton;
    case AccessibleRole::Switch:       return kRoleToggleButton;
    case AccessibleRole::StaticText:   return kRoleLabel;
    case AccessibleRole::EditableText: return kRoleEntry;
    case AccessibleRole::Image:        return kRoleImage;
    case AccessibleRole::Slider:       return kRoleSlider;
    case AccessibleRole::ProgressBar:  return kRoleProgressBar;
    case AccessibleRole::ComboBox:     return kRoleComboBox;
    case AccessibleRole::Link:         return kRoleLink;
    case AccessibleRole::Header:       return kRoleHeading;
    case AccessibleRole::ListItem:     return kRoleListItem;
    case AccessibleRole::AlertMessage: return kRoleNotification;
    case AccessibleRole::PageTab:      return kRolePageTab;
    case AccessibleRole::MenuItem:     return kRoleMenuItem;
    case AccessibleRole::Dialog:       return kRoleDialog;
    case AccessibleRole::List:         return kRoleList;
    case AccessibleRole::None:         break;
    }
    return kRolePanel;
}

bool start(const char* app_name)
{
    Bridge& b = g();
    if (b.up)
        return true;
    b.app_name = app_name ? app_name : "";

    // Where the accessibility bus is, and whether anything reads it, from the session bus: a connection
    // of its own for the two questions, closed as this returns.
    std::string address, err;
    {
        dbus::Connection session;
        Message          reply;
        if (!session.connect_session(err) ||
            !session.call(Message::method_call("org.a11y.Bus", "/org/a11y/bus", "org.a11y.Bus", "GetAddress"), reply, err,
                          2000) ||
            reply.is_error() || reply.body.empty())
        {
            if (err.empty())
                err = reply.error_text();
            dil::log_info("dil", "accessibility: no accessibility bus (%s); screen readers will not see this app",
                          err.c_str());
            return false;
        }
        address   = reply.body[0].str();
        b.enabled = status(session, "ScreenReaderEnabled") || status(session, "IsEnabled");
    }
    if (!b.bus.connect_address(address, err))
    {
        dil::log_info("dil", "accessibility: the accessibility bus at '%s' could not be reached (%s)", address.c_str(),
                      err.c_str());
        return false;
    }
    b.bus.export_tree(kFolder, &handle);
    // libatspi asks every application it meets for its cache, and warns when there is no answer: an empty
    // one, in the signature it expects.
    b.bus.export_object(kCache, [](const Message& m, std::vector<Value>& out, std::string& en, std::string& et) {
        if (m.member != "GetItems")
            return no_method(m, en, et);
        out.push_back(Value::Array("((so)(so)(so)iiassusau)"));
        return true;
    });

    // The application becomes a child of the desktop; the answer names the desktop.
    Message reply;
    Message embed = Message::method_call(kRegistry, kRoot, "org.a11y.atspi.Socket", "Embed",
                                         { reference(b.bus.unique_name(), kRoot) });
    if (b.bus.call(embed, reply, err, 2000) && !reply.is_error() && !reply.body.empty() &&
        reply.body[0].type == '(' && reply.body[0].items.size() == 2)
    {
        b.desktop_bus  = reply.body[0].items[0].str();
        b.desktop_path = reply.body[0].items[1].str();
    }
    else
        dil::log_info("dil", "accessibility: the registry did not answer (%s)",
                      err.empty() ? reply.error_text().c_str() : err.c_str());
    b.up = true;
    a11y::enable_adjust();   // a client's increment and decrement reach the sliders
    return true;
}

int fd() { return g().up ? g().bus.fd() : -1; }

int next_timeout_ms() { return g().up ? g().bus.next_timeout_ms() : -1; }

bool dispatch()
{
    Bridge& b = g();
    if (!b.up)
        return false;
    const bool was = b.asked;
    b.acted        = false;
    if (!b.bus.dispatch())
    {
        dil::log_info("dil", "accessibility: the accessibility bus went away");
        b.up = false;
        return false;
    }
    return b.acted || (!was && b.asked);
}

bool active() { return g().up && (g().enabled || g().asked); }

int node_count() { return (int)g().nodes.size(); }

std::vector<Vec2> take_taps()
{
    std::vector<Vec2> out;
    out.swap(g().taps);
    return out;
}

void update(Item& root, const WindowInfo& window)
{
    Bridge& b = g();
    if (!b.up)
        return;
    // Accessible.name and .description, worked out once something reads (dil::a11y::names_wanted()): the
    // next frame has them all.
    const bool wanted = active();
    if (wanted != a11y::names_wanted())
    {
        a11y::set_names_wanted(wanted);
        if (wanted)
            want_next_frame();
    }
    if (!wanted)
        return;
    a11y::Change change;   // a popup, menu or drawer opened or closed
    const bool   changed = a11y::rebuild(root, b.tree, change);
    if (b.published && !changed && same(window, b.window) && change.announce.empty() && change.focus < 0)
        return;
    int focus = -1;
    for (size_t i = 0; i < b.tree.size(); ++i)
        if (b.tree[i].focused)
            focus = (int)i;
    // A pane that opened takes the screen reader's focus unless the keyboard's is in it; one that closed
    // hands it back to its opener.
    if (change.focus >= 0 && change.focus < (int)b.tree.size() &&
        (change.closed || focus < 0 || b.tree[(size_t)focus].layer != b.tree[(size_t)change.focus].layer))
        focus = change.focus;

    std::vector<Pub> fresh;
    fresh.reserve(b.tree.size());
    for (size_t i = 0; i < b.tree.size(); ++i)
    {
        const a11y::Node& n = b.tree[i];
        Pub               p;
        p.role        = atspi_role(n.role);
        p.name        = n.name;
        p.description = n.description;
        p.parent      = n.parent;
        p.children    = n.children;
        p.checkable   = n.checkable;
        p.checked     = n.checked;
        p.enabled     = n.enabled;
        p.focused     = (int)i == focus;
        p.pressable   = n.clickable || n.checkable;
        p.adjustable  = n.adjustable;
        p.bounds      = n.bounds;
        p.item        = n.item;
        fresh.push_back(std::move(p));
    }
    b.published = true;
    publish(std::move(fresh), window, change.announce);
}

} // namespace atspi
} // namespace lx
} // namespace desktop
} // namespace dil

#endif // DIL_ACCESSIBILITY
