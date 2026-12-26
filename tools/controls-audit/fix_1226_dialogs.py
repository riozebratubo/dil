"""Controls review 2026-12-25e, what was left (2026-12-26): FileDialog's and
FolderDialog's `currentFolder`, and FolderDialog's `acceptLabel`, were taken
and dropped. They now reach the platform's dialog where it has a place for
them: Windows (the shell dialogs), Linux (the portal's current_folder and
accept_label), macOS (the panels' directoryURL). Android's pickers start where
the system says and have their own words; `rejectLabel` and the option bits
have no counterpart in any of them and stay as they were, said so.

Run once.
"""
import os
from edit_lib import sub, report

ROOT = os.path.normpath(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", ".."))


def p(rel):
    return os.path.join(ROOT, rel.replace("/", os.sep))


# ---- the requests -----------------------------------------------------------------------
H = p("dil/runtime/dil_pick.h")
sub(H, """    // files themselves.
    bool                     multiple = false;
};
""", """    // files themselves.
    bool                     multiple = false;
    // The folder the dialog opens in (a local path), where the platform's
    // dialog can be told: Windows, Linux, macOS. Empty: where it last was.
    std::string              start_dir;
};
""")
sub(H, """    // this one when the filter has none to give ("*"). Empty: nothing added.
    std::string             default_suffix;
};
""", """    // this one when the filter has none to give ("*"). Empty: nothing added.
    std::string             default_suffix;
    // The folder the dialog opens in, as OpenRequest's. A suggested_name that
    // is a whole path opens in its own folder instead.
    std::string             start_dir;
};
""")
sub(H, """    // for a clone). The desktop ignores it: the caller skips what it does not want.
    std::vector<std::string> skip_names;
};
""", """    // for a clone). The desktop ignores it: the caller skips what it does not want.
    std::vector<std::string> skip_names;
    // The folder the dialog opens in, as OpenRequest's.
    std::string              start_dir;
    // The word on the button that takes the folder, where the dialog has one
    // to set (Windows, Linux, macOS). Empty: the platform's own.
    std::string              accept_label;
};
""")

# ---- the controls' glue -----------------------------------------------------------------
FH = p("dil/runtime/dil_file_dialog.h")
sub(FH, """// `options` is the dialog's option bits: 0x4 DontConfirmOverwrite is the one
// that changes anything here.
bool open(void* self, bool save, const std::string& title, const std::vector<std::string>& name_filters,
          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options = 0, const std::string& default_suffix = std::string(), bool multiple = false);
""", """// `options` is the dialog's option bits: 0x4 DontConfirmOverwrite is the one
// that changes anything here. `current_folder` is where the dialog opens, a
// path or a file: URL (see local_path), on the platforms that can be told.
bool open(void* self, bool save, const std::string& title, const std::vector<std::string>& name_filters,
          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options = 0, const std::string& default_suffix = std::string(), bool multiple = false,
          const std::string& current_folder = std::string());

// A control's `currentFolder` as a local path: "file:///C:/Users/me" is
// "C:/Users/me", "file:///home/me" is "/home/me", its %XX read; a plain path
// is itself. A URL of another scheme is nothing: the dialog opens where it
// would have.
std::string local_path(const std::string& path_or_url);
""")
sub(FH, """// (see platform::FolderRequest). False when the platform has no folder picker.
bool open_folder(void* self, const std::string& title, Answer answer);
""", """// (see platform::FolderRequest). False when the platform has no folder picker.
// `current_folder` as open()'s; `accept_label` is the word on the button that
// takes the folder, where the platform's dialog has one to set.
bool open_folder(void* self, const std::string& title, Answer answer,
                 const std::string& current_folder = std::string(),
                 const std::string& accept_label = std::string());
""")

FC = p("dil/runtime/dil_file_dialog.cpp")
sub(FC, """static Outcome outcome_of(const platform::PickResult& r)
""", """std::string local_path(const std::string& path_or_url)
{
    const size_t scheme = path_or_url.find("://");
    if (scheme == std::string::npos)
        return path_or_url;
    if (path_or_url.compare(0, 7, "file://") != 0)
        return std::string();
    std::string out;
    for (size_t i = 7; i < path_or_url.size(); ++i)
    {
        const char ch = path_or_url[i];
        if (ch == '%' && i + 2 < path_or_url.size() && std::isxdigit((unsigned char)path_or_url[i + 1]) &&
            std::isxdigit((unsigned char)path_or_url[i + 2]))
        {
            out += (char)std::stoi(path_or_url.substr(i + 1, 2), nullptr, 16);
            i += 2;
        }
        else
            out += ch;
    }
    // "/C:/Users": the drive, not a folder called "C:" at the root.
    if (out.size() >= 3 && out[0] == '/' && std::isalpha((unsigned char)out[1]) && out[2] == ':')
        out.erase(0, 1);
    return out;
}

static Outcome outcome_of(const platform::PickResult& r)
""")
sub(FC, """          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options, const std::string& default_suffix, bool multiple)
{
""", """          const std::string& suggested_name, const std::string& source_file, Answer answer,
          int options, const std::string& default_suffix, bool multiple, const std::string& current_folder)
{
""")
sub(FC, """        q.source_path    = source_file;
""", """        q.source_path    = source_file;
        q.start_dir      = local_path(current_folder);
""")
sub(FC, """        q.multiple   = multiple;
""", """        q.multiple   = multiple;
        q.start_dir  = local_path(current_folder);
""")
sub(FC, """bool open_folder(void* self, const std::string& title, Answer answer)
{
""", """bool open_folder(void* self, const std::string& title, Answer answer, const std::string& current_folder,
                 const std::string& accept_label)
{
""")
sub(FC, """    platform::FolderRequest q;
    q.title = title;
""", """    platform::FolderRequest q;
    q.title        = title;
    q.start_dir    = local_path(current_folder);
    q.accept_label = accept_label;
""")

# ---- Windows ----------------------------------------------------------------------------
W = p("dil/support/dil_desktop_pick.cpp")
sub(W, """void answer(platform::PickDone done, platform::PickResult r)
{
    dil::post([done, r]() { done(r); });
}
""", """void answer(platform::PickDone done, platform::PickResult r)
{
    dil::post([done, r]() { done(r); });
}

// A request's start_dir as the shell takes a folder: backslashes.
std::wstring dir_of(const std::string& start_dir)
{
    std::wstring dir = wide(start_dir);
    for (wchar_t& c : dir)
        if (c == L'/')
            c = L'\\\\';
    return dir;
}

// The folder a shell dialog opens in. One that is not there is passed over:
// the dialog opens where it would have.
void start_in(IFileDialog* dlg, const std::string& start_dir)
{
    const std::wstring dir = dir_of(start_dir);
    IShellItem*        at  = nullptr;
    if (!dir.empty() && SUCCEEDED(SHCreateItemFromParsingName(dir.c_str(), nullptr, IID_PPV_ARGS(&at))))
    {
        dlg->SetFolder(at);
        at->Release();
    }
}
""")
sub(W, """    const std::wstring   title  = wide(q.title);
    OPENFILENAMEW        ofn    = {};
""", """    const std::wstring   title  = wide(q.title);
    const std::wstring   dir    = dir_of(q.start_dir);
    OPENFILENAMEW        ofn    = {};
""")
sub(W, """    ofn.lpstrTitle  = title.empty() ? nullptr : title.c_str();
""", """    ofn.lpstrTitle  = title.empty() ? nullptr : title.c_str();
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
""")
sub(W, """        // A suggestion that is a whole path (an app's last log) opens in its
        // folder, with its name in the box.
""", """        // Where it opens: the folder asked for, unless the suggestion below
        // names one of its own.
        start_in(dlg, q.start_dir);

        // A suggestion that is a whole path (an app's last log) opens in its
        // folder, with its name in the box.
""")
sub(W, """        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        const std::wstring title = wide(q.title);
        if (!title.empty())
            dlg->SetTitle(title.c_str());
""", """        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        const std::wstring title = wide(q.title);
        if (!title.empty())
            dlg->SetTitle(title.c_str());
        start_in(dlg, q.start_dir);
        const std::wstring accept = wide(q.accept_label);
        if (!accept.empty())
            dlg->SetOkButtonLabel(accept.c_str());
""")

# ---- Linux: the portal ------------------------------------------------------------------
L = p("dil/platform/dil_platform_linux.cpp")
sub(L, """namespace {
void answer(PickDone done, PickResult r)
{
    dil::post([done, r]() { done(r); });
}
} // namespace
""", """namespace {
void answer(PickDone done, PickResult r)
{
    dil::post([done, r]() { done(r); });
}

// The FileChooser's current_folder: the path as bytes, its NUL with it.
void start_in(Value& options, const std::string& start_dir)
{
    if (start_dir.empty())
        return;
    std::string bytes = start_dir;
    bytes.push_back('\\0');
    options.dict_set("current_folder", Value::Bytes(bytes));
}
} // namespace
""")
sub(L, """    o.dict_set("multiple", Value::Bool(q.multiple));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
""", """    o.dict_set("multiple", Value::Bool(q.multiple));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
    start_in(o, q.start_dir);
""")
sub(L, """    o.dict_set("multiple", Value::Bool(false));
    o.dict_set("directory", Value::Bool(true));
""", """    o.dict_set("multiple", Value::Bool(false));
    o.dict_set("directory", Value::Bool(true));
    start_in(o, q.start_dir);
    if (!q.accept_label.empty())
        o.dict_set("accept_label", Value::String(q.accept_label));
""")
sub(L, """    if (!q.suggested_name.empty())
        o.dict_set("current_name", Value::String(basename_of(q.suggested_name)));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
""", """    if (!q.suggested_name.empty())
        o.dict_set("current_name", Value::String(basename_of(q.suggested_name)));
    if (!q.filters.empty())
        o.dict_set("filters", filters_value(q.filters));
    start_in(o, q.start_dir);
""")

# ---- macOS ------------------------------------------------------------------------------
M = p("dil/platform/dil_platform_macos.mm")
sub(M, """    p.allowsMultipleSelection = NO;
    if (!q.title.empty())
        p.message = ns(q.title);
""", """    p.allowsMultipleSelection = NO;
    if (!q.title.empty())
        p.message = ns(q.title);
    if (!q.start_dir.empty())
        p.directoryURL = [NSURL fileURLWithPath:ns(q.start_dir) isDirectory:YES];
""")
sub(M, """    NSSavePanel* p = [NSSavePanel savePanel];
    if (!q.title.empty())
        p.message = ns(q.title);
""", """    NSSavePanel* p = [NSSavePanel savePanel];
    if (!q.title.empty())
        p.message = ns(q.title);
    if (!q.start_dir.empty())
        p.directoryURL = [NSURL fileURLWithPath:ns(q.start_dir) isDirectory:YES];
""")

# ---- the controls -----------------------------------------------------------------------
F = p("dil/controls/common/file_dialog.dil")
sub(F, """// dropped. `currentFolder` is accepted and ignored.
""", """// dropped. `currentFolder` is where the dialog opens, a path or a file: URL,
// on Windows, Linux and macOS (a suggestion that is a whole path opens in its
// own folder instead); Android's pickers start where the system says.
""")
sub(F, """                                      (int)self.options(), self.defaultSuffix(), many);
""", """                                      (int)self.options(), self.defaultSuffix(), many, self.currentFolder());
""")
D = p("dil/controls/common/folder_dialog.dil")
sub(D, """// folder in, not writing out to it). The usual form is a URL. `currentFolder` is
// accepted and ignored, as FileDialog's is. `errorString`, as FileDialog's:
// why the last answer was rejected when it was not a plain cancel.
""", """// folder in, not writing out to it). The usual form is a URL. `currentFolder`
// is where the picker opens (a path or a file: URL) and `acceptLabel` the word
// on the button that takes the folder, on Windows and Linux; Android's picker
// starts where the system says, in its own words. `rejectLabel` has no
// counterpart in any of them. `errorString`, as FileDialog's: why the last
// answer was rejected when it was not a plain cancel.
""")
sub(D, """    // acceptLabel and rejectLabel: the platform's picker has its own words.
    property string acceptLabel: ""
""", """    // acceptLabel: the button that takes the folder, where the platform's
    // picker lets it be said. rejectLabel: none of them does.
    property string acceptLabel: ""
""")
sub(D, """        return dil::file_dialog::open_folder(&self, self.title(),
                                             +[](void* p_, const dil::file_dialog::Outcome& o_)
                                             {
                                                 auto* s_ = static_cast<decltype(&self)>(p_);
                                                 if (o_.ok)
                                                     s_->set_selectedFolder(o_.path);
                                                 s_->set_dil_error(o_.error);
                                                 s_->set_dil_ok(o_.ok);
                                                 s_->set_dil_answers(s_->dil_answers() + 1);
                                             });
""", """        return dil::file_dialog::open_folder(&self, self.title(),
                                             +[](void* p_, const dil::file_dialog::Outcome& o_)
                                             {
                                                 auto* s_ = static_cast<decltype(&self)>(p_);
                                                 if (o_.ok)
                                                     s_->set_selectedFolder(o_.path);
                                                 s_->set_dil_error(o_.error);
                                                 s_->set_dil_ok(o_.ok);
                                                 s_->set_dil_answers(s_->dil_answers() + 1);
                                             },
                                             self.currentFolder(), self.acceptLabel());
""")
report()
