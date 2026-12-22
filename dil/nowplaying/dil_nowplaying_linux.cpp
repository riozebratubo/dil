// dil::nowplaying on Linux: MPRIS (org.mpris.MediaPlayer2.*) over the session
// bus, through dil::dbus (see dil_nowplaying.h). Written without a Linux
// machine to run it on here.
//
// A connection of this module's own, on its own thread: dil::dbus is one
// thread's, and the reading thread blocks on poll(). Every player on the bus
// is read (Properties.GetAll of org.mpris.MediaPlayer2.Player); the current
// one is the first that is Playing, else the first with a title -- a desktop's
// own media widget picks the same way. PropertiesChanged on
// /org/mpris/MediaPlayer2 and NameOwnerChanged (a player coming or going) wake
// the thread; the re-read beneath covers players that announce nothing.
//
// MPRIS reports no capability set beyond CanPlay/CanPause/CanGoNext/
// CanGoPrevious/CanSeek, which is what Controls carries; stop, shuffle and
// repeat follow CanControl. A cover is read only from mpris:artUrl's
// file:// pictures (a browser's https:// one is left: no network here).

#include "dil/nowplaying/dil_nowplaying_backend.h"
#include "dil/runtime/dil_local_path.h"

#include "dil/support/dil_dbus.h"

#include <fcntl.h>
#include <poll.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>

