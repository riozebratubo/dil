// DIL - the live inspector's server. See dil_inspect.h.
#include "dil/debug/dil_inspect.h"

#if defined(DIL_INSPECT)

#include "dil/json/dil_json.h"
#include "dil/render/dil_draw.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_input.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_reflect.h"

#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>

#include <atomic>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_map>
#include <unordered_set>
#include <vector>

#if defined(_WIN32)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#pragma comment(lib, "ws2_32.lib")
using sock_t = SOCKET;
constexpr sock_t kNoSock = INVALID_SOCKET;
inline void sock_close(sock_t s) { closesocket(s); }
inline void sock_end(sock_t s) { shutdown(s, SD_BOTH); }
inline int  my_pid() { return (int)GetCurrentProcessId(); }
#else
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
using sock_t = int;
constexpr sock_t kNoSock = -1;
inline void sock_close(sock_t s) { close(s); }
inline void sock_end(sock_t s) { shutdown(s, SHUT_RDWR); }
inline int  my_pid() { return (int)getpid(); }
#endif

namespace dil {
namespace inspect {

namespace {

using Json = ::dil::json::Value;

struct State
{
    Component*        root = nullptr;
    std::atomic<int>  port{ 0 };
    std::mutex        m;
    std::deque<std::string> inbox;    // request lines, from the socket thread
    sock_t            client = kNoSock;
    std::mutex        send_m;
    float             scale = 1.0f;   // the last frame's
    const Item*       highlight = nullptr;
    bool              picking = false;
    Counters          last_counts{};
    bool              started = false;
};

State& S()
{
    static State s;
    return s;
}

//-- the socket ------------------------------------------------------------------

void send_line(const std::string& line)
{
    State& s = S();
    std::lock_guard<std::mutex> l(s.send_m);
    if (s.client == kNoSock)
        return;
    std::string out = line + "\n";
    size_t      at  = 0;
    while (at < out.size())
    {
        const int n = (int)send(s.client, out.data() + at, (int)(out.size() - at), 0);
        if (n <= 0)
            return;
        at += (size_t)n;
    }
}

// One client's requests, line by line, until it goes -- or a newer one takes
// its place, which shuts this one down. The socket is closed here, by the
// thread reading it, never under a recv() of another thread's.
void read_client(sock_t c)
{
    State&      s = S();
    std::string buf;
    char        chunk[4096];
    for (;;)
    {
        const int n = (int)recv(c, chunk, sizeof chunk, 0);
        if (n <= 0)
            break;
        buf.append(chunk, (size_t)n);
        size_t nl;
        while ((nl = buf.find('\n')) != std::string::npos)
        {
            std::string line = buf.substr(0, nl);
            buf.erase(0, nl + 1);
            if (!line.empty() && line.back() == '\r')
                line.pop_back();
            if (line.empty())
                continue;
            std::lock_guard<std::mutex> l(s.m);
            s.inbox.push_back(std::move(line));
        }
        wake_host();
    }
    {
        std::lock_guard<std::mutex> l(s.send_m);
        if (s.client == c)
            s.client = kNoSock;
    }
    sock_close(c);
}

// Accepts for as long as the app runs. One inspector at a time, the newest:
// the accept loop used to read the client itself, so a second inspector
// waited in the backlog until the first one quit.
void serve(sock_t listener)
{
    State& s = S();
    for (;;)
    {
        sock_t c = accept(listener, nullptr, nullptr);
        if (c == kNoSock)
            continue;
        {
            std::lock_guard<std::mutex> l(s.send_m);
            if (s.client != kNoSock)
                sock_end(s.client);   // its reader sees the end, and closes it
            s.client = c;
        }
        std::thread([c] { read_client(c); }).detach();
    }
}

#if defined(__ANDROID__)
std::string package_name()
{
    std::string name;
    if (FILE* f = fopen("/proc/self/cmdline", "rb"))
    {
        char b[256] = {};
        const size_t n = fread(b, 1, sizeof b - 1, f);
        fclose(f);
        name.assign(b, strnlen(b, n));
    }
    const size_t colon = name.find(':');   // a service process: "pkg:remote"
    return colon == std::string::npos ? name : name.substr(0, colon);
}
#endif

bool listen_now()
{
    State& s = S();
#if defined(_WIN32)
    WSADATA wsa;
    if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0)
        return false;
#endif
#if defined(__ANDROID__)
    sock_t l = socket(AF_UNIX, SOCK_STREAM, 0);
    if (l == kNoSock)
        return false;
    const std::string name = "dil-inspect-" + package_name();
    sockaddr_un a{};
    a.sun_family = AF_UNIX;
    a.sun_path[0] = '\0';   // abstract: no file, no permission
    const size_t len = std::min(name.size(), sizeof(a.sun_path) - 2);
    memcpy(a.sun_path + 1, name.data(), len);
    const socklen_t alen = (socklen_t)(offsetof(sockaddr_un, sun_path) + 1 + len);
    if (bind(l, (sockaddr*)&a, alen) != 0 || listen(l, 2) != 0)
    {
        sock_close(l);
        return false;
    }
    s.port = -1;
    log_info("dil", "inspect: listening on @%s", name.c_str());
#else
    int base = 47321;
    if (const char* p = getenv("DIL_INSPECT_PORT"))
        base = atoi(p);
    sock_t l = kNoSock;
    int    got = 0;
    for (int port = base; port < base + 10 && l == kNoSock; ++port)
    {
        sock_t t = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
        if (t == kNoSock)
            return false;
        sockaddr_in a{};
        a.sin_family      = AF_INET;
        a.sin_port        = htons((unsigned short)port);
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        if (bind(t, (sockaddr*)&a, sizeof a) == 0 && listen(t, 2) == 0)
        {
            l   = t;
            got = port;
        }
        else
            sock_close(t);
    }
    if (l == kNoSock)
        return false;
    s.port = got;
    log_info("dil", "inspect: listening on 127.0.0.1:%d", got);
#endif
    std::thread([l] { serve(l); }).detach();
    return true;
}

//-- nodes -----------------------------------------------------------------------

std::string node_of(const Item* it)
{
    char b[32];
    snprintf(b, sizeof b, "%llx", (unsigned long long)(uintptr_t)it);
    return b;
}

void walk(Item* it, const std::function<void(Item*)>& f)
{
    if (!it)
        return;
    f(it);
    if (const std::vector<Item*>* kids = it->child_list())
        for (Item* k : *kids)
            walk(k, f);
}

// The live item a node names, or null: never a pointer taken on trust.
Item* find_node(const std::string& node)
{
    State& s = S();
    if (!s.root)
        return nullptr;
    const uintptr_t want = (uintptr_t)strtoull(node.c_str(), nullptr, 16);
    Item*           hit  = nullptr;
    walk(&s.root->root(), [&](Item* it) {
        if (!hit && (uintptr_t)it == want)
            hit = it;
    });
    return hit;
}

// Every element id, by item, through every component reachable from the root.
void collect_ids(Component* c, std::unordered_map<const Item*, std::string>& ids, int depth)
{
    if (!c || depth > 64)
        return;
    const TypeInfo* ti = c->type_info();
    if (!ti)
        return;
    for (int i = 0; i < ti->element_count; ++i)
    {
        if (ti->elements[i].id && ti->elements[i].id[0] && ti->element_at)
            if (Item* it = ti->element_at(c, i))
                ids.emplace(it, ti->elements[i].id);
        if (ti->instance_at)
            if (Component* in = ti->instance_at(c, i))
                collect_ids(in, ids, depth + 1);
    }
}

Json tree_of(Item* it, const std::unordered_map<const Item*, std::string>& ids, float scale)
{
    Json n;
    n.set("node", node_of(it));
    const std::vector<const char*>* kinds = kinds_of(it);
    n.set("kind", kinds && !kinds->empty() ? (*kinds)[0] : "Item");
    Json ks;
    ks.make_array();
    if (kinds)
        for (const char* k : *kinds)
            ks.push_back(k);
    n.set("kinds", ks);
    auto id = ids.find(it);
    if (id != ids.end())
        n.set("id", id->second);
    // No RTTI in an app build: a Text is known by its kind tag.
    if (has_kind(it, "Text"))
        n.set("text", static_cast<const Text*>(it)->text);
    const float k = scale > 0 ? scale : 1.0f;
    n.set("x", it->frame.x / k);
    n.set("y", it->frame.y / k);
    n.set("w", it->frame.w / k);
    n.set("h", it->frame.h / k);
    n.set("visible", it->visible);
    Json kids;
    kids.make_array();
    if (const std::vector<Item*>* ch = it->child_list())
        for (Item* c : *ch)
            kids.push_back(tree_of(c, ids, scale));
    n.set("children", kids);
    return n;
}

//-- values, as JSON ----------------------------------------------------------------

const char* type_name(ValueType t) { return value_type_name(t); }

Json to_json(const Value& v)
{
    switch (v.type)
    {
    case ValueType::Int:    return Json(v.i);
    case ValueType::Real:   return Json((double)v.r);
    case ValueType::Bool:   return Json(v.b);
    case ValueType::String: return Json(v.s);
    case ValueType::Color:  return Json(value_text(v));
    case ValueType::Enum:   return Json(value_text(v));
    case ValueType::Struct:
    {
        Json o;
        o.make_object();
        for (size_t k = 0; k < v.items.size(); ++k)
        {
            const char* name = v.desc && (int)k < v.desc->field_count ? v.desc->fields[k].name : "?";
            o.set(name, to_json(v.items[k]));
        }
        return o;
    }
    case ValueType::List:
    {
        Json a;
        a.make_array();
        for (const Value& e : v.items)
            a.push_back(to_json(e));
        return a;
    }
    }
    return Json();
}

// A struct's fields at their defaults, from its description.
std::vector<Value> default_struct_items(const TypeDesc* desc)
{
    std::vector<Value> items;
    for (int k = 0; k < desc->field_count; ++k)
        items.push_back(default_value(desc->fields[k].type, desc->fields[k].desc));
    return items;
}

bool hex_color(const std::string& s, Color& out)
{
    std::string h = s;
    if (!h.empty() && h[0] == '#')
        h.erase(0, 1);
    if (h.size() != 6 && h.size() != 8)
        return false;
    unsigned v[4] = { 0, 0, 0, 255 };
    for (size_t i = 0; i < h.size() / 2; ++i)
    {
        char p[3] = { h[i * 2], h[i * 2 + 1], 0 };
        char* end = nullptr;
        v[i] = (unsigned)strtoul(p, &end, 16);
        if (!end || *end)
            return false;
    }
    out = Color::rgba((uint8_t)v[0], (uint8_t)v[1], (uint8_t)v[2], (uint8_t)v[3]);
    return true;
}

// `j` into a Value of `type` (its description for an enum, a struct or a list).
bool from_json(const Json& j, ValueType type, const TypeDesc* desc, Value& out)
{
    out      = Value();
    out.type = type;
    out.desc = desc;
    switch (type)
    {
    case ValueType::Int:
        if (!j.is_number() && !j.is_string()) return false;
        out.i = j.is_string() ? atoi(j.str().c_str()) : (int)j.to_int();
        return true;
    case ValueType::Real:
        if (!j.is_number() && !j.is_string()) return false;
        out.r = j.is_string() ? (float)atof(j.str().c_str()) : (float)j.to_double();
        return true;
    case ValueType::Bool:
        out.b = j.is_string() ? (j.str() == "true" || j.str() == "1") : j.to_bool();
        return true;
    case ValueType::String:
        out.s = j.is_string() ? j.str() : j.dump();
        return true;
    case ValueType::Color:
        return j.is_string() && hex_color(j.str(), out.c);
    case ValueType::Enum:
    {
        if (j.is_number())
        {
            out.i = (int)j.to_int();
            return true;
        }
        const std::string n = j.str();
        const size_t      dot = n.rfind('.');
        const std::string w   = dot == std::string::npos ? n : n.substr(dot + 1);
        if (desc)
            for (int k = 0; k < desc->item_count; ++k)
                if (w == desc->items[k].name)
                {
                    out.i = desc->items[k].value;
                    return true;
                }
        return false;
    }
    case ValueType::Struct:
    {
        if (!j.is_object() || !desc)
            return false;
        out.items = default_struct_items(desc);
        for (int k = 0; k < desc->field_count; ++k)
            if (j.has(desc->fields[k].name))
            {
                Value f;
                if (from_json(j.get(desc->fields[k].name), desc->fields[k].type,
                              desc->fields[k].desc ? desc->fields[k].desc() : nullptr, f))
                    out.items[(size_t)k] = f;
            }
        return true;
    }
    case ValueType::List:
    {
        if (!j.is_array() || !desc)
            return false;
        const TypeDesc* ed = desc->elem ? desc->elem() : nullptr;
        for (const Json& e : j)
        {
            Value f;
            if (!from_json(e, desc->elem_type, ed, f))
                return false;
            out.items.push_back(f);
        }
        return true;
    }
    }
    return false;
}

// Text typed into the inspector, as JSON when it reads as JSON, else a string.
Json parse_text(const Json& v)
{
    if (!v.is_string())
        return v;
    Json j;
    if (::dil::json::parse(v.str(), j))
        return j;
    return v;
}

//-- the ops -----------------------------------------------------------------------

Json props_of(Item* it)
{
    Json list;
    list.make_array();
    std::unordered_set<std::string> seen;
    if (Component* c = component_of(it))
        if (const TypeInfo* ti = c->type_info())
            for (int k = 0; k < ti->prop_count; ++k)
            {
                const PropInfo& p = ti->props[k];
                if (!p.get || !seen.insert(p.name).second)
                    continue;
                Json e;
                e.set("name", p.name);
                e.set("type", type_name(p.type));
                e.set("value", to_json(p.get(c)));
                e.set("editable", !p.readonly && p.set != nullptr);
                e.set("from", ti->name);
                list.push_back(e);
            }
    auto element = [&](const ItemPropInfo* props, int n, const char* from) {
        for (int k = 0; k < n; ++k)
        {
            const ItemPropInfo& p = props[k];
            if (!p.get || !seen.insert(p.name).second)
                continue;
            Value v = p.get(it);
            if (p.length && S().scale > 0)
            {
                if (v.type == ValueType::Real)
                    v.r /= S().scale;
                else if (v.type == ValueType::Int)
                    v = Value((float)v.i / S().scale);
            }
            Json e;
            e.set("name", p.name);
            e.set("type", type_name(p.type));
            e.set("value", to_json(v));
            e.set("editable", p.set != nullptr);
            e.set("from", from);
            list.push_back(e);
        }
    };
    if (const std::vector<const char*>* kinds = kinds_of(it))
        for (const char* k : *kinds)
        {
            int n = 0;
            if (const ItemPropInfo* props = element_props(k, n))
                element(props, n, k);
        }
    int n = 0;
    if (const ItemPropInfo* common = common_props(n))
        element(common, n, "Item");
    return list;
}

bool set_prop(Item* it, const std::string& name, const Json& value, std::string& why)
{
    const Json v = parse_text(value);
    if (Component* c = component_of(it))
        if (const TypeInfo* ti = c->type_info())
            if (const PropInfo* p = ti->find_prop(name.c_str()))
            {
                if (p->readonly || !p->set)
                {
                    why = "readonly";
                    return false;
                }
                Value x;
                if (!from_json(v, p->type, p->desc ? p->desc() : nullptr, x))
                {
                    why = "not a " + std::string(type_name(p->type));
                    return false;
                }
                p->set(c, x);
                return true;
            }
    auto try_table = [&](const ItemPropInfo* props, int n) -> int {
        for (int k = 0; k < n; ++k)
            if (props[k].name && name == props[k].name)
            {
                if (!props[k].set)
                {
                    why = "a binding or the layout decides it";
                    return 0;
                }
                Value x;
                if (!from_json(v, props[k].type, nullptr, x))
                {
                    why = "not a " + std::string(type_name(props[k].type));
                    return 0;
                }
                if (props[k].length)
                {
                    if (x.type == ValueType::Real)
                        x.r *= S().scale;
                    else if (x.type == ValueType::Int)
                        x.i = (int)((float)x.i * S().scale);
                }
                props[k].set(it, x);
                repaint_all();
                return 1;
            }
        return -1;
    };
    if (const std::vector<const char*>* kinds = kinds_of(it))
        for (const char* k : *kinds)
        {
            int n = 0;
            if (const ItemPropInfo* props = element_props(k, n))
            {
                const int r = try_table(props, n);
                if (r >= 0)
                    return r == 1;
            }
        }
    int n = 0;
    if (const ItemPropInfo* common = common_props(n))
    {
        const int r = try_table(common, n);
        if (r >= 0)
            return r == 1;
    }
    why = "no property '" + name + "'";
    return false;
}

void components(Component* c, const std::string& path, int depth,
                const std::function<void(Component*, const std::string&)>& f)
{
    if (!c || depth > 64)
        return;
    f(c, path);
    const TypeInfo* ti = c->type_info();
    if (!ti || !ti->instance_at)
        return;
    for (int i = 0; i < ti->element_count; ++i)
        if (Component* in = ti->instance_at(c, i))
        {
            const char* id = ti->elements[i].id && ti->elements[i].id[0] ? ti->elements[i].id : nullptr;
            const std::string step = id ? id : "#" + std::to_string(i);
            components(in, path.empty() ? step : path + "/" + step, depth + 1, f);
        }
}

Json snapshot()
{
    Json state;
    state.make_array();
    components(S().root, "", 0, [&](Component* c, const std::string& path) {
        const TypeInfo* ti = c->type_info();
        if (!ti)
            return;
        for (int k = 0; k < ti->prop_count; ++k)
        {
            const PropInfo& p = ti->props[k];
            if (p.readonly || !p.set || !p.get)
                continue;
            Json e;
            e.set("path", path);
            e.set("component", ti->name);
            e.set("name", p.name);
            e.set("type", type_name(p.type));
            e.set("value", to_json(p.get(c)));
            state.push_back(e);
        }
    });
    return state;
}

Json restore(const Json& state)
{
    int restored = 0, dropped = 0;
    std::unordered_map<std::string, Component*> by_path;
    components(S().root, "", 0, [&](Component* c, const std::string& path) { by_path[path] = c; });
    for (const Json& e : state)
    {
        auto it = by_path.find(e.get("path").str());
        Component* c = it == by_path.end() ? nullptr : it->second;
        const TypeInfo* ti = c ? c->type_info() : nullptr;
        const PropInfo* p  = ti && strcmp(ti->name, e.get("component").str().c_str()) == 0
                                 ? ti->find_prop(e.get("name").str().c_str()) : nullptr;
        // Renamed or retyped since: it starts fresh, as the preview's reload has it.
        if (!p || p->readonly || !p->set || e.get("type").str() != type_name(p->type))
        {
            ++dropped;
            continue;
        }
        Value x;
        if (from_json(e.get("value"), p->type, p->desc ? p->desc() : nullptr, x))
        {
            p->set(c, x);
            ++restored;
        }
        else
            ++dropped;
    }
    Json r;
    r.set("restored", restored);
    r.set("dropped", dropped);
    return r;
}

Json counts()
{
    Json r;
    const Counters& k = S().last_counts;
    Json f;
    f.set("measures", k.measures);
    f.set("arranges", k.arranges);
    f.set("measure_hits", k.measure_hits);
    f.set("arrange_skips", k.arrange_skips);
    f.set("relayouts", k.relayouts);
    f.set("relayout_alls", k.relayout_alls);
    r.set("frame", f);
    Json list;
    list.make_array();
    components(S().root, "", 0, [&](Component* c, const std::string& path) {
        const TypeInfo* ti = c->type_info();
        if (!ti)
            return;
        Json e;
        e.set("path", path);
        e.set("name", ti->name);
        if (ti->debug)
            if (const DebugState* d = ti->debug(c))
            {
                e.set("flushes", d->flushes);
                e.set("layout_passes", d->layout_passes);
            }
        if (ti->block_count > 0 && ti->block_counts)
        {
            std::vector<BlockCount> bc((size_t)ti->block_count);
            ti->block_counts(c, bc.data());
            Json blocks;
            blocks.make_array();
            for (int b = 0; b < ti->block_count; ++b)
            {
                Json x;
                x.set("name", ti->blocks[b].name ? ti->blocks[b].name : "");
                x.set("live", bc[(size_t)b].live);
                x.set("spare", bc[(size_t)b].spare);
                x.set("made", bc[(size_t)b].made);
                x.set("dropped", bc[(size_t)b].dropped);
                blocks.push_back(x);
            }
            e.set("blocks", blocks);
        }
        list.push_back(e);
    });
    r.set("components", list);
    const gpu::FrameStats& gs = gpu::last_stats();
    Json g;
    g.set("layers_drawn", gs.layers_drawn);
    g.set("layers_cached", gs.layers_cached);
    r.set("gpu", g);
    return r;
}

Json handle(const Json& req)
{
    State&            s  = S();
    const std::string op = req.get("op").str();
    Json              r;
    r.set("id", req.get("id"));
    r.set("ok", true);
    auto fail = [&](const std::string& why) {
        r.set("ok", false);
        r.set("error", why);
        return r;
    };
    if (!s.root)
        return fail("no screen yet");
    if (op == "hello")
    {
        r.set("app", s.root->type_name());
        r.set("pid", my_pid());
        r.set("scale", (double)s.scale);
        return r;
    }
    if (op == "tree")
    {
        std::unordered_map<const Item*, std::string> ids;
        collect_ids(s.root, ids, 0);
        r.set("root", tree_of(&s.root->root(), ids, s.scale));
        return r;
    }
    if (op == "props" || op == "set" || op == "highlight")
    {
        const Json& n = req.get("node");
        if (op == "highlight" && n.is_null())
        {
            s.highlight = nullptr;
            repaint_all();
            wake_host();
            return r;
        }
        Item* it = find_node(n.str());
        if (!it)
            return fail("gone");
        if (op == "props")
        {
            r.set("props", props_of(it));
            return r;
        }
        if (op == "highlight")
        {
            s.highlight = it;
            repaint_all();
            wake_host();
            return r;
        }
        std::string why;
        if (!set_prop(it, req.get("name").str(), req.get("value"), why))
            return fail(why);
        wake_host();
        return r;
    }
    if (op == "pick")
    {
        s.picking = req.get("on").to_bool();
        return r;
    }
    if (op == "counts")
    {
        r.set("counts", counts());
        return r;
    }
    if (op == "snapshot")
    {
        r.set("state", snapshot());
        return r;
    }
    if (op == "restore")
    {
        r.set("result", restore(req.get("state")));
        wake_host();
        return r;
    }
    return fail("unknown op '" + op + "'");
}

// On the frame thread, before the screen is built: what came in since.
void drain()
{
    State& s = S();
    std::deque<std::string> lines;
    {
        std::lock_guard<std::mutex> l(s.m);
        lines.swap(s.inbox);
    }
    for (const std::string& line : lines)
    {
        Json req;
        if (!::dil::json::parse(line, req) || !req.is_object())
        {
            Json bad;
            bad.set("ok", false);
            bad.set("error", "not a JSON object");
            send_line(bad.dump());
            continue;
        }
        send_line(handle(req).dump());
    }
}

// After the screen is drawn: the outline, and what the frame counted.
void paint(const Ctx& c)
{
    State& s = S();
    s.scale       = c.scale;
    s.last_counts = counters();
    if (s.highlight && c.dl)
    {
        // Only while it is still in the tree.
        bool live = false;
        walk(&s.root->root(), [&](Item* it) { live = live || it == s.highlight; });
        if (!live)
        {
            s.highlight = nullptr;
            return;
        }
        const Rect& f = s.highlight->frame;
        const float t = 2.0f * c.scale;
        c.dl->add_rect_filled(Vec2(f.x, f.y), Vec2(f.x + f.w, f.y + f.h), 0x30FF8A1Eu);   // 0xAABBGGRR
        c.dl->add_rect(Vec2(f.x, f.y), Vec2(f.x + f.w, f.y + f.h), 0xFFFF8A1Eu, Corners(0.0f), t);
    }
}

// A press while picking: the deepest shown item under it is selected, and the
// app never hears the press.
// What is drawn under (x, y), the last met being deeper or drawn over: nothing
// inside a hidden item -- whose own children were still picked, so a click on
// a page picked what a hidden page held at that place (review 2026-11-04e) --
// nor in a page its stack is not showing, nor in an item drawn at opacity 0,
// nor outside a container that clips what it holds.
void pick_at(Item* it, float x, float y, Item*& best)
{
    if (!it || !it->laid_out() || it->opacity <= 0.0f)
        return;
    const Rect& f  = it->frame;
    const bool  in = x >= f.x && y >= f.y && x < f.x + f.w && y < f.y + f.h;
    if (in)
        best = it;
    else if (it->clips())
        return;
    if (const std::vector<Item*>* kids = it->child_list())
        for (Item* k : *kids)
            if (k && it->shows(k))
                pick_at(k, x, y, best);
}

bool press_filter(const Item& root, float x, float y)
{
    State& s = S();
    if (!s.picking)
        return false;
    Item* best = nullptr;
    pick_at(const_cast<Item*>(&root), x, y, best);
    s.picking   = false;
    s.highlight = best;
    Json ev;
    ev.set("ev", "picked");
    ev.set("node", best ? Json(node_of(best)) : Json());
    send_line(ev.dump());
    repaint_all();
    return true;
}

} // namespace

void start(Component* root)
{
    State& s = S();
    s.root = root;
    if (s.started)
        return;
    s.started = true;
    add_frame_task_hook(&drain);
    set_inspect_paint_hook(&paint);
    input::set_press_filter(&press_filter);
    if (!listen_now())
        log_info("dil", "inspect: could not listen; the live inspector is off");
}

int port()
{
    return S().port.load();
}

} // namespace inspect
} // namespace dil

#else

namespace dil {
namespace inspect {
void start(Component*) {}
int  port() { return 0; }
} // namespace inspect
} // namespace dil

#endif
