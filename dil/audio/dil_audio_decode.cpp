// dil::audio's decoding front: where a source's bytes come from, what format
// they are, and WAV -- the format every build decodes. MP3, Ogg Vorbis and
// FLAC are each in a file of their own (dil_audio_mp3.cpp, _ogg.cpp,
// _flac.cpp), compiled only with their AUDIO keyword, which also defines the
// DIL_AUDIO_<FORMAT> this file asks about.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_decoders.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_local_path.h"

#if defined(__ANDROID__)
#include "dil/support/dil_android.h"
#include <android/asset_manager.h>
#include <android/native_activity.h>
#else
#include "dil/support/dil_desktop.h"
#endif

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#define DIL_FSEEK _fseeki64
#define DIL_FTELL _ftelli64
#else
#define DIL_FSEEK fseeko
#define DIL_FTELL ftello
#endif

#include <cstdio>
#include <cstring>

namespace dil {
namespace audio {

//-----------------------------------------------------------------------------
// Readers
//-----------------------------------------------------------------------------

namespace {

class FileReader final : public Reader
{
public:
    explicit FileReader(FILE* f)
        : f_(f)
    {
        DIL_FSEEK(f_, 0, SEEK_END);
        size_ = (uint64_t)DIL_FTELL(f_);
        DIL_FSEEK(f_, 0, SEEK_SET);
    }
    ~FileReader() override { fclose(f_); }
    size_t   read(void* dst, size_t n) override { return fread(dst, 1, n, f_); }
    bool     seek(uint64_t to) override { return DIL_FSEEK(f_, (int64_t)to, SEEK_SET) == 0; }
    uint64_t tell() const override { return (uint64_t)DIL_FTELL(f_); }
    uint64_t size() const override { return size_; }

private:
    FILE*    f_;
    uint64_t size_ = 0;
};

class MemoryReader final : public Reader
{
public:
    MemoryReader(const uint8_t* d, size_t n)
        : d_(d), n_(n)
    {
    }
    explicit MemoryReader(std::vector<uint8_t> owned)
        : own_(std::move(owned))
    {
        d_ = own_.data();
        n_ = own_.size();
    }
    size_t read(void* dst, size_t n) override
    {
        if (at_ >= n_)
            return 0;
        if (n > n_ - at_)
            n = (size_t)(n_ - at_);
        memcpy(dst, d_ + at_, n);
        at_ += n;
        return n;
    }
    bool seek(uint64_t to) override
    {
        if (to > n_)
            return false;
        at_ = (size_t)to;
        return true;
    }
    uint64_t       tell() const override { return at_; }
    uint64_t       size() const override { return n_; }
    const uint8_t* data() const override { return d_; }

private:
    std::vector<uint8_t> own_;
    const uint8_t*       d_  = nullptr;
    size_t               n_  = 0;
    size_t               at_ = 0;
};

#if defined(__ANDROID__)
// An APK entry, opened for this reader alone and closed with it. A stored
// entry is mapped in place (data() hands it out); a deflated one is read.
class AssetReader final : public Reader
{
public:
    explicit AssetReader(AAsset* a)
        : a_(a)
    {
        size_ = (uint64_t)AAsset_getLength64(a_);
        buf_  = (const uint8_t*)AAsset_getBuffer(a_);
    }
    ~AssetReader() override { AAsset_close(a_); }
    size_t read(void* dst, size_t n) override
    {
        const int r = AAsset_read(a_, dst, n);
        return r > 0 ? (size_t)r : 0;
    }
    bool seek(uint64_t to) override { return AAsset_seek64(a_, (off64_t)to, SEEK_SET) >= 0; }
    uint64_t tell() const override { return size_ - (uint64_t)AAsset_getRemainingLength64(a_); }
    uint64_t size() const override { return size_; }
    const uint8_t* data() const override { return buf_; }

private:
    AAsset*        a_;
    uint64_t       size_ = 0;
    const uint8_t* buf_  = nullptr;
};
#endif

bool starts_with(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }

bool is_absolute(const std::string& p)
{
    if (p.empty())
        return false;
    if (p[0] == '/' || p[0] == '\\')
        return true;
    return p.size() > 2 && p[1] == ':' && (p[2] == '/' || p[2] == '\\');
}

std::unique_ptr<Reader> open_file(const std::string& path)
{
#if defined(_WIN32)
    // UTF-8 paths, as everywhere else in DIL.
    const int n = MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, nullptr, 0);
    if (n <= 0)
        return nullptr;
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, path.c_str(), -1, &w[0], n);
    FILE* f = _wfopen(w.c_str(), L"rb");
#else
    FILE* f = fopen(path.c_str(), "rb");
#endif
    if (!f)
        return nullptr;
    return std::unique_ptr<Reader>(new FileReader(f));
}

} // namespace