namespace dil {
namespace nowplaying {
namespace detail {

namespace {

const char* const kPrefix  = "org.mpris.MediaPlayer2.";
const char* const kPath    = "/org/mpris/MediaPlayer2";
const char* const kPlayer  = "org.mpris.MediaPlayer2.Player";
const size_t      kMaxArt  = 4u * 1024u * 1024u;
const int         kSendWaitMs = 500;   // send()'s wait for the player's answer

std::thread       g_thread;
std::atomic<bool> g_stop{ false };
int               g_pipe[2] = { -1, -1 };   // writing a byte wakes the thread

struct Request
{
    Command                 cmd;
    bool                    done = false;
    bool                    ok   = false;
};
std::mutex                  g_req_m;
std::condition_variable     g_req_cv;
std::deque<std::shared_ptr<Request>> g_requests;   // shared: send() may stop waiting first
std::string                 g_current_name;   // the thread's: the player last read as current

void wake_thread()
{
    if (g_pipe[1] >= 0)
    {
        const char b = 1;
        ssize_t    n = ::write(g_pipe[1], &b, 1);
        (void)n;
    }
}

std::string join(const dbus::Value* v)
{
    if (!v)
        return std::string();
    const dbus::Value& a = v->unwrap();
    if (a.type == 's')
        return a.s;
    std::string out;
    for (const dbus::Value& x : a.items)
    {
        if (!out.empty())
            out += ", ";
        out += x.unwrap().str();
    }
    return out;
}

bool read_art(const std::string& url, std::vector<uint8_t>& bytes, std::string& mime)
{
    if (url.compare(0, 7, "file://") != 0)
        return false;
    std::string path;
    // Percent-decoded: a path with a space in it is file:///a%20b.png.
    path += dil::percent_decoded(url, 7);   // checked escapes (review 2026-11-08)
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f)
        return false;
    bytes.clear();
    unsigned char buf[65536];
    size_t        n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0 && bytes.size() <= kMaxArt)
        bytes.insert(bytes.end(), buf, buf + n);
    std::fclose(f);
    if (bytes.empty() || bytes.size() > kMaxArt)
    {
        bytes.clear();
        return false;
    }
    const bool png = bytes.size() > 4 && bytes[0] == 0x89 && bytes[1] == 'P';
    mime           = png ? "image/png" : "image/jpeg";
    return true;
}

// Every player's properties.
struct Player
{
    std::string name;
    dbus::Value props;   // a{sv}
};

std::vector<Player> read_players(dbus::Connection& c)
{
    std::vector<Player> out;
    dbus::Message       reply;
    std::string         err;
    if (!c.call(dbus::Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                           "ListNames"),
                reply, err, 2000) ||
        reply.is_error() || reply.body.empty())
        return out;
    for (const dbus::Value& n : reply.body[0].items)
    {
        const std::string name = n.str();
        if (name.compare(0, std::strlen(kPrefix), kPrefix) != 0)
            continue;
        dbus::Message r;
        if (!c.call(dbus::Message::method_call(name, kPath, "org.freedesktop.DBus.Properties", "GetAll",
                                               { dbus::Value::String(kPlayer) }),
                    r, err, 2000) ||
            r.is_error() || r.body.empty())
            continue;
        out.push_back(Player{ name, r.body[0] });
    }
    return out;
}

Snapshot read(dbus::Connection& c)
{
    Snapshot                  s;
    const std::vector<Player> players = read_players(c);
    s.sessions                        = (int)players.size();
    const Player*             cur     = nullptr;
    for (const Player& p : players)
    {
        const dbus::Value* st = p.props.dict_find("PlaybackStatus");
        if (st && st->str() == "Playing")
        {
            cur = &p;
            break;
        }
    }
    if (!cur)
        for (const Player& p : players)
        {
            const dbus::Value* md = p.props.dict_find("Metadata");
            if (md && md->unwrap().dict_find("xesam:title"))
            {
                cur = &p;
                break;
            }
        }
    if (!cur && !players.empty())
        cur = &players[0];
    g_current_name = cur ? cur->name : std::string();
    if (!cur)
        return s;

    const dbus::Value& p = cur->props;
    s.valid              = true;
    s.app_id             = cur->name.substr(std::strlen(kPrefix));
    if (const dbus::Value* st = p.dict_find("PlaybackStatus"))
    {
        const std::string v = st->str();
        s.status            = v == "Playing" ? "playing" : v == "Paused" ? "paused" : v == "Stopped" ? "stopped" : "";
    }
    if (const dbus::Value* v = p.dict_find("Shuffle"))
        s.shuffle = v->boolean() ? 1 : 0;
    if (const dbus::Value* v = p.dict_find("LoopStatus"))
    {
        const std::string l = v->str();
        s.repeat            = l == "None" ? "none" : l == "Track" ? "track" : l == "Playlist" ? "list" : "";
    }
    if (const dbus::Value* v = p.dict_find("Rate"))
        s.rate = v->real(-1);
    s.controls_known      = true;
    const bool control    = p.dict_find("CanControl") ? p.dict_find("CanControl")->boolean() : true;
    s.controls.play       = p.dict_find("CanPlay") && p.dict_find("CanPlay")->boolean();
    s.controls.pause      = p.dict_find("CanPause") && p.dict_find("CanPause")->boolean();
    s.controls.play_pause = s.controls.play || s.controls.pause;
    s.controls.next       = p.dict_find("CanGoNext") && p.dict_find("CanGoNext")->boolean();
    s.controls.previous   = p.dict_find("CanGoPrevious") && p.dict_find("CanGoPrevious")->boolean();
    s.controls.seek       = p.dict_find("CanSeek") && p.dict_find("CanSeek")->boolean();
    s.controls.stop       = control;
    s.controls.shuffle    = control && p.dict_find("Shuffle");
    s.controls.repeat     = control && p.dict_find("LoopStatus");

    std::string art;
    if (const dbus::Value* md = p.dict_find("Metadata"))
    {
        const dbus::Value& m = md->unwrap();
        s.title              = join(m.dict_find("xesam:title"));
        s.artist             = join(m.dict_find("xesam:artist"));
        s.album              = join(m.dict_find("xesam:album"));
        s.album_artist       = join(m.dict_find("xesam:albumArtist"));
        s.genres             = join(m.dict_find("xesam:genre"));
        if (const dbus::Value* t = m.dict_find("xesam:trackNumber"))
            if (t->sint() > 0)
                s.track_number = (int)t->sint();
        if (const dbus::Value* l = m.dict_find("mpris:length"))
            if (l->sint() > 0)
                s.duration = (double)l->sint() / 1e6;
        if (const dbus::Value* a = m.dict_find("mpris:artUrl"))
            art = a->str();
    }
    // Position is not in GetAll's answer for every player (it is not meant to
    // be cached): asked for on its own.
    dbus::Message r;
    std::string   err;
    if (c.call(dbus::Message::method_call(cur->name, kPath, "org.freedesktop.DBus.Properties", "Get",
                                          { dbus::Value::String(kPlayer), dbus::Value::String("Position") }),
               r, err, 1000) &&
        !r.is_error() && !r.body.empty())
    {
        const double pos = (double)r.body[0].unwrap().sint(-1) / 1e6;
        if (pos >= 0)
            s.position = s.duration > 0 && pos > s.duration ? s.duration : pos;
    }
    s.position_at = std::chrono::steady_clock::now();
    s.advancing   = s.status == "playing";

    if (options().artwork)
    {
        const Snapshot was = last();
        if (same_track(was, s) && !was.artwork.empty())
        {
            s.artwork      = was.artwork;
            s.artwork_mime = was.artwork_mime;
        }
        else if (!art.empty())
            read_art(art, s.artwork, s.artwork_mime);
    }
    return s;
}

const char* member_of(Command c)
{
    switch (c)
    {
    case Command::Play:      return "Play";
    case Command::Pause:     return "Pause";
    case Command::PlayPause: return "PlayPause";
    case Command::Stop:      return "Stop";
    case Command::Next:      return "Next";
    case Command::Previous:  return "Previous";
    }
    return "PlayPause";
}

void serve_requests(dbus::Connection& c)
{
    for (;;)
    {
        std::shared_ptr<Request> q;
        {
            std::lock_guard<std::mutex> lock(g_req_m);
            if (g_requests.empty())
                return;
            q = g_requests.front();
            g_requests.pop_front();
        }
        bool ok = false;
        if (!g_current_name.empty())
        {
            dbus::Message r;
            std::string   err;
            ok = c.call(dbus::Message::method_call(g_current_name, kPath, kPlayer, member_of(q->cmd)), r, err, 2000) &&
                 !r.is_error();
        }
        std::lock_guard<std::mutex> lock(g_req_m);
        q->ok   = ok;
        q->done = true;
        g_req_cv.notify_all();
    }
}

// The thread has ended (no session bus, or it went away): set under
// g_req_m, so a send() either sees it or queues before fail_requests() runs.
bool g_ended = false;

void fail_requests()
{
    std::lock_guard<std::mutex> lock(g_req_m);
    g_ended = true;
    for (const std::shared_ptr<Request>& q : g_requests)
        q->done = true;
    g_requests.clear();
    g_req_cv.notify_all();
}

void run()
{
    dbus::Connection c;
    std::string      err;
    if (!c.connect_session(err))
    {
        fail_requests();
        return;
    }
    bool dirty = true;
    c.add_match(std::string("type='signal',interface='org.freedesktop.DBus.Properties',member='PropertiesChanged',path='") +
                    kPath + "'",
                [&](const dbus::Message&) { dirty = true; });
    c.add_match("type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',member='NameOwnerChanged'",
                [&](const dbus::Message& m) {
                    if (!m.body.empty() && m.body[0].str().compare(0, std::strlen(kPrefix), kPrefix) == 0)
                        dirty = true;
                });
    auto next = std::chrono::steady_clock::now();
    while (!g_stop.load())
    {
        serve_requests(c);
        if (dirty || std::chrono::steady_clock::now() >= next)
        {
            dirty = false;
            publish(read(c));
            next = std::chrono::steady_clock::now() + std::chrono::milliseconds(options().resync_ms);
            // A burst of PropertiesChanged (a track change sends several) is
            // one read: what came in while reading is let settle a moment.
            c.dispatch();
            dirty = false;
        }
        pollfd fds[2] = { { c.fd(), POLLIN, 0 }, { g_pipe[0], POLLIN, 0 } };
        const long left =
            (long)std::chrono::duration_cast<std::chrono::milliseconds>(next - std::chrono::steady_clock::now()).count();
        ::poll(fds, 2, left > 0 ? (int)left : 0);
        if (fds[1].revents & POLLIN)
        {
            char buf[64];
            ssize_t n = ::read(g_pipe[0], buf, sizeof buf);
            (void)n;
            dirty = true;   // options changed, or a request is waiting
        }
        if (!c.dispatch())
            break;
    }
    fail_requests();
}

} // namespace

