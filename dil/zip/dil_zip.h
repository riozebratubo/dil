// dil::zip -- a read-only ZIP reader, enough for what apps open: EPUB books,
// APK-like bundles, any archive that arrives as a file or as bytes.
//
//     dil::zip::Archive zip;
//     if (!zip.open(path)) { show(zip.error()); return; }
//     std::vector<uint8_t> xml;
//     if (zip.read("META-INF/container.xml", xml)) { ... }
//     for (const dil::zip::Entry& e : zip.entries())
//         if (!e.is_dir) total += e.size;
//
// Opening reads the central directory and nothing else; a member is read, and
// inflated, only when asked for. Members are stored or deflated (dil/runtime's
// inflate, the same one under the PNG decoder), their sizes and CRC-32 are
// checked, ZIP64 sizes and archives with something prepended are understood.
// Encrypted members, and the rarer compression methods (bzip2, LZMA, deflate64,
// ...), are refused by name rather than read wrongly.
//
// Archives are untrusted. The directory is bounds-checked, an entry's declared
// size is never believed past what its deflate stream can hold, and read() takes
// a `max_size` so a hostile member cannot ask for the address space.
//
// Nothing throws (the runtime is built -fno-exceptions): every failure is a
// false, and error() says what was wrong in a sentence.
//
// Pay for what you use: its own translation unit, linked only by an app that
// names dil::zip. An Archive is not thread-safe (it shares one file position);
// open one per thread.
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace dil {
namespace zip {

// One member, as the central directory describes it.
struct Entry
{
    std::string name;              // as stored: UTF-8 in every archive worth opening
    uint64_t    size            = 0;   // uncompressed
    uint64_t    compressed_size = 0;
    uint32_t    crc32           = 0;
    uint16_t    method          = 0;   // 0 stored, 8 deflate
    bool        is_dir          = false;
    bool        encrypted       = false;

    // Where the member's local header is, from the start of the archive; for
    // read() and for anyone curious.
    uint64_t    offset = 0;

    // MS-DOS date and time, as stored. dos_to_unix() turns them into seconds.
    uint16_t    dos_date = 0;
    uint16_t    dos_time = 0;
};

// The DOS date and time of an entry as seconds since 1970 (local time taken as
// UTC: a zip does not say which zone it was made in).
int64_t dos_to_unix(uint16_t dos_date, uint16_t dos_time);

// CRC-32 (IEEE, the one zip and PNG use). `seed` continues an earlier result.
uint32_t crc32(const uint8_t* data, size_t size, uint32_t seed = 0);

class Archive
{
public:
    Archive() = default;
    ~Archive() { close(); }
    Archive(const Archive&) = delete;
    Archive& operator=(const Archive&) = delete;
    Archive(Archive&& o) noexcept { take(o); }
    Archive& operator=(Archive&& o) noexcept
    {
        if (this != &o)
        {
            close();
            take(o);
        }
        return *this;
    }

    // Opens the file at `path` (UTF-8) and reads its directory. The file stays
    // open, so reads are cheap and memory stays small; close() lets go of it.
    bool open(const char* path);

    // The same over bytes the caller holds. They are not copied and have to
    // outlive the Archive.
    bool open_memory(const uint8_t* data, size_t size);

    void close();
    bool is_open() const { return open_; }

    // What went wrong with the last open() or read(), in words for a person.
    const std::string& error() const { return error_; }

    const std::vector<Entry>& entries() const { return entries_; }
    size_t count() const { return entries_.size(); }

    // The index of the member with exactly this name, or -1. The first of two
    // members with the same name.
    int find(const std::string& name) const;

    // The member's bytes, inflated and checked against its size and CRC-32.
    // `max_size`, when it is not 0, refuses a member that inflates to more.
    bool read(size_t index, std::vector<uint8_t>& out, uint64_t max_size = 0);
    bool read(const std::string& name, std::vector<uint8_t>& out, uint64_t max_size = 0);

private:
    bool read_at(uint64_t offset, void* dst, size_t n);
    bool read_directory();
    bool fail(const char* what)
    {
        error_ = what;
        return false;
    }
    void take(Archive& o);

    const uint8_t* mem_  = nullptr;   // a memory archive's bytes, or null
    FILE*          file_ = nullptr;   // ...or the open file
    uint64_t       length_ = 0;
    uint64_t       base_  = 0;        // bytes before the archive proper (a stub, an SFX)
    bool           open_  = false;
    std::string    error_;
    std::vector<Entry> entries_;
    mutable std::unordered_map<std::string, int> index_;
    mutable bool   indexed_ = false;
};

} // namespace zip
} // namespace dil
