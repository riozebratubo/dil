// dil::push -- the front every platform shares: the token, the hooks, the
// queue of messages for the frame thread. See dil_push.h.

#include "dil/push/dil_push.h"
#include "dil/push/dil_push_backend.h"

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_after.h"

#include <mutex>
#include <vector>

namespace dil {
namespace push {
namespace {

std::mutex           g_lock;
std::string          g_token;          // under the lock
bool                 g_token_new = false;
std::vector<Message> g_pending;
void (*g_token_hook)(const std::string&) = nullptr;
void (*g_message_hook)(const Message&)   = nullptr;
bool g_started = false;

void start_once()
{
    if (g_started)
        return;
    g_started = true;
    backend::start();
}

// Frame thread.
void drain()
{
    std::string token;
    bool        token_new = false;
    std::vector<Message> msgs;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        token     = g_token;
        token_new = g_token_new && g_token_hook;
        if (token_new)
            g_token_new = false;
        if (g_message_hook)
            msgs.swap(g_pending);
    }
    if (token_new)
        g_token_hook(token);
    for (const Message& m : msgs)
        g_message_hook(m);
    if (token_new || !msgs.empty())
        dil::want_next_frame();
}

} // namespace

std::string Message::get(const std::string& key) const
{
    for (const auto& kv : data)
        if (kv.first == key)
            return kv.second;
    return {};
}

bool available() { return backend::available(); }

std::string token()
{
    start_once();
    std::lock_guard<std::mutex> hold(g_lock);
    return g_token;
}

void set_token_hook(void (*hook)(const std::string& token))
{
    g_token_hook = hook;
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (!g_token.empty())
            g_token_new = true;   // hand the one we have to the new hook
    }
    start_once();
    dil::after(0, [] { drain(); });
}

void set_message_hook(void (*hook)(const Message& m))
{
    g_message_hook = hook;
    start_once();
    dil::after(0, [] { drain(); });
}

void subscribe(const std::string& topic) { backend::subscribe(topic); }
void unsubscribe(const std::string& topic) { backend::unsubscribe(topic); }
void delete_token()
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_token.clear();
    }
    backend::delete_token();
}

void deliver_token(const std::string& token)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        if (token == g_token)
            return;
        g_token     = token;
        g_token_new = true;
    }
    dil::post([] { drain(); });
}

void deliver_message(const Message& m)
{
    {
        std::lock_guard<std::mutex> hold(g_lock);
        g_pending.push_back(m);
    }
    dil::post([] { drain(); });
}

} // namespace push
} // namespace dil
