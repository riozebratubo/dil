// DILdbg's engine -- see dildbg_engine.h.
//
// One session at a time. The steps of a run are callbacks chained on the frame
// thread: the build (build.ps1 -Debug, its output in App output), then for a
// Windows target lldb-dap's launch, and for an Android one adb's install and the
// attach recipe of tools/dil-debugger/d7/README.md (decision 9), then lldb-dap's
// attach. From there the adapter's events drive what the panels show.
//
// What D8 adds is here too: frames named from the .dilmap, "just my code"
// (runtime frames hidden, step-in carried through generated scaffolding to
// the next .dil line), DIL names for locals, `self` for the component, and a
// breakpoint on a property's change set on its setter.
#include "dil/debugger/src/dildbg_engine.h"

#include "dildbg.dil.h"

#include "dil/debugger/dap/dil_dap.h"
#include "dil/debugger/src/dildbg_dilmap.h"
#include "dil/debugger/src/dildbg_inspect.h"
#include "dil/debugger/src/dildbg_platform.h"
#include "dil/debugger/src/dildbg_text.h"
#include "dil/json/dil_json.h"
#include "dil/process/dil_process.h"
#include "dil/runtime/dil_after.h"
#include "dil/runtime/dil_settings.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace dildbg {

namespace {

// The live inspector and hot reload, defined at the end.
void insp_start();
void insp_stop();
bool insp_end_session();

using Json = dil::json::Value;

enum State
{
    Idle     = 0,
    Building = 1,
    Starting = 2,
    Running  = 3,
    Stopped  = 4,
    Ended    = 5
};

// A variable (or a scope) with what is below it, fetched when first opened.
struct VNode
{
    std::string        name, value, type, key;
    int                ref    = 0;
    bool               loaded = false;
    std::vector<VNode> kids;
};

struct ShownFrame
{
    dap::StackFrame raw;
    std::string     name;       // in DIL's terms where the map knows it
    std::string     location;   // "calc_key.dil:233"
    bool            dil = false;
    const MapFunction* fn = nullptr;
};

constexpr size_t kLogLines = 4000;

struct Engine
{
    // Where things are.
    std::string root;        // the DIL tree build.ps1 is in
    std::string lldb_dap;    // "" when none was found
    std::string lldbinit;
    std::string adb;
    std::string zed;

    // The project.
    std::string                                  project, project_name;
    std::vector<std::string>                     recent;
    std::string                                  file;          // the open file
    std::string                                  file_ext;
    std::map<std::string, std::set<int>>         bps;           // path -> lines
    std::map<std::pair<std::string, int>, bool>  verified;
    std::vector<std::string>                     watches;
    std::vector<std::pair<std::string, bool>>    watch_values;  // value, failed
    std::vector<std::string>                     fn_bps;        // "CalcKey.label"
    int                                          platform = 0;
    std::vector<std::string>                     device_serials;
    std::vector<std::string>                     device_labels;
    int                                          device = 0;
    std::string                                  device_wanted;  // the serial remembered
    bool                                         skip_build   = false;
    bool                                         just_my_code = true;
    bool                                         msvc         = false;

    // The session.
    int                          state = Idle;
    std::unique_ptr<dap::Client> dap;
    dil::process::Process        build;      // build.ps1
    dil::process::Process        server;     // lldb-server on the phone, through adb shell
    dil::process::Process        logcat;
    dil::process::Process        adb_step;   // the adb command running now
    dil::process::Process        devices_probe;
    std::vector<dil::process::Process> zed_launch;
    bool                         configured = false;
    bool                         restart_pending = false;
    bool                         stop_asked = false;
    int                          auto_steps = 0;     // just-my-code steps left
    bool                         stepping_in = false;
    std::string                  stop_reason;
    int                          thread = 0;
    std::vector<ShownFrame>      frames;          // every frame
    std::vector<int>             shown;           // indices into frames, as listed
    int                          frame_sel = -1;  // an index into shown
    std::vector<VNode>           vars;
    DilMap                       map;
    std::string                  symbols;          // where the .dilmap files are
    std::string                  exe;              // Windows: what runs
    int                          app_pid = 0;      // Windows: its process (lldb-dap's `process` event), 0 not yet
    std::string                  package, apk;     // Android
    int                          android_pid = 0;
    int                          pid_tries = 0;

