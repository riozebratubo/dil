// DILdbg end to end: the real screen and engine, the
// real lldb-dap, the calculator's debug build. What the panels would show is
// read from the Dbg global the screen binds to.
#include "dildbg.dil.h"

#include "dil/debugger/src/dildbg_engine.h"
#include "dil/debugger/src/dildbg_inspect.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <winsock2.h>
#include <windows.h>

#include <chrono>
#include <cstdlib>
#include <fstream>
#include <string>
#include <thread>

namespace {

const std::string kRepo = DIL_REPO;

bool exists(const std::string& p)
{
    std::ifstream f(p);
    return f.good();
}

// The failure message of a wait, worked out after it (as an argument beside
// the wait it could be worked out before).
#define WAIT_FOR(cond_expr, msg_expr)                    \
    do                                                   \
    {                                                    \
        const bool        dil_ok_  = (cond_expr);        \
        const std::string dil_msg_ = (msg_expr);         \
        DIL_VERIFY2(dil_ok_, dil_msg_.c_str());          \
    } while (0)

template <class S>
bool pump_until(S& s, const std::function<bool()>& done, int ms)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    while (std::chrono::steady_clock::now() < end)
    {
        s.frame();
        if (done())
            return true;
        std::this_thread::sleep_for(std::chrono::milliseconds(15));
    }
    s.frame();
    return done();
}

std::string output_text()
{
    std::string t;
    for (const ui::LogLine& l : ui::Dbg::output())
        t += l.text + "\n";
    for (const ui::LogLine& l : ui::Dbg::console())
        t += "[console] " + l.text + "\n";
    return t;
}

const ui::VarNode* child(const ui::VarNode& v, const std::string& name)
{
    for (const ui::VarNode& c : v.children)
        if (c.name == name)
            return &c;
    return nullptr;
}

std::string dump_vars(const std::vector<ui::VarNode>& vs, int depth = 0)
{
    std::string s;
    for (const ui::VarNode& v : vs)
    {
        s += std::string((size_t)depth * 2, ' ') + v.name + " = " + v.value + " [" + v.key + "]\n";
        s += dump_vars(v.children, depth + 1);
    }
    return s;
}

// The debug build's window: by the exe it belongs to, not by its title, which
// Windows' own Calculator shares.
HWND calculator_window()
{
    HWND w = nullptr;
    EnumWindows(
        [](HWND h, LPARAM out) -> BOOL {
            if (!IsWindowVisible(h) || GetWindow(h, GW_OWNER))
                return TRUE;
            DWORD pid = 0;
            GetWindowThreadProcessId(h, &pid);
            HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid);
            if (!p)
                return TRUE;
            wchar_t path[MAX_PATH * 2] = {};
            DWORD   n = MAX_PATH * 2;
            const bool ok = QueryFullProcessImageNameW(p, 0, path, &n);
            CloseHandle(p);
            const std::wstring exe = ok ? std::wstring(path, n) : std::wstring();
            if (exe.size() > 40 && exe.find(L"calculator-win64-debug\\calculator.exe") != std::wstring::npos)
            {
                *(HWND*)out = h;
                return FALSE;
            }
            return TRUE;
        },
        (LPARAM)&w);
    return w;
}

// A click at (fx, fy) of the calculator's client area, posted (the posted
// driver of tools/multiwindow/drive-posted.ps1: no real mouse, nothing else on
// the desktop is touched), the press and the release apart as a hand's are.
bool click_calculator(float fx, float fy)
{
    HWND w = calculator_window();
    if (!w)
        return false;
    RECT r;
    GetClientRect(w, &r);
    const LPARAM at = MAKELPARAM((int)((r.right - r.left) * fx), (int)((r.bottom - r.top) * fy));
    PostMessageW(w, WM_MOUSEMOVE, 0, at);
    PostMessageW(w, WM_LBUTTONDOWN, MK_LBUTTON, at);
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    PostMessageW(w, WM_LBUTTONUP, 0, at);
    return true;
}

} // namespace

