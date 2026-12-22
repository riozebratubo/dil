// dil::nowplaying -- what the system says is playing: the media session the
// taskbar's media flyout, the lock screen or the menu bar's Now Playing shows,
// whichever program owns it -- a music player, a browser tab, a video app.
//
//     dil::nowplaying::Options o;
//     o.artwork = true;                                    // the cover too
//     dil::nowplaying::start(o, [](const dil::nowplaying::Snapshot& s) {
//         label = s.valid ? s.title + " - " + s.artist : "";
//     });
//     dil::nowplaying::send(dil::nowplaying::Command::Next);
//
// on_change runs on the frame thread whenever anything moved but the position
// going on by itself (a new track, play to pause, a cover that arrived, a
// seek); the position moves on its own while playing, so a caller that shows
// it reads live_position() of the latest snapshot when it draws. A field the system does not report is empty, or -1: `empty` asks
// "does this machine know?", and nothing unknown reads as a refusal.
//
//   Windows  the Global System Media Transport Controls (WinRT, through its
//            ABI: no C++/WinRT, no exceptions), event-driven with a slow re-read
//            beneath; every session counted. Windows 10 1809 and later.
//   Linux    MPRIS over the session bus (dil::dbus): the first player that is
//            playing, else the first that has a track; PropertiesChanged wakes
//            it, a re-read beneath. Artwork from mpris:artUrl's file:// pictures.
//   macOS    MediaRemote (dlopen'd), polled: no capability set, one aggregated
//            session. Written without a Mac to try it on; macOS 15.4 and later
//            refuse it to programs Apple has not entitled, and report nothing.
//   Android, iOS: available() is false.
//
// One watcher per process. start/stop/set_options/send from the frame thread.
//
// Opt-in: dil_app(... NOW_PLAYING).
#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace dil {
namespace nowplaying {

// What the session says it will accept (Windows only: see controls_known).
struct Controls
{
    bool play       = false;
    bool pause      = false;
    bool play_pause = false;
    bool stop       = false;
    bool next       = false;
    bool previous   = false;
    bool seek       = false;
    bool shuffle    = false;
    bool repeat     = false;
};

struct Snapshot
{
    // False: nothing holds a media session at all.
    bool valid = false;

    std::string status;        // playing | paused | stopped | changing; "" unknown
    std::string title;
    std::string artist;
    std::string album;
    std::string album_artist;
    std::string subtitle;
    std::string genres;        // comma-joined
    std::string app_id;        // the owning program (an AUMID, a bus name, a bundle id)
    std::string type;          // music | video | image; "" unknown
    int         track_number = -1;
    int         track_count  = -1;

    int         shuffle = -1;  // 1, 0, -1 unknown
    std::string repeat;        // none | track | list; "" unknown
    double      rate = -1;     // 1, 1.5...; -1 unknown

    // Seconds; -1 unreported. `position` was true at `position_at` (the steady
    // clock) and moves on from there while `advancing`.
    double                                position = -1;
    double                                duration = -1;
    std::chrono::steady_clock::time_point position_at{};
    bool                                  advancing = false;

    // False leaves `controls` meaning nothing: a system that cannot say must
    // not be read as one that refuses.
    bool     controls_known = false;
    Controls controls;

    // The cover, as the player handed it over (PNG or JPEG): empty when there
    // is none, it was not asked for (Options::artwork), or it could not be read.
    std::vector<uint8_t> artwork;
    std::string          artwork_mime;

    // Sessions held at all, the current one included; -1 when it cannot count.
    int sessions = -1;
};

struct Options
{
    bool artwork   = false;   // read the cover (an extra round trip per track)
    int  resync_ms = 2000;    // the re-read beneath the events (macOS: the poll), 500 at least
};

// Whether this system has a media session to read at all.
bool available();

// Starts watching; on_change runs once soon with the first reading. False when
// it cannot (available() is false). Calling it again replaces the callback and
// the options.
bool start(const Options& options, std::function<void(const Snapshot&)> on_change);

void set_options(const Options& options);

// Stops watching; on_change runs no more.
void stop();

bool running();

// The last reading (valid = false before the first).
Snapshot current();

// The position now, carried on from the reading: -1 when unreported.
double live_position(const Snapshot& s);

enum class Command
{
    Play,
    Pause,
    PlayPause,
    Stop,
    Next,
    Previous,
};

// Asks the current session to do it. False when there is none, or it said no.
// A media key (which any player hears) is the other way to say the same.
// Waits half a second at most (Windows, Linux): a player that has not answered
// by then has the command, and it counts as sent (true) -- the caller's thread
// is never held by a player that is slow or hung.
bool send(Command c);

} // namespace nowplaying
} // namespace dil
