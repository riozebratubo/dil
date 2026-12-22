// dil::files -- what an app that looks after a person's own files asks of the
// file system, the same way on Windows and Linux. Opt-in: dil_app(... FILE_TOOLS).
// Without the word, a call fails to link with an undefined dil::files::...
//
//   scan()             a folder and every folder under it, by several threads
//   read_all()         a whole file, without changing its last-access time
//   get_meta()         its times and attributes, to put back later
//   write_with_meta()  new content, with those times and attributes
//   trash()            to the Recycle Bin or the freedesktop Trash, and untrash()
//
// Paths are UTF-8 with the platform's own separator. Everything here can be
// called from any thread; each call says if it blocks for long.
//
// Times are the platform's own ticks, comparable with each other on one
// machine and with nothing else: FILETIME on Windows (100 ns since 1601),
// nanoseconds since 1970 on Linux.
//
// What differs by platform, on purpose:
//   - scan() on Windows skips junctions, links to folders and folders both
//     hidden and system ($RECYCLE.BIN). On Linux it skips dot-folders and
//     symlinks to folders; dot-files in ordinary folders are listed.
//   - Meta.created cannot be restored on Linux: nothing can set a birth time.
//     It is 0 there. Meta.attrs is Windows' attribute bits, or the mode.
#pragma once

#include <stddef.h>
#include <stdint.h>

#include <string>
#include <vector>

namespace dil {
namespace files {

//-----------------------------------------------------------------------------
// Paths
//-----------------------------------------------------------------------------

enum class Kind { Missing, Folder, File };

// What is at `path`; with `mtime`, its last-modified time.
Kind kind(const std::string& path, int64_t* mtime = nullptr);

// The absolute form, without a trailing separator except a root's ("D:\", "/").
// On Windows a stray quote at the end -- what `"D:\pics\"` becomes on a command
// line -- is dropped.
std::string absolute(std::string path);

// The folder holding `path`, a root's trailing separator kept; "" when it has
// no separator at all. A root is its own parent ("D:\" -> "D:\", "/" -> "/"):
// a loop walking up stops when the answer stops changing, not on "".
std::string parent(const std::string& path);

// The last part of `path`.
std::string file_name(const std::string& path);

// Whether `path` itself is a symbolic link (to anything).
bool is_symlink(const std::string& path);

// The same file by name: ignoring case on Windows, exactly on Linux.
bool same_path(const std::string& a, const std::string& b);

//-----------------------------------------------------------------------------
// Scanning
//-----------------------------------------------------------------------------

struct Entry
{
    std::string path;
    int64_t     mtime = 0;
    uint64_t    size  = 0;
};

// Whether a file's name is worth looking at. On the listing threads; cheap.
using NameFilter = bool (*)(const char* name, size_t len);
// Whether a file that passed is wanted, knowing its size and time (it may read
// the file). On the listing threads. Null keeps them all.
using EntryFilter = bool (*)(const Entry& e);

// Every file under `root` that `name` accepts, listed by `threads` threads in
// no particular order. A folder that cannot be read is passed over. Blocks
// until done.
std::vector<Entry> scan(const std::string& root, int threads, NameFilter name, EntryFilter entry = nullptr);

//-----------------------------------------------------------------------------
// Reading and writing
//-----------------------------------------------------------------------------

// The whole file, opened so that neither a delete nor a writer waits for it,
// and leaving its last-access time alone where the system allows. A file
// larger than `max_bytes` is refused.
bool read_all(const std::string& path, std::vector<uint8_t>& out, std::string& err,
              uint64_t max_bytes = (uint64_t)1 << 31);

// Up to `n` bytes from the start of the file; `got` says how many.
bool read_head(const std::string& path, void* buf, size_t n, size_t& got, std::string& err);

// A file's times and attributes as they are now. See the top of this file.
struct Meta
{
    int64_t  created  = 0;
    int64_t  accessed = 0;
    int64_t  written  = 0;
    uint32_t attrs    = 0;
};
bool get_meta(const std::string& path, Meta& out, std::string& err);

// What became of a write_with_meta(), past its answer.
struct WriteInfo
{
    bool touched   = false;   // the file was opened for writing: after a failure its content may be damaged
    bool meta_kept = true;    // the times and attributes went back (setting times needs ownership on Linux)
};

// `n` bytes as the file's whole content, then `meta`'s times and attributes put
// back. A read-only file is written all the same. `create` makes the file when
// it is not there; otherwise a missing file is an error.
//
// True means the content has reached the disk (it is flushed before this
// answers), even if the times or attributes could not be put back: then `info->meta_kept` is false and `err` says why. False means
// the content is not as asked, and `info->touched` says whether it was changed.
bool write_with_meta(const std::string& path, const void* data, size_t n, const Meta& meta, bool create,
                     std::string& err, WriteInfo* info = nullptr);

// By name, on one volume: `to` is replaced if it is there. Times stay as they were.
bool move_file(const std::string& from, const std::string& to, std::string& err);

// Deleted for good. False when it could not be (a missing file is true).
bool remove_file(const std::string& path, std::string& err);

// Out of ordinary listings: Windows' hidden attribute. On Linux a name that
// starts with a dot already is, and this does nothing. show_again() undoes it.
void set_hidden(const std::string& path);
void show_again(const std::string& path);

// `meta`'s attributes put back on the file, with its times.
bool restore_meta(const std::string& path, const Meta& meta, std::string& err);

//-----------------------------------------------------------------------------
// The trash
//-----------------------------------------------------------------------------

// Where a file went, and what it was like: all untrash() needs.
struct Trashed
{
    std::string file;    // the trashed content ($R..., or <trash>/files/<name>)
    std::string info;    // what the trash shows of it ($I..., or <trash>/info/<name>.trashinfo)
    Meta        meta;
};

// Into the trash, with no dialog. Never deletes for good: a drive with no
// Recycle Bin, or a volume where no trash directory can be made, is an error
// and the file stays as it is. Can take seconds on a slow disk: not the frame thread.
bool trash(const std::string& path, std::string& err, Trashed* out = nullptr);

// Its undo: the file back at `path`, replacing whatever has the name now, its
// folder made again if it has gone, the times and attributes as they were.
bool untrash(const std::string& path, const Trashed& from, std::string& err);

#if defined(_WIN32)
// The newest entry in this user's Recycle Bin on `path`'s drive that came from
// `path`, deleted at `after` (FILETIME) or later. What trash() falls back on
// when the shell does not name the item it made.
bool find_in_recycle_bin(const std::string& path, int64_t after, std::string& rfile, std::string& ifile);
#endif

} // namespace files
} // namespace dil
