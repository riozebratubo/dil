#pragma once

// What dil-preview's own panel (panel.dil, compiled straight into
// dil-preview.exe) reads and calls through
// its `native { #include "panel_bridge.h" }` block. Implemented in
// dil_preview.cpp, which is the only place that holds the preview's App
// state; this header only forward-declares, exactly as contacts.h does for
// ui::Contact, so a generated .dil.cpp needs nothing from dil_preview.cpp
// beyond these signatures.
#include <string>

namespace panelui {
struct PanelRow;
struct LogRow;
struct SlotRow;
struct AccessRow;
struct ReqRow;
struct ReqFieldRow;
struct EdNodeRow;
struct EdPropRow;
struct EdKindRow;
struct EdDataRow;
}

namespace dil {
template <class Row>
class Model;
}

namespace panelui {

// Read every frame through a `bind` expression (model<T>s only -- see
// panel.dil's own comment for why scalars are not `bind`). A row's `editable`
// is whichever ItemPropInfo::set / PropInfo::set the row came from being
// non-null -- see element_field_editable() and dil_reflect.h.
dil::Model<PanelRow>* properties();
dil::Model<PanelRow>* globals();
dil::Model<PanelRow>* picked_fields();
dil::Model<LogRow>*   log_rows();
dil::Model<LogRow>*   error_rows();
dil::Model<SlotRow>*  slot_rows();
dil::Model<AccessRow>* access_rows();   // the previewed screen's a11y tree

// Called from an edited row's onAccepted. A no-op for a name that turns out
// not to exist or not to be editable (the panel greys those, but the row's
// name travels as a plain string, not a capability).
void set_property(std::string name, std::string value);
void set_global(std::string name, std::string value);
void set_picked_field(std::string name, std::string value);

// Set into the panel's plain properties once a frame by dil_preview.cpp.
std::string component_name();
std::string component_source();
std::string preset_name();
float       zoom();
std::string device_readout();     // "1220 x 2712 px @ 450 dpi"
std::string dp_readout();         // "434.2 x 964.3 dp"
std::string scale_readout();      // "scale 2.8125  (device 2.8125)"
std::string frames_readout();
std::string font_readout();
bool        font_fallback();
bool        landscape_on();
bool        watching_on();
bool        build_failed_on();
std::string reload_note();
int         watch_count();
float       fps();
bool        inspect_on();
bool        follow_cursor_on();
std::string picked_info();
int         prop_count();
int         global_count();
int         log_count();
int         error_count();
int         slot_count();
int         access_count();

// What dil::net::status() says on this machine, or what the buttons below are
// pretending instead: "wifi", "cellular, metered", "offline (simulated)".
std::string net_readout();
bool        net_simulated();

// Called from the panel's own onClicked/onToggled handlers.
void prev_component();
void next_component();
void prev_preset();
void next_preset();
void toggle_landscape();
void zoom_out();
void zoom_in();
void zoom_fit();
void zoom_1to1();
void pull_font();
void clear_log();
void clear_errors();
void toggle_inspect();
void toggle_follow();
void toggle_watch();
void reload_now();
void screenshot();

// The network the previewed screen is told it has. net_real() gives it back to
// the machine; the other three say something else and tell the screen's
// watchers, exactly as a real change would.
void net_real();
void net_offline();
void net_wifi();
void net_cellular();

// ---- the requests the app's .req files declare ----------------------------
//
// Every block in dil::net::req's registry, a text field per field of the one
// picked, and a send that goes through prepare_request() -- the id-keyed way
// in, so the answer is the raw body and nothing the app holds is touched. The
// log below them is every line debug.dil.req would print, from whatever sent
// it: the previewed screen's own requests as well as the panel's.
dil::Model<ReqRow>*      request_rows();
dil::Model<ReqFieldRow>* request_field_rows();
dil::Model<LogRow>*      request_log_rows();
int         request_count();
int         request_picked();
std::string request_line();       // "GET https://.../users  (ListUsers, api.req:31)"
bool        request_busy();
std::string request_result();     // Outcome::summary(), or "" before the first send
std::string request_headers();
std::string request_body();       // the first 4 KB of it
int         request_log_count();

void pick_request(int i);
void set_request_field(std::string name, std::string value);
void send_request();
void cancel_request();
void clear_request_log();

// ---- the layout editor (--edit-layout; layout_editor.cpp) -----------------
//
// Empty, and every call a no-op, unless the preview is editing a layout --
// which only an app that said DYNAMIC can.
dil::Model<EdNodeRow>* editor_nodes();
dil::Model<EdPropRow>* editor_props();
dil::Model<EdKindRow>* editor_kinds();
dil::Model<EdDataRow>* editor_data();
dil::Model<LogRow>*    editor_errors();
dil::Model<LogRow>*    editor_actions();
bool        editor_on();
std::string editor_file();
bool        editor_dirty();
std::string editor_status();
std::string editor_selected();
std::string editor_node_id();
bool        editor_interact();
std::string editor_key_path();
int         editor_node_count();
int         editor_error_count();
int         editor_action_count();
bool        editor_can_undo();
bool        editor_can_redo();

void editor_select(int row);
void editor_set_prop(std::string name, std::string value);
void editor_set_id(std::string id);
void editor_arm(std::string kind);
void editor_add(std::string kind);
void editor_delete();
void editor_up();
void editor_down();
void editor_indent();
void editor_outdent();
void editor_undo();
void editor_redo();
void editor_save();
void editor_sign();
void editor_set_key_path(std::string path);
void editor_toggle_interact();
void editor_set_data(std::string key, std::string value);

} // namespace panelui
