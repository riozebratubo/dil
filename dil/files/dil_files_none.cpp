// dil::files where it has no backend (Android, Apple): every call says so, and
// an app that names FILE_TOOLS still builds. See dil_files.h.

#include "dil/files/dil_files.h"

namespace dil {
namespace files {

namespace {
const char kNone[] = "dil::files is not available on this platform";
}

Kind kind(const std::string&, int64_t*) { return Kind::Missing; }
std::string absolute(std::string path) { return path; }

std::string parent(const std::string& path)
{
    const size_t s = path.find_last_of('/');
    return s == std::string::npos ? std::string() : s == 0 ? std::string("/") : path.substr(0, s);
}

std::string file_name(const std::string& path)
{
    const size_t s = path.find_last_of('/');
    return s == std::string::npos ? path : path.substr(s + 1);
}

bool is_symlink(const std::string&) { return false; }
bool same_path(const std::string& a, const std::string& b) { return a == b; }
std::vector<Entry> scan(const std::string&, int, NameFilter, EntryFilter) { return {}; }

bool read_all(const std::string&, std::vector<uint8_t>&, std::string& err, uint64_t)
{
    err = kNone;
    return false;
}

bool read_head(const std::string&, void*, size_t, size_t& got, std::string& err)
{
    got = 0;
    err = kNone;
    return false;
}

bool get_meta(const std::string&, Meta&, std::string& err)
{
    err = kNone;
    return false;
}

bool write_with_meta(const std::string&, const void*, size_t, const Meta&, bool, std::string& err, WriteInfo* info)
{
    if (info)
        *info = WriteInfo();
    err = kNone;
    return false;
}

bool move_file(const std::string&, const std::string&, std::string& err)
{
    err = kNone;
    return false;
}

bool remove_file(const std::string&, std::string& err)
{
    err = kNone;
    return false;
}

void set_hidden(const std::string&) {}
void show_again(const std::string&) {}

bool restore_meta(const std::string&, const Meta&, std::string& err)
{
    err = kNone;
    return false;
}

bool trash(const std::string&, std::string& err, Trashed*)
{
    err = kNone;
    return false;
}

bool untrash(const std::string&, const Trashed&, std::string& err)
{
    err = kNone;
    return false;
}

} // namespace files
} // namespace dil
