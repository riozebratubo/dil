// Ogg Opus (RFC 7845) on the vendored libopus 1.5.2: encode_opus(), and the
// decoder Player and Clip open .opus files with. `dil_app(... AUDIO opus)`.
//
// The container is written and read here -- a few hundred lines of Ogg pages
// (RFC 3533), not libogg/opusfile:
//
//   page 0   OpusHead    version 1, channels, pre-skip, input rate, gain 0, mapping 0
//   page 1   OpusTags    vendor "libopus 1.5.2", no comments (nothing names the app)
//   pages    audio       20 ms packets, granule positions in 48 kHz samples
//
// The last page's granule is pre-skip + the input's length at 48 kHz, so a
// reader trims the padding of the last packet off (RFC 7845 4.4). The decoder
// keeps the packets compressed and decodes them as they are read, seeking by
// the packets' own lengths with 80 ms of pre-roll.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_codec.h"
#include "dil/audio/dil_audio_decoders.h"

#include "opus.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iterator>

namespace dil {
namespace audio {

namespace {

// ---- Ogg pages ----------------------------------------------------------------

// Made by the compiler rather than on first use: encodes run on pool workers,
// and two starting together raced to fill a table made lazily.
struct OggCrcTable
{
    uint32_t v[256];

    constexpr OggCrcTable()
        : v()
    {
        for (uint32_t i = 0; i < 256; ++i)
        {
            uint32_t r = i << 24;
            for (int k = 0; k < 8; ++k)
                r = (r & 0x80000000u) ? (r << 1) ^ 0x04c11db7u : (r << 1);
            v[i] = r;
        }
    }
};

constexpr OggCrcTable kOggCrc;

uint32_t ogg_crc(const uint8_t* p, size_t n, uint32_t crc = 0)
{
    for (size_t i = 0; i < n; ++i)
        crc = (crc << 8) ^ kOggCrc.v[((crc >> 24) ^ p[i]) & 0xff];
    return crc;
}

void put_le(std::string& s, uint64_t v, int bytes)
{
    for (int i = 0; i < bytes; ++i)
        s += (char)(uint8_t)(v >> (8 * i));
}

struct OggWriter
{
    std::string out;
    uint32_t    serial = 0x4F505553u;   // any number; one stream
    uint32_t    seq    = 0;

    // One page holding `packets` whole (each under 255 * 255 bytes).
    void page(const std::vector<std::string>& packets, int64_t granule, uint8_t flags)
    {
        std::string lacing, body;
        for (const std::string& p : packets)
        {
            size_t n = p.size();
            while (n >= 255)
            {
                lacing += (char)255;
                n -= 255;
            }
            lacing += (char)n;
            body += p;
        }
        std::string h = "OggS";
        h += (char)0;                       // version
        h += (char)flags;
        put_le(h, (uint64_t)granule, 8);
        put_le(h, serial, 4);
        put_le(h, seq++, 4);
        put_le(h, 0, 4);                    // CRC, filled below
        h += (char)lacing.size();
        h += lacing;
        std::string pg = h + body;
        const uint32_t crc = ogg_crc((const uint8_t*)pg.data(), pg.size());
        for (int i = 0; i < 4; ++i)
            pg[22 + i] = (char)(uint8_t)(crc >> (8 * i));
        out += pg;
    }
};

// The packets of an Ogg stream (the first logical stream only), and the
// granule of the page each one ends on.
bool ogg_packets(const uint8_t* d, size_t n, std::vector<std::string>& packets, int64_t& last_granule)
{
    size_t      at = 0;
    std::string partial;
    uint32_t    serial = 0;
    bool        first  = true;
    last_granule       = -1;
    while (at + 27 <= n)
    {
        if (memcmp(d + at, "OggS", 4) != 0)
            return false;
        const uint8_t  segs = d[at + 26];
        const uint32_t ser  = (uint32_t)d[at + 14] | ((uint32_t)d[at + 15] << 8) | ((uint32_t)d[at + 16] << 16) |
                             ((uint32_t)d[at + 17] << 24);
        // Unsigned while it is put together: a page no packet ends on says -1,
        // and shifting a signed value past its top bit is undefined.
        uint64_t granule_bits = 0;
        for (int i = 7; i >= 0; --i)
            granule_bits = (granule_bits << 8) | d[at + 6 + i];
        const int64_t granule = (int64_t)granule_bits;
        if (at + 27 + segs > n)
            return false;
        size_t body = 0;
        for (int i = 0; i < segs; ++i)
            body += d[at + 27 + i];
        if (at + 27 + segs + body > n)
            return false;
        if (first)
        {
            serial = ser;
            first  = false;
        }
        if (ser == serial)
        {
            size_t p = at + 27 + segs;
            for (int i = 0; i < segs; ++i)
            {
                const uint8_t l = d[at + 27 + i];
                partial.append((const char*)d + p, l);
                p += l;
                if (l < 255)
                {
                    packets.push_back(partial);
                    partial.clear();
                }
            }
            if (granule >= 0)
                last_granule = granule;
        }
        at += 27 + segs + body;
    }
    return !packets.empty();
}

// ---- the decoder --------------------------------------------------------------

class OpusFileDecoder : public Decoder
{
public:
    ~OpusFileDecoder() override
    {
        if (dec_)
            opus_decoder_destroy(dec_);
    }

