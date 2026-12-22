// Audio, MediaPlayer and SoundEffect -- audio_element.dil
// driven headless through dil::test::Screen<T>, with the mixer offline: each
// frame of the test renders 1024 frames of audio, so what the elements report
// is checked against sound that was actually pulled, and nothing is heard.
//
//   .\tests\media-audio\audio-element-test.ps1

#include "audio_element.dil.h"
#include "theme.dil.h"

#include "dil/audio/dil_audio.h"
#include "dil/runtime/dil_wav.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <chrono>
#include <cmath>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

using dil::test::Screen;
namespace audio = dil::audio;

namespace {

std::string g_dir;

std::string tone(const char* name, int rate, int ch, double seconds)
{
    const int n = (int)(rate * seconds);
    std::vector<int16_t> s((size_t)n * ch);
    for (int i = 0; i < n; ++i)
        for (int c = 0; c < ch; ++c)
            s[(size_t)i * ch + c] = (int16_t)(8000 * std::sin(2 * 3.14159265 * 440.0 * i / rate));
    const std::string path = g_dir + "/" + name;
    dil::write_wav_file(path, s.data(), (size_t)n, ch, rate, dil::WavSampleFormat::PCM16);
    return path;
}

// One test frame: the decoder threads get a moment, the mixer renders 1024
// frames (about 21 ms at 48 kHz), and the screen takes a frame.
void step(Screen<ui::AudioElement>& s)
{
    std::this_thread::sleep_for(std::chrono::milliseconds(2));
    std::vector<float> buf(1024 * 2);
    audio::mixer::render_offline(buf.data(), 1024);
    s.frame();
}

bool settle(Screen<ui::AudioElement>& s, const std::function<bool()>& done, int max_steps = 600)
{
    for (int i = 0; i < max_steps; ++i)
    {
        step(s);
        if (done())
            return true;
    }
    return done();
}

} // namespace

DIL_TEST(AudioElement, plays_reports_and_finishes_once)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    const std::string half = tone("half.wav", 48000, 1, 0.5);

    s->fn_load(dil::Ctx{}, half);
    VERIFY(settle(s, [&] { return s->fn_status() == s->fn_loadedConst(); }));
    COMPARE(s->fn_duration(), 500);
    VERIFY(!s->fn_playing());

    s->fn_play(dil::Ctx{});
    s.frames(1);
    VERIFY(s->fn_playing());
    COMPARE(s->playingChanges(), 1);
    VERIFY(s->lastPlaying());

    // Half a second is 24 steps of 1024 frames; position moves as it plays.
    for (int i = 0; i < 10; ++i)
        step(s);
    VERIFY2(s->fn_position() >= 150 && s->fn_position() <= 260, std::to_string(s->fn_position()));
    VERIFY(s->positionEvents() > 0);

    VERIFY(settle(s, [&] { return s->finishes() > 0; }));
    for (int i = 0; i < 20; ++i)
        step(s);
    COMPARE(s->finishes(), 1);
    VERIFY(!s->fn_playing());
    COMPARE(s->fn_position(), 0);
    COMPARE(s->playingChanges(), 2);
    VERIFY(!s->lastPlaying());
}

DIL_TEST(AudioElement, pause_seek_and_loops)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    const std::string one = tone("one.wav", 44100, 2, 1.0);
    s->fn_load(dil::Ctx{}, one);
    VERIFY(settle(s, [&] { return s->fn_duration() == 1000; }));

    s->fn_play(dil::Ctx{});
    for (int i = 0; i < 5; ++i)
        step(s);
    s->fn_pause(dil::Ctx{});
    step(s);
    const int held = s->fn_position();
    for (int i = 0; i < 10; ++i)
        step(s);
    COMPARE(s->fn_position(), held);
    VERIFY(!s->fn_playing());

    s->fn_seek(dil::Ctx{}, 900);
    step(s);
    COMPARE(s->fn_position(), 900);

    // Three times through from 900 ms: 100 ms, then two full seconds.
    s->fn_setLoops(dil::Ctx{}, 3);
    s->fn_play(dil::Ctx{});
    int steps = 0;
    VERIFY(settle(s, [&] { ++steps; return s->finishes() > 0; }));
    // 2.1 s of audio at 1024 frames a step is ~98 steps.
    VERIFY2(steps > 85 && steps < 115, std::to_string(steps));
}

DIL_TEST(AudioElement, two_at_once_and_a_missing_file)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_load(dil::Ctx{}, tone("x.wav", 48000, 1, 0.3));
    s->fn_loadB(dil::Ctx{}, tone("y.wav", 22050, 2, 0.3));
    VERIFY(settle(s, [&] { return s->fn_duration() == 300; }));
    s->fn_play(dil::Ctx{});
    s->fn_playB(dil::Ctx{});
    step(s);
    VERIFY(s->fn_playing() && s->fn_bPlaying());
    VERIFY(settle(s, [&] { return !s->fn_playing() && !s->fn_bPlaying(); }));
    COMPARE(s->finishes(), 1);

    s->fn_load(dil::Ctx{}, g_dir + "/nothing.wav");
    s->fn_play(dil::Ctx{});
    VERIFY(settle(s, [&] { return !s->errors().empty(); }));
    VERIFY(!s->fn_playing());
}

