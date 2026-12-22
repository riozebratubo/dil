// dil::media on a desktop (Windows, Linux, macOS) and in the preview: the
// library is a folder of pictures. See dil_media.h.
//
// Every folder under the root that holds a photo or a video is an album, named
// by its path relative to the root with a trailing "/" ("Camera/",
// "Trips/2026/") as MediaStore names its buckets. An item's id is a hash of
// its relative path, so it is stable while the file keeps its place; a move
// gives it a new one. The trash is "<root>/.dil-trash/", the trashed file
// keeping its relative path under it. Folders whose names start with "." are
// not looked into.
//
// Pictures are decoded as an Image's are (decode_image_bytes: PNG, JPEG, a GIF's
// first frame, and WebP, AVIF and HEIC when the app has them) and shrunk to the
// size asked; EXIF orientation is not applied and videos have no thumbnail.
// That is enough for a gallery to run and be tested here.

#include "dil/media/dil_media.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_screen.h"

#include <sys/stat.h>
#include <sys/types.h>

#include <algorithm>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <map>
#include <mutex>
#include <set>
#include <system_error>
#include <tuple>

namespace fs = std::filesystem;

namespace dil {
namespace media {

namespace {

const char* const kTrash = ".dil-trash";

std::mutex  g_lock;
std::string g_root;            // as set, or "" for the default
int64_t     g_generation  = 0;

// What each item looked like at the last look, and the generation it took
// then: a desktop has no change log, so one is made up as MediaStore keeps
// it -- the counter steps when anything differs, and what is new or changed
// takes the new number.
struct Seen
{
    uint64_t fingerprint = 0;
    int64_t  generation  = 0;
};
std::map<std::pair<bool, int64_t>, Seen> g_seen;   // (trashed, id)

// What the last scan of each half found, by (trashed, kind, id): an image
// provider's call -- one per thumbnail of a grid -- looks here first instead
// of walking the whole tree again, which made a grid of N pictures N walks.
std::map<std::tuple<bool, int, int64_t>, Item> g_index;

fs::path to_path(const std::string& utf8)
{
#if defined(__cpp_char8_t)
    return fs::path(std::u8string(utf8.begin(), utf8.end()));
#else
    return fs::u8path(utf8);
#endif
}

std::string from_path(const fs::path& p)
{
#if defined(__cpp_char8_t)
    const std::u8string s = p.generic_u8string();
    return std::string(s.begin(), s.end());
#else
    return p.generic_u8string();
#endif
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

// The kind and MIME type from the name; false for what is not a photo or video.
bool kind_of(const std::string& name, Kind& kind, std::string& mime)
{
    const size_t dot = name.rfind('.');
    if (dot == std::string::npos)
        return false;
    static const struct
    {
        const char* ext;
        Kind        kind;
        const char* mime;
    } kTypes[] = {
        { "jpg", Kind::Image, "image/jpeg" },  { "jpeg", Kind::Image, "image/jpeg" },
        { "png", Kind::Image, "image/png" },   { "gif", Kind::Image, "image/gif" },
        { "webp", Kind::Image, "image/webp" }, { "heic", Kind::Image, "image/heic" },
        { "heif", Kind::Image, "image/heif" }, { "avif", Kind::Image, "image/avif" },
        { "dng", Kind::Image, "image/x-adobe-dng" },
        { "mp4", Kind::Video, "video/mp4" },   { "mov", Kind::Video, "video/quicktime" },
        { "mkv", Kind::Video, "video/x-matroska" }, { "webm", Kind::Video, "video/webm" },
        { "3gp", Kind::Video, "video/3gpp" },  { "avi", Kind::Video, "video/x-msvideo" },
    };
    const std::string ext = lower(name.substr(dot + 1));
    for (const auto& t : kTypes)
        if (ext == t.ext)
        {
            kind = t.kind;
            mime = t.mime;
            return true;
        }
    return false;
}

std::string env(const char* name)
{
    const char* v = std::getenv(name);
    return v ? v : "";
}

std::string root_dir()
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_root.empty())
            return g_root;
    }
    std::string r = env("DIL_MEDIA_ROOT");
    if (r.empty())
    {
#ifdef _WIN32
        const std::string home = env("USERPROFILE");
#else
        const std::string home = env("HOME");
#endif
        if (!home.empty())
            r = home + "/Pictures";
    }
    for (char& c : r)
        if (c == '\\')
            c = '/';
    while (r.size() > 1 && r.back() == '/')
        r.pop_back();
    return r;
}

// FNV-1a over the relative path, kept positive and clear of 0.
int64_t id_of(const std::string& rel)
{
    uint64_t h = 1469598103934665603ull;
    for (unsigned char c : rel)
    {
        h ^= c;
        h *= 1099511628211ull;
    }
    h &= 0x3fffffffffffffffull;
    return h ? (int64_t)h : 1;
}

bool stat_file(const fs::path& p, int64_t& size, int64_t& mtime_ms)
{
#ifdef _WIN32
    struct _stat64 st;
    if (_wstat64(p.c_str(), &st) != 0)
        return false;
#else
    struct stat st;
    if (::stat(p.c_str(), &st) != 0)
        return false;
#endif
    size     = (int64_t)st.st_size;
    mtime_ms = (int64_t)st.st_mtime * 1000;
    return true;
}

// Every photo and video under `base` (the root, or the trash), with folders
// relative to it.
void scan(const fs::path& base, bool trashed, std::vector<Item>& out)
{
    std::error_code ec;
    if (!fs::is_directory(base, ec))
        return;
    fs::recursive_directory_iterator it(base, fs::directory_options::skip_permission_denied, ec), end;
    for (; !ec && it != end; it.increment(ec))
    {
        const fs::path&   p    = it->path();
        const std::string name = from_path(p.filename());
        // Each entry's own error: `ec` drives the walk, and a dangling symlink's
        // status() sets ENOENT (libstdc++), which ended the walk there and
        // dropped every picture after it (review 2026-11-21 B1).
        std::error_code entry_ec;
        if (!name.empty() && name[0] == '.')
        {
            if (it->is_directory(entry_ec))
                it.disable_recursion_pending();
            continue;
        }
        if (!it->is_regular_file(entry_ec))
            continue;
        Item        item;
        std::string mime;
        if (!kind_of(name, item.kind, mime))
            continue;
        const std::string rel_dir = from_path(p.parent_path().lexically_relative(base));
        item.name    = name;
        // The top level is "/", as MediaStore names it: "" in a Query means every folder.
        item.folder  = (rel_dir.empty() || rel_dir == ".") ? std::string("/") : rel_dir + "/";
        item.path    = from_path(p);
        item.mime    = mime;
        item.trashed = trashed;
        item.id      = id_of(item.folder == "/" ? item.name : item.folder + item.name);
        if (!stat_file(p, item.size, item.modified_ms))
            continue;
        item.taken_ms = item.modified_ms;   // a trashed one's expires_ms: all_items()
        out.push_back(std::move(item));
    }
}

void stamp(std::vector<Item>& v, bool trashed)
{
    std::lock_guard<std::mutex> hold(g_lock);
    const int64_t               next    = g_generation + 1;
    bool                        changed = false;
    std::set<int64_t>           here;
    for (Item& it : v)
    {
        uint64_t h = 1469598103934665603ull;
        for (uint64_t part : { (uint64_t)it.size, (uint64_t)it.modified_ms, (uint64_t)std::hash<std::string>()(it.path) })
        {
            h ^= part;
            h *= 1099511628211ull;
        }
        Seen& seen = g_seen[{ trashed, it.id }];
        if (seen.generation == 0 || seen.fingerprint != h)
        {
            seen.fingerprint = h;
            seen.generation  = next;
            changed          = true;
        }
        it.generation = seen.generation;
        here.insert(it.id);
    }
    for (auto it = g_seen.begin(); it != g_seen.end();)
    {
        if (it->first.first == trashed && !here.count(it->first.second))
        {
            it      = g_seen.erase(it);
            changed = true;
        }
        else
            ++it;
    }
    if (changed)
        g_generation = next;

    for (auto it = g_index.begin(); it != g_index.end();)
        if (std::get<0>(it->first) == trashed)
            it = g_index.erase(it);
        else
            ++it;
    for (const Item& it : v)
        g_index[std::make_tuple(trashed, (int)it.kind, it.id)] = it;
}

// When each trashed file went into the trash, by its path relative to it:
// "<rel> TAB <unix ms>" lines in <trash>/.trashed (a dot name: never scanned).
// A rename keeps a file's modified time, so a year-old photo trashed today
// read as one whose 30 days had run out long ago.
const int64_t kTrashKeepMs = 30LL * 24 * 3600 * 1000;

std::string trash_times_file(const std::string& root) { return root + "/" + kTrash + "/.trashed"; }

std::map<std::string, int64_t> read_trash_times(const std::string& root)
{
    std::map<std::string, int64_t> out;
    FILE* f = nullptr;
#ifdef _WIN32
    f = _wfopen(to_path(trash_times_file(root)).c_str(), L"rb");
#else
    f = std::fopen(trash_times_file(root).c_str(), "rb");
#endif
    if (!f)
        return out;
    char line[4096];
    while (std::fgets(line, sizeof line, f))
    {
        std::string l = line;
        while (!l.empty() && (l.back() == '\n' || l.back() == '\r'))
            l.pop_back();
        const size_t tab = l.rfind('\t');
        if (tab != std::string::npos)
            out[l.substr(0, tab)] = std::strtoll(l.c_str() + tab + 1, nullptr, 10);
    }
    std::fclose(f);
    return out;
}

void write_trash_times(const std::string& root, const std::map<std::string, int64_t>& times)
{
    FILE* f = nullptr;
#ifdef _WIN32
    f = _wfopen(to_path(trash_times_file(root)).c_str(), L"wb");
#else
    f = std::fopen(trash_times_file(root).c_str(), "wb");
#endif
    if (!f)
        return;
    for (const auto& kv : times)
        std::fprintf(f, "%s\t%lld\n", kv.first.c_str(), (long long)kv.second);
    std::fclose(f);
}

// The last walk of each half, kept a moment: a grid paging through the library
// 50 at a time, or asking albums() and items() in one go, made every call walk
// and stat the whole tree again (review 2026-11-21 A1). Short enough that a
// file added by hand shows within the next look; what this file does itself
// (trash, move, remove, another root) drops it at once.
struct Walk
{
    bool                                  valid = false;
    std::string                           root;
    std::chrono::steady_clock::time_point at;
    std::vector<Item>                     items;
};
Walk                            g_walk[2];   // [trashed], under g_lock
constexpr std::chrono::milliseconds kWalkKeep{ 1500 };

void forget_walks()
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_walk[0].valid = g_walk[1].valid = false;
}

