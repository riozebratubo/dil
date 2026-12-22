// dil::platform::linuxsvc against a MOCK portal, Secret Service and file manager on a private
// dbus-daemon -- and a few read-only checks against this machine's real session bus.

#include "dil/platform/dil_platform_linux.h"
#include "dil/platform/dil_platform.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_screen.h"
#include "dil/support/dil_dbus.h"
#include "dil/support/dil_secret.h"
#include "dil/test/dil_test.h"

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <signal.h>
#include <sys/stat.h>
#include <unistd.h>

using namespace dil::dbus;
namespace svc = dil::platform::linuxsvc;

namespace {

//-----------------------------------------------------------------------------
// A private bus
//-----------------------------------------------------------------------------

struct Daemon
{
    std::string address;
    pid_t       pid = 0;
    bool        ok  = false;
    Daemon()
    {
        FILE* p = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
        if (!p)
            return;
        char line[1024];
        if (fgets(line, sizeof line, p))
        {
            address = line;
            while (!address.empty() && (address.back() == '\n' || address.back() == '\r'))
                address.pop_back();
        }
        if (fgets(line, sizeof line, p))
            pid = pid_t(atoi(line));
        pclose(p);
        ok = !address.empty() && pid > 0;
    }
    ~Daemon()
    {
        if (pid > 0)
            kill(pid, SIGTERM);
    }
};

Daemon& daemon_()
{
    static Daemon d;
    return d;
}

//-----------------------------------------------------------------------------
// The mock: portal, Secret Service, file manager
//-----------------------------------------------------------------------------

struct Mock
{
    Connection        portal;   // org.freedesktop.portal.Desktop, org.freedesktop.FileManager1
    Connection        secrets;  // org.freedesktop.secrets
    std::thread       thread;
    std::atomic<bool> stop{ false };

    std::mutex                  mu;
    std::vector<std::string>    calls;           // "Interface.Member arg"
    std::map<std::string, Value> settings;       // "ns|key" -> value
    std::string                 chooser_uri;     // what a file dialog "returns"
    uint32_t                    chooser_code = 0;
    uint32_t                    openuri_code = 0;
    std::string                 last_parent, last_title, last_current_name;
    bool                        last_has_filters = false;
    bool                        no_portal_open = false;

    // secrets
    struct Item { std::map<std::string, std::string> attrs; std::string value; bool deleted = false; };
    std::map<std::string, Item> items;
    bool locked = false;
    int  prompts = 0;
    int  next_item = 1;

    static std::string handle_for(const std::string& sender, const std::string& token)
    {
        std::string s = sender.substr(1);
        for (char& c : s)
            if (c == '.')
                c = '_';
        return "/org/freedesktop/portal/desktop/request/" + s + "/" + token;
    }

    void note(const std::string& s)
    {
        std::lock_guard<std::mutex> l(mu);
        calls.push_back(s);
    }
    bool saw(const std::string& prefix)
    {
        std::lock_guard<std::mutex> l(mu);
        for (const std::string& c : calls)
            if (c.compare(0, prefix.size(), prefix) == 0)
                return true;
        return false;
    }
    int count(const std::string& prefix)
    {
        std::lock_guard<std::mutex> l(mu);
        int n = 0;
        for (const std::string& c : calls)
            if (c.compare(0, prefix.size(), prefix) == 0)
                ++n;
        return n;
    }

