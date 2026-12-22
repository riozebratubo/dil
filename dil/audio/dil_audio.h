// dil::audio -- sound out, and sound in.
//
// Two layers, so a synthesizer and a button click are both at home:
//
//   Out / In   the callback streams. The app fills (or reads) interleaved
//              float frames on a high-priority thread the backend owns. What
//              is asked for -- rate, channels, a latency class -- is a wish;
//              what was granted is readable once the stream is open.
//
//   mixer      one shared Out that any number of voices play through, each
//              with its own gain, pause and rate (a voice at 44.1 kHz on a
//              48 kHz device is resampled). Player and Clip sit on it, and so
//              do the Audio, MediaPlayer and SoundEffect elements.
//
//     auto out = dil::audio::Out::open({}, [](float* f, int frames, int ch) {
//         for (int i = 0; i < frames * ch; ++i) f[i] = 0;   // fill every frame
//     });
//
//     dil::audio::Player p;
//     p.on_finished([] { ... });            // on the frame thread
//     p.open("music/theme.ogg");
//     p.play();
//
// Backends: WASAPI on Windows (the preview too), AAudio on Android (OpenSL ES
// with `AUDIO opensl`, for Android 7), CoreAudio on macOS and iOS, PipeWire /
// PulseAudio / ALSA on Linux, dlopen'd in that order.
//
// Opt-in: dil_app(... AUDIO [mp3] [ogg] [flac] [record] [opensl]). WAV is
// always decoded; each other format is its own keyword and links nothing
// unless named. See dil/cmake/dil_audio.cmake.
//
// Threads. Out's and In's callbacks run on the audio thread: no locks, no
// allocation, no I/O there. Everything else here is frame-thread API unless it
// says otherwise, and every callback this header takes besides those two runs
// on the frame thread.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace dil {
namespace audio {

//-----------------------------------------------------------------------------
// Streams
//-----------------------------------------------------------------------------

enum class Latency : uint8_t
{
    Normal,        // the platform's default buffer: right for music and UI sounds
    Low,           // as small as the device goes: an instrument, a metronome
    PowerSaving    // larger buffers, fewer wake-ups: long playback in the background
};

// What the sound is for. Android routes and mixes by it: Media
// follows the media volume; Alarm the alarm volume, plays through Do Not Disturb
// as the system allows, and asks for focus as an alarm. Nothing elsewhere.
enum class Usage : uint8_t
{
    Media,
    Alarm,
};

struct StreamOptions
{
    int     sample_rate = 0;    // 0: the device's own rate
    int     channels    = 2;    // 1 or 2 (a device with more is downmixed to these)
    Latency latency     = Latency::Normal;
    Usage   usage       = Usage::Media;
};

// What a stream got: these are the numbers the callback works in.
struct Granted
{
    int    sample_rate   = 0;
    int    channels      = 0;
    int    buffer_frames = 0;   // frames per callback, as the backend reported it
    double latency_ms    = 0;   // the backend's estimate, from write to speaker (or mic to read)
};

// Fills `frames` interleaved frames of `channels` samples in [-1, 1]. Every
// sample must be written: the buffer holds garbage when it is called.
using RenderFn = std::function<void(float* out, int frames, int channels)>;

// Hears `frames` interleaved frames the microphone captured.
using CaptureFn = std::function<void(const float* in, int frames, int channels)>;

namespace detail {
struct Stream;
}

// The output stream. A handle: copies share one stream, and the stream closes
// when the last handle goes (or on close()). Opened started.
class Out
{
public:
    Out() = default;

    // Opens the default output device. Check valid(); error() says why not.
    // A device that goes away (headphones unplugged) is followed: the stream
    // moves to the new default and the callback carries on, perhaps at a new
    // rate -- read granted() again after reopened() moves.
    static Out open(const StreamOptions& options, RenderFn render);

    bool        valid() const;
    std::string error() const;
    Granted     granted() const;

    // Stops the callback without closing (pause), and starts it again.
    void stop();
    void start();
    void close();

