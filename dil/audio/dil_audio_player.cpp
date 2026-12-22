// dil::audio::Player -- a file or asset, decoded a little ahead on a thread of
// its own and played through the mixer. See dil_audio.h.
//
// Three parties share Player::Shared: the frame thread (the Player), the
// decoding thread (the worker), and the audio thread (the voice). The worker
// writes decoded frames into a sample ring and the voice reads them; the
// worker is detached and holds its own reference, so a Player can go while a
// long file is still being scanned without the frame thread waiting for it.
//
// A seek is a handshake, so the voice never plays a frame from before it:
// the frame thread bumps `seek_req`; the voice (or the frame thread, when no
// voice is live) drains the ring and acknowledges with `flushed`; only then
// does the worker seek the decoder and write again, and it says so with
// `handled`. The voice treats the end of the stream as the end only when no
// seek is pending.
//
// The worker can be past its check for a seek and still writing a chunk from
// the old place when the voice drains: that chunk lands in the drained ring.
// So the worker also says where its writes from the new place start
// (`seek_w`), the voice plays silence until the seek is handled and then
// skips to there.

#include "dil/audio/dil_audio.h"
#include "dil/audio/dil_audio_dsp.h"
#include "dil/runtime/dil_after.h"

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <thread>

namespace dil {
namespace audio {

struct Player::Shared
{
    // Set once by the frame thread before the worker starts.
    std::string source;

    std::atomic<bool> quit{false};

    // Published by the worker once the decoder is open.
    std::atomic<int>      status{Player::Loading};
    std::atomic<int>      rate{0};
    std::atomic<int>      channels{0};
    std::atomic<uint64_t> length{0};      // frames, 0 when unknown
    std::mutex            err_mu;
    std::string           error;

    detail::SampleRing    ring;
    std::atomic<bool>     eof{false};     // the worker wrote the last frame of the last loop
    std::atomic<int>      loops_left{1};  // -1 forever

    std::atomic<unsigned> seek_req{0};
    std::atomic<unsigned> flushed{0};
    std::atomic<unsigned> handled{0};
    std::atomic<size_t>   seek_w{0};      // the ring's write position when `handled` was set
    std::atomic<unsigned> skipped{0};     // the reader's: the seek it skipped to seek_w for
    std::atomic<uint64_t> seek_to{0};     // frames

    // Where playback is: base (the last seek) plus what the voice consumed.
    std::atomic<uint64_t> base{0};
    std::atomic<uint64_t> consumed{0};

    std::atomic<uint64_t> starved{0};     // pulls the ring could not fill

    // The ring has one reader at a time. `reader` names the voice allowed to
    // read (0: none -- stop() revokes it at once, so a voice still fading out
    // ends instead of racing the next one); `busy` is held while anyone reads
    // or drains, so the frame thread's drain never overlaps a voice's pull.
    std::atomic<unsigned> reader{0};
    std::atomic<bool>     busy{false};
    unsigned              next_reader = 0;   // frame thread

    // The frame thread's: null once the Player is gone.
    Player* owner = nullptr;

    std::mutex              mu;
    std::condition_variable cv;