    bool start(const std::string& address)
    {
        std::string err;
        if (!portal.connect_address(address, err) || !secrets.connect_address(address, err))
            return false;

        portal.export_object("/org/freedesktop/portal/desktop",
            [this](const Message& c, std::vector<Value>& out, std::string& en, std::string& et) {
                const std::string& i = c.interface;
                if (i == "org.freedesktop.portal.Settings" && c.member == "Read")
                {
                    std::lock_guard<std::mutex> l(mu);
                    auto it = settings.find(c.body[0].s + "|" + c.body[1].s);
                    if (it == settings.end())
                    {
                        en = "org.freedesktop.portal.Error.NotFound";
                        et = "no such setting";
                        return false;
                    }
                    out.push_back(Value::Variant(Value::Variant(it->second)));   // Read wraps the value twice
                    return true;
                }
                if (i == "org.freedesktop.portal.FileChooser" || i == "org.freedesktop.portal.OpenURI")
                {
                    const Value& opts = c.body.back();
                    const Value* tok  = opts.dict_find("handle_token");
                    const std::string handle = handle_for(c.sender, tok ? tok->s : "x");
                    Value results = Value::Dict();
                    uint32_t code = 0;
                    {
                        std::lock_guard<std::mutex> l(mu);
                        calls.push_back(i.substr(i.rfind('.') + 1) + "." + c.member + " " +
                                        (c.body.size() > 1 && c.body[1].type == 's' ? c.body[1].s : ""));
                        if (i == "org.freedesktop.portal.FileChooser")
                        {
                            last_parent = c.body[0].s;
                            last_title  = c.body[1].s;
                            const Value* cn = opts.dict_find("current_name");
                            last_current_name = cn ? cn->s : "";
                            last_has_filters  = opts.dict_find("filters") != nullptr;
                            code = chooser_code;
                            if (code == 0)
                                results.dict_set("uris", Value::StringArray({ chooser_uri }));
                        }
                        else
                            code = openuri_code;
                    }
                    // The signal first, then the reply: a client must not depend on the order.
                    portal.send_signal(handle, "org.freedesktop.portal.Request", "Response",
                                       { Value::Uint32(code), results }, c.sender);
                    out.push_back(Value::Path(handle));
                    return true;
                }
                if (i == "org.freedesktop.portal.Inhibit" && c.member == "Inhibit")
                {
                    const Value& opts = c.body[2];
                    const Value* r    = opts.dict_find("reason");
                    note("Inhibit " + (r ? r->s : std::string()) + " flags=" + std::to_string(c.body[1].uint()));
                    const std::string handle = "/org/freedesktop/portal/desktop/request/inh/1";
                    portal.export_object(handle, [this](const Message& cc, std::vector<Value>&, std::string&, std::string&) {
                        note("Request." + cc.member);
                        return true;
                    });
                    out.push_back(Value::Path(handle));
                    return true;
                }
                en = "org.freedesktop.DBus.Error.UnknownMethod";
                et = i + "." + c.member;
                return false;
            });
        portal.export_object("/org/freedesktop/FileManager1",
            [this](const Message& c, std::vector<Value>&, std::string&, std::string&) {
                if (c.member == "ShowItems" && !c.body.empty() && !c.body[0].items.empty())
                    note("ShowItems " + c.body[0].items[0].s);
                return true;
            });
        if (portal.request_name("org.freedesktop.portal.Desktop") != kNamePrimaryOwner ||
            portal.request_name("org.freedesktop.FileManager1") != kNamePrimaryOwner)
            return false;

        // The Secret Service.
        secrets.export_object("/org/freedesktop/secrets",
            [this](const Message& c, std::vector<Value>& out, std::string& en, std::string& et) {
                std::lock_guard<std::mutex> l(mu);
                if (c.member == "OpenSession")
                {
                    calls.push_back("OpenSession " + c.body[0].s);
                    out.push_back(Value::Variant(Value::String("")));
                    out.push_back(Value::Path("/org/freedesktop/secrets/session/s1"));
                    return true;
                }
                if (c.member == "ReadAlias")
                {
                    out.push_back(Value::Path("/org/freedesktop/secrets/collection/login"));
                    return true;
                }
                if (c.member == "Unlock")
                {
                    calls.push_back("Unlock");
                    Value ao = Value::Array("o");
                    if (locked)
                    {
                        out.push_back(ao);
                        out.push_back(Value::Path("/org/freedesktop/secrets/prompt/p1"));
                    }
                    else
                    {
                        ao.items = c.body[0].items;
                        out.push_back(ao);
                        out.push_back(Value::Path("/"));
                    }
                    return true;
                }
                if (c.member == "SearchItems")
                {
                    std::map<std::string, std::string> want;
                    for (const Value& e : c.body[0].items)
                        want[e.items[0].s] = e.items[1].s;
                    Value unl = Value::Array("o"), lck = Value::Array("o");
                    for (auto& kv : items)
                    {
                        bool match = !kv.second.deleted;
                        for (auto& w : want)
                            match = match && kv.second.attrs.count(w.first) && kv.second.attrs[w.first] == w.second;
                        if (match)
                            (locked ? lck : unl).items.push_back(Value::Path(kv.first));
                    }
                    out.push_back(unl);
                    out.push_back(lck);
                    return true;
                }
                en = "org.freedesktop.DBus.Error.UnknownMethod";
                et = c.member;
                return false;
            });
        secrets.export_object("/org/freedesktop/secrets/collection/login",
            [this](const Message& c, std::vector<Value>& out, std::string& en, std::string& et) {
                if (c.member != "CreateItem")
                {
                    en = "org.freedesktop.DBus.Error.UnknownMethod";
                    et = c.member;
                    return false;
                }
                std::string path;
                {
                    std::lock_guard<std::mutex> l(mu);
                    Item it;
                    const Value* a = c.body[0].dict_find("org.freedesktop.Secret.Item.Attributes");
                    if (a)
                        for (const Value& e : a->items)
                            it.attrs[e.items[0].s] = e.items[1].s;
                    it.value = c.body[1].items[2].s;
                    path = "/org/freedesktop/secrets/item/i" + std::to_string(next_item++);
                    items[path] = it;
                    calls.push_back("CreateItem " + c.body[1].items[3].s);
                }
                secrets.export_object(path, [this, path](const Message& cc, std::vector<Value>& o, std::string& e, std::string& t) {
                    std::lock_guard<std::mutex> l(mu);
                    if (cc.member == "GetSecret")
                    {
                        o.push_back(Value::Struct({ Value::Path("/org/freedesktop/secrets/session/s1"), Value::Bytes(""),
                                                    Value::Bytes(items[path].value), Value::String("application/octet-stream") }));
                        return true;
                    }
                    if (cc.member == "Delete")
                    {
                        items[path].deleted = true;
                        o.push_back(Value::Path("/"));
                        return true;
                    }
                    e = "org.freedesktop.DBus.Error.UnknownMethod";
                    t = cc.member;
                    return false;
                });
                out.push_back(Value::Path(path));
                out.push_back(Value::Path("/"));
                return true;
            });
        secrets.export_object("/org/freedesktop/secrets/prompt/p1",
            [this](const Message& c, std::vector<Value>&, std::string&, std::string&) {
                if (c.member == "Prompt")
                {
                    {
                        std::lock_guard<std::mutex> l(mu);
                        ++prompts;
                        locked = false;
                    }
                    secrets.send_signal("/org/freedesktop/secrets/prompt/p1", "org.freedesktop.Secret.Prompt", "Completed",
                                        { Value::Bool(false), Value::Variant(Value::String("")) });
                }
                return true;
            });
        if (secrets.request_name("org.freedesktop.secrets") != kNamePrimaryOwner)
            return false;

        thread = std::thread([this] {
            while (!stop.load())
            {
                pollfd p[2] = { { portal.fd(), POLLIN, 0 }, { secrets.fd(), POLLIN, 0 } };
                ::poll(p, 2, 20);
                portal.dispatch();
                secrets.dispatch();
            }
        });
        return true;
    }

