// HEIC on Linux (D92 stage 4), both opened at run time:
//
// - the system's libheif (libheif.so.1) when it is there: the whole file in, RGBA out,
//   its grids, rotations, mirrors, clean aperture, alpha and colour done by libheif;
// - else DIL's own reading of the container (dil_heif.cpp) over the system's
//   libavcodec (any of FFmpeg's last five majors), a coded picture at a time: grids,
//   alpha, premultiplied alpha, the clean aperture, rotation and mirroring; YUV to
//   RGB through the matrix and range the file declares (its colr, else the HEVC
//   stream's VUI, else BT.601), chroma taken from the nearest sample.
//
// rdil: rdil-sys's linux/heif.rs and rdil-image's heic.rs (Linux).

// Linux only; guarded for builds that take every runtime/*.cpp.
#if defined(__linux__)

#include "dil/runtime/dil_heic.h"
#include "dil/runtime/dil_heif.h"
#include "dil/support/dil_dl.h"

#include <cstring>
#include <dlfcn.h>
#include <string>
#include <vector>

namespace dil {
namespace {

// ---- libheif ----

struct HeifError
{
    int         code;
    int         subcode;
    const char* message;
};

struct Libheif
{
    void* (*context_alloc)()                                                           = nullptr;
    void (*context_free)(void*)                                                        = nullptr;
    HeifError (*read_from_memory_without_copy)(void*, const void*, size_t, const void*) = nullptr;
    HeifError (*get_primary_image_handle)(void*, void**)                               = nullptr;
    HeifError (*decode_image)(void*, void**, int, int, const void*)                    = nullptr;
    const uint8_t* (*get_plane_readonly)(const void*, int, int*)                        = nullptr;
    int (*get_width)(const void*, int)                                                 = nullptr;
    int (*get_height)(const void*, int)                                                = nullptr;
    void (*image_release)(const void*)                                                 = nullptr;
    void (*handle_release)(const void*)                                                = nullptr;
    bool ok = false;

    static const Libheif& get()
    {
        static const Libheif l = [] {
            Libheif            x;
            const char* const names[] = { "libheif.so.1", nullptr };
            void*              lib     = dl::open_first(names);
            if (!lib)
                return x;
            auto sym = [&](const char* n) { return dlsym(lib, n); };
#define DIL_HEIF_SYM(field, name)                                                              \
    if (!(x.field = reinterpret_cast<decltype(x.field)>(sym(name))))                           \
    {                                                                                          \
        dl::log_absent("libheif", "no " name);                                                 \
        return x;                                                                              \
    }
            DIL_HEIF_SYM(context_alloc, "heif_context_alloc")
            DIL_HEIF_SYM(context_free, "heif_context_free")
            DIL_HEIF_SYM(read_from_memory_without_copy, "heif_context_read_from_memory_without_copy")
            DIL_HEIF_SYM(get_primary_image_handle, "heif_context_get_primary_image_handle")
            DIL_HEIF_SYM(decode_image, "heif_decode_image")
            DIL_HEIF_SYM(get_plane_readonly, "heif_image_get_plane_readonly")
            DIL_HEIF_SYM(get_width, "heif_image_get_width")
            DIL_HEIF_SYM(get_height, "heif_image_get_height")
            DIL_HEIF_SYM(image_release, "heif_image_release")
            DIL_HEIF_SYM(handle_release, "heif_image_handle_release")
#undef DIL_HEIF_SYM
            x.ok = true;
            return x;
        }();
        return l;
    }
};

const int kColorspaceRGB = 1, kChromaInterleavedRGBA = 11, kChannelInterleaved = 10;

bool heif_failed(const HeifError& e, const char* what, std::string& error)
{
    if (e.code == 0)
        return false;
    error = std::string("libheif could not ") + what + " (" + (e.message ? e.message : "") + ")";
    return true;
}

// 1 decoded, 0 failed (error says why), -1 no libheif.
int libheif_decode(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& w, int& h, std::string& error)
{
    const Libheif& l = Libheif::get();
    if (!l.ok)
        return -1;
    void* ctx = l.context_alloc();
    if (!ctx)
    {
        error = "libheif did not start";
        return 0;
    }
    void* handle = nullptr;
    void* img    = nullptr;
    int   r      = 0;
    do
    {
        if (heif_failed(l.read_from_memory_without_copy(ctx, data, size, nullptr), "read the file", error) ||
            heif_failed(l.get_primary_image_handle(ctx, &handle), "find its picture", error) ||
            heif_failed(l.decode_image(handle, &img, kColorspaceRGB, kChromaInterleavedRGBA, nullptr), "decode it", error))
            break;
        const int      iw = l.get_width(img, kChannelInterleaved), ih = l.get_height(img, kChannelInterleaved);
        int            stride = 0;
        const uint8_t* p      = l.get_plane_readonly(img, kChannelInterleaved, &stride);
        if (!p || iw <= 0 || ih <= 0 || stride < iw * 4)
        {
            error = "libheif gave no picture";
            break;
        }
        rgba.resize((size_t)iw * (size_t)ih * 4);
        for (int y = 0; y < ih; ++y)
            memcpy(&rgba[(size_t)y * (size_t)iw * 4], p + (size_t)y * (size_t)stride, (size_t)iw * 4);
        w = iw;
        h = ih;
        r = 1;
    } while (false);
    if (img)
        l.image_release(img);
    if (handle)
        l.handle_release(handle);
    l.context_free(ctx);
    return r;
}

// ---- libavcodec ----

// The start of AVPacket and AVFrame, the same since FFmpeg 4: what is read and
// written of them here.
struct PacketHead
{
    void*    buf;
    int64_t  pts, dts;
    uint8_t* data;
    int      size;
};

struct FrameHead
{
    uint8_t*  data[8];
    int       linesize[8];
    uint8_t** extended_data;
    int       width, height, nb_samples, format;
};

// avutil's functions too, through avcodec's handle: dlsym searches what a library
// loaded with it, so the two are the pair the system built together.
struct Avcodec
{
    const void* (*find_decoder)(int)                    = nullptr;
    void* (*alloc_context3)(const void*)                = nullptr;
    int (*open2)(void*, const void*, void*)             = nullptr;
    int (*send_packet)(void*, const void*)              = nullptr;
    int (*receive_frame)(void*, void*)                  = nullptr;
    void (*free_context)(void**)                        = nullptr;
    void* (*packet_alloc)()                             = nullptr;
    void (*packet_free)(void**)                         = nullptr;
    int (*new_packet)(void*, int)                       = nullptr;
    void* (*frame_alloc)()                              = nullptr;
    void (*frame_free)(void**)                          = nullptr;
    const char* (*pix_fmt_name)(int)                    = nullptr;
    bool ok = false;