std::unique_ptr<Reader> memory_reader(const uint8_t* data, size_t size)
{
    return std::unique_ptr<Reader>(new MemoryReader(data, size));
}

std::unique_ptr<Reader> memory_reader(std::vector<uint8_t> bytes)
{
    return std::unique_ptr<Reader>(new MemoryReader(std::move(bytes)));
}

std::unique_ptr<Reader> open_source(const std::string& source_in, std::string& error)
{
    std::string s = source_in;
    error.clear();
    if (s.empty())
    {
        error = "no source";
        return nullptr;
    }

    bool asset_only = false;
    if (starts_with(s, "file://"))
    {
        // file:///C:/x on Windows, %20 for a space: the path the URL names.
        s = local_path_of(s);
    }
    else if (starts_with(s, "assets:/"))
    {
        s          = s.substr(7);
        asset_only = true;
    }
    else if (starts_with(s, "assets:/"))
    {
        s          = s.substr(5);
        asset_only = true;
    }
    else if (starts_with(s, ":/"))
    {
        s          = s.substr(2);
        asset_only = true;
    }

    if (!asset_only && is_absolute(s))
    {
        if (auto r = open_file(s))
            return r;
        error = "cannot open " + s;
        return nullptr;
    }

#if defined(__ANDROID__)
    if (ANativeActivity* act = android::activity())
        if (AAssetManager* am = act->assetManager)
            if (AAsset* a = AAssetManager_open(am, s.c_str(), AASSET_MODE_RANDOM))
                return std::unique_ptr<Reader>(new AssetReader(a));
#else
    // Under an asset root, streamed from the file; else the embedded pak (or
    // whatever read_asset finds), copied.
    for (const std::string& root : desktop::asset_roots())
        if (auto r = open_file(root + "/" + s))
            return r;
    {
        std::vector<uint8_t> bytes;
        if (read_asset(s.c_str(), bytes))
            return memory_reader(std::move(bytes));
    }
#endif
    if (!asset_only)
        if (auto r = open_file(s))
            return r;
    error = "no asset or file " + s;
    return nullptr;
}

//-----------------------------------------------------------------------------
// Sniffing
//-----------------------------------------------------------------------------

Format sniff(Reader& r)
{
    uint8_t h[12] = {};
    const uint64_t at = r.tell();
    const size_t n = r.read(h, sizeof h);
    r.seek(at);
    if (n >= 12 && memcmp(h, "RIFF", 4) == 0 && memcmp(h + 8, "WAVE", 4) == 0)
        return Format::Wav;
    if (n >= 4 && memcmp(h, "fLaC", 4) == 0)
        return Format::Flac;
    if (n >= 4 && memcmp(h, "OggS", 4) == 0)
    {
        // Ogg FLAC or Ogg Vorbis: the first packet says.
        uint8_t p[64] = {};
        r.read(p, sizeof p);
        r.seek(at);
        for (size_t i = 0; i + 6 < sizeof p; ++i)
        {
            if (memcmp(p + i, "\x01vorbis", 7) == 0)
                return Format::Ogg;
            if (i + 8 <= sizeof p && memcmp(p + i, "OpusHead", 8) == 0)
                return Format::Opus;
            if (memcmp(p + i, "\x7f" "FLAC", 5) == 0)
                return Format::Flac;
        }
        return Format::Ogg;
    }
    if (n >= 3 && memcmp(h, "ID3", 3) == 0)
        return Format::Mp3;
    // An MPEG audio frame sync: 11 set bits, layer III.
    if (n >= 2 && h[0] == 0xFF && (h[1] & 0xE0) == 0xE0 && ((h[1] >> 1) & 3) == 1)
        return Format::Mp3;
    return Format::Unknown;
}