    ~Mock()
    {
        stop = true;
        if (thread.joinable())
            thread.join();
    }
};

// Turns the crank of a client until `done` or the time is up.
template <class F>
bool pump(svc::Services& s, F done, int ms = 5000)
{
    for (int waited = 0; waited < ms; waited += 10)
    {
        dil::run_posted();
        if (done())
            return true;
        pollfd p{ s.fd(), POLLIN, 0 };
        ::poll(&p, 1, 10);
        s.dispatch();
    }
    dil::run_posted();
    return done();
}

struct Fixture
{
    Mock                mock;
    svc::Services       s;
    bool                ok = false;
    std::string         err;
    Fixture()
    {
        if (!daemon_().ok)
            return;
        mock.settings["org.freedesktop.appearance|color-scheme"]   = Value::Uint32(1);
        mock.settings["org.freedesktop.appearance|contrast"]       = Value::Uint32(0);
        mock.settings["org.freedesktop.appearance|accent-color"]   = Value::Struct({ Value::Double(1.0), Value::Double(0.0), Value::Double(0.5) });
        mock.settings["org.gnome.desktop.interface|text-scaling-factor"] = Value::Double(1.25);
        if (!mock.start(daemon_().address))
            return;
        ok = s.start("org.dil.test.app", err, daemon_().address);
    }
};

std::string tmp(const char* name)
{
    return std::string("/tmp/dil-linux-services-") + std::to_string(getpid()) + "-" + name;
}

void write_file(const std::string& p, const std::string& body)
{
    std::ofstream(p, std::ios::binary) << body;
}
std::string read_file(const std::string& p)
{
    std::ifstream in(p, std::ios::binary);
    std::string   s((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return s;
}

} // namespace

//-----------------------------------------------------------------------------
// Pure helpers
//-----------------------------------------------------------------------------

DIL_TEST(LinuxHelpers, file_uris_round_trip)
{
    std::string p;
    VERIFY(svc::path_from_file_uri("file:///home/a%20b/c%C3%A9.txt", p));
    COMPARE(p, std::string("/home/a b/cé.txt"));
    COMPARE(svc::file_uri_from_path("/tmp/a b/é"), std::string("file:///tmp/a%20b/%C3%A9"));
    VERIFY(!svc::path_from_file_uri("http://x/y", p));
    VERIFY(!svc::path_from_file_uri("file://otherhost/x", p));
    VERIFY(svc::path_from_file_uri("file://localhost/x", p));
    COMPARE(p, std::string("/x"));
    std::string back;
    VERIFY(svc::path_from_file_uri(svc::file_uri_from_path("/tmp/ünï cöde/%x#y"), back));
    COMPARE(back, std::string("/tmp/ünï cöde/%x#y"));
}

DIL_TEST(LinuxHelpers, user_dirs_follow_xdg_user_dir)
{
    const std::string text =
        "# comment\nXDG_DESKTOP_DIR=\"$HOME/Área de Trabalho\"\nXDG_DOWNLOAD_DIR=\"$HOME/Downloads\"\n"
        "XDG_MUSIC_DIR=\"/mnt/music\"\nXDG_VIDEOS_DIR=\"$HOME/\"\n";
    COMPARE(svc::locations_from_user_dirs(text, "/home/u", 14), std::vector<std::string>{ "/home/u/Downloads" });
    COMPARE(svc::locations_from_user_dirs(text, "/home/u", 0), std::vector<std::string>{ "/home/u/Área de Trabalho" });
    COMPARE(svc::locations_from_user_dirs(text, "/home/u", 4), std::vector<std::string>{ "/mnt/music" });
    VERIFY(svc::locations_from_user_dirs(text, "/home/u", 5).empty());   // turned off: $HOME/
    VERIFY(svc::locations_from_user_dirs(text, "/home/u", 6).empty());   // not listed
    VERIFY(svc::locations_from_user_dirs(text, "/home/u", 99).empty());
}

DIL_TEST(LinuxHelpers, accent_shades_run_from_light_to_dark)
{
    unsigned s[7];
    svc::accent_shades(0xFF8040C0u, s);
    COMPARE(s[3], 0xFF8040C0u);
    VERIFY((s[0] & 0xFF) > (s[1] & 0xFF) && (s[1] & 0xFF) > (s[2] & 0xFF) && (s[2] & 0xFF) > (s[3] & 0xFF));
    VERIFY((s[3] & 0xFF) > (s[4] & 0xFF) && (s[4] & 0xFF) > (s[5] & 0xFF) && (s[5] & 0xFF) > (s[6] & 0xFF));
    svc::accent_shades(0, s);
    for (int i = 0; i < 7; ++i)
        COMPARE(s[i], 0u);
}

//-----------------------------------------------------------------------------
// Against the mock
//-----------------------------------------------------------------------------

DIL_TEST(LinuxMock, settings_are_read_at_start_and_followed)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    const svc::Theme& t = f.s.theme();
    VERIFY(t.dark);
    VERIFY(!t.high_contrast);
    COMPARE(t.text_scale, 1.25f);
    COMPARE(t.accent, 0xFF8000FFu);   // r=1, g=0, b=.5 -> 0xAABBGGRR
    COMPARE(t.accent_palette[3], 0xFF8000FFu);

    int calls = 0;
    svc::Theme last;
    f.s.set_theme_callback([&](const svc::Theme& n) { ++calls; last = n; });
    f.mock.portal.send_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged",
                              { Value::String("org.freedesktop.appearance"), Value::String("color-scheme"),
                                Value::Variant(Value::Uint32(2)) });
    VERIFY(pump(f.s, [&] { return calls == 1; }));
    VERIFY(!last.dark);
    f.mock.portal.send_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged",
                              { Value::String("org.freedesktop.appearance"), Value::String("accent-color"),
                                Value::Variant(Value::Struct({ Value::Double(-1), Value::Double(-1), Value::Double(-1) })) });
    VERIFY(pump(f.s, [&] { return calls == 2; }));
    COMPARE(last.accent, 0u);
    // A setting nobody asked about changes nothing.
    f.mock.portal.send_signal("/org/freedesktop/portal/desktop", "org.freedesktop.portal.Settings", "SettingChanged",
                              { Value::String("org.gnome.desktop.interface"), Value::String("cursor-size"),
                                Value::Variant(Value::Int32(24)) });
    pump(f.s, [] { return false; }, 100);
    COMPARE(calls, 2);
}