    static const Avcodec& get()
    {
        static const Avcodec a = [] {
            Avcodec            x;
            const char* const names[] = { "libavcodec.so.62", "libavcodec.so.61", "libavcodec.so.60",
                                          "libavcodec.so.59", "libavcodec.so.58", nullptr };
            void*              lib     = dl::open_first(names);
            if (!lib)
                return x;
#define DIL_AV_SYM(field, name)                                                                \
    if (!(x.field = reinterpret_cast<decltype(x.field)>(dlsym(lib, name))))                    \
    {                                                                                          \
        dl::log_absent("libavcodec", "no " name);                                              \
        return x;                                                                              \
    }
            DIL_AV_SYM(find_decoder, "avcodec_find_decoder")
            DIL_AV_SYM(alloc_context3, "avcodec_alloc_context3")
            DIL_AV_SYM(open2, "avcodec_open2")
            DIL_AV_SYM(send_packet, "avcodec_send_packet")
            DIL_AV_SYM(receive_frame, "avcodec_receive_frame")
            DIL_AV_SYM(free_context, "avcodec_free_context")
            DIL_AV_SYM(packet_alloc, "av_packet_alloc")
            DIL_AV_SYM(packet_free, "av_packet_free")
            DIL_AV_SYM(new_packet, "av_new_packet")
            DIL_AV_SYM(frame_alloc, "av_frame_alloc")
            DIL_AV_SYM(frame_free, "av_frame_free")
            DIL_AV_SYM(pix_fmt_name, "av_get_pix_fmt_name")
#undef DIL_AV_SYM
            x.ok = true;
            return x;
        }();
        return a;
    }
};

const int kCodecHevc = 173;   // AV_CODEC_ID_HEVC

struct Yuv
{
    std::vector<std::vector<uint8_t>> planes;
    std::vector<size_t>               strides;
    int                               width = 0, height = 0;
    std::string                       format;
};

bool starts(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

// 1 decoded, 0 failed, -1 no libavcodec.
int hevc_decode(const std::vector<uint8_t>& annex_b, Yuv& pic, std::string& error)
{
    const Avcodec& a = Avcodec::get();
    if (!a.ok)
        return -1;
    const void* codec = a.find_decoder(kCodecHevc);
    if (!codec)
    {
        error = "this FFmpeg has no HEVC decoder";
        return 0;
    }
    void* ctx   = a.alloc_context3(codec);
    void* pkt   = a.packet_alloc();
    void* frame = a.frame_alloc();
    int   r     = 0;
    do
    {
        if (!ctx || !pkt || !frame || a.open2(ctx, codec, nullptr) < 0 || a.new_packet(pkt, (int)annex_b.size()) < 0)
        {
            error = "the HEVC decoder did not start";
            break;
        }
        memcpy(static_cast<PacketHead*>(pkt)->data, annex_b.data(), annex_b.size());
        if (a.send_packet(ctx, pkt) < 0)
        {
            error = "HEVC data the decoder would not take";
            break;
        }
        a.send_packet(ctx, nullptr);   // the end: what it holds comes out
        if (a.receive_frame(ctx, frame) < 0)
        {
            error = "HEVC data that does not decode";
            break;
        }
        const FrameHead* f    = static_cast<const FrameHead*>(frame);
        const char*      name = a.pix_fmt_name(f->format);
        pic.format            = name ? name : "";
        const bool grey       = starts(pic.format, "gray");
        const int  sy         = starts(pic.format, "yuv420") || starts(pic.format, "yuvj420") ? 1 : 0;
        if (f->width <= 0 || f->height <= 0 || !(grey || starts(pic.format, "yuv")))
        {
            error = "HEVC in a pixel format DIL does not read (" + pic.format + ")";
            break;
        }
        pic.width  = f->width;
        pic.height = f->height;
        bool fine  = true;
        for (int i = 0; i < (grey ? 1 : 3); ++i)
        {
            const int rows = i == 0 ? f->height : (f->height + sy) >> sy;
            if (!f->data[i] || f->linesize[i] <= 0)
            {
                fine = false;
                break;
            }
            pic.planes.emplace_back(f->data[i], f->data[i] + (size_t)rows * (size_t)f->linesize[i]);
            pic.strides.push_back((size_t)f->linesize[i]);
        }
        if (!fine)
        {
            error = "the HEVC decoder gave no picture";
            break;
        }
        r = 1;
    } while (false);
    a.frame_free(&frame);
    a.packet_free(&pkt);
    a.free_context(&ctx);
    return r;
}

const char* const kNone = "a HEIC on Linux needs libheif (libheif1) or FFmpeg's libavcodec installed";
const uint64_t    kMaxPixels = 64ull * 1024 * 1024;

// A coded item as Annex B: hvcC's parameter sets, then the item's NAL units, each
// after a start code instead of its length.
bool annex_b(const heif::Props& p, const std::vector<uint8_t>& bytes, std::vector<uint8_t>& out)
{
    if (!p.config || p.config_len < 23)
        return false;
    const uint8_t* c    = p.config;
    const size_t   n    = p.config_len;
    const size_t   size = (size_t)(c[21] & 3) + 1;
    static const uint8_t kStart[4] = { 0, 0, 0, 1 };
    size_t         at   = 23;
    for (int a = 0; a < c[22]; ++a)
    {
        if (at + 3 > n)
            return false;
        const size_t count = (size_t)c[at + 1] << 8 | c[at + 2];
        at += 3;
        for (size_t k = 0; k < count; ++k)
        {
            if (at + 2 > n)
                return false;
            const size_t len = (size_t)c[at] << 8 | c[at + 1];
            if (at + 2 + len > n)
                return false;
            out.insert(out.end(), kStart, kStart + 4);
            out.insert(out.end(), c + at + 2, c + at + 2 + len);
            at += 2 + len;
        }
    }
    size_t q = 0;
    while (q + size <= bytes.size())
    {
        size_t len = 0;
        for (size_t i = 0; i < size; ++i)
            len = len << 8 | bytes[q + i];
        if (q + size + len > bytes.size())
            return false;
        out.insert(out.end(), kStart, kStart + 4);
        out.insert(out.end(), bytes.begin() + (long)(q + size), bytes.begin() + (long)(q + size + len));
        q += size + len;
    }
    return true;
}

int depth(const std::string& f)
{
    for (int d : { 16, 14, 12, 10, 9 })
        if (f.find("p" + std::to_string(d)) != std::string::npos)
            return d;
    return 8;
}

uint8_t to8(float v)
{
    const float s = v * 255.0f + 0.5f;
    return s <= 0.0f ? 0 : s >= 255.0f ? 255 : (uint8_t)(int)s;
}

// The picture's RGB into `out` (its size), or with `alpha` its luma as alpha.
void to_rgba(const Yuv& pic, int matrix, bool full, bool alpha, uint8_t* out)
{
    const int   w = pic.width, h = pic.height, bpc = depth(pic.format);
    const bool  deep = bpc > 8;
    const float maxv = (float)((1u << bpc) - 1), s = (float)(1u << (bpc - 8));
    const float y_off = full ? 0.0f : 16.0f * s, y_div = full ? maxv : 219.0f * s;
    const float c_off = full ? (maxv + 1.0f) / 2.0f : 128.0f * s, c_div = full ? maxv : 224.0f * s;
    const bool  grey = pic.planes.size() == 1;
    const int   sx = starts(pic.format, "yuv420") || starts(pic.format, "yuvj420") || starts(pic.format, "yuv422") ||
                           starts(pic.format, "yuvj422")
                       ? 1 : 0;
    const int   sy = starts(pic.format, "yuv420") || starts(pic.format, "yuvj420") ? 1 : 0;
    float kr = 0.299f, kb = 0.114f;
    if (matrix == 1) { kr = 0.2126f; kb = 0.0722f; }
    else if (matrix == 4) { kr = 0.30f; kb = 0.11f; }
    else if (matrix == 7) { kr = 0.212f; kb = 0.087f; }
    else if (matrix == 9 || matrix == 10) { kr = 0.2627f; kb = 0.0593f; }
    auto sample = [&](int plane, int x, int y) -> float {
        const uint8_t* row = pic.planes[(size_t)plane].data() + (size_t)y * pic.strides[(size_t)plane];
        return deep ? (float)(row[x * 2] | row[x * 2 + 1] << 8) : (float)row[x];
    };
    for (int y = 0; y < h; ++y)
        for (int x = 0; x < w; ++x)
        {
            uint8_t*    o  = out + ((size_t)y * (size_t)w + (size_t)x) * 4;
            const float yy = (sample(0, x, y) - y_off) / y_div;
            if (alpha)
            {
                o[3] = to8(yy);
                continue;
            }
            if (grey)
            {
                o[0] = o[1] = o[2] = to8(yy);
                continue;
            }
            const float u = (sample(1, x >> sx, y >> sy) - c_off) / c_div;
            const float v = (sample(2, x >> sx, y >> sy) - c_off) / c_div;
            float       r, g, b;
            if (matrix == 0)
            {
                // identity: G, B, R in the planes
                r = v + 0.5f;
                g = yy;
                b = u + 0.5f;
            }
            else
            {
                r = yy + 2.0f * (1.0f - kr) * v;
                b = yy + 2.0f * (1.0f - kb) * u;
                g = (yy - kr * r - kb * b) / (1.0f - kr - kb);
            }
            o[0] = to8(r);
            o[1] = to8(g);
            o[2] = to8(b);
        }
}

void colour(const heif::Props& outer, const heif::Props& coded, const Yuv& pic, int& matrix, bool& full)
{
    int  primaries = 2, transfer = 2;
    matrix = 2;
    full   = false;
    if (outer.has_nclx)
    {
        matrix = outer.matrix;
        full   = outer.full_range;
    }
    else if (coded.has_nclx)
    {
        matrix = coded.matrix;
        full   = coded.full_range;
    }
    else
        heif::hevc_colour(coded, primaries, transfer, matrix, full);
    full = full || starts(pic.format, "yuvj");
}

struct Canvas
{
    std::vector<uint8_t> rgba;
    int                  w = 0, h = 0;
};

bool decode_coded(const heif::File& f, const heif::Item& it, const uint8_t* data, size_t size, Yuv& pic,
                  std::string& error)
{
    if (strcmp(it.type, "hvc1") != 0)
    {
        error = std::string("a HEIC item of a kind DIL cannot decode (") + it.type + ")";
        return false;
    }
    std::vector<uint8_t> bytes, stream;
    if (!heif::item_bytes(f, it, data, size, bytes, error))
        return false;
    if (!annex_b(it.props, bytes, stream))
    {
        error = "a HEIC picture whose HEVC does not read";
        return false;
    }
    const int r = hevc_decode(stream, pic, error);
    if (r < 0)
        error = kNone;
    return r > 0;
}

// A picture item -- coded, or a grid of coded tiles -- into RGBA, or its alpha
// into an RGBA already the right size (dil_avif.cpp's, over libavcodec).
bool decode_item(const heif::File& f, const heif::Item& it, const uint8_t* data, size_t size, bool alpha, Canvas& c,
                 std::string& error)
{
    int  m    = 2;
    bool full = false;
    if (strcmp(it.type, "grid") != 0)
    {
        Yuv pic;
        if (!decode_coded(f, it, data, size, pic, error))
            return false;
        if (alpha)
        {
            if (pic.width != c.w || pic.height != c.h)
            {
                error = "a HEIC whose alpha is not the size of its picture";
                return false;
            }
        }
        else
        {
            c.w = pic.width;
            c.h = pic.height;
            c.rgba.assign((size_t)c.w * (size_t)c.h * 4, 255);
        }
        colour(it.props, it.props, pic, m, full);
        to_rgba(pic, m, full || alpha, alpha, c.rgba.data());
        return true;
    }
    std::vector<uint8_t> gb;
    heif::Grid           g;
    if (!heif::item_bytes(f, it, data, size, gb, error) || !heif::parse_grid(gb, g))
    {
        error = "a HEIC grid that does not read";
        return false;
    }
    if ((size_t)g.rows * (size_t)g.cols != it.tiles.size())
    {
        error = "a HEIC grid with the wrong number of tiles";
        return false;
    }
    if ((uint64_t)g.width * g.height > kMaxPixels)
    {
        error = "a HEIC too large to decode";
        return false;
    }
    if (!alpha)
    {
        c.w = (int)g.width;
        c.h = (int)g.height;
        c.rgba.assign((size_t)c.w * (size_t)c.h * 4, 255);
    }
    int tw = 0, th = 0;
    for (size_t k = 0; k < it.tiles.size(); ++k)
    {
        const heif::Item* t = f.item(it.tiles[k]);
        if (!t)
        {
            error = "a HEIC grid tile that is missing";
            return false;
        }
        Yuv pic;
        if (!decode_coded(f, *t, data, size, pic, error))
            return false;
        if (k == 0)
        {
            tw = pic.width;
            th = pic.height;
        }
        else if (pic.width != tw || pic.height != th)
        {
            error = "a HEIC grid whose tiles differ in size";
            return false;
        }
        std::vector<uint8_t> tile((size_t)tw * (size_t)th * 4, 255);
        colour(it.props, t->props, pic, m, full);
        to_rgba(pic, m, full || alpha, alpha, tile.data());
        const int col = (int)(k % (size_t)g.cols), row = (int)(k / (size_t)g.cols);
        for (int y = 0; y < th && row * th + y < c.h; ++y)
            for (int x = 0; x < tw && col * tw + x < c.w; ++x)
            {
                uint8_t*       o = &c.rgba[((size_t)(row * th + y) * (size_t)c.w + (size_t)(col * tw + x)) * 4];
                const uint8_t* s = &tile[((size_t)y * (size_t)tw + (size_t)x) * 4];
                if (alpha)
                    o[3] = s[3];
                else
                    memcpy(o, s, 3);
            }
    }
    return true;
}

void unpremultiply(std::vector<uint8_t>& rgba)
{
    for (size_t i = 0; i + 3 < rgba.size(); i += 4)
    {
        const unsigned a = rgba[i + 3];
        if (a == 0 || a == 255)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            const unsigned v = (rgba[i + k] * 255u + a / 2) / a;
            rgba[i + k]      = (uint8_t)(v > 255 ? 255 : v);
        }
    }
}

} // namespace

bool decode_heic(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width, int& height,
                 std::string& error)
{
    const int lh = libheif_decode(data, size, rgba, width, height, error);
    if (lh >= 0)
        return lh > 0;
    heif::File f;
    if (!heif::parse(data, size, f, error))
        return false;
    const heif::Item* it = f.item(f.primary);
    if (!it)
    {
        error = "a HEIC with no primary picture";
        return false;
    }
    Canvas c;
    if (!decode_item(f, *it, data, size, false, c, error))
        return false;
    if (const heif::Item* a = f.alpha_of(it->id))
    {
        if (!decode_item(f, *a, data, size, true, c, error))
            return false;
        if (it->prem_by == a->id)
            unpremultiply(c.rgba);
    }
    heif::apply_transforms(it->props, c.rgba, c.w, c.h);
    rgba.swap(c.rgba);
    width  = c.w;
    height = c.h;
    return true;
}

} // namespace dil

#endif // __linux__