DIL_TEST(Dildbg, windows_session_on_the_calculator)
{
    const std::string calc   = kRepo + "/samples/calculator";
    const std::string exe    = kRepo + "/out/calculator-win64-debug/calculator.exe";
    const std::string lldb   = kRepo + "/dil/third_party/lldb/bin/lldb-dap.exe";
    if (!exists(exe) || !exists(lldb))
        DIL_SKIP("needs out/calculator-win64-debug (build.ps1 samples\calculator -Platform windows -Debug) "
                 "and dil/third_party/lldb (tools/dil-debugger/fetch_llvm.sh)");

    dil::test::ScreenOptions o;
    o.width  = 1440;
    o.height = 900;
    o.scale  = 1.0f;
    dil::test::Screen<ui::Dildbg> s(o);

    dildbg::open_project(calc);
    DIL_COMPARE(ui::Dbg::projectName(), std::string("calculator"));
    DIL_VERIFY(!ui::Dbg::files().empty());
    dildbg::set_platform(0);
    dildbg::set_skip_build(true);
    dildbg::clear_breakpoints();
    dildbg::open_file(calc + "/calc_key.dil", 0);
    DIL_COMPARE(ui::Dbg::fileName(), std::string("calc_key.dil"));
    DIL_VERIFY(ui::Dbg::lines().size() > 200);
    dildbg::toggle_breakpoint(233);   // text: key.face
    DIL_COMPARE(ui::Dbg::markers().size(), (size_t)1);

    // ---- a binding's breakpoint --------------------------------------------
    dildbg::run();
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::state() == 4 && ui::Dbg::currentLine() > 0 && !ui::Dbg::frames().empty(); }, 120000), ui::Dbg::status());
    DIL_COMPARE(ui::Dbg::currentLine(), 233);
    DIL_COMPARE(ui::Dbg::fileName(), std::string("calc_key.dil"));
    const auto& frames = ui::Dbg::frames();
    DIL_VERIFY(!frames.empty());
    DIL_COMPARE(frames[0].name, std::string("CalcKey › caption.text  (binding)"));
    DIL_COMPARE(frames[0].location, std::string("calc_key.dil:233"));
    // Just my code: no frame of the runtime is listed by name.
    for (const ui::FrameRow& f : frames)
        DIL_VERIFY2(f.name.find("dil::") == std::string::npos, f.name.c_str());

    // The locals, opened by the screen; `this` shown as `self`.
    WAIT_FOR(pump_until(s, [] {
        const auto& v = ui::Dbg::variables();
        return !v.empty() && child(v[0], "self") != nullptr;
    }, 20000), dump_vars(ui::Dbg::variables()));
    DIL_VERIFY2(s.find("text:'▾ Locals'").valid(), "the Locals scope is open in the tree");

    // self's DIL properties, by name (the .dilmap through dil_lldb.py).
    dildbg::expand_variable("Locals/self");
    WAIT_FOR(pump_until(s, [] {
        const ui::VarNode* self = child(ui::Dbg::variables()[0], "self");
        return self && child(*self, "label") != nullptr;
    }, 20000), dump_vars(ui::Dbg::variables()));
    const ui::VarNode* label = child(*child(ui::Dbg::variables()[0], "self"), "label");
    DIL_COMPARE(label->value, std::string("\"AC\""));

    // A watch written as DIL: `label` is the component's property.
    dildbg::add_watch("label");
    DIL_VERIFY(pump_until(s, [] { return !ui::Dbg::watches().empty() && !ui::Dbg::watches()[0].value.empty(); }, 20000));
    DIL_COMPARE(ui::Dbg::watches()[0].value, std::string("\"AC\""));
    dildbg::remove_watch(0);

    // ---- a step ---------------------------------------------------------------
    const int before = ui::Dbg::stopSerial();
    dildbg::step_over();
    DIL_VERIFY(pump_until(s, [before] { return ui::Dbg::state() == 4 && ui::Dbg::stopSerial() > before; }, 30000));
    DIL_COMPARE(ui::Dbg::currentLine(), 234);

    // ---- a key handler, hit by a click on the calculator --------------------
    dildbg::clear_breakpoints();
    dildbg::open_file(calc + "/calc_key.dil", 0);
    dildbg::toggle_breakpoint(244);   // onPressed: key.rippleX = x
    dildbg::resume();
    DIL_VERIFY(pump_until(s, [] { return ui::Dbg::state() == 3; }, 10000));
    pump_until(s, [] { return false; }, 1500);   // let it draw its keys
    const int before_click = ui::Dbg::stopSerial();
    DIL_VERIFY2(calculator_window() != nullptr, "the calculator's window");
    // The keypad fills the lower part of the window: points over it until a
    // key's onPressed stops the program.
    bool hit = false;
    for (float fy : { 0.85f, 0.75f, 0.65f, 0.55f })
        for (float fx : { 0.2f, 0.45f, 0.7f })
            if (!hit)
            {
                click_calculator(fx, fy);
                hit = pump_until(s, [before_click] { return ui::Dbg::state() == 4 && ui::Dbg::stopSerial() > before_click; }, 1500);
            }
    WAIT_FOR(hit || pump_until(s, [before_click] { return ui::Dbg::state() == 4 && ui::Dbg::stopSerial() > before_click; }, 10000),
             ui::Dbg::status());
    DIL_COMPARE(ui::Dbg::currentLine(), 244);
    DIL_COMPARE(ui::Dbg::frames()[0].name, std::string("CalcKey › area.onPressed"));
    // The handler's parameters by their DIL names: p_x is x.
    WAIT_FOR(pump_until(s, [] {
        const auto& v = ui::Dbg::variables();
        return !v.empty() && child(v[0], "x") != nullptr;
    }, 20000), dump_vars(ui::Dbg::variables()));

    // ---- a property's change (D8): a breakpoint on CalcKey's setter for it ------
    dildbg::clear_breakpoints();
    dildbg::break_on_change("CalcKey.rippleY");
    const int before_change = ui::Dbg::stopSerial();
    dildbg::resume();
    DIL_VERIFY(pump_until(s, [] { return ui::Dbg::state() == 3; }, 10000));
    pump_until(s, [] { return false; }, 500);
    bool changed = false;
    for (float fy : { 0.85f, 0.75f, 0.65f, 0.55f })
        for (float fx : { 0.2f, 0.45f, 0.7f })
            if (!changed)
            {
                click_calculator(fx, fy);
                changed = pump_until(s, [before_change] { return ui::Dbg::state() == 4 && ui::Dbg::stopSerial() > before_change; }, 1500);
            }
    WAIT_FOR(changed, ui::Dbg::status());
    // The setter is scaffolding, hidden: what is listed first, with the arrow,
    // is the .dil line that wrote the property.
    DIL_COMPARE(ui::Dbg::frames()[0].name, std::string("CalcKey › area.onPressed"));
    DIL_COMPARE(ui::Dbg::currentLine(), 245);   // key.rippleY = y

    // ---- stop -------------------------------------------------------------------
    dildbg::stop();
    DIL_VERIFY(pump_until(s, [] { return ui::Dbg::state() == 5; }, 20000));
    dildbg::clear_breakpoints();
}

