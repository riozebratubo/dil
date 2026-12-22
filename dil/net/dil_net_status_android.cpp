// dil::net reachability on Android: ConnectivityManager for the answer, and
// whatever the kernel will allow for the question.
//
// The answer is plain JNI over framework classes -- getSystemService,
// getActiveNetwork, getNetworkCapabilities -- so this keeps dil::net's rule
// that there is no .java and no classes.dex anywhere in the module. That rule
// is also why the *notification* is not a ConnectivityManager.NetworkCallback:
// NetworkCallback is an abstract class, so registering one needs a Java
// subclass, and a subclass needs a dex.
//
// What is left is the kernel's own netlink route socket, and how far that gets
// is the platform's decision -- see "When to ask again" below. Where it is
// allowed, nothing polls. Where it is refused, which is every recent Android,
// a two-second poll runs while the app is on screen and stops dead while it is
// not.
//
// The app needs ACCESS_NETWORK_STATE in its manifest. Without it
// getNetworkCapabilities throws a SecurityException, this says "could not
// ask", and the core keeps its assume-online answer rather than telling a
// screen something untrue.

#include "dil/net/dil_net.h"
#include "dil/runtime/dil_log.h"

#include "dil/support/dil_android.h"

#include <android/log.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/netlink.h>
#include <linux/rtnetlink.h>
#include <poll.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/system_properties.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <thread>

namespace dil {
namespace net {
namespace backend {

namespace {

bool log_on()
{
    char v[PROP_VALUE_MAX] = {};
    __system_property_get("debug.dil.net", v);
    return v[0] && v[0] != '0';
}

void note(const char* text)
{
    if (log_on())
        dil::log_text(dil::LogLevel::Info, "dilnet", text);
}

//-----------------------------------------------------------------------------
// What the platform says
//-----------------------------------------------------------------------------

// android.net.NetworkCapabilities, as its constants stand. They are API, not
// implementation: a released value never changes.
constexpr int kTransportCellular  = 0;
constexpr int kTransportWifi      = 1;
constexpr int kTransportBluetooth = 2;
constexpr int kTransportEthernet  = 3;
constexpr int kTransportVpn       = 4;

constexpr int kCapabilityNotMetered = 11;
constexpr int kCapabilityInternet   = 12;
constexpr int kCapabilityValidated  = 16;

// Everything JNI needs for one query. Looked up on the first one and kept:
// the classes are framework classes, which never go away.
struct Java
{
    bool loaded = false;
    bool usable = false;

    jobject   manager        = nullptr;   // a global ref to the ConnectivityManager
    jmethodID active_network = nullptr;
    jmethodID capabilities   = nullptr;
    jmethodID has_transport  = nullptr;
    jmethodID has_capability = nullptr;
};

Java g_java;

// A local reference that goes away with the scope, since a query makes several
// and the frame thread's local frame is not ours to fill up.
struct Local
{
    JNIEnv* env = nullptr;
    jobject ref = nullptr;

    Local(JNIEnv* e, jobject r)
        : env(e)
        , ref(r)
    {
    }
    ~Local()
    {
        if (ref)
            env->DeleteLocalRef(ref);
    }
    operator jobject() const { return ref; }
    explicit operator bool() const { return ref != nullptr; }

