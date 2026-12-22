// What DILdbg needs from Windows -- see dildbg_platform.h.
#include "dil/debugger/src/dildbg_platform.h"

#include "dil/debugger/src/dildbg_text.h"
#include "dil/process/dil_process.h"

#include <windows.h>
#include <shellapi.h>
#include <shobjidl.h>

#include <cstdlib>

namespace dildbg {

namespace {

std::wstring wide(const std::string& s)
{
    if (s.empty())
        return std::wstring();
    const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    ::MultiByteToWideChar(CP_UTF8, 0, s.data(), (int)s.size(), &w[0], n);
    return w;
}

std::string narrow(const wchar_t* w)
{
    if (!w || !*w)
        return std::string();
    const int n = ::WideCharToMultiByte(CP_UTF8, 0, w, -1, nullptr, 0, nullptr, nullptr);
    std::string s((size_t)(n > 0 ? n - 1 : 0), '\0');
    if (n > 1)
        ::WideCharToMultiByte(CP_UTF8, 0, w, -1, &s[0], n, nullptr, nullptr);
    return s;
}

} // namespace

std::string pick_folder(const std::string& start_in)
{
    std::string      out;
    const HRESULT    init = ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED | COINIT_DISABLE_OLE1DDE);
    IFileOpenDialog* dlg  = nullptr;
    if (SUCCEEDED(::CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dlg))))
    {
        DWORD opts = 0;
        dlg->GetOptions(&opts);
        dlg->SetOptions(opts | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_PATHMUSTEXIST);
        dlg->SetTitle(L"Open a DIL project folder");
        if (!start_in.empty())
        {
            IShellItem* at = nullptr;
            std::wstring w = wide(start_in);
            for (wchar_t& c : w)
                if (c == L'/')
                    c = L'\\';
            if (SUCCEEDED(::SHCreateItemFromParsingName(w.c_str(), nullptr, IID_PPV_ARGS(&at))))
            {
                dlg->SetFolder(at);
                at->Release();
            }
        }
        if (SUCCEEDED(dlg->Show(::GetActiveWindow())))
        {
            IShellItem* item = nullptr;
            if (SUCCEEDED(dlg->GetResult(&item)))
            {
                PWSTR path = nullptr;
                if (SUCCEEDED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)))
                {
                    out = norm_path(narrow(path));
                    ::CoTaskMemFree(path);
                }
                item->Release();
            }
        }
        dlg->Release();
    }
    if (SUCCEEDED(init))
        ::CoUninitialize();
    return out;
}

bool start_detached(const std::string& program, const std::vector<std::string>& args)
{
    std::vector<std::string> argv{ program };
    argv.insert(argv.end(), args.begin(), args.end());
    std::wstring cmd = wide(dil::process::join_command_line(argv));
    // A .cmd or .bat (zed's CLI shim may be one) needs cmd.exe to run it. The
    // whole line goes in one more pair of quotes, which /s takes off again:
    // without them cmd strips the first and last quote of a line that starts
    // with one, and a program path with a space (a user name with one) and a
    // quoted argument came out as `C:\a b\zed.cmd" "x`.
    const std::string e = extension(program);
    if (e == "cmd" || e == "bat")
        cmd = L"cmd.exe /d /s /c \"" + cmd + L"\"";
    STARTUPINFOW        si{ sizeof(si) };
    PROCESS_INFORMATION pi{};
    if (!::CreateProcessW(nullptr, &cmd[0], nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr,
                          nullptr, &si, &pi))
        return false;
    ::CloseHandle(pi.hThread);
    ::CloseHandle(pi.hProcess);
    return true;
}

std::string exe_dir()
{
    wchar_t buf[MAX_PATH * 2];
    const DWORD n = ::GetModuleFileNameW(nullptr, buf, (DWORD)(sizeof buf / sizeof buf[0]));
    if (n == 0)
        return std::string();
    return parent_dir(narrow(buf));
}

std::vector<std::string> command_line()
{
    std::vector<std::string> out;
    int     argc = 0;
    LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &argc);
    for (int i = 1; argv && i < argc; ++i)
        out.push_back(narrow(argv[i]));
    if (argv)
        ::LocalFree(argv);
    return out;
}

std::string find_program(const std::string& name)
{
    if (name.find_first_of("/\\") != std::string::npos)
        return exists(name) ? norm_path(name) : std::string();
    const char* path = std::getenv("PATH");
    std::string p    = path ? path : "";
    size_t      at   = 0;
    while (at <= p.size())
    {
        size_t            semi = p.find(';', at);
        const std::string dir  = p.substr(at, semi == std::string::npos ? std::string::npos : semi - at);
        if (!dir.empty())
            for (const char* ext : { ".exe", ".cmd", ".bat", "" })
            {
                const std::string full = norm_path(dir) + "/" + name + ext;
                if (exists(full) && !is_dir(full))
                    return full;
            }
        if (semi == std::string::npos)
            break;
        at = semi + 1;
    }
    return std::string();
}

} // namespace dildbg
