// DILdbg's engine: what the Dbg global's functions call.
//
// Everything runs on the frame thread: these are called from handlers, and the
// engine's own callbacks -- a build's output, lldb-dap's messages, adb's
// answers -- arrive there through dil::process. The engine publishes what the
// screen shows by setting Dbg's properties (ui::Dbg::set_*), and that is the
// only way it talks to the screen.
#pragma once

#include <string>

namespace dildbg {

void start();   // once, when the window is up: finds lldb-dap, reopens the last project

void pick_project();
void open_project(const std::string& path);
void open_file(const std::string& path, int reveal_line);

void toggle_breakpoint(int line);   // in the open file
void remove_breakpoint(int index);  // a row of the Breakpoints panel
void show_breakpoint(int index);
void clear_breakpoints();
// A breakpoint on a property's change (D8): "Component.property", set on its setter.
void break_on_change(const std::string& component_dot_property);

void set_platform(int platform);    // 0 Windows, 1 Android
void set_device(int index);
void refresh_devices();
void set_skip_build(bool on);
void set_just_my_code(bool on);
void set_compiler_msvc(bool on);

void run();      // build (unless skipped), then launch (Windows) or install and attach (Android)
void attach();   // attach to the app already running
void resume();
void pause();
void step_over();
void step_in();
void step_out();
void stop();
void restart();

void select_frame(int index);
void select_thread(int id);
void expand_variable(const std::string& key);
void add_watch(const std::string& expr);
void remove_watch(int index);
void evaluate(const std::string& expr);   // the console
void open_in_editor();
void clear_output();

// The live inspector and hot reload.
void inspect_refresh();                                       // the element tree, again
void inspect_select(const std::string& node);                 // its properties, and the outline in the app
void inspect_set(const std::string& name, const std::string& value);   // one of them, from text
void inspect_pick(bool on);                                   // the next tap in the app picks
void inspect_counts();
void set_hot_reload(bool on);                                 // reload when a .dil is saved
void reload_now();                                            // keep the state, build, start, give it back
void insp_wire();                                             // start()'s: the inspector's events

} // namespace dildbg
