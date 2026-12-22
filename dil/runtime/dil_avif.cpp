// DIL - an AVIF decoder. See dil_avif.h.
//
// The container is read by dil_heif.cpp; what is here is choosing what to
// decode (the primary item, its grid tiles, its alpha; or a sequence's
// samples), handing the AV1 to dav1d, and turning dav1d's YUV into RGBA.
//
// dav1d runs with one thread and a frame delay of one, on whichever thread
// calls -- a decode worker, for a picture an Image loads asynchronously -- so it
// starts no threads of its own and hands a frame back for every frame sent.
//
// Compiled with -fno-exceptions: every failure is a false with a message.

#include "dil/runtime/dil_avif.h"
#include "dil/runtime/dil_heif.h"

#include <dav1d/dav1d.h>

#include <errno.h>
#include <math.h>
#include <string.h>

#include <vector>

namespace dil {

namespace {

constexpr unsigned kMaxPixels = 64u * 1024u * 1024u;

void no_free(const uint8_t*, void*) {}

// One AV1 decoder, closed when it goes.
class Av1
{
public:
    Av1() {}
    ~Av1() { close(); }
    Av1(const Av1&) = delete;
    Av1& operator=(const Av1&) = delete;

    bool open(std::string& error)
    {
        close();
        Dav1dSettings s;
        dav1d_default_settings(&s);
        s.n_threads        = 1;
        s.max_frame_delay  = 1;
        s.all_layers       = 0;
        s.frame_size_limit = kMaxPixels;
        s.logger.callback  = nullptr;   // its complaints become DIL's, below
        if (dav1d_open(&c_, &s) < 0 || !c_)
        {
            c_ = nullptr;
            error = "the AV1 decoder did not start";
            return false;
        }
        return true;
    }

    void close()
    {
        if (c_)
            dav1d_close(&c_);
        c_ = nullptr;
    }

    bool is_open() const { return c_ != nullptr; }

    // Forgets every frame it holds: the next data starts afresh, as on a new one.
    void flush()
    {
        if (c_)
            dav1d_flush(c_);
    }