    bool open(std::unique_ptr<Reader> r, std::string& error)
    {
        std::string bytes;
        const uint8_t* d = r->data();
        size_t         n = (size_t)r->size();
        if (!d)
        {
            bytes.resize(n);
            r->seek(0);
            if (r->read(&bytes[0], n) != n)
            {
                error = "the Opus file could not be read";
                return false;
            }
            d = (const uint8_t*)bytes.data();
        }
        std::vector<std::string> packets;
        int64_t                  last = -1;
        if (!ogg_packets(d, n, packets, last) || packets.size() < 2 || packets[0].size() < 19 ||
            memcmp(packets[0].data(), "OpusHead", 8) != 0)
        {
            error = "not an Ogg Opus file";
            return false;
        }
        const uint8_t* head = (const uint8_t*)packets[0].data();
        channels_           = head[9];
        preskip_            = (uint64_t)(head[10] | (head[11] << 8));
        if (channels_ < 1 || channels_ > 2 || head[18] != 0)
        {
            error = "an Opus layout this does not play (only mono and stereo)";
            return false;
        }
        int err = 0;
        dec_    = opus_decoder_create(48000, channels_, &err);
        if (!dec_ || err != OPUS_OK)
        {
            error = "the Opus decoder could not start";
            return false;
        }
        // The output gain, Q7.8 dB, which a player applies (RFC 7845 5.1):
        // an encoder may store a level there instead of in every packet.
        const int16_t gain_q8 = (int16_t)(uint16_t)(head[16] | (head[17] << 8));
        gain_                 = gain_q8 != 0 ? powf(10.0f, (float)gain_q8 / (20.0f * 256.0f)) : 1.0f;

        // The audio packets, still compressed, and where each starts in 48 kHz
        // samples -- which a packet's own header says without decoding it. A
        // packet that does not say is damaged, and skipped as before. The
        // decoding is then done as read() asks: it used to decode the whole file
        // at open, an hour of stereo being 1.4 GB of floats (review 2026-11-01b).
        packets_.assign(std::make_move_iterator(packets.begin() + 2), std::make_move_iterator(packets.end()));
        start_.reserve(packets_.size());
        uint64_t at = 0;
        for (std::string& p : packets_)
        {
            const int ns = opus_packet_get_nb_samples((const unsigned char*)p.data(), (opus_int32)p.size(), 48000);
            start_.push_back(at);
            if (ns > 0)
                at += (uint64_t)ns;
            else
                p.clear();   // damaged: nothing to decode
        }
        // Pre-skip off the front; the last page's granule says where it ends.
        total_ = at > preskip_ ? at - preskip_ : 0;
        if (last > (int64_t)preskip_ && (uint64_t)last - preskip_ < total_)
            total_ = (uint64_t)last - preskip_;
        frame_.assign((size_t)5760 * channels_, 0.0f);
        reset_to(0);
        return true;
    }

    int      sample_rate() const override { return 48000; }
    int      channels() const override { return channels_; }
    uint64_t length() const override { return total_; }