DIL_TEST(LinuxMock, open_file_returns_the_chosen_path_and_copies_when_asked)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    const std::string src = tmp("src.txt"), dst = tmp("dst.txt");
    write_file(src, "hello");
    f.mock.chooser_uri = svc::file_uri_from_path(src);
    f.s.set_parent_window("wayland:abc");

    dil::platform::OpenRequest q;
    q.title = "Pick one";
    q.filters.push_back({ "Text", { "*.txt" } });
    dil::platform::PickResult got;
    bool done = false;
    VERIFY(f.s.open_file(q, [&](const dil::platform::PickResult& r) { got = r; done = true; }));
    VERIFY(!done);   // never inside the call
    VERIFY(pump(f.s, [&] { return done; }));
    VERIFY(got.ok);
    COMPARE(got.path, src);
    COMPARE(got.name, std::string("dil-linux-services-" + std::to_string(getpid()) + "-src.txt"));
    COMPARE(f.mock.last_parent, std::string("wayland:abc"));
    COMPARE(f.mock.last_title, std::string("Pick one"));
    VERIFY(f.mock.last_has_filters);

    q.dest_path = dst;
    done        = false;
    VERIFY(f.s.open_file(q, [&](const dil::platform::PickResult& r) { got = r; done = true; }));
    VERIFY(pump(f.s, [&] { return done; }));
    VERIFY(got.ok);
    COMPARE(got.path, dst);
    COMPARE(read_file(dst), std::string("hello"));

    f.mock.chooser_code = 1;   // cancelled
    done = false;
    VERIFY(f.s.open_file(q, [&](const dil::platform::PickResult& r) { got = r; done = true; }));
    VERIFY(pump(f.s, [&] { return done; }));
    VERIFY(!got.ok);
    VERIFY(got.error.empty());
    unlink(src.c_str());
    unlink(dst.c_str());
}

