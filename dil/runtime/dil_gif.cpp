// DIL - a GIF decoder. See dil_gif.h.
//
// The file is a canvas size, a palette, and a list of blocks: an image
// descriptor with LZW-coded indices, or an extension. A graphic control
// extension before an image says how long to hold it, which index is
// transparent, and what to do with the area afterwards -- leave it, clear it to
// the background, or put back what was underneath.
//
// Every frame comes out as the whole canvas, already composed, because that is
// what a renderer wants and because composing it here is the only place the
// disposal rules have to be understood.
//
// Compiled with -fno-exceptions: every failure is a false with a message.

#include "dil/runtime/dil_gif.h"

#include <string.h>

namespace dil {

namespace {

constexpr int kMaxCodes = 4096;

// A guard on how much a file may ask for: a canvas and a frame count whose
// product is more than this is refused rather than allocated.
constexpr size_t kMaxPixels = 32u * 1024u * 1024u;   // 128 MB of RGBA

struct Reader
{
    const uint8_t* p   = nullptr;
    const uint8_t* end = nullptr;
    bool           bad = false;

    bool has(size_t n) const { return (size_t)(end - p) >= n; }

    uint8_t u8()
    {
        if (p >= end) { bad = true; return 0; }
        return *p++;
    }
    uint16_t u16()
    {
        const uint8_t a = u8(), b = u8();
        return (uint16_t)(a | (b << 8));
    }
};

struct Colour
{
    uint8_t r = 0, g = 0, b = 0;
};

// The sub-block chain an extension or an image's data is written as: a length
// byte, that many bytes, and so on until a zero length.
bool gather(Reader& r, std::vector<uint8_t>& out)
{
    for (;;)
    {
        const uint8_t n = r.u8();
        if (r.bad)
            return false;
        if (n == 0)
            return true;
        if (!r.has(n))
            return false;
        out.insert(out.end(), r.p, r.p + n);
        r.p += n;
    }
}

bool skip_blocks(Reader& r)
{
    for (;;)
    {
        const uint8_t n = r.u8();
        if (r.bad)
            return false;
        if (n == 0)
            return true;
        if (!r.has(n))
            return false;
        r.p += n;
    }
}

// The dictionary LZW builds, kept by the reader from frame to frame rather
// than allocated for each one.
struct LzwTables
{
    uint16_t prefix[kMaxCodes];
    uint8_t  suffix[kMaxCodes];
    uint8_t  first[kMaxCodes];
};

// LZW, as GIF codes it: least significant bit first, a clear code that resets
// the dictionary, and codes that grow a bit at a time up to twelve.
bool lzw(const std::vector<uint8_t>& in, int min_code_size, std::vector<uint8_t>& out,
         size_t want, LzwTables& t)
{
    if (min_code_size < 1 || min_code_size > 8)
        return false;

    const int clear_code = 1 << min_code_size;
    const int end_code   = clear_code + 1;

    // Only the roots need setting: a code past them is read only once it has
    // been made, and making it writes all three.
    uint16_t* prefix = t.prefix;
    uint8_t*  suffix = t.suffix;
    uint8_t*  first  = t.first;
    for (int i = 0; i < clear_code; ++i)
    {
        suffix[(size_t)i] = (uint8_t)i;
        first[(size_t)i]  = (uint8_t)i;
    }

    int next_code = end_code + 1;
    int code_size = min_code_size + 1;
    int prev      = -1;

    uint32_t bits = 0;
    int      have = 0;
    size_t   at   = 0;

    uint8_t stack[kMaxCodes];

    out.clear();
    out.reserve(want);

    for (;;)
    {
        while (have < code_size)
        {
            if (at >= in.size())
            {
                // Ran out: what has been decoded stands, which is what every
                // other decoder does with a GIF whose last block is short.
                out.resize(want, 0);
                return true;
            }
            bits |= (uint32_t)in[at++] << have;
            have += 8;
        }
        const int code = (int)(bits & ((1u << code_size) - 1u));
        bits >>= code_size;
        have -= code_size;

        if (code == clear_code)
        {
            next_code = end_code + 1;
            code_size = min_code_size + 1;
            prev      = -1;
            continue;
        }
        if (code == end_code)
            break;

        int    c = code;
        size_t n = 0;
        if (code > next_code)
            return false;                      // a code that was never made
        if (code == next_code)
        {
            if (prev < 0)
                return false;
            stack[n++] = first[(size_t)prev];
            c = prev;
        }
        while (c >= clear_code)
        {
            if (n >= (size_t)kMaxCodes)
                return false;                  // a cycle in the dictionary
            stack[n++] = suffix[(size_t)c];
            c = prefix[(size_t)c];
        }
        stack[n++] = (uint8_t)c;

        const uint8_t head = (uint8_t)c;
        while (n > 0)
        {
            if (out.size() >= want)
                break;
            out.push_back(stack[--n]);
        }

        if (prev >= 0 && next_code < kMaxCodes)
        {
            prefix[(size_t)next_code] = (uint16_t)prev;
            suffix[(size_t)next_code] = head;
            first[(size_t)next_code]  = first[(size_t)prev];
            ++next_code;
            if (next_code == (1 << code_size) && code_size < 12)
                ++code_size;
        }
        prev = code;

        if (out.size() >= want)
            break;
    }

    out.resize(want, 0);
    return true;
}

// The rows an interlaced GIF is written in: every eighth from 0, every eighth
// from 4, every fourth from 2, every second from 1.
int interlaced_row(int i, int h)
{
    int y = i;
    for (int pass = 0; pass < 4; ++pass)
    {
        static const int kStart[4] = { 0, 4, 2, 1 };
        static const int kStep[4]  = { 8, 8, 4, 2 };
        const int rows = (h - kStart[pass] + kStep[pass] - 1) / kStep[pass];
        if (y < rows)
            return kStart[pass] + y * kStep[pass];
        y -= rows;
    }
    return 0;
}


// Where an image descriptor's data starts, and what its graphic control
// extension said: what is known of a frame before its pixels are decoded.
struct FrameIndex
{
    size_t at          = 0;     // the byte after the 0x2C
    int    delay_ms    = 100;
    int    transparent = -1;
    int    disposal    = 0;
};

class GifReader : public FrameReader
{
public:
    // Walks the file's blocks once: every frame is found and its sub-blocks
    // checked, so a file cut short fails here rather than halfway through
    // playing. `max_frames` greater than 0 stops after that many.
    bool open(const uint8_t* data, size_t size, std::string& error, int max_frames)
    {
        error.clear();
        if (!is_gif(data, size))
            return false;
        data_ = data;
        size_ = size;

        Reader r;
        r.p   = data + 6;
        r.end = data + size;

        width_  = r.u16();
        height_ = r.u16();
        const uint8_t flags = r.u8();
        bg_index_ = r.u8();
        r.u8();   // pixel aspect ratio, which nothing has used in thirty years

        if (width_ <= 0 || height_ <= 0 || r.bad)
        {
            error = "a GIF with no canvas";
            return false;
        }
        if ((size_t)width_ * height_ > kMaxPixels)
        {
            error = "a GIF too large to decode";
            return false;
        }

        if (flags & 0x80)
        {
            const int n = 2 << (flags & 7);
            global_.resize((size_t)n);
            for (int i = 0; i < n; ++i)
            {
                global_[(size_t)i].r = r.u8();
                global_[(size_t)i].g = r.u8();
                global_[(size_t)i].b = r.u8();
            }
        }
        if (r.bad)
        {
            error = "a GIF whose colour table is cut short";
            return false;
        }

        // From the graphic control extension before the next image.
        FrameIndex next;
        for (;;)
        {
            const uint8_t block = r.u8();
            if (r.bad)
                break;

            if (block == 0x3B)          // trailer
                break;

            if (block == 0x21)          // extension
            {
                const uint8_t kind = r.u8();
                if (kind == 0xF9)
                {
                    const uint8_t n = r.u8();
                    if (n != 4 || !r.has(5))
                    {
                        error = "a graphic control extension that is not four bytes";
                        return false;
                    }
                    const uint8_t gflags = r.u8();
                    next.delay_ms = r.u16() * 10;
                    {
                        const uint8_t t = r.u8();
                        next.transparent = (gflags & 1) ? t : -1;
                    }
                    r.u8();             // the block terminator
                    next.disposal = (gflags >> 2) & 7;
                    // What every browser does with a delay too short to show.
                    next.delay_ms = shown_delay_ms(next.delay_ms);
                }
                else if (!skip_blocks(r))
                {
                    error = "an extension block that is cut short";
                    return false;
                }
                continue;
            }

            if (block != 0x2C)          // not an image descriptor: nothing else is valid
                continue;

            next.at = (size_t)(r.p - data);
            r.u16();
            r.u16();
            const int fw = r.u16();
            const int fh = r.u16();
            const uint8_t iflags = r.u8();
            if (r.bad)
            {
                error = "an image descriptor that is cut short";
                return false;
            }
            if (fw <= 0 || fh <= 0)
            {
                error = "a frame with no size";
                return false;
            }
            if (iflags & 0x80)
            {
                const size_t n = (size_t)(2 << (iflags & 7)) * 3;
                if (!r.has(n))
                {
                    error = "a GIF whose colour table is cut short";
                    return false;
                }
                r.p += n;
            }
            else if (global_.empty())
            {
                error = "a GIF frame with no colour table";
                return false;
            }
            r.u8();   // the LZW minimum code size
            if (!skip_blocks(r))
            {
                error = "image data that is cut short";
                return false;
            }
            if ((size_t)fw * fh > kMaxPixels)
            {
                error = "a GIF frame too large to decode";
                return false;
            }
            frames_.push_back(next);
            delays_.push_back(next.delay_ms);
            if (max_frames > 0 && (int)frames_.size() >= max_frames)
                break;

            // The next frame brings its own control extension, or none at all.
            next = FrameIndex();
        }

        if (frames_.empty())
        {
            error = "a GIF with no frames in it";
            return false;
        }
        return true;
    }