    int read(float* out, int frames) override
    {
        int done = 0;
        while (done < frames && pos_ < total_)
        {
            if (have_ == 0)
            {
                if (!decode_next())
                    break;
                continue;
            }
            size_t n = std::min<size_t>(have_, (size_t)(frames - done));
            n        = (size_t)std::min<uint64_t>(n, total_ - pos_);
            const float* src = frame_.data() + off_ * (size_t)channels_;
            float*       dst = out + (size_t)done * (size_t)channels_;
            for (size_t i = 0; i < n * (size_t)channels_; ++i)
                dst[i] = src[i] * gain_;
            off_  += n;
            have_ -= n;
            done  += (int)n;
            pos_  += n;
        }
        return done;
    }

    bool seek(uint64_t frame) override
    {
        reset_to(std::min(frame, total_));
        return true;
    }

private:
    // Decoding from a cold start puts the first samples off, so a seek starts
    // 80 ms early and throws that away (RFC 7845 4.6).
    static constexpr uint64_t kPreRoll = 3840;

    void reset_to(uint64_t frame)
    {
        opus_decoder_ctl(dec_, OPUS_RESET_STATE);
        const uint64_t want = frame + preskip_;
        const uint64_t from = want > kPreRoll ? want - kPreRoll : 0;
        // The last packet starting at or before `from`.
        size_t k = (size_t)(std::upper_bound(start_.begin(), start_.end(), from) - start_.begin());
        k        = k > 0 ? k - 1 : 0;
        next_    = k;
        skip_    = k < start_.size() ? want - start_[k] : 0;
        have_    = 0;
        off_     = 0;
        pos_     = frame;
    }

    // The next packet into frame_, less what a seek or the pre-skip throws away.
    bool decode_next()
    {
        while (next_ < packets_.size())
        {
            const std::string& p = packets_[next_++];
            if (p.empty())
                continue;
            int got = opus_decode_float(dec_, (const unsigned char*)p.data(), (opus_int32)p.size(), frame_.data(),
                                        5760, 0);
            if (got < 0)
            {
                // A packet that will not decode is silence of its own length,
                // so what follows stays where its timestamps put it.
                got = opus_packet_get_nb_samples((const unsigned char*)p.data(), (opus_int32)p.size(), 48000);
                got = got < 0 ? 0 : (got > 5760 ? 5760 : got);
                std::fill(frame_.begin(), frame_.begin() + (size_t)got * channels_, 0.0f);
            }
            off_  = 0;
            have_ = (size_t)got;
            if (skip_ > 0)
            {
                const size_t d = (size_t)std::min<uint64_t>(skip_, have_);
                off_ += d;
                have_ -= d;
                skip_ -= d;
            }
            if (have_ > 0)
                return true;
        }
        return false;
    }