    Local(const Local&)            = delete;
    Local& operator=(const Local&) = delete;
};

void clear(JNIEnv* env)
{
    if (env->ExceptionCheck())
        env->ExceptionClear();
}

bool load_java_once(JNIEnv* env, jobject ctx);

// A failure is retried a few times, not kept from the first: a getSystemService
// that threw once (a service not up yet at boot, a transient VM error) made the
// status unusable for the life of the process.
constexpr int kLoadTries = 3;
std::mutex    g_java_lock;
int           g_java_tries = 0;

bool load_java(JNIEnv* env)
{
    std::lock_guard<std::mutex> hold(g_java_lock);
    if (g_java.loaded)
        return g_java.usable;

    // Not a cached failure: asked before there is a context means asked again
    // later, not "never usable". The activity's, or a background process's
    // application context -- a job that asks reachability() is headless.
    jobject const ctx = dil::android::context();
    if (!ctx || g_java_tries >= kLoadTries)
        return false;
    ++g_java_tries;
    if (!load_java_once(env, ctx))
        return false;
    g_java.loaded = true;
    return true;
}

bool load_java_once(JNIEnv* env, jobject ctx)
{
    Local act_cls(env, env->GetObjectClass(ctx));
    if (!act_cls)
    {
        clear(env);
        return false;
    }
    jmethodID const service = env->GetMethodID((jclass)act_cls.ref, "getSystemService",
                                               "(Ljava/lang/String;)Ljava/lang/Object;");
    if (!service)
    {
        clear(env);
        return false;
    }

    Local name(env, env->NewStringUTF("connectivity"));
    Local manager(env, env->CallObjectMethod(ctx, service, (jstring)name.ref));
    if (env->ExceptionCheck() || !manager)
    {
        clear(env);
        return false;
    }

    Local cm_cls(env, env->GetObjectClass(manager));
    Local net_cls(env, env->FindClass("android/net/Network"));
    Local cap_cls(env, env->FindClass("android/net/NetworkCapabilities"));
    if (env->ExceptionCheck() || !cm_cls || !net_cls || !cap_cls)
    {
        clear(env);
        return false;
    }

    // getActiveNetwork() is API 23, which every device DIL builds for has.
    g_java.active_network = env->GetMethodID((jclass)cm_cls.ref, "getActiveNetwork",
                                             "()Landroid/net/Network;");
    g_java.capabilities =
        env->GetMethodID((jclass)cm_cls.ref, "getNetworkCapabilities",
                         "(Landroid/net/Network;)Landroid/net/NetworkCapabilities;");
    g_java.has_transport  = env->GetMethodID((jclass)cap_cls.ref, "hasTransport", "(I)Z");
    g_java.has_capability = env->GetMethodID((jclass)cap_cls.ref, "hasCapability", "(I)Z");
    clear(env);

    if (!g_java.active_network || !g_java.capabilities || !g_java.has_transport ||
        !g_java.has_capability)
        return false;

    g_java.manager = env->NewGlobalRef(manager);
    if (!g_java.manager)
    {
        clear(env);
        return false;
    }

    g_java.usable = true;
    return true;
}

} // namespace

bool reachability(Reachability& out)
{
    JNIEnv* const env = dil::android::jni_thread();
    if (!env || !load_java(env))
        return false;

    Local network(env, env->CallObjectMethod(g_java.manager, g_java.active_network));
    if (env->ExceptionCheck())
    {
        clear(env);
        return false;   // no ACCESS_NETWORK_STATE, most likely
    }
    if (!network)
    {
        // No active network at all: flight mode, or everything switched off.
        out.online    = false;
        out.metered   = false;
        out.transport = Transport::None;
        return true;
    }

    Local caps(env, env->CallObjectMethod(g_java.manager, g_java.capabilities, network.ref));
    if (env->ExceptionCheck())
    {
        clear(env);
        return false;
    }
    if (!caps)
    {
        // There is a network and nothing may be said about it -- rare, and not
        // a reason to claim it is down.
        out.online    = true;
        out.metered   = false;
        out.transport = Transport::Unknown;
        return true;
    }

    auto has_cap = [&](int c) -> bool {
        const jboolean b = env->CallBooleanMethod(caps, g_java.has_capability, (jint)c);
        if (env->ExceptionCheck())
        {
            clear(env);
            return false;
        }
        return b == JNI_TRUE;
    };
    auto has_transport = [&](int tr) -> bool {
        const jboolean b = env->CallBooleanMethod(caps, g_java.has_transport, (jint)tr);
        if (env->ExceptionCheck())
        {
            clear(env);
            return false;
        }
        return b == JNI_TRUE;
    };

    // VALIDATED is the platform having actually reached something through this
    // network, which is what makes a captive portal count as offline -- and
    // what a screen means by "online".
    out.online  = has_cap(kCapabilityInternet) && has_cap(kCapabilityValidated);
    out.metered = !has_cap(kCapabilityNotMetered);

    // A VPN carries another transport underneath it and reports both; the VPN
    // is the honest answer for what the traffic is going over, so it is
    // checked first.
    if (has_transport(kTransportVpn))
        out.transport = Transport::Vpn;
    else if (has_transport(kTransportWifi))
        out.transport = Transport::Wifi;
    else if (has_transport(kTransportCellular))
        out.transport = Transport::Cellular;
    else if (has_transport(kTransportEthernet))
        out.transport = Transport::Ethernet;
    else if (has_transport(kTransportBluetooth))
        out.transport = Transport::Bluetooth;
    else
        out.transport = out.online ? Transport::Other : Transport::None;

    return true;
}

//-----------------------------------------------------------------------------
// When to ask again
//-----------------------------------------------------------------------------
//
// Two ways, and which one an app gets is the kernel's decision, not DIL's.
//
// The one worth having is the netlink route socket: the kernel tells anyone
// listening when an interface or an address comes or goes, which is what
// happens when wifi is switched off, when a hotspot is joined and when a phone
// hands over to cellular. A thread sits in poll() on that socket and on a pipe
// that stops it, and wakes only when there is something to say.
//
// On a recent Android an app does not get it. The socket opens and the bind is
// refused -- with no groups asked for at all, and with no SELinux audit line,
// so it is a silent denial of the socket rather than of the groups. Measured
// on Android 15 (moto g86, 2026-09-20): socket() fine, bind() EACCES. Older
// Androids allow it, and so does any other Linux DIL may be built for, so the
// attempt stays, and the log says which way it went.
//
// What is left when the kernel says no is a poll, and a poll is only allowed
// to run while there is a screen to show the answer on. It parks -- an untimed
// poll() on the pipe alone -- as soon as the app stops being visible, and the
// core pokes it awake when a frame proves the app is back, which is also when
// it asks again. The cost is two seconds of latency and one thread wake every
// two seconds while the app is in front of somebody, and nothing at all when
// it is not.

namespace {

struct Watch
{
    std::thread       thread;
    std::atomic<bool> stop{ false };
    std::atomic<bool> foreground{ true };
    int               wake_r = -1;   // the pipe that stops and pokes the thread
    int               wake_w = -1;
    void (*changed)()        = nullptr;
    bool running             = false;
    bool polling             = false;   // netlink was refused; this is the fallback
};

Watch g_watch;

// How often the fallback asks, while the app is on screen. It can afford to be
// quick because it only runs where somebody can see the answer.
constexpr int kPollMs = 2000;

// RTMGRP_* rather than the newer setsockopt(NETLINK_ADD_MEMBERSHIP): the old
// way is one bind(), and is what every kernel that allows this at all has.
constexpr unsigned kGroups = RTMGRP_LINK | RTMGRP_IPV4_IFADDR | RTMGRP_IPV6_IFADDR;

// Wake the thread: to stop it, or because the app came back and the network is
// worth asking about now.
void poke()
{
    const char c = 1;
    if (g_watch.wake_w >= 0 && ::write(g_watch.wake_w, &c, 1) < 0)
    {
        // Nothing to be done about it, and nothing lost: the thread reads the
        // flags between waits as well.
    }
}

int open_netlink()
{
    // DGRAM and RAW are the same thing for netlink; a kernel that refuses one
    // may allow the other, so this does not decide for it.
    int fd = ::socket(AF_NETLINK, SOCK_DGRAM | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (fd < 0)
        fd = ::socket(AF_NETLINK, SOCK_RAW | SOCK_CLOEXEC | SOCK_NONBLOCK, NETLINK_ROUTE);
    if (fd < 0)
        return -1;

    sockaddr_nl addr;
    memset(&addr, 0, sizeof(addr));
    addr.nl_family = AF_NETLINK;
    addr.nl_groups = kGroups;
    if (::bind(fd, (sockaddr*)&addr, sizeof(addr)) == 0)
        return fd;

    // The groups may be the objection rather than the socket: bind to none,
    // and join them one at a time, which is the newer way of asking.
    memset(&addr, 0, sizeof(addr));
    addr.nl_family = AF_NETLINK;
    if (::bind(fd, (sockaddr*)&addr, sizeof(addr)) != 0)
    {
        ::close(fd);
        return -1;
    }

    const int groups[] = { RTNLGRP_LINK, RTNLGRP_IPV4_IFADDR, RTNLGRP_IPV6_IFADDR };
    int       joined   = 0;
    for (int one : groups)
        if (::setsockopt(fd, SOL_NETLINK, NETLINK_ADD_MEMBERSHIP, &one, sizeof(one)) == 0)
            ++joined;
    if (joined == 0)
    {
        ::close(fd);
        return -1;
    }
    return fd;
}

// Everything waiting on the socket, thrown away: what the message says does not
// matter, only that something moved. ConnectivityManager is asked for the
// truth on the frame thread.
void drain(int fd)
{
    char buf[4096];
    for (;;)
    {
        const ssize_t n = ::recv(fd, buf, sizeof(buf), 0);
        if (n <= 0)
            break;
    }
}

// Empties the pipe, and says whether what was in it meant stop.
bool stopped(int fd)
{
    char c = 0;
    while (::read(fd, &c, 1) > 0)
    {
    }
    return g_watch.stop.load(std::memory_order_relaxed);
}

void netlink_thread(int nl)
{
    pollfd fds[2];
    fds[0].fd     = nl;
    fds[0].events = POLLIN;
    fds[1].fd     = g_watch.wake_r;
    fds[1].events = POLLIN;

    while (!g_watch.stop.load(std::memory_order_relaxed))
    {
        const int n = ::poll(fds, 2, -1);
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (fds[1].revents && stopped(g_watch.wake_r))
            break;
        if (!(fds[0].revents & POLLIN))
            continue;

        drain(nl);

        // An interface coming up is a burst -- the link, then each address,
        // then the routes -- and every one of them would otherwise be a
        // separate re-read. Wait for the burst to finish, and stop waiting if
        // it does not: one answer, a third of a second after the first word of
        // it.
        for (int waited = 0; waited < 400;)
        {
            const int step = ::poll(fds, 2, 100);
            if (step <= 0)
                break;
            if (fds[1].revents && stopped(g_watch.wake_r))
            {
                ::close(nl);   // this return skips the close at the end
                return;
            }
            if (fds[0].revents & POLLIN)
                drain(nl);
            waited += 100;
        }

        if (g_watch.changed)
            g_watch.changed();
    }

    ::close(nl);
}

// The fallback, for a kernel that will not give out a netlink socket: two
// seconds while the app is on screen, and parked, waking for nothing at all,
// while it is not.
void poll_thread()
{
    pollfd fd;
    fd.fd     = g_watch.wake_r;
    fd.events = POLLIN;

    while (!g_watch.stop.load(std::memory_order_relaxed))
    {
        const bool front = g_watch.foreground.load(std::memory_order_relaxed);
        const int  n     = ::poll(&fd, 1, front ? kPollMs : -1);

        if (n > 0 && stopped(g_watch.wake_r))
            break;
        if (n < 0 && errno != EINTR)
            break;

        // Either two seconds went by with the app on screen, or the core said
        // it has just come back. Both mean: ask.
        if (g_watch.foreground.load(std::memory_order_relaxed) && g_watch.changed)
            g_watch.changed();
    }
}

} // namespace

void watch_reachability(void (*changed)())
{
    if (g_watch.running)
        return;

    // Non-blocking, because the thread drains this pipe after poll() said
    // there was something in it and must not sit in read() waiting for a
    // second byte that is not coming.
    int pipes[2] = { -1, -1 };
    if (::pipe2(pipes, O_CLOEXEC | O_NONBLOCK) != 0)
    {
        note("reachability: no pipe, so no watch; status() is whatever it was");
        return;
    }
    g_watch.wake_r  = pipes[0];
    g_watch.wake_w  = pipes[1];
    g_watch.changed = changed;
    g_watch.stop.store(false, std::memory_order_relaxed);
    g_watch.running = true;

    const int nl = open_netlink();
    if (nl >= 0)
    {
        g_watch.polling = false;
        note("reachability: watching the netlink route socket");
        g_watch.thread = std::thread([nl] { netlink_thread(nl); });
    }
    else
    {
        g_watch.polling = true;
        if (log_on())
            dil::log_info("dilnet",
                                "reachability: this kernel will not let an app bind a netlink "
                                "route socket (%s); asking every %d ms while the app is on "
                                "screen, and not at all while it is not",
                                strerror(errno), kPollMs);
        g_watch.thread = std::thread(&poll_thread);
    }
}

void unwatch_reachability()
{
    if (!g_watch.running)
        return;

    g_watch.stop.store(true, std::memory_order_relaxed);
    poke();
    if (g_watch.thread.joinable())
        g_watch.thread.join();

    if (g_watch.wake_r >= 0)
        ::close(g_watch.wake_r);
    if (g_watch.wake_w >= 0)
        ::close(g_watch.wake_w);
    g_watch.wake_r  = -1;
    g_watch.wake_w  = -1;
    g_watch.changed = nullptr;
    g_watch.running = false;
    g_watch.polling = false;
}

void reachability_foreground(bool visible)
{
    g_watch.foreground.store(visible, std::memory_order_relaxed);

    // Only the poll cares, and only in one direction: back on screen means
    // stop parking and ask now. Going away needs no poke -- the thread reads
    // the flag at its next tick, at most two seconds later, and parks itself.
    if (visible && g_watch.running && g_watch.polling)
        poke();
}

} // namespace backend
} // namespace net
} // namespace dil
