// The Image element: pixels, textures, and how a picture meets the box layout
// gave it.
//
// Its own translation unit, so a screen with no picture in it links neither
// this, nor the decoders, nor the platform's asset reader. The GL calls are
// the backend's (dil/render/dil_gpu.h), not this file's.
//
// Pictures are shared. Two Images naming the same source decode and upload once
// between them. The decoded pixels are kept beside the texture for the same
// reason they are uploaded in the first place: on Android the graphics context
// goes away with the window, and everything in it has to be uploaded again
// afterwards.
//
// What a UI ships with -- a picture in the APK, one compiled into the binary --
// is few and is kept for the life of the process. What an app finds while it
// runs -- a file at an absolute path, an `image://` provider's -- is not: a
// library of covers is as many pictures as there are books. Those are counted
// (an Image showing one holds it), and when the pixels of the ones nobody shows
// come to more than a budget (64 MB by default; set_image_cache_budget), the
// least recently shown goes, texture and all. Showing it again decodes it again.
// A picture that failed to load is forgotten as soon as nobody shows it, so a
// file that turns up later is tried afresh.
//
// An animation is not decoded whole. The picture keeps the file and its first
// frame; each AnimatedImage playing it reads the rest a frame at a time
// (dil_frames.h) on the decode workers, one frame ahead of the one shown, into
// a canvas and a texture of its own. A long GIF costs a canvas, not a canvas a
// frame.
//
// PNG, JPEG and GIF are always here. WebP, AVIF and HEIC are opt-in (IMAGE_WEBP,
// IMAGE_AVIF, IMAGE_HEIC in dil_app()): without the word their decoder is not
// compiled, and a file of that kind fails saying which word it needs.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_trace.h"
#include "dil/runtime/dil_log.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_frames.h"
#include "dil/runtime/dil_gif.h"
#include "dil/runtime/dil_local_path.h"
#include "dil/runtime/dil_image_kind.h"
#include "dil/runtime/dil_jpeg.h"
#include "dil/runtime/dil_png.h"
#include "dil/runtime/dil_vicon.h"
#if defined(DIL_IMAGE_WEBP) && DIL_IMAGE_WEBP
#include "dil/runtime/dil_webp.h"
#endif
#if defined(DIL_IMAGE_AVIF) && DIL_IMAGE_AVIF
#include "dil/runtime/dil_avif.h"
#endif
#if defined(DIL_IMAGE_HEIC) && DIL_IMAGE_HEIC
#include "dil/runtime/dil_heic.h"
#endif

#include "dil/render/dil_gpu.h"
#ifdef DIL_SOFT
#include "dil/render/dil_soft.h"
#endif

#include <math.h>
#include <stdio.h>
#include <string.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <mutex>
#include <algorithm>
#include <unordered_map>
#include <unordered_set>
#include <string>
#include <thread>
#include <utility>

#if defined(__ANDROID__)
#include <android/log.h>
#endif

namespace dil {

//-----------------------------------------------------------------------------
// Saying what went wrong
//-----------------------------------------------------------------------------

namespace {

void complain(const char* fmt, const char* a, const char* b)
{
    ::dil::log(::dil::LogLevel::Error, "dil", fmt, a, b);
}

} // namespace

//-----------------------------------------------------------------------------
// What a picture is
//-----------------------------------------------------------------------------

struct ImageData
{
    std::string key;

    // Exactly one of these holds the still picture's pixels: `borrowed` for an
    // image dilc decoded at build time, whose RGBA is already in the binary and
    // needs no copy, and `owned` for anything decoded while running.
    const uint8_t*       borrowed = nullptr;
    std::vector<uint8_t> owned;

    int width = 0, height = 0;

    // An animation: the pixels above are its first frame, and this is the file
    // the AnimatedImages playing it read the rest from -- in the binary
    // (`anim_bytes` alone) or read while running (`anim_owned` holds it).
    // `delays` has one entry a frame; it is empty for a still.
    std::shared_ptr<const std::vector<uint8_t>> anim_owned;
    const uint8_t*                              anim_bytes = nullptr;
    size_t                                      anim_len   = 0;
    ImageKind                                   anim_kind  = ImageKind::Unknown;
    std::vector<int>                            delays;

    TextureId id         = 0;
    int       generation = 0;    // the graphics generation `id` was made in

    // A still found while running keeps no copy of its pixels once they are a
    // texture: `cpu_dropped`. If the texture goes with the graphics context,
    // the picture is decoded again from where it came from (`reloading`), at
    // the size it had, and is not laid out again or seen to load meanwhile.
    bool cpu_dropped = false;
    bool reloading   = false;
    // Decoded but not uploaded yet: this frame's uploads were spent (see
    // texture_of). Its item paints again each frame until it is.
    bool upload_wait = false;
    // Decoded on a worker (an asynchronous Image, a web picture): its upload
    // may wait a frame. One loaded synchronously is wanted at once, and is not.
    bool paced = false;

    ImageStatus status = ImageStatus::Null;

    // A decode running on a worker thread writes here and then flips `done`;
    // the next frame on the main thread picks it up. Nothing drops the object
    // while a decode for it is queued or running: release() and sweep() wait
    // for `done`.
    std::atomic<bool>     done{ false };
    bool                  taken = false;

    // What the decode pool is to do, set on the frame thread before the job
    // is queued: a source to read, or bytes already in the binary.
    std::string    job_source;
    const uint8_t* job_bytes  = nullptr;
    size_t         job_len    = 0;
    int            job_mw     = 0, job_mh = 0;
    bool           job_frames = false;

    // Nobody holds it any more: a worker that has not started on it yet skips
    // the decode (and says so with `skipped`) rather than spend the time and
    // the memory on a picture no one will show.
    std::atomic<bool> abandoned{ false };
    bool              skipped = false;
    std::vector<uint8_t>  pending;
    int                   pending_w = 0, pending_h = 0;
    std::string           pending_error;
    std::shared_ptr<const std::vector<uint8_t>> pending_anim_owned;
    const uint8_t*                              pending_anim_bytes = nullptr;
    size_t                                      pending_anim_len   = 0;
    ImageKind                                   pending_anim_kind  = ImageKind::Unknown;
    std::vector<int>                            pending_delays;

    // Who holds it, and whether it may be let go. `evictable` is for a picture
    // found while running (a path outside the app, a provider's); one that
    // shipped with the app is never dropped. `refs` is the Images showing it.
    // `bytes` is what its pixels come to, counted in `g_used` once it is ready.
    int      refs      = 0;
    bool     evictable = false;
    bool     counted   = false;
    size_t   bytes     = 0;
    uint64_t last_use  = 0;

    // Where it is in cache(), and its place among the pictures nobody shows
    // (lru_push/lru_unlink, below): what trim() takes from, oldest first.
    size_t     slot     = 0;
    ImageData* lru_prev = nullptr;
    ImageData* lru_next = nullptr;
    bool       in_lru   = false;

