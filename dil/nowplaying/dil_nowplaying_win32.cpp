// dil::nowplaying on Windows: the Global System Media Transport Controls (see
// dil_nowplaying.h). From an app's Windows server's MediaWatcher, which
// used C++/WinRT; this is the same reading through WinRT's ABI headers, since
// DIL is built without exceptions and C++/WinRT throws.
//
// Event-driven: the manager's CurrentSessionChanged and SessionsChanged and the
// current session's MediaPropertiesChanged, PlaybackInfoChanged and
// TimelinePropertiesChanged only wake the reading thread, which reads again --
// a track change inside a playlist leaves the app and the playback status as
// they were, so nothing but an event (or the title, on the re-read beneath)
// says so. The events arrive on a thread pool, where a blocking fetch is a
// deadlock waiting for the right app to set it off; so they only set an event.
//
// The thread is in the multi-threaded apartment: the frame thread is an STA,
// and waiting on a WinRT async operation there is not allowed. An operation is
// waited on by polling its IAsyncInfo (5 s at most), which needs no handler.

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <roapi.h>
#include <shcore.h>
#include <winstring.h>
#include <wrl/client.h>
#include <wrl/wrappers/corewrappers.h>

#include <windows.foundation.h>
#include <windows.media.control.h>
#include <windows.storage.streams.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <memory>
#include <cstdio>
#include <mutex>
#include <thread>

#include "dil/nowplaying/dil_nowplaying_backend.h"

#pragma comment(lib, "runtimeobject.lib")
#pragma comment(lib, "shcore.lib")