    bool next(std::string& error) override
    {
        const int i = index_ + 1 >= (int)frames_.size() ? 0 : index_ + 1;
        const size_t pixels = (size_t)width_ * height_;

        if (i == 0)
        {
            canvas_.assign(pixels * 4, 0);
            saved_.clear();
        }
        else if (last_disposal_ == 2)
        {
            // Back to the background, which is transparent when the GIF said a
            // transparent index and the background colour otherwise.
            for (int row = 0; last_w_ > 0 && row < last_h_; ++row)
            {
                uint8_t* dst = &canvas_[((size_t)(last_y_ + row) * width_ + last_x_) * 4];
                for (int x = 0; x < last_w_; ++x, dst += 4)
                {
                    dst[0] = last_bg_[0];
                    dst[1] = last_bg_[1];
                    dst[2] = last_bg_[2];
                    dst[3] = last_bg_[3];
                }
            }
        }
        else if (last_disposal_ == 3 && !saved_.empty())
        {
            // What was under the last frame, put back: only its rectangle
            // was kept, since nothing else changed.
            const size_t row_bytes = (size_t)last_w_ * 4;
            for (int row = 0; row < last_h_; ++row)
                memcpy(&canvas_[((size_t)(last_y_ + row) * width_ + last_x_) * 4], &saved_[(size_t)row * row_bytes],
                       row_bytes);
        }

        const FrameIndex& f = frames_[(size_t)i];
        Reader r;
        r.p   = data_ + f.at;
        r.end = data_ + size_;

        const int fx = r.u16();
        const int fy = r.u16();
        const int fw = r.u16();
        const int fh = r.u16();
        const uint8_t iflags = r.u8();
        // A frame reaching past the canvas is cut to it, as browsers do --
        // encoders that write one are common enough -- rather than refused.
        // The indices are still decoded whole; only what lands inside is drawn.
        const int draw_w = fx >= width_ ? 0 : (fx + fw > width_ ? width_ - fx : fw);
        const int draw_h = fy >= height_ ? 0 : (fy + fh > height_ ? height_ - fy : fh);

        std::vector<Colour> local;
        if (iflags & 0x80)
        {
            const int n = 2 << (iflags & 7);
            local.resize((size_t)n);
            for (int k = 0; k < n; ++k)
            {
                local[(size_t)k].r = r.u8();
                local[(size_t)k].g = r.u8();
                local[(size_t)k].b = r.u8();
            }
        }
        const std::vector<Colour>& palette = local.empty() ? global_ : local;

        const int min_code_size = r.u8();
        lzw_in_.clear();
        if (!gather(r, lzw_in_))
        {
            error = "image data that is cut short";
            return false;
        }
        if (!lzw(lzw_in_, min_code_size, indices_, (size_t)fw * fh, lzw_))
        {
            error = "image data that does not decode";
            return false;
        }

        // What this frame's disposal will want back: the rectangle it draws over.
        if (f.disposal == 3)
        {
            const size_t row_bytes = (size_t)(draw_w > 0 ? draw_w : 0) * 4;
            saved_.resize(row_bytes * (size_t)(draw_h > 0 ? draw_h : 0));
            for (int row = 0; row_bytes && row < draw_h; ++row)
                memcpy(&saved_[(size_t)row * row_bytes], &canvas_[((size_t)(fy + row) * width_ + fx) * 4], row_bytes);
        }

        const bool interlaced = (iflags & 0x40) != 0;
        for (int row = 0; row < fh; ++row)
        {
            const int fr = interlaced ? interlaced_row(row, fh) : row;
            if (fr >= draw_h || draw_w <= 0)
                continue;
            const int y = fy + fr;
            const uint8_t* src = &indices_[(size_t)row * fw];
            uint8_t* dst = &canvas_[((size_t)y * width_ + fx) * 4];
            for (int x = 0; x < draw_w; ++x, dst += 4)
            {
                const int idx = src[x];
                if (idx == f.transparent)
                    continue;       // what is underneath stays
                const Colour& c = palette[(size_t)(idx < (int)palette.size() ? idx : 0)];
                dst[0] = c.r;
                dst[1] = c.g;
                dst[2] = c.b;
                dst[3] = 255;
            }
        }

        // What this frame leaves for the next one to undo.
        last_disposal_ = f.disposal;
        last_x_ = fx;
        last_y_ = fy;
        last_w_ = draw_w;
        last_h_ = draw_h;
        // The background index is the logical screen's, so it names a colour
        // of the global table, never a frame's local one (review 2026-11-20c).
        if (f.transparent >= 0 || bg_index_ >= (int)global_.size())
        {
            last_bg_[0] = last_bg_[1] = last_bg_[2] = last_bg_[3] = 0;
        }
        else
        {
            const Colour& c = global_[(size_t)bg_index_];
            last_bg_[0] = c.r;
            last_bg_[1] = c.g;
            last_bg_[2] = c.b;
            last_bg_[3] = 255;
        }
        if (f.disposal != 3)
            saved_.clear();   // held only while a frame may want it back

        index_ = i;
        return true;
    }

