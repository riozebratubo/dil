// dil::zip. See dil_zip.h.
//
// A zip file is read from the back. The end-of-central-directory record is the
// last thing in it (before a comment of up to 64 KB), and it says where the
// central directory is: one record per member with its name, sizes, CRC-32 and
// where its local header lies. ZIP64 archives put the numbers that overflowed
// 32 bits in a second record and in an "extra field" per member.
//
// The local header before each member's data repeats some of that and adds a
// name and an extra field of its own, so the data is at local header + 30 +
// both lengths -- the central directory's copies of those lengths are not to be
// trusted for it.

#define _FILE_OFFSET_BITS 64

#include "dil/zip/dil_zip.h"

#include "dil/runtime/dil_inflate.h"

#include <string.h>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace dil {
namespace zip {

namespace {

inline uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
inline uint32_t le32(const uint8_t* p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
inline uint64_t le64(const uint8_t* p) { return (uint64_t)le32(p) | ((uint64_t)le32(p + 4) << 32); }

constexpr uint32_t kSigEocd       = 0x06054b50u;
constexpr uint32_t kSigEocd64     = 0x06064b50u;
constexpr uint32_t kSigLocator64  = 0x07064b50u;
constexpr uint32_t kSigCentral    = 0x02014b50u;
constexpr uint32_t kSigLocal      = 0x04034b50u;

constexpr size_t kMaxEntries = 1u << 20;

// Slicing by 8: t[0] is the usual byte table, and t[k][i] is byte i's CRC
// followed by k zero bytes, so eight bytes are folded in with eight
// independent lookups rather than eight dependent ones.
struct CrcTable
{
    uint32_t t[8][256];
    constexpr CrcTable() : t()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t c = i;
            for (int k = 0; k < 8; ++k)
                c = (c & 1u) ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            t[0][i] = c;
        }
        for (uint32_t i = 0; i < 256; ++i)
            for (int k = 1; k < 8; ++k)
                t[k][i] = t[0][t[k - 1][i] & 0xFFu] ^ (t[k - 1][i] >> 8);
    }
};
constexpr CrcTable kCrc{};

FILE* open_utf8(const char* path)
{
#if defined(_WIN32)
    const int n = MultiByteToWideChar(CP_UTF8, 0, path, -1, nullptr, 0);
    if (n <= 0)
        return nullptr;
    std::vector<wchar_t> w((size_t)n);
    MultiByteToWideChar(CP_UTF8, 0, path, -1, w.data(), n);
    return _wfopen(w.data(), L"rb");
#else
    return fopen(path, "rb");
#endif
}

int seek64(FILE* f, uint64_t offset, int whence)
{
#if defined(_WIN32)
    return _fseeki64(f, (long long)offset, whence);
#else
    return fseeko(f, (off_t)offset, whence);
#endif
}

int64_t tell64(FILE* f)
{
#if defined(_WIN32)
    return (int64_t)_ftelli64(f);
#else
    return (int64_t)ftello(f);
#endif
}

} // namespace

uint32_t crc32(const uint8_t* data, size_t size, uint32_t seed)
{
    uint32_t c = ~seed;
    size_t   i = 0;
    for (; i + 8 <= size; i += 8)
    {
        const uint8_t* p  = data + i;
        const uint32_t lo = c ^ le32(p);
        const uint32_t hi = le32(p + 4);
        c = kCrc.t[7][lo & 0xFFu] ^ kCrc.t[6][(lo >> 8) & 0xFFu] ^ kCrc.t[5][(lo >> 16) & 0xFFu] ^
            kCrc.t[4][lo >> 24] ^ kCrc.t[3][hi & 0xFFu] ^ kCrc.t[2][(hi >> 8) & 0xFFu] ^
            kCrc.t[1][(hi >> 16) & 0xFFu] ^ kCrc.t[0][hi >> 24];
    }
    for (; i < size; ++i)
        c = kCrc.t[0][(c ^ data[i]) & 0xFFu] ^ (c >> 8);
    return ~c;
}

