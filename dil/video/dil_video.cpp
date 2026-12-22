// dil::video: the Player (demuxing, decoding, the clock, the sound), first
// frames, and the warm list. See dil_video.h and dil_video_player.h.

#include "dil/video/dil_video.h"
#include "dil/video/dil_video_player.h"

#include "dil/audio/dil_audio.h"
#include "dil/render/dil_gpu.h"
#include "dil/runtime/dil_log.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#else
#include <errno.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace dil {
namespace video {

namespace {

constexpr int kQueueMax    = 6;    // frames decoded ahead
constexpr int kExtraHw     = 10;   // the decoder's surfaces beyond its own need: the queue, what is shown
constexpr int kAudioRate   = 48000;
constexpr int kAudioRing   = kAudioRate * 2 * 2;   // two seconds of stereo samples

std::string ff_error(const Ff* f, int code)
{
    char buf[128] = {};
    f->av_strerror(code, buf, sizeof buf);
    return buf;
}

//-----------------------------------------------------------------------------
// Reading the file: shared with whoever deletes it, and leaving its access time
//-----------------------------------------------------------------------------

struct FileIn
{
#if defined(_WIN32)
    HANDLE h = INVALID_HANDLE_VALUE;
#else
    int fd = -1;
#endif
    int64_t size = 0;
    ~FileIn()
    {
#if defined(_WIN32)
        if (h != INVALID_HANDLE_VALUE)
            ::CloseHandle(h);
#else
        if (fd >= 0)
            ::close(fd);
#endif
    }
};

bool file_open(const std::string& path, FileIn& in, std::string& err)
{
#if defined(_WIN32)
    const int    n = ::MultiByteToWideChar(CP_UTF8, 0, path.data(), (int)path.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, path.data(), (int)path.size(), &w[0], n);
    if (w.size() >= 240 && w.compare(0, 4, L"\\\\?\\") != 0)
    {
        // Nothing normalises a \\?\ path: a forward slash in it names nothing.
        std::replace(w.begin(), w.end(), L'/', L'\\');
        w = w.compare(0, 2, L"\\\\") == 0 ? L"\\\\?\\UNC\\" + w.substr(2) : L"\\\\?\\" + w;
    }
    const DWORD share = FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE;
    in.h = ::CreateFileW(w.c_str(), GENERIC_READ | FILE_WRITE_ATTRIBUTES, share, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in.h != INVALID_HANDLE_VALUE)
    {
        const FILETIME keep{ 0xFFFFFFFFu, 0xFFFFFFFFu };
        ::SetFileTime(in.h, nullptr, &keep, nullptr);
    }
    else
        in.h = ::CreateFileW(w.c_str(), GENERIC_READ, share, nullptr, OPEN_EXISTING, 0, nullptr);
    if (in.h == INVALID_HANDLE_VALUE)
    {
        err = "cannot open the file (error " + std::to_string(::GetLastError()) + ")";
        return false;
    }
    LARGE_INTEGER s{};
    ::GetFileSizeEx(in.h, &s);
    in.size = s.QuadPart;
    return true;
#else
    in.fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOATIME);
    if (in.fd < 0 && errno == EPERM)
        in.fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (in.fd < 0)
    {
        err = std::string("cannot open the file: ") + strerror(errno);
        return false;
    }
    struct stat st;
    if (::fstat(in.fd, &st) == 0)
        in.size = (int64_t)st.st_size;
    return true;
#endif
}

int read_cb(void* opaque, uint8_t* buf, int n)
{
    FileIn* in = (FileIn*)opaque;
#if defined(_WIN32)
    DWORD got = 0;
    if (!::ReadFile(in->h, buf, (DWORD)n, &got, nullptr))
        return AVERROR(EIO);
    return got ? (int)got : AVERROR_EOF;
#else
    ssize_t got;
    do
        got = ::read(in->fd, buf, (size_t)n);
    while (got < 0 && errno == EINTR);
    return got > 0 ? (int)got : got == 0 ? AVERROR_EOF : AVERROR(EIO);
#endif
}

int64_t seek_cb(void* opaque, int64_t offset, int whence)
{
    FileIn* in = (FileIn*)opaque;
    if (whence & AVSEEK_SIZE)
        return in->size;
    whence &= ~AVSEEK_FORCE;
#if defined(_WIN32)
    LARGE_INTEGER to{}, now{};
    to.QuadPart = offset;
    if (!::SetFilePointerEx(in->h, to, &now, whence == SEEK_SET ? FILE_BEGIN : whence == SEEK_CUR ? FILE_CURRENT : FILE_END))
        return AVERROR(EIO);
    return now.QuadPart;
#else
    const off_t r = ::lseek(in->fd, (off_t)offset, whence);
    return r < 0 ? AVERROR(EIO) : (int64_t)r;
#endif
}

// Opens `path` for demuxing, its streams looked into only as far as needed.
bool open_demux(const Ff* f, const std::string& path, FileIn*& in, AVIOContext*& avio, AVFormatContext*& fmt, std::string& err)
{
    in = new FileIn();
    if (!file_open(path, *in, err))
    {
        delete in;
        in = nullptr;
        return false;
    }
    const int size = 1 << 17;
    uint8_t*  buf  = (uint8_t*)f->av_malloc((size_t)size);
    avio           = f->avio_alloc_context(buf, size, 0, in, &read_cb, nullptr, &seek_cb);
    fmt            = f->avformat_alloc_context();
    fmt->pb        = avio;
    fmt->max_analyze_duration = AV_TIME_BASE;   // a second of looking, at most
    fmt->probesize            = 2 * 1024 * 1024;
    int r = f->avformat_open_input(&fmt, path.c_str(), nullptr, nullptr);
    if (r >= 0)
        r = f->avformat_find_stream_info(fmt, nullptr);
    if (r < 0)
    {
        err = "not a video that can be read (" + ff_error(f, r) + ")";
        if (fmt)
            f->avformat_close_input(&fmt);
        f->av_free(avio->buffer);
        f->avio_context_free(&avio);
        delete in;
        in = nullptr;
        return false;
    }
    return true;
}

void close_demux(const Ff* f, FileIn*& in, AVIOContext*& avio, AVFormatContext*& fmt)
{
    if (fmt)
        f->avformat_close_input(&fmt);
    if (avio)
    {
        f->av_free(avio->buffer);
        f->avio_context_free(&avio);
    }
    delete in;
    in = nullptr;
}

// Degrees clockwise that make the stream upright: 0, 90, 180 or 270.
int stream_rotation(const Ff* f, const AVStream* st)
{
    const AVPacketSideData* sd =
        f->av_packet_side_data_get(st->codecpar->coded_side_data, st->codecpar->nb_coded_side_data, AV_PKT_DATA_DISPLAYMATRIX);
    if (!sd || sd->size < 9 * 4)
        return 0;
    const double a = -f->av_display_rotation_get((const int32_t*)sd->data);
    if (std::isnan(a))
        return 0;
    int d = (int)std::lround(a / 90.0) * 90;
    d %= 360;
    return d < 0 ? d + 360 : d;
}

// The upright size, sample aspect ratio applied.
void upright_size(const AVStream* st, int rotation, int& w, int& h)
{
    w = st->codecpar->width;
    h = st->codecpar->height;
    const AVRational sar = st->sample_aspect_ratio.num > 0 ? st->sample_aspect_ratio : st->codecpar->sample_aspect_ratio;
    if (sar.num > 0 && sar.den > 0 && sar.num != sar.den)
        w = (int)std::lround((double)w * sar.num / sar.den);
    if (rotation % 180)
        std::swap(w, h);
}

// The largest size with w x h's shape inside the box; never larger than w x h.
void fit_into(int w, int h, int box_w, int box_h, int& out_w, int& out_h)
{
    out_w = w;
    out_h = h;
    if (box_w <= 0 || box_h <= 0 || w <= 0 || h <= 0)
        return;
    const double s = std::min(std::min((double)box_w / w, (double)box_h / h), 1.0);
    out_w          = std::max(1, (int)std::lround(w * s));
    out_h          = std::max(1, (int)std::lround(h * s));
}

//-----------------------------------------------------------------------------
// Software conversion: to straight RGBA, HDR tone-mapped
//-----------------------------------------------------------------------------

int sws_space(const Ff*, const AVFrame* f)
{
    switch (f->colorspace)
    {
    case AVCOL_SPC_BT709:      return SWS_CS_ITU709;
    case AVCOL_SPC_BT2020_NCL:
    case AVCOL_SPC_BT2020_CL:  return SWS_CS_BT2020;
    case AVCOL_SPC_BT470BG:
    case AVCOL_SPC_SMPTE170M:  return SWS_CS_ITU601;
    default:                   return f->height >= 720 ? SWS_CS_ITU709 : SWS_CS_ITU601;
    }
}

// Linear light (1.0 = SDR white, 203 nits) for each 16-bit code value.
const float* transfer_table(bool pq)
{
    static float pq_table[65536], hlg_table[65536];
    static std::once_flag once;
    std::call_once(once, [] {
        for (int i = 0; i < 65536; ++i)
        {
            const double e = i / 65535.0;
            const double m1 = 2610.0 / 16384, m2 = 2523.0 / 4096 * 128, c1 = 3424.0 / 4096, c2 = 2413.0 / 4096 * 32,
                         c3 = 2392.0 / 4096 * 32;
            const double p  = std::pow(e, 1.0 / m2);
            const double l  = std::pow(std::max(p - c1, 0.0) / (c2 - c3 * p), 1.0 / m1);   // of 10000 nits
            pq_table[i]     = (float)(l * 10000.0 / 203.0);
            const double a = 0.17883277, b = 0.28466892, c = 0.55991073;
            const double s = e <= 0.5 ? e * e / 3.0 : (std::exp((e - c) / a) + b) / 12.0;  // scene light
            hlg_table[i]   = (float)(std::pow(s, 1.2) * 1000.0 / 203.0);                   // on a 1000-nit display
        }
    });
    return pq ? pq_table : hlg_table;
}

const uint8_t* srgb_table()
{
    static uint8_t table[4097];
    static std::once_flag once;
    std::call_once(once, [] {
        for (int i = 0; i <= 4096; ++i)
        {
            const double l = i / 4096.0;
            const double v = l <= 0.0031308 ? 12.92 * l : 1.055 * std::pow(l, 1 / 2.4) - 0.055;
            table[i]       = (uint8_t)std::lround(v * 255.0);
        }
    });
    return table;
}

// RGB48 in BT.2020 PQ or HLG, to RGBA8 in BT.709.
void tone_map(const uint16_t* src, int src_stride_px, uint8_t* dst, int w, int h, bool pq)
{
    const float*   lin  = transfer_table(pq);
    const uint8_t* srgb = srgb_table();
    const float    peak = 1000.0f / 203.0f, inv = 1.0f / (peak * peak);
    auto map = [&](float c) -> uint8_t {
        c = c < 0.0f ? 0.0f : c;
        c = c * (1.0f + c * inv) / (1.0f + c);   // extended Reinhard
        return srgb[c >= 1.0f ? 4096 : (int)(c * 4096.0f)];
    };
    for (int y = 0; y < h; ++y)
    {
        const uint16_t* s = src + (size_t)y * src_stride_px * 3;
        uint8_t*        d = dst + (size_t)y * w * 4;
        for (int x = 0; x < w; ++x, s += 3, d += 4)
        {
            const float r = lin[s[0]], g = lin[s[1]], b = lin[s[2]];
            d[0] = map(1.6605f * r - 0.5876f * g - 0.0728f * b);
            d[1] = map(-0.1246f * r + 1.1329f * g - 0.0083f * b);
            d[2] = map(-0.0182f * r - 0.1006f * g + 1.1187f * b);
            d[3] = 255;
        }
    }
}

// `src`, scaled to w x h after turning by `rotation`, as RGBA.
bool to_rgba(const Ff* f, SwsContext*& sws, const AVFrame* src, int w, int h, int rotation, std::vector<uint8_t>& out)
{
    const int  sw  = rotation % 180 ? h : w;
    const int  sh  = rotation % 180 ? w : h;
    const bool hdr = frame_is_hdr(src);
    const AVPixelFormat dst_fmt = hdr ? AV_PIX_FMT_RGB48LE : AV_PIX_FMT_RGBA;
    sws = f->sws_getCachedContext(sws, src->width, src->height, (AVPixelFormat)src->format, sw, sh, dst_fmt, SWS_BILINEAR,
                                  nullptr, nullptr, nullptr);
    if (!sws)
        return false;
    f->sws_setColorspaceDetails(sws, f->sws_getCoefficients(sws_space(f, src)), src->color_range == AVCOL_RANGE_JPEG,
                                f->sws_getCoefficients(SWS_CS_DEFAULT), 1, 0, 1 << 16, 1 << 16);
    // Rows 64 pixels apart (rounded up), packed tight afterwards. swscale's SIMD
    // writes whole blocks of pixels: into a tight buffer an unscaled yuv420p ->
    // RGBA row 360 wide spills 8 pixels past its end, off the end of the buffer
    // on the last row (heap corruption, a crash later on a free), and a row 420
    // wide has its last 4 pixels left unwritten (black). With room after each
    // row neither happens (an app's files).
    std::vector<uint8_t> scaled;
    const int            bpp    = hdr ? 6 : 4;
    const int            row    = sw * bpp;
    const int            stride = ((sw + 63) & ~63) * bpp;
    scaled.resize((size_t)stride * sh);
    uint8_t* planes[4]  = { scaled.data(), nullptr, nullptr, nullptr };
    int      strides[4] = { stride, 0, 0, 0 };
    f->sws_scale(sws, src->data, src->linesize, 0, src->height, planes, strides);
    if (stride != row)
    {
        for (int y = 1; y < sh; ++y)
            std::memmove(scaled.data() + (size_t)y * row, scaled.data() + (size_t)y * stride, (size_t)row);
        scaled.resize((size_t)row * sh);
    }

    std::vector<uint8_t> rgba;
    if (hdr)
    {
        rgba.resize((size_t)sw * sh * 4);
        tone_map((const uint16_t*)scaled.data(), sw, rgba.data(), sw, sh, src->color_trc == AVCOL_TRC_SMPTE2084);
    }
    else
        rgba.swap(scaled);

    if (rotation == 0)
    {
        out.swap(rgba);
        return true;
    }
    out.resize((size_t)w * h * 4);
    const uint32_t* s = (const uint32_t*)rgba.data();
    uint32_t*       d = (uint32_t*)out.data();
    for (int y = 0; y < sh; ++y)
        for (int x = 0; x < sw; ++x)
        {
            const uint32_t p = s[(size_t)y * sw + x];
            if (rotation == 90)
                d[(size_t)x * w + (w - 1 - y)] = p;
            else if (rotation == 180)
                d[(size_t)(h - 1 - y) * w + (w - 1 - x)] = p;
            else
                d[(size_t)(h - 1 - x) * w + y] = p;
        }
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// The sound: a ring the decoder fills and the mixer drains
//-----------------------------------------------------------------------------

class Voice : public audio::Voice
{
public:
    std::atomic<double> clock{ 0.0 };   // the picture's clock: the sound follows it

    Voice() : ring_((size_t)kAudioRing) {}
    int sample_rate() const override { return kAudioRate; }
    int channels() const override { return 2; }

    // Decoder thread. False when `give_up` came true while waiting for room.
    template <typename GiveUp>
    bool write(const float* s, int frames, double pts, GiveUp give_up)
    {
        const uint64_t w   = write_.load(std::memory_order_relaxed);
        const int64_t  now = (int64_t)std::llround(pts * kAudioRate);
        const int64_t  was = (int64_t)(w / 2) + origin_.load(std::memory_order_relaxed);
        if (std::llabs(now - was) > kAudioRate / 20)
            origin_.store(now - (int64_t)(w / 2), std::memory_order_relaxed);   // a seek, or a loop
        size_t left = (size_t)frames * 2;
        while (left)
        {
            const uint64_t at = write_.load(std::memory_order_relaxed);
            const size_t   room = ring_.size() - (size_t)(at - read_.load(std::memory_order_acquire));
            if (!room)
            {
                if (give_up())
                    return false;
                std::this_thread::sleep_for(std::chrono::milliseconds(4));
                continue;
            }
            const size_t pos = (size_t)(at % ring_.size());
            const size_t n   = std::min(std::min(left, room), ring_.size() - pos);
            std::memcpy(ring_.data() + pos, s, n * sizeof(float));
            s += n;
            left -= n;
            write_.store(at + n, std::memory_order_release);
        }
        return true;
    }

    // What is queued is no longer wanted (a seek). The audio thread drops it.
    void flush() { flush_to_.store(write_.load(std::memory_order_acquire), std::memory_order_release); }

    int pull(float* out, int frames) override
    {
        const uint64_t flush_at = flush_to_.exchange(0, std::memory_order_acq_rel);
        if (flush_at)
            read_.store(flush_at, std::memory_order_release);
        uint64_t       r    = read_.load(std::memory_order_acquire);
        const uint64_t w    = write_.load(std::memory_order_acquire);
        const double   here = (double)((int64_t)(r / 2) + origin_.load(std::memory_order_relaxed)) / kAudioRate;
        const double   lead = here - clock.load(std::memory_order_relaxed);
        if (w == r || lead > 0.05)
        {
            std::memset(out, 0, (size_t)frames * 2 * sizeof(float));   // early, or nothing yet
            return frames;
        }
        if (lead < -0.08)
        {
            // Behind the picture: catch up by what is behind.
            const uint64_t skip = std::min<uint64_t>(w - r, (uint64_t)(-lead * kAudioRate) * 2);
            r += skip;
        }
        size_t       want = (size_t)frames * 2;
        const size_t have = (size_t)std::min<uint64_t>(w - r, want);
        for (size_t i = 0; i < have; ++i)
            out[i] = ring_[(size_t)((r + i) % ring_.size())];
        if (have < want)
            std::memset(out + have, 0, (want - have) * sizeof(float));
        read_.store(r + have, std::memory_order_release);
        return frames;
    }

private:
    std::vector<float>    ring_;
    std::atomic<uint64_t> read_{ 0 }, write_{ 0 }, flush_to_{ 0 };
    std::atomic<int64_t>  origin_{ 0 };   // sample time of ring position 0
};

//-----------------------------------------------------------------------------
// The Player
//-----------------------------------------------------------------------------

Frame::~Frame()
{
    if (hw)
        if (const Ff* f = ff())
            f->av_frame_free(&hw);
}

Player::Player(std::string path, AVBufferRef* hw_device) : path_(std::move(path)), hw_device_(hw_device)
{
    thread_ = std::thread([this] { run(); });
}

Player::~Player()
{
    stop();
    const Ff* f = ff();
    if (!f)
        return;
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
    }
    current_.reset();
    if (voice_id_)
        audio::mixer::stop(voice_id_);
    close_audio();
    if (vctx_)
        f->avcodec_free_context(&vctx_);
    if (sws_)
        f->sws_freeContext(sws_);
    hw_convert_free(conv_);
    if (tmp_)
        f->av_frame_free(&tmp_);
    FileIn* in = (FileIn*)input_;
    close_demux(f, in, avio_, fmt_);
    if (hw_device_)
        f->av_buffer_unref(&hw_device_);
}

void Player::stop()
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        quit_ = true;
    }
    quit_atomic_.store(true);
    cv_.notify_all();
    if (thread_.joinable())
        thread_.join();
}