// The live inspector, connected once the app runs, and a hot
// reload -- the state taken, the app built and started again, the state given
// back. Needs the same debug build and lldb-dap as the session above; the
// reload rebuilds it (build.ps1 -Debug), which takes a while.
DIL_TEST(Dildbg, inspector_and_hot_reload_on_the_calculator)
{
    const std::string calc = kRepo + "/samples/calculator";
    const std::string exe  = kRepo + "/out/calculator-win64-debug/calculator.exe";
    const std::string lldb = kRepo + "/dil/third_party/lldb/bin/lldb-dap.exe";
    if (!exists(exe) || !exists(lldb))
        DIL_SKIP("needs out/calculator-win64-debug and dil/third_party/lldb");

    dil::test::ScreenOptions o;
    o.width  = 1440;
    o.height = 900;
    o.scale  = 1.0f;
    dil::test::Screen<ui::Dildbg> s(o);

    dildbg::open_project(calc);
    dildbg::set_platform(0);
    dildbg::set_skip_build(true);
    dildbg::clear_breakpoints();
    dildbg::run();
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::state() == 3; }, 120000), ui::Dbg::status());

    // ---- the inspector ------------------------------------------------------------
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::inspConnected() && !ui::Dbg::inspTree().empty(); }, 30000),
             output_text());
    const ui::InspNode& root = ui::Dbg::inspTree()[0];
    DIL_VERIFY2(root.label.find("Calculator") == 0, root.label.c_str());
    DIL_VERIFY(!root.children.empty());
    dildbg::inspect_select(root.node);
    WAIT_FOR(pump_until(s, [] { return !ui::Dbg::inspProps().empty(); }, 10000), ui::Dbg::status());
    bool has_echo = false;
    for (const ui::InspProp& p : ui::Dbg::inspProps())
        has_echo = has_echo || (p.name == "echo" && p.editable);
    DIL_VERIFY2(has_echo, "the root's `echo` property, editable");

    // A property written from the inspector.
    dildbg::inspect_set("echo", "from DILdbg");
    auto echo_is = [](const char* want) {
        for (const ui::InspProp& p : ui::Dbg::inspProps())
            if (p.name == "echo")
                return p.value == want;
        return false;
    };
    WAIT_FOR(pump_until(s, [&] { return echo_is("from DILdbg"); }, 10000), ui::Dbg::status());

    dildbg::inspect_counts();
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::inspCounts().find("last frame:") == 0; }, 10000), ui::Dbg::inspCounts());

    // ---- a hot reload: the state survives ---------------------------------------------
    dildbg::reload_now();
    WAIT_FOR(pump_until(s, [] { return output_text().find("properties kept") != std::string::npos; }, 20000),
             output_text());
    WAIT_FOR(pump_until(s, [] { return output_text().find("properties put back") != std::string::npos; }, 900000),
             output_text());
    DIL_COMPARE(ui::Dbg::state(), 3);
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::inspConnected() && !ui::Dbg::inspTree().empty(); }, 30000),
             output_text());
    dildbg::inspect_select(ui::Dbg::inspTree()[0].node);
    WAIT_FOR(pump_until(s, [&] { return echo_is("from DILdbg"); }, 10000),
             "echo after the reload is not what it was");

    dildbg::stop();
    DIL_VERIFY(pump_until(s, [] { return ui::Dbg::state() == 5; }, 20000));
}

