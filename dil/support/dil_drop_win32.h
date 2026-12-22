// Drags from other apps onto a DIL window on Windows, and out
// of one to them -- see dil_drop_win32.cpp. The host installs
// the drop target on its main window, and on each Window element's; what is
// dropped lands on the DropArea under it that names no `keys`.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <ole2.h>

namespace dil {
struct WindowState;
namespace desktop {
namespace win32 {

// OleInitialize on this thread, then RegisterDragDrop. False (and a warning)
// when the thread's apartment will not allow it. `window` is the Window
// element's the window shows, null for the app's own -- whose installing also
// makes this the host that carries Automatic drags out (dil::DragOut).
bool install_drop_target(HWND hwnd, const dil::WindowState* window = nullptr);
void remove_drop_target(HWND hwnd);

// Told as a drag from another program comes over one of DIL's own targets
// (`over`), and as it leaves or is dropped: no mouse message says so while a
// drag is out. One listener (an auto-hide bar's host); null for none.
void set_external_drag_listener(void (*listener)(HWND hwnd, bool over));

// An Automatic drag leaving the app. OLE's drag loop is
// modal, so it is not run where the runtime asks for it -- at the top of a
// frame -- but from the main window's procedure, on this message posted to it:
// the host lets go of the pointer it holds (OLE's loop takes it, and the
// release never comes), keeps frames coming the way it does in its other
// modal loops, and calls run_drag_out().
UINT drag_out_message();
void run_drag_out();

// For an app that does drag and drop the shell's way itself (Files): the
// IDropTarget each of its windows is given, made by `make` instead of DIL's
// own (which feeds DropAreas) -- set before the first window is made. `make`
// returns a target with one reference, which the registration takes over.
using DropTargetMaker = IDropTarget* (*)(HWND hwnd, const dil::WindowState* window);
void set_drop_target_maker(DropTargetMaker make);

// ...and its own drag out: `run` is called from the main window's procedure
// as an Automatic drag's DoDragDrop is -- the pointer DIL held let go of,
// frames kept coming -- where it may call DoDragDrop or SHDoDragDrop. False
// when there is no window to run it from. Call it from the frame thread,
// while the button that drags is held.
bool run_modal_drag(void (*run)(void* ctx), void* ctx);

} // namespace win32
} // namespace desktop
} // namespace dil

#endif