    // Times the callback found nothing ready in time and the device played
    // silence (or the backend reported a glitch). 0 on a steady stream.
    uint64_t underruns() const;
    // Frames handed to the device since open.
    uint64_t frames() const;
    // Times the stream followed a device change.
    int reopened() const;

private:
    std::shared_ptr<detail::Stream> s_;
};

// The input stream: the default microphone. The same handle shape as Out.
// The microphone permission (RECORD_AUDIO, NSMicrophoneUsageDescription) has
// to have been granted first -- dil::platform::request_permissions() -- or the
// open fails with error() saying so. Needs `AUDIO record`.
class In
{
public:
    In() = default;

    static In open(const StreamOptions& options, CaptureFn capture);

    bool        valid() const;
    std::string error() const;
    Granted     granted() const;
    void        stop();
    void        start();
    void        close();
    uint64_t    overruns() const;   // captured frames dropped because the callback was late
    uint64_t    frames() const;

private:
    std::shared_ptr<detail::Stream> s_;
};

// Inside a RenderFn or CaptureFn: the rate this callback runs at (it can
// change when the stream follows a device change). 0 anywhere else.
int callback_rate();

// Whether this build can record at all (`AUDIO record`), and whether the
// backend can open a device -- false in a build with no audio backend.
bool can_record();
bool can_play();

//-----------------------------------------------------------------------------
// Voices and the mixer
//-----------------------------------------------------------------------------

// Something the mixer plays. pull() runs on the audio thread and fills up to
// `frames` interleaved frames at the voice's own rate and channel count; it
// returns how many it wrote, and fewer than asked means the voice has ended.
// A voice that has nothing yet but has not ended (a stream still decoding)
// writes silence and returns `frames`.
class Voice
{
public:
    virtual ~Voice() = default;
    virtual int sample_rate() const = 0;
    virtual int channels() const    = 0;
    virtual int pull(float* out, int frames) = 0;
};

using VoiceId = uint32_t;

namespace mixer {

// Starts `v` (opening the shared output if it is not open). `on_end` runs on
// the frame thread once, when the voice ends by itself or is stopped. 0 when
// the output could not be opened; error() then says why.
VoiceId play(std::shared_ptr<Voice> v, float gain = 1.0f, std::function<void()> on_end = {});

// Gain changes ramp over one buffer, so nothing clicks. A stopped voice fades
// out over a few milliseconds before it is dropped.
void set_gain(VoiceId id, float gain);
void set_paused(VoiceId id, bool paused);
void stop(VoiceId id);
bool active(VoiceId id);

// Over every voice.
void  set_master_gain(float gain);
float master_gain();

// The shared stream's numbers (0s while it is closed).
Granted granted();
std::string error();
uint64_t underruns();

// The shared stream closes this long after the last voice ends, and reopens
// with the next one (default 5000 ms). keep_open(true) keeps it open from the
// first voice on, for the lowest first-sound latency, at the cost of the
// device staying awake. Both off the audio thread.
void set_idle_close_ms(int ms);
void set_keep_open(bool on);

// What the stream asks for. An open stream is reopened with it at once
// (playing voices carry on); a closed one takes it at its next open.
void set_options(const StreamOptions& options);
// What was last asked for (the defaults until set_options()).
StreamOptions options();

// For tests: the mixer renders into a buffer instead of a device. While on,
// play() opens nothing and render() pulls `frames` frames at `rate`/`channels`.
void use_offline(int rate, int channels);
void render_offline(float* out, int frames);
// Back to the device: the next play() opens it.
void use_device();

} // namespace mixer

//-----------------------------------------------------------------------------
// Decoding
//-----------------------------------------------------------------------------

enum class Format : uint8_t { Unknown, Wav, Mp3, Ogg, Flac, Opus };

// The bytes behind a source: a file on disk (read as needed) or a block of
// memory (an asset mapped from the APK, or bytes the app holds).
class Reader
{
public:
    virtual ~Reader() = default;
    virtual size_t   read(void* dst, size_t bytes) = 0;
    virtual bool     seek(uint64_t to) = 0;
    virtual uint64_t tell() const = 0;
    virtual uint64_t size() const = 0;
    // The whole thing in memory, when it is (a mapped asset): decoders that
    // want a block take it from here instead of reading.
    virtual const uint8_t* data() const { return nullptr; }
};

// `source` as the elements take it: an absolute path or "file://" URL is a
// file; anything else is an asset first (inside the APK, or under the asset
// root on a desktop), then a path relative to the working directory. "assets:/"
// and "assets:/" read as assets, for ported code. Null, with
// `error` set, when there is nothing there.
std::unique_ptr<Reader> open_source(const std::string& source, std::string& error);

// Bytes the caller keeps alive for as long as the reader lives.
std::unique_ptr<Reader> memory_reader(const uint8_t* data, size_t size);
// Bytes the reader owns.
std::unique_ptr<Reader> memory_reader(std::vector<uint8_t> bytes);

class Decoder
{
public:
    virtual ~Decoder() = default;
    virtual int      sample_rate() const = 0;
    virtual int      channels() const    = 0;
    // 0 when the format cannot say without decoding it all.
    virtual uint64_t length() const = 0;
    // Interleaved float frames; fewer than asked at the end, 0 after it.
    virtual int  read(float* out, int frames) = 0;
    virtual bool seek(uint64_t frame) = 0;
};

// What the bytes are, by their first bytes (not the name).
Format sniff(Reader& r);

// A decoder for whatever `r` holds; null when the format is unknown or its
// keyword was not in the build (`error` says which). Takes the reader.
std::unique_ptr<Decoder> open_decoder(std::unique_ptr<Reader> r, std::string& error);

// Which formats this build decodes ("wav mp3 ...").
std::string formats();

//-----------------------------------------------------------------------------
// Player: a file or asset, streamed
//-----------------------------------------------------------------------------
//
// Decodes on a thread of its own, a little ahead of the audio thread, and
// plays through the mixer. One Player is one sound at a time; two Players play
// together.

class Player
{
public:
    enum State : uint8_t { Stopped, Playing, Paused };
    enum Status : uint8_t { NoMedia, Loading, Loaded, EndOfMedia, Invalid };

