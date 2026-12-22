# v11 stage 4: waking a host that is blocked waiting for something to draw.
# Anything that finishes work on another thread -- a picture decoded on a
# worker, the input method's text, TalkBack's click -- says so through
# dil::wake_host(), which the host has pointed at whatever unblocks its loop:
# ALooper_wake() on Android.

def patch(path, pairs):
    s = open(path, encoding='utf-8').read()
    for a, b in pairs:
        assert s.count(a) == 1, (path, a[:60])
        s = s.replace(a, b, 1)
    open(path, 'w', encoding='utf-8').write(s)

patch('dil/runtime/dil.h', [
    ("FrameWants take_frame_wants();\n",
     "FrameWants take_frame_wants();\n"
     "\n"
     "// v11 stage 4: for a host that sleeps while nothing wants a frame. Work that\n"
     "// finishes on another thread -- a picture decoded on a worker, text from the\n"
     "// input method -- calls wake_host(), from any thread, and the host draws a\n"
     "// frame, in which the work is taken. The hook is the host's: ALooper_wake()\n"
     "// on Android. With none installed, what would have woken the host asks for\n"
     "// frames instead, which is right for a host that draws every frame anyway.\n"
     "void set_wake_hook(void (*wake)());\n"
     "void wake_host();\n"
     "bool host_wakes();\n"),
])

patch('dil/runtime/dil.cpp', [
    ("FrameWants take_frame_wants()\n{\n",
     "namespace {\n"
     "void (*g_wake)() = nullptr;\n"
     "}\n"
     "\n"
     "void set_wake_hook(void (*wake)()) { g_wake = wake; }\n"
     "\n"
     "void wake_host()\n"
     "{\n"
     "    if (void (*w)() = g_wake)\n"
     "        w();\n"
     "}\n"
     "\n"
     "bool host_wakes() { return g_wake != nullptr; }\n"
     "\n"
     "FrameWants take_frame_wants()\n{\n"),
])

I = 'dil/runtime/dil_image.cpp'
s = open(I, encoding='utf-8').read()
old = "                t->done.store(true, std::memory_order_release);\n            }).detach();\n"
assert s.count(old) == 1, 'embedded worker'
s = s.replace(old,
              "                t->done.store(true, std::memory_order_release);\n"
              "                wake_host();   // the next frame takes it\n"
              "            }).detach();\n", 1)
old = "        t->done.store(true, std::memory_order_release);\n    }).detach();\n"
assert s.count(old) == 1, 'file worker'
s = s.replace(old,
              "        t->done.store(true, std::memory_order_release);\n"
              "        wake_host();   // the next frame takes it\n"
              "    }).detach();\n", 1)
old = ("        // Decoding on a worker: looked at again in the next frame.\n"
       "        if (t->status == ImageStatus::Loading)\n"
       "            want_next_frame();\n")
assert s.count(old) == 1, 'tick'
s = s.replace(old,
              "        // Decoding on a worker: looked at again in the next frame, which\n"
              "        // the worker wakes the host for when it is done -- or, for a host\n"
              "        // that cannot be woken, the one straight after this.\n"
              "        if (t->status == ImageStatus::Loading && !host_wakes())\n"
              "            want_next_frame();\n", 1)
open(I, 'w', encoding='utf-8').write(s)

A = 'dil/support/dil_android.cpp'
patch(A, [
    ("    b.pending       = true;\n}\n",
     "    b.pending       = true;\n    wake();   // the editor takes it in the next frame\n}\n"),
    ("    std::lock_guard<std::mutex> hold(b.lock);\n    b.actions.push_back((int)action);\n}\n",
     "    std::lock_guard<std::mutex> hold(b.lock);\n    b.actions.push_back((int)action);\n    wake();\n}\n"),
    ("    std::lock_guard<std::mutex> hold(b.lock);\n    b.pending_clicks.push_back((int)node_id);\n}\n",
     "    std::lock_guard<std::mutex> hold(b.lock);\n    b.pending_clicks.push_back((int)node_id);\n    wake();\n}\n"),
    ("void attach(ANativeActivity* activity)\n{\n"
     "    g_state.activity  = activity;\n"
     "    g_state.countdown = 0;   // query on the next poll()\n",
     "void attach(ANativeActivity* activity)\n{\n"
     "    g_state.activity  = activity;\n"
     "    g_state.countdown = 0;   // query on the next poll()\n"
     "\n"
     "    // v11 stage 4: the looper of the thread that draws, which wake() pokes\n"
     "    // from whatever thread finished something the next frame should take.\n"
     "    g_looper = ALooper_forThread();\n"
     "    dil::set_wake_hook(&wake);\n"),
])

s = open(A, encoding='utf-8').read()
old = "void attach(ANativeActivity* activity)\n{\n"
assert s.count(old) == 1
s = s.replace(old,
              "namespace {\n"
              "ALooper*          g_looper = nullptr;\n"
              "std::atomic<bool> g_woken{ false };\n"
              "} // namespace\n"
              "\n"
              "void wake()\n"
              "{\n"
              "    g_woken.store(true, std::memory_order_release);\n"
              "    if (ALooper* l = g_looper)\n"
              "        ALooper_wake(l);\n"
              "}\n"
              "\n"
              "bool take_wake() { return g_woken.exchange(false, std::memory_order_acq_rel); }\n"
              "\n" + old, 1)
if '#include <atomic>' not in s:
    s = s.replace('#include "dil/runtime/dil_a11y.h"\n', '#include "dil/runtime/dil_a11y.h"\n', 1)
    first_std = s.index('#include <')
    s = s[:first_std] + '#include <atomic>\n' + s[first_std:]
if '#include <android/looper.h>' not in s:
    first_std = s.index('#include <')
    s = s[:first_std] + '#include <android/looper.h>\n' + s[first_std:]
open(A, 'w', encoding='utf-8').write(s)

patch('dil/support/dil_android.h', [
    ("// Ask the platform again. Not free",
     "// v11 stage 4: wakes the thread attach() was called on out of\n"
     "// ALooper_pollOnce(), from any thread, and remembers that it did until\n"
     "// take_wake(). attach() makes it DIL's dil::wake_host(), so a picture decoded\n"
     "// on a worker, the input method's text and TalkBack's clicks each get the\n"
     "// frame that takes them while the app is otherwise idle.\n"
     "void wake();\n"
     "bool take_wake();\n"
     "\n"
     "// Ask the platform again. Not free"),
])
print('ok')