    // One temporal unit in, the frame it shows out. `pic` is the caller's to
    // dav1d_picture_unref().
    bool decode(const uint8_t* data, size_t size, Dav1dPicture& pic, std::string& error)
    {
        memset(&pic, 0, sizeof(pic));
        Dav1dData d;
        memset(&d, 0, sizeof(d));
        if (!c_ || dav1d_data_wrap(&d, data, size, &no_free, nullptr) < 0)
        {
            error = "AV1 data the decoder would not take";
            return false;
        }
        for (int guard = 0; guard < 64; ++guard)
        {
            int r = 0;
            if (d.sz > 0)
            {
                r = dav1d_send_data(c_, &d);
                if (r < 0 && r != DAV1D_ERR(EAGAIN))
                    break;
            }
            r = dav1d_get_picture(c_, &pic);
            if (r == 0)
            {
                if (d.sz > 0)
                    dav1d_data_unref(&d);
                return true;
            }
            if (r != DAV1D_ERR(EAGAIN))
                break;
            if (d.sz == 0)
            {
                error = "AV1 data that shows no picture";
                return false;
            }
        }
        if (d.sz > 0)
            dav1d_data_unref(&d);
        error = "AV1 data that does not decode";
        return false;
    }

private:
    Dav1dContext* c_ = nullptr;
};

struct Picture
{
    Dav1dPicture p;
    Picture() { memset(&p, 0, sizeof(p)); }
    ~Picture() { dav1d_picture_unref(&p); }
    Picture(const Picture&) = delete;
    Picture& operator=(const Picture&) = delete;
};

// How YUV becomes RGB: the container's colr if it has one, the AV1 sequence
// header's colour description otherwise.
struct Colour
{
    int  matrix = 2, primaries = 2;
    bool full = false;
};

Colour colour_of(const heif::Props& props, const Dav1dPicture& p)
{
    Colour c;
    if (props.has_nclx)
    {
        c.matrix    = props.matrix;
        c.primaries = props.primaries;
        c.full      = props.full_range;
    }
    else if (p.seq_hdr)
    {
        c.matrix    = (int)p.seq_hdr->mtrx;
        c.primaries = (int)p.seq_hdr->pri;
        c.full      = p.seq_hdr->color_range != 0;
    }
    return c;
}

inline uint8_t to8(float v)
{
    const float s = v * 255.0f + 0.5f;
    return (uint8_t)(s <= 0.0f ? 0 : s >= 255.0f ? 255 : (int)s);
}

// YUV to RGBA into `out` (the picture's own size, alpha set opaque). Chroma
// is upsampled bilinearly, each output sample 9:3:3:1 of the four chroma
// samples around it.
void to_rgba(const Dav1dPicture& p, const Colour& col, uint8_t* out)
{
    const int w = p.p.w, h = p.p.h, bpc = p.p.bpc;
    const float maxv = (float)((1 << bpc) - 1);
    const float s = (float)(1 << (bpc - 8));
    const bool mono = p.p.layout == DAV1D_PIXEL_LAYOUT_I400;
    const int sx = p.p.layout == DAV1D_PIXEL_LAYOUT_I420 || p.p.layout == DAV1D_PIXEL_LAYOUT_I422 ? 1 : 0;
    const int sy = p.p.layout == DAV1D_PIXEL_LAYOUT_I420 ? 1 : 0;
    const int cw = (w + sx) >> sx, ch = (h + sy) >> sy;

    // Y and chroma to 0..1 and -0.5..0.5.
    const float y_off = col.full ? 0.0f : 16.0f * s;
    const float y_div = col.full ? maxv : 219.0f * s;
    const float c_off = col.full ? (float)(1 << (bpc - 1)) : 128.0f * s;
    const float c_div = col.full ? maxv : 224.0f * s;

    float kr = 0.299f, kb = 0.114f;
    int mode = 0;   // 0 YCbCr, 1 identity (GBR), 2 YCgCo
    switch (col.matrix)
    {
    case 0:  mode = 1; break;
    case 1:  kr = 0.2126f; kb = 0.0722f; break;
    case 4:  kr = 0.30f;   kb = 0.11f;   break;
    case 7:  kr = 0.212f;  kb = 0.087f;  break;
    case 8:  mode = 2; break;
    case 9:
    case 10: kr = 0.2627f; kb = 0.0593f; break;
    case 12:
    case 13:
        // Chromaticity-derived: what the primaries make it.
        if (col.primaries == 1)
        {
            kr = 0.2126f;
            kb = 0.0722f;
        }
        else if (col.primaries == 9)
        {
            kr = 0.2627f;
            kb = 0.0593f;
        }
        break;
    default: break;   // 5, 6 and unspecified: BT.601
    }
    const float kg = 1.0f - kr - kb;

    // The same arithmetic as a sample at a time, with what repeats taken out
    // of the loop (review 2026-11-20b; a 12 MP photo made ~10^8 sample()
    // calls): row pointers once a row, each column's two chroma columns once,
    // and tables for what depends on one code value only. A chroma value is
    // the 9:3:3:1 sum over 16, so the table is indexed by the sum: the floats
    // are the ones the direct sums gave, bit for bit.
    const int          codes = 1 << bpc;
    std::vector<float> ylut((size_t)codes), clut((size_t)codes * 16);
    for (int v = 0; v < codes; ++v)
        ylut[(size_t)v] = ((float)v - y_off) / y_div;
    for (int k = 0; k < codes * 16; ++k)
        clut[(size_t)k] = ((float)k / 16.0f - c_off) / c_div;
    std::vector<int> ncol((size_t)w), fcol((size_t)w);
    for (int x = 0; x < w; ++x)
    {
        const int nc = x >> sx;
        int       fc = nc;
        if (sx)
        {
            fc = (x & 1) ? nc + 1 : nc - 1;
            fc = fc < 0 ? 0 : fc >= cw ? cw - 1 : fc;
        }
        ncol[(size_t)x] = nc;
        fcol[(size_t)x] = fc;
    }
    const float r_cr = 2.0f * (1.0f - kr), b_cb = 2.0f * (1.0f - kb);
    const float g_cr = 2.0f * kr * (1.0f - kr), g_cb = 2.0f * kb * (1.0f - kb);
    const bool  wide = bpc > 8;

    auto rows = [&](auto tag) {
        using T = decltype(tag);
        auto row_of = [&](int plane, int y) {
            return (const T*)((const uint8_t*)p.data[plane] + (ptrdiff_t)y * p.stride[plane ? 1 : 0]);
        };
        for (int y = 0; y < h; ++y)
        {
            int nr = y >> sy, fr = nr;
            if (sy)
            {
                fr = (y & 1) ? nr + 1 : nr - 1;
                fr = fr < 0 ? 0 : fr >= ch ? ch - 1 : fr;
            }
            const T* yr = row_of(0, y);
            uint8_t* o  = out + (size_t)y * w * 4;
            if (mono)
            {
                for (int x = 0; x < w; ++x, o += 4)
                {
                    const uint8_t g = to8(ylut[yr[x]]);
                    o[0] = o[1] = o[2] = g;
                    o[3] = 255;
                }
                continue;
            }
            const T *un = row_of(1, nr), *uf = row_of(1, fr), *vn = row_of(2, nr), *vf = row_of(2, fr);
            for (int x = 0; x < w; ++x, o += 4)
            {
                // The chroma sum (16 x the value); 4:4:4 has the sample itself.
                int ku, kv;
                if (sx == 0 && sy == 0)
                {
                    ku = 16 * (int)un[x];
                    kv = 16 * (int)vn[x];
                }
                else
                {
                    const int nc = ncol[(size_t)x], fc = fcol[(size_t)x];
                    ku = 9 * un[nc] + 3 * un[fc] + 3 * uf[nc] + uf[fc];
                    kv = 9 * vn[nc] + 3 * vn[fc] + 3 * vf[nc] + vf[fc];
                }
                const float yy = ylut[yr[x]];
                float       r, g, b;
                if (mode == 1)
                {
                    g = yy;
                    b = ((float)ku / 16.0f - y_off) / y_div;
                    r = ((float)kv / 16.0f - y_off) / y_div;
                }
                else
                {
                    const float cb = clut[(size_t)ku];
                    const float cr = clut[(size_t)kv];
                    if (mode == 2)
                    {
                        const float t = yy - cb;
                        g = yy + cb;
                        b = t - cr;
                        r = t + cr;
                    }
                    else
                    {
                        r = yy + r_cr * cr;
                        b = yy + b_cb * cb;
                        g = yy - (g_cr * cr + g_cb * cb) / kg;
                    }
                }
                o[0] = to8(r);
                o[1] = to8(g);
                o[2] = to8(b);
                o[3] = 255;
            }
        }
    };
    if (wide)
        rows(uint16_t());
    else
        rows(uint8_t());
}

// An alpha picture's luma into the alpha of `out`.
bool put_alpha(const Dav1dPicture& a, uint8_t* out, int w, int h, std::string& error)
{
    if (a.p.w != w || a.p.h != h)
    {
        error = "an AVIF whose alpha is not the size of its picture";
        return false;
    }
    const bool full = !a.seq_hdr || a.seq_hdr->color_range != 0;
    const float s = (float)(1 << (a.p.bpc - 8));
    const float maxv = (float)((1 << a.p.bpc) - 1);
    // A table over the code values, row pointers once a row: what a sample
    // at a time computed, without the per-sample work (review 2026-11-20b).
    std::vector<uint8_t> lut((size_t)1 << a.p.bpc);
    for (size_t i = 0; i < lut.size(); ++i)
    {
        const float v = (float)i;
        lut[i]        = to8(full ? v / maxv : (v - 16.0f * s) / (219.0f * s));
    }
    for (int y = 0; y < h; ++y)
    {
        const uint8_t* row = (const uint8_t*)a.data[0] + (ptrdiff_t)y * a.stride[0];
        uint8_t*       o   = out + (size_t)y * w * 4 + 3;
        if (a.p.bpc > 8)
            for (int x = 0; x < w; ++x, o += 4)
                *o = lut[((const uint16_t*)row)[x]];
        else
            for (int x = 0; x < w; ++x, o += 4)
                *o = lut[row[x]];
    }
    return true;
}

// Colour that was stored multiplied by its alpha, divided out again.
void unpremultiply(uint8_t* rgba, size_t pixels)
{
    for (size_t i = 0; i < pixels; ++i, rgba += 4)
    {
        const int a = rgba[3];
        if (a == 255 || a == 0)
            continue;
        for (int k = 0; k < 3; ++k)
        {
            const int v = (rgba[k] * 255 + a / 2) / a;
            rgba[k] = (uint8_t)(v > 255 ? 255 : v);
        }
    }
}

bool decode_av1(const uint8_t* data, size_t size, Picture& pic, std::string& error)
{
    Av1 dec;
    return dec.open(error) && dec.decode(data, size, pic.p, error);
}

// One coded item (av01) into RGBA; `alpha` true writes its luma as alpha.
bool decode_coded_item(const heif::File& f, const heif::Item& it, const heif::Props& colour_props,
                       const uint8_t* data, size_t size, bool alpha, std::vector<uint8_t>& rgba,
                       int& w, int& h, std::string& error)
{
    if (memcmp(it.type, "av01", 4) != 0)
    {
        error = std::string("an AVIF item of a kind DIL cannot decode (") + it.type + ")";
        return false;
    }
    std::vector<uint8_t> bytes;
    if (!heif::item_bytes(f, it, data, size, bytes, error))
        return false;
    Picture pic;
    if (!decode_av1(bytes.data(), bytes.size(), pic, error))
        return false;
    if (!alpha)
    {
        w = pic.p.p.w;
        h = pic.p.p.h;
        rgba.assign((size_t)w * h * 4, 255);
        to_rgba(pic.p, colour_of(colour_props, pic.p), rgba.data());
        return true;
    }
    return put_alpha(pic.p, rgba.data(), w, h, error);
}

// A picture item -- coded, or a grid of coded tiles -- into RGBA, or its
// alpha into an RGBA already the right size.
bool decode_item(const heif::File& f, const heif::Item& it, const uint8_t* data, size_t size,
                 bool alpha, std::vector<uint8_t>& rgba, int& w, int& h, std::string& error)
{
    if (memcmp(it.type, "grid", 4) != 0)
        return decode_coded_item(f, it, it.props, data, size, alpha, rgba, w, h, error);

    std::vector<uint8_t> gb;
    heif::Grid g;
    if (!heif::item_bytes(f, it, data, size, gb, error) || !heif::parse_grid(gb, g))
    {
        if (error.empty())
            error = "an AVIF grid that does not read";
        return false;
    }
    if ((size_t)g.rows * (size_t)g.cols != it.tiles.size())
    {
        error = "an AVIF grid with the wrong number of tiles";
        return false;
    }
    if ((uint64_t)g.width * g.height > kMaxPixels)
    {
        error = "an AVIF too large to decode";
        return false;
    }
    if (!alpha)
    {
        w = (int)g.width;
        h = (int)g.height;
        rgba.assign((size_t)w * h * 4, 255);
    }
    int tw = 0, th = 0;
    // One decoder for every tile, flushed between them: each tile is a picture
    // of its own, and opening dav1d once a tile was most of a big grid's
    // overhead (review 2026-11-20b).
    Av1 dec;
    if (!dec.open(error))
        return false;
    for (size_t k = 0; k < it.tiles.size(); ++k)
    {
        const heif::Item* t = f.item(it.tiles[k]);
        if (!t)
        {
            error = "an AVIF grid tile that is missing";
            return false;
        }
        std::vector<uint8_t> bytes;
        if (!heif::item_bytes(f, *t, data, size, bytes, error))
            return false;
        Picture pic;
        if (k > 0)
            dec.flush();
        if (!dec.decode(bytes.data(), bytes.size(), pic.p, error))
            return false;
        if (k == 0)
        {
            tw = pic.p.p.w;
            th = pic.p.p.h;
        }
        else if (pic.p.p.w != tw || pic.p.p.h != th)
        {
            error = "an AVIF grid whose tiles differ in size";
            return false;
        }
        std::vector<uint8_t> tile((size_t)tw * th * 4, 255);
        if (alpha)
        {
            if (!put_alpha(pic.p, tile.data(), tw, th, error))
                return false;
        }
        else
        {
            // The grid's own colr, if it has one, speaks for every tile.
            to_rgba(pic.p, colour_of(it.props.has_nclx ? it.props : t->props, pic.p), tile.data());
        }
        const int col = (int)(k % (size_t)g.cols), row = (int)(k / (size_t)g.cols);
        for (int y = 0; y < th; ++y)
        {
            const int oy = row * th + y;
            if (oy >= h)
                break;
            for (int x = 0; x < tw; ++x)
            {
                const int ox = col * tw + x;
                if (ox >= w)
                    break;
                uint8_t* o = &rgba[((size_t)oy * w + ox) * 4];
                const uint8_t* s = &tile[((size_t)y * tw + x) * 4];
                if (alpha)
                    o[3] = s[3];
                else
                    memcpy(o, s, 3);
            }
        }
    }
    return true;
}

bool decode_primary(const heif::File& f, const uint8_t* data, size_t size, std::vector<uint8_t>& rgba,
                    int& w, int& h, std::string& error)
{
    const heif::Item* it = f.item(f.primary);
    if (!it)
    {
        error = "an AVIF with no primary picture";
        return false;
    }
    if (!decode_item(f, *it, data, size, false, rgba, w, h, error))
        return false;
    if (const heif::Item* a = f.alpha_of(it->id))
    {
        if (!decode_item(f, *a, data, size, true, rgba, w, h, error))
            return false;
        if (it->prem_by == a->id)
            unpremultiply(rgba.data(), (size_t)w * h);
    }
    heif::apply_transforms(it->props, rgba, w, h);
    return true;
}

// A sequence, a sample at a time; a still, one frame.
class AvifReader : public FrameReader
{
public:
    bool open(const uint8_t* data, size_t size, std::string& error)
    {
        data_ = data;
        size_ = size;
        if (!heif::parse(data, size, f_, error))
            return false;
        track_ = f_.picture_track();
        // A sequence of one frame is still read as a sequence when there is no
        // primary item to fall back on (review 2026-11-20b).
        const bool has_primary = f_.item(f_.primary) != nullptr;
        if (track_ && !track_->samples.empty() &&
            (!has_primary || (track_->samples.size() > 1 && f_.sequence)))
        {
            alpha_ = f_.alpha_track_of(track_->id);
            if (!track_->props.has_size)
            {
                error = "an AVIF sequence that does not say its size";
                return false;
            }
            width_  = (int)track_->props.width;
            height_ = (int)track_->props.height;
            for (const heif::Sample& s : track_->samples)
            {
                // Up to 4.3e12 ms for a 32-bit duration over a timescale of 1:
                // held to what an int says, rather than cast past it.
                const uint64_t ms = (uint64_t)s.duration * 1000u / track_->timescale;
                delays_.push_back(shown_delay_ms(ms > 0x7FFFFFFFu ? 0x7FFFFFFF : (int)ms));
            }
            return true;
        }
        // A still: one frame, decoded now (the size is the decoded one's).
        track_ = nullptr;
        int w = 0, h = 0;
        if (f_.item(f_.primary))
        {
            if (!decode_primary(f_, data, size, still_, w, h, error))
                return false;
        }
        else
        {
            error = "an AVIF with no picture in it";
            return false;
        }
        width_  = w;
        height_ = h;
        delays_.push_back(100);
        return true;
    }