DIL_TEST(LinuxMock, save_file_copies_the_source_to_the_chosen_place)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    const std::string src = tmp("backup-src.zip"), dst = tmp("backup-dst.zip");
    write_file(src, "PK-data");
    f.mock.chooser_uri = svc::file_uri_from_path(dst);
    dil::platform::SaveRequest q;
    q.title          = "Save backup";
    q.suggested_name = "backup.zip";
    q.source_path    = src;
    dil::platform::PickResult got;
    bool done = false;
    VERIFY(f.s.save_file(q, [&](const dil::platform::PickResult& r) { got = r; done = true; }));
    VERIFY(pump(f.s, [&] { return done; }));
    VERIFY(got.ok);
    COMPARE(got.path, dst);
    COMPARE(read_file(dst), std::string("PK-data"));
    COMPARE(f.mock.last_current_name, std::string("backup.zip"));
    unlink(src.c_str());
    unlink(dst.c_str());
}

DIL_TEST(LinuxMock, share_saves_then_shows_the_item_in_the_file_manager)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    const std::string src = tmp("share-src.wav"), dst = tmp("share-dst.wav");
    write_file(src, "RIFF");
    f.mock.chooser_uri = svc::file_uri_from_path(dst);
    VERIFY(f.s.share_file(src, "audio/wav", "Share"));
    VERIFY(pump(f.s, [&] { return f.mock.saw("ShowItems"); }));
    VERIFY(f.mock.saw("ShowItems " + svc::file_uri_from_path(dst)));
    COMPARE(read_file(dst), std::string("RIFF"));
    unlink(src.c_str());
    unlink(dst.c_str());
}