void Player::set_error(const std::string& e)
{
    std::lock_guard<std::mutex> lk(mu_);
    error_  = e;
    failed_ = true;
}

bool Player::failed(std::string* err) const
{
    std::lock_guard<std::mutex> lk(mu_);
    if (failed_ && err)
        *err = error_;
    return failed_;
}

void Player::display_size(int& w, int& h) const
{
    w = disp_w_.load();
    h = disp_h_.load();
}

void Player::set_target(int w, int h)
{
    std::lock_guard<std::mutex> lk(mu_);
    target_w_ = w;
    target_h_ = h;
}

void Player::set_playing(bool on, double now)
{
    if (on == playing_)
        return;
    playing_ = on;
    if (on)
    {
        base_pts_  = paused_at_;
        base_wall_ = now;
    }
    else if (started_)
        paused_at_ = awaiting_present_ ? base_pts_ : base_pts_ + (now - base_wall_);
    if (voice_id_)
        audio::mixer::set_paused(voice_id_, !on);
}

void Player::set_muted(bool on)
{
    if (on == muted_)
        return;
    // The file may still be opening: asked again next frame, rather than
    // latched as unmuted with nothing to hear for as long as this player lives.
    if (!on && !has_audio_.load())
        return;
    muted_ = on;
    if (on)
    {
        want_audio_.store(false);
        if (voice_id_)
            audio::mixer::stop(voice_id_);
        voice_id_ = 0;
        voice_.reset();
    }
    else if (has_audio_.load())
    {
        // Nothing of the sound is opened or decoded until here.
        voice_ = std::make_shared<Voice>();
        voice_->clock.store(clock_.load());
        {
            std::lock_guard<std::mutex> lk(mu_);
            voice_for_decoder_ = voice_;
        }
        voice_id_ = audio::mixer::play(voice_);
        if (voice_id_ && !playing_)
            audio::mixer::set_paused(voice_id_, true);
        want_audio_.store(voice_id_ != 0);
        cv_.notify_all();
    }
}