int64_t dos_to_unix(uint16_t dos_date, uint16_t dos_time)
{
    int year = 1980 + (dos_date >> 9);
    int mon  = (dos_date >> 5) & 15;
    int day  = dos_date & 31;
    if (mon < 1 || mon > 12)
        mon = 1;
    if (day < 1)
        day = 1;
    const int hour = dos_time >> 11;
    const int min  = (dos_time >> 5) & 63;
    const int sec  = (dos_time & 31) * 2;

    // Days since 1970-01-01 (Howard Hinnant's days_from_civil).
    const int      y   = year - (mon <= 2 ? 1 : 0);
    const int      era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = (unsigned)(y - era * 400);
    const unsigned doy = (unsigned)((153 * (mon + (mon > 2 ? -3 : 9)) + 2) / 5 + day - 1);
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    const int64_t  days = (int64_t)era * 146097 + (int64_t)doe - 719468;
    return days * 86400 + hour * 3600 + min * 60 + sec;
}

//-----------------------------------------------------------------------------
// Opening
//-----------------------------------------------------------------------------

void Archive::take(Archive& o)
{
    mem_     = o.mem_;
    file_    = o.file_;
    length_  = o.length_;
    base_    = o.base_;
    open_    = o.open_;
    error_   = std::move(o.error_);
    entries_ = std::move(o.entries_);
    index_   = std::move(o.index_);
    indexed_ = o.indexed_;
    o.mem_   = nullptr;
    o.file_  = nullptr;
    o.open_  = false;
    o.entries_.clear();
    o.index_.clear();
    o.indexed_ = false;
}

void Archive::close()
{
    if (file_)
        fclose(file_);
    file_    = nullptr;
    mem_     = nullptr;
    length_  = 0;
    base_    = 0;
    open_    = false;
    indexed_ = false;
    entries_.clear();
    index_.clear();
}

bool Archive::open(const char* path)
{
    close();
    error_.clear();
    if (!path || !*path)
        return fail("there is no file name");

    FILE* f = open_utf8(path);
    if (!f)
        return fail("the file cannot be opened");
    if (seek64(f, 0, SEEK_END) != 0)
    {
        fclose(f);
        return fail("the file cannot be read");
    }
    const int64_t size = tell64(f);
    if (size < 0)
    {
        fclose(f);
        return fail("the file cannot be read");
    }
    file_   = f;
    length_ = (uint64_t)size;
    if (!read_directory())
    {
        const std::string why = error_;
        close();
        error_ = why;
        return false;
    }
    open_ = true;
    return true;
}

bool Archive::open_memory(const uint8_t* data, size_t size)
{
    close();
    error_.clear();
    if (!data)
        return fail("there are no bytes");
    mem_    = data;
    length_ = size;
    if (!read_directory())
    {
        const std::string why = error_;
        close();
        error_ = why;
        return false;
    }
    open_ = true;
    return true;
}

bool Archive::read_at(uint64_t offset, void* dst, size_t n)
{
    if (offset > length_ || (uint64_t)n > length_ - offset)
        return false;
    if (mem_)
    {
        memcpy(dst, mem_ + offset, n);
        return true;
    }
    if (!file_ || seek64(file_, offset, SEEK_SET) != 0)
        return false;
    return n == 0 || fread(dst, 1, n, file_) == n;
}

