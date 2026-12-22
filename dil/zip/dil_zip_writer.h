// dil::zip::Writer -- writes a ZIP archive: the
// writing half of dil_zip.h.
//
//     dil::zip::Writer zip;
//     if (!zip.open(path)) { show(zip.error()); return; }
//     zip.add("an app's file", db_bytes);
//     zip.add_file("pictures/7/1.jpg", "/data/.../1.jpg");
//     if (!zip.close()) { show(zip.error()); }
//
// Each member is given whole (bytes, or a file read whole) and written at
// once: its CRC-32 and both sizes are known before its local header, so no
// data descriptors follow the data. A file of more than 16 MB is streamed
// instead, 4 MB at a time, and its local header patched once it is written
// (Auto then decides on the first 4 MB whether to deflate it). Method::Auto
// deflates (dil_deflate.h) and keeps the result only when it
// is smaller, else stores the bytes; Store and Deflate are what they say. A
// name with anything outside ASCII is marked UTF-8 (general purpose bit 11).
// ZIP64 records are written only where a size, an offset or the member count
// does not fit the classic fields -- or everywhere, with open(path, true), which
// is how a test gets them without writing 4 GB.
//
// close() writes the central directory; an archive not closed is not an
// archive (the destructor closes one left open). Nothing throws: a false, and
// error() says what went wrong. Its own translation unit; it uses the reader's
// crc32(), so an app that writes zips links dil_zip.cpp too.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <vector>

namespace dil {
namespace zip {

class Writer
{
public:
    enum class Method { Auto, Store, Deflate };

    Writer() = default;
    ~Writer() { close(); }
    Writer(const Writer&) = delete;
    Writer& operator=(const Writer&) = delete;

    // Creates the file at `path` (UTF-8), replacing one that is there.
    bool open(const char* path, bool force_zip64 = false);

    bool add(const std::string& name, const uint8_t* data, size_t size,
             Method method = Method::Auto, int level = 6);
    bool add(const std::string& name, const std::vector<uint8_t>& data,
             Method method = Method::Auto, int level = 6)
    {
        return add(name, data.data(), data.size(), method, level);
    }
    bool add(const std::string& name, const std::string& text,
             Method method = Method::Auto, int level = 6)
    {
        return add(name, (const uint8_t*)text.data(), text.size(), method, level);
    }
    // The file at `path`, read whole, as the member `name`.
    bool add_file(const std::string& name, const char* path,
                  Method method = Method::Auto, int level = 6);
    // A directory entry: "name/", no data.
    bool add_dir(const std::string& name);

    // Writes the central directory and closes the file. True when the whole
    // archive was written.
    bool close();

    bool is_open() const { return file_ != nullptr; }
    size_t count() const { return members_.size(); }
    const std::string& error() const { return error_; }

private:
    struct Member
    {
        std::string name;
        uint64_t    size = 0, csize = 0, offset = 0;
        uint32_t    crc = 0;
        uint16_t    method = 0, flags = 0, dos_time = 0, dos_date = 0;
        bool        dir = false;
    };

    bool put(const std::string& name, const uint8_t* data, size_t size, Method method, int level,
             bool dir);
    bool put_stream(const std::string& name, FILE* f, uint64_t size, Method method, int level);
    bool write(const void* p, size_t n);
    bool fail(const char* what);

    FILE*               file_ = nullptr;
    uint64_t            at_   = 0;   // bytes written so far
    bool                zip64_ = false;
    bool                failed_ = false;
    uint16_t            dos_time_ = 0, dos_date_ = 0;
    std::vector<Member> members_;
    std::string         error_;
};

} // namespace zip
} // namespace dil