void Player::set_loop(bool on)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (want_loop_ == on)
            return;
        want_loop_ = on;
    }
    cv_.notify_all();
}

void Player::seek(double seconds)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        queue_.clear();
        seek_to_ = std::max(seconds, 0.0);
    }
    // Not past the end: position() reads the clock.
    const double d = duration_.load();
    if (d > 0.0 && seconds > d)
        seconds = d;
    started_   = false;
    paused_at_ = seconds;
    clock_.store(seconds);
    if (voice_)
        voice_->flush();
    cv_.notify_all();
}

void Player::rewind_to_warm()
{
    set_muted(true);
    playing_ = false;
    seek(0.0);
    shown_any_ = false;
    current_.reset();
}

void Player::fall_back_to_software() { want_software_.store(true); cv_.notify_all(); }

void Player::set_waiting(bool on)
{
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (waiting_ == on)
            return;
        waiting_ = on;
    }
    cv_.notify_all();   // taken for the screen: the decoder fills the queue
}

void Player::first_presented() { presented_ = true; }

double Player::position() const
{
    const double d = duration_.load(), c = clock_.load();
    // Exactly the end is the end: a seek there (a bar dragged all the way) would read 0.0
    // until the first frame after it is up, and the bar jumps to the start and back.
    return d > 0.0 && c != d ? std::fmod(c, d) : c;
}