    void set_error(const std::string& e)
    {
        std::lock_guard<std::mutex> lock(err_mu);
        error = e;
    }
};

struct PlayerAccess
{
    static void loaded(const std::shared_ptr<Player::Shared>& sh, unsigned gen);
};

namespace {

// The frame thread drains for a seek when no voice may read. Best effort: if a
// revoked voice happens to be mid-pull, the next voice drains on its first pull.
void flush_here(Player::Shared& sh)
{
    bool idle = false;
    if (sh.reader.load() != 0 || !sh.busy.compare_exchange_strong(idle, true))
        return;
    const unsigned req = sh.seek_req.load();
    if (sh.flushed.load() != req)
    {
        sh.ring.drain();
        sh.consumed.store(0);
        sh.flushed.store(req);
    }
    sh.busy.store(false);
}

void worker(std::shared_ptr<Player::Shared> sh, unsigned gen)
{
    std::string err;
    std::unique_ptr<Reader> r = open_source(sh->source, err);
    std::unique_ptr<Decoder> dec;
    if (r)
        dec = open_decoder(std::move(r), err);
    if (!dec)
    {
        sh->set_error(err);
        sh->status.store(Player::Invalid);
        dil::post([sh, gen] { PlayerAccess::loaded(sh, gen); });
        return;
    }

    const int ch = dec->channels();
    sh->ring.reset((size_t)dec->sample_rate() * ch / 2 + 4096);   // about half a second
    sh->rate.store(dec->sample_rate());
    sh->channels.store(ch);
    sh->length.store(dec->length());
    sh->status.store(Player::Loaded);
    dil::post([sh, gen] { PlayerAccess::loaded(sh, gen); });

    constexpr int kChunk = 1024;
    std::vector<float> buf((size_t)kChunk * ch);
    int    have = 0;      // frames in buf not yet written
    int    at   = 0;
    // Whether this pass began at the start of the stream, and how many frames
    // it has given since: a looping one that reaches its end having given none
    // has nothing to play, and goes round no more -- seeking to 0 and reading
    // nothing again spun a core for as long as the Player lived (review
    // 2026-11-02i: a file that decodes to no frames, loops: -1).
    bool     from_start  = true;
    uint64_t pass_frames = 0;

    while (!sh->quit.load())
    {
        const unsigned req = sh->seek_req.load();
        if (req != sh->handled.load())
        {
            if (sh->flushed.load() != req)
            {
                std::unique_lock<std::mutex> lock(sh->mu);
                sh->cv.wait_for(lock, std::chrono::milliseconds(2));
                continue;
            }
            const uint64_t to = sh->seek_to.load();
            dec->seek(to);
            from_start  = to == 0;
            pass_frames = 0;
            have = at = 0;
            sh->eof.store(false);
            sh->seek_w.store(sh->ring.written());   // before `handled`: the voice reads it after
            sh->handled.store(req);
        }

        if (have == 0 && !sh->eof.load())
        {
            have = dec->read(buf.data(), kChunk);
            at   = 0;
            if (have < 0)
                have = 0;
            pass_frames += (uint64_t)have;
            if (have < kChunk)
            {
                // The end of this pass: round again, or that was it.
                const int  left  = sh->loops_left.load();
                const bool empty = from_start && pass_frames == 0;
                if (left != 1 && left != 0 && !empty)
                {
                    from_start  = true;
                    pass_frames = 0;
                    if (left > 1)
                        sh->loops_left.store(left - 1);
                    dec->seek(0);
                    if (have == 0)
                        continue;
                }
                else if (have == 0)
                {
                    sh->eof.store(true);
                    continue;
                }
                else
                {
                    // Write this last piece, then say so.
                    const size_t w = sh->ring.write(buf.data(), (size_t)have * ch, (size_t)ch);
                    at += (int)(w / ch);
                    if (at >= have)
                    {
                        have = at = 0;
                        sh->eof.store(true);
                    }
                    else
                    {
                        // The ring is full: write the rest first, then the end.
                        while (at < have && !sh->quit.load() && sh->seek_req.load() == sh->handled.load())
                        {
                            std::this_thread::sleep_for(std::chrono::milliseconds(5));
                            at += (int)(sh->ring.write(buf.data() + (size_t)at * ch, (size_t)(have - at) * ch, (size_t)ch) / ch);
                        }
                        if (at >= have)
                            sh->eof.store(true);
                        have = at = 0;
                    }
                    continue;
                }
            }
        }

        if (have > at)
        {
            const size_t w = sh->ring.write(buf.data() + (size_t)at * ch, (size_t)(have - at) * ch, (size_t)ch);
            at += (int)(w / ch);
            if (at >= have)
                have = at = 0;
            if (w > 0)
                continue;
        }
        // Full, or at the end: wait for room.
        std::unique_lock<std::mutex> lock(sh->mu);
        sh->cv.wait_for(lock, std::chrono::milliseconds(8));
    }
}

class PlayerVoice final : public Voice
{
public:
    PlayerVoice(std::shared_ptr<Player::Shared> sh, unsigned id)
        : sh_(std::move(sh)), id_(id), rate_(sh_->rate.load()), ch_(sh_->channels.load())
    {
    }

