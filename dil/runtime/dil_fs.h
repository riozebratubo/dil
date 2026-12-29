// dil::fs -- the everyday file calls, for an app's C++.
//
//     using namespace dil;
//     const std::string dir = fs::join(base, "notes");
//     std::string why;
//     if (!fs::make_folders(dir, &why)) { ...why says... }
//     fs::replace_file(fs::join(dir, "a.json"), text);       // whole, or not at all
//     std::string text;
//     if (fs::read_file(path, text)) { ... }
//     for (const fs::Entry& e : fs::list(dir)) { e.name, e.folder, e.size, e.modified }
//     fs::exists(p)  fs::is_folder(p)  fs::size(p)  fs::remove(p)  fs::remove_all(dir)
//     fs::rename(a, b)  fs::copy_file(a, b)  fs::extension("a.JPG")   // ".JPG"
//
// A path is UTF-8 text in a std::string, on every platform: nothing is
// converted by the caller, and a name outside the system's code page works on
// Windows as it does elsewhere. Windows takes `/` as well as `\`, and a path
// longer than 260 characters when it is absolute.
//
// DIL is built without exceptions, so nothing here throws: a call that can
// fail answers false (or an empty list, or -1), and writes why to `err` when
// one is given -- the path, then the system's own words for it.
//
// Every call may be made from any thread, and blocks for as long as the disk
// takes: off the frame thread for anything that may be big or slow
// (dil::async, dil_async.h).
//
// Not here: what a file manager needs -- a scan over many threads, a file's
// times and attributes kept and put back, the Recycle Bin -- is dil::files
// (dil/files/dil_files.h). On Android a path is one of the app's own folders
// (dil::platform); a document the person picked is a content URI, read
// through the picker's own calls.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace dil {
namespace fs {

//-----------------------------------------------------------------------------
// Paths, as text: nothing here touches the disk
//-----------------------------------------------------------------------------

// `name` inside `dir`, with one separator between them however `dir` ends. An
// empty `dir` gives `name`; a `name` that is absolute is taken as it is.
std::string join(std::string_view dir, std::string_view name);

// The folder holding `path`: "a/b/c.txt" is "a/b", "c.txt" is "", and a root
// is itself ("/" is "/", "C:\" is "C:\").
std::string parent(std::string_view path);
// The last part: "a/b/c.txt" is "c.txt"; of "a/b/" it is "b".
std::string file_name(std::string_view path);
// The last part's extension with its dot, as written: "a/photo.JPG" is
// ".JPG", "archive.tar.gz" is ".gz", and "README", ".profile" and "a.b/c"
// have none.
std::string extension(std::string_view path);
// The last part without its extension: "a/photo.JPG" is "photo".
std::string stem(std::string_view path);

// Whether `path` says where it is by itself: "/x", "C:\x", "\\server\x".
bool is_absolute(std::string_view path);

//-----------------------------------------------------------------------------
// Asking
//-----------------------------------------------------------------------------

bool exists(const std::string& path);
bool is_file(const std::string& path);
bool is_folder(const std::string& path);
// A file's size in bytes; -1 when there is no such file.
int64_t size(const std::string& path);
// When it was last written, in milliseconds since 1970 (UTC); 0 when there
// is nothing at `path`.
int64_t modified(const std::string& path);

//-----------------------------------------------------------------------------
// Folders
//-----------------------------------------------------------------------------

struct Entry
{
    std::string name;            // the last part only: fs::join(folder, name) is its path
    bool        folder   = false;
    int64_t     size     = 0;    // a file's, in bytes
    int64_t     modified = 0;    // milliseconds since 1970 (UTC)
};

// What is in `folder`, in the order the system gives it (sort it if the order
// matters); "." and ".." are left out. A link is listed as what it points at.
// Empty for a folder that cannot be read: `ok`, when given, tells that from a
// folder with nothing in it.
std::vector<Entry> list(const std::string& folder, bool* ok = nullptr, std::string* err = nullptr);

// `path` and every folder above it that is missing. True when it is there
// afterwards, already or newly.
bool make_folders(const std::string& path, std::string* err = nullptr);

// Where files that need not outlive the run go, without a separator at the
// end: %TEMP%, $TMPDIR or /tmp. (An Android app's cache folder is
// dil::platform's.)
std::string temp_folder();

//-----------------------------------------------------------------------------
// Files
//-----------------------------------------------------------------------------

// The whole file into `out` (its bytes: text is not converted). False, and
// `out` empty, when it cannot be read.
bool read_file(const std::string& path, std::string& out, std::string* err = nullptr);

// `data` as the file's whole content, replacing what was there.
bool write_file(const std::string& path, std::string_view data, std::string* err = nullptr);
// The same, written beside it first and then put in its place: after a crash
// or a full disk the file is the old one or the new one, never half of one.
// For what must not be lost -- settings, a document.
bool replace_file(const std::string& path, std::string_view data, std::string* err = nullptr);
// `data` added to the end, the file made when it is missing.
bool append_file(const std::string& path, std::string_view data, std::string* err = nullptr);

// A copy of the file `from` at `to`. With `overwrite` it replaces a file
// there; without, one there is a failure.
bool copy_file(const std::string& from, const std::string& to, bool overwrite = true, std::string* err = nullptr);

// Another name, or another folder on the same volume; a file at `to` is
// replaced. (Across volumes: copy_file, then remove.)
bool rename(const std::string& from, const std::string& to, std::string* err = nullptr);

// Deletes a file, or a folder with nothing in it. True when nothing is there
// afterwards -- also when nothing was.
bool remove(const std::string& path, std::string* err = nullptr);
// Deletes a folder and everything in it (or a file). A link inside is
// removed, not followed. For good: nothing goes to the Recycle Bin.
bool remove_all(const std::string& path, std::string* err = nullptr);

} // namespace fs
} // namespace dil