bool Player::update(double now, double& next_due)
{
    bool fresh = false;
    bool freed = false;
    {
        std::lock_guard<std::mutex> lk(mu_);
        if (!started_)
        {
            if (queue_.empty())
            {
                next_due = ended_ && !want_loop_ ? 1e9 : -1.0;
                return false;
            }
            started_   = true;
            base_pts_  = queue_.front()->pts;
            base_wall_ = now;
            paused_at_ = base_pts_;
            awaiting_present_ = true;
            presented_        = false;
        }
        // The clock waits until the first frame is really on screen. Getting it
        // there is slow the first time (the GPU's objects are made then), and a
        // clock already running would skip the opening frames to catch up.
        if (awaiting_present_ && (presented_ || now - base_wall_ > 1.0))
        {
            awaiting_present_ = false;
            if (shown_any_)
                base_pts_ = last_pts_;
            base_wall_ = now;
            paused_at_ = base_pts_;
        }
        double clock = awaiting_present_ ? base_pts_ : playing_ ? base_pts_ + (now - base_wall_) : paused_at_;
        if (playing_ && queue_.empty() && shown_any_ && clock > last_pts_ + 0.05)
        {
            // The decoder is behind: the clock waits for it, rather than jumping after.
            base_wall_ = now - (last_pts_ - base_pts_);
            clock      = last_pts_;
        }
        while (!queue_.empty() && queue_.front()->pts <= clock + 0.002)
        {
            current_ = std::move(queue_.front());
            queue_.pop_front();
            last_pts_  = current_->pts;
            fresh      = true;
            freed      = true;
            shown_any_ = true;
        }
        clock_.store(clock);
        if (!playing_ && shown_any_)
            next_due = 1e9;   // nothing to do until something changes
        else if (!queue_.empty())
            next_due = std::max(queue_.front()->pts - clock, 0.0);
        else if (ended_ && !want_loop_)
            next_due = 1e9;   // played out: 125 looks a second for nothing to come
        else
            next_due = -1.0;
    }
    if (voice_)
        voice_->clock.store(clock_.load(), std::memory_order_relaxed);
    if (freed)
        cv_.notify_all();
    return fresh;
}

