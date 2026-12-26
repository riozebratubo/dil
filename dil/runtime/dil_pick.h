#pragma once

// Picking and saving files through the platform's own UI: the system document
// picker and camera on Android (dil::android's activity-result bridge,
// DilResultActivity), the common Open/Save dialogs on Windows. What F6's
// FileDialog element and an app's "restore from file" stand on.
//
// Cross-platform the way clipboard and url are: the host installs hooks. A
// host with none answers false at once and never calls `done`. With one, the
// call returns true and `done` runs exactly once, on the frame thread, later
// -- never in the call itself -- except when Android killed the process while
// its picker was up, which drops the answer.

#include <functional>
#include <string>
#include <vector>

namespace dil {
namespace platform {

// "Zip files" and { "*.zip" }: what a desktop dialog lists. Android's picker
// filters by MIME type instead (OpenRequest::mime_types).
struct FileFilter
{
    std::string              label;
    std::vector<std::string> patterns;
};

struct PickResult
{
    bool        ok = false;     // false: cancelled, or `error` says why
    std::string path;           // a local file (see the requests), or a document URI when saving on Android
    std::string name;           // the name the person saw ("backup.zip")
    std::string error;          // empty for a plain cancel
    // OpenRequest::multiple: every file picked, `path` the first of them.
    // Otherwise empty.
    std::vector<std::string> paths;
};

using PickDone = std::function<void(const PickResult&)>;

struct OpenRequest
{
    std::string              title;
    std::vector<std::string> mime_types;   // Android; empty is any
    std::vector<FileFilter>  filters;      // desktop; empty is all files
    // Where the chosen file is copied. Empty: on Android a copy in the app's
    // cache directory, named as the provider names it; on the desktop the
    // chosen file itself, not copied.
    std::string              dest_path;
    // More than one may be picked (ExistingFiles): PickResult::
    // paths has them all. dest_path is then ignored: on Android each is copied
    // into the app's cache, under its own name; on the desktop they are the
    // files themselves.
    bool                     multiple = false;
    // The folder the dialog opens in (a local path), where the platform's
    // dialog can be told: Windows, Linux, macOS. Empty: where it last was.
    std::string              start_dir;
};

struct SaveRequest
{
    std::string             title;
    std::string             suggested_name;
    std::string             mime_type;
    std::vector<FileFilter> filters;
    // Copied to where the person chose. Empty: on the desktop nothing is
    // copied and PickResult::path is the place, for the caller to write
    // (FileDialog); Android, which has no path to hand out, answers
    // not ok with an error saying so.
    std::string             source_path;
    bool                    confirm_overwrite = true;   // FileDialog.DontConfirmOverwrite clears it
    // defaultSuffix, without its dot. Set, a name the person
    // typed with no extension gets the chosen filter's ("*.zip": "zip"), or
    // this one when the filter has none to give ("*"). Empty: nothing added.
    std::string             default_suffix;
    // The folder the dialog opens in, as OpenRequest's. A suggested_name that
    // is a whole path opens in its own folder instead.
    std::string             start_dir;
};

// The defaultSuffix rule for `name` (a file name or a path): kept as
// it is when its last part has a dot in it already or `suffix` is empty;
// else given `chosen`'s first plain "*.ext" pattern's extension, or `suffix`.
// A leading '.' on `suffix` is dropped. What a dialog without the rule of its
// own (the Linux portal, Android's suggested name) does after the fact.
std::string with_default_suffix(const std::string& name, const std::string& suffix,
                                const FileFilter* chosen = nullptr);

// A folder, picked whole. PickResult::path is a local directory: on the
// desktop the chosen folder itself; on Android (whose tree picker hands back a
// document tree, not a path) a copy of the tree, made under `dest_dir`.
struct FolderRequest
{
    std::string              title;
    // Android: where the tree is copied, emptied first. Empty: a folder in the
    // app's cache directory. The desktop ignores it.
    std::string              dest_dir;
    // Android: entries with these names, at any depth, are not copied (".git"
    // for a clone). The desktop ignores it: the caller skips what it does not want.
    std::vector<std::string> skip_names;
    // The folder the dialog opens in, as OpenRequest's.
    std::string              start_dir;
    // The word on the button that takes the folder, where the dialog has one
    // to set (Windows, Linux, macOS). Empty: the platform's own.
    std::string              accept_label;
};

using OpenHook   = bool (*)(const OpenRequest&, PickDone);
using SaveHook   = bool (*)(const SaveRequest&, PickDone);
using PhotoHook  = bool (*)(const std::string& path_under_files_dir, PickDone);
using FolderHook = bool (*)(const FolderRequest&, PickDone);

void set_pick_hooks(OpenHook open, SaveHook save, PhotoHook photo);

// Only the camera's hook: a host adds it after set_pick_hooks() (Windows: a
// Media Foundation capture, dil_platform_win32.cpp).
void set_photo_hook(PhotoHook photo);

// Only the folder picker's hook, added the same way (Windows' folder dialog,
// Android's ACTION_OPEN_DOCUMENT_TREE, the Linux portal's directory mode).
void set_folder_hook(FolderHook folder);

bool open_file(const OpenRequest& request, PickDone done);
bool save_file(const SaveRequest& request, PickDone done);
bool pick_folder(const FolderRequest& request, PickDone done);

// The camera, into `path_under_files_dir` (relative to the app's files
// directory, as dil::android's FileProvider paths are). No desktop hook.
bool capture_photo(const std::string& path_under_files_dir, PickDone done);

// Whether a host can do these at all -- a screen hides a "Restore" it cannot
// serve rather than offering one that does nothing.
bool can_open_file();
bool can_save_file();
bool can_capture_photo();
bool can_pick_folder();

} // namespace platform
} // namespace dil