std::vector<Item> walk_items(bool trashed);

// `fresh`: walk now whatever is kept (generation(), and a lookup whose kept
// answer was out of date).
std::vector<Item> all_items(bool trashed, bool fresh = false)
{
    if (!fresh)
    {
        const std::string r = root_dir();
        std::lock_guard<std::mutex> hold(g_lock);
        const Walk& w = g_walk[trashed ? 1 : 0];
        if (w.valid && w.root == r && std::chrono::steady_clock::now() - w.at < kWalkKeep)
            return w.items;
    }
    std::vector<Item> v = walk_items(trashed);
    const std::string r = root_dir();
    std::lock_guard<std::mutex> hold(g_lock);
    Walk& w = g_walk[trashed ? 1 : 0];
    w.valid = true;
    w.root  = r;
    w.at    = std::chrono::steady_clock::now();
    w.items = v;
    return v;
}

std::vector<Item> walk_items(bool trashed)
{
    std::vector<Item> v;
    const std::string r = root_dir();
    if (r.empty())
        return v;
    scan(trashed ? to_path(r + "/" + kTrash) : to_path(r), trashed, v);
    if (trashed && !v.empty())
    {
        const std::map<std::string, int64_t> times = read_trash_times(r);
        for (Item& it : v)
        {
            const auto t = times.find(it.folder == "/" ? it.name : it.folder + it.name);
            it.expires_ms = (t != times.end() ? t->second : it.modified_ms) + kTrashKeepMs;
        }
    }
    stamp(v, trashed);
    return v;
}

