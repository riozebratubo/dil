"""The rich clipboard's files into dil_support and the preview,
and Android's FileProvider turned on (and merged into the manifest) when a
screen writes a picture or files to the clipboard. Kept as the record of the
edit; run once from the repo root."""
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

patch('dil/CMakeLists.txt', [
('''              "${DIL_ROOT}/runtime/dil_screen.cpp"
''', '''              "${DIL_ROOT}/runtime/dil_screen.cpp"
              # The clipboard beyond text: linked only by a screen that names it, with the
              # platform half below (dil/platform/dil_clipboard_<os>).
              "${DIL_ROOT}/runtime/dil_clipboard_rich.cpp"
'''),
('''                          "${DIL_ROOT}/platform/dil_platform_android.cpp"
''', '''                          "${DIL_ROOT}/platform/dil_platform_android.cpp"
                          "${DIL_ROOT}/platform/dil_clipboard_android.cpp"
'''),
('''                              "${DIL_ROOT}/platform/dil_platform_linux.cpp"
''', '''                              "${DIL_ROOT}/platform/dil_platform_linux.cpp"
                              "${DIL_ROOT}/platform/dil_clipboard_linux.cpp"
'''),
('''                              "${DIL_ROOT}/platform/dil_platform_macos.mm"
''', '''                              "${DIL_ROOT}/platform/dil_platform_macos.mm"
                              "${DIL_ROOT}/platform/dil_clipboard_apple.mm"
'''),
('''                              "${DIL_ROOT}/platform/dil_platform_ios.mm"
''', '''                              "${DIL_ROOT}/platform/dil_platform_ios.mm"
                              "${DIL_ROOT}/platform/dil_clipboard_apple.mm"
'''),
('''                              # drags from other apps onto DropArea
                              "${DIL_ROOT}/support/dil_drop_win32.cpp"
''', '''                              # drags from other apps onto DropArea
                              "${DIL_ROOT}/support/dil_drop_win32.cpp"
                              # the clipboard beyond text (C5)
                              "${DIL_ROOT}/platform/dil_clipboard_win32.cpp"
'''),
('''    # A .qry needs dil::sql, so naming one is asking for it.
    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()

    # push brings notifications''', '''    # A .qry needs dil::sql, so naming one is asking for it.
    if(ARG_QUERIES)
        set(ARG_SQL TRUE)
    endif()

    # Clipboard.setImage / setFiles hand out content:// URIs: a screen that calls either
    # gets the FileProvider, which dil_notify_work.cmake also merges into the manifest. Read when CMake
    # configures; a call added later is seen at the next configure.
    if(NOT ARG_FILE_PROVIDER)
        foreach(_dil IN LISTS ARG_DIL)
            get_filename_component(_dil_abs "${_dil}" ABSOLUTE)
            if(EXISTS "${_dil_abs}")
                file(STRINGS "${_dil_abs}" _clip_writes REGEX "Clipboard\\\\.set(Image|Files)[ \\t]*\\\\(")
                if(_clip_writes)
                    set(ARG_FILE_PROVIDER TRUE)
                    message(STATUS "dil_app(): ${_dil} writes to the clipboard: FileProvider on")
                    break()
                endif()
            endif()
        endforeach()
    endif()

    # push brings notifications'''),
])

patch('dil/cmake/dil_notify_work.cmake', [
('''    # dil_app(... LINKS / SHARE_IN): the trampoline activity and its filters''', '''    # FILE_PROVIDER (asked for, or turned on by Clipboard.setImage / setFiles): the provider's entry, so an
    # app need not declare it itself; one that already does keeps its own.
    if(ARG_FILE_PROVIDER)
        list(APPEND _frags "${DIL_ROOT}/support/android/manifest-fileprovider.xml")
    endif()
    # dil_app(... LINKS / SHARE_IN): the trampoline activity and its filters'''),
])

patch('dil/preview/CMakeLists.txt', [
('''    "${DIL_DIR}/runtime/dil_screen.cpp"           # Screen.*, Application.state, clipboard, URLs
''', '''    "${DIL_DIR}/runtime/dil_screen.cpp"           # Screen.*, Application.state, clipboard, URLs
    "${DIL_DIR}/runtime/dil_clipboard_rich.cpp"   # ...the clipboard beyond text
'''),
('''        "${DIL_DIR}/support/dil_drop_win32.cpp"       # drags from other apps onto DropArea
''', '''        "${DIL_DIR}/support/dil_drop_win32.cpp"       # drags from other apps onto DropArea
        "${DIL_DIR}/platform/dil_clipboard_win32.cpp" # the clipboard's pictures and files
'''),
('''        "${DIL_DIR}/platform/dil_platform_macos.mm"
''', '''        "${DIL_DIR}/platform/dil_platform_macos.mm"
        "${DIL_DIR}/platform/dil_clipboard_apple.mm"
'''),
('''        "${DIL_DIR}/platform/dil_platform_linux.cpp")''', '''        "${DIL_DIR}/platform/dil_platform_linux.cpp"
        "${DIL_DIR}/platform/dil_clipboard_linux.cpp")'''),
])
print('patched')