bool backend_available()
{
    dbus::Connection c;
    std::string      err;
    return c.connect_session(err);
}

static bool thread_ended()
{
    std::lock_guard<std::mutex> lock(g_req_m);
    return g_ended;
}

bool backend_start()
{
    if (g_thread.joinable())
    {
        if (!thread_ended())
            return true;
        backend_stop();   // it died (the bus went away): a fresh one below
    }
    {
        std::lock_guard<std::mutex> lock(g_req_m);
        g_ended = false;
    }
    if (::pipe(g_pipe) != 0)
        return false;
    ::fcntl(g_pipe[0], F_SETFL, O_NONBLOCK);
    ::fcntl(g_pipe[1], F_SETFL, O_NONBLOCK);
    ::fcntl(g_pipe[0], F_SETFD, FD_CLOEXEC);
    ::fcntl(g_pipe[1], F_SETFD, FD_CLOEXEC);
    g_stop   = false;
    g_thread = std::thread(&run);
    return true;
}

void backend_stop()
{
    g_stop = true;
    wake_thread();
    if (g_thread.joinable())
        g_thread.join();
    for (int& fd : g_pipe)
        if (fd >= 0)
        {
            ::close(fd);
            fd = -1;
        }
}

// start() again or set_options() while running: a thread that has died since
// is started afresh rather than taken for a live one.
void backend_wake()
{
    if (g_thread.joinable() && thread_ended())
        backend_start();
    else
        wake_thread();
}

bool backend_send(Command c)
{
    if (!g_thread.joinable())
        return false;
    auto q = std::make_shared<Request>();
    q->cmd = c;
    {
        std::lock_guard<std::mutex> lock(g_req_m);
        if (g_ended)
            return false;   // nobody is there to send it
        g_requests.push_back(q);
    }
    wake_thread();
    // The caller is the frame thread: a player slow to answer must not hold
    // it. Not answered in time, the command is the thread's to finish (it
    // keeps the request alive) and counts as sent -- the player has it, and
    // a false would have the caller send it again another way.
    std::unique_lock<std::mutex> lock(g_req_m);
    if (!g_req_cv.wait_for(lock, std::chrono::milliseconds(kSendWaitMs), [&] { return q->done; }))
        return true;
    return q->ok;
}

} // namespace detail
} // namespace nowplaying
} // namespace dil
