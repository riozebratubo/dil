// DIL - the live inspector's server, in a debug build.
//
// A debug build (build.ps1 -Debug, build.sh --debug) defines DIL_INSPECT, which
// compiles in the reflection tables (DIL_HOOKS) and this: a small server the
// host starts beside its screen, which DILdbg talks to while the app runs --
// not only while it is stopped at a break.
//
//   desktop  127.0.0.1, the first free port from 47321 (DIL_INSPECT_PORT moves it)
//   Android  the abstract socket "dil-inspect-<package>", which needs no
//            INTERNET permission; DILdbg reaches it with
//            adb forward tcp:<port> localabstract:dil-inspect-<package>
//
// One JSON object a line each way. A request carries "id" and "op"; its answer
// carries the same "id" and "ok". What the app says unasked (a picked element)
// carries "ev" instead. The ops, all run on the frame thread between frames:
//
//   hello                     {app, pid, scale}
//   tree                      {root}: every item, {node, kind, kinds, id, text, x, y, w, h, visible, children}
//   props    {node}           {props: [{name, type, value, editable, from}]}
//   set      {node, name, value}      a property, from text (JSON for a struct or a list)
//   highlight {node|null}     the app outlines that item in the frames it draws
//   pick     {on}             the next press selects what is under it ({ev:"picked", node}),
//                             and does not reach the app
//   counts                    {frame: {measures, arranges, ...}, components: [{name, flushes,
//                             layout_passes, blocks: [{name, live, spare, made}]}], gpu: {...}}
//   snapshot                  {state: [{path, name, type, value}]}: every property a component's
//                             setter takes, of the screen and every component held in it, by id path
//   restore  {state}          the same back; {restored, dropped}
//
// A node is the item's address as hex text. A node that is no longer in the
// tree answers {ok:false, error:"gone"}.
#pragma once

namespace dil {

class Component;

namespace inspect {

// Starts the server for `root`, the screen the host built. Once; a host calls
// it right after creating the screen. Nothing in a build without DIL_INSPECT.
void start(Component* root);

// The port it listens on (desktop), 0 when it is not listening.
int port();

} // namespace inspect
} // namespace dil
