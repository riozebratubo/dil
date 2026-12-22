// Bodies: what goes up. Forms, multipart, and the two Authorization headers.
//
// Its own translation unit, so an app that only ever posts JSON links no
// multipart assembler and no base64 it did not ask for.
//
// The multipart body is assembled as a list of segments rather than a string:
// the part headers are held in memory, a file part is read from disk while the
// request is being sent, and the total is still known exactly, so the server
// gets a Content-Length and a progress bar gets a total. A body may therefore
// be far larger than the heap.

#include "dil/net/dil_net.h"

#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <atomic>
#include <memory>

namespace dil {
namespace net {

//-----------------------------------------------------------------------------
// Authorization
//-----------------------------------------------------------------------------

std::string basic_auth(const std::string& user, const std::string& password)
{
    return "Basic " + base64_encode(user + ":" + password);
}

std::string bearer_auth(const std::string& token) { return "Bearer " + token; }

Request& Request::basic(const std::string& user, const std::string& password)
{
    headers.set("Authorization", basic_auth(user, password));
    return *this;
}

Request& Request::bearer(const std::string& token)
{
    headers.set("Authorization", bearer_auth(token));
    return *this;
}

//-----------------------------------------------------------------------------
// application/x-www-form-urlencoded
//-----------------------------------------------------------------------------

Request& Request::form(const Fields& fields)
{
    return content(query_string(fields), "application/x-www-form-urlencoded");
}

//-----------------------------------------------------------------------------
// multipart/form-data
//-----------------------------------------------------------------------------

namespace {

// Unique enough: a counter, and the address of a static, which differ between
// two processes and between two bodies in one.
std::string make_boundary()
{
    static std::atomic<unsigned> counter{ 0 };
    const unsigned               n = counter.fetch_add(1, std::memory_order_relaxed);
    char                         buf[64];
    snprintf(buf, sizeof buf, "----dil%08x%08x", (unsigned)(uintptr_t)&counter ^ 0x5bd1e995u, n);
    return buf;
}

// A filename inside a header value. Quotes and the characters that would end
// the line are the ones that matter; the rest is left as the app wrote it,
// since a name is meant to arrive looking like itself.
std::string quoted(const std::string& s)
{
    std::string out;
    out.reserve(s.size() + 2);
    for (char c : s)
    {
        if (c == '"' || c == '\\')
            out += '\\';
        if (c == '\r' || c == '\n')
            continue;
        out += c;
    }
    return out;
}

// What a file most likely is, from its name. Enough of a table to cover what
// an app uploads; anything else is bytes, which is what the default says.
std::string type_from_path(const std::string& path)
{
    const size_t dot = path.rfind('.');
    if (dot == std::string::npos)
        return "application/octet-stream";
    std::string ext = path.substr(dot + 1);
    for (char& c : ext)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');

    if (ext == "png") return "image/png";
    if (ext == "jpg" || ext == "jpeg") return "image/jpeg";
    if (ext == "gif") return "image/gif";
    if (ext == "webp") return "image/webp";
    if (ext == "svg") return "image/svg+xml";
    if (ext == "txt" || ext == "log") return "text/plain; charset=utf-8";
    if (ext == "csv") return "text/csv; charset=utf-8";
    if (ext == "html" || ext == "htm") return "text/html; charset=utf-8";
    if (ext == "json") return "application/json";
    if (ext == "xml") return "application/xml";
    if (ext == "pdf") return "application/pdf";
    if (ext == "zip") return "application/zip";
    if (ext == "mp3") return "audio/mpeg";
    if (ext == "mp4") return "video/mp4";
    return "application/octet-stream";
}

int64_t size_of(const std::string& path)
{
    // 64 bits: ftell()'s long is 32 on Windows and on a 32-bit phone.
    FILE* f = detail::open_file(path, "rb");
    if (!f)
        return -1;
#ifdef _WIN32
    struct _stat64 st;
    const int64_t n = _fstat64(_fileno(f), &st) == 0 ? (int64_t)st.st_size : -1;
#else
    struct stat st;
    const int64_t n = fstat(fileno(f), &st) == 0 ? (int64_t)st.st_size : -1;
#endif
    fclose(f);
    return n;
}

// One piece of the body: bytes already in hand, or a file to read as it goes.
struct Segment
{
    std::string bytes;   // when path is empty
    std::string path;
    int64_t     length = -1;   // a file's size when the body was made; -1 unknown
};

// The cursor a BodySource keeps. Shared, because the source is copied into the
// Request and may be copied again with it. The segments are shared too, and
// never changed: each send gets a cursor of its own over them (body_open).
struct Cursor
{
    explicit Cursor(std::shared_ptr<const std::vector<Segment>> s) : held(std::move(s)), segments(*held) {}

    std::shared_ptr<const std::vector<Segment>> held;
    const std::vector<Segment>&                 segments;
    size_t               at     = 0;   // which segment
    size_t               offset = 0;   // how far into a bytes segment
    FILE*                file   = nullptr;
    int64_t              read   = 0;   // of the open file, so far

    ~Cursor()
    {
        if (file)
            fclose(file);
    }

