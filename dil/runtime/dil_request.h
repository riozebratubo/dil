// The element behind DIL's `Request`: what a screen reads while a declared
// request is in flight, and where its two handlers hang.
//
// A header of its own, and not part of dil.h, because it names dil::net --
// which the core runtime does not, and must not, so that a screen with no
// Request pays for none of it. A generated .dil.h includes this only when the
// .dil wrote one.
//
// What it is NOT is the request. The typed class the .req compiled into lives
// in the generated screen beside this node, along with the Result it fills:
// only the plain facts a binding can follow are here, so that this file knows
// nothing about what any particular request carries.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "dil/net/dil_net.h"
#include "dil/runtime/dil.h"

namespace dil {

// In the tree like a Timer -- no size, no painting, no taps -- so that the
// frame's tick reaches it and a handler runs where every other DIL handler
// runs: inside build(), with a Ctx.
class RequestNode : public Item
{
public:
    RequestNode();
    ~RequestNode() override;

    //-- what DIL reads -------------------------------------------------------
    //
    // Polled once a frame, as a Flickable's position is, so a binding follows
    // them without anything having to say that they changed.

    bool        busy     = false;
    float       progress = 0.0f;   // 0..1 for whichever half is moving, -1 when unknown
    float       sent     = 0.0f;   // bytes; float, because DIL reads a real
    float       received = 0.0f;
    int         attempt  = 0;
    bool        success  = false;
    int         status   = 0;      // the HTTP status, whatever happened after it
    int         failure  = 0;      // a dil::net::req::Failure, as an int
    std::string message;
    std::string url;

    //-- what the generated screen wires up -----------------------------------

    void (*on_finished)(void*) = nullptr;
    void*  finished_ctx        = nullptr;
    void (*on_failed)(void*)   = nullptr;
    void*  failed_ctx          = nullptr;

    // dil::net's own, so cancel(), status() and progress() are the ones that
    // already exist.
    net::Handle handle;

    //-- what the generated send() calls --------------------------------------

    // Cancels whatever is in flight, clears the outcome and returns the token
    // this send is known by. A completion that comes back with an older token
    // -- one that was cancelled, or superseded by a second send() -- is
    // dropped, which is what keeps a cancelled request from firing onFailed
    // and a dead screen from being written into.
    uint32_t begin();

    // Shared with every completion in flight, so that the check above survives
    // this node being destroyed.
    const std::shared_ptr<uint32_t>& token() const { return gen_; }
    bool current(uint32_t g) const { return gen_ && *gen_ == g; }

    void note(const net::Progress& p);

    void settle(bool ok, int st, int fail, std::string msg, std::string where, int64_t up,
                int64_t down, int attempts);

    // Idempotent. Nothing is reported for what it stops.
    void cancel();

    void tick(const Ctx& c) override;
    void paint(const Ctx&) override {}

protected:
    Size measure_content(const Ctx&, Constraints) override { return { 0.0f, 0.0f }; }

private:
    std::shared_ptr<uint32_t> gen_;
    bool                      landed_ = false;   // an answer to hand over on the next tick
};

} // namespace dil