// Review 2026-11-03c: a port that takes the connection and never answers
// `hello` (another program on the inspector's ports) kept connect() waiting
// for ever, the ports after it untried. Now it is passed over after 2 s.
DIL_TEST(Dildbg, an_inspector_port_that_never_answers_is_passed_over)
{
    dil::test::ScreenOptions o;
    o.width  = 800;
    o.height = 600;
    dil::test::Screen<ui::Dildbg> s(o);

    WSADATA wsa;
    DIL_VERIFY(WSAStartup(MAKEWORD(2, 2), &wsa) == 0);
    // Listening, so connections complete, and never read from or written to.
    SOCKET l = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in a{};
    a.sin_family      = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port        = 0;
    DIL_VERIFY(bind(l, (sockaddr*)&a, sizeof a) == 0 && listen(l, 4) == 0);
    int len = sizeof a;
    getsockname(l, (sockaddr*)&a, &len);
    const int port = ntohs(a.sin_port);

    int heard = 0;
    dildbg::insp::connect(port, [&](bool) { ++heard; });
    const bool done = pump_until(s, [&] { return heard > 0; }, 8000);
    dildbg::insp::disconnect();
    closesocket(l);
    WSACleanup();
    DIL_VERIFY2(done, "connect() never finished on a port that does not answer");
    DIL_COMPARE(heard, 1);
}

// D7 on a phone: install the debug APK, the attach recipe, a breakpoint on a
// .dil binding, self's DIL properties, stop. Only with DILDBG_ANDROID=<serial>
// (device runs are opt-in) and out/calculator-debug.apk built
// (build.ps1 samples\calculator -Debug).
DIL_TEST(Dildbg, android_session_on_the_calculator)
{
    const char* want = std::getenv("DILDBG_ANDROID");
    const std::string calc = kRepo + "/samples/calculator";
    if (!want || !*want)
        DIL_SKIP("set DILDBG_ANDROID=<adb serial> to run against a phone");
    if (!exists(kRepo + "/out/calculator-debug-symbols/debug-target.json"))
        DIL_SKIP("needs out/calculator-debug.apk (build.ps1 samples\calculator -Debug)");

    dil::test::ScreenOptions o;
    o.width  = 1440;
    o.height = 900;
    o.scale  = 1.0f;
    dil::test::Screen<ui::Dildbg> s(o);

    dildbg::open_project(calc);
    dildbg::set_platform(1);
    DIL_VERIFY(pump_until(s, [] { return !ui::Dbg::devices().empty(); }, 15000));
    int pick = -1;
    for (size_t i = 0; i < ui::Dbg::devices().size(); ++i)
        if (ui::Dbg::devices()[i].find(want) != std::string::npos)
            pick = (int)i;
    DIL_VERIFY2(pick >= 0, "the phone named by DILDBG_ANDROID is attached");
    dildbg::set_device(pick);
    dildbg::set_skip_build(true);
    dildbg::clear_breakpoints();
    dildbg::open_file(calc + "/calc_key.dil", 0);
    dildbg::toggle_breakpoint(233);

    dildbg::run();
    WAIT_FOR(pump_until(s, [] { return ui::Dbg::state() == 4 && ui::Dbg::stopSerial() > 0 && !ui::Dbg::frames().empty(); },
                        180000),
             ui::Dbg::status() + "\n" + output_text());
    DIL_COMPARE(ui::Dbg::currentLine(), 233);
    DIL_COMPARE(ui::Dbg::frames()[0].name, std::string("CalcKey › caption.text  (binding)"));
    WAIT_FOR(pump_until(s, [] {
        const auto& v = ui::Dbg::variables();
        return !v.empty() && child(v[0], "self") != nullptr;
    }, 30000), dump_vars(ui::Dbg::variables()));
    dildbg::expand_variable("Locals/self");
    WAIT_FOR(pump_until(s, [] {
        const ui::VarNode* self = child(ui::Dbg::variables()[0], "self");
        return self && child(*self, "label") != nullptr;
    }, 30000), dump_vars(ui::Dbg::variables()));
    DIL_COMPARE(child(*child(ui::Dbg::variables()[0], "self"), "label")->value, std::string("\"AC\""));

    dildbg::stop();
    DIL_VERIFY(pump_until(s, [] { return ui::Dbg::state() == 5; }, 30000));
    dildbg::clear_breakpoints();
    dildbg::set_platform(0);
}