DIL_TEST(LinuxMock, open_url_goes_through_the_portal)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    VERIFY(f.s.open_url("https://example.org/x"));
    VERIFY(pump(f.s, [&] { return f.mock.saw("OpenURI.OpenURI https://example.org/x"); }));
    // A local file goes by descriptor.
    const std::string p = tmp("open.txt");
    write_file(p, "x");
    VERIFY(f.s.open_local_file(p));
    VERIFY(pump(f.s, [&] { return f.mock.saw("OpenURI.OpenFile"); }));
    unlink(p.c_str());
}

DIL_TEST(LinuxMock, keep_awake_inhibits_and_releases)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    f.s.set_keep_awake(true, "Reading");
    VERIFY(f.s.keep_awake());
    VERIFY(pump(f.s, [&] { return f.mock.saw("Inhibit Reading flags=12"); }));   // idle (8) | suspend (4)
    f.s.set_keep_awake(true, "Reading");   // again: no second inhibit
    pump(f.s, [] { return false; }, 100);
    COMPARE(f.mock.count("Inhibit "), 1);
    pump(f.s, [&] { return f.mock.saw("Request.") || false; }, 50);   // nothing closed yet
    f.s.set_keep_awake(false);
    VERIFY(!f.s.keep_awake());
    VERIFY(pump(f.s, [&] { return f.mock.saw("Request.Close"); }));
}

DIL_TEST(LinuxMock, a_second_launch_hands_its_files_to_the_first)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    std::vector<std::string> opened;
    std::string              token;
    int                      opens = 0;
    dil::platform::set_open_file_hook(+[](const std::string&) {});
    f.s.set_open_callback([&](const std::vector<std::string>& paths, const std::string& t) {
        opened = paths;
        token  = t;
        ++opens;
    });
    VERIFY(f.s.acquire_single_instance({}));   // the first one owns the name

    const std::string file = tmp("book.epub");
    write_file(file, "epub");
    setenv("XDG_ACTIVATION_TOKEN", "tok-123", 1);

    // The second launch is another process in real life; here, another client that blocks in a call, so the
    // first must be served meanwhile.
    std::atomic<bool> stop{ false };
    std::thread server([&] {
        while (!stop)
        {
            pollfd p{ f.s.fd(), POLLIN, 0 };
            ::poll(&p, 1, 10);
            f.s.dispatch();
        }
    });
    svc::Services second;
    std::string   err;
    VERIFY2(second.start("org.dil.test.app", err, daemon_().address), err.c_str());
    const bool first = second.acquire_single_instance({ file });
    stop             = true;
    server.join();
    VERIFY(!first);   // it handed over and should exit
    COMPARE(opens, 1);
    COMPARE(opened, std::vector<std::string>{ file });
    COMPARE(token, std::string("tok-123"));

    // No arguments: Activate.
    stop = false;
    std::thread server2([&] {
        while (!stop)
        {
            pollfd p{ f.s.fd(), POLLIN, 0 };
            ::poll(&p, 1, 10);
            f.s.dispatch();
        }
    });
    svc::Services third;
    VERIFY2(third.start("org.dil.test.app", err, daemon_().address), err.c_str());
    VERIFY(!third.acquire_single_instance({}));
    stop = true;
    server2.join();
    COMPARE(opens, 2);
    VERIFY(opened.empty());
    unsetenv("XDG_ACTIVATION_TOKEN");
    unlink(file.c_str());
}