namespace dil {
namespace nowplaying {
namespace detail {

namespace {

using Microsoft::WRL::ComPtr;
using Microsoft::WRL::Wrappers::HStringReference;
namespace mc = ABI::Windows::Media::Control;
namespace wf = ABI::Windows::Foundation;
namespace ss = ABI::Windows::Storage::Streams;

const uint32_t kMaxArtworkBytes = 4u * 1024u * 1024u;

std::string utf8(HSTRING h)
{
    UINT32         n = 0;
    const wchar_t* w = WindowsGetStringRawBuffer(h, &n);
    if (!w || n == 0)
        return std::string();
    const int   len = WideCharToMultiByte(CP_UTF8, 0, w, (int)n, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)len, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w, (int)n, &s[0], len, nullptr, nullptr);
    return s;
}

// An HSTRING property, read and freed.
template <class Obj, class Getter> std::string text_of(Obj* o, Getter g)
{
    HSTRING h = nullptr;
    if (FAILED((o->*g)(&h)))
        return std::string();
    std::string s = utf8(h);
    WindowsDeleteString(h);
    return s;
}

// Waits for an async operation (5 s at most) and takes its result.
template <class Op, class R> bool await(Op* op, R* result)
{
    if (!op)
        return false;
    ComPtr<wf::IAsyncInfo> info;
    if (FAILED(op->QueryInterface(IID_PPV_ARGS(&info))))
        return false;
    for (int i = 0; i < 1000; ++i)
    {
        AsyncStatus st = AsyncStatus::Started;
        if (FAILED(info->get_Status(&st)))
            return false;
        if (st == AsyncStatus::Completed)
            return SUCCEEDED(op->GetResults(result));
        if (st != AsyncStatus::Started)
            return false;
        Sleep(5);
    }
    info->Cancel();
    return false;
}

double seconds(const wf::TimeSpan& t)
{
    const double v = (double)t.Duration / 1e7;
    if (!(v >= 0) || v > 24.0 * 3600.0)
        return -1;
    return v;
}

const char* status_text(mc::GlobalSystemMediaTransportControlsSessionPlaybackStatus s)
{
    using S = mc::GlobalSystemMediaTransportControlsSessionPlaybackStatus;
    switch (s)
    {
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Playing:  return "playing";
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Paused:   return "paused";
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Stopped:  return "stopped";
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Changing: return "changing";
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Opened:   return "stopped";
    case S::GlobalSystemMediaTransportControlsSessionPlaybackStatus_Closed:   return "stopped";
    default:                                                                  return "";
    }
}

std::string type_text(__FIReference_1_Windows__CMedia__CMediaPlaybackType* r)
{
    if (!r)
        return std::string();
    ABI::Windows::Media::MediaPlaybackType t;
    if (FAILED(r->get_Value(&t)))
        return std::string();
    switch (t)
    {
    case ABI::Windows::Media::MediaPlaybackType_Music: return "music";
    case ABI::Windows::Media::MediaPlaybackType_Video: return "video";
    case ABI::Windows::Media::MediaPlaybackType_Image: return "image";
    default:                                           return std::string();
    }
}

// --- the events, which only wake the thread --------------------------------

HANDLE     g_wake = nullptr;   // auto-reset
std::mutex g_wake_m;           // held while it is signalled, and while it is closed

void wake()
{
    std::lock_guard<std::mutex> lock(g_wake_m);
    if (g_wake)
        SetEvent(g_wake);
}

#define DIL_NP_HANDLER(Name, Iface, Sender, Args)                                                   \
    class Name final : public Iface, public IAgileObject                                             \
    {                                                                                                \
    public:                                                                                          \
        ULONG STDMETHODCALLTYPE AddRef() override { return ++refs_; }                               \
        ULONG STDMETHODCALLTYPE Release() override                                                  \
        {                                                                                            \
            const ULONG left = --refs_;                                                              \
            if (left == 0)                                                                           \
                delete this;                                                                         \
            return left;                                                                             \
        }                                                                                            \
        HRESULT STDMETHODCALLTYPE QueryInterface(REFIID iid, void** out) override                   \
        {                                                                                            \
            if (!out)                                                                                \
                return E_POINTER;                                                                    \
            if (iid == __uuidof(IUnknown) || iid == __uuidof(Iface))                                 \
                *out = static_cast<Iface*>(this);                                                    \
            else if (iid == __uuidof(IAgileObject))                                                  \
                *out = static_cast<IAgileObject*>(this);                                             \
            else                                                                                     \
            {                                                                                        \
                *out = nullptr;                                                                      \
                return E_NOINTERFACE;                                                                \
            }                                                                                        \
            AddRef();                                                                                \
            return S_OK;                                                                             \
        }                                                                                            \
        HRESULT STDMETHODCALLTYPE Invoke(Sender*, Args*) override                                   \
        {                                                                                            \
            wake();                                                                                  \
            return S_OK;                                                                             \
        }                                                                                            \
                                                                                                     \
    private:                                                                                         \
        std::atomic<ULONG> refs_{ 1 };                                                               \
    };

DIL_NP_HANDLER(CurrentChanged,
               __FITypedEventHandler_2_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionManager_Windows__CMedia__CControl__CCurrentSessionChangedEventArgs,
               mc::IGlobalSystemMediaTransportControlsSessionManager, mc::ICurrentSessionChangedEventArgs)
DIL_NP_HANDLER(SessionsChanged,
               __FITypedEventHandler_2_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionManager_Windows__CMedia__CControl__CSessionsChangedEventArgs,
               mc::IGlobalSystemMediaTransportControlsSessionManager, mc::ISessionsChangedEventArgs)
DIL_NP_HANDLER(TimelineChanged,
               __FITypedEventHandler_2_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSession_Windows__CMedia__CControl__CTimelinePropertiesChangedEventArgs,
               mc::IGlobalSystemMediaTransportControlsSession, mc::ITimelinePropertiesChangedEventArgs)
DIL_NP_HANDLER(PlaybackChanged,
               __FITypedEventHandler_2_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSession_Windows__CMedia__CControl__CPlaybackInfoChangedEventArgs,
               mc::IGlobalSystemMediaTransportControlsSession, mc::IPlaybackInfoChangedEventArgs)
DIL_NP_HANDLER(PropertiesChanged,
               __FITypedEventHandler_2_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSession_Windows__CMedia__CControl__CMediaPropertiesChangedEventArgs,
               mc::IGlobalSystemMediaTransportControlsSession, mc::IMediaPropertiesChangedEventArgs)

#undef DIL_NP_HANDLER

// The current session's three subscriptions.
struct SessionEvents
{
    ComPtr<mc::IGlobalSystemMediaTransportControlsSession> session;
    EventRegistrationToken timeline{}, playback{}, properties{};