bool newer(const Item& a, const Item& b)
{
    if (a.taken_ms != b.taken_ms)
        return a.taken_ms > b.taken_ms;
    return a.id > b.id;
}

bool read_file(const std::string& path, std::vector<uint8_t>& bytes)
{
    FILE* f = nullptr;
#ifdef _WIN32
    f = _wfopen(to_path(path).c_str(), L"rb");
#else
    f = std::fopen(path.c_str(), "rb");
#endif
    if (!f)
        return false;
    std::fseek(f, 0, SEEK_END);
    const long n = std::ftell(f);
    std::fseek(f, 0, SEEK_SET);
    bool ok = n > 0;
    if (ok)
    {
        bytes.resize((size_t)n);
        ok = std::fread(bytes.data(), 1, (size_t)n, f) == (size_t)n;
    }
    std::fclose(f);
    return ok;
}

// Box-shrinks `rgba` to fit `max_w` x `max_h` (0: unbounded), the aspect kept.
void fit(std::vector<uint8_t>& rgba, int& w, int& h, int max_w, int max_h)
{
    double s = 1.0;
    if (max_w > 0 && w > max_w)
        s = std::min(s, (double)max_w / w);
    if (max_h > 0 && h > max_h)
        s = std::min(s, (double)max_h / h);
    if (s >= 1.0)
        return;
    const int nw = std::max(1, (int)(w * s + 0.5));
    const int nh = std::max(1, (int)(h * s + 0.5));
    std::vector<uint8_t> out((size_t)nw * nh * 4);
    for (int y = 0; y < nh; ++y)
    {
        const int y0 = (int)((int64_t)y * h / nh), y1 = std::max(y0 + 1, (int)((int64_t)(y + 1) * h / nh));
        for (int x = 0; x < nw; ++x)
        {
            const int x0 = (int)((int64_t)x * w / nw), x1 = std::max(x0 + 1, (int)((int64_t)(x + 1) * w / nw));
            // 64-bit: a box of more than 2^24 pixels (a big photo shrunk to a
            // few pixels across) summed past what 32 bits hold. The colour is
            // weighted by alpha, as averaging premultiplied pixels comes to:
            // averaged straight, the clear pixels' colour (usually black) bled
            // into a transparent PNG's edges (review 2026-11-21 M2).
            uint64_t acc[3] = { 0, 0, 0 }, alpha = 0;
            for (int yy = y0; yy < y1; ++yy)
                for (int xx = x0; xx < x1; ++xx)
                {
                    const uint8_t* p = &rgba[((size_t)yy * w + xx) * 4];
                    for (int k = 0; k < 3; ++k)
                        acc[k] += (uint64_t)p[k] * p[3];
                    alpha += p[3];
                }
            const uint64_t n = (uint64_t)(y1 - y0) * (uint64_t)(x1 - x0);
            uint8_t*       o = &out[((size_t)y * nw + x) * 4];
            for (int k = 0; k < 3; ++k)
                o[k] = alpha > 0 ? (uint8_t)((acc[k] + alpha / 2) / alpha) : 0;
            o[3] = (uint8_t)((alpha + n / 2) / n);
        }
    }
    rgba.swap(out);
    w = nw;
    h = nh;
}