    bool next(std::string& error) override
    {
        if (!track_)
        {
            canvas_ = still_;
            index_ = 0;
            return true;
        }
        const int n = (int)track_->samples.size();
        const int i = index_ + 1 >= n ? 0 : index_ + 1;
        if (i == 0 || !opened_)
        {
            // From the start: the decoders hold the frames the next one is
            // predicted from, and frame 0 needs none.
            if (!colour_.open(error) || (alpha_ && !alpha_dec_.open(error)))
                return false;
            opened_ = true;
        }
        const heif::Sample& s = track_->samples[(size_t)i];
        if (s.offset > size_ || s.size > size_ - s.offset)
        {
            error = "an AVIF sequence whose samples are not in the file";
            return false;
        }
        Picture pic;
        if (!colour_.decode(data_ + s.offset, s.size, pic.p, error))
            return false;
        if (pic.p.p.w != width_ || pic.p.p.h != height_)
        {
            error = "an AVIF sequence whose frames change size";
            return false;
        }
        canvas_.assign((size_t)width_ * height_ * 4, 255);
        to_rgba(pic.p, colour_of(track_->props, pic.p), canvas_.data());
        if (alpha_ && (size_t)i < alpha_->samples.size())
        {
            const heif::Sample& as = alpha_->samples[(size_t)i];
            if (as.offset > size_ || as.size > size_ - as.offset)
            {
                error = "an AVIF sequence whose samples are not in the file";
                return false;
            }
            Picture ap;
            if (!alpha_dec_.decode(data_ + as.offset, as.size, ap.p, error) ||
                !put_alpha(ap.p, canvas_.data(), width_, height_, error))
                return false;
        }
        index_ = i;
        return true;
    }