    OpusDecoder*             dec_      = nullptr;
    int                      channels_ = 1;
    float                    gain_     = 1.0f;
    uint64_t                 preskip_  = 0;
    uint64_t                 total_    = 0;   // frames after the pre-skip, to the last granule
    std::vector<std::string> packets_;        // the audio packets, compressed
    std::vector<uint64_t>    start_;          // where each starts, in samples before the pre-skip
    std::vector<float>       frame_;          // the packet decoded last
    size_t                   next_ = 0;       // the packet decode_next() takes
    size_t                   off_  = 0;       // frame_'s first frame not yet read
    size_t                   have_ = 0;       // frames from off_ on
    uint64_t                 skip_ = 0;       // frames still to throw away
    uint64_t                 pos_  = 0;       // the frame read() gives next
};

} // namespace

namespace detail {

std::unique_ptr<Decoder> open_opus(std::unique_ptr<Reader> r, std::string& error)
{
    std::unique_ptr<OpusFileDecoder> d(new OpusFileDecoder);
    if (!d->open(std::move(r), error))
        return nullptr;
    return d;
}

} // namespace detail

// ---- the encoder -----------------------------------------------------------------

bool encode_opus(const float* pcm, size_t frames, int rate, int channels, const OpusOptions& o, std::string& ogg,
                 std::string& error)
{
    const int r  = o.coding_rate;
    const int ch = o.channels == 2 ? 2 : 1;
    if ((!pcm && frames) || rate < 1 || rate > 768000 || channels < 1)
    {
        error = "the PCM given has no rate or no channels";
        return false;
    }
    if (r != 8000 && r != 12000 && r != 16000 && r != 24000 && r != 48000)
    {
        error = "Opus codes at 8, 12, 16, 24 or 48 kHz";
        return false;
    }
    const std::vector<float> in = convert(pcm, frames, rate, channels, r, ch);
    const size_t             n  = in.size() / (size_t)ch;

    int          err = 0;
    OpusEncoder* enc = opus_encoder_create(r, ch, o.voice ? OPUS_APPLICATION_VOIP : OPUS_APPLICATION_AUDIO, &err);
    if (!enc || err != OPUS_OK)
    {
        error = "the Opus encoder could not start";
        return false;
    }
    opus_encoder_ctl(enc, OPUS_SET_BITRATE(o.bitrate));
    opus_encoder_ctl(enc, OPUS_SET_COMPLEXITY(o.complexity));
    if (o.voice)
        opus_encoder_ctl(enc, OPUS_SET_SIGNAL(OPUS_SIGNAL_VOICE));
    opus_int32 lookahead = 0;
    opus_encoder_ctl(enc, OPUS_GET_LOOKAHEAD(&lookahead));
    const int preskip = (int)((int64_t)lookahead * 48000 / r);

    OggWriter   w;
    std::string head = "OpusHead";
    head += (char)1;
    head += (char)ch;
    put_le(head, (uint64_t)preskip, 2);
    put_le(head, (uint64_t)rate, 4);   // the input's rate, as a player may want to report it
    put_le(head, 0, 2);                // output gain
    head += (char)0;                   // mapping family 0
    w.page({ head }, 0, 0x02);
    std::string tags = "OpusTags";
    const std::string vendor = "libopus 1.5.2";
    put_le(tags, vendor.size(), 4);
    tags += vendor;
    put_le(tags, 0, 4);
    w.page({ tags }, 0, 0);

    const int                frame = r / 50;   // 20 ms
    std::vector<float>       buf((size_t)frame * ch);
    std::vector<uint8_t>     packet(4000);
    std::vector<std::string> pending;
    size_t                   pending_bytes = 0;
    size_t                   pending_segs  = 0;   // lacing entries the pending packets take
    // A page's granule is what decoding the packets that end on it gives,
    // pre-skip included -- 960 a packet from 0 (RFC 7845 4); only the last
    // page's is the input's length plus the pre-skip. Starting at the
    // pre-skip put every page that far ahead, and a page just before the last
    // could then say more than the last does (review 2026-11-06b).
    int64_t                  granule = 0;
    const int64_t            total48 = (int64_t)n * 48000 / r;
    // Enough 20 ms frames to cover the encoder's lookahead (pre-skip) and the
    // whole input: what a reader trims off the front comes from the end.
    const int64_t need48 = preskip + total48;
    int64_t       made48 = 0;
    for (size_t at = 0;; at += (size_t)frame)
    {
        std::fill(buf.begin(), buf.end(), 0.0f);
        const size_t take = at < n ? std::min((size_t)frame, n - at) : 0;
        if (take)
            memcpy(buf.data(), in.data() + at * ch, take * ch * sizeof(float));
        const int bytes = opus_encode_float(enc, buf.data(), frame, packet.data(), (opus_int32)packet.size());
        if (bytes < 0)
        {
            opus_encoder_destroy(enc);
            error = "the Opus encoder failed";
            return false;
        }
        // A page's lacing holds 255 entries: when this packet's would not
        // fit, the page goes out first. At 510 kbit/s, 48 packets of 1275
        // bytes are 288 entries, and a count of 288 written in a byte broke
        // the stream.
        const size_t segs = (size_t)bytes / 255 + 1;
        if (!pending.empty() && pending_segs + segs > 255)
        {
            w.page(pending, granule, 0);
            pending.clear();
            pending_bytes = 0;
            pending_segs  = 0;
        }
        pending.emplace_back((const char*)packet.data(), (size_t)bytes);
        pending_bytes += (size_t)bytes;
        pending_segs += segs;
        granule += 960;
        made48 += 960;
        const bool last = made48 >= need48;
        // About a second a page, or less when the lacing would run out.
        if (last || pending.size() >= 50 || pending_bytes > 60000)
        {
            const int64_t g = last ? preskip + total48 : granule;
            w.page(pending, g, last ? 0x04 : 0);
            pending.clear();
            pending_bytes = 0;
            pending_segs  = 0;
        }
        if (last)
            break;
    }
    opus_encoder_destroy(enc);
    ogg.swap(w.out);
    return true;
}

} // namespace audio
} // namespace dil