bool find_item(Kind kind, int64_t id, Item& out)
{
    // The last scan's answer while the file is still there as it was then.
    for (int pass = 0; pass < 2; ++pass)
    {
        Item hit;
        {
            std::lock_guard<std::mutex> hold(g_lock);
            auto f = g_index.find(std::make_tuple(pass == 1, (int)kind, id));
            if (f == g_index.end())
                continue;
            hit = f->second;
        }
        int64_t size = 0, mtime = 0;
        if (stat_file(to_path(hit.path), size, mtime) && size == hit.size && mtime == hit.modified_ms)
        {
            out = std::move(hit);
            return true;
        }
        break;   // moved or changed since: look again
    }
    for (int pass = 0; pass < 2; ++pass)
        for (Item& it : all_items(pass == 1, true))
            if (it.id == id && it.kind == kind)
            {
                out = std::move(it);
                return true;
            }
    return false;
}

bool picture(Kind kind, int64_t id, int max_w, int max_h, std::vector<uint8_t>& rgba, int& w, int& h,
             std::string* error)
{
    auto say = [&](const std::string& why) {
        if (error)
            *error = why;
        return false;
    };
    Item it;
    if (!find_item(kind, id, it))
        return say("no such item");
    if (kind == Kind::Video)
        return say("no video frames on a desktop");
    std::vector<uint8_t> bytes;
    if (!read_file(it.path, bytes))
        return say("cannot read " + it.path);
    // The Image's own decoder: every format the scan lists as a photo that
    // this app can read (a GIF's first frame; WebP, AVIF and HEIC with their
    // dil_app() words), not JPEG and PNG only (review 2026-11-21 M1).
    std::string err;
    if (!decode_image_bytes(bytes.data(), bytes.size(), rgba, w, h, err, max_w, max_h))
        return say(err.empty() ? "cannot decode " + it.path : err);
    fit(rgba, w, h, max_w, max_h);
    return true;
}

