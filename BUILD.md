# Building DIL apps: `build.ps1` and `build.bat`

The same app folder builds two ways:

- an Android APK (and, if you ask, an App Bundle for Play), without Gradle
- a native Windows x64 program (`-Platform windows`)

There are two entry points:

| Script      | Use it when                                                                                  |
|-------------|----------------------------------------------------------------------------------------------|
| `build.bat` | You are in `cmd` (or PowerShell) and want the shortest command. |
| `build.ps1` | You are already in PowerShell.  |

Both take the app as its **folder**: a path, relative to the current folder or full
(`samples\demo`, `..\myapp`, `D:\work\myapp`). Nothing is looked up by name, and
there is no default app. `build.bat` checks the folder and calls `build.ps1 -Project <folder>`,
passing every other option through unchanged, so every option below works with both scripts.

Related scripts at the repo root, covered briefly at the end: `deploy.bat`, `dil-install.ps1`.

---

## 1. Quick start

```bat
:: Windows program, against this tree's dil\
build.bat ..\myapp -Platform windows -LocalDil

:: Android APK, installed on the phone and started
build.bat samples\demo -Install
```

```powershell
.\build.ps1 samples\demo                      # -> out\demo.apk
.\build.ps1 samples\notes -Install            # samples\notes, installed and started
.\build.ps1 -Project ..\myapp -Platform windows -Run
```

Run with no app, either script says how to name one (and exits with code 1).

---

## 2. What you need installed

### Android builds

| Tool | Where the script looks |
|------|------------------------|
| Android SDK | `ANDROID_SDK_ROOT`, then `ANDROID_HOME`, then `%LOCALAPPDATA%\Android\Sdk` |
| NDK, build-tools, SDK CMake | newest version under `<sdk>\ndk`, `<sdk>\build-tools`, `<sdk>\cmake` |
| A numbered platform (`android-35`, ...) | newest `<sdk>\platforms\android-<n>`. Preview platforms are skipped. |
| `adb` (only for `-Install`) | `<sdk>\platform-tools\adb.exe` |
| JDK (optional, recommended) | `JAVA_HOME`, the JBR that ships with Android Studio, or the usual JDK install folders |
| bundletool (only for `-Aab`) | the `BUNDLETOOL_JAR` environment variable |

What the JDK is for:
- **Input method bridge.** Without `javac`, the app still builds, but DIL's text editors get
  raw key events instead of a real input method. The build says
  `ime bridge  off: no JDK found` when this happens.
