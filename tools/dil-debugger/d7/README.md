# Android attach recipe (D0 step 3, D7)

Verified 2026-10-09 on the moto (<serial>, Android 14) with `calculator-debug.apk`
(`build.ps1 samples\calculator -Debug -Install`). The client is LLDB 21.1.8 from
`dil/third_party/lldb`. The server is the NDK 27 `lldb-server` (LLDB 18); the
version gap does no harm. `attach_probe.sh` runs it all
(`attach-lldb21.txt` is its output).

1. `adb push <ndk>/toolchains/llvm/prebuilt/windows-x86_64/lib/clang/18/lib/linux/aarch64/lldb-server /data/local/tmp/`
2. `adb shell run-as <pkg> sh -c 'cp /data/local/tmp/lldb-server ./lldb-server && chmod 700 ./lldb-server'`
   (the app's data dir; `run-as` needs `android:debuggable`, which `-Debug` sets)
3. `adb shell setprop debug.dil.wait <pkg>`, then `am start -a android.intent.action.MAIN -c android.intent.category.LAUNCHER -p <pkg>` (the launcher activity: NativeActivity, or dil.DilActivity in an ALARMS app).
   The app logs "DIL: waiting for a debugger" and holds in `dil_debug_wait.h`.
4. `adb shell run-as <pkg> ./lldb-server platform --server --listen unix-abstract:///<pkg>-dildbg/platform.sock`
   (keeps running; the adb shell must stay open)
5. LLDB, with `ANDROID_SERIAL` set and `adb` on PATH:

       settings set plugin.jit-loader.gdb.enable off      # else LLDB 21 crashes on attach, 20 stops in ART's JIT hook
       platform select remote-android
       platform connect unix-abstract-connect:///<pkg>-dildbg/platform.sock
       settings append target.exec-search-paths <out>\<app>-debug-symbols\arm64-v8a
       attach <pid>
       process handle -p true -s false -n false SIGSEGV SIGBUS SIGPWR SIGXCPU SIG33 SIG35   # ART's own signals
       breakpoint set -f calc_key.dil -l 233
       continue

   - `image list libmain.so` shows the unstripped copy from the symbols folder.
     LLDB pairs it with the APK's stripped one by build id (`--build-id=sha1`,
     debug builds only).
   - The stop is `ui::CalcKey::flush(...) at calc_key.dil:233:13`.
   - `frame variable this->label_` gives `"AC"`; `next` goes to `calc_key.dil:234`.
6. `adb shell setprop debug.dil.wait ''` once attached.

What DILdbg does with it (D7): the same steps, with step 5 sent as `lldb-dap`
`attachCommands` (and `initCommands` for the two settings).
