// What other apps hand this one: links that open it, and
// what is shared to it. Platform-free: each host delivers what its system gave
// it, and the app (or the `Inbound { }` element) listens.
//
//     dil_app(... LINKS myapp: https://example.com/app     # what opens the app
//                 SHARE_IN text/plain image/*)              # what it takes from a share sheet
//
//     dil::platform::add_link_listener([](const std::string& url) { ... });
//     dil::platform::add_share_listener([](const dil::platform::Shared& s) { ... });
//
// Everything runs on the frame thread. What arrives before anything listens is
// kept and handed to the first listener -- the link that started the app
// included, which launch_url() also reads at any time.
#pragma once

#include <functional>
#include <string>
#include <vector>

namespace dil {
namespace platform {

// One share: text (and a subject, from apps that send one), and files, copied
// where the app can read them (Android's content:// streams into the cache, an
// iOS share extension's items into the app group's container), with their
// MIME types in the same order.
struct Shared
{
    std::string              text;
    std::string              subject;
    std::vector<std::string> files;
    std::vector<std::string> mime_types;
};

// The link that started the app ("" when nothing did).
std::string launch_url();

int  add_link_listener(std::function<void(const std::string& url)> fn);
void remove_link_listener(int id);
int  add_share_listener(std::function<void(const Shared&)> fn);
void remove_share_listener(int id);

//-----------------------------------------------------------------------------
// For hosts
//-----------------------------------------------------------------------------

// A link arrived; `at_launch` when it is what started the app.
void deliver_link(const std::string& url, bool at_launch = false);
void deliver_shared(const Shared& s);

// The schemes LINKS declared ("myapp"), registered by install_links() -- the
// generated table, gen/dil_links.cpp -- and whether a command-line argument is
// one of their links rather than a file.
void set_link_schemes(const char* const* schemes, int count);
const std::vector<std::string>& link_schemes();
bool is_link(const std::string& arg);
void install_links();

// What every host calls before dil_main() when the app declares LINKS or
// SHARE_IN (DIL_INBOUND): the schemes, and on Android the queue the
// trampoline activity fills, drained now (what started the app) and each time
// the app comes back to the front.
void inbound_host_start();

// iOS (dil_inbound_ios.mm): a URL the app was opened with that is the share
// extension's hand-off (<bundle id>-dilshare://share) is taken here -- true --
// rather than delivered as a link; and each return to the front looks for
// shares the extension left.
bool inbound_open_url(const std::string& url);
void inbound_resume();

} // namespace platform
} // namespace dil