//-----------------------------------------------------------------------------
// WAV
//-----------------------------------------------------------------------------

namespace {

uint16_t le16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t le32(const uint8_t* p) { return (uint32_t)(p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24)); }

class WavDecoder final : public Decoder
{
public:
    // Reads the header; false when it is not PCM/float WAV this understands.
    bool open(std::unique_ptr<Reader> r, std::string& error)
    {
        r_ = std::move(r);
        uint8_t h[12];
        if (r_->read(h, 12) != 12 || memcmp(h, "RIFF", 4) || memcmp(h + 8, "WAVE", 4))
        {
            error = "not a WAV file";
            return false;
        }
        bool have_fmt = false;
        for (;;)
        {
            uint8_t c[8];
            if (r_->read(c, 8) != 8)
                break;
            uint64_t len = le32(c + 4);
            const uint64_t body = r_->tell();
            if (memcmp(c, "fmt ", 4) == 0)
            {
                uint8_t f[40] = {};
                const size_t want = len < sizeof f ? (size_t)len : sizeof f;
                if (r_->read(f, want) != want || want < 16)
                    break;
                tag_  = le16(f);
                ch_   = le16(f + 2);
                rate_ = (int)le32(f + 4);
                bits_ = le16(f + 14);
                if (tag_ == 0xFFFE && want >= 26)
                    tag_ = le16(f + 24);   // the extensible format's sub-format
                have_fmt = true;
            }
            else if (memcmp(c, "data", 4) == 0)
            {
                data_at_ = body;
                // A streamed recorder may leave 0 or ~0 here: take the rest of the file.
                if (len == 0 || len == 0xFFFFFFFFu || body + len > r_->size())
                    len = r_->size() - body;
                data_len_ = len;
                break;
            }
            r_->seek(body + len + (len & 1));
        }
        if (!have_fmt || data_at_ == 0)
        {
            error = "a WAV file without fmt/data";
            return false;
        }
        const bool pcm   = tag_ == 1 && (bits_ == 8 || bits_ == 16 || bits_ == 24 || bits_ == 32);
        const bool flt   = tag_ == 3 && (bits_ == 32 || bits_ == 64);
        if (!(pcm || flt) || ch_ < 1 || ch_ > 8 || rate_ < 1000)
        {
            error = "a WAV encoding this does not play (only PCM and float)";
            return false;
        }
        bps_   = bits_ / 8;
        frame_ = bps_ * ch_;
        total_ = data_len_ / frame_;
        r_->seek(data_at_);
        return true;
    }

    int      sample_rate() const override { return rate_; }
    int      channels() const override { return ch_; }
    uint64_t length() const override { return total_; }

    int read(float* out, int frames) override
    {
        if (pos_ >= total_)
            return 0;
        if ((uint64_t)frames > total_ - pos_)
            frames = (int)(total_ - pos_);
        const size_t bytes = (size_t)frames * frame_;
        if (tmp_.size() < bytes)
            tmp_.resize(bytes);
        const size_t got = r_->read(tmp_.data(), bytes);
        const int n = (int)(got / frame_);
        const uint8_t* p = tmp_.data();
        const int samples = n * ch_;
        for (int i = 0; i < samples; ++i, p += bps_)
        {
            float v;
            if (tag_ == 3)
            {
                if (bps_ == 4)
                {
                    memcpy(&v, p, 4);
                }
                else
                {
                    double d;
                    memcpy(&d, p, 8);
                    v = (float)d;
                }
            }
            else if (bps_ == 1)
                v = ((int)p[0] - 128) / 128.0f;
            else if (bps_ == 2)
                v = (int16_t)le16(p) / 32768.0f;
            else if (bps_ == 3)
                v = (float)((int32_t)(((uint32_t)p[0] << 8) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 24)) >> 8) / 8388608.0f;
            else
                v = (float)((double)(int32_t)le32(p) / 2147483648.0);
            out[i] = v;
        }
        pos_ += (uint64_t)n;
        return n;
    }

    bool seek(uint64_t frame) override
    {
        if (frame > total_)
            frame = total_;
        if (!r_->seek(data_at_ + frame * frame_))
            return false;
        pos_ = frame;
        return true;
    }