bool Archive::read_directory()
{
    entries_.clear();
    if (length_ < 22)
        return fail("it is too small to be a zip archive");

    // The end record is in the last 22 + 65535 bytes.
    const size_t tail_size = (size_t)(length_ < 22u + 65535u ? length_ : 22u + 65535u);
    std::vector<uint8_t> tail(tail_size);
    if (!read_at(length_ - tail_size, tail.data(), tail_size))
        return fail("it cannot be read");

    int64_t at = -1;
    for (int64_t i = (int64_t)tail_size - 22; i >= 0; --i)
    {
        if (le32(&tail[(size_t)i]) != kSigEocd)
            continue;
        if ((size_t)i + 22 + le16(&tail[(size_t)i + 20]) <= tail_size)
        {
            at = i;
            break;
        }
    }
    if (at < 0)
        return fail("it is not a zip archive (no end-of-directory record)");

    const uint8_t*  e        = &tail[(size_t)at];
    const uint64_t  eocd_pos = length_ - tail_size + (uint64_t)at;
    uint64_t total   = le16(e + 10);
    uint64_t cd_size = le32(e + 12);
    uint64_t cd_off  = le32(e + 16);
    uint64_t end_of_cd = eocd_pos;    // where the directory stops, for a prefix

    if (le16(e + 4) != 0 || le16(e + 6) != 0)
        return fail("it is one part of a split archive, which DIL does not read");

    if (total == 0xFFFFu || cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu)
    {
        uint8_t    loc[20];
        const bool has_locator = eocd_pos >= 20 && read_at(eocd_pos - 20, loc, 20) && le32(loc) == kSigLocator64;
        if (has_locator)
        {
            uint64_t z64 = le64(loc + 8);
            uint8_t  rec[56];
            if (!read_at(z64, rec, 56) || le32(rec) != kSigEocd64)
            {
                // A stub before the archive moves it: the locator's offset is
                // from the archive's start. The record normally sits right
                // before the locator.
                z64 = eocd_pos >= 76 ? eocd_pos - 76 : 0;
                if (eocd_pos < 76 || !read_at(z64, rec, 56) || le32(rec) != kSigEocd64)
                    return fail("its directory is damaged (a ZIP64 record is missing)");
            }
            total     = le64(rec + 32);
            cd_size   = le64(rec + 40);
            cd_off    = le64(rec + 48);
            end_of_cd = z64;
        }
        else if (cd_size == 0xFFFFFFFFu || cd_off == 0xFFFFFFFFu)
            return fail("its directory is damaged (a ZIP64 record is missing)");
        // else: exactly 65535 members, which the classic record holds, and which
        // Python's zipfile and others write without a ZIP64 record. Only a size or
        // an offset of 0xFFFFFFFF has nowhere else to be.
    }

    if (cd_size > length_ || total > kMaxEntries || total > cd_size / 46u + 1u)
        return fail("its directory is damaged (the sizes do not add up)");

    // Something before the archive -- a self-extractor's stub -- shifts every
    // offset in it by the same amount, which is how far the directory is from
    // where it says it is.
    base_ = 0;
    if (end_of_cd >= cd_size && end_of_cd - cd_size > cd_off)
        base_ = end_of_cd - cd_size - cd_off;

    std::vector<uint8_t> cd((size_t)cd_size);
    if (!read_at(base_ + cd_off, cd.data(), cd.size()))
        return fail("its directory runs past the end of the file");

    entries_.reserve((size_t)total);
    size_t pos = 0;
    while (pos + 46 <= cd.size() && le32(&cd[pos]) == kSigCentral)
    {
        const uint8_t* h = &cd[pos];
        const size_t nlen = le16(h + 28), elen = le16(h + 30), clen = le16(h + 32);
        if (pos + 46 + nlen + elen + clen > cd.size())
            return fail("its directory is damaged (an entry runs past its end)");

        Entry en;
        const uint16_t flags = le16(h + 8);
        en.method          = le16(h + 10);
        en.dos_time        = le16(h + 12);
        en.dos_date        = le16(h + 14);
        en.crc32           = le32(h + 16);
        en.compressed_size = le32(h + 20);
        en.size            = le32(h + 24);
        en.offset          = le32(h + 42);
        en.encrypted       = (flags & 0x0001u) != 0 || (flags & 0x0040u) != 0;
        en.name.assign((const char*)h + 46, nlen);

        // The extra field: ZIP64 numbers for whatever overflowed, and the
        // Info-ZIP record that carries the name in UTF-8 when the archive's own
        // is in some other encoding.
        const uint8_t* x   = h + 46 + nlen;
        const uint8_t* xe  = x + elen;
        while (x + 4 <= xe)
        {
            const uint16_t id = le16(x);
            const size_t   sz = le16(x + 2);
            const uint8_t* d  = x + 4;
            if (d + sz > xe)
                break;
            if (id == 0x0001)
            {
                size_t k = 0;
                if (le32(h + 24) == 0xFFFFFFFFu && k + 8 <= sz) { en.size = le64(d + k); k += 8; }
                if (le32(h + 20) == 0xFFFFFFFFu && k + 8 <= sz) { en.compressed_size = le64(d + k); k += 8; }
                if (le32(h + 42) == 0xFFFFFFFFu && k + 8 <= sz) { en.offset = le64(d + k); k += 8; }
            }
            else if (id == 0x7075 && sz > 5 && d[0] == 1 &&
                     le32(d + 1) == crc32((const uint8_t*)en.name.data(), en.name.size()))
            {
                en.name.assign((const char*)d + 5, sz - 5);
            }
            x = d + sz;
        }

        en.offset += base_;
        en.is_dir  = !en.name.empty() && en.name.back() == '/';
        entries_.push_back(std::move(en));
        pos += 46 + nlen + elen + clen;

        if (entries_.size() > kMaxEntries)
            return fail("it has more members than DIL will open");
    }

    if (pos != cd.size() && entries_.size() < total)
        return fail("its directory is damaged (it stops before its last entry)");
    return true;
}