// The decoding thread from here on.

bool Player::open_file()
{
    const Ff*   f = ff();
    std::string err;
    FileIn*     in = nullptr;
    if (!f || !open_demux(f, path_, in, avio_, fmt_, err))
    {
        set_error(err.empty() ? "FFmpeg is not available" : err);
        return false;
    }
    input_   = in;
    vstream_ = f->av_find_best_stream(fmt_, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vstream_ < 0)
    {
        set_error("no video in the file");
        return false;
    }
    astream_ = f->av_find_best_stream(fmt_, AVMEDIA_TYPE_AUDIO, -1, vstream_, nullptr, 0);
    for (unsigned i = 0; i < fmt_->nb_streams; ++i)
        fmt_->streams[i]->discard = (int)i == vstream_ ? AVDISCARD_DEFAULT : AVDISCARD_ALL;

    const AVStream* st = fmt_->streams[vstream_];
    start_time_        = st->start_time != AV_NOPTS_VALUE ? st->start_time * av_q2d(st->time_base) : 0.0;
    double dur         = st->duration != AV_NOPTS_VALUE ? st->duration * av_q2d(st->time_base) : 0.0;
    if (dur <= 0.0 && fmt_->duration != AV_NOPTS_VALUE)
        dur = (double)fmt_->duration / AV_TIME_BASE;
    duration_.store(dur);
    has_audio_.store(astream_ >= 0);
    const int rot = stream_rotation(f, st);
    rotation_.store(rot);
    int dw = 0, dh = 0;
    upright_size(st, rot, dw, dh);
    disp_w_.store(dw);
    disp_h_.store(dh);
    if (st->avg_frame_rate.num > 0 && st->avg_frame_rate.den > 0)
        frame_dur_ = 1.0 / av_q2d(st->avg_frame_rate);
    tmp_ = f->av_frame_alloc();
    return open_video(hw_device_ != nullptr);
}

namespace {

AVPixelFormat choose_format(AVCodecContext*, const AVPixelFormat* list)
{
    const AVPixelFormat want = hw_pixel_format();
    for (const AVPixelFormat* p = list; *p != AV_PIX_FMT_NONE; ++p)
        if (*p == want)
            return want;
    // No hardware for this one: the decoder's first software format.
    if (const Ff* f = ff())
    {
        (void)f;
        for (const AVPixelFormat* p = list; *p != AV_PIX_FMT_NONE; ++p)
            if (*p != AV_PIX_FMT_D3D11 && *p != AV_PIX_FMT_D3D11VA_VLD && *p != AV_PIX_FMT_VAAPI && *p != AV_PIX_FMT_DXVA2_VLD &&
                *p != AV_PIX_FMT_VIDEOTOOLBOX && *p != AV_PIX_FMT_MEDIACODEC)
                return *p;
    }
    return list[0];
}

} // namespace

bool Player::open_video(bool use_hw)
{
    const Ff*       f  = ff();
    const AVStream* st = fmt_->streams[vstream_];
    if (vctx_)
        f->avcodec_free_context(&vctx_);

    const AVCodec* codec = nullptr;
    if (use_hw)
    {
        // FFmpeg's own AV1 decoder is the one that drives the GPU; the default is dav1d. On
        // Android the hardware is a decoder of its own (h264_mediacodec, ...).
        const char* own = hw_decoder_name(st->codecpar->codec_id);
        codec  = own                                         ? f->avcodec_find_decoder_by_name(own)
                 : st->codecpar->codec_id == AV_CODEC_ID_AV1 ? f->avcodec_find_decoder_by_name("av1")
                                                             : f->avcodec_find_decoder(st->codecpar->codec_id);
        use_hw = false;
        for (int i = 0; codec; ++i)
        {
            const AVCodecHWConfig* c = f->avcodec_get_hw_config(codec, i);
            if (!c)
                break;
            if (c->device_type == hw_device_type() && (c->methods & AV_CODEC_HW_CONFIG_METHOD_HW_DEVICE_CTX))
                use_hw = true;
        }
    }
    if (!use_hw)
        codec = f->avcodec_find_decoder(st->codecpar->codec_id);
    if (!codec)
    {
        set_error("no decoder for this video's format");
        return false;
    }
    vctx_ = f->avcodec_alloc_context3(codec);
    f->avcodec_parameters_to_context(vctx_, st->codecpar);
    vctx_->pkt_timebase = st->time_base;
    if (use_hw)
    {
        vctx_->hw_device_ctx   = f->av_buffer_ref(hw_device_);
        vctx_->get_format      = &choose_format;
        vctx_->extra_hw_frames = kExtraHw;
    }
    else
    {
        // Half the cores, 2 to 8 (2026-12-17). 0 ("as many as there are cores")
        // was 20 threads here per player, up to three players at once: the frame
        // thread, the keys and the GPU driver's own threads waited behind them.
        const unsigned cores = std::thread::hardware_concurrency();
        vctx_->thread_count  = (int)std::min(8u, std::max(2u, cores / 2));
        vctx_->thread_type  = FF_THREAD_FRAME | FF_THREAD_SLICE;
    }
    const int r = f->avcodec_open2(vctx_, codec, nullptr);
    if (r < 0)
    {
        if (use_hw)
            return open_video(false);
        set_error("the decoder would not open (" + ff_error(f, r) + ")");
        return false;
    }
    using_hw_   = use_hw;
    frames_out_ = 0;
    ::dil::log_info("video", "%s: %s, %s", path_.c_str(), codec->name, use_hw ? "on the GPU" : "on the CPU");
    hdr_.store(st->codecpar->color_trc == AVCOL_TRC_SMPTE2084 || st->codecpar->color_trc == AVCOL_TRC_ARIB_STD_B67);
    return true;
}

