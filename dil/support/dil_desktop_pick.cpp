// dil::platform's file picking on the desktop (dil_pick.h): the common Open
// dialog and the shell's Save and folder dialogs on Windows. Modal -- the preview's frame loop waits while one
// is up, as a desktop app's does -- and the answer still goes through
// dil::post(), so `done` never runs inside the call, as on Android. Elsewhere
// there is no hook: open_file()/save_file() answer false.

#include "dil/runtime/dil_pick.h"

#include "dil/runtime/dil_after.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <commdlg.h>
#include <cderr.h>   // FNERR_BUFFERTOOSMALL
#include <shobjidl.h>
#pragma comment(lib, "comdlg32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "shell32.lib")
#endif

#include <string>
#include <vector>

namespace dil {
namespace desktop {

#if defined(_WIN32)
namespace {

std::wstring wide(const std::string& s)
{
    if (s.empty())
        return {};
    const int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w)
{
    if (!w || !*w)
        return {};
    const int   n = WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n - 1 : 0), '\0');
    if (n > 1)
        WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

// "Zip files\0*.zip\0All files\0*.*\0\0": what lpstrFilter wants.
std::wstring filter_string(const std::vector<platform::FileFilter>& filters)
{
    std::wstring f;
    for (const platform::FileFilter& ff : filters)
    {
        std::string pats;
        for (size_t i = 0; i < ff.patterns.size(); ++i)
            pats += (i ? ";" : "") + ff.patterns[i];
        if (pats.empty())
            pats = "*.*";
        f += wide(ff.label.empty() ? pats : ff.label);
        f += L'\0';
        f += wide(pats);
        f += L'\0';
    }
    if (f.empty())
    {
        f += L"All files";
        f += L'\0';
        f += L"*.*";
        f += L'\0';
    }
    f += L'\0';
    return f;
}

const wchar_t* file_part(const wchar_t* path)
{
    const wchar_t* slash = wcsrchr(path, L'\\');
    return slash ? slash + 1 : path;
}

void answer(platform::PickDone done, platform::PickResult r)
{
    dil::post([done, r]() { done(r); });
}

// A request's start_dir as the shell takes a folder: backslashes.
std::wstring dir_of(const std::string& start_dir)
{
    std::wstring dir = wide(start_dir);
    for (wchar_t& c : dir)
        if (c == L'/')
            c = L'\\';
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

bool open_hook(const platform::OpenRequest& q, platform::PickDone done)
{
    // Several files come back as the folder, then each name, every one ended
    // by a NUL and the list by two: room for a good many of them.
    std::vector<wchar_t> file(q.multiple ? 65536 : MAX_PATH * 4, L'\0');
    const std::wstring   filter = filter_string(q.filters);
    const std::wstring   title  = wide(q.title);
    const std::wstring   dir    = dir_of(q.start_dir);
    OPENFILENAMEW        ofn    = {};
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner   = GetActiveWindow();
    ofn.lpstrFilter = filter.c_str();
    ofn.lpstrFile   = file.data();
    ofn.nMaxFile    = (DWORD)file.size();
    ofn.lpstrTitle  = title.empty() ? nullptr : title.c_str();
    ofn.lpstrInitialDir = dir.empty() ? nullptr : dir.c_str();
    ofn.Flags       = OFN_FILEMUSTEXIST | OFN_PATHMUSTEXIST | OFN_NOCHANGEDIR | OFN_EXPLORER |
                      (q.multiple ? OFN_ALLOWMULTISELECT : 0);

    platform::PickResult r;
    if (!GetOpenFileNameW(&ofn))
    {
        const DWORD err = CommDlgExtendedError();
        if (err == FNERR_BUFFERTOOSMALL)
            r.error = "too many files were picked at once";
        else if (err)
            r.error = "the Open dialog failed (" + std::to_string(err) + ")";
        answer(std::move(done), r);
        return true;
    }
    if (q.multiple)
    {
        // One file: its whole path, as without the flag. More: the folder
        // first, then the names in it.
        const wchar_t*     at     = file.data();
        const std::wstring folder = at;
        at += folder.size() + 1;
        if (!*at)
            r.paths.push_back(narrow(folder.c_str()));
        for (; *at; at += wcslen(at) + 1)
        {
            std::wstring full = folder;
            if (!full.empty() && full.back() != L'\\')
                full += L'\\';
            full += at;
            r.paths.push_back(narrow(full.c_str()));
        }
        r.ok = !r.paths.empty();
        if (r.ok)
        {
            r.path = r.paths.front();
            r.name = narrow(file_part(wide(r.path).c_str()));
        }
        answer(std::move(done), r);
        return true;
    }
    r.name = narrow(file_part(file.data()));
    if (q.dest_path.empty())
    {
        r.ok   = true;
        r.path = narrow(file.data());
    }
    else if (CopyFileW(file.data(), wide(q.dest_path).c_str(), FALSE))
    {
        r.ok   = true;
        r.path = q.dest_path;
    }
    else
    {
        r.error = "cannot copy to " + q.dest_path + " (" + std::to_string(GetLastError()) + ")";
    }
    answer(std::move(done), r);
    return true;
}

// The shell's Save dialog (IFileSaveDialog), as a native one: it adds
// the default extension the usual way -- the chosen file type's
// when the name typed has none, defaultSuffix itself under "All files" --
// and asks about overwriting the name it will really write. The common
// GetSaveFileName added nothing without lpstrDefExt (review 2026-11-21d #2).
bool save_hook(const platform::SaveRequest& q, platform::PickDone done)
{
    const HRESULT init   = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool    uninit = SUCCEEDED(init);   // S_FALSE too: one CoUninitialize per success

    platform::PickResult r;
    IFileSaveDialog*     dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileSaveDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg));
    if (SUCCEEDED(hr))
    {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        opts |= FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR;
        opts = q.confirm_overwrite ? (opts | FOS_OVERWRITEPROMPT) : (opts & ~(DWORD)FOS_OVERWRITEPROMPT);
        dlg->SetOptions(opts);

        // The file types: labels and their patterns, kept alive for the call.
        std::vector<std::wstring> labels, specs;
        for (const platform::FileFilter& ff : q.filters)
        {
            std::string pats;
            for (size_t i = 0; i < ff.patterns.size(); ++i)
                pats += (i ? ";" : "") + ff.patterns[i];
            if (pats.empty())
                pats = "*.*";
            labels.push_back(wide(ff.label.empty() ? pats : ff.label));
            specs.push_back(wide(pats));
        }
        std::vector<COMDLG_FILTERSPEC> types;
        for (size_t i = 0; i < labels.size(); ++i)
            types.push_back(COMDLG_FILTERSPEC{ labels[i].c_str(), specs[i].c_str() });
        if (!types.empty())
        {
            dlg->SetFileTypes((UINT)types.size(), types.data());
            dlg->SetFileTypeIndex(1);
        }
        const std::wstring suffix = wide(q.default_suffix);
        if (!suffix.empty())
            dlg->SetDefaultExtension(suffix.c_str());

        const std::wstring title = wide(q.title);
        if (!title.empty())
            dlg->SetTitle(title.c_str());

        // Where it opens: the folder asked for, unless the suggestion below
        // names one of its own.
        start_in(dlg, q.start_dir);

        // A suggestion that is a whole path (an app's last log) opens in its
        // folder, with its name in the box.
        std::wstring name = wide(q.suggested_name);
        for (wchar_t& c : name)
            if (c == L'/')
                c = L'\\';
        const size_t slash = name.rfind(L'\\');
        if (slash != std::wstring::npos)
        {
            // "C:\x.log": the folder is "C:\", not "C:".
            const std::wstring folder = name.substr(0, slash == 2 && name[1] == L':' ? 3 : slash);
            IShellItem*        at     = nullptr;
            if (!folder.empty() &&
                SUCCEEDED(SHCreateItemFromParsingName(folder.c_str(), nullptr, IID_PPV_ARGS(&at))))
            {
                dlg->SetFolder(at);
                at->Release();
            }
            name = name.substr(slash + 1);
        }
        if (!name.empty())
            dlg->SetFileName(name.c_str());

        hr = dlg->Show(GetActiveWindow());
        if (SUCCEEDED(hr))
        {
            IShellItem* item = nullptr;
            PWSTR       path = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                r.name = narrow(file_part(path));
                if (q.source_path.empty())
                {
                    // Nothing to copy: the place is the answer, for the app
                    // to write, as FileDialog hands it back.
                    r.ok   = true;
                    r.path = narrow(path);
                }
                else
                {
                    const std::wstring src = wide(q.source_path);
                    if (_wcsicmp(src.c_str(), path) == 0 || CopyFileW(src.c_str(), path, FALSE))
                    {
                        r.ok   = true;
                        r.path = narrow(path);
                    }
                    else
                        r.error = "cannot write " + narrow(path) + " (" + std::to_string(GetLastError()) + ")";
                }
            }
            else
                r.error = "the Save dialog gave no local file";
            if (path)
                CoTaskMemFree(path);
            if (item)
                item->Release();
        }
        else if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
            r.error = "the Save dialog failed (" + std::to_string((long)hr) + ")";
        dlg->Release();
    }
    else
        r.error = "the Save dialog is not available (" + std::to_string((long)hr) + ")";
    if (uninit)
        CoUninitialize();
    answer(std::move(done), r);
    return true;
}

