// DIL v12 -- dynamic layouts from data.
//
// Trees whose structure is not known when the app is built, made of runtime
// primitives (Rectangle, Text, Column, ...) and the compiled components an app
// opted in, looked up by name. Values come from data; logic never does: there
// is no expression here, only literals, store keys and named actions.
//
//     dil_app(... DYNAMIC Card StatTile)     # those two nameable beside the primitives
//
// From C++:
//
//     auto t = std::make_unique<dil::dyn::Tree>();
//     const int col = t->add("Column");
//     const int r   = t->add("Rectangle", col);
//     t->set(r, "color", dil::dyn::Value::color_of(dil::Color::rgba(51, 102, 255, 255)));
//     host.set_content(std::move(t));        // a Host { } in a .dil shows it
//
// From a document (JSON, dil_dyn_doc.cpp):
//
//     dil::dyn::BuildReport report;
//     host.set_content(dil::dyn::build(text, report));
//
//     { "type": "Column", "spacing": 8, "children": [
//         { "type": "Text", "text": "{@count} items" },
//         { "repeat": "@rows", "template": { "type": "Text", "text": "@.title" } },
//         { "type": "Button", "text": "Save", "onClicked": "save" } ] }
//
// The kinds and their properties come from one table dilc writes from the same
// property specifications it checks a .dil against (gen/dil_dyn_primitives.cpp
// and each opted-in component's .dil.cpp), so a data-built tree and a compiled
// one cannot disagree about what a property is. An app that never says
// DYNAMIC links none of this.
#pragma once

#include "dil/json/dil_json.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_model.h"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace dil {

class Host;

namespace dyn {

// What a property takes. A length is a Real written in dp and scaled when set.
enum class VType : uint8_t
{
    Real,
    Int,
    Bool,
    String,
    Color,
    Size,    // width / height: a number of dp, "fill", "content", or "100% - 16"
    Enum,    // one of the property's names
    Image,   // an Image's source
};

// One value, already of the type the property takes (the builder converts what
// a document wrote; C++ makes one with the helpers).
struct Value
{
    VType       type = VType::Real;
    double      num  = 0.0;
    bool        b    = false;
    bool        px   = false;   // Real: `num` is device pixels ("12px"), not dp
    Color       color{};
    std::string str;            // String, Enum (the name), Image
    // Size: 0 fill, 1 content, 2 affine (frac * available + off dp)
    int         mode = 2;
    float       frac = 0.0f;
    float       off  = 0.0f;