    void rewind() override { index_ = -1; }

private:
    const uint8_t*       data_ = nullptr;
    size_t               size_ = 0;
    heif::File           f_;
    const heif::Track*   track_ = nullptr;
    const heif::Track*   alpha_ = nullptr;
    Av1                  colour_, alpha_dec_;
    bool                 opened_ = false;
    std::vector<uint8_t> still_;
};

} // namespace

bool decode_avif(const uint8_t* data, size_t size, std::vector<uint8_t>& rgba, int& width,
                 int& height, std::string& error)
{
    error.clear();
    rgba.clear();
    width = height = 0;
    heif::File f;
    if (!heif::parse(data, size, f, error))
        return false;
    if (f.item(f.primary))
        return decode_primary(f, data, size, rgba, width, height, error);

    // A sequence and nothing else: its first frame.
    AvifReader r;
    if (!r.open(data, size, error) || !r.next(error))
        return false;
    width  = r.width();
    height = r.height();
    rgba.assign(r.canvas(), r.canvas() + (size_t)width * height * 4);
    return true;
}

std::unique_ptr<FrameReader> open_avif(const uint8_t* data, size_t size, std::string& error)
{
    error.clear();
    std::unique_ptr<AvifReader> r(new AvifReader());
    if (!r->open(data, size, error))
        return nullptr;
    return std::unique_ptr<FrameReader>(r.release());
}

} // namespace dil