    std::vector<ui::LogLine> console, output;
    int console_serial = 0, output_serial = 0;
    int reveal_serial  = 0;
    int stop_serial    = 0;
};

Engine& E()
{
    static Engine* e = new Engine;   // lives as long as the program; nothing to tear down
    return *e;
}

//-----------------------------------------------------------------------------
// Publishing to the screen
//-----------------------------------------------------------------------------

void set_state(int st, const std::string& status)
{
    // The app is up: the inspector's connection.
    if (st == Running && E().state != Running && E().state != Stopped)
        dil::after(0, [] { insp_start(); });
    E().state = st;
    ui::Dbg::set_state(st);
    if (!status.empty())
        ui::Dbg::set_status(status);
}

void status(const std::string& s) { ui::Dbg::set_status(s); }

void log_to(std::vector<ui::LogLine>& list, int& serial, const std::string& text, int kind, bool is_console)
{
    // Text arrives in chunks: split into lines, joining a chunk to an
    // unfinished last line of the same kind.
    size_t at = 0;
    bool   first = true;
    while (at <= text.size())
    {
        const size_t nl   = text.find('\n', at);
        std::string  part = text.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        if (!part.empty() && part.back() == '\r')
            part.pop_back();
        const bool ends = nl != std::string::npos;
        if (first && !list.empty() && list.back().kind == kind && !list.back().text.empty() &&
            list.back().text.back() == '\x01')
        {
            list.back().text.pop_back();
            list.back().text += part;
            if (!ends)
                list.back().text += '\x01';
        }
        else if (!(part.empty() && !ends))
        {
            ui::LogLine l;
            l.text = part + (ends ? "" : "\x01");   // \x01: this line is not finished yet
            l.kind = kind;
            list.push_back(std::move(l));
        }
        first = false;
        if (!ends)
            break;
        at = nl + 1;
    }
    if (list.size() > kLogLines)
        list.erase(list.begin(), list.begin() + (long)(list.size() - kLogLines));
    // What the screen sees has the unfinished marks taken out.
    std::vector<ui::LogLine> shown = list;
    for (ui::LogLine& l : shown)
        if (!l.text.empty() && l.text.back() == '\x01')
            l.text.pop_back();
    ++serial;
    if (is_console)
    {
        ui::Dbg::set_console(shown);
        ui::Dbg::set_consoleSerial(serial);
    }
    else
    {
        ui::Dbg::set_output(shown);
        ui::Dbg::set_outputSerial(serial);
    }
}

void log_console(const std::string& t, int kind = 0)
{
    log_to(E().console, E().console_serial, t.empty() || t.back() == '\n' ? t : t + "\n", kind, true);
}
void log_output(const std::string& t, int kind = 0) { log_to(E().output, E().output_serial, t, kind, false); }
void note(const std::string& t) { log_output(t + "\n", 3); }

ui::FileNode to_ui(const FileEntry& f)
{
    ui::FileNode n;
    n.name  = f.name;
    n.path  = f.path;
    n.isDir = f.is_dir;
    for (const FileEntry& c : f.children)
        n.children.push_back(to_ui(c));
    return n;
}

void publish_markers()
{
    Engine&          e = E();
    std::vector<int> on, hollow;
    auto it = e.bps.find(e.file);
    if (it != e.bps.end())
        for (int l : it->second)
        {
            on.push_back(l);
            auto v = e.verified.find({ e.file, l });
            if (e.dap && e.configured && (v == e.verified.end() || !v->second))
                hollow.push_back(l);
        }
    ui::Dbg::set_markers(on);
    ui::Dbg::set_hollow(hollow);

    std::vector<ui::BreakRow> rows;
    std::string               text;
    for (const auto& kv : e.bps)
        for (int l : kv.second)
        {
            ui::BreakRow r;
            r.path = kv.first;
            r.file = file_name(kv.first);
            r.line = l;
            auto v = e.verified.find({ kv.first, l });
            r.verified = !e.dap || !e.configured || (v != e.verified.end() && v->second);
            std::string src;
            if (read_file(kv.first, src))
            {
                // The line itself, trimmed, as a hint of what is there.
                int    n  = 1;
                size_t at = 0;
                while (n < l && at != std::string::npos)
                {
                    at = src.find('\n', at);
                    if (at != std::string::npos)
                        ++at;
                    ++n;
                }
                if (at != std::string::npos)
                {
                    std::string ln = src.substr(at, src.find('\n', at) - at);
                    while (!ln.empty() && (ln.front() == ' ' || ln.front() == '\t'))
                        ln.erase(0, 1);
                    while (!ln.empty() && (ln.back() == '\r' || ln.back() == ' '))
                        ln.pop_back();
                    r.text = ln;
                }
            }
            rows.push_back(r);
        }
    for (const std::string& f : e.fn_bps)
    {
        ui::BreakRow r;
        r.file     = "on change";
        r.text     = f;
        r.verified = true;
        rows.push_back(r);
    }
    ui::Dbg::set_breakpoints(rows);
}

bool dark_theme()
{
    // The window's own colour says which palette reads on it.
    const uint32_t c = ui::Theme::window().v;
    const int      r = (int)(c & 0xFF), g = (int)((c >> 8) & 0xFF), b = (int)((c >> 16) & 0xFF);
    return (r * 299 + g * 587 + b * 114) / 1000 < 128;
}

void publish_code(const std::string& text)
{
    Engine&                     e     = E();
    const std::vector<Line>     lines = colour(text, e.file_ext, dark_theme() ? Palette::dark() : Palette::light());
    std::vector<ui::CodeLine>   out;
    out.reserve(lines.size());
    for (const Line& l : lines)
    {
        ui::CodeLine c;
        c.text = l.text;
        for (const Span& s : l.spans)
        {
            ui::CodeSpan cs;
            cs.start  = s.start;
            cs.length = s.length;
            cs.color  = dil::Color(s.color);
            c.spans.push_back(cs);
        }
        out.push_back(std::move(c));
    }
    ui::Dbg::set_lines(out);
}

void reveal(int line)
{
    Engine& e = E();
    ui::Dbg::set_revealLine(line);
    ui::Dbg::set_revealSerial(++e.reveal_serial);
}

void publish_watches()
{
    Engine&                   e = E();
    std::vector<ui::WatchRow> rows;
    for (size_t i = 0; i < e.watches.size(); ++i)
    {
        ui::WatchRow r;
        r.expr   = e.watches[i];
        r.value  = i < e.watch_values.size() ? e.watch_values[i].first : std::string();
        r.failed = i < e.watch_values.size() ? e.watch_values[i].second : true;
        if (r.value.empty() && !e.dap)
            r.value = "(not running)";
        rows.push_back(r);
    }
    ui::Dbg::set_watches(rows);
}

ui::VarNode var_to_ui(const VNode& v)
{
    ui::VarNode n;
    n.name  = v.name;
    n.value = v.value;
    n.type  = v.type;
    n.key   = v.key;
    n.ref   = v.ref;
    if (v.ref > 0 && !v.loaded)
    {
        // Something to open: a placeholder child, so the tree draws the arrow.
        ui::VarNode p;
        p.name = "…";
        p.key  = v.key + "/…";
        n.children.push_back(p);
    }
    for (const VNode& k : v.kids)
        n.children.push_back(var_to_ui(k));
    return n;
}

void publish_vars()
{
    std::vector<ui::VarNode> out;
    for (const VNode& v : E().vars)
        out.push_back(var_to_ui(v));
    ui::Dbg::set_variables(out);
}

void publish_frames()
{
    Engine&                   e = E();
    std::vector<ui::FrameRow> rows;
    for (size_t i = 0; i < e.shown.size(); ++i)
    {
        const ShownFrame& f = e.frames[(size_t)e.shown[i]];
        ui::FrameRow      r;
        r.name     = f.name;
        r.location = f.location;
        r.path     = f.raw.source.path;
        r.line     = f.raw.line;
        r.dil      = f.dil;
        r.current  = i == 0;
        rows.push_back(r);
    }
    if (e.just_my_code && e.shown.size() < e.frames.size())
    {
        ui::FrameRow r;
        r.name     = std::to_string(e.frames.size() - e.shown.size()) + " frames of the DIL runtime and the system hidden";
        r.location = "(Just my code)";
        rows.push_back(r);
    }
    ui::Dbg::set_frames(rows);
    ui::Dbg::set_frameIndex(e.frame_sel);
}

void clear_stop_views()
{
    Engine& e = E();
    e.frames.clear();
    e.shown.clear();
    e.frame_sel = -1;
    e.vars.clear();
    publish_frames();
    publish_vars();
    ui::Dbg::set_threads({});
    ui::Dbg::set_currentLine(0);
    ui::Dbg::set_selectedLine(0);
}

//-----------------------------------------------------------------------------
// Settings: the project's own, and the recent list
//-----------------------------------------------------------------------------

std::string project_key() { return "dildbg.project." + E().project; }

void save_project()
{
    Engine& e = E();
    if (e.project.empty())
        return;
    Json j = dil::json::object();
    Json& b = j["breakpoints"].make_object();
    for (const auto& kv : e.bps)
    {
        Json& lines = b[kv.first].make_array();
        for (int l : kv.second)
            lines.push_back(l);
    }
    Json& w = j["watches"].make_array();
    for (const std::string& s : e.watches)
        w.push_back(s);
    Json& f = j["changeBreakpoints"].make_array();
    for (const std::string& s : e.fn_bps)
        f.push_back(s);
    j["platform"]   = e.platform;
    j["device"]     = e.device_wanted;
    j["skipBuild"]  = e.skip_build;
    j["msvc"]       = e.msvc;
    j["file"]       = e.file;
    j["hotReload"]  = ui::Dbg::hotReload();
    dil::settings::set_string(project_key().c_str(), j.dump());
}

void load_project_settings()
{
    Engine& e = E();
    e.bps.clear();
    e.watches.clear();
    e.fn_bps.clear();
    Json j;
    if (!dil::json::parse(dil::settings::get_string(project_key().c_str(), ""), j))
        return;
    for (const auto& kv : j["breakpoints"].members())
        for (const Json& l : kv.second)
            e.bps[kv.first].insert((int)l.to_int());
    for (const Json& s : j["watches"])
        e.watches.push_back(s.to_string());
    for (const Json& s : j["changeBreakpoints"])
        e.fn_bps.push_back(s.to_string());
    e.platform      = (int)j["platform"].to_int(0);
    e.device_wanted = j["device"].to_string();
    e.skip_build    = j["skipBuild"].to_bool(false);
    e.msvc          = j["msvc"].to_bool(false);
    e.file          = j["file"].to_string();
    // Reload on save, turned on after the project is open.
    const bool hot  = j["hotReload"].to_bool(false);
    dil::after(0, [hot] { set_hot_reload(hot); });
}

void save_recent()
{
    Json a = dil::json::array();
    for (const std::string& r : E().recent)
        a.push_back(r);
    dil::settings::set_string("dildbg.recent", a.dump());
}

//-----------------------------------------------------------------------------
// Finding things
//-----------------------------------------------------------------------------

// The executable suffix of this host's programs: ".exe" on Windows.
#if defined(_WIN32)
const char* const kExe = ".exe";
#else
const char* const kExe = "";
#endif

// What this computer is, as the platform list names it.
const char* host_name()
{
#if defined(_WIN32)
    return "Windows";
#elif defined(__APPLE__)
    return "macOS";
#else
    return "Linux";
#endif
}

// The DIL tree: build.ps1 (build.sh on Linux and macOS) and dil/ side by side,
// above the project or the exe.
std::string find_root(const std::string& from)
{
    std::string d = norm_path(from);
    for (int i = 0; i < 12 && !d.empty(); ++i)
    {
        if ((exists(d + "/build.ps1") || exists(d + "/build.sh")) && is_dir(d + "/dil/compiler"))
            return d;
        const std::string up = parent_dir(d);
        if (up == d)
            break;
        d = up;
    }
    return std::string();
}

void find_tools()
{
    Engine& e = E();
    if (const char* r = std::getenv("DIL_ROOT"))
        e.root = norm_path(r);
    if (e.root.empty() && !e.project.empty())
        e.root = find_root(e.project);
    if (e.root.empty())
        e.root = find_root(exe_dir());

    e.lldb_dap.clear();
    if (const char* d = std::getenv("DIL_LLDB_DAP"))
        e.lldb_dap = norm_path(d);
    for (const std::string& c : { e.root + "/dil/third_party/lldb/bin/lldb-dap" + std::string(kExe),
                                  exe_dir() + "/lldb/bin/lldb-dap" + std::string(kExe) })
        if (e.lldb_dap.empty() && !e.root.empty() && exists(c))
            e.lldb_dap = c;
    if (e.lldb_dap.empty() && exists(exe_dir() + "/lldb/bin/lldb-dap" + std::string(kExe)))
        e.lldb_dap = exe_dir() + "/lldb/bin/lldb-dap" + std::string(kExe);
#if !defined(_WIN32)
    // Linux and macOS: the system's (an llvm package's, or Xcode's), by either name it has had.
    for (const char* n : { "lldb-dap", "lldb-dap-21", "lldb-dap-20", "lldb-dap-19", "lldb-vscode" })
        if (e.lldb_dap.empty())
            e.lldb_dap = find_program(n);
#endif
    ui::Dbg::set_lldb(e.lldb_dap);

    e.lldbinit.clear();
    for (const std::string& c : { e.root + "/dil/debug/lldbinit", exe_dir() + "/debug/lldbinit" })
        if (e.lldbinit.empty() && exists(c))
            e.lldbinit = c;

    e.adb.clear();
    std::vector<std::string> sdk;
    if (const char* s = std::getenv("ANDROID_HOME"))
        sdk.push_back(norm_path(s));
    if (const char* s = std::getenv("ANDROID_SDK_ROOT"))
        sdk.push_back(norm_path(s));
    if (const char* s = std::getenv("LOCALAPPDATA"))
        sdk.push_back(norm_path(s) + "/Android/Sdk");
    if (const char* h = std::getenv("HOME"))
    {
        sdk.push_back(norm_path(h) + "/Android/Sdk");
        sdk.push_back(norm_path(h) + "/Library/Android/sdk");
    }
    for (const std::string& s : sdk)
        if (e.adb.empty() && exists(s + "/platform-tools/adb" + std::string(kExe)))
            e.adb = s + "/platform-tools/adb" + std::string(kExe);
    if (e.adb.empty())
        e.adb = find_program("adb");

    e.zed = find_program("zed");
    if (e.zed.empty())
        if (const char* l = std::getenv("LOCALAPPDATA"))
            for (const std::string& c : { norm_path(l) + "/Programs/Zed/bin/zed.exe", norm_path(l) + "/Programs/Zed/zed.exe" })
                if (e.zed.empty() && exists(c))
                    e.zed = c;
}

std::string ndk_lldb_server()
{
    Engine& e = E();
    std::string sdk = e.adb.empty() ? std::string() : parent_dir(parent_dir(e.adb));
    std::string best;
    for (const std::string& ndk_root : { sdk + "/ndk" })
    {
        if (!is_dir(ndk_root))
            continue;
        // The newest NDK, and in it the newest clang's arm64 lldb-server.
        // The folders alone: list_project() walked every file of every NDK.
        std::vector<std::string> ndks;
        std::error_code          ec;
        for (std::filesystem::directory_iterator d(std::filesystem::u8path(ndk_root), ec), end;
             !ec && d != end; d.increment(ec))
            if (d->is_directory(ec))
                ndks.push_back(norm_path(d->path().u8string()));
        std::sort(ndks.begin(), ndks.end());
#if defined(_WIN32)
        const char* const host_tag = "windows-x86_64";
#elif defined(__APPLE__)
        const char* const host_tag = "darwin-x86_64";   // arm64 Macs' NDK too
#else
        const char* const host_tag = "linux-x86_64";
#endif
        for (auto it = ndks.rbegin(); it != ndks.rend() && best.empty(); ++it)
        {
            const std::string clang = *it + "/toolchains/llvm/prebuilt/" + host_tag + "/lib/clang";
            for (int v = 30; v >= 14 && best.empty(); --v)
            {
                const std::string c = clang + "/" + std::to_string(v) + "/lib/linux/aarch64/lldb-server";
                if (exists(c))
                    best = c;
            }
        }
    }
    return best;
}

//-----------------------------------------------------------------------------
// Commands: one program run, its output to App output
//-----------------------------------------------------------------------------

// Runs a program with its output in App output, then `done(exit code, stdout)`.
void run_tool(dil::process::Process& slot, const std::string& program, const std::vector<std::string>& args,
              std::function<void(int, const std::string&)> done, bool echo = true,
              std::vector<std::pair<std::string, std::string>> env = {})
{
    dil::process::Options o;
    o.program = program;
    o.args    = args;
    o.env     = std::move(env);
    if (echo)
    {
        std::vector<std::string> argv{ file_name(program) };
        argv.insert(argv.end(), args.begin(), args.end());
        note("$ " + dil::process::join_command_line(argv));
    }
    slot = dil::process::Process::start(o);
    if (!slot.valid())
    {
        note(slot.error());
        done(-1, std::string());
        return;
    }
    auto out = std::make_shared<std::string>();
    slot.on_stdout([out, echo](const std::string& s) {
        *out += s;
        if (echo)
            log_output(s, 0);
    });
    slot.on_stderr([echo](const std::string& s) {
        if (echo)
            log_output(s, 1);
    });
    slot.on_exit([out, done](int code) { done(code, *out); });
}

//-----------------------------------------------------------------------------
// Frames, variables, watches
//-----------------------------------------------------------------------------

bool is_dil_source(const std::string& path)
{
    const std::string x = extension(path);
    return x == "dil" || x == "req" || x == "qry";
}

bool is_generated(const std::string& path)
{
    const std::string n = norm_path(path);
    return n.find("/gen/") != std::string::npos &&
           (n.size() > 8 && (n.compare(n.size() - 8, 8, ".dil.cpp") == 0 || n.compare(n.size() - 6, 6, ".dil.h") == 0));
}

// The project's own C++ (main.cpp, src/...), which "just my code" keeps.
bool is_project_source(const std::string& path)
{
    const std::string n = norm_path(path);
    const std::string p = E().project;
    return !p.empty() && n.size() > p.size() && n.compare(0, p.size(), p) == 0 && n[p.size()] == '/' &&
           !is_generated(n);
}

ShownFrame name_frame(const dap::StackFrame& f)
{
    Engine&    e = E();
    ShownFrame s;
    s.raw = f;
    const std::string bare = bare_function_name(f.name);
    s.dil = is_dil_source(f.source.path);
    s.location = f.source.path.empty() ? f.module_id : file_name(f.source.path) + ":" + std::to_string(f.line);
    s.name     = bare.empty() ? f.name : bare;
    if (const MapFunction* fn = e.map.function(bare))
    {
        s.fn   = fn;
        s.name = fn->component + " › " + fn->name;
        return s;
    }
    if (s.dil)
    {
        // A recompute: the binding written on the line it stopped at.
        const size_t      cut  = bare.rfind("::");
        const std::string cls  = cut == std::string::npos ? bare : bare.substr(0, cut);
        std::string       comp = e.map.component(cls);
        if (comp.empty())
            comp = cls.substr(cls.rfind("::") == std::string::npos ? 0 : cls.rfind("::") + 2);
        if (const MapBinding* b = e.map.binding(f.source.path, f.line))
            s.name = b->component + " › " + b->name + "  (binding)";
        else
            s.name = comp + " › line " + std::to_string(f.line);
    }
    return s;
}

void refresh_watches();

void load_scope_vars(VNode& scope, int frame_index);

// What a DIL reader calls a local: l0_s is s, p_x is x; `this` of a component
// is `self`. Names a debugger made up are kept.
std::string dil_local_name(const std::string& cxx, const MapFunction* fn, const std::string& type, bool* hide)
{
    *hide = false;
    if (fn)
    {
        auto it = fn->locals.find(cxx);
        if (it != fn->locals.end())
            return it->second;
    }
    if (cxx == "this" && !E().map.component(type.substr(0, type.find(" *"))).empty())
        return "self";
    if (E().just_my_code && (cxx == "self_" || cxx == "c" || cxx == "no_frame_" || cxx == "dil_ran_"))
        *hide = true;
    if (cxx.size() > 2 && cxx[0] == 'l' && std::isdigit((unsigned char)cxx[1]))
    {
        const size_t us = cxx.find('_');
        if (us != std::string::npos)
            return cxx.substr(us + 1);
    }
    if (cxx.size() > 2 && cxx[0] == 'p' && cxx[1] == '_')
        return cxx.substr(2);
    return cxx;
}

VNode* find_var(std::vector<VNode>& list, const std::string& key)
{
    for (VNode& v : list)
    {
        if (v.key == key)
            return &v;
        if (key.size() > v.key.size() && key.compare(0, v.key.size(), v.key) == 0 && key[v.key.size()] == '/')
            if (VNode* in = find_var(v.kids, key))
                return in;
    }
    return nullptr;
}

void fetch_children(const std::string& key, bool rename_locals)
{
    Engine& e = E();
    VNode*  v = find_var(e.vars, key);
    if (!v || v->loaded || v->ref <= 0 || !e.dap)
        return;
    const int ref = v->ref;
    const ShownFrame* sf = e.frame_sel >= 0 && e.frame_sel < (int)e.shown.size()
                               ? &e.frames[(size_t)e.shown[(size_t)e.frame_sel]]
                               : nullptr;
    const MapFunction* fn = sf ? sf->fn : nullptr;
    // A binding's frame is dilc's recompute (flush): of its locals only the
    // component is the reader's; the level and the masks are scaffolding.
    const bool binding_frame = sf && sf->dil && !sf->fn;
    e.dap->variables(ref, [key, rename_locals, fn, binding_frame](bool ok, std::vector<dap::Variable> vs) {
        Engine& e = E();
        VNode*  v = find_var(e.vars, key);
        if (!v)
            return;   // the stop moved on
        v->loaded = true;
        v->kids.clear();
        if (!ok)
        {
            VNode err;
            err.name = "(could not read)";
            err.key  = key + "/!";
            v->kids.push_back(err);
        }
        for (const dap::Variable& d : vs)
        {
            VNode k;
            bool  hide = false;
            k.name     = rename_locals ? dil_local_name(d.name, fn, d.type, &hide) : d.name;
            if (hide)
                continue;
            if (e.just_my_code && !rename_locals && k.name.compare(0, 4, "dil_") == 0)
                continue;
            if (e.just_my_code && rename_locals && binding_frame && k.name != "self")
                continue;
            k.value = d.value;
            // "0x0000019b... 33 properties, 10 elements": a component's (or an
            // element's) pointer reads as what it points at.
            if (k.value.compare(0, 2, "0x") == 0)
            {
                const size_t sp = k.value.find(' ');
                if (sp != std::string::npos && sp + 1 < k.value.size())
                    k.value = k.value.substr(sp + 1);
            }
            k.type  = d.type;
            k.ref   = d.variables_reference;
            k.key   = key + "/" + k.name;
            v->kids.push_back(std::move(k));
        }
        publish_vars();
    });
}

void load_frame(int shown_index)
{
    Engine& e = E();
    if (shown_index < 0 || shown_index >= (int)e.shown.size() || !e.dap)
        return;
    e.frame_sel             = shown_index;
    const ShownFrame& f     = e.frames[(size_t)e.shown[(size_t)shown_index]];
    // The first frame listed is where the program is, as the reader sees it:
    // a stop in hidden scaffolding (a setter a change breakpoint is on) shows
    // the arrow on the .dil line that called it.
    const bool        top   = shown_index == 0;
    publish_frames();

    // The code: the frame's file at its line.
    if (!f.raw.source.path.empty() && exists(f.raw.source.path))
    {
        open_file(f.raw.source.path, f.raw.line);
        ui::Dbg::set_currentLine(top ? f.raw.line : 0);
        ui::Dbg::set_selectedLine(top ? 0 : f.raw.line);
    }
    else
    {
        ui::Dbg::set_currentLine(0);
        ui::Dbg::set_selectedLine(0);
        status("Stopped in " + f.name + " (no source)");
    }

    // The scopes; the first (locals) opened at once.
    const int frame_id = f.raw.id;
    e.dap->scopes(frame_id, [](bool ok, std::vector<dap::Scope> scopes) {
        Engine& e = E();
        e.vars.clear();
        if (!ok)
        {
            publish_vars();
            return;
        }
        for (const dap::Scope& s : scopes)
        {
            // Registers are noise to a DIL reader; the globals are dilc's masks.
            if (e.just_my_code && (s.presentation_hint == "registers" || s.name == "Registers" || s.name == "Globals"))
                continue;
            VNode v;
            v.name = s.name;
            v.ref  = s.variables_reference;
            v.key  = s.name;
            e.vars.push_back(v);
        }
        publish_vars();
        if (!e.vars.empty())
            fetch_children(e.vars[0].key, true);
        ui::Dbg::set_stopSerial(++e.stop_serial);   // the screen opens the first scope
    });
    refresh_watches();
}

void evaluate_dil(const std::string& expr, int frame_id, const std::string& context,
                  std::function<void(bool, std::string)> done)
{
    Engine& e = E();
    if (!e.dap)
    {
        done(false, "(not running)");
        return;
    }
    // As written first; a DIL name failing that is tried as the component's
    // member -- `label` as this->label_, `self.label` as this->label_.
    e.dap->evaluate(expr, frame_id, context, [expr, frame_id, context, done](bool ok, std::string r, std::string, int) {
        if (ok)
        {
            done(true, r);
            return;
        }
        std::string alt;
        bool        word = !expr.empty();
        for (char c : expr)
            word = word && (std::isalnum((unsigned char)c) || c == '_' || c == '.');
        if (word)
        {
            std::string rest = expr;
            if (rest.compare(0, 5, "self.") == 0)
                rest = rest.substr(5);
            const size_t dot = rest.find('.');
            alt = "this->" + (dot == std::string::npos ? rest + "_" : rest.substr(0, dot) + "_" + rest.substr(dot));
        }
        if (alt.empty() || !E().dap)
        {
            done(false, r);
            return;
        }
        E().dap->evaluate(alt, frame_id, context, [r, done](bool ok2, std::string r2, std::string, int) {
            done(ok2, ok2 ? r2 : r);
        });
    });
}

void refresh_watches()
{
    Engine& e = E();
    e.watch_values.assign(e.watches.size(), { std::string(), true });
    const int frame_id = e.frame_sel >= 0 && e.frame_sel < (int)e.shown.size()
                             ? e.frames[(size_t)e.shown[(size_t)e.frame_sel]].raw.id
                             : 0;
    for (size_t i = 0; i < e.watches.size(); ++i)
        evaluate_dil(e.watches[i], frame_id, "watch", [i](bool ok, std::string r) {
            Engine& e = E();
            if (i < e.watch_values.size())
                e.watch_values[i] = { r, !ok };
            publish_watches();
        });
    publish_watches();
}

void on_stack(int thread_id, std::vector<dap::StackFrame> raw)
{
    Engine& e = E();
    e.frames.clear();
    e.shown.clear();
    for (const dap::StackFrame& f : raw)
        e.frames.push_back(name_frame(f));
    for (size_t i = 0; i < e.frames.size(); ++i)
    {
        const ShownFrame& f = e.frames[i];
        const bool mine = f.dil || is_project_source(f.raw.source.path);
        if (!e.just_my_code || mine)
            e.shown.push_back((int)i);
    }
    if (e.shown.empty() && !e.frames.empty())
        e.shown.push_back(0);   // stopped somewhere with none of its own: show where

    // Just my code, stepping: a step that ended in generated scaffolding (a
    // setter, an emit_) goes on to the next .dil line.
    if (e.stepping_in && e.just_my_code && e.auto_steps > 0 && !e.frames.empty() && !e.frames[0].dil &&
        is_generated(e.frames[0].raw.source.path))
    {
        --e.auto_steps;
        e.dap->step_in(thread_id);
        return;
    }
    e.stepping_in = false;
    e.auto_steps  = 0;

    publish_frames();
    // A stop with no frames at all (a thread lldb-dap cannot unwind): nothing
    // to show or name -- e.shown[0] below was read past the end (review
    // 2026-11-04d).
    if (e.shown.empty())
    {
        status("Stopped (" + e.stop_reason + "), with no stack to show");
        return;
    }
    // The first frame of one's own is the one to show.
    int pick = 0;
    for (size_t i = 0; i < e.shown.size(); ++i)
        if (e.frames[(size_t)e.shown[i]].dil)
        {
            pick = (int)i;
            break;
        }
    load_frame(pick);
    const ShownFrame& f = e.frames[(size_t)e.shown[(size_t)pick]];
    status("Stopped (" + e.stop_reason + ") in " + f.name + "  —  " + f.location);
}

void on_threads(std::vector<dap::Thread> ts)
{
    Engine&                    e = E();
    std::vector<ui::ThreadRow> rows;
    for (const dap::Thread& t : ts)
    {
        ui::ThreadRow r;
        r.id      = t.id;
        r.name    = t.name;
        r.current = t.id == e.thread;
        rows.push_back(r);
    }
    ui::Dbg::set_threads(rows);
}

void fetch_stop(int thread_id)
{
    Engine& e = E();
    if (!e.dap)
        return;
    e.thread = thread_id;
    e.dap->threads([](bool, std::vector<dap::Thread> ts) { on_threads(std::move(ts)); });
    e.dap->stack_trace(thread_id, 0, 64, [thread_id](bool ok, std::vector<dap::StackFrame> fs, int) {
        if (ok)
            on_stack(thread_id, std::move(fs));
    });
}

//-----------------------------------------------------------------------------
// The session
//-----------------------------------------------------------------------------

void end_session(const std::string& why);

void send_breakpoints_for(const std::string& path)
{
    Engine& e = E();
    if (!e.dap || !e.configured)
        return;
    std::vector<dap::SourceBreakpoint> list;
    std::vector<int>                   lines;
    auto it = e.bps.find(path);
    if (it != e.bps.end())
        for (int l : it->second)
        {
            list.push_back({ l });
            lines.push_back(l);
        }
    // The answer is in the order of the lines sent, which are not the lines
    // there are by the time it comes back if one was toggled meanwhile: paired
    // with those, the flags went to the wrong lines (review 2026-11-04d).
    e.dap->set_breakpoints(path, list, [path, lines](bool, std::vector<dap::Breakpoint> got) {
        Engine& e = E();
        for (size_t i = 0; i < lines.size(); ++i)
            e.verified[{ path, lines[i] }] = i < got.size() && got[i].verified;
        publish_markers();
    });
}

void send_function_breakpoints()
{
    Engine& e = E();
    if (!e.dap || !e.configured)
        return;
    std::vector<std::string> names;
    for (const std::string& f : e.fn_bps)
    {
        const std::string s = e.map.setter(f);
        if (!s.empty())
            names.push_back(s);
    }
    e.dap->set_function_breakpoints(names, [](bool ok, std::vector<dap::Breakpoint> got) {
        size_t n = 0;
        for (const auto& b : got)
            n += b.verified;
        if (!ok || n < got.size())
            note("some property-change breakpoints did not bind (is the component's property spelled right?)");
    });
}

void configure()
{
    Engine& e = E();
    e.configured = true;
    for (const auto& kv : e.bps)
        send_breakpoints_for(kv.first);
    send_function_breakpoints();
    e.dap->configuration_done([](const dap::Response& r) {
        if (!r.success)
            note("configurationDone: " + r.message);
    });
}

void on_event(const dap::Event& ev)
{
    Engine& e = E();
    if (ev.event == "initialized")
        configure();
    else if (ev.event == "stopped")
    {
        set_state(Stopped, std::string());
        e.stop_reason = ev.body["reason"].to_string();
        if (e.stop_reason == "breakpoint")
            e.stop_reason = "breakpoint";
        fetch_stop((int)ev.body["threadId"].to_int());
    }
    else if (ev.event == "continued")
    {
        if (e.state == Stopped)
        {
            set_state(Running, "Running");
            clear_stop_views();
        }
    }
    else if (ev.event == "output")
    {
        const std::string cat  = ev.body["category"].to_string();
        const std::string text = ev.body["output"].to_string();
        if (cat == "stdout")
            log_output(text, 0);
        else if (cat == "stderr")
            log_output(text, 1);
        else
            log_console(text, cat == "important" ? 1 : 3);
    }
    else if (ev.event == "breakpoint")
    {
        const dap::Breakpoint b = dap::Breakpoint::from(ev.body["breakpoint"]);
        if (!b.source.path.empty())
        {
            e.verified[{ norm_path(b.source.path), b.line }] = b.verified;
            publish_markers();
        }
    }
    else if (ev.event == "process")
    {
        E().app_pid = (int)ev.body["systemProcessId"].to_int();
        note("process " + std::to_string(E().app_pid) + " " + ev.body["name"].to_string());
    }
    else if (ev.event == "exited")
        note("the app exited with " + std::to_string(ev.body["exitCode"].to_int()));
    else if (ev.event == "terminated")
        end_session("The session ended.");
}

// lldb-dap's initCommands: the formatters, the .dilmap names, and step-in
// kept out of the runtime (decision 6, D8).
Json init_commands()
{
    Engine& e = E();
    Json    a = dil::json::array();
    if (!e.lldbinit.empty())
        a.push_back("command source -s true \"" + e.lldbinit + "\"");   // silent: an echo kills lldb-dap on Windows
    if (!e.symbols.empty() && is_dir(e.symbols))
        a.push_back("dil-maps " + e.symbols);
    a.push_back("settings set target.process.thread.step-avoid-regexp ^(std::|dil::|__)");
    a.push_back("settings set plugin.jit-loader.gdb.enable off");
    return a;
}

bool start_adapter(std::vector<std::pair<std::string, std::string>> env)
{
    Engine& e = E();
    if (e.lldb_dap.empty())
    {
        set_state(Ended, "No lldb-dap: run tools/dil-debugger/fetch_llvm.sh, or set DIL_LLDB_DAP.");
        return false;
    }
    std::string err;
    auto t = dap::ProcessTransport::start(e.lldb_dap, {}, env, &err);
    if (!t)
    {
        set_state(Ended, "lldb-dap would not start: " + err);
        return false;
    }
    e.dap.reset(new dap::Client(std::move(t)));
    e.configured = false;
    e.verified.clear();
    e.dap->on_event = on_event;
    e.dap->on_log   = [](const std::string& s) { log_console(s, 3); };
    // DILDBG_TRACE=<file>: every DAP message both ways, one JSON per line,
    // as tools/dil-debugger/d0/dap_probe.py writes them.
    if (const char* trace = std::getenv("DILDBG_TRACE"))
    {
        auto f = std::shared_ptr<FILE>(std::fopen(trace, "ab"), [](FILE* p) { if (p) std::fclose(p); });
        if (f)
            e.dap->on_trace = [f](const Json& m, bool out) {
                const std::string line = std::string("{\"dir\": \"") + (out ? "->" : "<-") + "\", \"msg\": " + m.dump() + "}\n";
                std::fwrite(line.data(), 1, line.size(), f.get());
                std::fflush(f.get());
            };
    }
    e.dap->on_dead  = [](const std::string& why) {
        // The client is the caller: let it return before it goes.
        dil::post([why] {
            if (E().dap)
                end_session("The debugger stopped: " + why);
        });
    };
    return true;
}

void end_session(const std::string& why)
{
    Engine& e = E();
    // Called from the client's own callbacks too: it is dropped a turn later.
    std::shared_ptr<dap::Client> gone(e.dap.release());
    dil::post([gone] {});
    e.configured = false;
    e.server.kill();
    e.logcat.kill();
    e.adb_step = dil::process::Process();
    e.server   = dil::process::Process();
    e.logcat   = dil::process::Process();
    e.verified.clear();
    clear_stop_views();
    publish_markers();
    publish_watches();
    insp_stop();
    set_state(Ended, why);
    if (insp_end_session())
        return;   // a hot reload builds and starts it again
    if (e.restart_pending)
    {
        e.restart_pending = false;
        const bool skip   = e.skip_build;
        e.skip_build      = true;
        dil::after(0, [skip] {
            run();
            E().skip_build = skip;
        });
    }
}

// Windows: lldb-dap starts the exe itself.
void launch_windows()
{
    Engine& e = E();
    if (!start_adapter({}))
        return;
    e.app_pid = 0;
    set_state(Starting, "Starting " + file_name(e.exe) + " under lldb-dap…");
    e.dap->initialize([](const dap::Response& r) {
        Engine& e = E();
        if (!r.success || !e.dap)
        {
            end_session("lldb-dap refused to start: " + r.message);
            return;
        }
        Json a = dil::json::object();
        a["program"]      = e.exe;
        a["cwd"]          = parent_dir(e.exe);
        a["stopOnEntry"]  = false;
        a["initCommands"] = init_commands();
        e.dap->launch(a, [](const dap::Response& r) {
            if (!r.success)
                end_session("Launch failed: " + r.message);
            else
                set_state(Running, "Running " + file_name(E().exe));
        });
    });
}

void attach_windows()
{
    Engine& e = E();
    if (!start_adapter({}))
        return;
    e.app_pid = 0;
    set_state(Starting, "Attaching to " + file_name(e.exe) + "…");
    e.dap->initialize([](const dap::Response& r) {
        Engine& e = E();
        if (!r.success || !e.dap)
        {
            end_session("lldb-dap refused to start: " + r.message);
            return;
        }
        Json a = dil::json::object();
        a["program"]      = e.exe;
        a["initCommands"] = init_commands();
        e.dap->attach(a, [](const dap::Response& r) {
            if (!r.success)
                end_session("Attach failed (is " + file_name(E().exe) + " running?): " + r.message);
            else
                set_state(Running, "Attached to " + file_name(E().exe));
        });
    });
}

//-- Android (D7) --------------------------------------------------------------

std::string serial()
{
    Engine& e = E();
    return e.device >= 0 && e.device < (int)e.device_serials.size() ? e.device_serials[(size_t)e.device] : std::string();
}

std::vector<std::string> adb_args(std::vector<std::string> rest)
{
    std::vector<std::string> a;
    if (!serial().empty())
    {
        a.push_back("-s");
        a.push_back(serial());
    }
    a.insert(a.end(), rest.begin(), rest.end());
    return a;
}

void adb(std::vector<std::string> args, std::function<void(int, const std::string&)> done, bool echo = true)
{
    run_tool(E().adb_step, E().adb, adb_args(std::move(args)), std::move(done), echo);
}

std::string socket_name() { return E().package + "-dildbg/platform.sock"; }

void android_attach_adapter()
{
    Engine& e = E();
    std::vector<std::pair<std::string, std::string>> env;
    if (!serial().empty())
        env.emplace_back("ANDROID_SERIAL", serial());
    // adb's folder ahead of the rest, in the host's own spelling of a PATH:
    // backslashes and ';' on Windows, '/' and ':' elsewhere (it was Windows'
    // everywhere: review 2026-11-04d's open item, fixed 2026-11-04e).
    const char* path = std::getenv("PATH");
    std::string tools = parent_dir(e.adb);
#if defined(_WIN32)
    for (char& c : tools)
        if (c == '/')
            c = '\\';
    const char* const sep = ";";
#else
    const char* const sep = ":";
#endif
    env.emplace_back("PATH", tools + (path && *path ? sep + std::string(path) : std::string()));
    if (!start_adapter(env))
        return;
    e.dap->initialize([](const dap::Response& r) {
        Engine& e = E();
        if (!r.success || !e.dap)
        {
            end_session("lldb-dap refused to start: " + r.message);
            return;
        }
        std::string sym = e.symbols.empty() ? std::string() : parent_dir(e.symbols) + "/arm64-v8a";
        Json a = dil::json::object();
        a["initCommands"] = init_commands();
        Json& c = a["attachCommands"].make_array();
        c.push_back("platform select remote-android");
        c.push_back("platform connect unix-abstract-connect:///" + socket_name());
        if (!sym.empty())
            c.push_back("settings append target.exec-search-paths \"" + sym + "\"");
        c.push_back("attach " + std::to_string(e.android_pid));
        c.push_back("process handle -p true -s false -n false SIGSEGV SIGBUS SIGPWR SIGXCPU SIG33 SIG35");
        e.dap->attach(a, [](const dap::Response& r) {
            Engine& e = E();
            if (!r.success)
            {
                end_session("Attach failed: " + r.message);
                return;
            }
            set_state(Running, "Attached to " + e.package + " (pid " + std::to_string(e.android_pid) + ")");
            // The app may go on now; and its log goes to App output.
            adb({ "shell", "setprop", "debug.dil.wait", "''" }, [](int, const std::string&) {}, false);
            dil::process::Options o;
            o.program = e.adb;
            o.args    = adb_args({ "logcat", "-v", "brief", "--pid=" + std::to_string(e.android_pid) });
            e.logcat  = dil::process::Process::start(o);
            e.logcat.on_stdout([](const std::string& s) { log_output(s, 0); });
        });
    });
}

void android_start_server_then_attach()
{
    Engine& e = E();
    note("lldb-server on the phone, as " + e.package);
    dil::process::Options o;
    o.program = e.adb;
    o.args    = adb_args({ "shell", "run-as", e.package, "./lldb-server", "platform", "--server", "--listen",
                           "unix-abstract:///" + socket_name() });
    e.server  = dil::process::Process::start(o);
    e.server.on_stdout([](const std::string& s) { log_console(s, 3); });
    e.server.on_stderr([](const std::string& s) { log_console(s, 3); });
    dil::after(800, [] {
        if (E().state == Starting)
            android_attach_adapter();
    });
}

void android_wait_pid()
{
    Engine& e = E();
    adb({ "shell", "pidof", e.package }, [](int code, const std::string& out) {
        Engine& e = E();
        if (e.state != Starting)
            return;
        const int pid = std::atoi(out.c_str());
        if (code == 0 && pid > 0)
        {
            e.android_pid = pid;
            note("pid " + std::to_string(pid));
            android_start_server_then_attach();
            return;
        }
        if (++e.pid_tries > 30)
        {
            end_session("The app did not start on the phone.");
            return;
        }
        dil::after(300, android_wait_pid);
    }, false);
}

// The recipe's steps, one after another (decision 9).
void android_steps(bool install, bool start_app)
{
    Engine& e = E();
    if (e.adb.empty())
    {
        set_state(Ended, "adb was not found (set ANDROID_HOME)");
        return;
    }
    if (serial().empty())
    {
        set_state(Ended, "No device: attach a phone with USB debugging on, then pick it.");
        return;
    }
    const std::string server = ndk_lldb_server();
    if (server.empty())
    {
        set_state(Ended, "The NDK's lldb-server was not found under the SDK's ndk folder.");
        return;
    }
    set_state(Starting, install ? "Installing " + file_name(e.apk) + "…" : "Attaching…");
    auto steps = std::make_shared<std::vector<std::vector<std::string>>>();
    if (install)
        steps->push_back({ "install", "-r", e.apk });
    steps->push_back({ "push", server, "/data/local/tmp/lldb-server" });
    steps->push_back({ "shell", "run-as " + e.package + " sh -c 'cp /data/local/tmp/lldb-server ./lldb-server && chmod 700 ./lldb-server'" });
    if (start_app)
    {
        steps->push_back({ "shell", "am", "force-stop", e.package });
        steps->push_back({ "shell", "setprop", "debug.dil.wait", e.package });
        // The manifest's launcher activity, whichever it is: android.app.NativeActivity,
        // or dil.DilActivity for an app built with ALARMS.
        steps->push_back({ "shell", "am", "start", "-a", "android.intent.action.MAIN", "-c",
                           "android.intent.category.LAUNCHER", "-p", e.package });
    }
    auto next = std::make_shared<std::function<void(size_t)>>();
    *next = [steps, next](size_t i) {
        if (E().state != Starting)
            return;
        if (i >= steps->size())
        {
            E().pid_tries = 0;
            android_wait_pid();
            return;
        }
        adb((*steps)[i], [steps, next, i](int code, const std::string&) {
            // run-as's cp fails while an old lldb-server runs: the copy there is the same.
            if (code != 0 && (*steps)[i][0] != "shell")
            {
                end_session("adb " + (*steps)[i][0] + " failed (" + std::to_string(code) + ")");
                return;
            }
            (*next)(i + 1);
        });
    };
    (*next)(0);
}

//-- after the build ------------------------------------------------------------

bool locate_outputs()
{
    Engine&           e   = E();
    const std::string app = file_name(e.project);
    e.map.clear();
    if (e.platform == 0)
    {
#if defined(_WIN32)
        const std::string dir = e.root + "/out/" + app + "-win64-debug";
        e.exe.clear();
        // Named for the manifest's id, which the project's folder need not
        // be; list_project() shows only source files, so it never found one.
        const std::string guess = dir + "/" + app + ".exe";
        if (exists(guess))
            e.exe = guess;
        else
        {
            std::error_code ec;
            for (std::filesystem::directory_iterator f(std::filesystem::u8path(dir), ec), end;
                 !ec && f != end && e.exe.empty(); f.increment(ec))
                if (extension(f->path().u8string()) == "exe")
                    e.exe = norm_path(f->path().u8string());
        }
#else
        // build.sh --debug's folder: the program written in it by name,
        // or on the Mac the program inside the .app.
        const std::string dir = e.root + "/out/" + app + "-" + (std::string(host_name()) == "macOS" ? "macos" : "linux") +
                                "-debug";
        e.exe.clear();
        std::string text;
        if (read_file(dir + "/debug-target.json", text))
        {
            Json t;
            if (dil::json::parse(text, t))
                e.exe = norm_path(t["program"].to_string());
        }
#endif
        e.symbols = dir + "/dilmap";
        if (e.exe.empty())
        {
            set_state(Ended, "No debug build in " + dir + ": run without Skip build.");
            return false;
        }
    }
    else
    {
        const std::string sym = e.root + "/out/" + app + "-debug-symbols";
        std::string       text;
        Json              t;
        if (!read_file(sym + "/debug-target.json", text) || !dil::json::parse(text, t))
        {
            set_state(Ended, "No Android debug build in " + sym + ": run without Skip build.");
            return false;
        }
        e.package = t["package"].to_string();
        e.apk     = norm_path(t["apk"].to_string());
        e.symbols = sym + "/dilmap";
    }
    const int n = e.map.load_dir(e.symbols);
    note(std::to_string(n) + " components named from " + e.symbols);
    return true;
}

void after_build(bool attach_only)
{
    Engine& e = E();
    if (!locate_outputs())
        return;
    if (e.platform == 0)
    {
        if (attach_only)
            attach_windows();
        else
            launch_windows();
    }
    else
        android_steps(!attach_only, !attach_only);
}

void build_then(std::function<void()> then)
{
    Engine& e = E();
    if (e.root.empty())
    {
        set_state(Ended, "build.ps1 was not found above the project (set DIL_ROOT).");
        return;
    }
    set_state(Building, "Building " + e.project_name + " (debug)…");
#if !defined(_WIN32)
    // Linux and macOS: build.sh.
    {
        std::vector<std::string> sh = { e.root + "/build.sh", "--project", e.project, "--debug", "--platform",
                                        e.platform == 0 ? (std::string(host_name()) == "macOS" ? "macos" : "linux")
                                                        : std::string("android") };
        run_tool(e.build, "bash", sh, [then](int code, const std::string&) {
            if (E().state != Building)
                return;
            if (code != 0)
            {
                set_state(Ended, "The build failed: see App output.");
                return;
            }
            note("build done");
            then();
        });
        return;
    }
#endif
    std::vector<std::string> args = { "-NoProfile", "-ExecutionPolicy", "Bypass", "-File", e.root + "/build.ps1",
                                      "-Project", e.project, "-Debug" };
    if (e.platform == 0)
    {
        args.push_back("-Platform");
        args.push_back("windows");
        if (e.msvc)
        {
            args.push_back("-Compiler");
            args.push_back("msvc");
        }
    }
    run_tool(e.build, "powershell.exe", args, [then](int code, const std::string&) {
        if (E().state != Building)
            return;   // stopped meanwhile
        if (code != 0)
        {
            set_state(Ended, "The build failed: see App output.");
            return;
        }
        note("build done");
        then();
    });
}

void open_project_now(const std::string& path)
{
    Engine& e = E();
    e.project      = norm_path(path);
    e.project_name = file_name(e.project);
    find_tools();
    load_project_settings();
    // Recent: this one first.
    e.recent.erase(std::remove(e.recent.begin(), e.recent.end(), e.project), e.recent.end());
    e.recent.insert(e.recent.begin(), e.project);
    if (e.recent.size() > 12)
        e.recent.resize(12);
    save_recent();
    dil::settings::set_string("dildbg.last", e.project);

    ui::Dbg::set_project(e.project);
    ui::Dbg::set_projectName(e.project_name);
    ui::Dbg::set_recent(e.recent);
    const FileEntry tree = list_project(e.project);
    std::vector<ui::FileNode> files;
    for (const FileEntry& f : tree.children)
        files.push_back(to_ui(f));
    ui::Dbg::set_files(files);
    ui::Dbg::set_platform(e.platform);
    ui::Dbg::set_skipBuild(e.skip_build);
    ui::Dbg::set_compilerMsvc(e.msvc);

    // The file last open, else the first .dil.
    std::string first;
    std::function<void(const FileEntry&)> find_dil = [&](const FileEntry& f) {
        for (const FileEntry& c : f.children)
            if (first.empty())
            {
                if (!c.is_dir && extension(c.name) == "dil")
                    first = c.path;
                else if (c.is_dir)
                    find_dil(c);
            }
    };
    find_dil(tree);
    const std::string want = !e.file.empty() && exists(e.file) ? e.file : first;
    e.file.clear();
    if (!want.empty())
        open_file(want, 0);
    else
    {
        ui::Dbg::set_lines({});
        ui::Dbg::set_fileName("");
        ui::Dbg::set_filePath("");
    }
    publish_markers();
    publish_watches();
    if (e.platform == 1)
        refresh_devices();
    status(e.lldb_dap.empty() ? "Project " + e.project_name +
                                    " -- no lldb-dap yet: run tools/dil-debugger/fetch_llvm.sh"
                              : "Project " + e.project_name + ". F5 builds and runs it under the debugger.");
}

} // namespace