// `dir/name`, or `dir/name (1).ext` and so on when that is taken.
fs::path free_name(const fs::path& dir, const std::string& name)
{
    std::error_code ec;
    fs::path        p = dir / to_path(name);
    if (!fs::exists(p, ec))
        return p;
    const size_t      dot  = name.rfind('.');
    const std::string stem = dot == std::string::npos ? name : name.substr(0, dot);
    const std::string ext  = dot == std::string::npos ? "" : name.substr(dot);
    for (int i = 1; i < 10000; ++i)
    {
        p = dir / to_path(stem + " (" + std::to_string(i) + ")" + ext);
        if (!fs::exists(p, ec))
            return p;
    }
    return p;
}

std::string clean_folder(std::string f)
{
    for (char& c : f)
        if (c == '\\')
            c = '/';
    while (!f.empty() && f[0] == '/')
        f.erase(0, 1);
    if (!f.empty() && f.back() != '/')
        f += '/';
    return f;
}

// A relative folder that stays inside the root: no "..", no drive.
bool safe_folder(const std::string& f)
{
    if (f.find(':') != std::string::npos)
        return false;
    size_t start = 0;
    while (start < f.size())
    {
        size_t end = f.find('/', start);
        if (end == std::string::npos)
            end = f.size();
        const std::string part = f.substr(start, end - start);
        if (part == ".." || part == "." || (!part.empty() && part[0] == '.'))
            return false;
        start = end + 1;
    }
    return true;
}

bool move_file(const fs::path& from, const fs::path& dir, const std::string& name, std::string* error,
               fs::path* landed = nullptr)
{
    std::error_code ec;
    fs::create_directories(dir, ec);
    const fs::path to = free_name(dir, name);
    fs::rename(from, to, ec);
    if (ec)
    {
        if (error && error->empty())
            *error = ec.message();
        return false;
    }
    if (landed)
        *landed = to;
    return true;
}

} // namespace

Access access()
{
    std::error_code ec;
    const std::string r = root_dir();
    return !r.empty() && fs::is_directory(to_path(r), ec) ? Access::All : Access::None;
}

bool request_access() { return false; }

std::vector<Album> albums(std::string* error)
{
    std::vector<Album> out;
    if (access() == Access::None)
    {
        if (error)
            *error = "no picture folder at " + root_dir();
        return out;
    }
    std::vector<Item> items = all_items(false);
    std::sort(items.begin(), items.end(), newer);
    std::map<std::string, size_t> at;
    for (const Item& it : items)
    {
        auto f = at.find(it.folder);
        if (f == at.end())
        {
            Album a;
            a.folder = it.folder;
            std::string trimmed = it.folder.size() <= 1 ? std::string() : it.folder.substr(0, it.folder.size() - 1);
            const size_t slash  = trimmed.rfind('/');
            a.name              = trimmed.empty() ? std::string("Internal storage")
                                                  : (slash == std::string::npos ? trimmed : trimmed.substr(slash + 1));
            a.cover_id          = it.id;
            a.cover_kind        = it.kind;
            a.cover_modified_ms = it.modified_ms;
            a.latest_ms         = it.taken_ms;
            f = at.emplace(it.folder, out.size()).first;
            out.push_back(a);
        }
        Album& a = out[f->second];
        ++a.count;
        a.videos += it.kind == Kind::Video ? 1 : 0;
        a.bytes += it.size;
    }
    return out;
}

std::vector<Item> items(const Query& q, std::string* error)
{
    std::vector<Item> out;
    if (access() == Access::None)
    {
        if (error)
            *error = "no picture folder at " + root_dir();
        return out;
    }
    for (Item& it : all_items(q.trashed))
    {
        if (!q.folder.empty() && it.folder != q.folder)
            continue;
        if ((it.kind == Kind::Image && !q.images) || (it.kind == Kind::Video && !q.videos))
            continue;
        if (q.since_generation > 0 && it.generation <= q.since_generation)
            continue;
        out.push_back(std::move(it));
    }
    std::sort(out.begin(), out.end(), newer);
    if (q.oldest_first)
        std::reverse(out.begin(), out.end());
    if (q.offset > 0)
        out.erase(out.begin(), out.begin() + std::min((size_t)q.offset, out.size()));
    if (q.limit > 0 && out.size() > (size_t)q.limit)
        out.resize((size_t)q.limit);
    return out;
}