// The folder: the shell's Open dialog in folder mode (IFileOpenDialog,
// FOS_PICKFOLDERS) -- the classic SHBrowseForFolder tree is not what people
// expect any more. The folder itself is the answer; nothing is copied.
bool folder_hook(const platform::FolderRequest& q, platform::PickDone done)
{
    const HRESULT init   = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    const bool    uninit = SUCCEEDED(init);   // S_FALSE too: one CoUninitialize per success

    platform::PickResult r;
    IFileOpenDialog*     dlg = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg));
    if (SUCCEEDED(hr))
    {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST | FOS_NOCHANGEDIR);
        const std::wstring title = wide(q.title);
        if (!title.empty())
            dlg->SetTitle(title.c_str());
        start_in(dlg, q.start_dir);
        const std::wstring accept = wide(q.accept_label);
        if (!accept.empty())
            dlg->SetOkButtonLabel(accept.c_str());
        hr = dlg->Show(GetActiveWindow());
        if (SUCCEEDED(hr))
        {
            IShellItem* item = nullptr;
            PWSTR       path = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)) && SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
            {
                r.ok   = true;
                r.path = narrow(path);
                r.name = narrow(file_part(path));
            }
            else
                r.error = "the folder dialog gave no local folder";
            if (path)
                CoTaskMemFree(path);
            if (item)
                item->Release();
        }
        else if (hr != HRESULT_FROM_WIN32(ERROR_CANCELLED))
            r.error = "the folder dialog failed (" + std::to_string((long)hr) + ")";
        dlg->Release();
    }
    else
        r.error = "the folder dialog is not available (" + std::to_string((long)hr) + ")";
    if (uninit)
        CoUninitialize();
    answer(std::move(done), r);
    return true;
}

} // namespace

void install_pick_hooks()
{
    platform::set_pick_hooks(&open_hook, &save_hook, nullptr);
    platform::set_folder_hook(&folder_hook);
}
#else
void install_pick_hooks() {}
#endif

} // namespace desktop
} // namespace dil