//-----------------------------------------------------------------------------
// What the Dbg global calls
//-----------------------------------------------------------------------------

void start()
{
    Engine& e = E();
    Json    r;
    if (dil::json::parse(dil::settings::get_string("dildbg.recent", "[]"), r))
        for (const Json& p : r)
            if (is_dir(p.to_string()))
                e.recent.push_back(p.to_string());
    ui::Dbg::set_recent(e.recent);
    e.just_my_code = dil::settings::get_bool("dildbg.justMyCode", true);
    ui::Dbg::set_justMyCode(e.just_my_code);
    ui::Dbg::set_hostName(host_name());
    find_tools();
    insp_wire();

    // dildbg [<project folder>] [--run] [--break <file.dil>:<line>]...
    std::string project;
    bool        run_now = false;
    std::vector<std::pair<std::string, int>> breaks;
    const std::vector<std::string> args = command_line();
    for (size_t i = 0; i < args.size(); ++i)
    {
        if (args[i] == "--run")
            run_now = true;
        else if (args[i] == "--break" && i + 1 < args.size())
        {
            const std::string b     = args[++i];
            const size_t      colon = b.rfind(':');
            if (colon != std::string::npos && colon > 1)
                breaks.emplace_back(b.substr(0, colon), std::atoi(b.c_str() + colon + 1));
        }
        else if (is_dir(args[i]))
            project = args[i];
    }
    const std::string last = dil::settings::get_string("dildbg.last", "");
    if (!project.empty())
        open_project_now(project);
    else if (!last.empty() && is_dir(last))
        open_project_now(last);
    else if (e.lldb_dap.empty())
        status("Open a project to begin. (No lldb-dap found yet: tools/dil-debugger/fetch_llvm.sh)");
    for (const auto& b : breaks)
    {
        // A file named alone is the project's: the first one of that name.
        std::string path = b.first;
        if (!exists(path) && !e.project.empty())
        {
            std::function<void(const FileEntry&)> find = [&](const FileEntry& f) {
                for (const FileEntry& c : f.children)
                    if (c.is_dir)
                        find(c);
                    else if (c.name == file_name(b.first) && !exists(path))
                        path = c.path;
            };
            find(list_project(e.project));
        }
        if (exists(path))
        {
            e.bps[norm_path(path)].insert(b.second);
            publish_markers();
        }
    }
    if (run_now && !e.project.empty())
        dil::after(0, [] { run(); });
}