    const uint8_t* pixels() const { return borrowed ? borrowed : owned.data(); }
};

namespace {

std::vector<std::unique_ptr<ImageData>>& cache()
{
    static std::vector<std::unique_ptr<ImageData>> c;
    return c;
}

// What a picture is cached under: its source and the size asked of it, whole
// -- a fixed buffer cut long paths short, and two of them sharing a prefix
// became one picture.
std::string cache_key(const std::string& source, int mw, int mh, bool frames)
{
    std::string k = source;
    k += '|';
    k += std::to_string(mw);
    k += '|';
    k += std::to_string(mh);
    k += frames ? "|1" : "|0";
    return k;
}

// The same pictures by key: a grid scrolled through a thousand thumbnails
// looked each one up by comparing it with every key cached (review 2026-11-02f).
std::unordered_map<std::string, ImageData*>& by_key()
{
    static std::unordered_map<std::string, ImageData*> m;
    return m;
}

ImageData* find(const std::string& key)
{
    const auto it = by_key().find(key);
    return it == by_key().end() ? nullptr : it->second;
}

// The system asks for memory back (dil::app::low_memory(), iOS's memory warning and Android's onTrimMemory): every
// picture nobody shows goes, whatever the budget says. What is shown stays; the budget is untouched.
void release_unused();
// Once a frame is on screen: textures of dropped pictures freed, decodes
// nobody waited for swept (further down).
void after_frame();

ImageData* add(const std::string& key, bool evictable)
{
    static bool hooked = false;
    if (!hooked)
    {
        hooked = true;
        app::add_low_memory_hook(&release_unused);
        add_frame_shown_hook(&after_frame);
    }
    cache().push_back(std::unique_ptr<ImageData>(new ImageData()));
    ImageData* t = cache().back().get();
    t->slot      = cache().size() - 1;
    t->key       = key;
    t->evictable = evictable;
    by_key().emplace(key, t);   // the first under a key is the one found
    return t;
}

//-----------------------------------------------------------------------------
// Holding and letting go
//-----------------------------------------------------------------------------

size_t   g_budget = (size_t)64 << 20;   // pixel bytes of pictures nobody shows
size_t   g_used   = 0;                  // pixel bytes of every evictable one
uint64_t g_clock  = 0;
bool     g_sweep  = false;              // an unheld picture was still decoding

// Textures of pictures that were dropped, to be freed at the next frame: the
// graphics context is only known to be current then, and a picture can be
// dropped from anywhere -- an Image's destructor, the app's budget call.
struct Doomed
{
    TextureId id;
    int       generation;
};

std::vector<Doomed>& doomed()
{
    static std::vector<Doomed> d;
    return d;
}

void flush_doomed()
{
    std::vector<Doomed>& d = doomed();
    for (const Doomed& x : d)
        if (x.generation == graphics_generation())   // a lost context took it already
            gpu::destroy_texture(x.id);
    d.clear();
}

// The pictures nobody shows, in the order they were let go: the head is the
// one let go longest ago. release() puts a picture at the tail, retain() and
// drop() take it out. trim() used to find them by a walk of the whole cache
// and a sort, for every picture that landed while the cache stood at its
// budget -- which a library scrolled through always does (review 2026-12-11 A9).
ImageData* g_lru_head = nullptr;
ImageData* g_lru_tail = nullptr;

void lru_unlink(ImageData* t)
{
    if (!t->in_lru)
        return;
    (t->lru_prev ? t->lru_prev->lru_next : g_lru_head) = t->lru_next;
    (t->lru_next ? t->lru_next->lru_prev : g_lru_tail) = t->lru_prev;
    t->lru_prev = t->lru_next = nullptr;
    t->in_lru   = false;
}

void lru_push(ImageData* t)
{
    if (t->in_lru)
        return;
    t->lru_prev = g_lru_tail;
    t->lru_next = nullptr;
    (g_lru_tail ? g_lru_tail->lru_next : g_lru_head) = t;
    g_lru_tail = t;
    t->in_lru  = true;
}

void drop(ImageData* t)
{
    if (t->id != 0)
    {
        doomed().push_back({ t->id, t->generation });
        // A frame to free it in (after_frame()), should none be on its way.
        want_next_frame();
    }
    if (t->counted)
        g_used -= t->bytes;
    lru_unlink(t);
    const auto k = by_key().find(t->key);
    if (k != by_key().end() && k->second == t)
        by_key().erase(k);
    // The last one into its place: nothing reads the cache in order.
    std::vector<std::unique_ptr<ImageData>>& c = cache();
    const size_t at = t->slot;
    if (at < c.size() && c[at].get() == t)
    {
        if (at + 1 != c.size())
        {
            c[at].swap(c.back());
            c[at]->slot = at;
        }
        c.pop_back();   // destroys `t`
    }
}

// Over budget: the pictures nobody shows, least recently used first, until it
// fits or there are none left. What is shown is never dropped, so a screen with
// more on it than the budget holds simply goes over.
void trim()
{
    for (ImageData* t = g_lru_head; t && g_used > g_budget;)
    {
        ImageData* const next = t->lru_next;
        // Not one being decoded again: its worker holds the pointer. Nor one
        // whose pixels are not in yet, which weighs nothing.
        if (t->evictable && t->counted && t->refs <= 0 && t->status != ImageStatus::Loading)
            drop(t);
        t = next;
    }
}

void release_unused()
{
    const size_t kept = g_budget;
    g_budget          = 0;
    trim();
    g_budget = kept;
    wake_host();   // a frame to free their textures in
}

// Unheld pictures that will never be used: a decode that finished after its
// Image went away, its pixels still waiting to be picked up.
void sweep()
{
    g_sweep = false;
    std::vector<ImageData*> dead;
    for (const std::unique_ptr<ImageData>& p : cache())
    {
        ImageData* t = p.get();
        if (!t->evictable || t->refs > 0 || t->status != ImageStatus::Loading || t->taken)
            continue;
        if (t->done.load(std::memory_order_acquire))
            dead.push_back(t);
        else
            g_sweep = true;   // the worker is still writing into it
    }
    for (ImageData* t : dead)
        drop(t);
}

// Run once a frame is on screen (add_frame_shown_hook), on the frame thread:
// what Image::tick() does as well, for when no Image is left to tick -- a
// grid of pictures left for a page with none, or every unheld picture let go
// on a memory warning, kept their textures until some Image ticked again
// (review 2026-12-11 B2).
void after_frame()
{
    if (!doomed().empty())
        flush_doomed();
    if (g_sweep)
        sweep();
}

void retain(ImageData* t)
{
    ++t->refs;
    t->last_use = ++g_clock;
    lru_unlink(t);
    t->abandoned.store(false, std::memory_order_relaxed);   // wanted again, if it was queued
}

void release(ImageData* t)
{
    if (--t->refs > 0)
        return;
    t->last_use = ++g_clock;
    if (!t->evictable)
        return;
    lru_push(t);

    if (t->status == ImageStatus::Error)
    {
        drop(t);                         // nobody has it: try afresh next time
        return;
    }
    if (t->status == ImageStatus::Loading && !t->taken)
    {
        if (t->done.load(std::memory_order_acquire))
            drop(t);
        else
        {
            g_sweep = true;              // its worker still holds the pointer
            t->abandoned.store(true, std::memory_order_relaxed);   // and need not start
        }
        return;
    }
    trim();
}

// Its pixels are in: what they weigh, and whether that is over budget.
void note_ready(ImageData* t)
{
    // Decoded again (reload()): the file may have changed size since, and
    // drop() takes off what `bytes` says.
    if (t->counted)
        g_used -= t->bytes;
    t->bytes = t->owned.size();
    if (t->anim_owned)
        t->bytes += t->anim_owned->size();
    t->counted = t->evictable;
    if (t->counted)
        g_used += t->bytes;
    trim();
}

// A source that is a file somewhere on the device rather than in the app: an
// absolute path, or a `file://` URL (percent-escapes undone). Both spellings of
// Windows' too, for the preview.
bool external_path(const std::string& s, std::string& path)
{
    if (s.compare(0, 7, "file://") == 0)
    {
        path = local_path_of(s);
        return !path.empty();
    }
    if (s.empty())
        return false;
    if (s[0] == '/' || (s.size() >= 2 && s[0] == '\\' && s[1] == '\\') ||
        (s.size() >= 3 && s[1] == ':' && (s[2] == '/' || s[2] == '\\') &&
         ((s[0] >= 'A' && s[0] <= 'Z') || (s[0] >= 'a' && s[0] <= 'z'))))
    {
        path = s;
        return true;
    }
    return false;
}

// A picture on the web: fetched by the installed ImageUrlFetcher.
bool is_web_url(const std::string& s)
{
    return s.compare(0, 7, "http://") == 0 || s.compare(0, 8, "https://") == 0;
}

// Written on the frame thread, read by the decode workers.
std::atomic<ImageUrlFetcher> g_url_fetcher{ nullptr };

// Found while running, so it may be dropped and found again: a file outside the
// app, an app's provider, or a picture on the web.
bool is_runtime_source(const std::string& s)
{
    std::string p;
    return s.compare(0, 8, "image://") == 0 || is_web_url(s) || external_path(s, p);
}

#if defined(_WIN32)
extern "C" __declspec(dllimport) int __stdcall MultiByteToWideChar(unsigned int, unsigned long,
                                                                    const char*, int, wchar_t*, int);
#endif

bool read_file(const std::string& path, std::vector<uint8_t>& out)
{
    out.clear();
#if defined(_WIN32)
    const int n = MultiByteToWideChar(65001 /* CP_UTF8 */, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return false;
    std::vector<wchar_t> w((size_t)n);
    MultiByteToWideChar(65001, 0, path.c_str(), -1, w.data(), n);
    FILE* f = _wfopen(w.data(), L"rb");
#else
    FILE* f = fopen(path.c_str(), "rb");
#endif
    if (!f)
        return false;
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    fseek(f, 0, SEEK_SET);
    // A gigabyte is not a picture; and on a 32-bit phone ftell's long has
    // nowhere near room for a file that big anyway.
    if (size > 0 && size < (1L << 30))
    {
        out.resize((size_t)size);
        if (fread(out.data(), 1, out.size(), f) != out.size())
            out.clear();
    }
    fclose(f);
    return !out.empty();
}

// A picture that could not be loaded is remembered as failed, so the message is
// printed once rather than every frame.
ImageData* fail(ImageData* t, const char* fmt, const char* a, const char* b)
{
    t->status = ImageStatus::Error;
    complain(fmt, a, b);
    return t;
}

//-----------------------------------------------------------------------------
// Providers
//-----------------------------------------------------------------------------

// A name has one provider: either one that hands over pixels or one that hands
// over the picture as a file holds it.
struct Provider
{
    std::string        name;
    ImageProvider      fn    = nullptr;
    ImageBytesProvider bytes = nullptr;
    ImageSizedProvider sized = nullptr;
};

// Registered on the frame thread, read by the decode workers: every touch is
// under this lock. Namespace scope, since the build has
// -fno-threadsafe-statics and a worker may be the first to look.
std::vector<Provider> g_providers;
std::mutex            g_providers_lock;

std::vector<Provider>& providers() { return g_providers; }

// "image://name/id" -> the provider called `name` (a copy: a worker thread
// reads this while the app may be registering another), and the rest.
bool provider_for(const std::string& source, std::string& id, Provider& out)
{
    static const char kPrefix[] = "image://";
    const size_t plen = sizeof(kPrefix) - 1;
    if (source.size() <= plen || source.compare(0, plen, kPrefix) != 0)
        return false;
    const size_t slash = source.find('/', plen);
    const std::string name =
        source.substr(plen, slash == std::string::npos ? std::string::npos : slash - plen);
    id = slash == std::string::npos ? std::string() : source.substr(slash + 1);
    std::lock_guard<std::mutex> hold(g_providers_lock);
    for (const Provider& p : providers())
        if (p.name == name)
        {
            out = p;
            return true;
        }
    return false;
}

//-----------------------------------------------------------------------------
// Decoding
//-----------------------------------------------------------------------------

// What every format comes to: one picture -- and, for an animation an
// AnimatedImage asked for, the file to read the rest of its frames from.
struct Decoded
{
    std::vector<uint8_t> rgba;
    int                  w = 0, h = 0;
    std::string          error;

    // An animation: `anim_bytes` is the file (whoever made this keeps it alive,
    // or hands it to `anim_owned`), `delays` one entry a frame.
    std::shared_ptr<const std::vector<uint8_t>> anim_owned;
    const uint8_t*                              anim_bytes = nullptr;
    size_t                                      anim_len   = 0;
    ImageKind                                   anim_kind  = ImageKind::Unknown;
    std::vector<int>                            delays;
};

// Half, quarter, eighth: what a box filter does exactly and cheaply. Anything a
// JPEG could shrink while decoding is already smaller by the time it gets here.
// A size of 0 on one axis leaves that axis unasked. An animation is not shrunk:
// its frames have to stay the size of the canvas they are composed on.
void shrink_to(Decoded& d, int max_w, int max_h)
{
    if ((max_w <= 0 && max_h <= 0) || d.w <= 0 || d.h <= 0 || !d.delays.empty() ||
        d.rgba.size() != (size_t)d.w * d.h * 4)
        return;

    int shift = 0;
    while (shift < 4 && (max_w <= 0 || (d.w >> (shift + 1)) >= max_w) &&
           (max_h <= 0 || (d.h >> (shift + 1)) >= max_h))
        ++shift;
    if (shift == 0)
        return;

    const int n  = 1 << shift;
    const int ow = d.w >> shift;
    const int oh = d.h >> shift;
    if (ow <= 0 || oh <= 0)
        return;

    // The colour weighted by alpha, as averaging premultiplied pixels comes
    // to: averaged straight, a white pixel beside a transparent black one
    // came out grey at half alpha -- a dark ring round every picture shrunk
    // to its sourceSize -- and a GIF's transparent index bled its colour in.
    std::vector<uint8_t> out((size_t)ow * oh * 4);
    for (int y = 0; y < oh; ++y)
        for (int x = 0; x < ow; ++x)
        {
            int sum[3] = { 0, 0, 0 }, alpha = 0;
            for (int sy = 0; sy < n; ++sy)
                for (int sx = 0; sx < n; ++sx)
                {
                    const uint8_t* p =
                        &d.rgba[((size_t)(y * n + sy) * d.w + (size_t)(x * n + sx)) * 4];
                    for (int k = 0; k < 3; ++k)
                        sum[k] += p[k] * p[3];
                    alpha += p[3];
                }
            uint8_t* o = &out[((size_t)y * ow + x) * 4];
            for (int k = 0; k < 3; ++k)
                o[k] = alpha > 0 ? (uint8_t)((sum[k] + alpha / 2) / alpha) : 0;
            o[3] = (uint8_t)((alpha + n * n / 2) / (n * n));
        }

    d.rgba.swap(out);
    d.w = ow;
    d.h = oh;
}

// The dil_app() word a kind of picture needs, for one this build cannot decode.
const char* needs_word(ImageKind k)
{
    switch (k)
    {
    case ImageKind::Webp: return "a WebP needs IMAGE_WEBP in dil_app()";
    case ImageKind::Avif: return "an AVIF needs IMAGE_AVIF in dil_app()";
    case ImageKind::Heic: return "a HEIC needs IMAGE_HEIC in dil_app()";
    default:              return "not a picture DIL can read";
    }
}

// The frames of a kind that animates, read from `data` (which the caller keeps
// alive), when this build decodes that kind. Null, with `error` said, otherwise.
std::unique_ptr<FrameReader> open_frames(ImageKind kind, const uint8_t* data, size_t size,
                                         std::string& error)
{
    switch (kind)
    {
    case ImageKind::Gif:
        return open_gif(data, size, error);
#if defined(DIL_IMAGE_WEBP) && DIL_IMAGE_WEBP
    case ImageKind::Webp:
        return open_webp(data, size, error);
#endif
#if defined(DIL_IMAGE_AVIF) && DIL_IMAGE_AVIF
    case ImageKind::Avif:
        return open_avif(data, size, error);
#endif
    default:
        error = needs_word(kind);
        return nullptr;
    }
}

bool animates(ImageKind kind)
{
    return kind == ImageKind::Gif
#if defined(DIL_IMAGE_WEBP) && DIL_IMAGE_WEBP
        || kind == ImageKind::Webp
#endif
#if defined(DIL_IMAGE_AVIF) && DIL_IMAGE_AVIF
        || kind == ImageKind::Avif
#endif
        ;
}

// Whatever the bytes are, told apart by what they start with. For an
// AnimatedImage (`all_frames`) an animation comes back as its first frame and
// what it takes to read the rest; `data` is then the caller's to keep alive or
// to hand over (load_now() does).
bool decode_any(const uint8_t* data, size_t size, Decoded& out, int max_w, int max_h,
                bool all_frames)
{
#ifdef DIL_NO_IMAGE_DECODERS
    // A build that carries its pictures as pixels (dil_embedded_app()'s
    // BAKE_IMAGES) and so no decoder: one that arrives any other way -- a
    // source worked out while running -- cannot be shown.
    (void)data;
    (void)size;
    (void)max_w;
    (void)max_h;
    (void)all_frames;
    out.error = "this build decodes no pictures: only those a .dil names are carried (BAKE_IMAGES)";
    return false;
#else
    const ImageKind kind = image_kind(data, size);

    if (all_frames && animates(kind))
    {
        std::unique_ptr<FrameReader> r = open_frames(kind, data, size, out.error);
        if (!r || !r->next(out.error))
        {
            if (out.error.empty())
                out.error = "an animation that does not decode";
            return false;
        }
        out.w = r->width();
        out.h = r->height();
        out.rgba.assign(r->canvas(), r->canvas() + (size_t)out.w * out.h * 4);
        if (r->frame_count() > 1)
        {
            out.anim_bytes = data;
            out.anim_len   = size;
            out.anim_kind  = kind;
            for (int i = 0; i < r->frame_count(); ++i)
                out.delays.push_back(r->delay_ms(i));
        }
        return true;
    }

    switch (kind)
    {
    case ImageKind::Jpeg:
        if (!decode_jpeg(data, size, out.rgba, out.w, out.h, out.error, max_w, max_h))
            return false;
        break;

    case ImageKind::Gif:
    {
        // A still Image shows the first frame, and reads no further.
        std::vector<GifFrame> frames;
        if (!decode_gif(data, size, frames, out.w, out.h, out.error, 1) || frames.empty())
            return false;
        out.rgba.swap(frames[0].rgba);
        break;
    }

    case ImageKind::Webp:
#if defined(DIL_IMAGE_WEBP) && DIL_IMAGE_WEBP
        if (!decode_webp(data, size, out.rgba, out.w, out.h, out.error))
            return false;
        break;
#else
        out.error = needs_word(kind);
        return false;
#endif

    case ImageKind::Avif:
#if defined(DIL_IMAGE_AVIF) && DIL_IMAGE_AVIF
        if (!decode_avif(data, size, out.rgba, out.w, out.h, out.error))
            return false;
        break;
#else
        out.error = needs_word(kind);
        return false;
#endif

    case ImageKind::Heic:
#if defined(DIL_IMAGE_HEIC) && DIL_IMAGE_HEIC
        if (!decode_heic(data, size, out.rgba, out.w, out.h, out.error))
            return false;
        break;
#else
        out.error = needs_word(kind);
        return false;
#endif

    default:
        if (!decode_png(data, size, out.rgba, out.w, out.h, out.error))
        {
            if (out.error.empty())
                out.error = "not a picture DIL can read";
            return false;
        }
        break;
    }

    shrink_to(out, max_w, max_h);
    return true;
#endif
}

// The bytes `out` was decoded from were a temporary: if they are an
// animation's, the picture keeps them, without a copy.
void keep_animation(std::vector<uint8_t>& bytes, Decoded& out)
{
    if (out.anim_bytes && out.anim_bytes == bytes.data())
    {
        std::shared_ptr<std::vector<uint8_t>> kept = std::make_shared<std::vector<uint8_t>>();
        kept->swap(bytes);   // the buffer moves, so anim_bytes still points into it
        out.anim_owned = kept;
    }
}

void take(ImageData* t, Decoded& d)
{
    t->owned.swap(d.rgba);
    t->width      = d.w;
    t->height     = d.h;
    t->anim_owned = d.anim_owned;
    t->anim_bytes = d.anim_bytes;
    t->anim_len   = d.anim_len;
    t->anim_kind  = d.anim_kind;
    t->delays.swap(d.delays);
    t->status     = ImageStatus::Ready;
    t->id         = 0;    // whatever was there belonged to another picture
    note_ready(t);
}

// Read and decode, wherever the bytes come from. Runs on a worker thread when
// the Image asked for that, so it touches nothing but what it was handed.
void load_now(const std::string& source, int max_w, int max_h, bool all_frames, Decoded& out)
{
    std::string id;
    Provider    p;
    if (provider_for(source, id, p))
    {
        if (p.bytes)
        {
            // The picture as a file holds it: decoded here, and shrunk while it
            // is decoded if it is a JPEG, like any other.
            std::vector<uint8_t> bytes;
            if (!p.bytes(id.c_str(), bytes) || bytes.empty())
            {
                out.error = "the provider had nothing for it";
                return;
            }
            decode_any(bytes.data(), bytes.size(), out, max_w, max_h, all_frames);
            keep_animation(bytes, out);
            return;
        }
        if (p.sized)
        {
            // Made at the size asked for: used as it comes.
            if (!p.sized(id.c_str(), max_w, max_h, out.rgba, out.w, out.h))
            {
                out.error = "the provider had nothing for it";
                return;
            }
            if (out.rgba.size() != (size_t)out.w * out.h * 4)
            {
                out.rgba.clear();
                out.error = "the provider returned a size its pixels do not match";
            }
            return;
        }
        if (!p.fn(id.c_str(), out.rgba, out.w, out.h))
        {
            out.error = "the provider had nothing for it";
            return;
        }
        if (out.rgba.size() != (size_t)out.w * out.h * 4)
        {
            out.rgba.clear();
            out.error = "the provider returned a size its pixels do not match";
            return;
        }
        shrink_to(out, max_w, max_h);
        return;
    }
    if (source.compare(0, 8, "image://") == 0)
    {
        out.error = "no image provider has that name";
        return;
    }

    std::vector<uint8_t> bytes;
    std::string          path;
    if (is_web_url(source))
    {
        const ImageUrlFetcher fetch = g_url_fetcher.load(std::memory_order_acquire);
        if (!fetch)
        {
            out.error = "a web picture needs dil::net::enable_image_urls()";
            return;
        }
        std::string why;
        if (!fetch(source, bytes, why) || bytes.empty())
        {
            out.error = why.empty() ? "the server sent nothing" : why;
            return;
        }
    }
    else if (external_path(source, path))
    {
        if (!read_file(path, bytes))
        {
            out.error = "there is no such file";
            return;
        }
    }
    else if (!read_asset(source.c_str(), bytes) || bytes.empty())
    {
        out.error = "there is no such image";
        return;
    }
    decode_any(bytes.data(), bytes.size(), out, max_w, max_h, all_frames);
    keep_animation(bytes, out);
}

//-----------------------------------------------------------------------------
// Playing an animation
//-----------------------------------------------------------------------------
//
// Each AnimatedImage has one of these once its picture turns out to have more
// than one frame: a reader over the picture's bytes, and the texture its frames
// go into. The reader is the decode worker's while `busy` -- it is moving on to
// frame `want` -- and the frame thread's otherwise, which then uploads its
// canvas. The worker is always asked for the frame after the one shown, as
// soon as that one is up, so it is ready by the time it is due.
//
// In namespace dil itself rather than this file's unnamed one: dil.h names it,
// for AnimatedImage's member.

} // namespace

struct FramePlayer
{
    std::unique_ptr<FrameReader>                reader;
    std::shared_ptr<const std::vector<uint8_t>> keep;   // what `reader` points into, if not the binary
    const ImageData*                            from = nullptr;
    const uint8_t*                              from_bytes = nullptr;