bool Player::open_audio()
{
    const Ff*       f  = ff();
    const AVStream* st = fmt_->streams[astream_];
    const AVCodec*  c  = f->avcodec_find_decoder(st->codecpar->codec_id);
    if (!c)
        return false;
    actx_ = f->avcodec_alloc_context3(c);
    f->avcodec_parameters_to_context(actx_, st->codecpar);
    actx_->pkt_timebase = st->time_base;
    if (f->avcodec_open2(actx_, c, nullptr) < 0)
    {
        f->avcodec_free_context(&actx_);
        return false;
    }
    if (actx_->ch_layout.order == AV_CHANNEL_ORDER_UNSPEC)
        f->av_channel_layout_default(&actx_->ch_layout, actx_->ch_layout.nb_channels);
    AVChannelLayout stereo{};
    f->av_channel_layout_default(&stereo, 2);
    const int r = f->swr_alloc_set_opts2(&swr_, &stereo, AV_SAMPLE_FMT_FLT, kAudioRate, &actx_->ch_layout,
                                         actx_->sample_fmt, actx_->sample_rate, 0, nullptr);
    f->av_channel_layout_uninit(&stereo);
    if (r < 0 || f->swr_init(swr_) < 0)
    {
        close_audio();
        return false;
    }
    fmt_->streams[astream_]->discard = AVDISCARD_DEFAULT;
    audio_open_                      = true;
    return true;
}

void Player::close_audio()
{
    const Ff* f = ff();
    if (!f)
        return;
    if (actx_)
        f->avcodec_free_context(&actx_);
    if (swr_)
        f->swr_free(&swr_);
    if (fmt_ && astream_ >= 0)
        fmt_->streams[astream_]->discard = AVDISCARD_ALL;
    audio_open_ = false;
}

bool Player::wait_for_room()
{
    std::unique_lock<std::mutex> lk(mu_);
    cv_.wait(lk, [this] { return quit_ || seek_to_ >= 0.0 || (int)queue_.size() < (waiting_ ? 1 : kQueueMax); });
    return !quit_ && seek_to_ < 0.0;
}

void Player::push_frame(AVFrame* src)
{
    const Ff*       f  = ff();
    const AVStream* st = fmt_->streams[vstream_];
    const int64_t   ts = src->best_effort_timestamp != AV_NOPTS_VALUE ? src->best_effort_timestamp : src->pts;
    double          pts = ts != AV_NOPTS_VALUE ? ts * av_q2d(st->time_base) - start_time_ : run_end_;
    if (src->duration > 0)
        frame_dur_ = src->duration * av_q2d(st->time_base);
    if (pts + frame_dur_ > run_end_)
        run_end_ = pts + frame_dur_;
    ++frames_out_;
    if (drop_before_ >= 0.0)
    {
        if (pts + frame_dur_ <= drop_before_)
            return;   // on the way from the keyframe to where a seek landed
        drop_before_ = -1.0;
    }
    if (!wait_for_room())
        return;

    auto out = std::make_unique<Frame>();
    out->pts = pts + loop_offset_;
    if (using_hw_ && src->format == hw_pixel_format() && hw_converts())
    {
        // Converted here, on the decoders' device: the frame thread only copies it.
        int tw, th;
        {
            std::lock_guard<std::mutex> lk(mu_);
            tw = target_w_;
            th = target_h_;
        }
        int w = 0, h = 0;
        fit_into(disp_w_.load(), disp_h_.load(), tw, th, w, h);
        if (!hw_convert(conv_, src, w, h, rotation_.load(), *out))
        {
            ::dil::log_warning("video", "the GPU route failed for %s: decoding on the CPU", path_.c_str());
            want_software_.store(true);
            return;
        }
        out->w = w;
        out->h = h;
    }
    else if (using_hw_ && src->format == hw_pixel_format())
    {
        out->hw = f->av_frame_alloc();
        f->av_frame_move_ref(out->hw, src);
    }
    else
    {
        int tw, th;
        {
            std::lock_guard<std::mutex> lk(mu_);
            tw = target_w_;
            th = target_h_;
        }
        int w = 0, h = 0;
        fit_into(disp_w_.load(), disp_h_.load(), tw, th, w, h);
        if (!to_rgba(f, sws_, src, w, h, rotation_.load(), out->rgba))
            return;
        out->w = w;
        out->h = h;
    }
    std::lock_guard<std::mutex> lk(mu_);
    if (seek_to_ < 0.0 && !quit_)
        queue_.push_back(std::move(out));
}

void Player::decode_video(const AVPacket* pkt)
{
    const Ff* f = ff();
    int       r = f->avcodec_send_packet(vctx_, pkt);
    if (r < 0 && r != AVERROR(EAGAIN) && r != AVERROR_EOF && using_hw_ && frames_out_ == 0)
    {
        // The GPU cannot do this one after all: from the start, on the CPU.
        // No CPU decoder either is the end of it: going on read every packet
        // into another failed open, for as long as the player lived.
        if (open_video(false))
            f->av_seek_frame(fmt_, vstream_, fmt_->streams[vstream_]->start_time != AV_NOPTS_VALUE ? fmt_->streams[vstream_]->start_time : 0,
                             AVSEEK_FLAG_BACKWARD);
        else
            cannot_decode_ = true;
        return;
    }
    while (f->avcodec_receive_frame(vctx_, tmp_) >= 0)
    {
        push_frame(tmp_);
        f->av_frame_unref(tmp_);
        if (quit_atomic_.load())
            return;
    }
}

void Player::decode_audio(const AVPacket* pkt)
{
    const Ff* f = ff();
    if (!audio_open_ || f->avcodec_send_packet(actx_, pkt) < 0)
        return;
    std::shared_ptr<Voice> v;
    {
        std::lock_guard<std::mutex> lk(mu_);
        v = voice_for_decoder_;
    }
    if (!v)
        return;
    // The ring full holds the decoder here for as long as the sound is ahead,
    // and the voice waits for the picture: not for a seek (a paused voice is not
    // drained at all), nor for a voice that has gone, nor while the picture has
    // nothing queued, which only this thread reading on can change.
    const auto give_up = [this] {
        if (quit_atomic_.load() || !want_audio_.load())
            return true;
        std::lock_guard<std::mutex> lk(mu_);
        return seek_to_ >= 0.0 || queue_.empty();
    };
    const AVStream*    st = fmt_->streams[astream_];
    std::vector<float> pcm;
    while (f->avcodec_receive_frame(actx_, tmp_) >= 0)
    {
        const int max_out = tmp_->nb_samples * kAudioRate / std::max(actx_->sample_rate, 1) + 256;
        pcm.resize((size_t)max_out * 2);
        uint8_t*  out[1] = { (uint8_t*)pcm.data() };
        const int got    = f->swr_convert(swr_, out, max_out, (const uint8_t* const*)tmp_->extended_data, tmp_->nb_samples);
        const int64_t ts = tmp_->best_effort_timestamp;
        if (got > 0 && ts != AV_NOPTS_VALUE)
        {
            // From the keyframe up to where a seek landed nothing is heard.
            const double at = ts * av_q2d(st->time_base) - start_time_;
            if (drop_before_ < 0.0 || at >= drop_before_)
                v->write(pcm.data(), got, at + loop_offset_, give_up);
        }
        f->av_frame_unref(tmp_);
    }
}