void pick_project()
{
    Engine&           e    = E();
    const std::string path = pick_folder(e.project.empty() ? e.root : parent_dir(e.project));
    if (!path.empty())
        open_project(path);
}

void open_project(const std::string& path)
{
    Engine& e = E();
    if (path.empty() || !is_dir(path))
        return;
    if (e.state >= Building && e.state <= Stopped)
    {
        status("Stop the session before opening another project.");
        return;
    }
    save_project();
    open_project_now(path);
}

void open_file(const std::string& path, int reveal_line)
{
    Engine&           e = E();
    const std::string p = norm_path(path);
    if (p != e.file)
    {
        std::string text;
        if (!read_file(p, text))
        {
            status("Cannot read " + p);
            return;
        }
        e.file     = p;
        e.file_ext = extension(p);
        publish_code(text);
        ui::Dbg::set_filePath(e.file);
        ui::Dbg::set_fileName(file_name(e.file));
        ui::Dbg::set_currentLine(0);
        ui::Dbg::set_selectedLine(0);
        publish_markers();
        save_project();
    }
    if (reveal_line > 0)
        reveal(reveal_line);
}

void toggle_breakpoint(int line)
{
    Engine& e = E();
    if (e.file.empty() || line < 1)
        return;
    std::set<int>& lines = e.bps[e.file];
    if (!lines.erase(line))
        lines.insert(line);
    if (lines.empty())
        e.bps.erase(e.file);
    publish_markers();
    send_breakpoints_for(e.file);
    save_project();
}

