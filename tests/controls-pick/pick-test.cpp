// dil::platform's pickers (dil_pick.cpp) and the FileDialog control's native
// half (dil_file_dialog.cpp) against fake hooks: filter parsing, the MIME
// types Android's picker gets, and answers reaching -- or, once the control
// has gone or asked again, not reaching -- the control. Run by pick-test.ps1.
// The platform halves (DilResultActivity, the Windows dialogs) are checked by
// hand with samples/pickprobe.

#include <cstdio>
#include <string>
#include <vector>

#include "dil/runtime/dil_file_dialog.h"
#include "dil/runtime/dil_pick.h"

using namespace dil;

static int g_checks = 0, g_failed = 0;

static void check(bool ok, const std::string& what)
{
    ++g_checks;
    if (!ok)
    {
        ++g_failed;
        std::printf("FAIL %s\n", what.c_str());
    }
}

// ---- fake hooks: remember the request, answer when the test says -----------

static platform::OpenRequest g_open;
static platform::SaveRequest g_save;
static platform::PickDone    g_done;
static int                   g_opens = 0, g_saves = 0;

static bool fake_open(const platform::OpenRequest& q, platform::PickDone done)
{
    g_open = q;
    g_done = done;
    ++g_opens;
    return true;
}

static bool fake_save(const platform::SaveRequest& q, platform::PickDone done)
{
    g_save = q;
    g_done = done;
    ++g_saves;
    return true;
}

static void answer(bool ok, const std::string& path)
{
    platform::PickResult r;
    r.ok   = ok;
    r.path = path;
    if (g_done)
        g_done(r);
}

// ---- a pretend control -------------------------------------------------------

struct Control
{
    int                      answers = 0;
    bool                     ok      = false;
    std::string              path;
    std::vector<std::string> paths;
    std::string              error;
};

static void on_answer(void* self, const file_dialog::Outcome& o)
{
    Control* c = static_cast<Control*>(self);
    ++c->answers;
    c->ok    = o.ok;
    c->path  = o.path;
    c->paths = o.paths;
    c->error = o.error;
}

static void filters()
{
    auto f = file_dialog::parse_filters({ "Zip files (*.zip)", "Images (*.png *.jpg)", "All files (*)" });
    check(f.size() == 3, "three filters");
    check(f[0].label == "Zip files" && f[0].patterns == std::vector<std::string>{ "*.zip" }, "label and pattern");
    check(f[1].patterns == (std::vector<std::string>{ "*.png", "*.jpg" }), "two patterns");
    check(f[2].patterns == std::vector<std::string>{ "*.*" }, "* is every file");

    auto bare = file_dialog::parse_filters({ "*.db", "", "  (*.hex)" });
    check(bare.size() == 2, "a bare pattern list counts, an empty one does not");
    check(bare[0].label == "*.db" && bare[0].patterns == std::vector<std::string>{ "*.db" }, "bare list");
    check(bare[1].patterns == std::vector<std::string>{ "*.hex" }, "no label");

    check(file_dialog::mime_types_for(file_dialog::parse_filters({ "Zip (*.zip)" })) ==
              std::vector<std::string>{ "application/zip" }, "zip's type");
    check(file_dialog::mime_types_for(file_dialog::parse_filters({ "Pictures (*.png *.JPG *.jpeg)" })) ==
              (std::vector<std::string>{ "image/png", "image/jpeg" }), "image types, once each, any case");
    check(file_dialog::mime_types_for(file_dialog::parse_filters({ "Zip (*.zip)", "All (*)" })).empty(),
          "any file among them: anything");
    check(file_dialog::mime_types_for(file_dialog::parse_filters({ "Firmware (*.hex)" })).empty(),
          "an unknown extension: anything, rather than hiding it");
}

static void no_hooks()
{
    platform::set_pick_hooks(nullptr, nullptr, nullptr);
    check(!platform::can_open_file() && !platform::can_save_file() && !platform::can_capture_photo(),
          "no host, nothing on offer");
    bool called = false;
    check(!platform::open_file({}, [&](const platform::PickResult&) { called = true; }), "open: false");
    check(!platform::capture_photo("x.jpg", [&](const platform::PickResult&) { called = true; }), "photo: false");
    check(!called, "and done is never called");

    Control c;
    check(!file_dialog::open(&c, false, "", {}, "", "", &on_answer), "the dialog says it could not open");
    check(c.answers == 0, "no answer without a dialog");
}

