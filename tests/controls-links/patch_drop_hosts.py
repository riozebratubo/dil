"""The Windows drop target into the build, the app host and the
preview. Kept as the record of the edit; run once from the repo root."""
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
('''            list(APPEND _srcs "${DIL_ROOT}/support/dil_desktop_win32.cpp"
                              "${DIL_ROOT}/support/dil_win32_surface.cpp"''',
'''            list(APPEND _srcs "${DIL_ROOT}/support/dil_desktop_win32.cpp"
                              # drags from other apps onto DropArea
                              "${DIL_ROOT}/support/dil_drop_win32.cpp"
                              "${DIL_ROOT}/support/dil_win32_surface.cpp"'''),
])

patch('dil/preview/CMakeLists.txt', [
('''        "${DIL_DIR}/support/dil_desktop_win32.cpp"    # the window, GL context, key mapping
''', '''        "${DIL_DIR}/support/dil_desktop_win32.cpp"    # the window, GL context, key mapping
        "${DIL_DIR}/support/dil_drop_win32.cpp"       # drags from other apps onto DropArea
'''),
])

patch('dil/app/dil_app_win32.cpp', [
('''        dil::platform::win32::install(loop.hwnd);
''', '''        dil::platform::win32::install(loop.hwnd);
        // Files and text dragged in from other apps, onto a DropArea.
        dil::desktop::win32::install_drop_target(loop.hwnd);
'''),
('''// The app's identity, written by dil_app() from WindowsManifest.json.
#include "dil_windows_app.h"
''', '''// The app's identity, written by dil_app() from WindowsManifest.json.
#include "dil_windows_app.h"
#include "dil/support/dil_drop_win32.h"
'''),
])
print('patched')