namespace {

// The Breakpoints panel's row i: a (path, line), or a change breakpoint.
bool breakpoint_at(int index, std::string& path, int& line, int& fn_index)
{
    Engine& e = E();
    int     i = 0;
    fn_index  = -1;
    for (const auto& kv : e.bps)
        for (int l : kv.second)
            if (i++ == index)
            {
                path = kv.first;
                line = l;
                return true;
            }
    if (index - i >= 0 && index - i < (int)e.fn_bps.size())
    {
        fn_index = index - i;
        return true;
    }
    return false;
}

} // namespace

void remove_breakpoint(int index)
{
    Engine&     e = E();
    std::string path;
    int         line = 0, fn = -1;
    if (!breakpoint_at(index, path, line, fn))
        return;
    if (fn >= 0)
    {
        e.fn_bps.erase(e.fn_bps.begin() + fn);
        send_function_breakpoints();
    }
    else
    {
        e.bps[path].erase(line);
        if (e.bps[path].empty())
            e.bps.erase(path);
        send_breakpoints_for(path);
    }
    publish_markers();
    save_project();
}

void show_breakpoint(int index)
{
    std::string path;
    int         line = 0, fn = -1;
    if (breakpoint_at(index, path, line, fn) && fn < 0)
        open_file(path, line);
}

