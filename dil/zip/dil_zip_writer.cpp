// dil::zip::Writer. See dil_zip_writer.h.

#include "dil/zip/dil_zip_writer.h"

#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include "dil/runtime/dil_deflate.h"
#include "dil/zip/dil_zip.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace dil {
namespace zip {

namespace {

constexpr uint32_t kLocalSig   = 0x04034b50u;
constexpr uint32_t kCentralSig = 0x02014b50u;
constexpr uint32_t kEndSig     = 0x06054b50u;
constexpr uint32_t kEnd64Sig   = 0x06064b50u;
constexpr uint32_t kLocatorSig = 0x07064b50u;
constexpr uint32_t kMax32      = 0xFFFFFFFFu;
constexpr uint16_t kMax16      = 0xFFFFu;

FILE* open_utf8(const char* path, const char* mode)
{
#if defined(_WIN32)
    const int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (n <= 0)
        return nullptr;
    std::vector<wchar_t> w((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w.data(), n);
    wchar_t wmode[4] = {};
    for (int i = 0; i < 3 && mode[i]; ++i)
        wmode[i] = (wchar_t)mode[i];
    return _wfopen(w.data(), wmode);
#else
    return fopen(path, mode);
#endif
}

// Little-endian fields into a byte buffer.
struct Out
{
    std::vector<uint8_t> b;
    void u16(uint32_t v)
    {
        b.push_back((uint8_t)v);
        b.push_back((uint8_t)(v >> 8));
    }
    void u32(uint32_t v)
    {
        u16(v & 0xFFFFu);
        u16(v >> 16);
    }
    void u64(uint64_t v)
    {
        u32((uint32_t)v);
        u32((uint32_t)(v >> 32));
    }
    void bytes(const void* p, size_t n)
    {
        const uint8_t* c = (const uint8_t*)p;
        b.insert(b.end(), c, c + n);
    }
};

// A file's size, 64-bit everywhere (a long is 32 bits on Windows).
bool size_of(FILE* f, uint64_t& size)
{
#if defined(_WIN32)
    struct _stat64 st;
    if (_fstat64(_fileno(f), &st) != 0 || st.st_size < 0)
        return false;
#else
    struct stat st;
    if (fstat(fileno(f), &st) != 0 || st.st_size < 0)
        return false;
#endif
    size = (uint64_t)st.st_size;
    return true;
}

// To byte `at` of the archive; past 2 GB in steps a long holds where there
// is no 64-bit fseek.
bool seek_to(FILE* f, uint64_t at)
{
#if defined(_WIN32)
    return _fseeki64(f, (long long)at, SEEK_SET) == 0;
#else
    if (fseek(f, 0, SEEK_SET) != 0)
        return false;
    while (at > 0)
    {
        const long step = at > 0x40000000u ? 0x40000000L : (long)at;
        if (fseek(f, step, SEEK_CUR) != 0)
            return false;
        at -= (uint64_t)step;
    }
    return true;
#endif
}

// What put() makes of a member's name: '/' separators, no leading '/', a
// directory's ending in one. False when it is empty or too long.
bool member_name(const std::string& raw, bool dir, std::string& name)
{
    name = raw;
    for (char& c : name)
        if (c == '\\')
            c = '/';
    while (!name.empty() && name[0] == '/')
        name.erase(0, 1);
    if (dir && (name.empty() || name.back() != '/'))
        name += '/';
    return !name.empty() && name.size() <= kMax16;
}

// Files up to this size are read whole and given to put(); bigger ones are
// streamed a part at a time (review 2026-11-21c: a file was held whole, and
// its deflated copy beside it -- twice its size in memory).
constexpr uint64_t kWholeFile = 16u << 20;
constexpr size_t   kPart      = 4u << 20;

bool ascii(const std::string& s)
{
    for (unsigned char c : s)
        if (c >= 0x80)
            return false;
    return true;
}

// Now, as MS-DOS stamps it (local time, two-second steps, from 1980).
void dos_now(uint16_t& t, uint16_t& d)
{
    const time_t now = time(nullptr);
    struct tm    tmv{};
#if defined(_WIN32)
    localtime_s(&tmv, &now);
#else
    localtime_r(&now, &tmv);
#endif
    const int year = tmv.tm_year + 1900 < 1980 ? 1980 : tmv.tm_year + 1900;
    d = (uint16_t)(((year - 1980) << 9) | ((tmv.tm_mon + 1) << 5) | tmv.tm_mday);
    t = (uint16_t)((tmv.tm_hour << 11) | (tmv.tm_min << 5) | (tmv.tm_sec / 2));
}

} // namespace

bool Writer::fail(const char* what)
{
    if (!failed_)
        error_ = what;
    failed_ = true;
    return false;
}

bool Writer::write(const void* p, size_t n)
{
    if (n && fwrite(p, 1, n, file_) != n)
        return fail("the archive cannot be written (is the disk full?)");
    at_ += n;
    return true;
}

bool Writer::open(const char* path, bool force_zip64)
{
    close();
    error_.clear();
    failed_ = false;
    members_.clear();
    at_    = 0;
    zip64_ = force_zip64;
    if (!path || !*path)
        return fail("there is no file name");
    file_ = open_utf8(path, "wb");
    if (!file_)
        return fail("the file cannot be created");
    dos_now(dos_time_, dos_date_);
    return true;
}

bool Writer::put(const std::string& raw_name, const uint8_t* data, size_t size, Method method,
                 int level, bool dir)
{
    if (!file_)
        return fail("the archive is not open");
    if (failed_)
        return false;

    std::string name;
    if (!member_name(raw_name, dir, name))
        return fail("a member needs a name (of fewer than 65536 bytes)");

    Member m;
    m.name     = name;
    m.dir      = dir;
    m.offset   = at_;
    m.size     = dir ? 0 : size;
    m.crc      = dir || !size ? 0u : crc32(data, size);
    m.flags    = ascii(name) ? 0 : 0x0800;   // bit 11: the name is UTF-8
    m.dos_time = dos_time_;
    m.dos_date = dos_date_;

    // The bytes that go in: deflated when asked, or when Auto finds that
    // deflating makes them smaller.
    std::vector<uint8_t> packed;
    const uint8_t*       body  = data;
    size_t               bsize = dir ? 0 : size;
    m.method = 0;
    if (!dir && size && method != Method::Store)
    {
        packed = deflate::compress(data, size, level);
        if (method == Method::Deflate || packed.size() < size)
        {
            m.method = 8;
            body     = packed.data();
            bsize    = packed.size();
        }
    }
    m.csize = bsize;

    const bool sizes64 = zip64_ || m.size >= kMax32 || m.csize >= kMax32;

    Out h;
    h.u32(kLocalSig);
    h.u16(sizes64 ? 45 : 20);
    h.u16(m.flags);
    h.u16(m.method);
    h.u16(m.dos_time);
    h.u16(m.dos_date);
    h.u32(m.crc);
    h.u32(sizes64 ? kMax32 : (uint32_t)m.csize);
    h.u32(sizes64 ? kMax32 : (uint32_t)m.size);
    h.u16((uint32_t)name.size());
    h.u16(sizes64 ? 20 : 0);
    h.bytes(name.data(), name.size());
    if (sizes64)
    {
        // The ZIP64 extra field: in a local header both sizes, always.
        h.u16(0x0001);
        h.u16(16);
        h.u64(m.size);
        h.u64(m.csize);
    }
    if (!write(h.b.data(), h.b.size()) || !write(body, bsize))
        return false;
    members_.push_back(m);
    return true;
}

bool Writer::add(const std::string& name, const uint8_t* data, size_t size, Method method, int level)
{
    return put(name, data, size, method, level, false);
}

bool Writer::add_dir(const std::string& name)
{
    return put(name, nullptr, 0, Method::Store, 0, true);
}

bool Writer::add_file(const std::string& name, const char* path, Method method, int level)
{
    if (!path || !*path)
        return fail("there is no file name");
    FILE* f = open_utf8(path, "rb");
    if (!f)
        return fail("a file to add cannot be opened");
    uint64_t size = 0;
    if (size_of(f, size) && size > kWholeFile)
    {
        const bool ok = put_stream(name, f, size, method, level);
        fclose(f);
        return ok;
    }
    std::vector<uint8_t> data;
    uint8_t              chunk[65536];
    size_t               n;
    while ((n = fread(chunk, 1, sizeof chunk, f)) > 0)
        data.insert(data.end(), chunk, chunk + n);
    const bool bad = ferror(f) != 0;
    fclose(f);
    if (bad)
        return fail("a file to add cannot be read");
    return put(name, data.data(), data.size(), method, level, false);
}

// A big file, a part at a time: its local header first with what is not yet
// known left zero, the parts after it -- stored, or deflated as one stream
// of compress_part()s -- and the CRC and sizes patched into the header once
// the last part is written. Auto decides on the first part: kept deflated
// only when that part shrank (a big file is mostly already-compressed media,
// which then goes in stored without deflating the rest of it).
bool Writer::put_stream(const std::string& raw_name, FILE* f, uint64_t size, Method method, int level)
{
    if (!file_)
        return fail("the archive is not open");
    if (failed_)
        return false;
    std::string name;
    if (!member_name(raw_name, false, name))
        return fail("a member needs a name (of fewer than 65536 bytes)");

    Member m;
    m.name     = name;
    m.offset   = at_;
    m.flags    = ascii(name) ? 0 : 0x0800;
    m.dos_time = dos_time_;
    m.dos_date = dos_date_;
    m.method   = method == Method::Store ? 0 : 8;

    // The sizes go in the ZIP64 extra field when either may reach 4 GB: the
    // deflated size can pass the file's by a few bytes a block.
    const bool sizes64 = zip64_ || size >= 0xF0000000u;

    Out h;
    h.u32(kLocalSig);
    h.u16(sizes64 ? 45 : 20);
    h.u16(m.flags);
    const size_t method_at = h.b.size();
    h.u16(m.method);
    h.u16(m.dos_time);
    h.u16(m.dos_date);
    const size_t crc_at = h.b.size();
    h.u32(0);   // the CRC and the two sizes: patched below
    h.u32(sizes64 ? kMax32 : 0);
    h.u32(sizes64 ? kMax32 : 0);
    h.u16((uint32_t)name.size());
    h.u16(sizes64 ? 20 : 0);
    h.bytes(name.data(), name.size());
    const size_t extra_at = h.b.size() + 4;
    if (sizes64)
    {
        h.u16(0x0001);
        h.u16(16);
        h.u64(0);
        h.u64(0);
    }
    if (!write(h.b.data(), h.b.size()))
        return false;

    std::vector<uint8_t> part(kPart);
    uint64_t             done = 0, packed = 0;
    uint32_t             crc  = 0;
    bool                 first = true;
    for (;;)
    {
        const size_t n = fread(part.data(), 1, part.size(), f);
        if (ferror(f))
            return fail("a file to add cannot be read");
        done += n;
        crc = n ? crc32(part.data(), n, crc) : crc;
        const bool last = n < part.size() || done >= size;
        if (m.method == 8)
        {
            std::vector<uint8_t> z = deflate::compress_part(part.data(), n, level, last);
            if (first && method == Method::Auto && z.size() >= n)
                m.method = 0;   // it did not shrink: stored, this part and the rest
            else
            {
                if (!write(z.data(), z.size()))
                    return false;
                packed += z.size();
            }
        }
        if (m.method == 0)
        {
            if (!write(part.data(), n))
                return false;
            packed += n;
        }
        first = false;
        if (last)
            break;
    }
    if (!sizes64 && (done >= kMax32 || packed >= kMax32))
        return fail("a file to add grew past 4 GB while it was added");
    m.size  = done;
    m.csize = packed;
    m.crc   = crc;

    // The header's blanks, filled in; then back to the end.
    Out p;
    p.u32(m.crc);
    p.u32(sizes64 ? kMax32 : (uint32_t)m.csize);
    p.u32(sizes64 ? kMax32 : (uint32_t)m.size);
    Out mt;
    mt.u16(m.method);
    Out x;
    x.u64(m.size);
    x.u64(m.csize);
    const bool patched =
        seek_to(file_, m.offset + method_at) && fwrite(mt.b.data(), 1, 2, file_) == 2 &&
        seek_to(file_, m.offset + crc_at) && fwrite(p.b.data(), 1, 12, file_) == 12 &&
        (!sizes64 || (seek_to(file_, m.offset + extra_at) && fwrite(x.b.data(), 1, 16, file_) == 16)) &&
        seek_to(file_, at_);
    if (!patched)
        return fail("the archive cannot be written (is the disk full?)");
    members_.push_back(m);
    return true;
}

bool Writer::close()
{
    if (!file_)
        return !failed_;

    const uint64_t cd_offset = at_;
    for (const Member& m : members_)
    {
        const bool size64   = zip64_ || m.size >= kMax32;
        const bool csize64  = zip64_ || m.csize >= kMax32;
        const bool offset64 = zip64_ || m.offset >= kMax32;
        const uint16_t extra = (uint16_t)((size64 ? 8 : 0) + (csize64 ? 8 : 0) + (offset64 ? 8 : 0));
        const bool any64    = extra > 0;

        Out c;
        c.u32(kCentralSig);
        c.u16(any64 ? 45 : 20);   // made by: MS-DOS, this version
        c.u16(any64 ? 45 : 20);   // needed to extract
        c.u16(m.flags);
        c.u16(m.method);
        c.u16(m.dos_time);
        c.u16(m.dos_date);
        c.u32(m.crc);
        c.u32(csize64 ? kMax32 : (uint32_t)m.csize);
        c.u32(size64 ? kMax32 : (uint32_t)m.size);
        c.u16((uint32_t)m.name.size());
        c.u16(any64 ? extra + 4u : 0u);
        c.u16(0);                  // comment
        c.u16(0);                  // disk
        c.u16(0);                  // internal attributes
        c.u32(m.dir ? 0x10u : 0u); // external: MS-DOS directory bit
        c.u32(offset64 ? kMax32 : (uint32_t)m.offset);
        c.bytes(m.name.data(), m.name.size());
        if (any64)
        {
            // Only the fields that overflowed, in this order.
            c.u16(0x0001);
            c.u16(extra);
            if (size64)   c.u64(m.size);
            if (csize64)  c.u64(m.csize);
            if (offset64) c.u64(m.offset);
        }
        if (!write(c.b.data(), c.b.size()))
            break;
    }
    const uint64_t cd_size = at_ - cd_offset;
    const uint64_t count   = members_.size();
    const bool     end64   = zip64_ || count >= kMax16 || cd_offset >= kMax32 || cd_size >= kMax32;

    Out e;
    if (end64)
    {
        const uint64_t end64_at = at_;
        e.u32(kEnd64Sig);
        e.u64(44);        // the size of what follows this field
        e.u16(45);
        e.u16(45);
        e.u32(0);
        e.u32(0);
        e.u64(count);
        e.u64(count);
        e.u64(cd_size);
        e.u64(cd_offset);
        e.u32(kLocatorSig);
        e.u32(0);
        e.u64(end64_at);
        e.u32(1);
    }
    e.u32(kEndSig);
    e.u16(0);
    e.u16(0);
    e.u16(end64 ? kMax16 : (uint32_t)count);
    e.u16(end64 ? kMax16 : (uint32_t)count);
    e.u32(end64 ? kMax32 : (uint32_t)cd_size);
    e.u32(end64 ? kMax32 : (uint32_t)cd_offset);
    e.u16(0);          // comment
    if (!failed_)
        write(e.b.data(), e.b.size());

    if (fclose(file_) != 0)
        fail("the archive cannot be written (is the disk full?)");
    file_ = nullptr;
    return !failed_;
}

} // namespace zip
} // namespace dil