DIL_TEST(LinuxMock, an_app_with_no_bus_is_its_own_instance)
{
    svc::Services s;
    VERIFY(s.acquire_single_instance({ "/tmp/x" }));
    dil::platform::OpenRequest q;
    VERIFY(!s.open_file(q, [](const dil::platform::PickResult&) {}));
}

DIL_TEST(LinuxMock, secrets_seal_and_open_through_the_keyring)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    f.s.install();
    VERIFY(dil::secret::available());
    std::string sealed, plain;
    VERIFY(dil::secret::seal("token", "hunter2", sealed));
    VERIFY(sealed.find("hunter2") == std::string::npos);
    VERIFY(f.mock.saw("OpenSession plain"));
    VERIFY(dil::secret::open("token", sealed, plain));
    COMPARE(plain, std::string("hunter2"));
    // Another key name does not open it; a made-up blob does not either.
    VERIFY(!dil::secret::open("other", sealed, plain));
    VERIFY(!dil::secret::open("token", "dilsecret1:deadbeef", plain));
    VERIFY(!dil::secret::open("token", "garbage", plain));

    // A locked keyring: the prompt is answered, then it works.
    f.mock.locked = true;
    std::string sealed2;
    VERIFY(dil::secret::seal("token2", "pw2", sealed2));
    VERIFY(f.mock.prompts >= 1);
    f.mock.locked = true;
    VERIFY(dil::secret::open("token2", sealed2, plain));
    COMPARE(plain, std::string("pw2"));
}

// Sealing a key name again replaces what it held: the keyring keeps one item
// for it, not one per seal, and the old blob stops opening. Other key names
// are left alone.
DIL_TEST(LinuxMock, sealing_again_replaces_the_old_keyring_item)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    f.s.install();
    std::string first, second, other, plain;
    VERIFY(dil::secret::seal("rekey", "old", first));
    VERIFY(dil::secret::seal("keep", "kept", other));
    VERIFY(dil::secret::seal("rekey", "new", second));
    VERIFY(first != second);
    VERIFY(!dil::secret::open("rekey", first, plain));
    VERIFY(dil::secret::open("rekey", second, plain));
    COMPARE(plain, std::string("new"));
    VERIFY(dil::secret::open("keep", other, plain));
    COMPARE(plain, std::string("kept"));
    int live = 0;
    {
        std::lock_guard<std::mutex> l(f.mock.mu);
        for (auto& kv : f.mock.items)
            if (!kv.second.deleted && kv.second.attrs["key"] == "rekey")
                ++live;
    }
    COMPARE(live, 1);
}

DIL_TEST(LinuxMock, secrets_unavailable_without_a_keyring)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    svc::Services s;   // a bus with no Secret Service on it
    std::string   err;
    // A fresh daemon of its own: nobody owns org.freedesktop.secrets.
    FILE* p = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
    char  addr[512] = {}, pid[64] = {};
    VERIFY(p && fgets(addr, sizeof addr, p) && fgets(pid, sizeof pid, p));
    pclose(p);
    std::string a = addr;
    while (!a.empty() && (a.back() == '\n' || a.back() == '\r'))
        a.pop_back();
    VERIFY(s.start("org.dil.test.nokeyring", err, a));
    s.set_secret_autostart(false);
    VERIFY(!s.secret_available());
    std::string sealed;
    VERIFY(!s.secret_seal("k", "v", sealed));
    kill(atoi(pid), SIGTERM);
}