void clear_breakpoints()
{
    Engine&                  e = E();
    std::vector<std::string> files;
    for (const auto& kv : e.bps)
        files.push_back(kv.first);
    e.bps.clear();
    e.fn_bps.clear();
    for (const std::string& f : files)
        send_breakpoints_for(f);
    send_function_breakpoints();
    publish_markers();
    save_project();
}

void break_on_change(const std::string& what)
{
    Engine& e = E();
    if (what.find('.') == std::string::npos)
    {
        status("A property change is written Component.property, as CalcKey.label");
        return;
    }
    e.fn_bps.push_back(what);
    send_function_breakpoints();
    publish_markers();
    save_project();
}

void set_platform(int platform)
{
    Engine& e = E();
    e.platform = platform == 1 ? 1 : 0;
    ui::Dbg::set_platform(e.platform);
    if (e.platform == 1)
        refresh_devices();
    save_project();
}

void set_device(int index)
{
    Engine& e = E();
    if (index < 0 || index >= (int)e.device_serials.size())
        return;
    e.device        = index;
    e.device_wanted = e.device_serials[(size_t)index];
    ui::Dbg::set_deviceIndex(index);
    save_project();
}

void refresh_devices()
{
    Engine& e = E();
    if (e.adb.empty())
    {
        ui::Dbg::set_devices({});
        return;
    }
    run_tool(e.devices_probe, e.adb, { "devices", "-l" }, [](int, const std::string& out) {
        Engine& e = E();
        e.device_serials.clear();
        e.device_labels.clear();
        size_t at = 0;
        while (at < out.size())
        {
            size_t      nl   = out.find('\n', at);
            std::string line = out.substr(at, nl == std::string::npos ? std::string::npos : nl - at);
            at               = nl == std::string::npos ? out.size() : nl + 1;
            if (line.find(" device ") == std::string::npos && line.find("\tdevice") == std::string::npos)
                continue;
            const std::string s = line.substr(0, line.find_first_of(" \t"));
            std::string       model;
            const size_t      m = line.find("model:");
            if (m != std::string::npos)
                model = line.substr(m + 6, line.find(' ', m) - m - 6);
            e.device_serials.push_back(s);
            e.device_labels.push_back(model.empty() ? s : model + "  (" + s + ")");
        }
        e.device = 0;
        for (size_t i = 0; i < e.device_serials.size(); ++i)
            if (e.device_serials[i] == e.device_wanted)
                e.device = (int)i;
        ui::Dbg::set_devices(e.device_labels);
        ui::Dbg::set_deviceIndex(e.device);
    }, false);
}