//-----------------------------------------------------------------------------
// Reading
//-----------------------------------------------------------------------------

int Archive::find(const std::string& name) const
{
    if (!indexed_)
    {
        index_.clear();
        index_.reserve(entries_.size());
        for (size_t i = 0; i < entries_.size(); ++i)
            index_.emplace(entries_[i].name, (int)i);   // the first of a duplicated name stays
        indexed_ = true;
    }
    const auto it = index_.find(name);
    return it == index_.end() ? -1 : it->second;
}

bool Archive::read(const std::string& name, std::vector<uint8_t>& out, uint64_t max_size)
{
    out.clear();
    const int i = find(name);
    if (i < 0)
    {
        error_ = "there is no member called " + name;
        return false;
    }
    return read((size_t)i, out, max_size);
}

bool Archive::read(size_t index, std::vector<uint8_t>& out, uint64_t max_size)
{
    out.clear();
    if (!open_)
        return fail("the archive is not open");
    if (index >= entries_.size())
        return fail("there is no such member");

    const Entry& e = entries_[index];
    if (e.encrypted)
        return fail("the member is encrypted, which DIL does not read");
    if (e.method != 0 && e.method != 8)
    {
        error_ = "the member is compressed with method " + std::to_string(e.method) +
                 ", which DIL does not read (only stored and deflate)";
        return false;
    }
    if (max_size && e.size > max_size)
        return fail("the member is larger than the limit given");
    if (e.size > (uint64_t)SIZE_MAX / 2)
        return fail("the member is too large for memory");
    if (e.size == 0)
    {
        if (e.crc32 != 0)
            return fail("the member's checksum does not match its data");
        return true;
    }

    uint8_t lh[30];
    if (!read_at(e.offset, lh, 30) || le32(lh) != kSigLocal)
        return fail("the member's header is damaged");
    const uint64_t data_at = e.offset + 30 + le16(lh + 26) + le16(lh + 28);
    if (data_at > length_ || e.compressed_size > length_ - data_at)
        return fail("the member runs past the end of the file");

    if (e.method == 0)
    {
        if (e.compressed_size != e.size)
            return fail("a stored member whose two sizes differ");
        out.resize((size_t)e.size);
        if (!read_at(data_at, out.data(), out.size()))
        {
            out.clear();
            return fail("the member cannot be read");
        }
    }
    else
    {
        const uint8_t*       src = nullptr;
        std::vector<uint8_t> packed;
        if (mem_)
        {
            src = mem_ + data_at;
        }
        else
        {
            packed.resize((size_t)e.compressed_size);
            if (!read_at(data_at, packed.data(), packed.size()))
                return fail("the member cannot be read");
            src = packed.data();
        }
        if (!inflate(src, (size_t)e.compressed_size, out, (size_t)e.size, (size_t)e.size))
        {
            out.clear();
            return fail("the member's data is damaged");
        }
        if (out.size() != e.size)
        {
            out.clear();
            return fail("the member inflates to a different size than the directory says");
        }
    }

    if (crc32(out.data(), out.size()) != e.crc32)
    {
        out.clear();
        return fail("the member's checksum does not match its data");
    }
    return true;
}

} // namespace zip
} // namespace dil
