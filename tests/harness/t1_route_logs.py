# routes DIL's scattered stderr/logcat prints through dil::log
# (dil/runtime/dil_log.h), so dil/test can see them. Run once from the repo root.

def edit(p, pairs, include=None):
    s = open(p, encoding='utf-8', newline='').read()
    crlf = '\r\n' in s
    for a, b in pairs:
        if crlf:
            a, b = a.replace('\n', '\r\n'), b.replace('\n', '\r\n')
        if s.count(a) == 0 and s.count(b) == 1:
            continue   # applied by an earlier run
        assert s.count(a) == 1, (p, a)
        s = s.replace(a, b)
    if include:
        anchor, line = include
        assert s.count(anchor) >= 1, (p, anchor)
        if line not in s:
            s = s.replace(anchor, anchor + line, 1)
    open(p, 'w', encoding='utf-8', newline='').write(s)

edit('dil/runtime/dil.cpp', [(
'''    fprintf(stderr, "dil: add_frame_task_hook: more than %d hooks; this one is not installed\\n",
            kMaxFrameTaskHooks);
#ifdef __ANDROID__
    __android_log_print(ANDROID_LOG_ERROR, "dil", "add_frame_task_hook: more than %d hooks", kMaxFrameTaskHooks);
#endif
''',
'''    log_error("dil", "add_frame_task_hook: more than %d hooks; this one is not installed",
              kMaxFrameTaskHooks);
''')])

edit('dil/runtime/dil_fontelems.cpp', [(
'''            fprintf(stderr, "DIL: bundled font %s could not be read\\n", bf.asset);''',
'''            log_error("dil", "bundled font %s could not be read", bf.asset);''')])

edit('dil/runtime/dil_image.cpp', [(
'''#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_ERROR, "dil", fmt, a, b);
#else
    fprintf(stderr, "dil: ");
    fprintf(stderr, fmt, a, b);
    fprintf(stderr, "\\n");
    fflush(stderr);
#endif
''',
'''    log(LogLevel::Error, "dil", fmt, a, b);
''')])

edit('dil/render/dil_gl.cpp', [(
'''    if (!e.fn) { fprintf(stderr, "dil: no gl" #fn "\\n"); return false; }''',
'''    if (!e.fn) { log_error("dil", "no gl" #fn); return false; }'''), (
'''#if defined(__ANDROID__)
    __android_log_print(ANDROID_LOG_ERROR, "dil", "%s: %s", what, detail);
#else
    fprintf(stderr, "dil: %s: %s\\n", what, detail);
    fflush(stderr);
#endif
''',
'''    log_error("dil", "%s: %s", what, detail);
''')])

edit('dil/runtime/dil_builtins.cpp', [(
'''#ifdef __ANDROID__
    __android_log_write(ANDROID_LOG_INFO, "dil", line.c_str());
#else
    fputs(line.c_str(), stderr);
    fputc('\\n', stderr);
    fflush(stderr);
#endif
''',
'''    log_text(LogLevel::Info, "dil", line.c_str());
''')])

edit('dil/net/dil_net_desktop.cpp', [(
'''void log(const char* text) { fprintf(stderr, "dilnet: %s\\n", text); }''',
'''void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }''')])
edit('dil/net/dil_net_win32.cpp', [(
'''void log(const char* text) { fprintf(stderr, "dilnet: %s\\n", text); }''',
'''void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }''')])
edit('dil/net/dil_net_android.cpp', [(
'''void log(const char* text) { __android_log_print(ANDROID_LOG_INFO, "dilnet", "%s", text); }''',
'''void log(const char* text) { dil::log_text(dil::LogLevel::Info, "dilnet", text); }''')])
edit('dil/net/dil_net_status_android.cpp', [(
'''        __android_log_print(ANDROID_LOG_INFO, "dilnet", "%s", text);''',
'''        dil::log_text(dil::LogLevel::Info, "dilnet", text);'''), (
'''            __android_log_print(ANDROID_LOG_INFO, "dilnet",
                                "reachability''',
'''            dil::log_info("dilnet",
                                "reachability''')])

edit('dil/app/dil_app.cpp', [(
'''#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dilapp", __VA_ARGS__)''',
'''#define LOGE(...) dil::log_error("dilapp", __VA_ARGS__)'''), (
'''#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, "dilapp", __VA_ARGS__)''',
'''#define LOGI(...) dil::log_info("dilapp", __VA_ARGS__)''')])
edit('dil/bt/dil_bt_android.cpp', [(
'''#define DIL_BT_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dil.bt", __VA_ARGS__)''',
'''#define DIL_BT_LOGE(...) dil::log_error("dil.bt", __VA_ARGS__)''')])
edit('dil/support/dil_android.cpp', [(
'''#define DIL_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "dil", __VA_ARGS__)
#define DIL_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "dil", __VA_ARGS__)''',
'''#define DIL_LOGE(...) dil::log_error("dil", __VA_ARGS__)
#define DIL_LOGI(...) dil::log_info("dil", __VA_ARGS__)''')])
edit('dil/support/dil_android_result.cpp', [(
'''#define DIL_RLOG(...) __android_log_print(ANDROID_LOG_ERROR, "dil", __VA_ARGS__)''',
'''#define DIL_RLOG(...) dil::log_error("dil", __VA_ARGS__)''')])
print('ok')
