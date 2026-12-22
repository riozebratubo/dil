#pragma once

// dil-preview's layout editor: `--edit-layout doc.json`
// shows a v12 data layout in the device's place and edits it -- from the panel
// (outline, inspector, palette, store data, actions, problems, save and sign)
// and on the canvas (select, drop from the palette, move between containers,
// resize). Everything is in layout_editor.cpp; dil_preview.cpp only routes the
// frame and the device's mouse to it. Without DYNAMIC it is never active.

#include <string>

#include "dil/runtime/dil.h"

namespace layout_editor {

// Whether this preview can edit layouts at all: the app said DYNAMIC.
bool available();

// Starts editing `doc` (made, as an empty Column, if it does not exist), with
// `data` the store's test values (--layout-data; "" for none). False and
// `error` when it cannot.
bool start(const std::string& doc, const std::string& data, std::string& error);

bool active();

// The device's frame: builds the canvas in the screen's place.
void build(dil::Ctx& c);

// Drawn over the device once it is built: the selection, the hovered node,
// the resize handle, a drop target.
void draw_overlay(dil::DrawList& dl, dil::Vec2 mouse, bool mouse_in_device);

// Whether the editor takes the device's mouse (false while "try it" lets taps
// through to the document). Window coordinates.
bool takes_mouse();
void press(dil::Vec2 p);
void move(dil::Vec2 p);
void release(dil::Vec2 p);

// A press that started in the panel let go over the device: a palette kind
// armed by that press is dropped there.
bool drop_from_panel(dil::Vec2 p);

// --edit-do "add Text; set text=Hi; click 300,400; drag ...; save": commands
// run one a frame, the way a check drives the editor. Coordinates are device
// pixels, as --tap's are; `to_window` turns them into the window's.
void script(const std::string& commands, dil::Vec2 (*to_window)(float x, float y));
// Runs the next command, if there is one; false once there are none left.
bool script_step();

} // namespace layout_editor