void Player::run()
{
    const Ff* f = ff();
    // A backend whose decoders have a device of their own makes it here, off the
    // frame thread (the first one costs tens of milliseconds).
    if (f && !hw_device_)
        hw_device_ = hw_device_for_decoder();
    if (!f || !open_file())
    {
        if (!f)
            set_error("FFmpeg is not available");
        return;
    }
    AVPacket* pkt = f->av_packet_alloc();
    bool      eof = false;
    for (;;)
    {
        double seek_to = -1.0;
        {
            std::unique_lock<std::mutex> lk(mu_);
            if (eof)   // played out, no loop: until something changes
                cv_.wait(lk, [this] { return quit_ || seek_to_ >= 0.0 || want_loop_; });
            if (quit_)
                break;
            seek_to  = seek_to_;
            seek_to_ = -1.0;
            if (seek_to >= 0.0 || want_loop_)
                ended_ = false;
        }
        if (want_software_.exchange(false) && using_hw_)
        {
            if (!open_video(false))
                break;
            if (seek_to < 0.0)
                seek_to = std::max(clock_.load() - loop_offset_, 0.0);
        }
        if (seek_to >= 0.0)
        {
            // At or past the end -- a slider at its right edge -- is the last
            // picture, which starts a frame before it: every frame was dropped
            // as too early, and the pass came back with nothing to show.
            const double dur = duration_.load();
            if (dur > 0.0)
                seek_to = std::min(seek_to, std::max(dur - frame_dur_ * 1.5, 0.0));
            const AVStream* st = fmt_->streams[vstream_];
            const int64_t   ts = (int64_t)((seek_to + start_time_) / av_q2d(st->time_base));
            f->av_seek_frame(fmt_, vstream_, ts, AVSEEK_FLAG_BACKWARD);
            f->avcodec_flush_buffers(vctx_);
            if (actx_)
                f->avcodec_flush_buffers(actx_);
            loop_offset_ = 0.0;
            drop_before_ = seek_to;
            run_end_     = seek_to;
            eof          = false;
        }

        const bool want_audio = want_audio_.load() && astream_ >= 0;
        if (want_audio && !audio_open_)
        {
            if (!open_audio())
                want_audio_.store(false);   // not tried again per packet; unmuting asks anew
        }
        else if (!want_audio && audio_open_)
            close_audio();

        const int r = f->av_read_frame(fmt_, pkt);
        if (r < 0)
        {
            // Everything still inside the decoder, then round again.
            decode_video(nullptr);
            if (frames_out_ == 0)
            {
                set_error("no picture could be decoded");
                break;
            }
            bool loop;
            {
                std::lock_guard<std::mutex> lk(mu_);
                loop = want_loop_;
            }
            f->avcodec_flush_buffers(vctx_);
            if (actx_)
                f->avcodec_flush_buffers(actx_);
            if (!loop)
            {
                eof = true;
                std::lock_guard<std::mutex> lk(mu_);
                if (seek_to_ < 0.0)
                    ended_ = true;
                continue;
            }
            eof = false;
            loop_offset_ += run_end_;
            run_end_ = 0.0;
            // A seek's target belongs to the pass it was made in: kept, a target
            // past the last frame dropped every frame of every pass after it.
            drop_before_ = -1.0;
            const AVStream* st = fmt_->streams[vstream_];
            f->av_seek_frame(fmt_, vstream_, st->start_time != AV_NOPTS_VALUE ? st->start_time : 0, AVSEEK_FLAG_BACKWARD);
            continue;
        }
        if (pkt->stream_index == vstream_)
            decode_video(pkt);
        else if (pkt->stream_index == astream_ && audio_open_)
            decode_audio(pkt);
        f->av_packet_unref(pkt);
        if (cannot_decode_)
            break;
    }
    f->av_packet_free(&pkt);
}

//-----------------------------------------------------------------------------
// Presenting
//-----------------------------------------------------------------------------

Presenter::~Presenter() { reset(); }

void Presenter::reset()
{
    hw_blit_free(blit, gen == gpu::generation());
    if (tex && gen == gpu::generation())
        gpu::destroy_texture(tex);
    tex = 0;
    w = h = 0;
}

bool Presenter::present(Frame& f, Player& p, int want_w, int want_h)
{
    if (gen != gpu::generation())
    {
        hw_blit_free(blit, false);
        tex = 0;
        w = h = 0;
        gen = gpu::generation();
    }
    if (f.shared)
    {
        // Converted already, on the decoders' device: a GPU copy into ours.
        if (!tex || w != f.w || h != f.h || !target)
        {
            if (tex)
                gpu::destroy_texture(tex);
            tex    = gpu::create_target_texture(f.w, f.h);
            w      = f.w;
            h      = f.h;
            target = true;
        }
        if (!tex || !hw_present_shared(blit, f, tex))
        {
            ::dil::log_warning("video", "the GPU route failed for %s: decoding on the CPU", p.path().c_str());
            p.fall_back_to_software();
            return false;
        }
        note_texture(tex);
        return true;
    }
    if (f.hw)
    {
        if (want_w <= 0 || want_h <= 0)
            return false;
        if (!tex || w != want_w || h != want_h || !target)
        {
            if (tex)
                gpu::destroy_texture(tex);
            tex    = gpu::create_target_texture(want_w, want_h);
            w      = want_w;
            h      = want_h;
            target = true;
        }
        if (!tex || !hw_blit(blit, f.hw, p.hw_device(), tex, w, h, p.rotation()))
        {
            ::dil::log_warning("video", "the GPU route failed for %s: decoding on the CPU", p.path().c_str());
            p.fall_back_to_software();
            return false;
        }
        note_texture(tex);
        return true;
    }
    if (f.rgba.empty())
        return false;
    if (!tex || w != f.w || h != f.h || target)
    {
        if (tex)
            gpu::destroy_texture(tex);
        tex    = gpu::create_texture(f.w, f.h, gpu::Format::RGBA8, f.rgba.data());
        w      = f.w;
        h      = f.h;
        target = false;
        return tex != 0;
    }
    gpu::update_texture(tex, 0, 0, f.w, f.h, gpu::Format::RGBA8, f.rgba.data());
    return true;
}

