# adds #include "dil/runtime/dil_log.h" after the first local
# include of every file t1_route_logs.py touched. Idempotent.

files = [
    'dil/runtime/dil.cpp', 'dil/runtime/dil_fontelems.cpp', 'dil/runtime/dil_image.cpp',
    'dil/render/dil_gl.cpp', 'dil/runtime/dil_builtins.cpp', 'dil/net/dil_net_desktop.cpp',
    'dil/net/dil_net_win32.cpp', 'dil/net/dil_net_android.cpp',
    'dil/net/dil_net_status_android.cpp', 'dil/app/dil_app.cpp', 'dil/bt/dil_bt_android.cpp',
    'dil/support/dil_android.cpp', 'dil/support/dil_android_result.cpp',
]
inc = '#include "dil/runtime/dil_log.h"'
for p in files:
    s = open(p, encoding='utf-8', newline='').read()
    if inc in s:
        continue
    nl = '\r\n' if '\r\n' in s else '\n'
    i = s.index('#include "')
    j = s.index(nl, i) + len(nl)
    s = s[:j] + inc + nl + s[j:]
    open(p, 'w', encoding='utf-8', newline='').write(s)
    print('added to', p)