    static Value real(double v)                  { Value x; x.type = VType::Real; x.num = v; return x; }
    static Value integer(int v)                  { Value x; x.type = VType::Int; x.num = v; return x; }
    static Value boolean(bool v)                 { Value x; x.type = VType::Bool; x.b = v; return x; }
    static Value string(std::string s)           { Value x; x.type = VType::String; x.str = std::move(s); return x; }
    static Value color_of(Color c)               { Value x; x.type = VType::Color; x.color = c; return x; }
    static Value size(float frac, float off_dp)  { Value x; x.type = VType::Size; x.mode = 2; x.frac = frac; x.off = off_dp; return x; }
    static Value size_fill()                     { Value x; x.type = VType::Size; x.mode = 0; return x; }
    static Value size_content()                  { Value x; x.type = VType::Size; x.mode = 1; return x; }
    static Value enumerated(std::string name)    { Value x; x.type = VType::Enum; x.str = std::move(name); return x; }
    static Value image(std::string src)          { Value x; x.type = VType::Image; x.str = std::move(src); return x; }
};

// What a setter writes into: a primitive's item, or an opted-in component.
class Tree;
struct Target
{
    Item*     item = nullptr;
    Instance* inst = nullptr;
    Tree*     tree = nullptr;   // what owns the item, and whatever attached storage it is given
};

// An attached group's storage (Layout.*, layer.*, Accessible.*), which a
// compiled element keeps as a member: made on a primitive's first write to it
// and owned by its tree. The generated setters call it.
void hold(Tree& tree, std::shared_ptr<void> p);
template <class T>
T& attached(Target& t, T*& slot)
{
    if (!slot)
    {
        std::shared_ptr<T> p = std::make_shared<T>();
        slot = p.get();
        hold(*t.tree, std::move(p));
    }
    return *slot;
}

struct PropDef
{
    const char* name;
    VType       type;
    bool        length;     // dp, scaled by the frame's scale when set
    bool        geometry;   // writing it lays the tree out again
    void (*set)(Target& t, const Value& v, float scale);
    const char* const* enum_names = nullptr;   // Enum: what it takes
    int         enum_count        = 0;
};

// A component's callback with no parameters (a Button's clicked), which a
// document's handler names: what connects a plain function to it.
struct SignalDef
{
    const char* name;   // "clicked", as `onClicked` names it
    void (*connect)(Instance* inst, void (*fn)(void*), void* ctx);
};

struct KindDef
{
    const char*      name;
    bool             container;   // holds children
    bool             component;   // a compiled component (else a runtime primitive)
    Item*            (*make_item)();                                  // a primitive's
    Instance*        (*make_component)(void (*&drop)(Instance*));     // a component's, from its pool
    const PropDef*   props;
    int              count;
    const SignalDef* signals      = nullptr;
    int              signal_count = 0;
    // Where the properties every element has are, searched after this kind's
    // own: written once, not once per kind.
    const KindDef*   base         = nullptr;
};

// The generated tables register themselves before main().
void            add_kinds(const KindDef* kinds, int count);
void            remove_kinds(const KindDef* kinds, int count);   // those very entries, if still there
// What a generated table registers with: in when made, out when its module
// goes (a preview's hot reload unloads the UI's).
struct Registration
{
    Registration(const KindDef* k, int n) : kinds(k), count(n) { add_kinds(k, n); }
    ~Registration() { remove_kinds(kinds, count); }
    const KindDef* kinds;
    int            count;
};
const KindDef*  find_kind(const std::string& name);
const PropDef*  find_prop(const KindDef& kind, const std::string& name);
const std::vector<const KindDef*>& kinds();

// Named actions a document's handlers call ("onClicked": "save"): given the
// id of the node it was written on ("" when it has none).
void set_action(const std::string& name, std::function<void(const std::string& node_id)> fn);
bool run_action(const std::string& name, const std::string& node_id);

// What a document's values read: keys the app writes, and lists. A key is a
// name ("user.name" is one name, not a path). A list is a dil::VecModel of JSON
// rows -- the app keeps it with append/remove/set as any model, and a delegate
// or a .req's `into model` can fill it -- and a document repeats a template
// over it. Values are looked up, never computed: "{@count} items" substitutes,
// nothing more. The store must outlive the trees that read it.
class Store
{
public:
    Store() = default;
    ~Store();
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;

    void               set(const std::string& key, const json::Value& v);
    const json::Value& get(const std::string& key) const;
    bool               has(const std::string& key) const;

    VecModel<json::Value>& list(const std::string& key);   // made empty on first use

    // For the trees: told after `key` is set.
    int  subscribe(const std::string& key, std::function<void()> fn);
    void unsubscribe(int id);

    // How many subscriptions there are, and how many ran: what a test reads to
    // see that one key dirties only what reads it.
    int  subscriptions() const { return (int)key_of_.size(); }
    int  notified() const { return notified_; }

private:
    std::map<std::string, json::Value>                           values_;
    std::map<std::string, std::unique_ptr<VecModel<json::Value>>> lists_;
    // Subscriptions by key, then by id (the order they were made in), and
    // each id's key: set() visits only its key's, unsubscribe() is a lookup,
    // so a repeat of many copies comes down in time linear in its bindings.
    std::map<std::string, std::map<int, std::function<void()>>> by_key_;
    std::map<int, std::string>                                  key_of_;
    int next_     = 0;
    int notified_ = 0;
};

// The store documents read when none is named.
Store& store();

// A JSON value as `prop` takes it -- a number of dp or "12px", "fill",
// "100% - 16", "#3366ff", an enum's name. False with `error` when it does not fit.
bool convert(const json::Value& in, const PropDef& prop, Value& out, std::string& error);

// A tree under construction, then shown by a Host. Primitives are made at once
// and owned here; a component is made at once too and handed to the Host's
// component when shown, which then drives it like any created one.
class Tree
{
public:
    explicit Tree(Store* store = nullptr);
    ~Tree();
    Tree(const Tree&) = delete;
    Tree& operator=(const Tree&) = delete;

    // A node of `kind` under `parent` (-1: the root; only one). The index, or
    // -1 with `error` saying why (an unknown kind, a parent that holds nothing).
    int  add(const std::string& kind, int parent = -1, std::string* error = nullptr);
    // A placeholder in a node's place: what the builder puts where a document
    // named something it could not make, so the rest of the tree still shows.
    int  add_placeholder(const std::string& what, int parent = -1);
    bool set(int node, const std::string& prop, const Value& v, std::string* error = nullptr);
    void set_id(int node, const std::string& id);
    // A handler: `signal` ("clicked") on the node runs the named action.
    bool on(int node, const std::string& signal, const std::string& action, std::string* error = nullptr);

