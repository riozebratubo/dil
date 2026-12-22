// The audio elements' C++ -- see dil_audio_objects.h. Its own translation
// unit: an app that writes none of the elements links none of this.

#include "dil/audio/dil_audio_objects.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_local_path.h"

namespace dil {

//-----------------------------------------------------------------------------
// AudioPlayerCore
//-----------------------------------------------------------------------------

AudioPlayerCore::AudioPlayerCore()
{
    p_.on_loaded([this] {
        poll();
        if (auto_play_)
            play();
    });
    p_.on_finished([this] {
        poll();
        ended();
    });
    p_.on_error([this](const std::string& e) {
        poll();
        failed(e);
    });
    p_.on_focus_lost([this](bool transient, bool duck) { focus_lost(transient, duck); });
    p_.on_focus_gained([this] { focus_gained(); });
}

AudioPlayerCore::~AudioPlayerCore() { tick_.cancel(); }

void AudioPlayerCore::setSource(const std::string& s)
{
    if (s == p_.source())
        return;
    p_.open(s);
    poll();
}

void AudioPlayerCore::setAutoPlay(bool on)
{
    auto_play_ = on;
    if (on && p_.status() == audio::Player::Loaded && p_.state() == audio::Player::Stopped)
        play();
}

void AudioPlayerCore::setNotifyInterval(int ms)
{
    ms = ms < 10 ? 10 : ms;
    if (ms == notify_ms_)
        return;
    notify_ms_ = ms;
    // The running tick was made with the old interval (review 2026-11-22c #5).
    if (tick_.active())
    {
        tick_.cancel();
        tick_ = dil::every(notify_ms_, [this] { poll(); });
    }
}

void AudioPlayerCore::play()
{
    p_.play();
    poll();
}

void AudioPlayerCore::pause()
{
    p_.pause();
    poll();
}

void AudioPlayerCore::stop()
{
    p_.stop();
    poll();
}

void AudioPlayerCore::seek(int ms)
{
    p_.seek_ms(ms);
    poll();
}

void AudioPlayerCore::poll()
{
    const int state  = (int)p_.state();
    const int status = (int)p_.status();
    const int dur    = (int)p_.duration_ms();
    const int pos    = (int)p_.position_ms();

    // The tick runs while something moves: playing, or loading.
    const bool live = state == audio::Player::Playing || status == audio::Player::Loading;
    if (live && !tick_.active())
        tick_ = dil::every(notify_ms_, [this] { poll(); });
    else if (!live)
        tick_.cancel();

    if (status != last_status_)
    {
        last_status_ = status;
        changed_status();
    }
    if (dur != last_dur_)
    {
        last_dur_ = dur;
        changed_duration(dur);
    }
    if (state != last_state_)
    {
        last_state_ = state;
        changed_state();
    }
    if (pos != last_pos_)
    {
        last_pos_ = pos;
        changed_position(pos);
    }
}

//-----------------------------------------------------------------------------
// MediaPlayer's numbers
//-----------------------------------------------------------------------------

int MediaPlayerObject::getMediaStatus() const
{
    switch (p_.status())
    {
    case audio::Player::NoMedia:    return NoMedia;
    case audio::Player::Loading:    return LoadingMedia;
    case audio::Player::Invalid:    return InvalidMedia;
    case audio::Player::EndOfMedia: return EndOfMedia;
    case audio::Player::Loaded:     break;
    }
    // Loaded: playing or paused reads as buffered.
    return p_.state() == audio::Player::Stopped ? LoadedMedia : BufferedMedia;
}

int MediaPlayerObject::getError() const
{
    const std::string e = p_.error();
    if (e.empty())
        return NoError;
    if (e.find("not a") != std::string::npos || e.find("not in this build") != std::string::npos ||
        e.find("encoding") != std::string::npos)
        return FormatError;
    return ResourceError;
}

//-----------------------------------------------------------------------------
// SoundEffect
//-----------------------------------------------------------------------------

SoundEffectObject::SoundEffectObject()
{
    clip_.on_status([this] {
        statusChanged();
        const bool loaded = getLoaded();
        if (loaded != was_loaded_)
        {
            was_loaded_ = loaded;
            loadedChanged();
        }
    });
    // From the clip, not from play(): a play() while it loads starts its voice
    // only once it has loaded, and that start and its end were never said
    // (review 2026-11-22c #3).
    clip_.on_started([this] {
        if (!was_playing_)
        {
            was_playing_ = true;
            playingChanged();
        }
    });
    clip_.on_stopped([this] {
        if (was_playing_)
        {
            was_playing_ = false;
            playingChanged();
        }
    });
}

SoundEffectObject::~SoundEffectObject() = default;

void SoundEffectObject::setSource(const std::string& s)
{
    if (s == clip_.source())
        return;
    clip_.load(s);
}

void SoundEffectObject::setVolume(double v)
{
    volume_ = v < 0 ? 0.0f : (v > 1 ? 1.0f : (float)v);
    clip_.set_gain(gain());
}

void SoundEffectObject::setMuted(bool m)
{
    muted_ = m;
    clip_.set_gain(gain());
}

void SoundEffectObject::play()
{
    const int loops = loops_ == Infinite || loops_ < 0 ? -1 : loops_;
    clip_.play(gain(), loops);   // on_started says playingChanged
}

//-----------------------------------------------------------------------------
// AudioRecorder
//-----------------------------------------------------------------------------
//
// Only with `AUDIO record` (DIL_AUDIO_RECORD): dil::audio::Recorder is in
// dil_audio_record.cpp, which an app without the word does not compile, and
// the preview's dil_runtime.dll exports everything here, so the definitions
// below would otherwise leave it with unresolved externals.

#if DIL_AUDIO_RECORD

AudioRecorderObject::AudioRecorderObject()
    : self_(std::make_shared<AudioRecorderObject*>(this))
{
}

AudioRecorderObject::~AudioRecorderObject()
{
    *self_ = nullptr;
    tick_.cancel();
}

void AudioRecorderObject::record()
{
    if (rec_.recording())
        return;
    std::string path = output_;
    // file:///C:/x on Windows, %20 for a space: the path the URL names.
    path = local_path_of(path);
    const bool absolute = !path.empty() && (path[0] == '/' || path[0] == '\\' || (path.size() > 1 && path[1] == ':'));
    if (!absolute)
        path = platform::files_dir() + "/" + path;
    error_.clear();
    audio::StreamOptions o;
    o.sample_rate = rate_;
    o.channels    = channels_;
    std::shared_ptr<AudioRecorderObject*> self = self_;
    rec_.start(path, o, [self, path](bool ok, const std::string& e) {
        AudioRecorderObject* r = *self;
        if (!r)
            return;
        if (!ok)
        {
            r->error_ = e;
            r->errorOccurred(e);
            return;
        }
        r->actual_   = path;
        r->last_dur_ = -1;
        r->tick_     = dil::every(50, [self] {
            AudioRecorderObject* rr = *self;
            if (!rr)
                return;
            rr->level_ = rr->rec_.take_peak();
            const int d = rr->getDuration();
            if (d != rr->last_dur_)
            {
                rr->last_dur_ = d;
                rr->durationChanged(d);
            }
        });
        r->recorderStateChanged();
    });
}

void AudioRecorderObject::stop()
{
    // Always through to the Recorder: a start still waiting on the microphone
    // permission is not recording yet, and only Recorder::stop() drops it --
    // returning early let the recording begin after a Stop (review 2026-11-22c #2).
    const bool was = rec_.recording();
    rec_.stop();
    tick_.cancel();
    level_ = 0;
    if (!was)
        return;
    // The writer flushed its last frames as it stopped: the final length.
    const int d = getDuration();
    if (d != last_dur_)
    {
        last_dur_ = d;
        durationChanged(d);
    }
    recorderStateChanged();
}

#endif // DIL_AUDIO_RECORD

} // namespace dil
