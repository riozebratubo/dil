// DILdbg's side of the live inspector: a connection to the
// server a debug build runs (dil/debug/dil_inspect.h), JSON lines each way.
// Everything it calls back is called on the frame thread.
#pragma once

#include <functional>
#include <string>

#include "dil/json/dil_json.h"

namespace dildbg {
namespace insp {

using Json = dil::json::Value;

// Connects to 127.0.0.1 on the first port from `first` (up to ten) whose server
// answers hello; `done(true)` once connected, `done(false)` when none did.
// `pid` > 0: only an app with that process id (hello's "pid") -- another DIL
// app built with the inspector may hold the first port.
void connect(int first, std::function<void(bool)> done, int pid = 0);
void disconnect();
bool connected();

// A request ({"op": ...}); `done` gets the answer (with "ok"), or {ok:false,
// error:"not connected"} at once when there is no connection.
void request(Json req, std::function<void(const Json&)> done);

// What the app says unasked ({"ev": "picked", ...}).
void on_event(std::function<void(const Json&)> fn);

// Called when the connection drops.
void on_closed(std::function<void()> fn);

} // namespace insp
} // namespace dildbg