//-----------------------------------------------------------------------------
// The public side
//-----------------------------------------------------------------------------

bool available(std::string* err) { return ff(err) != nullptr; }

namespace {
std::atomic<bool> g_preload_started{ false };
std::atomic<bool> g_loaded{ false };
}

void preload()
{
    if (g_preload_started.exchange(true))
        return;
    std::thread([] {
        ff();
        g_loaded.store(true);
    }).detach();
}

bool loaded_now()
{
    if (g_loaded.load())
        return true;
    preload();
    return false;
}

bool first_frame(const std::string& path, int box_w, int box_h, std::vector<uint8_t>& rgba, int& w, int& h, std::string& err)
{
    const Ff* f = ff(&err);
    if (!f)
        return false;
    FileIn*          in = nullptr;
    AVIOContext*     avio = nullptr;
    AVFormatContext* fmt  = nullptr;
    if (!open_demux(f, path, in, avio, fmt, err))
        return false;
    bool            ok  = false;
    AVCodecContext* ctx = nullptr;
    AVFrame*        fr  = f->av_frame_alloc();
    AVPacket*       pkt = f->av_packet_alloc();
    SwsContext*     sws = nullptr;
    const int       vs  = f->av_find_best_stream(fmt, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (vs < 0)
        err = "no video in the file";
    else
    {
        const AVStream* st = fmt->streams[vs];
        const AVCodec*  c  = f->avcodec_find_decoder(st->codecpar->codec_id);
        if (!c)
            err = "no decoder for this video's format";
        else
        {
            ctx = f->avcodec_alloc_context3(c);
            f->avcodec_parameters_to_context(ctx, st->codecpar);
            ctx->pkt_timebase = st->time_base;
            ctx->thread_count = 1;   // one picture: no frames queued up behind threads
            const int r       = f->avcodec_open2(ctx, c, nullptr);
            if (r < 0)
                err = "the decoder would not open (" + ff_error(f, r) + ")";
            else
            {
                bool got = false, flushed = false;
                while (!got)
                {
                    const int read = flushed ? AVERROR_EOF : f->av_read_frame(fmt, pkt);
                    if (read >= 0 && pkt->stream_index != vs)
                    {
                        f->av_packet_unref(pkt);
                        continue;
                    }
                    if (read < 0)
                    {
                        if (flushed)
                            break;
                        flushed = true;
                        f->avcodec_send_packet(ctx, nullptr);
                    }
                    else
                    {
                        f->avcodec_send_packet(ctx, pkt);
                        f->av_packet_unref(pkt);
                    }
                    got = f->avcodec_receive_frame(ctx, fr) >= 0;
                }
                if (!got)
                    err = "no picture could be decoded";
                else
                {
                    const int rot = stream_rotation(f, st);
                    int       dw = 0, dh = 0;
                    upright_size(st, rot, dw, dh);
                    fit_into(dw, dh, box_w, box_h, w, h);
                    ok = to_rgba(f, sws, fr, w, h, rot, rgba);
                    if (!ok)
                        err = "the picture could not be converted";
                }
            }
        }
    }
    if (sws)
        f->sws_freeContext(sws);
    f->av_packet_free(&pkt);
    f->av_frame_free(&fr);
    if (ctx)
        f->avcodec_free_context(&ctx);
    close_demux(f, in, avio, fmt);
    return ok;
}

void retire(std::shared_ptr<Player> p)
{
    if (!p)
        return;
    std::thread([p]() mutable {
        p->stop();
        p.reset();
    }).detach();
}

namespace {

std::vector<std::string>             g_wanted;
std::vector<std::shared_ptr<Player>> g_pool;
std::shared_ptr<Player>              g_active;

} // namespace

std::shared_ptr<Player> acquire(const std::string& path)
{
    for (size_t i = 0; i < g_pool.size(); ++i)
        if (g_pool[i]->path() == path)
        {
            std::shared_ptr<Player> p = g_pool[i];
            g_pool.erase(g_pool.begin() + (long)i);
            p->set_waiting(false);
            return p;
        }
    return std::make_shared<Player>(path, hw_device_for_renderer());
}

void give_back(std::shared_ptr<Player> p)
{
    if (!p)
        return;
    if (g_active == p)
        g_active.reset();
    if (std::find(g_wanted.begin(), g_wanted.end(), p->path()) != g_wanted.end())
    {
        for (const auto& q : g_pool)
            if (q->path() == p->path())
            {
                retire(std::move(p));
                return;
            }
        p->rewind_to_warm();
        p->set_waiting(true);
        g_pool.push_back(std::move(p));
        return;
    }
    retire(std::move(p));
}

void set_active(const std::shared_ptr<Player>& p) { g_active = p; }

void clear_active(const Player* p)
{
    if (g_active.get() == p)
        g_active.reset();
}

void set_warm(const std::vector<std::string>& paths)
{
    g_wanted = paths;
    if (!loaded_now())
        return;
    for (size_t i = g_pool.size(); i-- > 0;)
        if (std::find(paths.begin(), paths.end(), g_pool[i]->path()) == paths.end())
        {
            retire(g_pool[i]);
            g_pool.erase(g_pool.begin() + (long)i);
        }
    for (const std::string& path : paths)
    {
        if (g_active && g_active->path() == path)
            continue;   // on screen: it comes back here when it leaves
        bool have = false;
        for (const auto& q : g_pool)
            have = have || q->path() == path;
        if (!have)
        {
            g_pool.push_back(std::make_shared<Player>(path, hw_device_for_renderer()));
            g_pool.back()->set_waiting(true);
        }
    }
}

bool   active() { return g_active != nullptr; }
double active_position() { return g_active ? g_active->position() : 0.0; }
double active_duration() { return g_active ? g_active->duration() : 0.0; }
bool   active_has_audio() { return g_active && g_active->has_audio(); }
bool   active_failed(std::string* err) { return g_active && g_active->failed(err); }

void active_seek(double seconds)
{
    if (g_active)
        g_active->seek(seconds);
}

} // namespace video
} // namespace dil
