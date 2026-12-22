// The audio elements' C++: what dil/controls/audio/audio.dil,
// media_player.dil, sound_effect.dil and audio_recorder.dil declare as
// `native object`s. dilc builds one with the component that writes it,
// polls its getters every frame they are read, and connects its handlers to
// the signals below; everything here runs on the frame thread.
//
//     Audio { id: music; source: "music/theme.ogg"; loops: Audio.Infinite }
//     Button { text: music.playing ? "Pause" : "Play"
//              onClicked: music.playing ? music.pause() : music.play() }
//
//     MediaPlayer { id: mp; source: "a.mp3"
//                   onPlaybackStateChanged: ... }      // the longer names
//
//     SoundEffect { id: click; source: "click.wav" }   // a sound effect's
//     Button { onClicked: click.play() }
//
//     AudioRecorder { id: rec; outputLocation: "take.wav" }
//
// While something plays, positionChanged is raised every notifyInterval ms
// (and the frame that follows re-reads `position`); otherwise nothing ticks.
#pragma once

#include "dil/audio/dil_audio.h"
#include "dil/runtime/dil_after.h"

#include <functional>
#include <string>
#include <vector>

namespace dil {

// A signal in the shape dilc's native objects expect.
template <typename... A>
struct AudioSignal
{
    std::vector<std::function<void(A...)>> slots;

    int connect(std::function<void(A...)> f)
    {
        slots.push_back(std::move(f));
        return (int)slots.size();
    }
    void operator()(A... a) const
    {
        for (const auto& f : slots)
            f(a...);
    }
};

// What Audio and MediaPlayer share: a Player, the ticking, and the
// comparisons that turn polled state into change signals.
class AudioPlayerCore
{
public:
    AudioPlayerCore();
    virtual ~AudioPlayerCore();
    AudioPlayerCore(const AudioPlayerCore&)            = delete;
    AudioPlayerCore& operator=(const AudioPlayerCore&) = delete;

    std::string getSource() const { return p_.source(); }
    void        setSource(const std::string& s);
    bool        getAutoPlay() const { return auto_play_; }
    void        setAutoPlay(bool on);
    float       getVolume() const { return p_.volume(); }
    void        setVolume(double v) { p_.set_volume((float)v); }   // a .dil's real
    bool        getMuted() const { return p_.muted(); }
    void        setMuted(bool m) { p_.set_muted(m); }
    int         getLoops() const { return p_.loops(); }
    void        setLoops(int n) { p_.set_loops(n); }
    bool        getAudioFocus() const { return p_.request_focus(); }
    void        setAudioFocus(bool on) { p_.set_request_focus(on); }
    int         getNotifyInterval() const { return notify_ms_; }
    // Changed while it ticks: the tick starts again at the new interval.
    void        setNotifyInterval(int ms);

    bool        getPlaying() const { return p_.state() == audio::Player::Playing; }
    int         getPosition() const { return (int)p_.position_ms(); }
    int         getDuration() const { return (int)p_.duration_ms(); }
    std::string getErrorString() const { return p_.error(); }
    bool        getSeekable() const { return p_.duration_ms() > 0; }

    void play();
    void pause();
    void stop();
    void seek(int ms);

protected:
    audio::Player p_;

    // What changed, for the element to raise as its own signals.
    virtual void changed_state() {}
    virtual void changed_position(int) {}
    virtual void changed_duration(int) {}
    virtual void changed_status() {}
    virtual void ended() {}
    virtual void failed(const std::string&) {}
    virtual void focus_lost(bool, bool) {}
    virtual void focus_gained() {}

    // Compares and raises; starts or stops the tick.
    void poll();

private:
    bool        auto_play_ = false;
    int         notify_ms_ = 50;
    TimerHandle tick_;
    int         last_state_  = 0;
    int         last_pos_    = -1;
    int         last_dur_    = -1;
    int         last_status_ = -1;
};

// `Audio { }` -- DIL's own names.
class AudioObject : public AudioPlayerCore
{
public:
    enum Status { NoMedia = 0, Loading = 1, Loaded = 2, EndOfMedia = 3, Invalid = 4 };

    bool getPaused() const { return p_.state() == audio::Player::Paused; }
    int  getStatus() const { return (int)p_.status(); }
    void toggle() { getPlaying() ? pause() : play(); }

    AudioSignal<bool>        playingChanged;
    AudioSignal<int>         positionChanged;
    AudioSignal<int>         durationChanged;
    AudioSignal<int>         statusChanged;
    AudioSignal<>            finished;
    AudioSignal<std::string> errorOccurred;
    AudioSignal<bool, bool>  focusLost;
    AudioSignal<>            focusGained;

protected:
    void changed_state() override { playingChanged(getPlaying()); }
    void changed_position(int ms) override { positionChanged(ms); }
    void changed_duration(int ms) override { durationChanged(ms); }
    void changed_status() override { statusChanged(getStatus()); }
    void ended() override { finished(); }
    void failed(const std::string& e) override { errorOccurred(e); }
    void focus_lost(bool t, bool d) override { focusLost(t, d); }
    void focus_gained() override { focusGained(); }
};

// `MediaPlayer { }` -- the longer names and numbers, for ported
// code. Audio only: hasVideo is false. Volume and muted may sit on an
// AudioOutput; here they are on the player too (the converter folds
// `audioOutput: AudioOutput { volume: v }` into `volume: v`).
class MediaPlayerObject : public AudioPlayerCore
{
public:
    enum PlaybackState { StoppedState = 0, PlayingState = 1, PausedState = 2 };
    enum MediaStatus
    {
        NoMedia = 0, LoadingMedia = 1, LoadedMedia = 2, StalledMedia = 3, BufferingMedia = 4,
        BufferedMedia = 5, EndOfMedia = 6, InvalidMedia = 7
    };
    enum Error { NoError = 0, ResourceError = 1, FormatError = 2, NetworkError = 3, AccessDeniedError = 4 };