bool item(Kind kind, int64_t id, Item& out, std::string* error)
{
    if (find_item(kind, id, out))
        return true;
    if (error)
        *error = "no such item";
    return false;
}

int64_t generation()
{
    all_items(false, true);
    all_items(true, true);
    std::lock_guard<std::mutex> hold(g_lock);
    return g_generation;
}

std::string folder_path(const std::string& folder)
{
    std::string r = root_dir();
    if (r.empty())
        return std::string();
    if (r.back() != '/' && r.back() != '\\')
        r += '/';
    if (folder.empty() || folder == "/")
        return r;
    return r + (folder.back() == '/' ? folder : folder + "/");
}

bool scan(const std::vector<std::string>&, std::string*) { return true; }

std::vector<ItemId> ids(std::string* error)
{
    std::vector<ItemId> out;
    if (access() == Access::None)
    {
        if (error)
            *error = "no picture folder at " + root_dir();
        return out;
    }
    for (const Item& it : all_items(false))
        out.push_back(ItemId{ it.kind, it.id });
    return out;
}

std::string version() { return "desktop:" + root_dir(); }

bool share(const std::vector<Item>&, const std::string&) { return false; }

std::string uri(Kind kind, int64_t id)
{
    Item it;
    if (!find_item(kind, id, it))
        return std::string();
    return it.path.size() > 0 && it.path[0] == '/' ? "file://" + it.path : "file:///" + it.path;
}

bool open_external(Kind kind, int64_t id)
{
    const std::string u = uri(kind, id);
    return !u.empty() && dil::url::open_external(u);
}

bool thumbnail(Kind kind, int64_t id, int w, int h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
               std::string* error)
{
    return picture(kind, id, w, h, rgba, out_w, out_h, error);
}

bool decode(Kind kind, int64_t id, int max_w, int max_h, std::vector<uint8_t>& rgba, int& out_w, int& out_h,
            std::string* error)
{
    return picture(kind, id, max_w, max_h, rgba, out_w, out_h, error);
}

int trash(const std::vector<Item>& list, bool trashed, std::string* error)
{
    const std::string r = root_dir();
    int               n = 0;
    std::map<std::string, int64_t> times = read_trash_times(r);
    const fs::path                 base  = to_path(r + "/" + kTrash);
    const int64_t                  now   = (int64_t)std::time(nullptr) * 1000;
    bool                           wrote = false;
    for (const Item& it : list)
    {
        if (it.trashed == trashed)
            continue;
        const fs::path dir = trashed ? to_path(r + "/" + kTrash + "/" + it.folder) : to_path(r + "/" + it.folder);
        fs::path       landed;
        if (!move_file(to_path(it.path), dir, it.name, error, &landed))
            continue;
        ++n;
        wrote = true;
        if (trashed)   // its place under the trash, as all_items() looks it up
            times[from_path(landed.lexically_relative(base))] = now;
        else
            times.erase(it.folder == "/" ? it.name : it.folder + it.name);
    }
    if (wrote)
        write_trash_times(r, times);
    forget_walks();
    return n;
}

int remove(const std::vector<Item>& list, std::string* error)
{
    int n = 0;
    for (const Item& it : list)
    {
        std::error_code ec;
        if (fs::remove(to_path(it.path), ec))
            ++n;
        else if (error && error->empty())
            *error = ec ? ec.message() : "not there";
    }
    forget_walks();
    return n;
}

int move(const std::vector<Item>& list, const std::string& folder, std::string* error)
{
    const std::string f = clean_folder(folder);
    if (f.empty() || !safe_folder(f))
    {
        if (error)
            *error = "not a folder an album can be: " + folder;
        return 0;
    }
    const std::string r = root_dir();
    int               n = 0;
    for (const Item& it : list)
    {
        if (it.folder == f || it.trashed)
            continue;
        if (move_file(to_path(it.path), to_path(r + "/" + f), it.name, error))
            ++n;
    }
    forget_walks();
    return n;
}

void set_desktop_root(const std::string& path)
{
    std::lock_guard<std::mutex> hold(g_lock);
    g_root = path;
    g_index.clear();   // the old root's pictures
    g_walk[0].valid = g_walk[1].valid = false;
    for (char& c : g_root)
        if (c == '\\')
            c = '/';
    while (g_root.size() > 1 && g_root.back() == '/')
        g_root.pop_back();
}

std::string desktop_root() { return root_dir(); }

std::vector<std::string> watch_uris() { return {}; }

} // namespace media
} // namespace dil