static void answers()
{
    platform::set_pick_hooks(&fake_open, &fake_save, nullptr);
    check(platform::can_open_file() && platform::can_save_file() && !platform::can_capture_photo(),
          "the desktop's set: open and save, no camera");

    Control c;
    check(file_dialog::open(&c, false, "Pick", { "Zip files (*.zip)" }, "", "", &on_answer), "open starts");
    check(g_open.title == "Pick" && g_open.filters.size() == 1 && g_open.mime_types.size() == 1 &&
              g_open.dest_path.empty(), "the request as asked");
    check(c.answers == 0, "no answer inside the call");
    answer(true, "/tmp/a.zip");
    check(c.answers == 1 && c.ok && c.path == "/tmp/a.zip", "the answer reaches the control");
    answer(true, "/tmp/again.zip");
    check(c.answers == 1, "one answer per request");

    check(file_dialog::open(&c, true, "", { "Text (*.txt)" }, "notes.txt", "/src/notes.txt", &on_answer),
          "save starts");
    check(g_save.suggested_name == "notes.txt" && g_save.source_path == "/src/notes.txt" &&
              g_save.mime_type == "text/plain", "the save request");
    answer(false, "");
    check(c.answers == 2 && !c.ok, "a cancel reaches it too");

    // A control that goes before its answer hears nothing.
    Control gone;
    file_dialog::open(&gone, false, "", {}, "", "", &on_answer);
    file_dialog::leave(&gone);
    answer(true, "/tmp/late");
    check(gone.answers == 0, "left: the late answer is dropped");

    // Asking again: the first request's answer is stale.
    Control twice;
    file_dialog::open(&twice, false, "", {}, "", "", &on_answer);
    const platform::PickDone first = g_done;
    file_dialog::open(&twice, false, "", {}, "", "", &on_answer);
    platform::PickResult r;
    r.ok   = true;
    r.path = "/first";
    first(r);
    check(twice.answers == 0, "the superseded answer is dropped");
    answer(true, "/second");
    check(twice.answers == 1 && twice.path == "/second", "the latest one is heard");
}

// The defaultSuffix rule (review 2026-11-21d #2, #3).
static void suffixes()
{
    const platform::FileFilter zip{ "Zip", { "*.zip" } };
    const platform::FileFilter any{ "All", { "*.*" } };
    const platform::FileFilter two{ "Logs", { "*.log", "*.txt" } };
    using platform::with_default_suffix;
    check(with_default_suffix("backup", "adbk") == "backup.adbk", "no extension: the suffix");
    check(with_default_suffix("backup", ".adbk") == "backup.adbk", "a leading dot is dropped");
    check(with_default_suffix("Report.ZIP", "zip") == "Report.ZIP", "any case: kept");
    check(with_default_suffix("photo.png", "jpg") == "photo.png", "another extension: kept");
    check(with_default_suffix("notes.", "txt") == "notes.", "a dot already: kept");
    check(with_default_suffix("backup", "") == "backup", "no suffix: nothing added");
    check(with_default_suffix("", "zip") == "", "no name: nothing to add to");
    check(with_default_suffix("backup", "adbk", &zip) == "backup.zip", "the chosen filter's comes first");
    check(with_default_suffix("backup", "adbk", &any) == "backup.adbk", "a filter with none to give: the suffix");
    check(with_default_suffix("app", "log", &two) == "app.log", "the filter's first pattern");
    check(with_default_suffix("C:\\dir.d\\log", "log") == "C:\\dir.d\\log.log", "a folder's dot does not count");
    check(with_default_suffix("/home/a.b/log", "log") == "/home/a.b/log.log", "nor with slashes");
    check(with_default_suffix("C:\\dir\\", "log") == "C:\\dir\\", "a folder gets none");
}

