# Setting up the build environment from a blank Windows machine

Two independent guides. Do **Part 1** to build APKs, **Part 2** to build native
Windows apps. Part 1 has one step that is shared with Part 2 (Visual Studio),
because DIL's compiler `dilc` is a *host* program and is built with Visual
Studio even when the app itself targets Android.

Everything below was checked against the scripts in this repository
(`build.ps1`, `tools\windows\build-windows.ps1`, `dil\CMakeLists.txt`,
`dil\cmake\*.cmake`) and against the machine they are developed on. The versions
listed are the ones known to work; newer ones normally do too, because the
scripts pick the newest installed NDK / build-tools / platform.

Assumed: Windows 10 or 11, x64, an administrator account, and an internet
connection (the first configure of an app that uses PDFium, OCR, video or push
downloads what it needs; see "Things that download by themselves").

## The quick way: the install-deps scripts

Three scripts at the repository's root do the parts below for you, for the machine they run
on. Each is safe to run again: what is already installed is left alone. `-DryRun` /
`--dry-run` prints what it would do and changes nothing.

| Script | Installs |
|---|---|
| `install-deps-windows.ps1` | Git; Visual Studio (Community, or the components added to the one `vswhere` finds): the C++ desktop workload, its Clang tools, its CMake tools and a Windows 11 SDK; a JDK 17 (and `JAVA_HOME`); the Android SDK's command-line tools, then `platform-tools`, `platforms;android-35`, `build-tools;35.0.0`, `cmake;3.22.1` and `ndk;27.0.12077973`, licences accepted; Python 3 and Pillow |
| `install-deps-linux.sh` | (Debian/Ubuntu, with apt) git, clang, lld, CMake, Ninja, the AppImage tools and the Debian 11 sysroot(s) Linux apps compile against; a JDK 17 and the Android SDK as above; Pillow |
| `install-deps-macos.sh` | (with Homebrew) Xcode's command-line tools, CMake, Ninja; a JDK 17 and the Android SDK as above; spirv-tools and Pillow |