    // A property read from the store: "@key" (the value, as the property takes
    // it), or a template "{@count} of {@total}" (a string). Inside a repeat,
    // "@.field" is the row's.
    bool bind(int node, const std::string& prop, const std::string& text, std::string* error = nullptr);
    // A template repeated over the list `key` under `parent`, one copy per row,
    // following the list as it changes. `tmpl` is a document node.
    bool repeat(int parent, const std::string& key, const json::Value& tmpl, std::string* error = nullptr);

    int            size() const { return (int)nodes_.size(); }
    // With every repeat's copies, nested ones included: what max_nodes holds.
    int            total_nodes() const;
    int            find(const std::string& id) const;   // a node's index by id, -1
    Item*          item(int node) const;                // its item (a component's root), once made
    const KindDef* kind(int node) const;
    Store&         data() const { return *store_; }
    // The copies a repeat made, in row order (the repeat's index, by the order repeat() was called).
    int            copies(int repeat_index) const;
    Tree*          copy(int repeat_index, int row) const;

    // Writes every property again: the scale changed, so every length does.
    void apply_all(float scale);

    // Shown under `into` (a Host, or a repeat's container): primitives join it,
    // components go to `owner`'s created list. detach() takes it all out again.
    // `place_root` false: the caller puts the root in its place (a repeat,
    // among its container's other children).
    void attach(Item& into, Component* owner, float scale, bool place_root = true);
    void detach();
    bool attached() const { return into_ != nullptr; }

    // How deep a document may go, how many nodes it may make (a repeat's copies
    // included): what an untrusted one is held to. Set by the builder.
    int  max_nodes = 100000;
    int  max_depth = 64;

private:
    friend class dil::Host;
    struct Repeat;
    friend struct Repeat;

    struct Node
    {
        const KindDef*        kind   = nullptr;
        int                   parent = -1;
        int                   depth  = 1;         // nested this deep, a repeat's copies counted from where it sits
        std::string           id;
        Item*                 item   = nullptr;   // owned (primitive) or the component's root
        Instance*             inst   = nullptr;   // a component's
        void (*drop)(Instance*)      = nullptr;
        bool                  handed = false;     // the owner's created list holds `inst` now
        std::vector<std::pair<const PropDef*, Value>> values;
    };
    // A handler: what the callback's ctx points at, so it can name the action.
    struct Wire
    {
        int              node = -1;
        const SignalDef* sig  = nullptr;
        std::string      action;
        std::string      id;
        Tree*            tree = nullptr;   // the tree it is in: its top one's Host hears it
    };
    struct Binding
    {
        int            node = -1;
        const PropDef* prop = nullptr;
        // Literal text and keys, alternately; `whole` is "@key" alone.
        std::vector<std::pair<bool, std::string>> parts;   // (is_key, text)
        bool           whole = false;
    };

    void apply_value(Node& n, const PropDef& p, const Value& v);
    void evaluate(Binding& b);
    const json::Value& read(const std::string& key) const;

    Tree* top();
    void order(int node);