    int sample_rate() const override { return rate_; }
    int channels() const override { return ch_; }

    int pull(float* out, int frames) override
    {
        Player::Shared& sh = *sh_;
        if (sh.reader.load(std::memory_order_acquire) != id_)
            return 0;   // stop() revoked this voice: it ends
        bool idle = false;
        if (!sh.busy.compare_exchange_strong(idle, true, std::memory_order_acquire))
        {
            std::fill(out, out + (size_t)frames * ch_, 0.0f);
            return frames;
        }
        const int n = pull_locked(sh, out, frames);
        sh.busy.store(false, std::memory_order_release);
        return n;
    }

private:
    std::shared_ptr<Player::Shared> sh_;
    unsigned id_;
    int rate_, ch_;

    int pull_locked(Player::Shared& sh, float* out, int frames)
    {
        if (sh.reader.load(std::memory_order_acquire) != id_)
            return 0;
        const unsigned req = sh.seek_req.load(std::memory_order_acquire);
        if (sh.flushed.load(std::memory_order_relaxed) != req)
        {
            sh.ring.drain();
            sh.consumed.store(0);
            sh.flushed.store(req, std::memory_order_release);
        }
        const bool settled = sh.handled.load(std::memory_order_acquire) == req;
        if (!settled)
        {
            // The worker may still write from the old place: none of it plays.
            std::fill(out, out + (size_t)frames * ch_, 0.0f);
            return frames;
        }
        if (sh.skipped.load(std::memory_order_relaxed) != req)
        {
            sh.ring.skip_to(sh.seek_w.load(std::memory_order_acquire));
            sh.skipped.store(req, std::memory_order_relaxed);
        }
        const bool eof     = sh.eof.load(std::memory_order_acquire);
        const int  got     = (int)(sh.ring.read(out, (size_t)frames * ch_) / (size_t)ch_);
        sh.consumed.fetch_add((uint64_t)got, std::memory_order_relaxed);
        if (got < frames)
        {
            if (eof && sh.ring.readable() == 0)
                return got;   // the end
            std::fill(out + (size_t)got * ch_, out + (size_t)frames * ch_, 0.0f);
            sh.starved.fetch_add(1, std::memory_order_relaxed);
        }
        return frames;
    }
};

} // namespace

void PlayerAccess::loaded(const std::shared_ptr<Player::Shared>& sh, unsigned gen)
{
    Player* p = sh->owner;
    if (!p || p->sh_ != sh || p->gen_ != gen)
        return;
    if (sh->status.load() == Player::Invalid)
    {
        p->state_ = Player::Stopped;
        // A play() while it loaded asked for focus; nothing will play now, and
        // stop() returns early on a stopped Player, so it is let go here -- on
        // Android other apps' audio stayed paused for as long as the Player
        // lived (review 2026-11-04g).
        p->drop_focus();
        // Through copies: a handler may set itself again, or let the Player
        // go, and it is the stored function either would destroy mid-call
        // (review 2026-11-04b).
        if (auto f = p->on_error_)
            f(p->error());
        return;
    }
    if (auto f = p->on_loaded_)
    {
        f();
        if (sh->owner != p)
            return;   // the handler let the Player go
    }
    // A play() that came while loading starts now.
    if (p->state_ == Player::Playing && !p->voice_)
        p->start_voice();
}

Player::Player() = default;

Player::~Player()
{
    if (voice_)
        mixer::stop(voice_);
    drop_focus();
    if (sh_)
    {
        sh_->owner = nullptr;
        sh_->quit.store(true);
        sh_->cv.notify_all();
    }
}

void Player::open(const std::string& source)
{
    if (voice_)
        mixer::stop(voice_);
    voice_  = 0;
    rid_    = 0;
    state_  = Stopped;
    at_end_ = false;
    // Stopped, as stop() leaves it: the focus a playing source held goes too.
    drop_focus();
    if (sh_)
    {
        sh_->owner = nullptr;
        sh_->quit.store(true);
        sh_->cv.notify_all();
        sh_.reset();
    }
    source_ = source;
    ++gen_;
    if (source.empty())
        return;
    sh_         = std::make_shared<Shared>();
    sh_->source = source;
    sh_->owner  = this;
    sh_->loops_left.store(loops_);
    std::thread(worker, sh_, gen_).detach();
}

void Player::start_voice()
{
    if (!sh_ || sh_->status.load() != Loaded)
        return;
    const unsigned gen = gen_;
    std::shared_ptr<Shared> sh = sh_;
    const unsigned id = ++sh_->next_reader;
    sh_->reader.store(id);
    rid_   = id;
    voice_ = mixer::play(std::make_shared<PlayerVoice>(sh_, id), muted_ ? 0.0f : volume_,
                         [sh, gen, id] {
                             if (Player* p = sh->owner)
                                 p->voice_ended(gen, id);
                         });
    if (!voice_)
    {
        state_ = Stopped;
        sh_->reader.store(0);
        sh_->set_error(mixer::error());
        if (auto f = on_error_)
            f(mixer::error());
    }
}

void Player::voice_ended(unsigned gen, unsigned rid)
{
    if (gen != gen_)
        return;
    if (rid != rid_ || voice_ == 0)
    {
        // stop() already let it go (and perhaps a new voice started since).
        if (sh_)
            flush_here(*sh_);
        return;
    }
    voice_ = 0;
    rid_   = 0;
    if (sh_)
        sh_->reader.store(0);
    if (state_ == Stopped)
    {
        if (sh_)
            flush_here(*sh_);
        return;
    }
    // It played to the end: back to the start, stopped, and say so -- its
    // status EndOfMedia until it is played, sought, stopped or replaced.
    state_  = Stopped;
    at_end_ = true;
    drop_focus();
    if (sh_)
    {
        sh_->loops_left.store(loops_);
        sh_->base.store(0);
        sh_->seek_to.store(0);
        sh_->seek_req.fetch_add(1);
        flush_here(*sh_);
        sh_->cv.notify_all();
    }
    if (auto f = on_finished_)
        f();
}

void Player::play()
{
    if (!sh_)
        return;
    if (sh_->status.load() == Invalid)
    {
        if (auto f = on_error_)
            f(error());
        return;
    }
    if (state_ == Playing)
        return;
    at_end_ = false;
    take_focus();
    if (state_ == Paused && voice_)
    {
        state_ = Playing;
        mixer::set_paused(voice_, false);
        return;
    }
    state_ = Playing;
    if (!voice_)
        start_voice();
}

void Player::pause()
{
    if (state_ != Playing)
        return;
    state_ = Paused;
    if (voice_)
        mixer::set_paused(voice_, true);
}

void Player::stop()
{
    // A stop() after the end is LoadedMedia again, though nothing moves.
    at_end_ = false;
    if (state_ == Stopped && !voice_)
        return;
    state_ = Stopped;
    if (sh_)
        sh_->reader.store(0);   // the voice ends at its next pull
    if (voice_)
        mixer::stop(voice_);
    voice_ = 0;
    rid_   = 0;
    drop_focus();
    if (sh_)
    {
        sh_->loops_left.store(loops_);
        sh_->base.store(0);
        sh_->seek_to.store(0);
        sh_->seek_req.fetch_add(1);
        flush_here(*sh_);
        sh_->cv.notify_all();
    }
}

void Player::seek_ms(int64_t ms)
{
    if (!sh_)
        return;
    if (ms < 0)
        ms = 0;
    at_end_ = false;
    const int rate = sh_->rate.load();
    // In doubles: ms * rate in int64 overflowed (undefined) past about 1.2e13 ms
    // at 768 kHz -- a seek to INT64_MAX ("the end") wrapped to somewhere else.
    const double   at    = rate > 0 ? (double)ms * (double)rate / 1000.0 : 0.0;
    uint64_t frame = at >= 4.0e18 ? (uint64_t)4.0e18 : (uint64_t)at;
    const uint64_t len = sh_->length.load();
    if (len && frame > len)
        frame = len;
    sh_->base.store(frame);
    sh_->seek_to.store(frame);
    sh_->seek_req.fetch_add(1);
    if (!voice_)
        flush_here(*sh_);
    sh_->cv.notify_all();
}

Player::Status Player::status() const
{
    if (!sh_)
        return NoMedia;
    const Status s = (Status)sh_->status.load();
    return s == Loaded && at_end_ ? EndOfMedia : s;
}

int64_t Player::position_ms() const
{
    if (!sh_)
        return 0;
    const int rate = sh_->rate.load();
    if (rate <= 0)
        return 0;
    uint64_t f = sh_->base.load();
    if (sh_->flushed.load() == sh_->seek_req.load())
        f += sh_->consumed.load();
    const uint64_t len = sh_->length.load();
    if (len)
        f = loops_ == 1 ? (f > len ? len : f) : f % len;
    return (int64_t)(f * 1000 / (uint64_t)rate);
}

int64_t Player::duration_ms() const
{
    if (!sh_)
        return 0;
    const int rate = sh_->rate.load();
    return rate > 0 ? (int64_t)(sh_->length.load() * 1000 / (uint64_t)rate) : 0;
}

std::string Player::error() const
{
    if (!sh_)
        return std::string();
    std::lock_guard<std::mutex> lock(sh_->err_mu);
    return sh_->error;
}

void Player::apply_gain()
{
    if (voice_)
        mixer::set_gain(voice_, muted_ ? 0.0f : volume_);
}

void Player::set_volume(float v)
{
    volume_ = v < 0 ? 0 : (v > 1 ? 1 : v);
    apply_gain();
}

void Player::set_muted(bool m)
{
    muted_ = m;
    apply_gain();
}

void Player::set_loops(int n)
{
    loops_ = n == 0 ? 1 : n;
    if (sh_)
        sh_->loops_left.store(loops_);
}

void Player::take_focus()
{
    if (!request_focus_ || has_focus_)
        return;
    std::shared_ptr<Shared> sh = sh_;
    focus_id_ = focus::request([sh](focus::Change c) {
        Player* p = sh ? sh->owner : nullptr;
        if (!p)
            return;
        if (c == focus::Change::Gained)
        {
            if (auto f = p->on_focus_gained_)
                f();
        }
        else if (auto f = p->on_focus_lost_)
            f(c != focus::Change::Lost, c == focus::Change::LostTransientCanDuck);
    });
    has_focus_ = focus_id_ != 0;
    // Refused (a call is in progress, say): the app hears it as a transient
    // loss, and plays on unless it decides otherwise.
    if (!has_focus_)
    {
        std::weak_ptr<Shared> weak = sh_;
        dil::post([weak] {
            std::shared_ptr<Shared> s = weak.lock();
            Player* p = s ? s->owner : nullptr;
            if (p)
                if (auto f = p->on_focus_lost_)
                    f(true, false);
        });
    }
}

void Player::drop_focus()
{
    if (!has_focus_)
        return;
    focus::abandon(focus_id_);
    focus_id_  = 0;
    has_focus_ = false;
}

void Player::end_voice() { stop(); }

} // namespace audio
} // namespace dil