    std::atomic<bool> busy{ false };
    int               want   = -1;      // the frame asked of the worker
    bool              failed = false;   // the worker's; read once `busy` is false
    std::string       error;
    bool              told   = false;   // the failure has been logged

    TextureId id         = 0;
    int       generation = 0;
    int       shown      = -1;   // the frame `id` holds
};

namespace {

//-----------------------------------------------------------------------------
// The decode pool
//-----------------------------------------------------------------------------
//
// Asynchronous pictures are decoded by a few workers rather than a thread
// each: a grid flung past a thousand covers would otherwise start a thousand
// decodes at once, every one holding its file and its pixels, and a thread
// that fails to start ends the process. min(4, cores - 1) workers, at least
// one, started as the queue needs them and gone after half a minute idle.
// Jobs run in the order asked; one whose picture nobody holds any more by the
// time it comes up is skipped. An animation's next frame is a job too.

struct DecodeJob
{
    ImageData*                   image = nullptr;
    std::shared_ptr<FramePlayer> player;   // keeps it alive until the job is done
};

struct DecodePool
{
    std::mutex              m;
    std::condition_variable work;
    std::deque<DecodeJob>   queue;
    int                     workers = 0;
    int                     idle    = 0;
};

// Namespace scope: -fno-threadsafe-statics, and the workers reach it.
DecodePool g_decode;

int decode_workers_limit()
{
    const unsigned cores = std::thread::hardware_concurrency();
    int n = cores > 1 ? (int)cores - 1 : 1;
    return n > 4 ? 4 : n;
}

void run_job(ImageData* t)
{
    DIL_TRACE("decode picture");   // on a worker (dil_trace.h)
    if (t->abandoned.load(std::memory_order_relaxed))
    {
        t->skipped = true;
    }
    else
    {
        Decoded d;
        if (t->job_bytes)
            decode_any(t->job_bytes, t->job_len, d, t->job_mw, t->job_mh, t->job_frames);
        else
            load_now(t->job_source, t->job_mw, t->job_mh, t->job_frames, d);
        t->pending.swap(d.rgba);
        t->pending_w          = d.w;
        t->pending_h          = d.h;
        t->pending_error      = d.error;
        t->pending_anim_owned = d.anim_owned;
        t->pending_anim_bytes = d.anim_bytes;
        t->pending_anim_len   = d.anim_len;
        t->pending_anim_kind  = d.anim_kind;
        t->pending_delays.swap(d.delays);
    }
    t->done.store(true, std::memory_order_release);
    wake_host();   // the next frame takes it, or sweeps it
}

void run_job(FramePlayer& p)
{
    std::string why;
    if (!p.reader->seek(p.want, why))
    {
        p.failed = true;
        p.error  = why.empty() ? "a frame that does not decode" : why;
    }
    p.busy.store(false, std::memory_order_release);
    wake_host();   // the frame it was asked for is ready
}

void decode_worker()
{
    std::unique_lock<std::mutex> lock(g_decode.m);
    for (;;)
    {
        while (g_decode.queue.empty())
        {
            ++g_decode.idle;
            const bool woke = g_decode.work.wait_for(lock, std::chrono::seconds(30), [] {
                return !g_decode.queue.empty();
            });
            --g_decode.idle;
            if (!woke)
            {
                --g_decode.workers;
                return;
            }
        }
        DecodeJob job = std::move(g_decode.queue.front());
        g_decode.queue.pop_front();
        lock.unlock();
        if (job.player)
            run_job(*job.player);
        else
            run_job(job.image);
        job.player.reset();   // outside the lock: it may be the last owner
        lock.lock();
    }
}

void enqueue(DecodeJob job)
{
    bool spawn = false;
    {
        std::lock_guard<std::mutex> lock(g_decode.m);
        g_decode.queue.push_back(std::move(job));
        spawn = g_decode.queue.size() > (size_t)g_decode.idle &&
                g_decode.workers < decode_workers_limit();
        if (spawn)
            ++g_decode.workers;
    }
    g_decode.work.notify_one();
    if (spawn)
        std::thread(&decode_worker).detach();
}

// Queues the decode `t` already describes. Frame thread.
void enqueue_decode(ImageData* t)
{
    t->paced = true;   // decoded on a worker: its upload may wait its turn
    t->done.store(false, std::memory_order_relaxed);
    t->skipped = false;
    t->abandoned.store(false, std::memory_order_relaxed);
    DecodeJob job;
    job.image = t;
    enqueue(std::move(job));
}

// Asks the worker to move `p`'s reader on to frame `i`. Frame thread, and only
// while it is not busy already.
void request_frame(const std::shared_ptr<FramePlayer>& p, int i)
{
    p->want = i;
    p->busy.store(true, std::memory_order_relaxed);
    DecodeJob job;
    job.player = p;
    enqueue(std::move(job));
}

// Every pixel's alpha 255: two pixels a word, stopping at the first that is not.
bool all_opaque(const uint8_t* px, size_t n)
{
    size_t i = 0;
    for (; i + 2 <= n; i += 2)
    {
        uint64_t two;
        memcpy(&two, px + i * 4, 8);
        if ((two & 0xFF000000FF000000ull) != 0xFF000000FF000000ull)
            return false;
    }
    return i == n || px[i * 4 + 3] == 255;
}

// `w` x `h` straight pixels premultiplied, as a texture holds them: into a
// buffer kept for the next, as pictures upload on the frame thread. An opaque
// picture (a photo, every JPEG) is the same premultiplied, and goes as it is:
// the copy was half of a grid thumbnail's upload on a phone's small cores.
std::vector<uint8_t>& premultiply_buffer()
{
    static std::vector<uint8_t> buf;
    return buf;
}

const uint8_t* premultiplied(const uint8_t* px, int w, int h)
{
    std::vector<uint8_t>& buf = premultiply_buffer();
    const size_t n = (size_t)w * (size_t)h;
    if (all_opaque(px, n))
        return px;
    buf.resize(n * 4);
    premultiply_rgba(px, n, buf.data());
    return buf.data();
}

// After a still's upload: a buffer a large picture grew is given back. Kept,
// it stayed the size of the largest translucent picture ever uploaded for the
// life of the process -- 48 MB after one 4000 x 3000 PNG (review 2026-12-11
// M1). Thumbnails keep theirs; an animation's frames (upload(FramePlayer&))
// never give it back, as they come one after another.
void premultiplied_done()
{
    std::vector<uint8_t>& buf = premultiply_buffer();
    if (buf.capacity() > ((size_t)4 << 20))
        std::vector<uint8_t>().swap(buf);
}

void upload(ImageData* t)
{
    DIL_TRACE("upload picture");
    if (t->status == ImageStatus::Error || t->width <= 0 || t->height <= 0)
        return;

    const uint8_t* px = t->pixels();
    if (!px)
        return;

    // The old name belonged to a context that is gone, so there is nothing to
    // free: graphics_lost() already threw the whole generation away.
#ifdef DIL_SOFT
    // A picture in the program (dilc decoded it; `decode: "build"`, or every
    // one under --bake-images) is drawn from where it lies: no copy of it in
    // memory, which on a microcontroller is most of what there is.
    if (t->borrowed)
    {
        t->id         = soft::create_texture_view(t->width, t->height, gpu::Format::RGBA8, t->borrowed, true);
        t->generation = graphics_generation();
        return;
    }
#endif
    t->id         = gpu::create_texture(t->width, t->height, gpu::Format::RGBA8,
                                        premultiplied(px, t->width, t->height));
    premultiplied_done();
    t->generation = graphics_generation();

    // A still read while running is a texture now, and can be read again: its
    // pixels go, instead of staying beside the texture for as long as it is
    // cached. Animations keep theirs, as do pictures in the binary (borrowed,
    // or decoded from bytes that cost nothing to keep).
    if (t->id != 0 && t->evictable && !t->borrowed && !t->job_source.empty() && !t->anim_owned &&
        !t->anim_bytes && t->delays.empty() && !t->owned.empty())
    {
        std::vector<uint8_t>().swap(t->owned);
        t->cpu_dropped = true;
    }
}

// Its decode again, the pixels having gone once it was a texture. Frame thread.
void reload(ImageData* t)
{
    t->cpu_dropped = false;
    t->reloading   = true;
    t->status      = ImageStatus::Loading;
    t->taken       = false;
    t->id          = 0;
    enqueue_decode(t);
}

// Uploads are paced: a frame takes pictures up to kUploadBudget bytes (always
// at least one, so a large one still goes), and the rest wait for the next
// frames. A grid scrolled fast has a row of thumbnails land at once; each is
// premultiplied and handed to the driver on the frame thread, and seven of them
// in one frame were a dropped frame or two (an app, 2026-10-29). Bytes, not
// the time the upload call takes: a GL driver copies the pixels when they are
// first drawn, not in the call, so timing it undercounts -- measured, a 4 ms
// cap let more through and made the frames worse.
const size_t kUploadBudget  = (size_t)3 << 19;   // 1.5 MB: three or four grid thumbnails
uint64_t     g_upload_frame = ~0ull;
size_t       g_upload_bytes = 0;

// The texture `t` is drawn with, uploaded now if the context does not have it,
// or 0 while it is being decoded again -- or while it waits its turn to upload.
TextureId texture_of(ImageData* t)
{
    if (t->id == 0 || t->generation != graphics_generation())
    {
        if (t->cpu_dropped)
        {
            reload(t);
            return 0;
        }
        const uint64_t frame = frame_serial();
        if (frame != g_upload_frame)
        {
            g_upload_frame = frame;
            g_upload_bytes = 0;
        }
        const size_t bytes = (size_t)(t->width > 0 ? t->width : 0) * (size_t)(t->height > 0 ? t->height : 0) * 4;
        // (A host that counts no frames -- frame_serial() stays 0 -- is not paced.)
        if (t->paced && frame != 0 && g_upload_bytes > 0 && g_upload_bytes + bytes > kUploadBudget)
        {
            t->upload_wait = true;
            wake_host();   // a next frame, to take it
            return 0;
        }
        upload(t);
        t->upload_wait = false;
        g_upload_bytes += bytes;
    }
    return t->id;
}

// The frame `p`'s reader holds, into `p`'s own texture.
void upload(FramePlayer& p)
{
    const FrameReader& r = *p.reader;
    if (!r.canvas())
        return;
    if (p.id != 0 && p.generation == graphics_generation())
    {
        // The same texture, another frame: a sub-image rather than a new name.
        gpu::update_texture(p.id, 0, 0, r.width(), r.height(), gpu::Format::RGBA8,
                            premultiplied(r.canvas(), r.width(), r.height()));
    }
    else
    {
        p.id         = gpu::create_texture(r.width(), r.height(), gpu::Format::RGBA8,
                                            premultiplied(r.canvas(), r.width(), r.height()));
        p.generation = graphics_generation();
    }
    p.shown = r.index();
}

} // namespace

void add_image_provider(const char* name, ImageProvider fn)
{
    if (!name || !*name || !fn)
        return;
    std::lock_guard<std::mutex> hold(g_providers_lock);
    for (Provider& p : providers())
        if (p.name == name)
        {
            p.fn    = fn;
            p.bytes = nullptr;
            p.sized = nullptr;
            return;
        }
    Provider p;
    p.name = name;
    p.fn   = fn;
    providers().push_back(p);
}

void set_image_url_fetcher(ImageUrlFetcher fn)
{
    g_url_fetcher.store(fn, std::memory_order_release);
}

void add_image_bytes_provider(const char* name, ImageBytesProvider fn)
{
    if (!name || !*name || !fn)
        return;
    std::lock_guard<std::mutex> hold(g_providers_lock);
    for (Provider& p : providers())
        if (p.name == name)
        {
            p.fn    = nullptr;
            p.bytes = fn;
            p.sized = nullptr;
            return;
        }
    Provider p;
    p.name  = name;
    p.bytes = fn;
    providers().push_back(p);
}

void add_image_sized_provider(const char* name, ImageSizedProvider fn)
{
    if (!name || !*name || !fn)
        return;
    std::lock_guard<std::mutex> hold(g_providers_lock);
    for (Provider& p : providers())
        if (p.name == name)
        {
            p.fn    = nullptr;
            p.bytes = nullptr;
            p.sized = fn;
            return;
        }
    Provider p;
    p.name  = name;
    p.sized = fn;
    providers().push_back(p);
}

void set_image_cache_budget(size_t bytes)
{
    g_budget = bytes;
    trim();
}

size_t image_cache_budget() { return g_budget; }
size_t image_cache_bytes() { return g_used; }
int    image_cache_pictures() { return (int)cache().size(); }

//-----------------------------------------------------------------------------
// Vector icons: which there are, and what draws them
//-----------------------------------------------------------------------------
//
// Only the lookup lives here. The painter is dil_vicon.cpp's and is reached
// through a pointer that install_vector_icons() sets, so an Image in an app
// with no icon compiled in links no path machinery.

namespace {

std::vector<const VectorIcon*>& icon_table()
{
    static std::vector<const VectorIcon*> t;
    return t;
}

VectorPaintFn g_vector_paint = nullptr;

// The table by name, made again after it changes: every Image whose source
// is a name or a path asks (ensure_loaded()), and a comparison with each icon
// compiled in was hundreds a file thumbnail (review 2026-12-11 A10). Equal
// names keep the order they were added in, so the first is still the one found.
std::vector<const VectorIcon*>& icons_by_name()
{
    static std::vector<const VectorIcon*> t;
    return t;
}
bool g_icons_sorted = false;

} // namespace

const VectorIcon* find_vector_icon(const char* name)
{
    if (!name)
        return nullptr;
    std::vector<const VectorIcon*>& by = icons_by_name();
    if (!g_icons_sorted)
    {
        by = icon_table();
        std::stable_sort(by.begin(), by.end(),
                         [](const VectorIcon* a, const VectorIcon* b) { return strcmp(a->name, b->name) < 0; });
        g_icons_sorted = true;
    }
    const auto at = std::lower_bound(by.begin(), by.end(), name,
                                     [](const VectorIcon* a, const char* n) { return strcmp(a->name, n) < 0; });
    return at != by.end() && strcmp((*at)->name, name) == 0 ? *at : nullptr;
}

namespace detail {

void add_vector_icons(const VectorIcon* const* icons, int count, VectorPaintFn paint)
{
    g_vector_paint = paint;
    g_icons_sorted = false;
    std::vector<const VectorIcon*>& t = icon_table();
    for (int i = 0; i < count; ++i)
        t.push_back(icons[i]);   // a name may be there twice: the preview's reload
}

void remove_vector_icons(const VectorIcon* const* icons, int count)
{
    g_icons_sorted = false;
    std::vector<const VectorIcon*>& t = icon_table();
    for (int i = 0; i < count; ++i)
        for (size_t k = 0; k < t.size(); ++k)
            if (t[k] == icons[i])
            {
                t.erase(t.begin() + (long)k);
                break;
            }
}

} // namespace detail

//-----------------------------------------------------------------------------
// Image
//-----------------------------------------------------------------------------

// Every place that points `data_` at a picture goes through here, so that the
// picture knows how many Images are showing it.
void Image::bind_data(ImageData* t) const
{
    if (t == data_)
        return;
    // Another picture, another size.
    relayout(const_cast<Image*>(this));
    if (t)
        retain(t);
    ImageData* old = data_;
    data_          = t;
    if (old)
        release(old);
}

namespace {
// The Images alive now (image_alive()). Frame thread, as every Item is.
std::unordered_set<const Image*>& live_images()
{
    static std::unordered_set<const Image*> s;
    return s;
}
} // namespace

void image_born(const Image* img) { live_images().insert(img); }
void image_died(const Image* img) { live_images().erase(img); }
bool image_alive(const Image* img) { return img && live_images().count(img) != 0; }

Image::~Image()
{
    image_died(this);
    unwatch_content(this);
    // What held it may be gone already; nothing is told it changed.
    parent       = nullptr;
    layout_owner = nullptr;
    bind_data(nullptr);
}

bool Image::content_changed()
{
    const Rect px = shown_px();
    return px.w != measured_px_.w || px.h != measured_px_.h;
}

void Image::set_vector(const VectorIcon* icon, const char* name)
{
    source_    = name;
    vector_    = icon;
    embed_     = nullptr;
    embed_len_ = 0;
    bind_data(nullptr);
    pending_   = false;
    vector_cache_.reset();
    relayout(this);
}

void Image::embed_rgba(const char* key, const uint8_t* rgba, int width, int height)
{
    embed_key_ = key;
    embed_     = rgba;
    embed_len_ = (size_t)width * height * 4;
    embed_w_   = width;
    embed_h_   = height;
    bind_data(nullptr);
    // (embedded pixels replace a vector icon too: left out until 2026-12-08, so the
    // icon kept being drawn; found porting icons to rdil)
    vector_    = nullptr;
    vector_cache_.reset();
    pending_   = true;
}

void Image::embed_png(const char* key, const uint8_t* png, size_t size)
{
    embed_key_ = key;
    embed_     = png;
    embed_len_ = size;
    embed_w_   = 0;
    embed_h_   = 0;
    bind_data(nullptr);
    // (embedded pixels replace a vector icon too: left out until 2026-12-08, so the
    // icon kept being drawn; found porting icons to rdil)
    vector_    = nullptr;
    vector_cache_.reset();
    pending_   = true;
}

void Image::set_png(const char* key, const uint8_t* png, size_t size)
{
    embed_png(key, png, size);
    source_.clear();
}

void Image::set_source(const std::string& path)
{
    if (path == source_ && (data_ || vector_ || pending_ || path.empty()))
        return;
    source_    = path;
    embed_     = nullptr;   // a path replaces whatever was embedded
    embed_len_ = 0;
    bind_data(nullptr);
    vector_    = nullptr;
    vector_cache_.reset();
    pending_   = !path.empty();
}

void Image::ensure_loaded() const
{
    if (!pending_)
    {
        // Loaded already: again only when `sourceSize` moved since, for a
        // picture that is decoded (a vector icon draws at any size).
        if (vector_ || loaded_mw_ < 0 || (source_.empty() && !embed_))
            return;
        const int mw = source_w > 0.0f ? (int)source_w : 0;
        const int mh = source_h > 0.0f ? (int)source_h : 0;
        if (mw == loaded_mw_ && mh == loaded_mh_)
            return;
        bind_data(nullptr);
    }
    pending_ = false;
    loaded_mw_ = source_w > 0.0f ? (int)source_w : 0;
    loaded_mh_ = source_h > 0.0f ? (int)source_h : 0;

    // A name that an icon was compiled under: nothing to read or decode.
    if (!embed_ && !icon_table().empty())
        if (const VectorIcon* icon = find_vector_icon(source_.c_str()))
        {
            vector_ = icon;
            return;
        }

    const int mw0 = source_w > 0.0f ? (int)source_w : 0;
    const int mh0 = source_h > 0.0f ? (int)source_h : 0;

    // A literal source: dilc already read the file, so there is nothing to find
    // and nothing that can fail but the decoding.
    if (embed_)
    {
        const std::string ekey = cache_key(embed_key_, mw0, mh0, wants_frames());
        ImageData* t = find(ekey);
        // The same name looked for while running first (a Canvas's loadImage(),
        // a source worked out by a binding) and found nowhere: its error must not
        // stand for the picture the binary ships, or every Image of it shows
        // nothing from then on. The picture goes into that entry, so what bound
        // to it -- the Canvas -- has it too.
        const bool failed_lookup = t && t->status == ImageStatus::Error && !t->job_source.empty();
        if (t && !failed_lookup)
        {
            bind_data(t);
            return;
        }
        if (failed_lookup)
        {
            t->job_source.clear();   // shipped with the app now, as add(ekey, false) makes one
            t->evictable = false;
            t->status    = ImageStatus::Null;
            bump_content_revision();   // they were laid out with no picture
        }
        else
        {
            t = dil::add(ekey, false);   // shipped with the app: never dropped
        }
        bind_data(t);

        if (embed_w_ > 0)
        {
            // Pixels, already decoded at build time. Borrowed when they are
            // wanted whole, and box-filtered into their own copy when not.
            Decoded d;
            d.w = embed_w_;
            d.h = embed_h_;
            if (mw0 > 0 || mh0 > 0)
            {
                d.rgba.assign(embed_, embed_ + embed_len_);
                shrink_to(d, mw0, mh0);
            }
            if (d.rgba.empty() || (d.w == embed_w_ && d.h == embed_h_))
            {
                t->borrowed = embed_;
                t->width    = embed_w_;
                t->height   = embed_h_;
                t->status   = ImageStatus::Ready;
            }
            else
            {
                take(t, d);
            }
            return;
        }

        // The bytes are in the binary and last for the process, so a worker can
        // decode them exactly as it decodes a file's.
        if (asynchronous)
        {
            t->status     = ImageStatus::Loading;
            t->job_bytes  = embed_;
            t->job_len    = embed_len_;
            t->job_mw     = mw0;
            t->job_mh     = mh0;
            t->job_frames = wants_frames();
            enqueue_decode(t);
            return;
        }

        Decoded d;
        if (decode_any(embed_, embed_len_, d, mw0, mh0, wants_frames()))
            take(t, d);
        else
            fail(t, "%s: %s", embed_key_.c_str(), d.error.c_str());
        return;
    }

    const std::string& path = source_;
    if (path.empty())
    {
        bind_data(nullptr);
        return;
    }

    // The size asked for is part of what a picture is: the same file wanted at
    // two sizes is two pictures, not one shared at the larger.
    const std::string key = cache_key(path, mw0, mh0, wants_frames());

    if (ImageData* t = find(key))
    {
        bind_data(t);
        return;
    }

    // A path that is not the app's own, or a provider's, is found while running
    // and can be let go of and found again.
    ImageData* t = dil::add(key, is_runtime_source(path));
    bind_data(t);
    t->status = ImageStatus::Loading;

    const int  mw     = mw0;
    const int  mh     = mh0;
    const bool frames = wants_frames();

    // A picture on the web is always fetched and decoded on a worker: the
    // frame thread does not wait on a server.
    // What it was read from and how, kept for decoding it again (reload()).
    t->job_source = path;
    t->job_mw     = mw;
    t->job_mh     = mh;
    t->job_frames = frames;

    if (!asynchronous && !is_web_url(path))
    {
        Decoded d;
        load_now(path, mw, mh, frames, d);
        if (d.error.empty() && d.w > 0)
            take(t, d);
        else
            fail(t, "%s: %s", path.c_str(),
                 d.error.empty() ? "nothing came of it" : d.error.c_str());
        return;
    }

    // A pool worker writes into it; nothing else touches `pending` until
    // `done` is set, and nothing drops it before then (release() and sweep()
    // both wait for `done`, and trim() passes over what is Loading).
    enqueue_decode(t);
}

void Image::tick(const Ctx& c)
{
    // The frame is where the graphics context is known to be current, and where
    // pictures whose decode outlived their Image are looked for.
    if (!doomed().empty())
        flush_doomed();
    if (g_sweep)
        sweep();

    collect();
    if (!children.empty())
        ItemContainer::tick(c);
}

void Image::collect() const
{
    ensure_loaded();
    ImageData* t = data_;
    if (!t || t->taken)
        return;
    if (!t->done.load(std::memory_order_acquire))
    {
        // Decoding on a worker: looked at again in the next frame, which
        // the worker wakes the host for when it is done -- or, for a host
        // that cannot be woken, the one straight after this.
        if (t->status == ImageStatus::Loading && !host_wakes())
            want_next_frame();
        return;
    }

    if (t->skipped)
    {
        // Let go of while it waited in the queue, and taken up again since:
        // decoded after all.
        enqueue_decode(t);
        return;
    }

    t->taken = true;

    // Either way the item's natural size has just changed from the nothing it
    // was while the worker ran, and what was laid out around it is stale --
    // unless this was the picture decoded again, at the size it already had.
    if (!t->reloading)
        bump_content_revision();
    t->reloading = false;

    if (!t->pending_error.empty() || t->pending_w <= 0)
    {
        fail(t, "%s: %s", t->key.c_str(),
             t->pending_error.empty() ? "nothing came of it" : t->pending_error.c_str());
        return;
    }

    t->owned.swap(t->pending);
    t->width      = t->pending_w;
    t->height     = t->pending_h;
    t->anim_owned = std::move(t->pending_anim_owned);
    t->anim_bytes = t->pending_anim_bytes;
    t->anim_len   = t->pending_anim_len;
    t->anim_kind  = t->pending_anim_kind;
    t->delays.swap(t->pending_delays);
    t->status     = ImageStatus::Ready;
    t->id         = 0;
    t->pending.clear();
    t->pending_delays.clear();
    note_ready(t);
}

int Image::status() const
{
    collect();
    if (vector_)
        return (int)ImageStatus::Ready;
    // Decoded again after the context went: still the picture it was.
    if (data_ && data_->reloading)
        return (int)ImageStatus::Ready;
    return (int)(data_ ? data_->status : ImageStatus::Null);
}

Size Image::pixel_size() const
{
    ensure_loaded();
    if (vector_)
        return { vector_->width, vector_->height };
    if (!data_ || (data_->status != ImageStatus::Ready && !data_->reloading))
        return { 0.0f, 0.0f };
    return { (float)data_->width, (float)data_->height };
}

Rect Image::shown_px() const
{
    const Size px = pixel_size();
    if (!(source_clip.w > 0.0f && source_clip.h > 0.0f))
        return { 0.0f, 0.0f, px.w, px.h };
    // clipRect is whole pixels, kept inside the picture.
    const float x0 = fmaxf(0.0f, floorf(source_clip.x)), y0 = fmaxf(0.0f, floorf(source_clip.y));
    const float x1 = fminf(px.w, floorf(source_clip.x + source_clip.w));
    const float y1 = fminf(px.h, floorf(source_clip.y + source_clip.h));
    if (x1 <= x0 || y1 <= y0)
        return { 0.0f, 0.0f, 0.0f, 0.0f };
    return { x0, y0, x1 - x0, y1 - y0 };
}

float Image::natural_width() const  { return pixel_size().w; }
float Image::natural_height() const { return pixel_size().h; }

bool Image::wants_frames() const { return false; }

Size Image::measure_content(const Ctx& c, Constraints con)
{
    // A pixel is a dp: the image covers the same fraction of every screen, and
    // a denser one simply draws it into more physical pixels.
    const Rect px = shown_px();
    measured_px_  = { px.w, px.h };
    Size s{ px.w * c.scale, px.h * c.scale };

    // PreserveAspectFit with one side given and the other left to the
    // picture: a side given smaller than the picture's makes the other as
    // small, in proportion -- which is the implicit size, and
    // what `Image { width: 300; fillMode: Image.PreserveAspectFit }` in a
    // Column counts on. (The other side stayed the picture's own: a photo
    // shown 300 wide kept a box thousands of dp tall.) Given larger, the
    // picture is not enlarged, and the other side stays its own.
    if (fill_mode == FillMode::PreserveAspectFit && s.w > 0.0f && s.h > 0.0f)
    {
        const bool w_given = w_mode != SizeMode::Content && bounded(con.max_w);
        const bool h_given = h_mode != SizeMode::Content && bounded(con.max_h);
        if (w_given && !h_given && con.max_w < s.w)
            s.h = s.h * con.max_w / s.w;
        else if (h_given && !w_given && con.max_h < s.h)
            s.w = s.w * con.max_h / s.h;
    }
    return s;
}

TextureId Image::ready_texture(const Ctx&)
{
    ensure_loaded();
    ImageData* t = data_;
    if (!t || t->status != ImageStatus::Ready || t->width <= 0)
        return 0;
    return texture_of(t);
}

namespace {

// How far into `room` something `size` long starts, by `al`, in whole dp as
// It is placed: centred is half the room left, cut towards zero
// (an int), at the end the room rounded up (ceil). On half a pixel the
// picture would be sampled between its texels, and smeared.
float image_offset(Align al, float room, float size, float scale)
{
    const float k = scale > 0.0f ? scale : 1.0f;
    if (al == Align::Center)
        return truncf((room - size) / k * 0.5f) * k;
    if (al == Align::End)
        return ceilf((room - size) / k) * k;
    return 0.0f;
}

} // namespace

Image::Placed Image::place(const Ctx& c) const
{
    Placed out;
    out.box = frame;

    const Rect px = shown_px();
    if (px.w <= 0.0f || px.h <= 0.0f || frame.w <= 0.0f || frame.h <= 0.0f)
        return out;

    // The picture's own size on this screen: a pixel is a dp.
    const float nw = px.w * c.scale;
    const float nh = px.h * c.scale;

    auto align_x = [&](float w) { return frame.x + image_offset(h_align, frame.w, w, c.scale); };
    auto align_y = [&](float h) { return frame.y + image_offset(v_align, frame.h, h, c.scale); };

    switch (fill_mode)
    {
    case FillMode::Stretch:
        break;   // the whole frame, which out.box already is

    case FillMode::PreserveAspectFit:
    {
        const float k = fminf(frame.w / nw, frame.h / nh);
        out.box = { align_x(nw * k), align_y(nh * k), nw * k, nh * k };
        break;
    }

    case FillMode::PreserveAspectCrop:
    {
        // Scaled to cover, then only the part that lands in the frame is asked
        // for -- so the texture is sampled inside its own edges rather than the
        // overflow being clipped away, which keeps it to one quad.
        const float k  = fmaxf(frame.w / nw, frame.h / nh);
        const float fw = frame.w / (nw * k);   // of the picture, across
        const float fh = frame.h / (nh * k);
        // The exact part, not rounded: cut a whole number of the
        // picture's own pixels (an int), which stretches what it shows a
        // little more one way than the other.
        const float ox = (h_align == Align::Start) ? 0.0f
                       : (h_align == Align::End)   ? 1.0f - fw
                                                   : (1.0f - fw) * 0.5f;
        const float oy = (v_align == Align::Start) ? 0.0f
                       : (v_align == Align::End)   ? 1.0f - fh
                                                   : (1.0f - fh) * 0.5f;
        out.uv0 = Vec2(ox, oy);
        out.uv1 = Vec2(ox + fw, oy + fh);
        break;
    }

    case FillMode::Pad:
    {
        // At its own size where the alignment puts it. Along a side the box
        // is shorter than, only the part inside the box is asked for, as
        // PreserveAspectCrop does: `mirror` then turns over what shows (
        // node swaps the ends of the part it shows), not the whole picture
        // before the box cuts it -- right-aligned and mirrored in a narrower
        // box, the picture's left end showed where its right end belongs.
        float dx = align_x(nw), w = nw, u0 = 0.0f, u1 = 1.0f;
        if (nw > frame.w)
        {
            u0 = (frame.x - dx) / nw;
            u1 = u0 + frame.w / nw;
            dx  = frame.x;
            w  = frame.w;
        }
        float dy = align_y(nh), h = nh, v0 = 0.0f, v1 = 1.0f;
        if (nh > frame.h)
        {
            v0 = (frame.y - dy) / nh;
            v1 = v0 + frame.h / nh;
            dy  = frame.y;
            h  = frame.h;
        }
        out.box = { dx, dy, w, h };
        out.uv0 = Vec2(u0, v0);
        out.uv1 = Vec2(u1, v1);
        break;
    }

    case FillMode::Tile:
    case FillMode::TileVertically:
    case FillMode::TileHorizontally:
        out.clip = true;
        break;
    }

    // The shown part's fractions are the whole picture's for sourceClipRect.
    const Size whole = pixel_size();
    if (px.w != whole.w || px.h != whole.h)
    {
        auto u = [&](float f) { return (px.x + f * px.w) / whole.w; };
        auto v = [&](float f) { return (px.y + f * px.h) / whole.h; };
        out.uv0 = Vec2(u(out.uv0.x), v(out.uv0.y));
        out.uv1 = Vec2(u(out.uv1.x), v(out.uv1.y));
    }
    if (mirror_h)
        std::swap(out.uv0.x, out.uv1.x);
    if (mirror_v)
        std::swap(out.uv0.y, out.uv1.y);
    return out;
}

void Image::paint_vector(const Ctx& c)
{
    if (!g_vector_paint || !vector_)
        return;
    const Placed p = place(c);

    // Where the whole icon would land: `place` says which part of it the box
    // shows, as a fraction, and Crop shows less than all of it.
    const float x0 = fminf(p.uv0.x, p.uv1.x), x1 = fmaxf(p.uv0.x, p.uv1.x);
    const float y0 = fminf(p.uv0.y, p.uv1.y), y1 = fmaxf(p.uv0.y, p.uv1.y);
    if (x1 - x0 <= 0.0001f || y1 - y0 <= 0.0001f || p.box.w <= 0.0f || p.box.h <= 0.0f)
        return;
    const Rect full{ p.box.x - x0 * p.box.w / (x1 - x0), p.box.y - y0 * p.box.h / (y1 - y0),
                     p.box.w / (x1 - x0), p.box.h / (y1 - y0) };
    const bool crop = p.clip || x1 - x0 < 0.999f || y1 - y0 < 0.999f;

    if (crop)
        c.dl->push_clip(frame.tl(), frame.br());
    g_vector_paint(c, *vector_, full, p.uv0.x > p.uv1.x,
                   (tint.u32() & 0xFF000000u) ? tint.u32() : 0u, vector_cache_);
    if (crop)
        c.dl->pop_clip();

    painted_w_ = (crop ? fminf(p.box.w, frame.w) : p.box.w) / c.scale;
    painted_h_ = (crop ? fminf(p.box.h, frame.h) : p.box.h) / c.scale;
}

// What it draws beyond its fields: which picture, how far along it is, and
// the texture it was given -- a picture landing or uploading draws anew.
uint64_t Image::paint_sig() const
{
    uint64_t h = paint_mix(0, (uint64_t)(uintptr_t)data_);
    h = paint_mix(h, (uint64_t)(uintptr_t)vector_);
    h = paint_mix(h, pending_ ? 1u : 0u);
    if (data_)
    {
        h = paint_mix(h, (uint64_t)data_->status);
        h = paint_mix(h, (uint64_t)data_->id);
        h = paint_mix(h, (uint64_t)(uint32_t)data_->generation);
        // Waiting its turn to upload: different every frame, so it is painted
        // (and asks again) until it has its texture.
        if (data_->upload_wait)
            h = paint_mix(h, frame_serial());
    }
    return h;
}

// The picture and which frame of it: a playing animation draws anew when its
// frame moves (and uploads it as it paints), not on every frame of the screen
// -- a GIF at 10 frames a second under a list that animated at the display's
// rate had every recording above it made again each of those frames.
uint64_t AnimatedImage::paint_sig() const { return paint_mix(Image::paint_sig(), (uint64_t)frame_); }

void Image::paint(const Ctx& c)
{
    if (!visible)
        return;
    // What it holds over the picture -- but one with a negative z under it, as
    // it is drawn (a Panel draws nothing of its own here).
    const bool below = !children.empty() && any_below(children);
    if (below)
        paint_kids(c, children, ZPass::Below);
    paint_picture(c);
    paint_kids(c, children, below ? ZPass::Above : ZPass::All);
}

// What a ShaderEffect samples for an Image (ShaderEffectDef::image_texture,
// set by dilc only where a sampler binds one): its texture, uploaded if need
// be. Here rather than beside the effect, so linking the effects does not need
// the pictures.
TextureId effect_image_texture(Image& img, const Ctx& c)
{
    return img.ready_texture(c);
}

bool image_mipmap(TextureId tex)
{
    return gpu::make_mipmapped(tex);
}

void Image::paint_picture(const Ctx& c)
{
    ensure_loaded();
    if (vector_)
    {
        paint_vector(c);
        return;
    }
    const TextureId tex = ready_texture(c);
    if (!tex)
        return;
    paint_texture(c, tex, true);
}

void Image::paint_texture(const Ctx& c, TextureId tex, bool mipmaps)
{
    // `smooth: false` and `mipmap: true`: how the texture is
    // sampled, for what this paints. Mipmaps are made once per texture.
    Sampler smp = smooth ? Sampler::Linear : Sampler::Nearest;
    if (mipmaps && smooth && mipmap && mipmapper)
    {
        // By its version too: a picture let go and another made can be given
        // the same name, with no mipmaps, and GL samples a texture that has
        // none through a mipmapping sampler as black.
        if (mipped_ != tex || mipped_gen_ != gpu::generation() || mipped_ver_ != texture_version(tex))
        {
            mipped_     = mipmapper(tex) ? tex : 0;
            mipped_gen_ = gpu::generation();
            mipped_ver_ = texture_version(tex);
        }
        if (mipped_ == tex)
            smp = Sampler::Mipmap;
    }
    struct SamplerScope
    {
        DrawList* dl;
        bool      on;
        ~SamplerScope()
        {
            if (on)
                dl->set_sampler(Sampler::Linear);
        }
    } scope{ c.dl, smp != Sampler::Linear };
    if (scope.on)
        c.dl->set_sampler(smp);

    const Rect   px = shown_px();
    const Placed p  = place(c);

    if (fill_mode == FillMode::Tile || fill_mode == FillMode::TileVertically ||
        fill_mode == FillMode::TileHorizontally)
    {
        const float tw = fill_mode == FillMode::TileVertically ? frame.w : px.w * c.scale;
        const float th = fill_mode == FillMode::TileHorizontally ? frame.h : px.h * c.scale;
        if (tw <= 0.5f || th <= 0.5f)
            return;

        // Where one tile sits, by the alignment along each axis that tiles:
        // A whole tile goes where the picture alone would go (centred by
        // default), in whole dp, and repeats it out from there.
        float ox = fill_mode == FillMode::TileVertically ? 0.0f : image_offset(h_align, frame.w, tw, c.scale);
        float oy = fill_mode == FillMode::TileHorizontally ? 0.0f : image_offset(v_align, frame.h, th, c.scale);
        // `mirror` turns over all that shows, not each tile where it lies
        // swaps the two ends of what the box shows of the tiling, so the tile
        // the alignment placed is as far from the other side. Each tile's own
        // picture is turned by `p`'s corners. (Left-aligned and mirrored, the
        // cut tile was still on the right, where it belongs on the left.)
        if (mirror_h && fill_mode != FillMode::TileVertically)
            ox = frame.w - ox - tw;
        if (mirror_v && fill_mode != FillMode::TileHorizontally)
            oy = frame.h - oy - th;
        ox -= ceilf(ox / tw) * tw;   // back to the tile at or before the edge
        oy -= ceilf(oy / th) * th;

        // Bounded: a one-pixel tile over a whole screen would be a hundred
        // thousand quads, and nobody meant that.
        const int across = (int)ceilf((frame.w - ox) / tw);
        const int down   = (int)ceilf((frame.h - oy) / th);
        if ((long long)across * down > 4096)
        {
            c.dl->add_image(tex, frame.tl(), frame.br(), p.uv0, p.uv1, tint_u32());
            return;
        }

        c.dl->push_clip(frame.tl(), frame.br());
        for (int row = 0; row < down; ++row)
            for (int col = 0; col < across; ++col)
                c.dl->add_image(tex, Vec2(frame.x + ox + col * tw, frame.y + oy + row * th),
                                Vec2(frame.x + ox + (col + 1) * tw, frame.y + oy + (row + 1) * th),
                                p.uv0, p.uv1, tint_u32());
        c.dl->pop_clip();

        painted_w_ = frame.w / c.scale;
        painted_h_ = frame.h / c.scale;
        return;
    }

    if (p.clip)
        c.dl->push_clip(frame.tl(), frame.br());
    c.dl->add_image(tex, p.box.tl(), p.box.br(), p.uv0, p.uv1, tint_u32());
    if (p.clip)
        c.dl->pop_clip();

    painted_w_ = (p.clip ? fminf(p.box.w, frame.w) : p.box.w) / c.scale;
    painted_h_ = (p.clip ? fminf(p.box.h, frame.h) : p.box.h) / c.scale;
}

//-----------------------------------------------------------------------------
// BorderImage
//-----------------------------------------------------------------------------

Size BorderImage::measure_content(const Ctx& c, Constraints)
{
    // Its own size, as an Image has, though a BorderImage is meant to be given
    // one rather than take it.
    const Rect px = shown_px();
    measured_px_  = { px.w, px.h };
    return { px.w * c.scale, px.h * c.scale };
}

void BorderImage::paint(const Ctx& c)
{
    if (!visible)
        return;
    const TextureId tex = ready_texture(c);
    if (!tex)
        return;

    // The part shown (sourceClipRect) is the picture the slices are cut from.
    const Rect px    = shown_px();
    const Size whole = pixel_size();
    if (px.w <= 0.0f || px.h <= 0.0f || frame.w <= 0.0f || frame.h <= 0.0f)
        return;

    // `smooth: false`: unfiltered, as an Image's.
    if (!smooth)
        c.dl->set_sampler(Sampler::Nearest);

    // The slices, in the picture's own pixels, so that two facing ones cannot
    // together be wider than the picture.
    float l = border_l, r = border_r, t = border_t, b = border_b;
    if (l + r > px.w) { const float k = px.w / (l + r); l *= k; r *= k; }
    if (t + b > px.h) { const float k = px.h / (t + b); t *= k; b *= k; }

    // And the corners cannot together be larger than the box they go in.
    float cl = l * c.scale, cr = r * c.scale;
    float ct = t * c.scale, cb = b * c.scale;
    if (cl + cr > frame.w) { const float k = frame.w / (cl + cr); cl *= k; cr *= k; }
    if (ct + cb > frame.h) { const float k = frame.h / (ct + cb); ct *= k; cb *= k; }

    const float x0 = frame.x, x1 = frame.x + cl;
    const float x2 = frame.x + frame.w - cr, x3 = frame.x + frame.w;
    const float y0 = frame.y, y1 = frame.y + ct;
    const float y2 = frame.y + frame.h - cb, y3 = frame.y + frame.h;

    const float u0 = px.x / whole.w, u1 = (px.x + l) / whole.w;
    const float u2 = (px.x + px.w - r) / whole.w, u3 = (px.x + px.w) / whole.w;
    const float v0 = px.y / whole.h, v1 = (px.y + t) / whole.h;
    const float v2 = (px.y + px.h - b) / whole.h, v3 = (px.y + px.h) / whole.h;

    // `mirror`: the whole nine-patch turned about the box's middle, 
    // node mirrors its finished geometry -- the left slice lands on the right.
    // `mirrorVertically` the same, top for bottom.
    const float flip   = 2.0f * frame.x + frame.w;
    const float flip_v = 2.0f * frame.y + frame.h;
    auto piece = [&](float ax, float ay, float bx, float by,
                     float au, float av, float bu, float bv) {
        if (bx <= ax || by <= ay)
            return;
        if (mirror_h)
        {
            const float a = ax;
            ax = flip - bx;
            bx = flip - a;
            std::swap(au, bu);
        }
        if (mirror_v)
        {
            const float a = ay;
            ay = flip_v - by;
            by = flip_v - a;
            std::swap(av, bv);
        }
        c.dl->add_image(tex, Vec2(ax, ay), Vec2(bx, by), Vec2(au, av), Vec2(bu, bv));
    };

    // A side repeated rather than stretched: whole copies along it, the last
    // one cut short by a clip so nothing spills -- or, Round, each copy shrunk
    // so that a whole number of them fills it: ceil(side / copy).
    auto run = [&](float ax, float ay, float bx, float by,
                   float au, float av, float bu, float bv, bool rep_x, bool rep_y, bool round_x, bool round_y) {
        if (bx <= ax || by <= ay)
            return;
        if (!rep_x && !rep_y)
        {
            piece(ax, ay, bx, by, au, av, bu, bv);
            return;
        }
        float tw = rep_x ? (bu - au) * whole.w * c.scale : bx - ax;
        float th = rep_y ? (bv - av) * whole.h * c.scale : by - ay;
        if (round_x && tw > 0.5f)
            tw = (bx - ax) / fmaxf(1.0f, ceilf((bx - ax) / tw - 1e-4f));
        if (round_y && th > 0.5f)
            th = (by - ay) / fmaxf(1.0f, ceilf((by - ay) / th - 1e-4f));
        if (tw <= 0.5f || th <= 0.5f)
        {
            piece(ax, ay, bx, by, au, av, bu, bv);
            return;
        }
        const int across = (int)ceilf((bx - ax) / tw);
        const int down   = (int)ceilf((by - ay) / th);
        if ((long long)across * down > 2048)
        {
            piece(ax, ay, bx, by, au, av, bu, bv);
            return;
        }
        c.dl->push_clip(Vec2(mirror_h ? flip - bx : ax, mirror_v ? flip_v - by : ay),
                        Vec2(mirror_h ? flip - ax : bx, mirror_v ? flip_v - ay : by));
        for (int y = 0; y < down; ++y)
            for (int x = 0; x < across; ++x)
                piece(ax + x * tw, ay + y * th, ax + (x + 1) * tw, ay + (y + 1) * th,
                      au, av, bu, bv);
        c.dl->pop_clip();
    };

    const bool rx = h_tile != TileMode::Stretch;
    const bool ry = v_tile != TileMode::Stretch;
    const bool ox = h_tile == TileMode::Round;
    const bool oy = v_tile == TileMode::Round;

    // The four corners, at their own size.
    piece(x0, y0, x1, y1, u0, v0, u1, v1);
    piece(x2, y0, x3, y1, u2, v0, u3, v1);
    piece(x0, y2, x1, y3, u0, v2, u1, v3);
    piece(x2, y2, x3, y3, u2, v2, u3, v3);

    // The four edges, along their side.
    run(x1, y0, x2, y1, u1, v0, u2, v1, rx, false, ox, false);
    run(x1, y2, x2, y3, u1, v2, u2, v3, rx, false, ox, false);
    run(x0, y1, x1, y2, u0, v1, u1, v2, false, ry, false, oy);
    run(x2, y1, x3, y2, u2, v1, u3, v2, false, ry, false, oy);

    // And the middle.
    run(x1, y1, x2, y2, u1, v1, u2, v2, rx, ry, ox, oy);

    if (!smooth)
        c.dl->set_sampler(Sampler::Linear);

    painted_w_ = frame.w / c.scale;
    painted_h_ = frame.h / c.scale;
}

//-----------------------------------------------------------------------------
// AnimatedImage
//-----------------------------------------------------------------------------

namespace {

// Lets go of an AnimatedImage's player: its texture at the next frame, the
// rest once a worker still moving it on is done with it.
void let_go(std::shared_ptr<FramePlayer>& p)
{
    if (!p)
        return;
    if (p->id != 0)
        doomed().push_back({ p->id, p->generation });
    p.reset();
}

inline bool player_texture(const FramePlayer& p)
{
    return p.shown >= 0 && p.id != 0 && p.generation == graphics_generation();
}

} // namespace

AnimatedImage::~AnimatedImage() { let_go(player_); }

bool AnimatedImage::wants_frames() const { return true; }

int AnimatedImage::frame_count() const
{
    ensure_loaded();
    if (!data_ || data_->status != ImageStatus::Ready)
        return 0;
    return data_->delays.empty() ? 1 : (int)data_->delays.size();
}

void AnimatedImage::set_current_frame(int i)
{
    const int n = frame_count();
    if (n <= 0)
        return;
    frame_ = i < 0 ? 0 : (i >= n ? n - 1 : i);
    due_   = -1.0;
}

void AnimatedImage::tick(const Ctx& c)
{
    Image::tick(c);

    const int  n = frame_count();
    ImageData* t = data_;
    if (n <= 1 || !t || !t->anim_bytes)
    {
        let_go(player_);
        frame_ = 0;
        return;
    }
    if (frame_ >= n)
        frame_ = 0;

    // A reader of its own over the picture's file, made again if the picture
    // it was made for is not the one shown any more.
    if (player_ && (player_->from != t || player_->from_bytes != t->anim_bytes))
        let_go(player_);
    if (!player_)
    {
        player_ = std::make_shared<FramePlayer>();
        player_->from       = t;
        player_->from_bytes = t->anim_bytes;
        player_->keep       = t->anim_owned;
        player_->reader     = open_frames(t->anim_kind, t->anim_bytes, t->anim_len, player_->error);
        player_->failed     = !player_->reader;
    }
    FramePlayer& p = *player_;

    if (p.busy.load(std::memory_order_acquire))
    {
        // Looked at again when the worker is done, which wakes the host -- or,
        // for a host that cannot be woken, in the frame straight after this.
        if (!host_wakes())
            want_next_frame();
        return;
    }
    if (p.failed)
    {
        if (!p.told)
        {
            p.told = true;
            complain("%s: %s", t->key.c_str(), p.error.c_str());
        }
        return;
    }

    const int have = p.reader->index();

    // What is on screen: the player's texture once it has one up, the
    // picture's own first frame before that (or after the texture was lost).
    const int showing = player_texture(p) ? p.shown : 0;
    if (showing != frame_)
    {
        // Asked for a frame (current_frame was set), or the texture went with
        // the graphics context: that frame, as soon as the worker has it.
        if (have == frame_)
        {
            upload(p);
            due_ = -1.0;
        }
        else
        {
            request_frame(player_, frame_);
            return;
        }
    }

    if (!playing || paused)
        return;

    if (due_ < 0.0)
        due_ = c.time + (double)t->delays[(size_t)frame_] / 1000.0;

    const int next = (frame_ + 1) % n;
    if (have != next)
    {
        // The frame after the one shown, read while this one is up.
        request_frame(player_, next);
        want_frame_at(due_);
        return;
    }

    // One frame at a time, however long the app was away: a GIF that was not
    // drawn for a second should not race through fifty frames catching up.
    if (c.time >= due_)
    {
        upload(p);
        frame_ = next;
        due_   = c.time + (double)t->delays[(size_t)frame_] / 1000.0;
        request_frame(player_, (frame_ + 1) % n);
    }
    want_frame_at(due_);
}

void AnimatedImage::paint(const Ctx& c)
{
    if (!visible)
        return;

    ensure_loaded();
    ImageData* t = data_;
    if (!t || t->status != ImageStatus::Ready || t->width <= 0)
        return;

    TextureId tex = 0;
    if (player_ && player_texture(*player_))
    {
        tex = player_->id;
    }
    else
    {
        tex = texture_of(t);
    }
    if (tex == 0)
        return;

    // As an Image draws its picture: fillMode's Tile, TileVertically and
    // TileHorizontally, which dilc takes for an AnimatedImage too and which
    // drew one stretched frame. No mipmaps: the texture is written again with
    // every frame.
    paint_texture(c, tex, false);
}

//-----------------------------------------------------------------------------
// decode_image_bytes (dil.h): the Image's decoder, for a module's own file
//-----------------------------------------------------------------------------

bool decode_image_bytes(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& w, int& h,
                        std::string& error, int max_w, int max_h)
{
    if (!data || size == 0)
    {
        error = "no bytes";
        return false;
    }
    Decoded d;
    if (!decode_any(data, size, d, max_w, max_h, false))
    {
        error = d.error.empty() ? "not a picture DIL can read" : d.error;
        return false;
    }
    rgba.swap(d.rgba);
    w = d.w;
    h = d.h;
    return true;
}

#if defined(DIL_TEST_HOOKS)
void test_wait_for_decodes()
{
    for (;;)
    {
        {
            std::lock_guard<std::mutex> lock(g_decode.m);
            if (g_decode.queue.empty() && g_decode.idle == g_decode.workers)
                return;
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
    }
}
#endif

} // namespace dil
