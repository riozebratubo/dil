// Proxy authentication: the credentials the app has set for its proxies, the
// notice that a proxy refused, and -- for the platforms whose own HTTP stack
// cannot answer a proxy itself -- the answers.
//
// Windows' WinHTTP answers a 407 on its own once it has credentials, so there
// only the store and the notice are used. Android's HttpURLConnection can
// answer a proxy only with Basic, so a request with proxy credentials goes
// through DIL's own HTTP/1.1 client (dil_net_h1.cpp), and ProxyAuth below is
// what it answers with: Basic, Digest (dil_net_digest.cpp's hashes), NTLMv2
// and Negotiate carrying NTLM (dil_net_ntlm.cpp).
//
// Its own translation unit, installed by set_proxy_credentials() or
// on_proxy_auth_required(); ProxyAuth is reached only from dil_net_h1.cpp.

#include "dil/net/dil_net_proxy.h"

#include "dil/runtime/dil.h"

#include <map>
#include <mutex>

namespace dil {
namespace net {

namespace detail {

namespace {

char lc(char c) { return (c >= 'A' && c <= 'Z') ? (char)(c - 'A' + 'a') : c; }

std::string lowered(std::string s)
{
    for (char& c : s)
        c = lc(c);
    return s;
}

// One Proxy-Authenticate value's scheme, and what follows it.
struct Offer
{
    std::string scheme;   // as spelled
    std::string rest;     // the parameters, or NTLM's token
    std::string realm;    // its realm parameter, unquoted
};

bool is_blank(char c) { return c == ' ' || c == '\t'; }

// The challenges in the Proxy-Authenticate values, as RFC 9110 11.6.1 lays them
// out: a scheme, then either a token68 (NTLM's and Negotiate's blob) or
// name=value parameters, comma separated -- a token with no '=' after it starts
// the next challenge. A quoted value is read whole, so a comma or a scheme's
// name inside one (realm="corp, basic") is no boundary; and every challenge in
// a value counts, so "Basic realm=x, Digest ..." offers Digest too. (Only the
// first scheme of a value was read, and a "basic" anywhere after it was taken
// as an offer of Basic: a Digest proxy got the password in the clear.)
std::vector<Offer> offers(const Headers& h)
{
    std::vector<Offer> out;
    for (const std::string& v : h.all("Proxy-Authenticate"))
    {
        const size_t n     = v.size();
        size_t       i     = 0;
        bool         have  = false;        // a challenge of this value is open
        bool         fresh = false;        // ...and nothing but its scheme is read yet
        size_t       from  = 0;            // where its rest starts

        auto close = [&](size_t end) {
            if (!have)
                return;
            while (end > from && (is_blank(v[end - 1]) || v[end - 1] == ','))
                --end;
            out.back().rest = end > from ? v.substr(from, end - from) : std::string();
        };

        for (;;)
        {
            while (i < n && (is_blank(v[i]) || v[i] == ','))
            {
                if (v[i] == ',')
                    fresh = false;
                ++i;
            }
            if (i >= n)
                break;

            const size_t start = i;
            while (i < n && !is_blank(v[i]) && v[i] != ',' && v[i] != '=')
                ++i;
            if (i == start)
            {
                ++i;   // a stray '='; never stand still
                continue;
            }
            size_t j = i;
            while (j < n && is_blank(v[j]))
                ++j;

            if (have && fresh)
            {
                // Right after the scheme: a token68 is the token, its '='
                // padding, and then the end or a comma.
                size_t k = i;
                while (k < n && v[k] == '=')
                    ++k;
                size_t m = k;
                while (m < n && is_blank(v[m]))
                    ++m;
                if (m >= n || v[m] == ',')
                {
                    i     = k;
                    fresh = false;
                    continue;
                }
            }

            if (have && j < n && v[j] == '=')
            {
                // name=value, the value a token or a quoted string.
                const std::string name = lowered(v.substr(start, i - start));
                i = j + 1;
                while (i < n && is_blank(v[i]))
                    ++i;
                std::string val;
                if (i < n && v[i] == '"')
                {
                    ++i;
                    while (i < n && v[i] != '"')
                    {
                        if (v[i] == '\\' && i + 1 < n)
                            ++i;
                        val += v[i++];
                    }
                    if (i < n)
                        ++i;
                }
                else
                {
                    const size_t vs = i;
                    while (i < n && v[i] != ',' && !is_blank(v[i]))
                        ++i;
                    val = v.substr(vs, i - vs);
                }
                if (name == "realm" && out.back().realm.empty())
                    out.back().realm = val;
                fresh = false;
                continue;
            }

            // A scheme: the one before it ends where this one starts.
            close(start);
            Offer o;
            o.scheme = v.substr(start, i - start);
            out.push_back(o);
            have  = true;
            fresh = true;
            from  = j;
            i     = j;
        }
        close(n);
    }
    return out;
}

const Offer* find_offer(const std::vector<Offer>& all, const char* scheme)
{
    for (const Offer& o : all)
        if (lowered(o.scheme) == scheme)
            return &o;
    return nullptr;
}

} // namespace

//-----------------------------------------------------------------------------
// One conversation's answers
//-----------------------------------------------------------------------------

ProxyAuth::ProxyAuth(const std::string& user, const std::string& password)
    : password_(password)
{
    // "DOMAIN\user" names NTLM's domain; anything else is the user as given
    // (a "user@domain" principal included, which NTLM accepts as a name).
    const size_t slash = user.find('\\');
    if (slash != std::string::npos)
    {
        domain_ = user.substr(0, slash);
        user_   = user.substr(slash + 1);
    }
    else
        user_ = user;
}

std::string ProxyAuth::next(const Headers& proxy_407, const std::string& method, const std::string& uri)
{
    if (user_.empty())
        return std::string();
    const std::vector<Offer> all = offers(proxy_407);

    switch (scheme_)
    {
    case Scheme::None:
        break;
    case Scheme::Ntlm:
    case Scheme::Negotiate:
    {
        if (step_ != 1)
            return std::string();   // the answer was refused
        const char*  name = scheme_ == Scheme::Ntlm ? "ntlm" : "negotiate";
        const Offer* o    = find_offer(all, name);
        std::string  challenge;
        if (!o || o->rest.empty() || !base64_decode(o->rest, challenge))
            return std::string();
        std::string reply;
        if (!ntlm::authenticate_message(challenge, user_, domain_, password_, "DIL", reply))
            return std::string();
        step_ = 2;
        return std::string(scheme_ == Scheme::Ntlm ? "NTLM " : "Negotiate ") + base64_encode(reply);
    }
    case Scheme::Digest:
    case Scheme::Basic:
        return std::string();   // one answer, and it was refused
    }

    // The first 407: the strongest scheme offered that is spoken here.
    if (find_offer(all, "ntlm"))
    {
        scheme_ = Scheme::Ntlm;
        step_   = 1;
        return "NTLM " + base64_encode(ntlm::negotiate_message());
    }
    if (find_offer(all, "negotiate"))
    {
        // Negotiate with NTLM inside: what a proxy offering Negotiate accepts
        // from a client with no Kerberos ticket.
        scheme_ = Scheme::Negotiate;
        step_   = 1;
        return "Negotiate " + base64_encode(ntlm::negotiate_message());
    }
    if (find_offer(all, "digest"))
    {
        const std::string who = domain_.empty() ? user_ : domain_ + "\\" + user_;
        const std::string a   = digest_proxy_answer(proxy_407, who, password_, method, uri, nc_);
        if (!a.empty())
        {
            scheme_ = Scheme::Digest;
            step_   = 1;
            return a;
        }
    }
    if (find_offer(all, "basic"))
    {
        scheme_ = Scheme::Basic;
        step_   = 1;
        const std::string who = domain_.empty() ? user_ : domain_ + "\\" + user_;
        return "Basic " + base64_encode(who + ":" + password_);
    }
    return std::string();
}

std::vector<std::string> ProxyAuth::offered(const Headers& proxy_407, std::string* realm)
{
    std::vector<std::string> out;
    for (const Offer& o : offers(proxy_407))
    {
        out.push_back(o.scheme);
        if (realm && realm->empty())
            *realm = o.realm;
    }
    return out;
}

} // namespace detail

//-----------------------------------------------------------------------------
// What the app has set
//-----------------------------------------------------------------------------

namespace {

struct Store
{
    std::mutex                                                   m;
    std::map<std::string, std::pair<std::string, std::string>>   creds;   // proxy -> user, password
    std::function<void(const ProxyChallenge&)>                   handler;
    std::vector<ProxyChallenge>                                  pending;
};

// Namespace scope and a mutex: the hooks run on pool workers, and the build
// has -fno-threadsafe-statics.
Store g_store;
bool  g_frame_hooked = false;

// "http://Proxy.Example:3128/" -> "proxy.example:3128". What a proxy is
// looked up by, so two spellings of one proxy are one entry.
std::string key_of(const std::string& proxy)
{
    std::string s     = proxy;
    const size_t sch  = s.find("://");
    if (sch != std::string::npos)
        s = s.substr(sch + 3);
    const size_t at = s.rfind('@');
    if (at != std::string::npos)
        s = s.substr(at + 1);
    const size_t slash = s.find('/');
    if (slash != std::string::npos)
        s.resize(slash);
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return s;
}

void fill(Request& hop)
{
    std::lock_guard<std::mutex> lock(g_store.m);
    auto it = g_store.creds.find(key_of(hop.proxy));
    if (it == g_store.creds.end())
        it = g_store.creds.find(std::string());
    if (it == g_store.creds.end())
        return;
    hop.proxy_user     = it->second.first;
    hop.proxy_password = it->second.second;
}

void refused(const Request& hop, const Response& out)
{
    ProxyChallenge c;
    c.proxy   = key_of(hop.proxy);
    c.url     = hop.url;
    c.schemes = detail::ProxyAuth::offered(out.headers, &c.realm);
    c.refused = !hop.proxy_user.empty() || hop.proxy_system_credentials;
    {
        std::lock_guard<std::mutex> lock(g_store.m);
        if (!g_store.handler)
            return;
        g_store.pending.push_back(c);
    }
    dil::wake_host();
}

// The frame thread's end: the notices, in order, to the app's handler.
void deliver()
{
    std::vector<ProxyChallenge>                 now;
    std::function<void(const ProxyChallenge&)>  h;
    {
        std::lock_guard<std::mutex> lock(g_store.m);
        if (g_store.pending.empty())
            return;
        now.swap(g_store.pending);
        h = g_store.handler;
    }
    if (h)
        for (const ProxyChallenge& c : now)
            h(c);
}

const detail::ProxyHooks g_hooks = { &fill, &refused };

void install() { detail::set_proxy_hooks(&g_hooks); }

} // namespace

Request& Request::proxy_login(const std::string& user, const std::string& password)
{
    enable_proxy_auth();
    proxy_user     = user;
    proxy_password = password;
    return *this;
}

Client& Client::proxy_login(const std::string& user, const std::string& password)
{
    enable_proxy_auth();
    proxy_user     = user;
    proxy_password = password;
    return *this;
}

void set_proxy_credentials(const std::string& proxy, const std::string& user, const std::string& password)
{
    install();
    enable_proxy_auth();
    std::lock_guard<std::mutex> lock(g_store.m);
    g_store.creds[key_of(proxy)] = std::make_pair(user, password);
}

void clear_proxy_credentials()
{
    std::lock_guard<std::mutex> lock(g_store.m);
    g_store.creds.clear();
}

void on_proxy_auth_required(std::function<void(const ProxyChallenge&)> handler)
{
    install();
    enable_proxy_auth();
    {
        std::lock_guard<std::mutex> lock(g_store.m);
        g_store.handler = std::move(handler);
    }
    if (!g_frame_hooked)
    {
        g_frame_hooked = true;
        dil::add_frame_task_hook(&deliver);
    }
}

} // namespace net
} // namespace dil