private:
    std::unique_ptr<Reader> r_;
    int      tag_ = 0, ch_ = 0, rate_ = 0, bits_ = 0, bps_ = 0, frame_ = 0;
    uint64_t data_at_ = 0, data_len_ = 0, total_ = 0, pos_ = 0;
    std::vector<uint8_t> tmp_;
};

} // namespace

//-----------------------------------------------------------------------------
// Dispatch
//-----------------------------------------------------------------------------

namespace {

std::unique_ptr<Decoder> open_any(std::unique_ptr<Reader> r, std::string& error);

} // namespace

// A rate past what any device plays (768 kHz) is a damaged or crafted header,
// not a recording: a WAV or Vorbis header can say 2^31 Hz, and Player's ring
// holds half a second of it -- an allocation of gigabytes that threw on its
// decoding thread and ended the app.
std::unique_ptr<Decoder> open_decoder(std::unique_ptr<Reader> r, std::string& error)
{
    std::unique_ptr<Decoder> d = open_any(std::move(r), error);
    if (d && (d->sample_rate() < 1 || d->sample_rate() > 768000 || d->channels() < 1))
    {
        error = "a sample rate of " + std::to_string(d->sample_rate()) + " Hz, which this does not play";
        return nullptr;
    }
    return d;
}

namespace {

std::unique_ptr<Decoder> open_any(std::unique_ptr<Reader> r, std::string& error)
{
    error.clear();
    if (!r)
    {
        error = "no source";
        return nullptr;
    }
    switch (sniff(*r))
    {
    case Format::Wav:
    {
        std::unique_ptr<WavDecoder> d(new WavDecoder);
        if (!d->open(std::move(r), error))
            return nullptr;
        return d;
    }
    case Format::Mp3:
#if DIL_AUDIO_MP3
        return detail::open_mp3(std::move(r), error);
#else
        error = "MP3 is not in this build (dil_app(... AUDIO mp3))";
        return nullptr;
#endif
    case Format::Ogg:
#if DIL_AUDIO_OGG
        return detail::open_ogg(std::move(r), error);
#else
        error = "Ogg Vorbis is not in this build (dil_app(... AUDIO ogg))";
        return nullptr;
#endif
    case Format::Flac:
#if DIL_AUDIO_FLAC
        return detail::open_flac(std::move(r), error);
#else
        error = "FLAC is not in this build (dil_app(... AUDIO flac))";
        return nullptr;
#endif
    case Format::Opus:
#if DIL_AUDIO_OPUS
        return detail::open_opus(std::move(r), error);
#else
        error = "Opus is not in this build (dil_app(... AUDIO opus))";
        return nullptr;
#endif
    case Format::Unknown:
        break;
    }
    error = "not a sound file this knows (WAV, MP3, Ogg Vorbis, FLAC, Opus)";
    return nullptr;
}

} // namespace

std::string formats()
{
    std::string s = "wav";
#if DIL_AUDIO_MP3
    s += " mp3";
#endif
#if DIL_AUDIO_OGG
    s += " ogg";
#endif
#if DIL_AUDIO_OPUS
    s += " opus";
#endif
#if DIL_AUDIO_FLAC
    s += " flac";
#endif
    return s;
}

} // namespace audio
} // namespace dil