    std::vector<Node>                    nodes_;
    // Each container's children as written: (false, node) or (true, repeat).
    std::map<int, std::vector<std::pair<bool, int>>> slots_;
    std::vector<std::shared_ptr<void>>   held_;   // attached storage (dil::dyn::attached): outlives the items
    std::vector<std::unique_ptr<Item>>   owned_;
    friend void hold(Tree& tree, std::shared_ptr<void> p);
    std::vector<std::unique_ptr<Wire>>   wires_;
    std::vector<Binding>                 bindings_;
    std::vector<int>                     subs_;
    std::vector<std::unique_ptr<Repeat>> repeats_;
    Store*                               store_ = nullptr;
    json::Value                          row_;            // a repeat's copy: its row
    Tree*                                outer_ = nullptr; // ...and the tree it is a copy in
    int                                  base_depth_ = 0;  // ...and how deep its repeat's container is
    int                                  live_  = 0;       // the top tree: nodes in it and every copy
    float                                scale_ = 0.0f;
    Item*                                into_  = nullptr;
    Component*                           owner_ = nullptr;
    Host*                                host_  = nullptr;  // the top tree: the Host showing it
};

// A document, built: a node of the tree for every node it names, a placeholder
// where one could not be made, and what went wrong said with the path to it.
struct BuildReport
{
    std::vector<std::string> errors;   // "children[2].color: '#zz' is not a colour"
    int                      nodes = 0;
    bool ok() const { return errors.empty(); }
    std::string summary() const;
};

// What an untrusted document is held to.
struct BuildLimits
{
    size_t max_bytes = (size_t)4 << 20;   // the text
    int    max_depth = 64;                // nested nodes
    int    max_nodes = 20000;             // nodes, repeats' copies included
};

// Null only when the text is not JSON at all, or is over the limits; anything
// else builds, with placeholders and errors in the report.
std::unique_ptr<Tree> build(const std::string& text, BuildReport& report, Store* store = nullptr,
                            const BuildLimits& limits = BuildLimits());
std::unique_ptr<Tree> build(const json::Value& doc, BuildReport& report, Store* store = nullptr,
                            const BuildLimits& limits = BuildLimits());

// A document bundled with the app (an APK asset; a file under the asset root
// on a desktop). Null with the report saying why when there is none.
std::unique_ptr<Tree> load_asset(const std::string& path, BuildReport& report, Store* store = nullptr,
                                 const BuildLimits& limits = BuildLimits());

//-----------------------------------------------------------------------------
// Documents from elsewhere: signatures and the network (dil_dyn_sign.cpp,
// dil_dyn_net.cpp)
//-----------------------------------------------------------------------------
//
// With a trusted key set, a document from the network builds only when it
// carries an Ed25519 signature (RFC 8032) of its exact bytes by that key; with
// none set, any document builds (the limits and placeholders hold either way).
//
//     dil::dyn::set_trusted_key("MCowBQYDK2VwAyEA...");   // or the PEM openssl writes
//
//     openssl genpkey -algorithm ed25519 -out key.pem
//     openssl pkey -in key.pem -pubout                      # what set_trusted_key takes
//     openssl pkeyutl -sign -inkey key.pem -rawin -in home.json -out home.json.sig

// The key: base64 or hex of its 32 bytes, or a PEM / base64 SubjectPublicKeyInfo.
// False, and nothing changed, when it is none of those.
bool set_trusted_key(const std::string& key);
void clear_trusted_key();
bool has_trusted_key();
// `signature`: its 64 bytes raw, or in base64. False when no key is set.
bool verify_signature(const std::string& bytes, const std::string& signature);
// build(), when the signature verifies or no key is set; else null and why.
std::unique_ptr<Tree> build_signed(const std::string& text, const std::string& signature, BuildReport& report,
                                   Store* store = nullptr, const BuildLimits& limits = BuildLimits());

// GETs `url` and builds what comes back, on the frame thread. The signature
// is the response's X-Dil-Signature header (base64), or else `url` + ".sig"
// (raw or base64), fetched only when a key is set. `done` is given null and a
// report saying why on a network error, a status other than 2xx, a bad
// signature or a document over the limits. In dil_dyn_net.cpp: an app links
// it with the net module.
using Loaded = std::function<void(std::unique_ptr<Tree> tree, const BuildReport& report)>;
void fetch(const std::string& url, Loaded done, Store* store = nullptr, const BuildLimits& limits = BuildLimits());

// The primitives the verifier is made of, for tests.
void sha512(const void* data, size_t size, uint8_t out[64]);
bool ed25519_verify(const uint8_t sig[64], const void* msg, size_t size, const uint8_t pk[32]);

// The signer, for tools (the preview's layout editor): `seed` is the private
// key's 32 bytes; `pk` comes back as the public key that verifies `sig`.
void ed25519_sign(uint8_t sig[64], const void* msg, size_t size, const uint8_t seed[32], uint8_t pk[32]);
// `bytes` signed with `private_key` (the PEM `openssl genpkey -algorithm ed25519`
// writes, or the bare seed in base64 or hex): the signature in base64, and the
// public key as the base64 SubjectPublicKeyInfo set_trusted_key() takes.
bool sign_document(const std::string& bytes, const std::string& private_key, std::string& signature_b64,
                   std::string& public_key_b64, std::string& error);

// Builds `node` (a document node) under `parent` in `tree`: what repeat() does
// for each row, and the builder for each child.
int build_node(Tree& tree, const json::Value& node, int parent, const std::string& path, BuildReport& report,
               int depth, const BuildLimits& limits);

} // namespace dyn
} // namespace dil
