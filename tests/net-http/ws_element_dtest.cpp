// WebSocket { } -- ws_element.dil driven headless through
// dil::test::Screen<T>, over the preview's own WebSocket (WinHTTP's), against
// tests/net-http/ws_server.py.
//
//   .\tests\net-http\ws-element-test.ps1      (starts ws_server.py itself)

#include "ws_element.dil.h"
#include "theme.dil.h"

#include "dil/net/dil_net_ws.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <string>

using dil::test::Screen;

namespace {

// Real time between frames: the answers come back off the socket's threads.
bool settle(Screen<ui::WsElement>& s, const std::function<bool()>& done, int ms = 3000)
{
    const bool ok = dil::test::wait_until(
        [&] {
            s.frame();
            return done();
        },
        ms);
    s.frames(2);
    return ok;
}

} // namespace

DIL_TEST(WsElement, open_send_receive_close)
{
    Screen<ui::WsElement> s;
    s.frames(2);

    EXPECT2(s->fn_statusNow() == 3, "closed until active");
    EXPECT2(s->opens() == 0, "nothing opened yet");

    s->fn_start(dil::Ctx{});
    s.frames(1);
    EXPECT2(s->fn_statusNow() == 0, "connecting the moment active went true");

    // onOpened sends "hello from dil"; the echo comes back as a message.
    VERIFY(settle(s, [&] { return s->received() >= 1; }));
    COMPARE(s->opens(), 1);
    COMPARE(s->last(), std::string("hello from dil"));
    COMPARE(s->fn_statusNow(), 1);
    COMPARE(s->lastStatus(), std::string("open"));

    VERIFY(s->fn_say(dil::Ctx{}, "again"));
    VERIFY(settle(s, [&] { return s->received() >= 2; }));
    COMPARE(s->last(), std::string("again"));

    // Bytes are base64 in DIL: "AAEC" is 00 01 02.
    VERIFY(s->fn_sayBytes(dil::Ctx{}, "AAEC"));
    VERIFY(settle(s, [&] { return s->last().rfind("binary:", 0) == 0; }));
    COMPARE(s->last(), std::string("binary:AAEC"));

    s->fn_stop(dil::Ctx{});
    VERIFY(settle(s, [&] { return s->closes() >= 1; }));
    COMPARE(s->code(), 1000);
    COMPARE(s->lastStatus(), std::string("closed"));
    COMPARE(s->errors(), std::string());
    VERIFY(!s->fn_say(dil::Ctx{}, "too late"));
}

DIL_TEST(WsElement, url_change_reconnects_and_errors_report)
{
    Screen<ui::WsElement> s;
    s.frames(2);
    s->set_target("ws://127.0.0.1:18190/reject");
    s->fn_start(dil::Ctx{});
    VERIFY(settle(s, [&] { return s->closes() >= 1; }));
    COMPARE(s->fn_statusNow(), 4);   // error
    COMPARE(s->lastStatus(), std::string("error"));
    VERIFY(!s->errors().empty());

    // A new url while active: a new connection.
    s->set_target("ws://127.0.0.1:18190/echo");
    VERIFY(settle(s, [&] { return s->received() >= 1; }));
    COMPARE(s->opens(), 1);
    COMPARE(s->fn_statusNow(), 1);
}

DIL_TEST(WsElement, leaving_the_screen_closes)
{
    // The screens of the tests before this one, closed by now.
    VERIFY(dil::test::wait_until([&] { return dil::net::ws::open_count() == 0; }, 3000));
    const int before = dil::net::ws::open_count();
    {
        Screen<ui::WsElement> s;
        s.frames(2);
        s->fn_start(dil::Ctx{});
        VERIFY(settle(s, [&] { return s->received() >= 1; }));
        COMPARE(dil::net::ws::open_count(), before + 1);
    }
    VERIFY(dil::test::wait_until([&] { return dil::net::ws::open_count() == before; }, 3000));
}