void set_skip_build(bool on)
{
    E().skip_build = on;
    ui::Dbg::set_skipBuild(on);
    save_project();
}

void set_just_my_code(bool on)
{
    Engine& e = E();
    e.just_my_code = on;
    ui::Dbg::set_justMyCode(on);
    dil::settings::set_bool("dildbg.justMyCode", on);
    if (e.state == Stopped && e.dap)
        fetch_stop(e.thread);
}

void set_compiler_msvc(bool on)
{
    E().msvc = on;
    ui::Dbg::set_compilerMsvc(on);
    save_project();
}

void run()
{
    Engine& e = E();
    if (e.project.empty())
    {
        pick_project();
        return;
    }
    if (e.state >= Building && e.state <= Stopped)
        return;
    e.output.clear();
    e.console.clear();
    log_output("", 0);
    log_console("", 3);
    if (e.skip_build)
        after_build(false);
    else
        build_then([] { after_build(false); });
}

void attach()
{
    Engine& e = E();
    if (e.project.empty() || (e.state >= Building && e.state <= Stopped))
        return;
    after_build(true);
}

void resume()
{
    Engine& e = E();
    if (e.dap && e.state == Stopped)
    {
        e.dap->continue_(e.thread);
        set_state(Running, "Running");
        clear_stop_views();
    }
}

void pause()
{
    Engine& e = E();
    if (e.dap && e.state == Running)
        e.dap->pause(e.thread);
}

void step_over()
{
    Engine& e = E();
    if (e.dap && e.state == Stopped)
    {
        e.stepping_in = false;
        e.dap->next(e.thread);
        set_state(Running, std::string());
    }
}

void step_in()
{
    Engine& e = E();
    if (e.dap && e.state == Stopped)
    {
        e.stepping_in = true;
        e.auto_steps  = 40;
        e.dap->step_in(e.thread);
        set_state(Running, std::string());
    }
}

void step_out()
{
    Engine& e = E();
    if (e.dap && e.state == Stopped)
    {
        e.stepping_in = false;
        e.dap->step_out(e.thread);
        set_state(Running, std::string());
    }
}

void stop()
{
    Engine& e = E();
    if (e.state == Building)
    {
        e.build.kill();
        set_state(Ended, "Build stopped.");
        return;
    }
    if (e.state == Starting && !e.dap)
    {
        end_session("Stopped.");
        return;
    }
    if (e.dap)
    {
        e.dap->disconnect(true, [](const dap::Response&) {
            if (E().dap)
                end_session("Stopped.");
        });
        // An adapter that does not answer goes anyway.
        dil::after(5000, [] {
            if (E().dap && E().state != Ended)
                end_session("Stopped.");
        });
    }
}

void restart()
{
    Engine& e = E();
    if (e.state >= Starting && e.state <= Stopped)
    {
        e.restart_pending = true;
        stop();
    }
}

void select_frame(int index)
{
    Engine& e = E();
    if (e.state == Stopped && index >= 0 && index < (int)e.shown.size())
        load_frame(index);
}

void select_thread(int id)
{
    Engine& e = E();
    if (e.state == Stopped && e.dap)
        fetch_stop(id);
}

void expand_variable(const std::string& key)
{
    // Locals are renamed in their scope; their children keep their names.
    fetch_children(key, false);
}

void add_watch(const std::string& expr)
{
    Engine& e = E();
    e.watches.push_back(expr);
    save_project();
    if (e.state == Stopped)
        refresh_watches();
    else
        publish_watches();
}

void remove_watch(int index)
{
    Engine& e = E();
    if (index < 0 || index >= (int)e.watches.size())
        return;
    e.watches.erase(e.watches.begin() + index);
    if (index < (int)e.watch_values.size())
        e.watch_values.erase(e.watch_values.begin() + index);
    save_project();
    publish_watches();
}

void evaluate(const std::string& expr)
{
    Engine& e = E();
    log_console("> " + expr, 2);
    if (!e.dap)
    {
        log_console("(no session)", 3);
        return;
    }
    const int frame_id = e.frame_sel >= 0 && e.frame_sel < (int)e.shown.size()
                             ? e.frames[(size_t)e.shown[(size_t)e.frame_sel]].raw.id
                             : 0;
    evaluate_dil(expr, frame_id, "repl", [](bool ok, std::string r) { log_console(r, ok ? 0 : 1); });
}

void open_in_editor()
{
    Engine& e = E();
    if (e.file.empty())
        return;
    if (e.zed.empty())
    {
        status("Zed was not found on PATH.");
        return;
    }
    const int line = ui::Dbg::currentLine() > 0 ? ui::Dbg::currentLine() : std::max(1, ui::Dbg::revealLine());
    if (!start_detached(e.zed, { e.file + ":" + std::to_string(line) }))
        status("Zed would not start.");
}

void clear_output()
{
    Engine& e = E();
    e.output.clear();
    log_output("", 0);
}


//-----------------------------------------------------------------------------
// The live inspector and hot reload
//-----------------------------------------------------------------------------
//
// A debug build runs an inspector server (dil/debug/dil_inspect.h). Once the
// app is running DILdbg connects to it -- 127.0.0.1 on the desktop, through
// `adb forward` to the app's abstract socket on a phone -- and the Inspector
// tab reads the element tree and properties, writes a property, picks an
// element by tapping it, and shows the frame's counts.
//
// Hot reload is a state-kept restart (re-asked during G6): every property the
// screen's components can be given is taken over the connection, the app is
// stopped, built again and started under the debugger, and the properties are
// given back once it answers. On save of a .dil (when "Reload on save" is on)
// or the Reload button.