    void rewind() override { index_ = -1; }

private:
    const uint8_t*          data_ = nullptr;
    size_t                  size_ = 0;
    int                     bg_index_ = 0;
    std::vector<Colour>     global_;
    std::vector<FrameIndex> frames_;
    std::vector<uint8_t>    saved_;   // under the last frame, its rectangle only (disposal 3)
    std::vector<uint8_t>    lzw_in_, indices_;
    LzwTables               lzw_;

    int     last_disposal_ = 0;
    int     last_x_ = 0, last_y_ = 0, last_w_ = 0, last_h_ = 0;
    uint8_t last_bg_[4] = {};
};

} // namespace

bool is_gif(const uint8_t* data, size_t size)
{
    return data && size >= 6 && memcmp(data, "GIF8", 4) == 0 &&
           (data[4] == '7' || data[4] == '9') && data[5] == 'a';
}

bool decode_gif(const uint8_t* data, size_t size, std::vector<GifFrame>& frames,
                int& width, int& height, std::string& error, int max_frames)
{
    error.clear();
    frames.clear();
    width = height = 0;

    // On the heap: the reader holds its LZW tables, 16 KB, and this may run on a
    // worker's small stack.
    std::unique_ptr<GifReader> reader(new GifReader());
    GifReader&                 r = *reader;
    if (!r.open(data, size, error, max_frames))
        return false;

    const size_t pixels = (size_t)r.width() * r.height();
    for (int i = 0; i < r.frame_count(); ++i)
    {
        // Counted before the copy is made, not after.
        if ((frames.size() + 1) * pixels > kMaxPixels)
        {
            error = "a GIF with more frames than DIL will hold";
            frames.clear();
            return false;
        }
        if (!r.next(error))
        {
            frames.clear();
            return false;
        }
        GifFrame f;
        f.rgba.assign(r.canvas(), r.canvas() + pixels * 4);
        f.delay_ms = r.delay_ms(i);
        frames.push_back(std::move(f));
    }

    width  = r.width();
    height = r.height();
    return true;
}

std::unique_ptr<FrameReader> open_gif(const uint8_t* data, size_t size, std::string& error)
{
    std::unique_ptr<GifReader> r(new GifReader());
    if (!r->open(data, size, error, 0))
    {
        if (error.empty())
            error = "not a GIF";
        return nullptr;
    }
    return std::unique_ptr<FrameReader>(r.release());
}

} // namespace dil
