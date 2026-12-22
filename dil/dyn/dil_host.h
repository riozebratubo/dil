// `Host { }` -- where a data-built tree is shown inside a compiled screen.
// To the screen's layout it is one box sized by what it
// shows (as a Loader is) and given its whole rect; nothing inside it is visible
// to dilc. What it shows comes from a document named by `source` -- an asset,
// or an https address -- or from C++ (set_content()).
//
//     Host {
//         id: board
//         width: fill
//         source: "layouts/home.json"            // or "https://example.com/home.json"
//         onLoaded: { app.note("shown") }
//         onAction: (name, nodeId) => { if (name == "refresh") app.reload() }
//     }
//
//     screen.board().set_content(std::move(tree));   // from C++ instead
//
// The compiled components a tree names are handed to the screen's own
// component, which drives them each frame like anything created into it; the
// primitives are the tree's. A tree holds no Host of its own.
#pragma once

#include "dil/dyn/dil_dyn.h"

namespace dil {

// A Loader underneath: sized by what it shows on an axis it is not given, and
// what it shows filling it on one it is -- Loader's arrange, unchanged.
class Host : public Loader
{
public:
    // The component the Host is written in: dilc sets it.
    Component* owner = nullptr;

    // onAction: a node's handler named an action ("onClicked": "save"). Runs
    // after the C++ function dil::dyn::set_action() registered for the name, if
    // there is one. onLoaded (Loader's) fires when a `source` has been shown.
    void (*on_action)(void*, const std::string& name, const std::string& node_id) = nullptr;
    void* action_ctx = nullptr;

    ~Host() override;

    // What it shows from now on; null empties it. The old tree goes at the end
    // of the frame (a handler of it may be what replaces it). Status becomes
    // Ready, or Null for null; a `source` still loading is forgotten.
    void set_content(std::unique_ptr<dyn::Tree> tree);
    dyn::Tree* content() const { return tree_.get(); }

    // A document to show: an asset's path, or an https address when the Host
    // may use the network (allow_network(); dilc says so when `source` is not
    // a literal path). Loaded in the next tick; "" empties the Host.
    void               set_source(const std::string& s);
    const std::string& source() const { return source_; }

    // Loader's: Null, Ready, Loading, Error.
    int                status() const { return status_; }
    // What went wrong: the report's summary on an Error, and on a Ready whose
    // document had placeholders; empty otherwise.
    const std::string& error_string() const { return error_; }

    // Links dil::dyn::fetch() for an https `source` (dil_dyn_net.cpp).
    void allow_network();
    // Null once the Host is gone: what a fetch still in flight checks.
    std::shared_ptr<Host*> alive_token();

    // Moves every time the content is replaced.
    uint32_t revision() const { return rev_; }

    void tick(const Ctx& c) override;

    // For dil::dyn: a document done loading -- shown when `seq` is still the
    // latest load -- and a node's action, passed to onAction.
    void finish_load(std::unique_ptr<dyn::Tree> tree, const dyn::BuildReport& report, uint32_t seq);
    bool emit_action(const std::string& name, const std::string& node_id);

private:
    void load();
    // What tick() does about `source` and onLoaded, also run for a Host the
    // tree does not reach (dil::tick_if_unreached): it loads and says onLoaded
    // whether or not it is shown.
    void deliver();
    static void deliver_unreached(Item& it, const Ctx& c);
    void show(std::unique_ptr<dyn::Tree> tree);

    std::unique_ptr<dyn::Tree>              tree_;
    std::vector<std::unique_ptr<dyn::Tree>> gone_;   // replaced: freed at the next tick
    float       scale_ = 0.0f;
    uint32_t    rev_   = 1;

    std::string source_;
    std::string error_;
    int         status_       = Null;
    bool        source_dirty_ = false;
    bool        fire_loaded_  = false;
    uint32_t    load_seq_     = 0;
    void (*fetcher_)(Host& h, const std::string& url, uint32_t seq) = nullptr;
    std::shared_ptr<Host*> alive_;
};

} // namespace dil