    Player();
    ~Player();
    Player(const Player&)            = delete;
    Player& operator=(const Player&) = delete;

    // Names what to play; loading starts at once, on the decoding thread, so
    // duration_ms() is known before play(). Stops what was playing.
    void open(const std::string& source);
    const std::string& source() const { return source_; }

    void play();
    void pause();
    void stop();               // and back to the start
    void seek_ms(int64_t ms);

    State   state() const { return state_; }
    Status  status() const;
    int64_t position_ms() const;
    int64_t duration_ms() const;   // 0 until known
    std::string error() const;

    void  set_volume(float v);     // 0..1, linear
    float volume() const { return volume_; }
    void  set_muted(bool m);
    bool  muted() const { return muted_; }

    // How many times to play it through: 1 (the default), N, or -1 forever.
    void set_loops(int n);
    int  loops() const { return loops_; }

    // Android's audio focus (and iOS's interruptions): with it on (the
    // default), play() asks for focus and the handlers below hear what the
    // system decides. Nothing is paused for the app: it decides.
    void set_request_focus(bool on) { request_focus_ = on; }
    bool request_focus() const { return request_focus_; }

    // All on the frame thread.
    void on_finished(std::function<void()> fn) { on_finished_ = std::move(fn); }
    void on_error(std::function<void(const std::string&)> fn) { on_error_ = std::move(fn); }
    void on_loaded(std::function<void()> fn) { on_loaded_ = std::move(fn); }
    // transient: the loss is expected to end (a call, a navigation prompt);
    // can_duck: playing on, quieter, is acceptable.
    void on_focus_lost(std::function<void(bool transient, bool can_duck)> fn) { on_focus_lost_ = std::move(fn); }
    void on_focus_gained(std::function<void()> fn) { on_focus_gained_ = std::move(fn); }

    struct Shared;   // between the frame thread, the decoder and the voice

private:
    std::shared_ptr<Shared> sh_;
    std::string source_;
    VoiceId     voice_  = 0;
    State       state_  = Stopped;
    float       volume_ = 1.0f;
    bool        muted_  = false;
    int         loops_  = 1;
    bool        request_focus_ = true;
    bool        has_focus_     = false;
    int         focus_id_      = 0;
    unsigned    gen_           = 0;
    // Played through to the end: status() reads EndOfMedia until the next
    // play(), seek, stop() or open(), as mediaStatus does.
    bool        at_end_        = false;

    std::function<void()>                   on_finished_;
    std::function<void(const std::string&)> on_error_;
    std::function<void()>                   on_loaded_;
    std::function<void(bool, bool)>         on_focus_lost_;
    std::function<void()>                   on_focus_gained_;