DIL_TEST(AudioElement, media_player_uses_player_numbers)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_mpLoad(dil::Ctx{}, tone("q.wav", 48000, 2, 0.4));
    VERIFY(settle(s, [&] { return s->mpStatus() == 2; }));   // LoadedMedia
    s->fn_mpPlay(dil::Ctx{});
    step(s);
    COMPARE(s->fn_mpState(), s->fn_mpPlayingConst());
    COMPARE(s->mpStatus(), 5);                                // BufferedMedia while playing
    s->fn_mpSetPosition(dil::Ctx{}, 200);
    step(s);
    VERIFY(s->fn_mpPosition() >= 200);
    VERIFY(settle(s, [&] { return s->fn_mpState() == 0; }));
    VERIFY(s->mpStates() >= 2);
    // Played through: EndOfMedia, as the player says it (review 2026-11-22c
    // #1) -- a playlist's `mediaStatus == EndOfMedia` is how it moves on.
    COMPARE(s->mpStatus(), 6);
    VERIFY(s->fn_mpHasAudio());
    s->fn_mpStop(dil::Ctx{});
    step(s);
    COMPARE(s->mpStatus(), 2);                                // LoadedMedia again

    s->fn_mpLoad(dil::Ctx{}, g_dir + "/q.txt");
    s->fn_mpPlay(dil::Ctx{});
    VERIFY(settle(s, [&] { return s->mpErrors() > 0; }));
    COMPARE(s->mpErrorCode(), 1);                             // ResourceError: no such file
}

DIL_TEST(AudioElement, sound_effect_overlaps)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_fxLoad(dil::Ctx{}, tone("fx.wav", 48000, 1, 0.1));
    VERIFY(settle(s, [&] { return s->fn_fxLoaded(); }));
    COMPARE(s->effectLoads(), 1);
    s->fn_fxPlay(dil::Ctx{});
    s->fn_fxPlay(dil::Ctx{});
    step(s);
    VERIFY(s->fn_fxPlaying());
    COMPARE(s->effectChanges(), 1);
    VERIFY(settle(s, [&] { return !s->fn_fxPlaying(); }));
    COMPARE(s->effectChanges(), 2);
}

// Review 2026-11-22c #3: a play() while the sound still loads plays once it
// has, and its start and end are both said.
DIL_TEST(AudioElement, sound_effect_played_while_loading_says_so)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_fxLoad(dil::Ctx{}, tone("fx2.wav", 48000, 1, 0.1));
    s->fn_fxPlay(dil::Ctx{});
    VERIFY(!s->fn_fxLoaded());   // the play() above came while it loaded
    VERIFY(settle(s, [&] { return s->fn_fxPlaying(); }));
    COMPARE(s->effectChanges(), 1);
    VERIFY(settle(s, [&] { return !s->fn_fxPlaying(); }));
    COMPARE(s->effectChanges(), 2);
}

// Review 2026-11-22c #1: Audio.status is EndOfMedia once played through, and
// a play() takes it off again.
DIL_TEST(AudioElement, audio_status_end_of_media)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_load(dil::Ctx{}, tone("end.wav", 48000, 2, 0.2));
    VERIFY(settle(s, [&] { return s->fn_status() == s->fn_loadedConst(); }));
    s->fn_play(dil::Ctx{});
    step(s);
    VERIFY(s->fn_status() != s->fn_endConst());
    VERIFY(settle(s, [&] { return !s->fn_playing(); }));
    COMPARE(s->fn_status(), s->fn_endConst());
    s->fn_play(dil::Ctx{});
    step(s);
    COMPARE(s->fn_status(), s->fn_loadedConst());
    VERIFY(s->fn_playing());
    s->fn_stop(dil::Ctx{});
}

// Review 2026-11-22c #5: notifyInterval written while it plays takes at once.
// The offline mixer's frames are ~21 ms of sound but only a few ms of wall
// time, and the tick is a wall-clock timer: so the check is on events per
// wall time, slow interval against fast.
DIL_TEST(AudioElement, notify_interval_changes_while_playing)
{
    audio::mixer::use_offline(48000, 2);
    Screen<ui::AudioElement> s;
    s.frames(2);
    s->fn_load(dil::Ctx{}, tone("long.wav", 48000, 2, 30.0));
    VERIFY(settle(s, [&] { return s->fn_status() == s->fn_loadedConst(); }));
    s->fn_setNotify(dil::Ctx{}, 2000);
    s->fn_play(dil::Ctx{});
    step(s);
    const auto count_for = [&](int ms) {
        const int before = s->fn_events();
        const auto until = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
        while (std::chrono::steady_clock::now() < until)
            step(s);
        return s->fn_events() - before;
    };
    const int slow = count_for(600);   // 2 s interval: none in 0.6 s, but the play() itself
    s->fn_setNotify(dil::Ctx{}, 20);
    const int fast = count_for(600);
    VERIFY(slow <= 1);
    VERIFY(fast >= 10);
    s->fn_stop(dil::Ctx{});
}

int main(int argc, char** argv)
{
    g_dir = "build/dil-audio-element/sounds";
    std::filesystem::create_directories(g_dir);
    g_dir = std::filesystem::absolute(g_dir).generic_string();
    return dil::test::run(argc, argv);
}