| Option | Windows | Linux | macOS | What it does |
|---|---|---|---|---|
| no Android | `-NoAndroid` | `--no-android` | `--no-android` | skips the JDK and the Android SDK |
| no extras | `-NoExtras` | | `--no-extras` | skips Python/Pillow (and spirv-tools on the Mac) |
| sysroots | | `--arch x86_64\|aarch64\|both` | | which Linux sysroot(s) to make (default: this machine's) |
| video | `-Video` | `--video` | `--video` | also what FFmpeg is built with, for apps with `VIDEO` (below) |
| dry run | `-DryRun` | `--dry-run` | `--dry-run` | prints the steps, changes nothing |

**`-Video` / `--video`.** An app with `VIDEO` builds FFmpeg (with dav1d) from source once, on
its first build, which takes several minutes; later builds reuse it. That build needs:

- Windows: MSYS2 at `C:\msys64` (`-DDIL_MSYS2_DIR=<folder>` for another), with UCRT64's
  `gcc`, `meson`, `ninja`, `nasm` and `pkgconf`, and `make` and `diffutils`. The script
  installs MSYS2 with winget, updates it (`pacman -Syu`), then installs those with pacman.
- Linux: `make`, `meson`, `ninja-build`, `pkg-config`, `libva-dev`, `libdrm-dev` and
  `xz-utils`, and `nasm` on x86_64.
- macOS: `meson` and `pkg-config` (CMake and Ninja are already there), and `nasm` on Intel.

What the scripts do not do: the full Xcode app for iOS builds (App Store), signing
certificates and keystores, and a phone's developer mode. Open a new terminal afterwards, so
`PATH` and `JAVA_HOME` are current, then check with `.\build.ps1 -Platform windows
samples\demo -Run` (Windows) or `tools/linux/bootstrap.sh` / `tools/macos/bootstrap.sh`.
The parts below do the same by hand and say why each piece is needed.

---------------------------------------------------------------------------

## 0. Common to both: PowerShell and the repository

1. **PowerShell.** Windows PowerShell 5.1 ships with Windows and is enough. It
   refuses to run unsigned scripts by default, so once, in a normal (not
   admin) PowerShell window:

   ```powershell
   Set-ExecutionPolicy -Scope CurrentUser -ExecutionPolicy RemoteSigned
   ```

2. **Git** (only to get the sources; skip if you copy the folder):

   ```powershell
   winget install --id Git.Git -e
   ```

   Close and reopen the terminal afterwards so `git` is on `PATH`.

3. **Get the repository** somewhere with a short path (the build trees get
   deep; `D:\work\dil` or `C:\dev\dil` are fine, `C:\Users\<you>\Documents\...\...` is
   asking for trouble):

   ```powershell
   git clone <your repository url> D:\work\dil
   cd D:\work\dil
   ```

4. *(Optional, recommended)* enable long paths, admin PowerShell, then reboot:

   ```powershell
   Set-ItemProperty HKLM:\SYSTEM\CurrentControlSet\Control\FileSystem LongPathsEnabled 1
   ```

All commands below are run from the repository root in PowerShell.

---------------------------------------------------------------------------

# Part 1 - Android (APK) builds

`build.ps1` does **not** use Gradle or Android Studio. It drives CMake + Ninja +
the NDK, then `aapt2`, `zipalign` and `apksigner` by hand. So what you need is a
plain Android SDK folder with five components, a JDK, and Visual Studio (for
`dilc`).

## 1.1 Install a JDK (17 or newer)

Needed by:

- `sdkmanager` (it is a Java program),
- `javac` + `d8`, which build the input-method / FileProvider / Bluetooth dex
  bridges that DIL embeds (without a JDK the app still builds, but text fields
  fall back to raw key events, and `FILE_PROVIDER` / Bluetooth apps fail),
- `keytool`, to make `keys\debug.keystore` once (it is not in the repository).

```powershell
winget install --id EclipseAdoptium.Temurin.17.JDK -e
```

Then set `JAVA_HOME` (persistently) and reopen the terminal:

```powershell
[Environment]::SetEnvironmentVariable('JAVA_HOME', 'C:\Program Files\Eclipse Adoptium\jdk-17.0.13.11-hotspot', 'User')
```

(Use the real folder name under `C:\Program Files\Eclipse Adoptium\`.) The build
script also finds JDKs in the usual `Program Files` locations and Android
Studio's bundled `jbr`, so if you install Android Studio instead (1.2, option
B) you can skip this step - but `sdkmanager` on the command line will still
want `JAVA_HOME`.

Check:

```powershell
& "$env:JAVA_HOME\bin\javac" -version
& "$env:JAVA_HOME\bin\keytool" -help | Select-Object -First 1
```

## 1.2 Install the Android SDK

The build script looks for the SDK in this order: `ANDROID_SDK_ROOT`,
`ANDROID_HOME`, then `%LOCALAPPDATA%\Android\Sdk`. Use that last default unless
you have a reason not to.

### Option A - command-line tools only (smallest, no IDE)

1. Download "Command line tools only" for Windows from
   <https://developer.android.com/studio#command-line-tools-only>.
2. The zip contains a `cmdline-tools` folder. Unpack so the layout is exactly:

   ```
   %LOCALAPPDATA%\Android\Sdk\cmdline-tools\latest\bin\sdkmanager.bat
   ```

   (the folder named `latest` is required; the zip's own top folder is
   `cmdline-tools`, so rename/move its contents into `...\cmdline-tools\latest\`).
3. Accept licences and install the components:

   ```powershell
   $sdk = "$env:LOCALAPPDATA\Android\Sdk"
   $sm  = "$sdk\cmdline-tools\latest\bin\sdkmanager.bat"
   & $sm --sdk_root=$sdk --licenses
   & $sm --sdk_root=$sdk "platform-tools" "platforms;android-35" "build-tools;35.0.0" "cmake;3.22.1" "ndk;27.0.12077973"
   ```

### Option B - Android Studio

Install it (`winget install --id Google.AndroidStudio -e`), run it once so it
downloads the SDK to `%LOCALAPPDATA%\Android\Sdk`, then in
*Settings > Languages & Frameworks > Android SDK > SDK Tools* tick:
**Android SDK Build-Tools**, **NDK (Side by side)**, **CMake**,
**Android SDK Platform-Tools**; and in *SDK Platforms* one platform
(Android 15 / API 35 or newer). Studio is otherwise never used.

### What each component is for

| Component (sdkmanager id) | Why the build needs it |
|---|---|
| `platform-tools` | `adb.exe` - install to the phone, logcat, screenshots (only needed for `-Install` and testing) |
| `platforms;android-35` (or newer) | `android.jar` for `aapt2` and for the dex bridges; its number becomes `targetSdk` |
| `build-tools;35.0.0` (or newer) | `aapt2`, `zipalign`, `apksigner`, `d8` |
| `cmake;3.22.1` | the CMake + Ninja that `build.ps1` uses for the *Android* build (it looks in `Sdk\cmake\<newest>\bin`) |
| `ndk;27.0.12077973` | clang, `llvm-strip`, `android.toolchain.cmake`; the newest NDK folder found is used |

`build.ps1` picks the highest version it finds of each, so leaving old ones
installed is harmless. It aborts with "missing tool: ..." naming the file if
one is absent.

### Environment variables (optional)

Only if the SDK is not at the default location:

```powershell
[Environment]::SetEnvironmentVariable('ANDROID_SDK_ROOT', 'D:\Android\Sdk', 'User')
```

Adding `%LOCALAPPDATA%\Android\Sdk\platform-tools` to `PATH` is convenient for
running `adb` by hand but not required by the scripts.

## 1.3 Install Visual Studio (needed for `dilc`)

Every `.dil` file is turned into C++ by `dilc`, a host executable that the
Android build compiles first as a nested CMake project. That nested build uses
the CMake **bundled with Visual Studio** (the SDK's CMake 3.22 is too old to know
recent VS generators) and a Visual Studio generator. So install it exactly as in
Part 2, step 2.1 - the Android build needs at least the *Desktop development
with C++* workload. If you only ever build for Android you can skip the Clang
component and the Windows-specific extras, but installing the full list from
Part 2 costs little and avoids a second visit.

If you cannot use Visual Studio, `-DDIL_HOST_CMAKE=<cmake.exe>` and
`-DDIL_HOST_GENERATOR=<generator>` (see `dil/README.md`, "host build") let you
point at another host CMake + compiler, but that path is not what the project
is tested with.

## 1.4 Prepare a phone (or emulator)

1. Phone: *Settings > About phone*, tap **Build number** seven times, then
   *Developer options > USB debugging* on. Plug in over USB, accept the RSA
   prompt on the phone.
2. Some vendors add a second switch: on Xiaomi/MIUI also enable **Install via
   USB** (and sometimes **USB debugging (Security settings)**), otherwise
   `adb install` is refused.
3. Check:

   ```powershell
   & "$env:LOCALAPPDATA\Android\Sdk\platform-tools\adb.exe" devices
   ```

   The phone should show as `device`. With several devices attached, pass
   `-Serial <serial>` to `build.ps1`.

An emulator works too (`sdkmanager "emulator" "system-images;android-35;google_apis;x86_64"`
and create an AVD), then build with `-Abi x86_64`; a real arm64 phone is the
tested target.

## 1.5 First build (you run this)

```powershell
.\build.ps1 samples\demo -Install
```

Expected: a banner listing SDK / NDK / build-tools versions, `dilc` being built
once (the first run is slow), then `-> out\demo.apk`, and the app starting on the
phone. `-Abi armeabi-v7a` / `x86_64` select other ABIs; `-Clean` wipes the app's
build directory. Output lives in `build\<abi>-<app>\` and `out\<app>.apk`.

Signing uses `keys\debug.keystore` (password `android`, alias `androiddebugkey`), which is
not in the repository: when it is missing the build stops and says what to put there, with
the `keytool` command that makes one (`DIL_MAKE_DEBUG_KEY=1` lets the build make it).

### Android checklist

- [ ] `powershell` can run scripts (execution policy)
- [ ] JDK 17+ installed, `JAVA_HOME` set, `javac` works
- [ ] SDK at `%LOCALAPPDATA%\Android\Sdk` (or `ANDROID_SDK_ROOT` set)
- [ ] `platform-tools`, one `platforms;android-NN`, `build-tools;NN`, `cmake;3.22.1`, `ndk;27.x`
- [ ] SDK licences accepted (`sdkmanager --licenses`)
- [ ] Visual Studio with *Desktop development with C++* (for `dilc`)
- [ ] Phone with USB debugging, visible in `adb devices`

---------------------------------------------------------------------------

# Part 2 - Windows (native x64 exe) builds

`build.ps1 -Platform windows` (which calls `tools\windows\build-windows.ps1`)
builds a static-CRT x64 `.exe` and a zip. The default compiler is **clang-cl +
lld-link**, the LLVM that ships *inside* Visual Studio; `-Compiler msvc` uses
`cl.exe` instead. The renderer is Direct3D 11 (falls back to the WARP software
rasteriser, so no particular GPU is needed) and shaders are compiled by `fxc`
from the Windows SDK.

Everything comes from one installer. No separate LLVM, CMake, Ninja or Windows
SDK download is needed - the script uses the copies inside Visual Studio.

## 2.1 Install Visual Studio

The scripts locate it with `vswhere` (`-latest`), so any edition works: the
free **Community** edition is what this project is developed on (Visual Studio
2026, "version 18"; Visual Studio 2022 should also work but the project is only
verified with 18).

```powershell
winget install --id Microsoft.VisualStudio.Community -e
```

(or download from <https://visualstudio.microsoft.com/downloads/>). In the
installer choose the **Desktop development with C++** workload, then on the
*Individual components* tab make sure these are ticked:

| Component | Why |
|---|---|
| MSVC (latest) build tools for x64/x86 | headers, `vcvars64.bat`, the STL, `link.exe`, `cl.exe` for `-Compiler msvc` |
| Windows 11 SDK (10.0.26100 or 10.0.22621) | Win32/D3D11/WinHTTP headers and libs, `fxc.exe`, `signtool.exe` |
| C++ CMake tools for Windows | the bundled `cmake.exe` and `ninja.exe` (also used for the `dilc` host build in Part 1) |
| **C++ Clang tools for Windows** (a.k.a. "C++ Clang Compiler for Windows") | `clang-cl.exe`, `lld-link.exe`, `llvm-lib.exe` - the default compiler |

Non-obvious point: *C++ Clang tools for Windows* is **not** part of the default
workload selection. If it is missing, the build stops with
`clang-cl.exe not found in ...\VC\Tools\Llvm\x64\bin`.

Command-line equivalent for an already installed VS (admin PowerShell):

```powershell
& "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\setup.exe" modify `
  --installPath "C:\Program Files\Microsoft Visual Studio\18\Community" `
  --add Microsoft.VisualStudio.Workload.NativeDesktop `
  --add Microsoft.VisualStudio.Component.VC.Llvm.Clang `
  --add Microsoft.VisualStudio.Component.VC.Llvm.ClangToolset `
  --add Microsoft.VisualStudio.Component.VC.CMake.Project `
  --add Microsoft.VisualStudio.Component.Windows11SDK.26100 `
  --includeRecommended --passive --norestart
```

(Adjust the install path/edition; `vswhere -latest -property installationPath`
prints it.)

## 2.2 Verify what the scripts will look for

```powershell
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vs
Test-Path "$vs\VC\Auxiliary\Build\vcvars64.bat"
Test-Path "$vs\VC\Tools\Llvm\x64\bin\clang-cl.exe"
Test-Path "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
Test-Path "$vs\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe"
```

All `Test-Path` must print `True` and `fxc.exe` must be listed. `fxc` is looked up
in the SDK versions 10.0.26100.0 and 10.0.22621.0 (or via the VS environment
the script sets up), so install one of those two SDK versions.

## 2.3 A Windows app needs a `WindowsManifest.json`

Not an environment step, but the first thing that fails for a new project: the
Windows build refuses a project without `WindowsManifest.json` beside its
`CMakeLists.txt` (the Windows counterpart of `AndroidManifest.xml`; see
`samples\demo\WindowsManifest.json`). `tools\windows\make-manifests.py` generates
them in bulk (needs Python, see below).

## 2.4 First build (you run this)

```powershell
.\build.ps1 -Platform windows samples\demo -Run
```

Expected: `Visual Studio ...`, `compiler clang`, then `out\demo-win64\demo.exe`
(plus `pdfium.dll` for apps that read PDFs); `-Run`
starts it. The full compiler log is written to
`build\win64-demo\build-windows.log`; the script prints the error lines and that
path when a build fails. `-Compiler msvc` is the fallback if clang-cl chokes on
something. `-Clean` wipes the app's build directory.

The exe is unsigned by default; `tools\windows\build-windows.ps1 ... -SignCert
x.pfx -SignPassword ...` signs it with `signtool` (it will trigger SmartScreen
otherwise on other machines - "More info > Run anyway").

### Windows checklist

- [ ] PowerShell can run scripts
- [ ] Visual Studio (Community is fine) with *Desktop development with C++*
- [ ] Components: MSVC x64, Windows SDK 10.0.22621 or .26100, C++ CMake tools, **C++ Clang tools**
- [ ] The five checks in 2.2 all pass

---------------------------------------------------------------------------

## Things that download by themselves

Nothing to install by hand, but the first configure needs internet, and a
firewall/proxy that blocks GitHub will make it fail:

- **PDFium** binaries (bblanchon/pdfium-binaries, pinned tag + SHA-256) - only
  for apps that ask for `PDFIUM`; into `dil\third_party\pdfium\`.
- **Tesseract** and **Leptonica** sources and the models (pinned + SHA-256) -
  only for apps with `OCR`, built once; into `dil\third_party\tesseract\`.
- **FFmpeg** and **dav1d** sources (pinned + SHA-256) - only for apps with
  `VIDEO`, built once (several minutes) into `dil\third_party\ffmpeg\`. On
  Windows that build runs in MSYS2 (`C:\msys64`): see Optional extras.
- **Firebase Messaging**'s artifacts - only for Android apps with `PUSH`; into
  `dil\third_party\fcm\`.
They are git-ignored and cached; after the first fetch the build works offline.

The **SQLite** amalgamation is not downloaded: it is committed in
`dil\third_party\sqlite\` (like opus and shine), and only apps that use `dil::sql`
compile it.

## Optional extras (not needed for a plain build)

- **Python 3** (`winget install --id Python.Python.3.12 -e`): only for helper
  scripts under `tools\` (`make-manifests.py`, `compare-shots.py`, some review
  tools). `build.ps1` itself does not use it.
- **bundletool**, for `build.ps1 -Aab` (the App Bundle Play takes): download
  `bundletool-all-<version>.jar` (about 32 MB) from
  https://github.com/google/bundletool/releases and set `BUNDLETOOL_JAR` to its
  path; it runs on the same JDK (1.1), which also provides `jarsigner`. To sign
  for release instead of with `keys\debug.keystore`, set `DIL_KEYSTORE`,
  `DIL_KEY_ALIAS`, `DIL_STORE_PASS` and `DIL_KEY_PASS`. `-Armv7` adds an
  armeabi-v7a lane and needs nothing more than the NDK already installed.
- **The preview / test suites** (`tools\preview.ps1`, `tests\dil-test.ps1`,
  `tools\windows\windows-suite.ps1`) need the same Visual Studio setup as Part 2
  and, for device tests, `adb` from Part 1.
- **Zed editor integration** is described in `zed\`.
- **MSYS2**, only for apps with `VIDEO` (FFmpeg is built in it once): MSYS2 at
  `C:\msys64`, with UCRT64's `gcc`, `meson`, `ninja`, `nasm`, `pkgconf`, and `make`
  and `diffutils`. `install-deps-windows.ps1 -Video` installs them; on Linux and the
  Mac, `install-deps-linux.sh --video` / `install-deps-macos.sh --video` install
  that platform's list.

## Troubleshooting quick table

| Message | Cause / fix |
|---|---|
| `Android SDK not found. Set ANDROID_SDK_ROOT.` | SDK is not at `%LOCALAPPDATA%\Android\Sdk`; set the variable |
| `missing tool: ...\aapt2.exe` / `...\ninja.exe` / `llvm-strip.exe` | component absent: install `build-tools`, `cmake;3.22.1`, `ndk` |
| `ime bridge  off: no JDK found (set JAVA_HOME)` | no `javac` found; install the JDK (1.1) |
| `no signing key: ...\keys\debug.keystore is missing` | put your debug keystore there, or make one with the `keytool` command the message gives |
| `keytool not found` | only with `DIL_MAKE_DEBUG_KEY=1` and no `keys\debug.keystore`; set `JAVA_HOME` |
| `DIL: could not work out a host generator for building dilc` | Visual Studio not installed / not found by `vswhere` |
| `Visual Studio is not installed (vswhere.exe not found)` | install VS (2.1) |
| `clang-cl.exe not found in ...` | tick *C++ Clang tools for Windows*, or use `-Compiler msvc` |
| `fxc.exe ... was not found` | install a Windows 10/11 SDK (10.0.22621 or .26100) |
| `... cannot be built for Windows: it has no WindowsManifest.json` | add one (2.3) |
| `adb install` refused on Xiaomi | enable *Install via USB* (1.4) |
| `running scripts is disabled on this system` | set the execution policy (0) |

---

# Part 3 - macOS (a Mac as the build machine: `.app` builds, and APKs)

A Mac builds DIL's Mac apps natively (universal: Apple Silicon and Intel in one file), and is also a
development host for Android. `tools/macos/bootstrap.sh` checks all of the below and prints the missing lines.

## 3.1 The Mac target

1. Xcode from the App Store, or only its command-line tools: `xcode-select --install`. Open Xcode once, or run
   `sudo xcodebuild -license accept`, so the license is accepted.
2. Homebrew (https://brew.sh), then `brew install cmake ninja`.
3. That is all an app build needs. Optional, for the development checks only:
   - `xcodebuild -downloadComponent MetalToolchain` (about 700 MB): `xcrun metal`, which
     `tools/macos/msl-cases.sh` validates dilc's MSL with. Apps never need it.
   - `brew install spirv-tools`: `spirv-val`, for `tools/linux/spirv-cases.sh`.
   - `pip3 install --user pillow`: a few dtest suites draw their test images with it.

```
./build.sh --tools                       # dilc
./build.sh --platform macos samples/blank        # out/blank-macos/Blank.app, out/blank-macos.zip
open out/blank-macos/Blank.app
```

Signing for distribution: an Apple Developer ID Application certificate in the login keychain, and a notarytool
profile (`xcrun notarytool store-credentials myprofile`), then `--sign "Developer ID Application: ..." --notarize
myprofile`. Without them builds are signed ad hoc, which runs on the machine that built them and, after right-click >
Open, on others.

## 3.2 Android from a Mac

1. A JDK 17: `brew install openjdk@17`. `build.sh` finds it there; for `sdkmanager` by hand, `export JAVA_HOME="$(brew --prefix)/opt/openjdk@17/libexec/openjdk.jdk/Contents/Home"`.
2. The SDK: `brew install --cask android-commandlinetools`, then
   `sdkmanager --sdk_root=$HOME/Library/Android/sdk "platforms;android-35" "build-tools;35.0.0" "ndk;27.3.13750724" "platform-tools"`
   and accept the licenses it shows (`sdkmanager --licenses`). `build.sh` looks in `$ANDROID_HOME`, then
   `~/Library/Android/sdk`.
3. `./build.sh samples/demo` -> `out/demo.apk`; `./deploy.sh samples/demo` installs it over `adb`.

### macOS checklist

- [ ] `tools/macos/bootstrap.sh` reports nothing missing (`--no-android` if you build no APKs)
- [ ] `./build.sh --platform macos samples/blank` ends with `-> out/blank-macos.zip`, and `lipo -archs` on its executable says `x86_64 arm64`
- [ ] `tests/dil-test.sh` runs (the Mac's skips are in `tools/macos/dtest-skips.txt`)

---

# Part 4 - iOS and iPadOS (a Mac as the build machine: simulator and device builds)

A Mac builds DIL's iPhone and iPad apps (`build.sh --platform ios`): `.app`s for the simulator, and signed `.ipa`s for
a device. `tools/ios/bootstrap.sh` checks all of the below and prints the missing lines.

## 4.1 The simulator

1. **Xcode** (the full app, from the App Store: the command-line tools alone have no iOS SDK) with the iOS platform and an iOS
   Simulator runtime (Xcode > Settings > Components, or `xcodebuild -downloadPlatform iOS`). Open Xcode once so the licence is
   accepted.
2. `brew install cmake ninja`. (`tools/macos/bootstrap.sh`'s Part 3 checks the same.)
3. A simulator device: Xcode makes several; `xcrun simctl list devices available` shows them.

```
./build.sh --platform ios --run samples/blank            # iPhone 17 Pro: boot, install, launch, stream the log
./build.sh --platform ios --sim "iPad Pro 11-inch (M5)" --run samples/notes
tools/ios/sim-shots.sh blank notes               # screenshots, both orientations, an iPhone and an iPad
```

A Mac without a GPU (a virtual machine) has no Metal device, in the simulator either: the simulator draws through OpenGL ES 3, which
is what the host falls back to (the log says `renderer: OpenGL ES 3`). On an Apple Silicon Mac (or an Intel one with a GPU) the same
build runs on Metal. The simulator's slices are x86_64 and arm64; only the one this Mac runs is run.

## 4.2 A device

A device build needs three things the simulator does not:

1. **An Apple Development certificate** in the login keychain: Xcode > Settings > Accounts, add the Apple ID, Manage
   Certificates > + > Apple Development. The free Personal Team is enough (profiles last 7 days, no push, no TestFlight); the paid
   program lifts that. `security find-identity -p codesigning -v` lists it.
2. **A development provisioning profile** for the app's bundle id (or a wildcard): the easiest way to get one is to build a
   throwaway app once in Xcode with the same team and take the `.mobileprovision` from
   `~/Library/MobileDevice/Provisioning Profiles/` (`security cms -D -i <file>` shows what it covers). The bundle id in
   `IosManifest.json` must be one it covers.
3. **The device**, with Developer Mode on (Settings > Privacy & Security), trusted, and reaching the Mac:
   `xcrun devicectl list devices` sees it. **A Mac that is a VMware guest** cannot see a USB device unless VMware passes it
   through (VM > Removable Devices); once the device has been paired over USB, Wi-Fi debugging (Xcode > Window > Devices and Simulators >
   Connect via network) lets the guest reach it with no cable.

```
./build.sh --platform ios --sdk device --sign "Apple Development: You (TEAMID)" --profile ~/Dev.mobileprovision samples/blank
./build.sh --platform ios --sdk device --sign "..." --profile ... --install --device "My iPhone" samples/blank
```

`out/blank.ipa` is `Payload/Blank.app` zipped; `xcrun devicectl device install app --device <name> out/blank-ios-device/Blank.app`
installs it by hand.

### iOS checklist

- [ ] `tools/ios/bootstrap.sh` reports nothing missing for the simulator (the device lines are optional)
- [ ] `./build.sh --platform ios samples/blank` ends with `-> .../out/blank-ios-sim/Blank.app`, and `lipo -archs` on its executable says `x86_64 arm64`
- [ ] `./build.sh --platform ios --run samples/blank` shows "Hello from DIL" in the iPhone simulator
- [ ] `tests/dil-test.sh --platform ios-sim` runs (the simulator's skips are in `tools/ios/dtest-skips.txt`)
- [ ] (a device) `./build.sh --platform ios --sdk device --sign ... --profile ... --install --device ... samples/blank` launches on it