namespace {

struct Insp
{
    bool                      connecting = false;
    int                       tries      = 0;
    std::string               selected;
    bool                      picking    = false;
    bool                      hot        = false;
    bool                      reload_pending = false;
    Json                      reload_state;
    dil::TimerHandle          watch;
    std::map<std::string, long long> stamps;   // .dil path -> its last write
};

Insp& I()
{
    static Insp* i = new Insp;
    return *i;
}

ui::InspNode insp_node(const Json& n)
{
    ui::InspNode o;
    std::string label = n.get("kind").str();
    if (n.has("id"))
        label += "  #" + n.get("id").str();
    if (n.has("text") && !n.get("text").str().empty())
    {
        std::string t = n.get("text").str();
        if (t.size() > 40)
            t = t.substr(0, 37) + "...";
        label += "  \"" + t + "\"";
    }
    o.label   = label;
    o.node    = n.get("node").str();
    o.visible = n.get("visible").to_bool(true);
    for (const Json& c : n.get("children"))
        o.children.push_back(insp_node(c));
    return o;
}

void insp_publish_props(const Json& props)
{
    std::vector<ui::InspProp> rows;
    for (const Json& p : props)
    {
        ui::InspProp r;
        r.name     = p.get("name").str();
        r.type     = p.get("type").str();
        const Json& v = p.get("value");
        r.value    = v.is_string() ? v.str() : v.dump();
        r.editable = p.get("editable").to_bool();
        r.from     = p.get("from").str();
        rows.push_back(r);
    }
    ui::Dbg::set_inspProps(rows);
}

void insp_restore_if_pending()
{
    Insp& in = I();
    if (in.reload_state.is_null())
        return;
    Json req;
    req.set("op", "restore");
    req.set("state", in.reload_state);
    in.reload_state = Json();
    insp::request(req, [](const Json& r) {
        const Json& x = r.get("result");
        note("hot reload: " + std::to_string(x.get("restored").to_int()) + " properties put back, " +
             std::to_string(x.get("dropped").to_int()) + " renamed or retyped since (they start fresh)");
    });
}

void insp_connected()
{
    Insp& in = I();
    in.connecting = false;
    ui::Dbg::set_inspConnected(true);
    note("inspector connected");
    insp_restore_if_pending();
    inspect_refresh();
}

void insp_try_connect()
{
    Engine& e  = E();
    Insp&   in = I();
    if (e.state != Running && e.state != Stopped)
    {
        in.connecting = false;
        return;
    }
    if (insp::connected())
        return;
    auto again = [] {
        Insp& in = I();
        if (++in.tries > 20)
        {
            in.connecting = false;
            note("no inspector answered (a build without -Debug has none)");
            return;
        }
        dil::after(500, insp_try_connect);
    };
    if (e.platform == 0)
    {
        // Its own inspector, not another DIL app's on the same ports.
        insp::connect(47321, [again](bool ok) {
            if (ok)
                insp_connected();
            else
                again();
        }, e.app_pid);
        return;
    }
    // A phone: the app's abstract socket, through a forward.
    if (e.package.empty() || e.device_serials.empty())
    {
        in.connecting = false;
        return;
    }
    const std::string serial = e.device_serials[(size_t)std::max(0, std::min(e.device, (int)e.device_serials.size() - 1))];
    adb({ "-s", serial, "forward", "tcp:47340", "localabstract:dil-inspect-" + e.package },
        [again](int code, const std::string&) {
            if (code != 0)
            {
                again();
                return;
            }
            insp::connect(47340, [again](bool ok) {
                if (ok)
                    insp_connected();
                else
                    again();
            });
        },
        false);
}

void insp_start()
{
    Insp& in = I();
    if (in.connecting || insp::connected())
        return;
    in.connecting = true;
    in.tries      = 0;
    dil::after(600, insp_try_connect);
}

// What the inspector shows of an app that is no longer connected: nothing.
void insp_clear_view()
{
    I().picking = false;
    ui::Dbg::set_inspConnected(false);
    ui::Dbg::set_inspPicking(false);
    ui::Dbg::set_inspTree({});
    ui::Dbg::set_inspProps({});
    ui::Dbg::set_inspSelected("");
    ui::Dbg::set_inspCounts("");
}

void insp_stop()
{
    insp::disconnect();
    I().connecting = false;
    insp_clear_view();
}

// Every .dil of the project, by its last write: what "Reload on save" compares.
void insp_scan(std::map<std::string, long long>& out)
{
    std::error_code ec;
    const std::string skip1 = "/build", skip2 = "/out";
    // UTF-8 both ways: a project under a folder named outside the ANSI code
    // page was not found here, and a generic_string() of one threw.
    for (auto it = std::filesystem::recursive_directory_iterator(std::filesystem::u8path(E().project), ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec))
    {
        const std::string p = norm_path(it->path().u8string());
        // Its own error code for each entry: `ec` drives the walk, and a
        // broken link's status() set it, ending the walk there (review 2026-11-21).
        std::error_code entry_ec;
        if (it->is_directory(entry_ec))
        {
            const std::string name = file_name(p);
            if (name == "build" || name == "out" || name == ".git" || name == "node_modules")
                it.disable_recursion_pending();
            continue;
        }
        if (extension(p) != "dil")
            continue;
        const auto t = std::filesystem::last_write_time(it->path(), entry_ec);
        if (!entry_ec)
            out[p] = (long long)t.time_since_epoch().count();
    }
    (void)skip1;
    (void)skip2;
}

void insp_watch_tick()
{
    Engine& e  = E();
    Insp&   in = I();
    if (!in.hot || e.project.empty())
        return;
    std::map<std::string, long long> now;
    insp_scan(now);
    const bool changed = !in.stamps.empty() && now != in.stamps;
    in.stamps.swap(now);
    if (changed && (e.state == Running || e.state == Stopped) && !in.reload_pending)
        reload_now();
}

} // namespace

void inspect_refresh()
{
    Json req;
    req.set("op", "tree");
    insp::request(req, [](const Json& r) {
        if (!r.get("ok").to_bool())
            return;
        std::vector<ui::InspNode> roots;
        roots.push_back(insp_node(r.get("root")));
        ui::Dbg::set_inspTree(roots);
        if (!I().selected.empty())
            inspect_select(I().selected);
    });
    inspect_counts();
}

void inspect_select(const std::string& node)
{
    I().selected = node;
    ui::Dbg::set_inspSelected(node);
    Json hl;
    hl.set("op", "highlight");
    hl.set("node", node);
    insp::request(hl, nullptr);
    Json req;
    req.set("op", "props");
    req.set("node", node);
    insp::request(req, [](const Json& r) {
        if (r.get("ok").to_bool())
            insp_publish_props(r.get("props"));
        else
        {
            ui::Dbg::set_inspProps({});
            status("Inspector: " + r.get("error").str());
        }
    });
}

void inspect_set(const std::string& name, const std::string& value)
{
    if (I().selected.empty())
        return;
    Json req;
    req.set("op", "set");
    req.set("node", I().selected);
    req.set("name", name);
    req.set("value", value);
    insp::request(req, [name](const Json& r) {
        if (!r.get("ok").to_bool())
            status("Inspector: " + name + ": " + r.get("error").str());
        inspect_select(I().selected);
    });
}

void inspect_pick(bool on)
{
    I().picking = on;
    ui::Dbg::set_inspPicking(on);
    Json req;
    req.set("op", "pick");
    req.set("on", on);
    insp::request(req, nullptr);
    if (on)
        status("Inspector: tap an element in the app");
}

void inspect_counts()
{
    Json req;
    req.set("op", "counts");
    insp::request(req, [](const Json& r) {
        if (!r.get("ok").to_bool())
            return;
        const Json& c = r.get("counts");
        const Json& f = c.get("frame");
        std::string text = "last frame: " + std::to_string(f.get("measures").to_int()) + " measured, " +
                           std::to_string(f.get("arranges").to_int()) + " arranged, " +
                           std::to_string(f.get("measure_hits").to_int()) + " measures kept, " +
                           std::to_string(c.get("gpu").get("layers_drawn").to_int()) + " layers drawn, " +
                           std::to_string(c.get("gpu").get("layers_cached").to_int()) + " cached";
        for (const Json& comp : c.get("components"))
        {
            text += "\n" + comp.get("name").str() + (comp.get("path").str().empty() ? "" : "  (" + comp.get("path").str() + ")") +
                    ": " + std::to_string(comp.get("flushes").to_int()) + " flushes, " +
                    std::to_string(comp.get("layout_passes").to_int()) + " layout passes";
            for (const Json& b : comp.get("blocks"))
                text += "\n    " + b.get("name").str() + ": " + std::to_string(b.get("live").to_int()) + " live, " +
                        std::to_string(b.get("spare").to_int()) + " spare, " + std::to_string(b.get("made").to_int()) +
                        " made";
        }
        ui::Dbg::set_inspCounts(text);
    });
}

void set_hot_reload(bool on)
{
    Insp& in = I();
    in.hot   = on;
    ui::Dbg::set_hotReload(on);
    in.stamps.clear();
    if (on)
    {
        insp_scan(in.stamps);
        if (!in.watch.active())
            in.watch = dil::every(1000, insp_watch_tick);
    }
    else
        in.watch.cancel();
    save_project();
}

void reload_now()
{
    Engine& e  = E();
    Insp&   in = I();
    if (e.state != Running && e.state != Stopped)
    {
        run();
        return;
    }
    if (in.reload_pending)
        return;
    in.reload_pending = true;
    status("Hot reload: keeping the app's state…");
    auto go = [] {
        Engine& e         = E();
        e.restart_pending = false;
        stop();
    };
    if (!insp::connected())
    {
        note("hot reload: no inspector connection, so nothing is kept");
        go();
        return;
    }
    Json req;
    req.set("op", "snapshot");
    insp::request(req, [go](const Json& r) {
        if (r.get("ok").to_bool())
        {
            I().reload_state = r.get("state");
            note("hot reload: " + std::to_string(I().reload_state.size()) + " properties kept");
        }
        go();
    });
}

namespace {

// After a session ends: true when a hot reload is waiting, which then builds
// and starts the app again (the state goes back once the inspector answers).
bool insp_end_session()
{
    Insp& in = I();
    if (!in.reload_pending)
        return false;
    in.reload_pending = false;
    dil::after(0, [] {
        Engine&    e    = E();
        const bool skip = e.skip_build;
        e.skip_build    = false;   // a reload always builds
        run();
        e.skip_build = skip;
    });
    return true;
}

} // namespace

// The project's "Reload on save", and the picked element (called from start()).
void insp_wire()
{
    insp::on_event([](const insp::Json& ev) {
        if (ev.get("ev").str() == "picked")
        {
            I().picking = false;
            ui::Dbg::set_inspPicking(false);
            if (!ev.get("node").is_null())
            {
                inspect_refresh();
                inspect_select(ev.get("node").str());
            }
        }
    });
    insp::on_closed([] {
        insp_clear_view();
        note("inspector disconnected");
    });
}

} // namespace dildbg
