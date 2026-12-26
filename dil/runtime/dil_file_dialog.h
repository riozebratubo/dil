#pragma once

// The native half of the FileDialog control (dil/controls/common/file_dialog.dil):
// nameFilters read into dil::platform's requests, and the answer handed
// back to the control that asked -- or to nobody, when it has gone meanwhile.

#include <string>
#include <vector>

#include "dil/runtime/dil_pick.h"

namespace dil {
namespace file_dialog {

// nameFilters: "Zip files (*.zip)", "Images (*.png *.jpg)", "All files (*)".
// A filter with no parenthesised patterns is taken as a pattern list itself.
std::vector<platform::FileFilter> parse_filters(const std::vector<std::string>& name_filters);

// The MIME types Android's picker filters by, from the filters' extensions;
// empty (anything) when one of them is "*" or an extension this table does not
// know -- better to offer too much than to hide the file asked for.
std::vector<std::string> mime_types_for(const std::vector<platform::FileFilter>& filters);

// What the platform's dialog came back with.
struct Outcome
{
    bool                     ok = false;
    std::string              path;    // the file (the first, when several were picked)
    std::vector<std::string> paths;   // every file picked; `path` alone unless OpenFiles
    std::string              error;   // why it failed; empty for a plain cancel
};

// Called on the frame thread with the outcome; `self` is the control.
using Answer = void (*)(void* self, const Outcome& outcome);

// Opens the platform's dialog for `self`. `save` asks where to write
// `source_file` (copied there; Android cannot hand out a path to write to).
// With no `source_file` the desktop copies nothing and the answer is the place
// chosen, for the app to write; Android answers with an error.
// `suggested_name` is offered, given `default_suffix` by the rule of
// platform::with_default_suffix. `multiple` lets an open pick several.
// False when the platform has no dialog (the control then says rejected).
// `options` is the dialog's option bits: 0x4 DontConfirmOverwrite is the one
// that changes anything here. `current_folder` is where the dialog opens, a
// path or a file: URL (see local_path), on the platforms that can be told.
bool open(void* self, bool save, const std::string& title, const std::vector<std::string>& name_filters,
          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options = 0, const std::string& default_suffix = std::string(), bool multiple = false,
          const std::string& current_folder = std::string());

// A control's `currentFolder` as a local path: "file:///C:/Users/me" is
// "C:/Users/me", "file:///home/me" is "/home/me", its %XX read; a plain path
// is itself. A URL of another scheme is nothing: the dialog opens where it
// would have.
std::string local_path(const std::string& path_or_url);

// The FolderDialog control's: the platform's folder picker for `self`. The
// answer's path is a local directory -- on Android a copy of the chosen tree
// (see platform::FolderRequest). False when the platform has no folder picker.
// `current_folder` as open()'s; `accept_label` is the word on the button that
// takes the folder, where the platform's dialog has one to set.
bool open_folder(void* self, const std::string& title, Answer answer,
                 const std::string& current_folder = std::string(),
                 const std::string& accept_label = std::string());

// The control is going: an answer still to come is dropped.
void leave(void* self);

} // namespace file_dialog
} // namespace dil