- **`keytool`.** Makes `keys\debug.keystore` (see [Signing](#9-signing-android)): you run it once, or
  the build does when `DIL_MAKE_DEBUG_KEY=1`.
- **`-Aab`.** Needs `java` and `jarsigner`.
- **Apps that use `PUSH`.** Need `javac` to compile the libraries' R classes.

### Windows builds

- Visual Studio, found with `vswhere`. The build uses its C++ tools and the CMake and
  Ninja that ship with it.
- For the default `-Compiler clang`: the **C++ Clang tools for Windows** component
  (`VC\Tools\Llvm\x64\bin\clang-cl.exe`). If you don't have it, pass `-Compiler msvc`.
- For `-SignCert`: `signtool.exe` from a Windows 10/11 SDK.

---

## 3. What makes a folder an app

An app folder has:

- `CMakeLists.txt` that calls `dil_app()` (the old name `dil_android_app()` still works)
- its `.dil` files
- **Android:** `AndroidManifest.xml`. The package and the label come from this file.
- **Windows:** `Manifest.json` or `WindowsManifest.json`
- optionally:
  - `Manifest.json`: the central manifest. It holds `version`, `dil`, `platforms`, `name`,
    `id`, `icon` and so on.
  - `res\`: Android resources, such as the launcher icon

**The app's name** is its folder name. A `set(DIL_APP_NAME <name>)` line in
`CMakeLists.txt` overrides it, which is useful for folders with generic names (an app's
`android` and `server` folders, say). The name decides the build folder and the output names.

**Which DIL it builds against.** The `"dil"` key in `Manifest.json` decides:
- `"dil": "1.0.0"`: the DIL from git tag `1.0.0`. It is installed once, under `C:\DIL\1.0.0`
  (or `%DIL_HOME%\1.0.0`), the first time a build needs it.
- `"dil": "local"`, or no `"dil"` key: this working tree's `dil\`. The samples always build
  this way.
- `-LocalDil` (or `DIL_LOCAL=1` in the environment): forces this tree's `dil\` for one
  build, whatever the manifest says. Use it to try a DIL change in a real app before it has
  a version tag.

"This working tree" is the DIL checkout that builds the app: the one whose script you ran,
unless the app or you name another (below).

### Which DIL builds an app

Two things are kept apart:

- **which DIL the app wants** -- a version, or `"local"` -- is its `Manifest.json`'s `"dil"`
  (above), committed with the app;
- **where a DIL checkout is** on this machine is never committed: the build looks for it.

The checkout is the first of:

1. `-DilRoot <folder>` (`build.ps1`, `build.bat`, `deploy.bat`, `tools\preview.ps1`), or
   `--dil-root <folder>` (`build.sh`, `deploy.sh`, `tools/preview.sh`);
2. `DIL_ROOT` in the environment;
3. `dil-root.txt`, the nearest at or above the app's folder: its first line that is neither
   empty nor a `#` comment names the folder, relative to the file's own folder or full;
4. the checkout whose script you ran.

When the one found is not the checkout whose script you ran, **that checkout's own script takes
the build over**, with the same options, so its scripts and its `dil\` always go together. The
build says so: `DIL  D:\work\dil-next (its build.ps1 builds this)`. In that checkout,
`Manifest.json` then decides as before: a version (installed from that checkout's tags) or
`"local"` (that checkout's working tree).

```
# dil-root.txt, at the root of a repository of apps: every app in it builds with this DIL.
# It says where DIL is on this machine: keep it out of git.
..\dil
```

```bat
build.bat ..\myapps\notes                             & rem the checkout ..\myapps\dil-root.txt names
build.bat ..\myapps\notes -DilRoot D:\work\dil-next  & rem that checkout, this once
```

A folder that `-DilRoot`, `DIL_ROOT` or a `dil-root.txt` names and that is not a DIL checkout (a
folder with `dil-use.cmake` and `dil\CMakeLists.txt`) stops the build with that message: it never
falls through to the next. The scripts set `DIL_ROOT` for the CMake they run; a `DIL_ROOT` that
`.\build.ps1` leaves behind in a PowerShell session is not taken for your choice by the next
build (`DIL_ROOT_SET_BY_SCRIPT` marks it).

**Without the scripts** -- Visual Studio, CLion, Zed, `cmake` by hand -- the app's
`CMakeLists.txt` includes **`find-dil.cmake`** before `project()`. Copy it from this
repository's root into the app's repository (one copy serves every app there) and let the app look
for it, so that the app can be moved to another folder:

```cmake
cmake_minimum_required(VERSION 3.22)
find_file(FIND_DIL find-dil.cmake PATHS ${DIL_ROOT} $ENV{DIL_ROOT} .. ../.. ../../.. ../../../..
          PATH_SUFFIXES dil NO_DEFAULT_PATH NO_CMAKE_FIND_ROOT_PATH NO_CACHE REQUIRED)
include(${FIND_DIL})
project(myapp LANGUAGES CXX C)
include(${DIL_DIR}/CMakeLists.txt)
```

`find_file` takes the `find-dil.cmake` of `-DDIL_ROOT` or `DIL_ROOT` first -- the build scripts
set it, so with them an app builds from any folder, with no copy at all -- then the nearest in the
four folders above the app, or in a folder named `dil` in one of them.

`find-dil.cmake` looks the same way: `-DDIL_ROOT=<folder>` (an IDE's CMake settings), then `DIL_ROOT` (what the
build scripts set), then `dil-root.txt`; then, in place of 4, a DIL checkout at or above the
app's folder, or a folder named `dil` beside one of those folders. So a repository of apps
cloned next to `dil` needs no setup at all. It includes the checkout's `dil-use.cmake`, which
reads `"dil"`; a configure says what it took: `-- DIL checkout: <folder> (<how>)`. A
`-DDIL_ROOT` stays in the build folder's cache, as any `-D` does.

A project that includes `dil/CMakeLists.txt` itself -- an app's test suite, a probe -- sets
`FIND_DIL_NO_USE` first: `find-dil.cmake` then only finds the checkout (`DIL_ROOT`), and the
project builds against its working tree:

```cmake
set(FIND_DIL_NO_USE ON)
include(${CMAKE_CURRENT_SOURCE_DIR}/../../find-dil.cmake)
include(${DIL_ROOT}/dil/CMakeLists.txt)
```

The apps in this repository (`samples\`) have the same lines: a sample can be moved to a
repository of apps, and an app into `samples\`, unchanged. A build folder is named after the app
only, so the build scripts start it again when the app in it was in another folder.

---

## 4. `build.bat` in detail

```
build.bat <path\to\app folder> [build.ps1 options...]
```

The app is its folder, which must hold its `CMakeLists.txt`. A relative path counts from the
current directory, so `build.bat samples\demo` works from the repo root and `build.bat ..\myapp`
from anywhere beside it. A bare name is not looked up anywhere; a folder with no
`CMakeLists.txt` gets:

```
build.bat: "<folder>" is not an app folder (no CMakeLists.txt there). Give the app's
folder as a path, relative to the current folder or full.
```

Everything after the folder goes to `build.ps1` exactly as typed. The exit code is
`build.ps1`'s.

> **Do not pass `-Project` to `build.bat`.** It already passes `-Project`, so a second
> one is an error.

### `build.bat` examples

```bat
:: Android
build.bat samples\demo                                   & rem samples\demo -> out\demo.apk
build.bat samples\demo -Clean                                  & rem a fresh build folder
build.bat samples\docpage -Abi armeabi-v7a                 & rem a 32-bit-only APK
build.bat samples\notes -Install -Serial R5CT1234ABC       & rem install on one of several phones
build.bat samples\links -Aab -Armv7                      & rem Play bundle with arm64 + armv7
build.bat samples\calculator -Debug -Install             & rem debuggable APK, out\calculator-debug.apk

:: Windows
build.bat ..\myapp -Platform windows -LocalDil
build.bat ..\myapp -Platform windows -LocalDil -Run  & rem start the exe once it is built
build.bat samples\icons -Platform windows -Compiler msvc
build.bat samples\controlsgallery -Variant all -Platform windows

:: Apps outside the repo
build.bat D:\work\myapp -Platform windows -LocalDil
```

---

## 5. `build.ps1` in detail

```powershell
.\build.ps1 [-Project] <folder> [-Platform android|windows] [options...]
```

If you run `build.ps1` from `cmd` and scripts are blocked:
`powershell -NoProfile -ExecutionPolicy Bypass -File build.ps1 ...` (this is what
`build.bat` does).

### 5.1 Choosing the app

| Option | Meaning |
|--------|---------|
| `-Project <folder>` | Any app folder, in this repo or anywhere else. Relative to the current directory. `-Project` itself may be left out: the first argument is the folder. |
| *(no folder)* | Nothing is built: the script says how to name the app and exits with code 1. |
| `-Variant <name>` | One variant of a project that builds several packages from one `CMakeLists.txt`. See [section 6](#6-variants). |

### 5.2 Options for both platforms

| Option | Default | Meaning |
|--------|---------|---------|
| `-Platform android\|windows` | `android` | What to build for. |
| `-Clean` | off | Delete the app's build folder first. This forces a full reconfigure and rebuild. |
| `-DilRoot <dir>` | none | The DIL checkout that builds the app, when it is not this one: its own `build.ps1` takes the build over. Without it: `DIL_ROOT`, the app's `dil-root.txt`, else this checkout. See ["Which DIL builds an app"](#which-dil-builds-an-app). |
| `-LocalDil` | off | Build against this tree's `dil\`, whatever DIL `Manifest.json` names. When you leave it off, each configure passes `-DDIL_LOCAL=OFF`, so the build folder goes back to the manifest's version. `DIL_LOCAL=1` in the environment still wins. |
| `-Debug` | off | A debuggable build that never overwrites the release build. See [section 7](#7-debug-builds). |
| `-OutDir <dir>` | `out` | Where outputs go. **Give a path relative to the repo root.** |
| `-Variant <name>\|all` | none | See [section 6](#6-variants). |

### 5.3 Android options

| Option | Default | Meaning |
|--------|---------|---------|
| `-Abi arm64-v8a\|armeabi-v7a\|x86_64` | the app's `AndroidManifest.json` `abis`, else `arm64-v8a` | The main native lane. `x86_64` is for the emulator. Given, it replaces the manifest's list. |
| `-Armv7` | off | Also builds an `armeabi-v7a` lane (into `build\armeabi-v7a-<app>\`) and adds it to the APK and the bundle. Use it to support old 32-bit phones. An app that always ships it lists its ABIs in `AndroidManifest.json` instead: `{ "abis": ["arm64-v8a", "armeabi-v7a"] }`. |
| `-MinSdk <n>` | `24` | `minSdkVersion`, and the NDK's `ANDROID_PLATFORM`. |
| `-TargetSdk <n>` | `0` | `targetSdkVersion`, and the `android.jar` aapt2 compiles against. `0` uses `dil_app(... TARGET_SDK n)` if the project sets it, otherwise the newest installed platform. Pin it when a build must not change from machine to machine. It must be ≥ `-MinSdk` and installed (or older than the newest installed platform). |
| `-Stl c++_static\|system\|none` | `c++_static` | The C++ standard library. Keep the default: DIL needs libc++, and `c++_static` links in only what the app uses. |
| `-Install` | off | `adb install -r`, then start the manifest's launcher activity. If the app has a version, the script checks that the installed package reports it. |
| `-Serial <serial>` | `%ANDROID_SERIAL%` | Which device `-Install` uses, as shown by `adb devices`. If you leave it out and several devices are attached, the script lists them and stops. |
| `-Aab` | off | Also builds `out\<app>.aab` for Play and `out\<app>-native-debug-symbols.zip`. Needs `BUNDLETOOL_JAR` and a JDK. |

### 5.4 Windows options

| Option | Default | Meaning |
|--------|---------|---------|
| `-Compiler clang\|msvc` | `clang` | `clang` uses clang-cl and lld-link from Visual Studio's LLVM. `msvc` uses `cl.exe`. Both use the same build folder. If you switch compilers, the script notices and rebuilds from scratch. |
| `-Run` | off | Start the exe once it is built. |
| `-SignCert <file.pfx>` / `-SignPassword <pw>` | unsigned | Sign the exe (and, in a bundle, every exe and dll) with `signtool`. The signature is SHA-256 and timestamped by DigiCert. |
| `-OpenGL` | off | Also link the OpenGL renderer (`--renderer gl`, and the fallback if Direct3D 11 can't start). |

Options that belong to the other platform are ignored. For example, `-Abi` does nothing
with `-Platform windows`, and `-Run` does nothing for Android.

### 5.5 `build.ps1` examples

```powershell
# ---- Android ---------------------------------------------------------------
.\build.ps1 samples\demo                               # arm64-v8a, minSdk 24
.\build.ps1 samples\blank -Install                     # the template, installed and started
.\build.ps1 -Project D:\work\my-dil-app -Install       # an app outside the repo
.\build.ps1 -Project samples\notes -Install -Serial emulator-5554
.\build.ps1 samples\notes -Abi x86_64 -Install         # for an x86_64 emulator
.\build.ps1 samples\demo -Abi armeabi-v7a -Install     # 32-bit only, ~15-20% smaller code
.\build.ps1 -Project samples\docpage -TargetSdk 34   # pinned target SDK
.\build.ps1 samples\links -Aab                         # APK + .aab + debug symbols zip
.\build.ps1 samples\links -Aab -Armv7                  # same, with a 32-bit lane too
.\build.ps1 samples\calculator -Debug -Install         # debuggable APK
.\build.ps1 -Project samples\customstyleguide -Variant material -Install
.\build.ps1 samples\notes -Clean                       # from scratch
.\build.ps1 samples\notes -OutDir out\nightly          # -> out\nightly\notes.apk

# ---- Windows ---------------------------------------------------------------
.\build.ps1 samples\notes -Platform windows -Run
.\build.ps1 -Project ..\myapp -Platform windows -LocalDil
.\build.ps1 -Project samples\docpage -Platform windows -Compiler msvc
.\build.ps1 samples\calculator -Platform windows -Debug
.\build.ps1 -Project samples\notes -Platform windows -SignCert C:\certs\me.pfx -SignPassword $pw
.\build.ps1 samples\gfx -Platform windows -OpenGL

# ---- Every variant ---------------------------------------------------------
.\build.ps1 samples\controlsgallery -Variant all
.\build.ps1 samples\controlsgallery -Variant all -Platform windows
```

`tools\windows\build-windows.ps1` is what `-Platform windows` runs. You can call it
directly with the same Windows options (`-Project`, `-Variant`, `-Compiler`,
`-Clean`, `-Run`, `-SignCert`, `-SignPassword`, `-OutDir`, `-LocalDil`, `-OpenGL`,
`-Debug`). `-Variant all` only works through `build.ps1`.

---

## 6. Variants

A project can build several packages from one `CMakeLists.txt`. Examples: a controller
and a standalone edition, or one build per DIL style.

- **`-Variant <name>`** builds one variant:
  - **Android manifest:** `AndroidManifest.<name>.xml` if it exists. Otherwise the plain
    `AndroidManifest.xml`, with `.<name>` added to the package and ` (<name>)` added to a
    literal label. That way the variants install side by side.
  - **Windows manifest:** `WindowsManifest.<name>.json` if it exists, otherwise the plain
    one with the id and name suffixed the same way.
  - **Android icon:** `res.<name>\` if it exists, otherwise `res\`.
  - **CMake:** gets `-DDIL_APP_VARIANT=<name>`, so the project's `CMakeLists.txt` can branch
    on it.
  - **Build folder:** `build\<abi>-<app>-<name>\` (Android) or `build\win64-<app>-<name>\`
    (Windows).
  - **Output:** `out\<app>-<name>.apk` or `out\<app>-<name>-win64\`.
- **`-Variant all`** builds every variant listed in the project's `CMakeLists.txt`, such as
  `set(DIL_APP_VARIANTS ${DIL_STYLES})`, one after another. Every other option you passed
  goes to each build. At the end it prints a table of `ok` / `FAILED` results, and exits
  with code 1 if any variant failed.
- **No `-Variant`:** a single-variant app.

---

## 7. Debug builds

`-Debug` is PowerShell's built-in common parameter. Here it means "make a debug build",
and PowerShell's debug prompts are turned off.

| | Android | Windows |
|-|---------|---------|
| Compiler flags | `-O0 -g`, `dilc --debug-lines` | `-O0` with a PDB, `dilc --debug-lines` |
| Build folder | `build\<abi>-<app>-debug\` | `build\win64-<app>-debug\` |
| Output | `out\<app>-debug.apk` (`android:debuggable="true"`) | `out\<app>-win64-debug\` with the exe, the PDB and `dilmap\` |
| Symbols | `out\<app>-debug-symbols\<abi>\libmain.so` (unstripped, for LLDB), `dilmap\`, `debug-target.json` | in the output folder |

A debug build never overwrites the release build.

---

## 8. Where things end up

| | Android | Windows |
|-|---------|---------|
| Build folder | `build\<abi>-<app>[-<variant>][-debug]\` | `build\win64-<app>[-<variant>][-debug]\` |
| Output | `out\<app>[-<variant>][-debug].apk` | `out\<app>[-<variant>]-win64[-debug]\<id>.exe` |
| Extra outputs | `-Aab`: `out\<app>.aab`, `out\<app>-native-debug-symbols.zip` | none |
| Full build log | the console | `build\win64-<app>\build-windows.log` (the console shows a progress bar, and on failure the errors) |
| Crash symbols | `build\<abi>-<app>\libmain.so` (unstripped, for `ndk-stack`) | the PDB (with `-Debug`) |

The Windows output folder also holds the files the app ships with: shared libraries such as
`pdfium.dll` or `tessdata\`, and folders added with `dil_ship()`. A **bundle**
(`dil\cmake\dil_bundle.cmake`) is a project of several programs. All of them, as listed in
its `gen\dil_bundle.txt`, are copied into one folder.

---

## 9. Signing (Android)

APKs are signed with APK Signature Scheme v2 only. That's enough for minSdk 24.

- **Default key:** `keys\debug.keystore` (alias `androiddebugkey`, store and key password
  `android`). The `keys` folder is not in the repository: each machine has its own. If the
  file is missing, the build stops before compiling and says where it goes, what it must
  hold and the `keytool` command that makes a new one. With `DIL_MAKE_DEBUG_KEY=1` in the
  environment the build makes it instead (a clean CI machine). An APK signed with a new key
  does not install over one signed with another: keep the file you sign with.
- **Release key:** set these environment variables before building. The same key signs
  the APK and the `.aab`.

```powershell
$env:DIL_KEYSTORE   = 'C:\keys\release.jks'
$env:DIL_KEY_ALIAS  = 'release'
$env:DIL_STORE_PASS = '...'
$env:DIL_KEY_PASS   = '...'      # can be left out when it equals DIL_STORE_PASS
.\build.ps1 -Project samples\docpage -Aab -Armv7
```

The passwords reach `apksigner` and `jarsigner` through environment variables, never on a
command line.

---

## 10. Environment variables

| Variable | Used for |
|----------|----------|
| `ANDROID_SDK_ROOT` / `ANDROID_HOME` | The Android SDK folder. |
| `ANDROID_SERIAL` | Default for `-Serial`. |
| `JAVA_HOME` | The JDK: input method bridge, keytool, `-Aab`, `PUSH`. |
| `BUNDLETOOL_JAR` | Path to `bundletool-all-<version>.jar`, for `-Aab`. |
| `DIL_KEYSTORE`, `DIL_KEY_ALIAS`, `DIL_STORE_PASS`, `DIL_KEY_PASS` | Android release signing. |
| `DIL_LOCAL=1` | Same as `-LocalDil` for every build in this shell. |
| `DIL_ROOT` | The DIL checkout that builds the app, when no `-DilRoot` says otherwise. See ["Which DIL builds an app"](#which-dil-builds-an-app). |
| `DIL_HOME` | Where installed DIL versions go (default `C:\DIL`). |
| `DIL_MAKE_DEBUG_KEY=1` | Let an Android build make `keys\debug.keystore` when it is missing, instead of stopping. |

---

## 11. Related scripts

```bat
:: Build + install + start. The second argument is the serial when it doesn't start with "-".
deploy.bat samples\demo
deploy.bat samples\notes emulator-5554
deploy.bat samples\docpage -Abi armeabi-v7a
```

```powershell
.\dil-install.ps1 1.0.0          # install a DIL version ahead of time (builds normally do it themselves)
.\dil-install.ps1 1.0.0 -Force   # reinstall
.\dil-install.ps1 -List
.\tools\preview.ps1 -Project samples\blank   # the desktop preview of an app
```

`build.sh` is the Linux and macOS counterpart of `build.ps1`. This guide doesn't cover it.

---

## 12. Troubleshooting

| Message | What to do |
|---------|------------|
| `Android SDK not found. Set ANDROID_SDK_ROOT.` | Set `ANDROID_SDK_ROOT` to the SDK folder. |
| `missing tool: ...` | Install the NDK, build-tools and the CMake package with the SDK manager. |
| `... asks for target SDK N; the newest platform installed is ...` | `sdkmanager "platforms;android-N"`, or lower `-TargetSdk`. |
| `no signing key: ...\keys\debug.keystore is missing` | Put your debug keystore there, or make one: the message gives the `keytool` command. See [Signing](#9-signing-android). |
| `keytool not found` | Set `JAVA_HOME` to a JDK, or put your own `keys\debug.keystore` in place. |
| `-Aab needs bundletool` | Download bundletool and set `BUNDLETOOL_JAR`. |
| `no device or emulator attached` / `pass -Serial <serial>` | Check `adb devices`, then pass `-Serial`. |
| `clang-cl.exe not found` | Install the VS component *C++ Clang tools for Windows*, or use `-Compiler msvc`. |
| `... has no Manifest.json or WindowsManifest.json` | Windows builds need one of the two. |
| `name the app: -Project <folder> ...` | Give the app's folder: `.\build.ps1 samples\demo`. |
| `build.bat: "..." is not an app folder` | Give the folder that holds the app's `CMakeLists.txt`, as a path. |
| A Windows build fails with only a few lines shown | Read the full log: `build\win64-<app>\build-windows.log`. |
| Odd results after switching DIL versions or toolchains | Add `-Clean`. |
