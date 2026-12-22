// dil::platform on Windows, the parts that need the shell, WinRT or Media Foundation:
// the share UI, a camera, the Known Folders, "open with" and
// the second launch of a single-instance app, and the file associations.
//
// A separate file from dil_platform_desktop.cpp so a test that only wants the
// portable half (directories, locale) links none of this. The host installs it.
#pragma once

#if defined(_WIN32)

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <string>
#include <vector>

namespace dil {
namespace platform {
namespace win32 {

// Hooks the share UI (DataTransferManager for `hwnd`), capture_photo and the
// Known Folders into dil::platform. Call once, after the window exists.
void install(HWND hwnd);

//-----------------------------------------------------------------------------
// Single instance and "open with"
//-----------------------------------------------------------------------------

// The window class of the running app, for the second launch to find.
struct Instance
{
    // True: this is the only one, go on. False: a first instance exists and has
    // been handed `file` (if any) and brought to the front; exit.
    static bool acquire(const wchar_t* window_class, const std::string& app_id, const std::string& file);
};

// WM_COPYDATA from a second launch: the file it names goes to
// dil::platform::deliver_open_file(), a link (dil_app LINKS) to deliver_link().
// True when `lp` was one of ours.
bool on_copydata(LPARAM lp);

#if DIL_INBOUND
//-----------------------------------------------------------------------------
// Links (dil_app LINKS)
//-----------------------------------------------------------------------------

// A link given to a launch while the app runs: handed to the running one, which
// is brought to the front. False when none is running.
bool forward_link(const wchar_t* window_class, const std::string& url);

// The schemes LINKS declared (link_schemes()) under HKCU\Software\Classes,
// each opening `exe_path "%1"`; unregister_schemes() takes out those that are
// still ours.
void register_schemes(const std::string& app_id, const std::string& app_name, const std::wstring& exe_path);
void unregister_schemes(const std::string& app_id);
#endif

//-----------------------------------------------------------------------------
// File associations (decision 16, Q8)
//-----------------------------------------------------------------------------

struct Association
{
    const char* extension;   // ".epub"
    const char* name;        // "EPUB book"
    const char* mime;        // may be empty
};

// Registers the app for these types under HKCU (nothing needs elevation): it is
// added to each type's "Open with" list, and made the default only for a type no
// program has yet. Done on first run and whenever `version` changes.
void register_associations(const std::string& app_id, const std::string& app_name, const Association* list,
                           int count, const std::wstring& exe_path);

// Takes it all out again: --unregister.
void unregister_associations(const std::string& app_id, const Association* list, int count);

} // namespace win32
} // namespace platform
} // namespace dil

#endif // _WIN32