    void start_voice();
    void end_voice();
    void apply_gain();
    unsigned    rid_ = 0;   // the live voice's reader id
    void voice_ended(unsigned gen, unsigned rid);
    void take_focus();
    void drop_focus();
    friend struct PlayerAccess;
};

//-----------------------------------------------------------------------------
// Clip: a short sound, decoded whole, played as often as asked
//-----------------------------------------------------------------------------
//
// What SoundEffect is: the PCM is decoded once (off the frame thread) and kept,
// and each play() is a new voice on the mixer, so presses in quick succession
// overlap rather than restart.

class Clip
{
public:
    enum Status : uint8_t { Null, Loading, Ready, Error };

    Clip();
    ~Clip();
    Clip(const Clip&)            = delete;
    Clip& operator=(const Clip&) = delete;

    void   load(const std::string& source);
    Status status() const;
    const std::string& source() const { return source_; }
    std::string error() const;
    int64_t duration_ms() const;

    // Plays it `loops` times through (-1 forever) at `gain`; a play() before
    // the clip is ready plays once it is. Returns the voice, or 0.
    VoiceId play(float gain = 1.0f, int loops = 1);
    // Stops every voice this clip started.
    void stop();
    bool playing() const { return !voices_.empty(); }
    // The gain of the voices playing now (a new play() takes its own).
    void set_gain(float gain);

    void on_status(std::function<void()> fn) { on_status_ = std::move(fn); }
    // Each time the last of its voices ends.
    void on_stopped(std::function<void()> fn) { on_stopped_ = std::move(fn); }
    // Each time the first of its voices starts: at play(), or -- for a play()
    // asked for while the clip was loading -- once it has loaded.
    void on_started(std::function<void()> fn) { on_started_ = std::move(fn); }

    struct Pcm;

    // The loader and the mixer call these, on the frame thread.
    void loaded_();
    void voice_done_();

private:
    std::shared_ptr<Pcm>   pcm_;
    std::string            source_;
    std::vector<VoiceId>   voices_;
    int                    pending_loops_ = 0;
    float                  pending_gain_  = 1.0f;
    bool                   pending_       = false;
    std::function<void()>  on_status_;
    std::function<void()>  on_stopped_;
    std::function<void()>  on_started_;
    // What a voice's end reaches this Clip through: the Clip's own, not the
    // sound's -- a load() lets the old sound go while its voices are still
    // fading out, and their ends never arrived, so playing() stayed true
    // (review 2026-11-04g). Null once the Clip is gone.
    std::shared_ptr<Clip*> self_ = std::make_shared<Clip*>(this);
};

//-----------------------------------------------------------------------------
// Recording to a file
//-----------------------------------------------------------------------------

// The microphone into a WAV file (16-bit PCM), written on a thread of its own
// so the audio thread never touches the disk. Needs `AUDIO record`.
class Recorder
{
public:
    Recorder();
    ~Recorder();
    Recorder(const Recorder&)            = delete;
    Recorder& operator=(const Recorder&) = delete;

    // Asks for the microphone permission first, if it has not been granted;
    // `done` hears whether recording started (on the frame thread).
    void start(const std::string& path, const StreamOptions& options,
               std::function<void(bool ok, const std::string& error)> done = {});
    void stop();
    bool recording() const;
    int64_t duration_ms() const;
    // The loudest sample since the last call, 0..1: what a level meter reads.
    float take_peak();
    std::string error() const;

    struct Shared;

private:
    std::shared_ptr<Shared> sh_;
};

//-----------------------------------------------------------------------------
// Focus
//-----------------------------------------------------------------------------
//
// Android's audio focus, iOS's session interruptions; nothing elsewhere (the
// calls succeed and nothing is ever heard). Player uses this itself; it is
// here for an app driving Out directly.

namespace focus {

enum class Change : uint8_t { Gained, Lost, LostTransient, LostTransientCanDuck };

// Asks for focus for media playback. `on_change` runs on the frame thread for
// as long as the request stands. Returns an id for abandon(), 0 when refused.
int  request(std::function<void(Change)> on_change);
void abandon(int id);

} // namespace focus

} // namespace audio
} // namespace dil