    int  getPlaybackState() const { return (int)p_.state(); }
    int  getMediaStatus() const;
    int  getError() const;
    bool getHasAudio() const
    {
        return p_.status() == audio::Player::Loaded || p_.status() == audio::Player::EndOfMedia;
    }
    bool getHasVideo() const { return false; }
    void setPosition(int ms) { seek(ms); }

    AudioSignal<>                 playbackStateChanged;
    AudioSignal<>                 playingChanged;
    AudioSignal<int>              positionChanged;
    AudioSignal<int>              durationChanged;
    AudioSignal<>                 mediaStatusChanged;
    AudioSignal<int, std::string> errorOccurred;
    AudioSignal<bool, bool>       focusLost;
    AudioSignal<>                 focusGained;

protected:
    void changed_state() override
    {
        playbackStateChanged();
        playingChanged();
        media_status_moved();   // Loaded and Buffered follow the state
    }
    void changed_position(int ms) override { positionChanged(ms); }
    void changed_duration(int ms) override { durationChanged(ms); }
    void changed_status() override { media_status_moved(); }
    void ended() override {}
    void failed(const std::string& e) override { errorOccurred(getError(), e); }
    void focus_lost(bool t, bool d) override { focusLost(t, d); }
    void focus_gained() override { focusGained(); }

private:
    int last_media_status_ = -1;
    void media_status_moved()
    {
        const int m = getMediaStatus();
        if (m != last_media_status_)
        {
            last_media_status_ = m;
            mediaStatusChanged();
        }
    }
};

// `SoundEffect { }` -- a sound effect's names: preloaded, low latency, and each
// play() overlaps the last.
class SoundEffectObject
{
public:
    enum Status { Null = 0, Loading = 1, Ready = 2, Error = 3 };
    enum Loop { Infinite = -2 };

    SoundEffectObject();
    ~SoundEffectObject();
    SoundEffectObject(const SoundEffectObject&)            = delete;
    SoundEffectObject& operator=(const SoundEffectObject&) = delete;

    std::string getSource() const { return clip_.source(); }
    void        setSource(const std::string& s);
    float       getVolume() const { return volume_; }
    void        setVolume(double v);   // a .dil's real
    bool        getMuted() const { return muted_; }
    void        setMuted(bool m);
    int         getLoops() const { return loops_; }
    void        setLoops(int n) { loops_ = n == 0 ? 1 : n; }
    bool        getPlaying() const { return clip_.playing(); }
    int         getStatus() const { return (int)clip_.status(); }
    bool        getLoaded() const { return clip_.status() == audio::Clip::Ready; }
    bool        isLoaded() const { return getLoaded(); }
    std::string getErrorString() const { return clip_.error(); }

    void play();
    void stop() { clip_.stop(); }

    AudioSignal<> playingChanged;
    AudioSignal<> statusChanged;
    AudioSignal<> loadedChanged;

private:
    audio::Clip clip_;
    float       volume_ = 1.0f;
    bool        muted_  = false;
    int         loops_  = 1;
    bool        was_playing_ = false;
    bool        was_loaded_  = false;

    float gain() const { return muted_ ? 0.0f : volume_; }
};

// `AudioRecorder { }` -- the microphone into a WAV file. Needs `AUDIO record`
// (and the microphone permission, which record() asks for).
class AudioRecorderObject
{
public:
    enum RecorderState { StoppedState = 0, RecordingState = 1 };

    AudioRecorderObject();
    ~AudioRecorderObject();
    AudioRecorderObject(const AudioRecorderObject&)            = delete;
    AudioRecorderObject& operator=(const AudioRecorderObject&) = delete;

    // A relative path is under dil::platform::files_dir().
    std::string getOutputLocation() const { return output_; }
    void        setOutputLocation(const std::string& s) { output_ = s; }
    std::string getActualLocation() const { return actual_; }
    int         getSampleRate() const { return rate_; }
    void        setSampleRate(int r) { rate_ = r < 0 ? 0 : r; }
    int         getChannelCount() const { return channels_; }
    void        setChannelCount(int c) { channels_ = c == 2 ? 2 : 1; }

    int         getRecorderState() const { return rec_.recording() ? RecordingState : StoppedState; }
    bool        getRecording() const { return rec_.recording(); }
    int         getDuration() const { return (int)rec_.duration_ms(); }
    float       getLevel() const { return level_; }
    std::string getErrorString() const { return error_; }

    void record();
    void stop();

    AudioSignal<>            recorderStateChanged;
    AudioSignal<int>         durationChanged;
    AudioSignal<std::string> errorOccurred;

private:
    audio::Recorder rec_;
    std::string     output_ = "recording.wav";
    std::string     actual_;
    std::string     error_;
    int             rate_     = 0;
    int             channels_ = 1;
    float           level_    = 0;
    TimerHandle     tick_;
    int             last_dur_ = -1;
    std::shared_ptr<AudioRecorderObject*> self_;
};

} // namespace dil