    void attach(mc::IGlobalSystemMediaTransportControlsSession* s)
    {
        detach();
        session = s;
        if (!s)
            return;
        auto* t = new TimelineChanged();
        auto* p = new PlaybackChanged();
        auto* m = new PropertiesChanged();
        s->add_TimelinePropertiesChanged(t, &timeline);
        s->add_PlaybackInfoChanged(p, &playback);
        s->add_MediaPropertiesChanged(m, &properties);
        t->Release();
        p->Release();
        m->Release();
    }

    void detach()
    {
        if (session)
        {
            session->remove_TimelinePropertiesChanged(timeline);
            session->remove_PlaybackInfoChanged(playback);
            session->remove_MediaPropertiesChanged(properties);
        }
        session.Reset();
    }
};

bool read_thumbnail(ss::IRandomAccessStreamReference* ref, std::vector<uint8_t>& bytes, std::string& mime)
{
    if (!ref)
        return false;
    ComPtr<__FIAsyncOperation_1_Windows__CStorage__CStreams__CIRandomAccessStreamWithContentType> op;
    ComPtr<ss::IRandomAccessStreamWithContentType>                                                 stream;
    if (FAILED(ref->OpenReadAsync(&op)) || !await(op.Get(), stream.GetAddressOf()) || !stream)
        return false;
    ComPtr<ss::IRandomAccessStream> ras;
    UINT64                          size = 0;
    if (FAILED(stream.As(&ras)) || FAILED(ras->get_Size(&size)) || size == 0 || size > kMaxArtworkBytes)
        return false;
    ComPtr<IStream> is;
    if (FAILED(CreateStreamOverRandomAccessStream(ras.Get(), IID_PPV_ARGS(&is))))
        return false;
    bytes.resize((size_t)size);
    ULONG got = 0, total = 0;
    while (total < (ULONG)size && SUCCEEDED(is->Read(bytes.data() + total, (ULONG)size - total, &got)) && got > 0)
        total += got;
    bytes.resize(total);
    if (bytes.empty())
        return false;
    ComPtr<ss::IContentTypeProvider> ctp;
    mime = SUCCEEDED(stream.As(&ctp)) ? text_of(ctp.Get(), &ss::IContentTypeProvider::get_ContentType) : std::string();
    if (mime.compare(0, 6, "image/") != 0)
        mime = "image/jpeg";
    return true;
}

Snapshot read(mc::IGlobalSystemMediaTransportControlsSessionManager* manager, SessionEvents& ev)
{
    Snapshot s;
    ComPtr<mc::IGlobalSystemMediaTransportControlsSession> session;
    manager->GetCurrentSession(&session);
    if (session.Get() != ev.session.Get())
        ev.attach(session.Get());

    ComPtr<__FIVectorView_1_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSession> all;
    unsigned                                                                                        n = 0;
    if (SUCCEEDED(manager->GetSessions(&all)) && all && SUCCEEDED(all->get_Size(&n)))
        s.sessions = (int)n;
    if (!session)
        return s;

    s.valid  = true;
    s.app_id = text_of(session.Get(), &mc::IGlobalSystemMediaTransportControlsSession::get_SourceAppUserModelId);

    double rate = 1.0;
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionPlaybackInfo> info;
    if (SUCCEEDED(session->GetPlaybackInfo(&info)) && info)
    {
        mc::GlobalSystemMediaTransportControlsSessionPlaybackStatus st;
        if (SUCCEEDED(info->get_PlaybackStatus(&st)))
            s.status = status_text(st);
        ComPtr<__FIReference_1_Windows__CMedia__CMediaPlaybackType> type;
        if (SUCCEEDED(info->get_PlaybackType(&type)))
            s.type = type_text(type.Get());
        ComPtr<__FIReference_1_boolean> shuffle;
        boolean                         b = false;
        if (SUCCEEDED(info->get_IsShuffleActive(&shuffle)) && shuffle && SUCCEEDED(shuffle->get_Value(&b)))
            s.shuffle = b ? 1 : 0;
        ComPtr<__FIReference_1_Windows__CMedia__CMediaPlaybackAutoRepeatMode> repeat;
        ABI::Windows::Media::MediaPlaybackAutoRepeatMode                     rm;
        if (SUCCEEDED(info->get_AutoRepeatMode(&repeat)) && repeat && SUCCEEDED(repeat->get_Value(&rm)))
            s.repeat = rm == ABI::Windows::Media::MediaPlaybackAutoRepeatMode_None    ? "none"
                       : rm == ABI::Windows::Media::MediaPlaybackAutoRepeatMode_Track ? "track"
                                                                                      : "list";
        ComPtr<__FIReference_1_double> r;
        double                         rv = 0;
        if (SUCCEEDED(info->get_PlaybackRate(&r)) && r && SUCCEEDED(r->get_Value(&rv)))
            s.rate = rate = rv;
        ComPtr<mc::IGlobalSystemMediaTransportControlsSessionPlaybackControls> c;
        if (SUCCEEDED(info->get_Controls(&c)) && c)
        {
            s.controls_known = true;
            boolean v        = false;
            s.controls.play       = SUCCEEDED(c->get_IsPlayEnabled(&v)) && v;
            s.controls.pause      = SUCCEEDED(c->get_IsPauseEnabled(&v)) && v;
            s.controls.play_pause = SUCCEEDED(c->get_IsPlayPauseToggleEnabled(&v)) && v;
            s.controls.stop       = SUCCEEDED(c->get_IsStopEnabled(&v)) && v;
            s.controls.next       = SUCCEEDED(c->get_IsNextEnabled(&v)) && v;
            s.controls.previous   = SUCCEEDED(c->get_IsPreviousEnabled(&v)) && v;
            s.controls.seek       = SUCCEEDED(c->get_IsPlaybackPositionEnabled(&v)) && v;
            s.controls.shuffle    = SUCCEEDED(c->get_IsShuffleEnabled(&v)) && v;
            s.controls.repeat     = SUCCEEDED(c->get_IsRepeatEnabled(&v)) && v;
        }
    }

    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionTimelineProperties> tl;
    if (SUCCEEDED(session->GetTimelineProperties(&tl)) && tl)
    {
        wf::TimeSpan start{}, end{}, pos{};
        wf::DateTime updated{};
        tl->get_StartTime(&start);
        tl->get_EndTime(&end);
        tl->get_Position(&pos);
        tl->get_LastUpdatedTime(&updated);
        const double st = seconds(start), en = seconds(end), p = seconds(pos);
        if (en > 0 && p >= 0)
        {
            const double base = st > 0 ? st : 0;
            s.duration        = en - base;
            s.position        = p - base;
            // The position is as of LastUpdatedTime: carried on to now while
            // playing, as the flyout does.
            if (updated.UniversalTime != 0 && s.status == "playing")
            {
                FILETIME ft;
                GetSystemTimePreciseAsFileTime(&ft);
                const int64_t now = ((int64_t)ft.dwHighDateTime << 32) | ft.dwLowDateTime;
                const double  age = (double)(now - updated.UniversalTime) / 1e7;
                if (age > 0 && age < 3600)
                    s.position += age * rate;
            }
            if (s.position < 0)
                s.position = 0;
            if (s.position > s.duration)
                s.position = s.duration;
        }
    }
    s.position_at = std::chrono::steady_clock::now();
    s.advancing   = s.status == "playing";

    // The metadata: the one call here that goes to the player's process.
    ComPtr<__FIAsyncOperation_1_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionMediaProperties> op;
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionMediaProperties> props;
    if (SUCCEEDED(session->TryGetMediaPropertiesAsync(&op)) && await(op.Get(), props.GetAddressOf()) && props)
    {
        using P        = mc::IGlobalSystemMediaTransportControlsSessionMediaProperties;
        s.title        = text_of(props.Get(), &P::get_Title);
        s.artist       = text_of(props.Get(), &P::get_Artist);
        s.album        = text_of(props.Get(), &P::get_AlbumTitle);
        s.album_artist = text_of(props.Get(), &P::get_AlbumArtist);
        s.subtitle     = text_of(props.Get(), &P::get_Subtitle);
        INT32 v = 0;
        if (SUCCEEDED(props->get_TrackNumber(&v)) && v > 0)
            s.track_number = v;
        if (SUCCEEDED(props->get_AlbumTrackCount(&v)) && v > 0)
            s.track_count = v;
        if (s.type.empty())
        {
            ComPtr<__FIReference_1_Windows__CMedia__CMediaPlaybackType> type;
            if (SUCCEEDED(props->get_PlaybackType(&type)))
                s.type = type_text(type.Get());
        }
        ComPtr<__FIVectorView_1_HSTRING> genres;
        unsigned                         gn = 0;
        if (SUCCEEDED(props->get_Genres(&genres)) && genres && SUCCEEDED(genres->get_Size(&gn)))
            for (unsigned i = 0; i < gn; ++i)
            {
                HSTRING h = nullptr;
                if (SUCCEEDED(genres->GetAt(i, &h)))
                {
                    if (!s.genres.empty())
                        s.genres += ", ";
                    s.genres += utf8(h);
                    WindowsDeleteString(h);
                }
            }
        if (options().artwork)
        {
            // A cover is a round trip and a few hundred KB: read once per track.
            const Snapshot was = last();
            if (same_track(was, s) && !was.artwork.empty())
            {
                s.artwork      = was.artwork;
                s.artwork_mime = was.artwork_mime;
            }
            else
            {
                ComPtr<ss::IRandomAccessStreamReference> thumb;
                if (SUCCEEDED(props->get_Thumbnail(&thumb)))
                    read_thumbnail(thumb.Get(), s.artwork, s.artwork_mime);
            }
        }
    }
    return s;
}

// --- the thread ----------------------------------------------------------------

std::thread g_thread;
HANDLE      g_stop = nullptr;   // manual-reset
std::mutex  g_cmd_m;
ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager> g_manager;   // under g_cmd_m

ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager> request_manager()
{
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManagerStatics> statics;
    if (FAILED(RoGetActivationFactory(
            HStringReference(RuntimeClass_Windows_Media_Control_GlobalSystemMediaTransportControlsSessionManager).Get(),
            IID_PPV_ARGS(&statics))))
        return nullptr;
    ComPtr<__FIAsyncOperation_1_Windows__CMedia__CControl__CGlobalSystemMediaTransportControlsSessionManager> op;
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager>                                              m;
    if (FAILED(statics->RequestAsync(&op)) || !await(op.Get(), m.GetAddressOf()))
        return nullptr;
    return m;
}

// Whether the class is there at all (Windows 10 1809 on): its factory alone,
// which answers at once -- not RequestAsync, which goes to another process and
// can take the whole 5 s.
bool class_available()
{
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManagerStatics> statics;
    return SUCCEEDED(RoGetActivationFactory(
        HStringReference(RuntimeClass_Windows_Media_Control_GlobalSystemMediaTransportControlsSessionManager).Get(),
        IID_PPV_ARGS(&statics)));
}

// How long the watcher waits before asking for the manager again, when the
// last request failed or timed out.
const DWORD kManagerRetryMs = 10000;

void run()
{
    if (FAILED(RoInitialize(RO_INIT_MULTITHREADED)))
        return;
    // A request that failed or timed out (a busy system at log-on) is asked
    // again until stop: once was all, and now-playing stayed empty for the
    // life of the process while backend_start() went on saying true
    // (review 2026-11-21 M3). With no class at all there is nothing to wait for.
    const bool here = class_available();
    for (bool stopped = !here; !stopped;)
    {
        ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager> manager = request_manager();
        if (!manager)
        {
            stopped = WaitForSingleObject(g_stop, kManagerRetryMs) == WAIT_OBJECT_0;
            continue;
        }
        stopped = true;   // the loop below ends only on stop
        {
            {
                std::lock_guard<std::mutex> lock(g_cmd_m);
                g_manager = manager;
            }
            EventRegistrationToken current{}, sessions{};
            auto*                  c  = new CurrentChanged();
            auto*                  sc = new SessionsChanged();
            manager->add_CurrentSessionChanged(c, &current);
            manager->add_SessionsChanged(sc, &sessions);
            c->Release();
            sc->Release();
            SessionEvents ev;
            for (;;)
            {
                publish(read(manager.Get(), ev));
                const HANDLE waits[] = { g_stop, g_wake };
                if (WaitForMultipleObjects(2, waits, FALSE, (DWORD)options().resync_ms) == WAIT_OBJECT_0)
                    break;
            }
            ev.detach();
            manager->remove_CurrentSessionChanged(current);
            manager->remove_SessionsChanged(sessions);
            std::lock_guard<std::mutex> lock(g_cmd_m);
            g_manager.Reset();
        }
    }
    RoUninitialize();
}

// The manager answers on any MTA thread; the frame thread is an STA. So
// commands go to one thread of their own in the MTA, made with the first and
// kept: a player that takes its time over one holds that thread, never the
// caller.
struct Job
{
    Command c;
    bool    probe = false;   // only asks whether the manager is there
    bool    done  = false;   // under g_jobs.m
    bool    ok    = false;
};

struct Jobs
{
    std::mutex                       m;
    std::condition_variable          cv;
    std::deque<std::shared_ptr<Job>> queue;
    bool                             started = false;
};

// Never destroyed: the thread waits on it until the process ends.
Jobs& g_jobs = *new Jobs();

// send()'s wait for the player's answer.
const int kSendWaitMs = 500;
// backend_available()'s for the command thread to look at the factory.
const int kProbeWaitMs = 1000;

bool run_command(mc::IGlobalSystemMediaTransportControlsSessionManager* m, Command c)
{
    ComPtr<mc::IGlobalSystemMediaTransportControlsSession> s;
    if (FAILED(m->GetCurrentSession(&s)) || !s)
        return false;
    ComPtr<__FIAsyncOperation_1_boolean> op;
    HRESULT                              hr = E_FAIL;
    switch (c)
    {
    case Command::Play:      hr = s->TryPlayAsync(&op); break;
    case Command::Pause:     hr = s->TryPauseAsync(&op); break;
    case Command::PlayPause: hr = s->TryTogglePlayPauseAsync(&op); break;
    case Command::Stop:      hr = s->TryStopAsync(&op); break;
    case Command::Next:      hr = s->TrySkipNextAsync(&op); break;
    case Command::Previous:  hr = s->TrySkipPreviousAsync(&op); break;
    }
    boolean done = false;
    return SUCCEEDED(hr) && await(op.Get(), &done) && done;
}

void command_thread()
{
    const bool ro = SUCCEEDED(RoInitialize(RO_INIT_MULTITHREADED));
    ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager> own;   // when the watcher has none
    for (;;)
    {
        std::shared_ptr<Job> job;
        {
            std::unique_lock<std::mutex> lock(g_jobs.m);
            g_jobs.cv.wait(lock, [] { return !g_jobs.queue.empty(); });
            job = g_jobs.queue.front();
            g_jobs.queue.pop_front();
        }
        bool ok = false;
        if (ro && job->probe)
            ok = class_available();   // the factory only: answers at once (M4)
        else if (ro)
        {
            ComPtr<mc::IGlobalSystemMediaTransportControlsSessionManager> m;
            {
                std::lock_guard<std::mutex> lock(g_cmd_m);
                m = g_manager;
            }
            if (!m)
            {
                if (!own)
                    own = request_manager();
                m = own;
            }
            if (m)
                ok = run_command(m.Get(), job->c);
        }
        std::lock_guard<std::mutex> lock(g_jobs.m);
        job->ok   = ok;
        job->done = true;
        g_jobs.cv.notify_all();
    }
}

// Hands `job` to the command thread and waits up to `wait_ms` (< 0: until it
// is done). True when it finished in time; `job` stays the thread's otherwise.
bool submit(const std::shared_ptr<Job>& job, int wait_ms)
{
    std::unique_lock<std::mutex> lock(g_jobs.m);
    if (!g_jobs.started)
    {
        g_jobs.started = true;
        std::thread(&command_thread).detach();
    }
    g_jobs.queue.push_back(job);
    g_jobs.cv.notify_all();
    if (wait_ms < 0)
    {
        g_jobs.cv.wait(lock, [&] { return job->done; });
        return true;
    }
    return g_jobs.cv.wait_for(lock, std::chrono::milliseconds(wait_ms), [&] { return job->done; });
}

} // namespace

bool backend_available()
{
    // Windows 10 1809 brought the class; asking for its factory says whether
    // it is here. Asked once: it cannot change while the program runs.
    // The probe asks the factory only, not RequestAsync, whose answer took up
    // to 5 s with the caller -- often the frame thread -- waiting on it with no
    // limit (review 2026-11-21 M4). It waits behind a command the thread is
    // still busy with, so the wait is bounded too: not answered in time, it
    // says no for now and is asked again next time.
    static std::atomic<int> known{ -1 };
    int k = known.load();
    if (k < 0)
    {
        auto job   = std::make_shared<Job>();
        job->probe = true;
        if (!submit(job, kProbeWaitMs))
            return false;
        k = job->ok ? 1 : 0;
        known.store(k);
    }
    return k == 1;
}

bool backend_start()
{
    if (g_thread.joinable())
        return true;
    g_stop = CreateEventW(nullptr, TRUE, FALSE, nullptr);
    {
        std::lock_guard<std::mutex> lock(g_wake_m);
        g_wake = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    }
    if (!g_stop || !g_wake)
    {
        backend_stop();
        return false;
    }
    g_thread = std::thread(&run);
    return true;
}

void backend_stop()
{
    if (g_stop)
        SetEvent(g_stop);
    if (g_thread.joinable())
        g_thread.join();
    if (g_stop)
    {
        CloseHandle(g_stop);
        g_stop = nullptr;
    }
    std::lock_guard<std::mutex> lock(g_wake_m);
    if (g_wake)
    {
        CloseHandle(g_wake);
        g_wake = nullptr;
    }
}

void backend_wake() { wake(); }

bool backend_send(Command c)
{
    auto job = std::make_shared<Job>();
    job->c   = c;
    // Not answered in time, the command is the thread's to finish and counts
    // as sent: the player has it, and a false would have the caller send it
    // again another way (a media key) on top.
    if (!submit(job, kSendWaitMs))
        return true;
    return job->ok;
}

} // namespace detail
} // namespace nowplaying
} // namespace dil
