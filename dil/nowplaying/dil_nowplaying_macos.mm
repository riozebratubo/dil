// dil::nowplaying on macOS: the private MediaRemote framework, dlopen'd (see
// dil_nowplaying.h). From an app's macOS server's MediaWatcher, which ran
// it; written here without a Mac to try it on.
//
// Opened at run time rather than linked, so a system without it (or one that
// refuses it: macOS 15.4 and later answer only programs Apple has entitled)
// is a normal condition: the dictionary comes back empty and the snapshot is
// not valid. Polled on a thread of this module's own every resync_ms: the
// change notifications are one more private name to depend on, and the query
// is local and cheap. Each query answers on a queue of ours, waited for with a
// semaphore.
//
// No capability set (controls_known stays false) and one aggregated session.
// Shuffle and repeat follow the numbering observed in practice (1 off; repeat
// 2 track, 3 list); anything else is reported unknown rather than guessed.

#import <AppKit/AppKit.h>
#import <Foundation/Foundation.h>

#include <dlfcn.h>

#include <atomic>
#include <condition_variable>
#include <cstdio>
#include <memory>
#include <mutex>
#include <thread>

#include "dil/nowplaying/dil_nowplaying_backend.h"

namespace dil {
namespace nowplaying {
namespace detail {

namespace {

typedef void (*GetInfoFn)(dispatch_queue_t, void (^)(CFDictionaryRef));
typedef void (*GetIsPlayingFn)(dispatch_queue_t, void (^)(BOOL));
typedef void (*GetPidFn)(dispatch_queue_t, void (^)(int));
typedef Boolean (*SendCommandFn)(int, CFDictionaryRef);

struct Remote
{
    bool           tried      = false;
    void*          handle     = nullptr;
    GetInfoFn      get_info   = nullptr;
    GetIsPlayingFn is_playing = nullptr;
    GetPidFn       get_pid    = nullptr;
    SendCommandFn  send       = nullptr;
};

std::mutex g_remote_m;
Remote     g_remote;

const Remote& remote()
{
    std::lock_guard<std::mutex> lock(g_remote_m);
    Remote&                     r = g_remote;
    if (r.tried)
        return r;
    r.tried  = true;
    r.handle = dlopen("/System/Library/PrivateFrameworks/MediaRemote.framework/MediaRemote", RTLD_LAZY);
    if (!r.handle)
        return r;
    r.get_info   = (GetInfoFn)dlsym(r.handle, "MRMediaRemoteGetNowPlayingInfo");
    r.is_playing = (GetIsPlayingFn)dlsym(r.handle, "MRMediaRemoteGetNowPlayingApplicationIsPlaying");
    r.get_pid    = (GetPidFn)dlsym(r.handle, "MRMediaRemoteGetNowPlayingApplicationPID");
    r.send       = (SendCommandFn)dlsym(r.handle, "MRMediaRemoteSendCommand");
    return r;
}

std::string str(NSDictionary* d, NSString* k)
{
    id v = d[k];
    return [v isKindOfClass:[NSString class]] ? std::string([(NSString*)v UTF8String] ?: "") : std::string();
}

double num(NSDictionary* d, NSString* k, double def = -1)
{
    id v = d[k];
    return [v isKindOfClass:[NSNumber class]] ? [(NSNumber*)v doubleValue] : def;
}

std::string type_text(const std::string& raw)
{
    if (raw.find("Music") != std::string::npos)
        return "music";
    if (raw.find("Video") != std::string::npos)
        return "video";
    if (raw.find("Image") != std::string::npos || raw.find("Photo") != std::string::npos)
        return "image";
    return std::string();
}

const NSUInteger kMaxArtwork = 4u * 1024u * 1024u;

// What the answers write into. Shared with the blocks, not on read()'s
// stack: an answer later than the wait gave it would otherwise write into a
// frame that has gone.
struct Box
{
    std::mutex  m;
    Snapshot    s;
    std::string app;
    bool        playing = true;
};

Snapshot read()
{
    const Remote& r = remote();
    if (!r.get_info)
        return Snapshot();
    dispatch_queue_t     q   = dispatch_queue_create("dil.nowplaying", DISPATCH_QUEUE_SERIAL);
    std::shared_ptr<Box> box = std::make_shared<Box>();
    const bool           art = options().artwork;
    const Snapshot       was = last();

    dispatch_semaphore_t done = dispatch_semaphore_create(0);
    r.get_info(q, ^(CFDictionaryRef raw) {
      @autoreleasepool
      {
          NSDictionary*               info = (__bridge NSDictionary*)raw;
          std::lock_guard<std::mutex> lock(box->m);
          if (info && info.count > 0)
          {
              Snapshot& x    = box->s;
              x.valid        = true;
              x.title        = str(info, @"kMRMediaRemoteNowPlayingInfoTitle");
              x.artist       = str(info, @"kMRMediaRemoteNowPlayingInfoArtist");
              x.album        = str(info, @"kMRMediaRemoteNowPlayingInfoAlbum");
              x.album_artist = str(info, @"kMRMediaRemoteNowPlayingInfoAlbumArtist");
              x.subtitle     = str(info, @"kMRMediaRemoteNowPlayingInfoSubtitle");
              x.genres       = str(info, @"kMRMediaRemoteNowPlayingInfoGenre");
              x.type         = type_text(str(info, @"kMRMediaRemoteNowPlayingInfoMediaType"));
              const double tn = num(info, @"kMRMediaRemoteNowPlayingInfoTrackNumber");
              const double tc = num(info, @"kMRMediaRemoteNowPlayingInfoTotalTrackCount");
              if (tn > 0)
                  x.track_number = (int)tn;
              if (tc > 0)
                  x.track_count = (int)tc;
              const double sh = num(info, @"kMRMediaRemoteNowPlayingInfoShuffleMode");
              if (sh == 1)
                  x.shuffle = 0;
              else if (sh == 2 || sh == 3)
                  x.shuffle = 1;
              const double rp = num(info, @"kMRMediaRemoteNowPlayingInfoRepeatMode");
              x.repeat        = rp == 1 ? "none" : rp == 2 ? "track" : rp == 3 ? "list" : "";
              // The rate is the reliable part: 0 paused, anything else playing;
              // no rate at all is something loaded but not started.
              const double rate = num(info, @"kMRMediaRemoteNowPlayingInfoPlaybackRate");
              if (rate >= 0)
              {
                  x.status = rate != 0 ? "playing" : "paused";
                  x.rate   = rate;
              }
              else
                  x.status = "stopped";
              x.duration          = num(info, @"kMRMediaRemoteNowPlayingInfoDuration");
              const double elapsed = num(info, @"kMRMediaRemoteNowPlayingInfoElapsedTime");
              if (elapsed >= 0)
              {
                  // A reading at Timestamp, refreshed every few seconds: carried on to now.
                  x.position = elapsed;
                  id stamp   = info[@"kMRMediaRemoteNowPlayingInfoTimestamp"];
                  if ([stamp isKindOfClass:[NSDate class]] && x.status == "playing")
                  {
                      const double age = -[(NSDate*)stamp timeIntervalSinceNow];
                      if (age > 0 && age < 3600)
                          x.position += age * (rate > 0 ? rate : 1.0);
                  }
                  if (x.duration >= 0 && x.position > x.duration)
                      x.position = x.duration;
              }
              if (art && !(same_track(was, x) && !was.artwork.empty()))
              {
                  NSData* a = info[@"kMRMediaRemoteNowPlayingInfoArtworkData"];
                  if ([a isKindOfClass:[NSData class]] && a.length > 0 && a.length <= kMaxArtwork)
                  {
                      const uint8_t* b = (const uint8_t*)a.bytes;
                      x.artwork.assign(b, b + a.length);
                      NSString* mime = info[@"kMRMediaRemoteNowPlayingInfoArtworkMIMEType"];
                      x.artwork_mime = [mime isKindOfClass:[NSString class]] ? [mime UTF8String] : "image/jpeg";
                      if (x.artwork_mime.compare(0, 6, "image/") != 0)
                          x.artwork_mime = "image/jpeg";
                  }
              }
          }
      }
      dispatch_semaphore_signal(done);
    });
    dispatch_semaphore_wait(done, dispatch_time(DISPATCH_TIME_NOW, 2 * NSEC_PER_SEC));
    Snapshot s;
    {
        std::lock_guard<std::mutex> lock(box->m);
        s = box->s;
    }

    if (s.valid && r.get_pid)
    {
        dispatch_semaphore_t pid_done = dispatch_semaphore_create(0);
        r.get_pid(q, ^(int pid) {
          @autoreleasepool
          {
              std::string app;
              if (pid > 0)
                  if (NSRunningApplication* a = [NSRunningApplication runningApplicationWithProcessIdentifier:(pid_t)pid])
                  {
                      NSString* n = a.bundleIdentifier ?: a.localizedName;
                      if (n)
                          app = [n UTF8String];
                  }
              std::lock_guard<std::mutex> lock(box->m);
              box->app = app;
          }
          dispatch_semaphore_signal(pid_done);
        });
        dispatch_semaphore_wait(pid_done, dispatch_time(DISPATCH_TIME_NOW, 1 * NSEC_PER_SEC));
        std::lock_guard<std::mutex> lock(box->m);
        s.app_id = box->app;
    }
    // The dictionary can lag a poll behind a track that ended: a "playing"
    // over silence is the one wrong answer worth a second query.
    if (s.valid && s.status == "playing" && r.is_playing)
    {
        dispatch_semaphore_t p_done = dispatch_semaphore_create(0);
        r.is_playing(q, ^(BOOL p) {
          {
              std::lock_guard<std::mutex> lock(box->m);
              box->playing = p;
          }
          dispatch_semaphore_signal(p_done);
        });
        dispatch_semaphore_wait(p_done, dispatch_time(DISPATCH_TIME_NOW, 1 * NSEC_PER_SEC));
        std::lock_guard<std::mutex> lock(box->m);
        if (!box->playing)
            s.status = "paused";
    }
    if (s.valid)
        s.sessions = 1;
    if (art && same_track(was, s) && !was.artwork.empty() && s.artwork.empty())
    {
        s.artwork      = was.artwork;
        s.artwork_mime = was.artwork_mime;
    }
    s.position_at = std::chrono::steady_clock::now();
    s.advancing   = s.status == "playing";
    return s;
}

std::thread             g_thread;
std::mutex              g_m;
std::condition_variable g_cv;
bool                    g_stop = false;
bool                    g_wake = false;

void run()
{
    for (;;)
    {
        @autoreleasepool
        {
            publish(read());
        }
        std::unique_lock<std::mutex> lock(g_m);
        g_cv.wait_for(lock, std::chrono::milliseconds(options().resync_ms), [] { return g_stop || g_wake; });
        if (g_stop)
            return;
        g_wake = false;
    }
}

} // namespace

bool backend_available() { return remote().get_info != nullptr; }

bool backend_start()
{
    if (!backend_available())
        return false;
    if (g_thread.joinable())
        return true;
    {
        std::lock_guard<std::mutex> lock(g_m);
        g_stop = false;
        g_wake = false;
    }
    // A Mac app's run loop does not return when it quits (Cocoa ends the process from inside it), so the code an
    // app runs after it -- an app's server's stop() -- never runs: the thread still ran when exit() destroyed
    // g_thread, and a joinable std::thread destroyed calls std::terminate (every quit ended in "libc++abi:
    // terminating", found by rdil's Mac pass 2026-12-15). Stopped as the app is told it is ending, before exit()
    // takes anything down (at exit itself the thread met statics already destroyed).
    static id stop_on_quit = nil;
    if (!stop_on_quit)
        stop_on_quit = [[NSNotificationCenter defaultCenter] addObserverForName:NSApplicationWillTerminateNotification
                                                                         object:nil
                                                                          queue:nil
                                                                     usingBlock:^(NSNotification*) { backend_stop(); }];
    g_thread = std::thread(&run);
    return true;
}

void backend_stop()
{
    {
        std::lock_guard<std::mutex> lock(g_m);
        g_stop = true;
    }
    g_cv.notify_all();
    if (g_thread.joinable())
        g_thread.join();
}

void backend_wake()
{
    {
        std::lock_guard<std::mutex> lock(g_m);
        g_wake = true;
    }
    g_cv.notify_all();
}

bool backend_send(Command c)
{
    const Remote& r = remote();
    if (!r.send)
        return false;
    // MRMediaRemoteCommand: play 0, pause 1, toggle 2, stop 3, next 4, previous 5.
    int cmd = 2;
    switch (c)
    {
    case Command::Play:      cmd = 0; break;
    case Command::Pause:     cmd = 1; break;
    case Command::PlayPause: cmd = 2; break;
    case Command::Stop:      cmd = 3; break;
    case Command::Next:      cmd = 4; break;
    case Command::Previous:  cmd = 5; break;
    }
    const bool ok = r.send(cmd, nullptr);
    backend_wake();
    return ok;
}

} // namespace detail
} // namespace nowplaying
} // namespace dil
