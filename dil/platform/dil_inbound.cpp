// Links and shares into the app -- see dil_inbound.h. Its own translation unit:
// an app that neither declares links nor listens links none of it.

#include "dil/platform/dil_inbound.h"
#include "dil/runtime/dil_log.h"

#include <map>

namespace dil {
namespace platform {
namespace {

struct State
{
    std::string                                             launch;
    std::map<int, std::function<void(const std::string&)>> link_fns;
    std::map<int, std::function<void(const Shared&)>>      share_fns;
    std::vector<std::string>                                pending_links;
    std::vector<Shared>                                     pending_shares;
    std::vector<std::string>                                schemes;
    int                                                     next = 0;
};

State& st()
{
    static State s;
    return s;
}

std::string lower(std::string s)
{
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c + 32);
    return s;
}

} // namespace

std::string launch_url() { return st().launch; }

int add_link_listener(std::function<void(const std::string& url)> fn)
{
    State& s = st();
    const int id = ++s.next;
    s.link_fns[id] = fn;
    std::vector<std::string> pending;
    pending.swap(s.pending_links);
    for (const std::string& u : pending)
        fn(u);
    return id;
}

void remove_link_listener(int id) { st().link_fns.erase(id); }

int add_share_listener(std::function<void(const Shared&)> fn)
{
    State& s = st();
    const int id = ++s.next;
    s.share_fns[id] = fn;
    std::vector<Shared> pending;
    pending.swap(s.pending_shares);
    for (const Shared& x : pending)
        fn(x);
    return id;
}

void remove_share_listener(int id) { st().share_fns.erase(id); }

void deliver_link(const std::string& url, bool at_launch)
{
    State& s = st();
    if (url.empty())
        return;
    dil::log_info("dil", "inbound: link %s%s", url.c_str(), at_launch ? " (launch)" : "");
    if (at_launch && s.launch.empty())
        s.launch = url;
    if (s.link_fns.empty())
    {
        s.pending_links.push_back(url);
        return;
    }
    // A copy: a handler may add or remove listeners. One an earlier handler
    // removed is not called (its owner may be gone with it).
    const auto fns = s.link_fns;
    for (const auto& kv : fns)
        if (s.link_fns.count(kv.first))
            kv.second(url);
}

void deliver_shared(const Shared& x)
{
    State& s = st();
    dil::log_info("dil", "inbound: share, %d chars of text, %d files", (int)x.text.size(), (int)x.files.size());
    if (s.share_fns.empty())
    {
        s.pending_shares.push_back(x);
        return;
    }
    const auto fns = s.share_fns;
    for (const auto& kv : fns)
        if (s.share_fns.count(kv.first))
            kv.second(x);
}

void set_link_schemes(const char* const* schemes, int count)
{
    State& s = st();
    for (int i = 0; i < count; ++i)
        s.schemes.push_back(lower(schemes[i]));
}

const std::vector<std::string>& link_schemes() { return st().schemes; }

bool is_link(const std::string& arg)
{
    const size_t colon = arg.find(':');
    if (colon == std::string::npos || colon < 2)
        return false;   // "C:\file" is a drive, not a scheme
    const std::string scheme = lower(arg.substr(0, colon));
    for (const std::string& s : st().schemes)
        if (s == scheme)
            return true;
    return false;
}

} // namespace platform
} // namespace dil
