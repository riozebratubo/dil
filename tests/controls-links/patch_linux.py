"""On Linux: x-scheme-handler in the .desktop file, links
on the command line and over org.freedesktop.Application.Open, and a link
handed to the running app even when it is not single-instance. Kept as the
record of the edit; run once from the repo root. The Linux compile is owed to
the next Linux build."""
import sys

def patch(path, pairs):
    s = open(path, encoding='utf-8', newline='').read()
    nl = '\r\n' if '\r\n' in s else '\n'
    for a, b in pairs:
        a = a.replace('\n', nl)
        b = b.replace('\n', nl)
        if s.count(a) != 1:
            sys.exit(f'{path}: {s.count(a)} matches for {a[:70]!r}')
        s = s.replace(a, b)
    open(path, 'w', encoding='utf-8', newline='').write(s)

patch('dil/cmake/dil_linux.cmake', [
('''    set(_desktop "[Desktop Entry]\\nType=Application\\nVersion=1.5\\nName=${DILLX_NAME}\\nComment=${DILLX_DESCRIPTION}\\n")
    if(DILLX_MIMES)
        string(APPEND _desktop "Exec=${DILLX_ID} %F\\n")
    else()
        string(APPEND _desktop "Exec=${DILLX_ID}\\n")
    endif()
    string(APPEND _desktop "Icon=${DILLX_ID}\\nTerminal=false\\nCategories=${_cats}\\nStartupWMClass=${DILLX_ID}\\n")
    if(DILLX_MIMES)
        string(REPLACE ";" ";" _mime_list "${DILLX_MIMES}")
        string(JOIN ";" _mime_joined ${DILLX_MIMES})
        string(APPEND _desktop "MimeType=${_mime_joined};\\n")
    endif()''', '''    set(_desktop "[Desktop Entry]\\nType=Application\\nVersion=1.5\\nName=${DILLX_NAME}\\nComment=${DILLX_DESCRIPTION}\\n")
    # dil_app(... LINKS myapp:) (dil_inbound.cmake): the app handles x-scheme-handler/myapp, and takes
    # URLs (%U: files then arrive as file:// URIs, which the host turns back into paths).
    set(_mimes ${DILLX_MIMES})
    dil_inbound_schemes(_schemes)
    foreach(_s IN LISTS _schemes)
        list(APPEND _mimes "x-scheme-handler/${_s}")
    endforeach()
    if(_schemes)
        string(APPEND _desktop "Exec=${DILLX_ID} %U\\n")
    elseif(DILLX_MIMES)
        string(APPEND _desktop "Exec=${DILLX_ID} %F\\n")
    else()
        string(APPEND _desktop "Exec=${DILLX_ID}\\n")
    endif()
    string(APPEND _desktop "Icon=${DILLX_ID}\\nTerminal=false\\nCategories=${_cats}\\nStartupWMClass=${DILLX_ID}\\n")
    if(_mimes)
        string(JOIN ";" _mime_joined ${_mimes})
        string(APPEND _desktop "MimeType=${_mime_joined};\\n")
    endif()'''),
])

patch('dil/platform/dil_platform_linux.h', [
('''    bool acquire_single_instance(const std::vector<std::string>& args);''',
'''    // `hand_over` false: another instance owning it is not a reason to exit -- this one runs on, unnamed (an
    // app that is not single-instance but takes links, so a link still reaches the one that owns the name).
    bool acquire_single_instance(const std::vector<std::string>& args, bool hand_over = true);'''),
])

patch('dil/platform/dil_platform_linux.cpp', [
('''bool Services::acquire_single_instance(const std::vector<std::string>& args)
{''', '''bool Services::acquire_single_instance(const std::vector<std::string>& args, bool hand_over)
{'''),
('''            for (const Value& u : call.body[0].items)
            {
                std::string p;
                if (path_from_file_uri(u.s, p))
                {
                    paths.push_back(p);
                    dil::platform::deliver_open_file(p);
                }
            }''', '''            for (const Value& u : call.body[0].items)
            {
                std::string p;
                if (path_from_file_uri(u.s, p))
                {
                    paths.push_back(p);
                    dil::platform::deliver_open_file(p);
                }
#if DIL_INBOUND
                else if (dil::platform::is_link(u.s))
                    dil::platform::deliver_link(u.s, false);   // dil_app LINKS
#endif
            }'''),
('''    // Somebody has it: hand over the arguments, then this launch is done.
    i.bus.unexport_object(path);
    std::vector<std::string> uris;
    for (const std::string& a : args)
    {
        if (a.empty())
            continue;
        if (a.find("://") != std::string::npos)
            uris.push_back(a);''', '''    // Somebody has it: hand over the arguments, then this launch is done.
    i.bus.unexport_object(path);
    if (!hand_over)
        return true;
    std::vector<std::string> uris;
    for (const std::string& a : args)
    {
        if (a.empty())
            continue;
        if (a.find("://") != std::string::npos)
            uris.push_back(a);
#if DIL_INBOUND
        else if (dil::platform::is_link(a))
            uris.push_back(a);   // "myapp:item", no slashes
#endif'''),
])

patch('dil/app/dil_app_linux.cpp', [
('''#if DIL_LINUX_SINGLE_INSTANCE
                std::vector<std::string> args;
                if (!g_opt.open_arg.empty())
                {
                    char full[4096];
                    args.push_back(realpath(g_opt.open_arg.c_str(), full) ? std::string(full) : g_opt.open_arg);
                }
                if (!g_svc.acquire_single_instance(args))
                    return 0;
#endif''', '''#if DIL_LINUX_SINGLE_INSTANCE
                std::vector<std::string> args;
                if (!g_opt.open_arg.empty())
                {
                    char full[4096];
                    args.push_back(realpath(g_opt.open_arg.c_str(), full) ? std::string(full) : g_opt.open_arg);
                }
                if (!g_svc.acquire_single_instance(args))
                    return 0;
#elif DIL_INBOUND
                // Not single-instance, but a link means the app that is already running: the first
                // instance owns the name, and a launch with a link hands it over and goes.
                {
                    const bool link = dil::platform::is_link(g_opt.open_arg);
                    if (!g_svc.acquire_single_instance(link ? std::vector<std::string>{ g_opt.open_arg }
                                                            : std::vector<std::string>{},
                                                       link))
                        return 0;
                }
#endif'''),
('''        else if (!a.empty() && a[0] != '-')
            dil::g_opt.open_arg = a;
    }
}''', '''        else if (!a.empty() && a[0] != '-')
            dil::g_opt.open_arg = a;
    }
    // Exec=... %U (an app with LINKS) hands files over as file:// URIs.
    std::string& o = dil::g_opt.open_arg;
    if (o.compare(0, 7, "file://") == 0)
    {
        std::string p;
        for (size_t i = 7; i < o.size(); ++i)
        {
            if (o[i] == '%' && i + 2 < o.size())
            {
                p += (char)strtol(o.substr(i + 1, 2).c_str(), nullptr, 16);
                i += 2;
            }
            else
                p += o[i];
        }
        // file://host/path: the host part goes.
        const size_t slash = p.find('/');
        o = slash == std::string::npos ? p : p.substr(slash);
    }
}'''),
])
print('patched')