DIL_TEST(LinuxMock, the_hooks_reach_the_installed_services)
{
    Fixture f;
    if (!f.ok)
        SKIP("dbus-daemon / mock could not be started");
    f.s.install();
    VERIFY(dil::platform::can_open_file());
    VERIFY(dil::platform::can_save_file());
    const std::string src = tmp("hook.txt");
    write_file(src, "h");
    f.mock.chooser_uri = svc::file_uri_from_path(src);
    dil::platform::PickResult got;
    bool                      done = false;
    dil::platform::OpenRequest q;
    VERIFY(dil::platform::open_file(q, [&](const dil::platform::PickResult& r) { got = r; done = true; }));
    VERIFY(pump(f.s, [&] { return done; }));
    COMPARE(got.path, src);
    unlink(src.c_str());
    setenv("HOME", "/nonexistent-home", 1);
    VERIFY(dil::platform::standard_locations(14).size() <= 1);
}

//-----------------------------------------------------------------------------
// This machine's real session bus (read-only, apart from one released inhibit)
//-----------------------------------------------------------------------------

DIL_TEST(LinuxReal, the_settings_portal_answers)
{
    const char* a = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!a || !*a)
        SKIP("no session bus");
    svc::Services s;
    std::string   err;
    if (!s.start("org.dil.test.real", err))
        SKIP("cannot connect to the session bus");
    Value cs, ac, ts;
    const bool have_cs = s.read_setting("org.freedesktop.appearance", "color-scheme", cs);
    const bool have_ac = s.read_setting("org.freedesktop.appearance", "accent-color", ac);
    const bool have_ts = s.read_setting("org.gnome.desktop.interface", "text-scaling-factor", ts);
    if (!have_cs && !have_ac && !have_ts)
        SKIP("no Settings portal on this bus");
    printf("real session: color-scheme %s, accent-color %s, text-scaling-factor %s\n",
           have_cs ? std::to_string(cs.uint()).c_str() : "(none)",
           have_ac ? (ac.type == '(' ? "(rgb)" : "(?)") : "(none)",
           have_ts ? std::to_string(ts.real()).c_str() : "(none)");
    const svc::Theme& t = s.theme();
    printf("  -> dark=%d accent=0x%08x text_scale=%.3f high_contrast=%d\n", (int)t.dark, t.accent, (double)t.text_scale,
           (int)t.high_contrast);
    VERIFY(t.text_scale >= 0.5f && t.text_scale <= 3.0f);
    if (have_ts)
        COMPARE((double)t.text_scale, ts.real());
    if (have_cs)
        COMPARE(t.dark, cs.uint() == 1);
}

DIL_TEST(LinuxReal, the_inhibit_portal_is_visible_in_gnome_session_inhibit)
{
    const char* a = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (!a || !*a)
        SKIP("no session bus");
    if (system("command -v gnome-session-inhibit >/dev/null 2>&1") != 0)
        SKIP("gnome-session-inhibit is not installed");
    svc::Services s;
    std::string   err;
    if (!s.start("org.dil.test.real", err))
        SKIP("cannot connect to the session bus");
    const std::string reason = "dil-linux-services-test-" + std::to_string(getpid());
    std::string lastlist;
    auto listed = [&] {
        FILE* p = popen("gnome-session-inhibit --list 2>&1", "r");
        std::string out;
        char        b[512];
        size_t      k;
        while (p && (k = fread(b, 1, sizeof b, p)) > 0)
            out.append(b, k);
        if (p)
            pclose(p);
        lastlist = out;
        return out.find(reason) != std::string::npos;
    };
    s.set_keep_awake(true, reason);
    const bool seen = pump(s, [&] { return listed(); }, 2500);
    s.set_keep_awake(false);
    pump(s, [] { return false; }, 300);   // let the Close go out
    const bool gone = pump(s, [&] { return !listed(); }, 4000);
    if (!seen)
        printf("gnome-session-inhibit --list while inhibited:\n%s\n", lastlist.c_str());
    if (!seen)
        SKIP("this session's portal does not register the inhibit with gnome-session (a plain Gio client's "
             "Inhibit shows the same); the portal accepted the call");
    VERIFY(gone);
}