    size_t pull(uint8_t* buf, size_t cap)
    {
        while (at < segments.size())
        {
            const Segment& s = segments[at];

            if (s.path.empty())
            {
                const size_t left = s.bytes.size() - offset;
                if (left == 0)
                {
                    ++at;
                    offset = 0;
                    continue;
                }
                const size_t n = left < cap ? left : cap;
                memcpy(buf, s.bytes.data() + offset, n);
                offset += n;
                return n;
            }

            if (!file)
            {
                // A file that is not there fails the request: skipped, the
                // part went out empty and the upload "worked" (a body of
                // unknown length goes chunked, so no length gave it away).
                file = detail::open_file(s.path, "rb");
                if (!file)
                    return kBodyFailed;
                read = 0;
            }
            const size_t n = fread(buf, 1, cap, file);
            if (n == 0)
            {
                const bool bad = ferror(file) != 0 || (s.length >= 0 && read != s.length);
                fclose(file);
                file = nullptr;
                if (bad)
                    return kBodyFailed;   // shorter than the length promised: it changed
                ++at;
                continue;
            }
            read += (int64_t)n;
            if (s.length >= 0 && read > s.length)
                return kBodyFailed;       // longer than the length promised
            return n;
        }
        return 0;
    }
};

} // namespace

// The guess above, named: a .req's `param post file` and `body file` want the
// same answer Multipart::file() gives, and there is no reason for two tables.
std::string content_type_for_path(const std::string& path) { return type_from_path(path); }

Multipart::Multipart()
    : boundary_(make_boundary())
{
}

Multipart::Multipart(std::string boundary)
    : boundary_(std::move(boundary))
{
    if (boundary_.empty())
        boundary_ = make_boundary();
}

Multipart& Multipart::field(const std::string& name, const std::string& value)
{
    Part p;
    p.name = name;
    p.data = value;
    parts_.push_back(std::move(p));
    return *this;
}

Multipart& Multipart::bytes(const std::string& name, const std::string& filename, std::string data,
                            const std::string& content_type)
{
    Part p;
    p.name         = name;
    p.filename     = filename;
    p.data         = std::move(data);
    p.content_type = content_type;
    parts_.push_back(std::move(p));
    return *this;
}

Multipart& Multipart::file(const std::string& name, const std::string& path,
                           const std::string& content_type)
{
    Part p;
    p.name    = name;
    p.path    = path;
    p.is_file = true;

    // The name the other end sees is the file's, not the whole path.
    size_t cut = path.find_last_of("/\\");
    p.filename = cut == std::string::npos ? path : path.substr(cut + 1);

    p.content_type = content_type.empty() ? type_from_path(path) : content_type;
    parts_.push_back(std::move(p));
    return *this;
}

std::string Multipart::content_type() const
{
    return "multipart/form-data; boundary=" + boundary_;
}

std::string Multipart::header_for(const Part& p) const
{
    std::string out = "--" + boundary_ + "\r\n";
    out += "Content-Disposition: form-data; name=\"" + quoted(p.name) + "\"";
    if (!p.filename.empty())
        out += "; filename=\"" + quoted(p.filename) + "\"";
    out += "\r\n";
    if (!p.content_type.empty())
        out += "Content-Type: " + p.content_type + "\r\n";
    out += "\r\n";
    return out;
}

int64_t Multipart::length() const
{
    int64_t total = 0;
    for (const Part& p : parts_)
    {
        total += (int64_t)header_for(p).size();
        if (p.is_file)
        {
            const int64_t n = size_of(p.path);
            if (n < 0)
                return -1;
            total += n;
        }
        else
        {
            total += (int64_t)p.data.size();
        }
        total += 2;   // the CRLF that ends a part
    }
    total += (int64_t)(boundary_.size() + 6);   // "--" boundary "--\r\n"
    return total;
}

void Multipart::apply(Request& r) const
{
    auto segments = std::make_shared<std::vector<Segment>>();

    for (const Part& p : parts_)
    {
        Segment head;
        head.bytes = header_for(p);
        segments->push_back(std::move(head));

        Segment body;
        if (p.is_file)
        {
            body.path   = p.path;
            body.length = size_of(p.path);
        }
        else
            body.bytes = p.data;
        segments->push_back(std::move(body));

        Segment crlf;
        crlf.bytes = "\r\n";
        segments->push_back(std::move(crlf));
    }

    Segment end;
    end.bytes = "--" + boundary_ + "--\r\n";
    segments->push_back(std::move(end));

    r.headers.set("Content-Type", content_type());
    r.body.clear();
    r.upload_from.clear();
    r.body_length = length();
    std::shared_ptr<const std::vector<Segment>> held = segments;
    auto open = [held]() -> BodySource {
        auto cursor = std::make_shared<Cursor>(held);
        return [cursor](uint8_t* buf, size_t cap) { return cursor->pull(buf, cap); };
    };
    // body_source for whoever reads it directly; DIL's own sends take a fresh
    // one from body_open each time, so sending this Request again (or a retry,
    // or a 307) sends the whole body again.
    r.body_source = open();
    r.body_open   = open;
}

} // namespace net
} // namespace dil
