# The POSIX audit

Every `#if _WIN32 … #else` and `__ANDROID__` branch in `dil/` outside `third_party`, checked when Linux
became a target (2026-10-01): what the `#else` (the POSIX side) does, and whether it differs on Linux (glibc)
and the Mac (Darwin). "OK" means the branch was compiled with clang against glibc 2.31 (the Debian 11 sysroot)
and needs nothing per-OS; the Mac column is written from the APIs and is checked only on the Mac.

| File | The POSIX branch | Linux | Mac |
|---|---|---|---|
| `zip/dil_zip.cpp`, `zip/dil_zip_writer.cpp` | `fopen`/`stat`, `/` separators | OK | OK (`st_mtimespec` is not used) |
| `runtime/dil_settings.cpp` | the store file through `fopen` + `rename` | OK | OK |
| `runtime/dil_date.cpp` | `localtime_r` | OK | OK |
| `runtime/dil_image.cpp` | `fopen`; `file://` paths | OK | OK |
| `runtime/dil_reflect.cpp` | `snprintf` | OK | OK |
| `runtime/dil_screen.cpp` | standard locations from `$HOME` | OK; `user-dirs.dirs` through the Linux services (`dil_platform_linux.cpp`) | the Library folders |
| `runtime/dil_screen.h` | `os_name()` | `"linux"` | `"osx"` |
| `net/dil_net_tcp.cpp`, `net/dil_net_udp.cpp` | BSD sockets, `poll`, `O_NONBLOCK` | OK; SIGPIPE ignored by the host (`MSG_NOSIGNAL` not needed) | needs `SO_NOSIGPIPE` per socket |
| `net/dil_net_ifaddr.cpp` | `getifaddrs` | OK | OK (`IFF_*` the same) |
| `net/dil_net_cache.cpp`, `net/dil_net_req.cpp` | `mkdir`, `stat`, `/` | OK | OK |
| `work/dil_work.cpp`, `work/dil_work_download.cpp` | files under the data folder | OK | OK |
| `support/dil_secret.cpp` | Android Keystore / DPAPI / none | the Secret Service (`DIL_LINUX_DESKTOP`) | Keychain |
| `support/dil_desktop.cpp` | clipboard, open-url, system fonts | the Linux layer (`DIL_LINUX_DESKTOP`): the Display's clipboard, the OpenURI portal / `xdg-open`, fontconfig | the plan |
| `support/dil_desktop_pick.cpp` | no pickers | the FileChooser portal (`dil_platform_linux.cpp`) | the plan |
| `platform/dil_platform_desktop.cpp` | data folders, locale | `$XDG_DATA_HOME/<id>`, `$XDG_CACHE_HOME/<id>`; `LC_ALL`, `LC_MESSAGES`, `LANG` | `~/Library/Application Support/<id>`, `~/Library/Caches/<id>` (written, unchecked) |
| `render/dil_gl.cpp` | `GL/gl.h` linked | every entry point through `eglGetProcAddress` (`DIL_GL_LOADER`); GL 3.3 core or GLES 3 chosen at run time | the plan (Metal) |
| `test/dil_test.cpp` | `signal`, `fork`-free crash capture | OK | OK |
| `test/dil_test_grab.cpp` | no context | EGL surfaceless through `dlopen` | the plan |
| `compiler/dil_main.cpp`, `dil_lsp.cpp`, `dil_stack.cpp` | `pthread` stack size, the LSP's stdin/stdout | OK (dilc, `dilc --lsp` build and run here) | OK |
| `compiler/dil_hlsl.cpp` | `fxc` through `popen` | OK (only `--hlsl-fxc` needs Windows) | OK |

Fixed while auditing (real bugs the POSIX side had never shown):

- `compiler/dil_ast.h`: `Type::Element` changed the meaning of `Element` inside `Type` (an error with gcc).
- `runtime/dil_dyntr.h`: `uint32_t` without `<cstdint>`.
- `third_party/mcu/temperature/temperature_cache.cc`: `abs()` of a `double` resolved to the `int` overload with
  libstdc++ (the dynamic colour's temperature was truncated); now `std::abs`.
- `dil/CMakeLists.txt`: the Android target ignored `dil_app(INCLUDES ...)` (an app that used it did not build).
- `net/dil_net.cpp`, `net/dil_net_watchdog.cpp`: the worker pool and the watchdog are never destroyed at exit
  (glibc's `pthread_cond_destroy` waited for idle workers: every process that made a request hung on exit).

## The `__APPLE__` audit for iOS and iPadOS

A bare `__APPLE__` meant "the Mac" in twelve files outside `third_party`. The build now says `DIL_IOS=1` (the
toolchain file, `dil/cmake/ios-clang.cmake`, sets it for every language, headless test programs included) and
`DIL_IOS_HOST=1` for the UIKit layer, and each file is one of: Apple (both), Mac only, or needing an iOS case.

| File | What `__APPLE__` chose | iOS |
|---|---|---|
| `runtime/dil_screen.h` | `os_name()` is `"osx"` | **iOS case**: `"ios"` (one name for iPhone and iPad), under `DIL_IOS` |
| `runtime/dil_keycodes.h` | `kHostIsMac` swaps Ctrl and ⌘ | Apple: stays true (an iPad's keyboard is a Mac keyboard) |
| `render/dil_gpu.{h,cpp}` | the dispatch's native-window and frame functions | Apple: Metal and GL both, `Api::Metal` by default, GL where there is no Metal device |
| `render/dil_gl.cpp` | `<OpenGL/gl3.h>`, dlopen of OpenGL.framework | **iOS case**: `<OpenGLES/ES3/gl.h>`, OpenGLES.framework; the loader table and the run-time `g_gles` check are the Mac/Linux ones |
| `render/dil_metal.mm` | (Apple; no `__APPLE__` test, but macOS-only API) | **iOS case**: no `MTLCopyAllDevicesWithObserver`, `isLowPower`, `isRemovable`, `MTLCommandBufferErrorDeviceRemoved` on iOS: one device, never removed |
| `platform/dil_platform_desktop.cpp` | `~/Library/...` folders, `_NSGetExecutablePath`, CFLocale | Apple: `$HOME` is the sandbox, so the same paths are the container's `Library/Application Support` and `Library/Caches`; **iOS case**: `external_dir()` is `Documents`. (Linked on iOS: the plan expected a file of its own, and none was needed) |
| `net/dil_net_curl.cpp`, `dil_net_curl_dl.h` | system libcurl through the dyld shared cache | Mac only: not linked on iOS (no libcurl there); `dil_net_apple.mm` (NSURLSession) is |
| `runtime/dil_reflect.cpp` | `malloc_zone_statistics` | Apple: the same call |
| `test/dil_test_grab.cpp` | a CGL context, `OpenGL/OpenGL.h` | **iOS case**: an `EAGLContext` with no drawable (`dil_test_grab_ios.mm`) |
| `test/keys/keys_test.cpp` | `from_host(Meta)` is Control | Apple: unchanged |
| `preview/dil_preview.cpp` | the Cocoa preview | Mac only: the preview is a Mac program (`DIL_PREVIEW`); nothing of it runs on iOS |

Also: `support/dil_desktop.cpp`, `support/dil_secret.cpp` test `DIL_MACOS_DESKTOP`; each gained a `DIL_IOS_HOST` branch
(UIPasteboard, `UIApplication openURL`, the Keychain with `kSecAttrAccessibleAfterFirstUnlockThisDeviceOnly`).
`SO_NOSIGPIPE` is set on every socket in `dil_net_tcp.cpp` and `dil_net_udp.cpp` already (Darwin's).
