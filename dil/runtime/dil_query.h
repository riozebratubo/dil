// The element behind DIL's `Query`: what a screen reads while a declared query is
// running on the database worker, and where its two handlers hang.
//
// The same arrangement as dil_request.h, over dil::sql::qry instead of dil::net.
// A header of its own, and not part of dil.h, because it names dil::sql -- which
// the core runtime does not, and must not, so that a screen with no Query pays
// for none of it. A generated .dil.h includes this only when the .dil wrote one.
//
// What it is NOT is the query. The typed class the .qry compiled into lives in
// the generated screen beside this node, along with the Result it fills: only
// the plain facts a binding can follow are here, so that this file knows nothing
// about what any particular query carries.
#pragma once

#include <cstdint>
#include <memory>
#include <string>

#include "dil/runtime/dil.h"
#include "dil/sql/dil_sql_qry.h"

namespace dil {

// In the tree like a Timer -- no size, no painting, no taps -- so that the
// frame's tick reaches it and a handler runs where every other DIL handler runs:
// inside build(), with a Ctx.
class QueryNode : public Item
{
public:
    QueryNode();
    ~QueryNode() override;

    //-- what DIL reads -------------------------------------------------------
    //
    // Polled once a frame, as a Flickable's position is, so a binding follows
    // them without anything having to say that they changed.

    bool        busy      = false;
    bool        success   = false;
    int         failure   = 0;       // a dil::sql::qry::Failure, as an int
    int         code      = 0;       // SQLite's own code when it refused
    std::string message;
    int         changes   = 0;
    int         last_rowid = 0;      // saturated: DIL's int is 32 bits
    int         row_count = 0;       // rows that came back, or went into the model
    float       elapsed   = 0.0f;    // milliseconds

    //-- what the generated screen wires up -----------------------------------

    void (*on_finished)(void*) = nullptr;
    void*  finished_ctx        = nullptr;
    void (*on_failed)(void*)   = nullptr;
    void*  failed_ctx          = nullptr;

    // The worker's own, so cancel() is the one that already exists.
    sql::qry::Handle handle;

    //-- what the generated run() calls ---------------------------------------

    // Cancels whatever is in flight, clears the outcome and returns the token this
    // run is known by. A completion that comes back with an older token -- one
    // that was cancelled, or superseded by a second run() -- is dropped, which is
    // what keeps a cancelled query from firing onFailed and a dead screen from
    // being written into.
    uint32_t begin();

    // Shared with every completion in flight, so that the check above survives
    // this node being destroyed.
    const std::shared_ptr<uint32_t>& token() const { return gen_; }
    bool current(uint32_t g) const { return gen_ && *gen_ == g; }

    void settle(bool ok, int fail, int sqlite_code, std::string msg, int changes_made,
                int64_t rowid, int64_t rows, int64_t elapsed_us);

    // Idempotent. Nothing is reported for what it stops. A statement that is
    // running is interrupted; a write that was already done is not undone.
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