// Suffix, multiple picks and errors through the control's half.
static void more_answers()
{
    platform::set_pick_hooks(&fake_open, &fake_save, nullptr);

    Control c;
    file_dialog::open(&c, true, "", { "Deck backup (*.adbk)", "All files (*)" }, "deck-2026", "",
                      &on_answer, 0, ".adbk");
    check(g_save.default_suffix == "adbk", "the suffix reaches the dialog without its dot");
    check(g_save.suggested_name == "deck-2026.adbk", "the suggestion is given it");
    check(g_save.source_path.empty(), "no source: nothing to copy");
    file_dialog::open(&c, true, "", { "Text (*.txt)" }, "notes", "/src", &on_answer);
    check(g_save.suggested_name == "notes" && g_save.default_suffix.empty(), "no suffix: as given");

    platform::PickResult bad;
    bad.error = "cannot write X";
    g_done(bad);
    check(c.answers == 1 && !c.ok && c.error == "cannot write X", "the error reaches the control");
    file_dialog::open(&c, true, "", {}, "n", "/src", &on_answer);
    platform::PickResult cancel;
    g_done(cancel);
    check(c.answers == 2 && c.error.empty(), "a cancel has none");

    file_dialog::open(&c, false, "", {}, "", "", &on_answer, 0, "", true);
    check(g_open.multiple, "OpenFiles asks for several");
    platform::PickResult many;
    many.ok    = true;
    many.paths = { "/a", "/b", "/c" };
    g_done(many);
    check(c.answers == 3 && c.ok && c.path == "/a" && c.paths.size() == 3, "every file, the first as path");

    file_dialog::open(&c, false, "", {}, "", "", &on_answer);
    check(!g_open.multiple, "OpenFile asks for one");
    answer(true, "/one");
    check(c.paths == std::vector<std::string>{ "/one" }, "one file: paths holds it");
}

// currentFolder and acceptLabel reach the platform's request (controls review
// 2026-12-25e: they were taken and dropped).
static platform::FolderRequest g_folder;
static bool fake_folder(const platform::FolderRequest& q, platform::PickDone done)
{
    g_folder = q;
    g_done   = done;
    return true;
}

static void where_it_opens()
{
    using file_dialog::local_path;
    check(local_path("C:/Users/me") == "C:/Users/me" && local_path("/home/me") == "/home/me", "a path is itself");
    check(local_path("file:///C:/Users/me") == "C:/Users/me", "a file: URL with a drive");
    check(local_path("file:///home/me/My%20Files") == "/home/me/My Files", "a file: URL, its %XX read");
    check(local_path("content://tree/primary").empty() && local_path("").empty(), "another scheme: nothing");

    platform::set_pick_hooks(&fake_open, &fake_save, nullptr);
    platform::set_folder_hook(&fake_folder);
    Control c;
    file_dialog::open(&c, false, "", {}, "", "", &on_answer, 0, "", false, "file:///home/me");
    check(g_open.start_dir == "/home/me", "an open starts in currentFolder");
    answer(false, "");
    file_dialog::open(&c, true, "", {}, "a.txt", "", &on_answer, 0, "", false, "/srv/out");
    check(g_save.start_dir == "/srv/out", "a save too");
    answer(false, "");
    file_dialog::open(&c, false, "", {}, "", "", &on_answer);
    check(g_open.start_dir.empty(), "none asked: none sent");
    answer(false, "");

    check(file_dialog::open_folder(&c, "Export to", &on_answer, "file:///C:/out", "Export here"), "a folder starts");
    check(g_folder.title == "Export to" && g_folder.start_dir == "C:/out" && g_folder.accept_label == "Export here",
          "the folder request: where, and the button's word");
    const int before = c.answers;
    answer(true, "C:/out/2026");
    check(c.answers == before + 1 && c.ok && c.path == "C:/out/2026", "its answer reaches the control");
    platform::set_folder_hook(nullptr);
}

int main()
{
    filters();
    no_hooks();
    answers();
    suffixes();
    more_answers();
    where_it_opens();
    std::printf("\n%d checks, %d failed\n", g_checks, g_failed);
    return g_failed ? 1 : 0;
}
