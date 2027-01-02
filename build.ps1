<#
.SYNOPSIS
    Builds a DIL app's APK without Gradle.

.DESCRIPTION
    cmake/ninja -> llvm-strip -> aapt2 link -> inject lib/<abi>/libmain.so
    -> zipalign -> apksigner.

    -Aab also writes out\<app>.aab, the Android App Bundle Play takes: the same
    build linked again with aapt2 --proto-format, laid out as bundletool's base
    module, built by bundletool (BUNDLETOOL_JAR) and jar-signed; and
    out\<app>-native-debug-symbols.zip, the unstripped libraries Play symbolises
    crashes with. -Armv7 adds an armeabi-v7a lane to the APK and the bundle (a
    second NDK build, build\armeabi-v7a-<app>\); an app that always ships more
    than arm64-v8a lists its ABIs in its AndroidManifest.json instead
    ("abis": ["arm64-v8a", "armeabi-v7a"]), which -Abi replaces. The key is keys\debug.keystore (kept out of the
    repository: the build says what to put there when it is missing)
    unless DIL_KEYSTORE (with DIL_KEY_ALIAS, DIL_STORE_PASS, DIL_KEY_PASS) names
    a release one -- for the APK and the bundle alike.

    An app is a directory with its own CMakeLists.txt, its own
    AndroidManifest.xml and its .dil files; -Project (or the first argument)
    is its folder, relative to the current folder or full -- nothing is looked
    up by name, and there is no default. Each app builds in build\<abi>-<app>\ and comes out as
    out\<app>.apk, so several install side by side; the package and the label
    are the app's manifest's business, not this script's.

    A project with more than one variant from one CMakeLists.txt (two
    packages, e.g. a controller and a standalone build) names each variant's
    manifest AndroidManifest.<variant>.xml and, optionally, a res.<variant>\
    for its own icon; -Variant <name> picks one, builds in
    build\<abi>-<app>-<variant>\, comes out as out\<app>-<variant>.apk, and is
    passed to CMake as -DDIL_APP_VARIANT=<variant> for the project's own
    CMakeLists.txt to branch on. Omit -Variant for a single-variant app
    (AndroidManifest.xml, unchanged from before this existed).

    A variant with no AndroidManifest.<variant>.xml of its own builds from
    AndroidManifest.xml, its package suffixed ".<variant>" and a literal
    label " (<variant>)", so the variants still install side by side; the
    desktop manifests fall back the same way (dil/cmake/dil_variants.cmake).
    A project that lists its variants in its CMakeLists.txt --
    set(DIL_APP_VARIANTS ${DIL_STYLES}), say, one per DIL style -- builds
    them all with -Variant all, and gets a table of what came out.

.EXAMPLE
    .\build.ps1 samples\demo
    .\build.ps1 samples\blank -Install
    .\build.ps1 -Project D:\work\my-dil-app -Install
    .\build.ps1 samples\customstyleguide -Variant material -Install
    .\build.ps1 samples\controlsgallery -Variant all
    .\build.ps1 samples\controlsgallery -Variant all -Platform windows
    .\build.ps1 samples\demo -Abi armeabi-v7a -Install
    .\build.ps1 samples\links -Aab
    .\build.ps1 samples\links -Aab -Armv7
    .\build.ps1 samples\demo -Install -Serial emulator-5554
    .\build.ps1 samples\calculator -Debug -Install
    .\build.ps1 samples\calculator -Debug -Platform windows
    .\build.ps1 ..\myapp -Platform windows -LocalDil
    .\build.ps1 ..\myapp -DilRoot D:\work\dil-next      # another DIL checkout builds it

    -DilRoot names the DIL checkout that builds the app; without it, DIL_ROOT, a dil-root.txt at
    or above the app, else this checkout. A checkout other than this one builds with its own
    build.ps1 (BUILD.md, "Which DIL builds an app").

    -LocalDil builds against this working tree's dil/ instead of the version
    the app's Manifest.json names (CMake's -DDIL_LOCAL=ON, the same as
    DIL_LOCAL=1 in the environment): for trying a DIL change in a real app
    before it has a version. Without it each configure passes
    -DDIL_LOCAL=OFF, so the build dir goes back to the manifest's version.

    -Debug (PowerShell's common parameter, read here as the build mode) makes a
    debuggable build: -O0 -g, dilc --debug-lines and the
    .dilmap files, android:debuggable="true", the wait-for-debugger hook. It
    builds in build\<abi>-<app>-debug\ and comes out as out\<app>-debug.apk,
    so it never overwrites the release APK. The APK carries stripped libraries;
    the unstripped ones (what LLDB reads) go to out\<app>-debug-symbols\<abi>\,
    with the .dilmap files in out\<app>-debug-symbols\dilmap\.
#>
[CmdletBinding()]
param(
    [ValidateSet('arm64-v8a', 'armeabi-v7a', 'x86_64')]
    [string] $Abi = 'arm64-v8a',

    [int]    $MinSdk = 24,

    # DIL's runtime and generated code use std::string and std::vector, so
    # libc++ has to be linked. 'c++_static' pulls only what is referenced into
    # libmain.so; 'c++_shared' would add a ~1.8 MB libc++_shared.so to the APK.
    # 'none' still works if you drop dil_add_ui() from CMakeLists.txt.
    [ValidateSet('none', 'system', 'c++_static')]
    [string] $Stl = 'c++_static',

    [switch] $Clean,
    [switch] $Install,

    # The app: its folder, relative to the current folder or full (also the first
    # argument) -- a directory with a CMakeLists.txt that calls dil_app() (the old
    # name dil_android_app() still works), an AndroidManifest.xml and its .dil
    # files. Nothing is looked up by name; there is no default.
    [Parameter(Position = 0)]
    [string] $Project = '',

    # Which variant to build, for a project with more than one package from
    # one CMakeLists.txt. See the variant paragraph above. Empty (default)
    # means a single-variant app: no change from before -Variant existed.
    [string] $Variant = '',

    # Target device for -Install, as printed by `adb devices`. Defaults to
    # ANDROID_SERIAL, which adb honours anyway; an explicit -Serial wins.
    [string] $Serial = $env:ANDROID_SERIAL,

    # What to build the app for. 'windows' builds a native x64 exe folder
    # (out\<app>-win64) from the same project, with tools\windows\build-windows.ps1;
    # it needs the project's Manifest.json or WindowsManifest.json.
    [ValidateSet('android', 'windows')]
    [string] $Platform = 'android',

    # Windows only: the compiler. clang is clang-cl + lld-link from Visual Studio.
    [ValidateSet('clang', 'msvc')]
    [string] $Compiler = 'clang',

    # Windows only: start the exe when the build is done.
    [switch] $Run,

    # Where the APK / the Windows exe folder go; relative to the repo
    # root. Default: out\.
    [string] $OutDir = '',

    # Android: also an App Bundle (out\<app>.aab) and the native debug symbols
    # zip, for Play. Needs BUNDLETOOL_JAR and a JDK.
    [switch] $Aab,

    # Android: an armeabi-v7a lane beside the others (old 32-bit phones), in the
    # APK and in the bundle. (AndroidManifest.json's "abis" says it for an app.)
    [switch] $Armv7,

    # Android: the API level the app targets (targetSdkVersion) and compiles
    # against (aapt2 -I android-<n>). 0, the default, takes what the project's
    # dil_app(... TARGET_SDK n) says, else the newest platform installed -- so
    # pin it, here or there, for builds that must not change with the machine.
    [int] $TargetSdk = 0,

    # Windows only: sign the exe with signtool and this .pfx (passed through to
    # tools\windows\build-windows.ps1), and the .pfx's password.
    [string] $SignCert = '',
    [string] $SignPassword = '',

    # Build against this working tree's dil/, whatever DIL the app's
    # Manifest.json names (see -LocalDil above).
    [switch] $LocalDil,

    # Windows: link the OpenGL renderer too (--renderer gl); see build-windows.ps1.
    [switch] $OpenGL,

    # The DIL checkout that builds the app, when it is not this one: its own build.ps1 takes the
    # build over. Without it: DIL_ROOT, the app's dil-root.txt, else this checkout (BUILD.md,
    # "Which DIL builds an app").
    [string] $DilRoot = ''
)

# Which DIL checkout builds the app (BUILD.md, "Which DIL builds an app"): -DilRoot, DIL_ROOT, the
# app's dil-root.txt, else this one. Another checkout's own build.ps1 takes the build over, so its
# scripts and its dil\ go together.
. (Join-Path $PSScriptRoot 'tools\dil-root.ps1')
$dilRootFound = Resolve-DilRoot $DilRoot $Project $PSScriptRoot
if ($dilRootFound -ne (Get-DilFullPath $PSScriptRoot)) { exit (Invoke-DilAt $dilRootFound 'build.ps1' $PSBoundParameters) }


# -Variant all: every variant the project's CMakeLists.txt lists in
# DIL_APP_VARIANTS (tools\variants.ps1), one after another, each exactly as
# -Variant <name> would build it; then a table of what came out.
# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
function Get-DilAppName([string] $dir) {
    $cm = Join-Path $dir 'CMakeLists.txt'
    if (Test-Path -LiteralPath $cm) {
        $m = Select-String -LiteralPath $cm -Pattern '^\s*set\(\s*DIL_APP_NAME\s+"?([A-Za-z0-9_.-]+)"?\s*\)' | Select-Object -First 1
        if ($m) { return $m.Matches[0].Groups[1].Value }
    }
    return (Split-Path $dir -Leaf)
}

if ($Variant -eq 'all') {
    . (Join-Path $PSScriptRoot 'tools\variants.ps1')
    if (-not $Project) {
        throw 'name the app: -Project <folder> (or the first argument), relative to the current folder or full -- samples\demo, ..\myapp'
    }
    $allDir = (Resolve-Path -LiteralPath $Project -ErrorAction Stop).Path
    $allApp = Get-DilAppName $allDir
    $variants = Get-DilVariants $allDir $PSScriptRoot
    Write-Host "variants    $($variants -join ', ')"
    Write-Host ''
    $allOut = if ($OutDir) { [IO.Path]::GetFullPath((Join-Path $PSScriptRoot $OutDir)) } else { Join-Path $PSScriptRoot 'out' }
    $results = @()
    foreach ($v in $variants) {
        Write-Host "=== $allApp -Variant $v ==="
        $one = @{} + $PSBoundParameters
        $one['Variant'] = $v
        $ok = $true
        $why = ''
        try {
            $global:LASTEXITCODE = 0
            & $PSCommandPath @one
            if ($LASTEXITCODE) { $ok = $false; $why = "exit $LASTEXITCODE" }
        } catch {
            $ok = $false
            $why = "$_"
        }
        $dbgSfx = if ($PSBoundParameters['Debug']) { '-debug' } else { '' }
        $made = if ($Platform -eq 'windows') { Join-Path $allOut "$allApp-$v-win64$dbgSfx" } else { Join-Path $allOut "$allApp-$v$dbgSfx.apk" }
        $results += [pscustomobject]@{ Variant = $v; Result = $(if ($ok) { 'ok' } else { "FAILED $why" }); Output = $(if ($ok) { $made } else { '' }) }
        Write-Host ''
    }
    $results | Format-Table -AutoSize | Out-String -Width 400 | Write-Host
    if (@($results | Where-Object { $_.Result -ne 'ok' }).Count) { exit 1 }
    exit 0
}

# -Debug is CmdletBinding's common parameter; here it is the build mode (see
# above), and Write-Debug's prompts are not wanted.
$DebugBuild = $PSBoundParameters.ContainsKey('Debug') -and [bool]$PSBoundParameters['Debug']
$DebugPreference = 'SilentlyContinue'

# Options of the other platform's do nothing here: said, rather than left to be wondered about.
$notHere = if ($Platform -eq 'windows') { 'Abi', 'MinSdk', 'Stl', 'Install', 'Serial', 'Aab', 'Armv7', 'TargetSdk' }
           else { 'Compiler', 'Run', 'SignCert', 'SignPassword', 'OpenGL' }
foreach ($n in $notHere) {
    if ($PSBoundParameters.ContainsKey($n) -and "$($PSBoundParameters[$n])" -notin '', 'False') {
        Write-Warning "-$n does nothing for -Platform $Platform"
    }
}

if ($Platform -eq 'windows') {
    & (Join-Path $PSScriptRoot 'tools\windows\build-windows.ps1') -Project $Project `
        -Variant $Variant -Compiler $Compiler -Clean:$Clean -Run:$Run -OutDir $OutDir -Debug:$DebugBuild `
        -SignCert $SignCert -SignPassword $SignPassword -LocalDil:$LocalDil -OpenGL:$OpenGL
    exit $LASTEXITCODE
}

$ErrorActionPreference = 'Stop'
$root = $PSScriptRoot

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
$env:DIL_ROOT = $root
$env:DIL_ROOT_SET_BY_SCRIPT = $root   # (so a later run does not take it for the user's choice)
$modeSuffix = if ($DebugBuild) { '-debug' } else { '' }
$buildType  = 'MinSizeRel'
$debugArgs  = @("-DDIL_DEBUG=$(if ($DebugBuild) { 'ON' } else { 'OFF' })",
                # Always said, so it does not stay in the cache from an earlier
                # -LocalDil build (DIL_LOCAL=1 in the environment still wins).
                "-DDIL_LOCAL=$(if ($LocalDil) { 'ON' } else { 'OFF' })")
if ($LocalDil) { Write-Host 'dil         this working tree (-LocalDil)' }

# ---------------------------------------------------------------------------
# Locate the SDK / NDK / build-tools
# ---------------------------------------------------------------------------
$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
if (-not (Test-Path $sdk)) { throw 'Android SDK not found. Set ANDROID_SDK_ROOT, or run .\install-deps-windows.ps1 to install it.' }

function Get-Newest([string] $dir) {
    # A stray directory (a temp folder, a partial download) must not kill the
    # [version] cast; a one-part name ("27") gets a ".0" so the cast takes it.
    $best = Get-ChildItem $dir -Directory -ErrorAction SilentlyContinue | ForEach-Object {
        $v = $_.Name -replace '[^0-9.].*$', ''
        if ($v -and $v -notmatch '\.') { $v = "$v.0" }
        $parsed = $null
        if ($v -and [version]::TryParse($v, [ref]$parsed)) {
            [pscustomobject]@{ Version = $parsed; Path = $_.FullName }
        }
    } | Sort-Object Version | Select-Object -Last 1
    if (-not $best) { throw "nothing installed under $dir`: run .\install-deps-windows.ps1, which installs what is missing" }
    $best.Path
}

# keytool is not on PATH on a typical Windows dev box: the Oracle javapath shim
# exposes java.exe only. Look in the usual JDK locations, including the JBR that
# Android Studio bundles.
function Resolve-Keytool {
    $cmd = Get-Command keytool -ErrorAction SilentlyContinue
    if ($cmd) { return $cmd.Source }

    $candidates = @()
    if ($env:JAVA_HOME)  { $candidates += Join-Path $env:JAVA_HOME  'bin\keytool.exe' }
    if ($env:STUDIO_JDK) { $candidates += Join-Path $env:STUDIO_JDK 'bin\keytool.exe' }
    $candidates += @(
        (Join-Path $env:LOCALAPPDATA 'Programs\Android Studio\jbr\bin\keytool.exe'),
        'C:\Program Files\Android\Android Studio\jbr\bin\keytool.exe',
        'C:\Program Files\Android\Android Studio\jre\bin\keytool.exe'
    )
    foreach ($c in $candidates) {
        if ($c -and (Test-Path $c)) { return $c }
    }

    # Any JDK install root, newest last.
    $globs = @(
        'C:\Program Files\Java\*\bin\keytool.exe',
        'C:\Program Files\Eclipse Adoptium\*\bin\keytool.exe',
        'C:\Program Files\Microsoft\jdk*\bin\keytool.exe',
        'C:\Program Files\Amazon Corretto\*\bin\keytool.exe'
    )
    $hit = Get-ChildItem $globs -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1
    if ($hit) { return $hit.FullName }

    throw @'
keytool not found. It ships with any JDK; the java.exe on your PATH is the
Oracle shim, which does not include it. Either set JAVA_HOME to a JDK, or
supply your own keystore at keys\debug.keystore (storepass/keypass "android",
alias "androiddebugkey").
'@
}

# The NDK: ANDROID_NDK_HOME (or ANDROID_NDK_ROOT), else the newest in the SDK, as build.sh has it.
$ndk = if ($env:ANDROID_NDK_HOME) { $env:ANDROID_NDK_HOME } else { $env:ANDROID_NDK_ROOT }
if ($ndk -and -not (Test-Path (Join-Path $ndk 'build\cmake\android.toolchain.cmake'))) {
    Write-Warning "ANDROID_NDK_HOME is $ndk, which is not an NDK: using the newest one in the SDK"
    $ndk = $null
}
if (-not $ndk) { $ndk = Get-Newest (Join-Path $sdk 'ndk') }
$buildTools = Get-Newest (Join-Path $sdk 'build-tools')
$cmakeBin   = Join-Path (Get-Newest (Join-Path $sdk 'cmake')) 'bin'

# Highest installed numbered platform jar, for aapt2 -I. A preview platform
# ("android-Baklava") is named, not numbered, and is skipped.
$sdkPlatform = Get-ChildItem (Join-Path $sdk 'platforms') -Directory -ErrorAction SilentlyContinue |
    Where-Object { $_.Name -match '^android-[0-9]+$' } |
    Sort-Object { [int]($_.Name -replace 'android-', '') } |
    Select-Object -Last 1 -ExpandProperty FullName
if (-not $sdkPlatform) { throw "no numbered android-<n> platform under $sdk\platforms: run .\install-deps-windows.ps1, which installs one" }
$androidJar = Join-Path $sdkPlatform 'android.jar'
# -TargetSdk, kept before $targetSdk is assigned: PowerShell's names ignore case,
# so the parameter and the variable below are one and the same.
$targetSdkAsked = $TargetSdk
$targetSdk  = [int](Split-Path $sdkPlatform -Leaf).Replace('android-', '')
$newestSdk  = $targetSdk

# A pinned target (-TargetSdk here, or the project's dil_app(... TARGET_SDK n),
# read once CMake has configured): aapt2 links against that platform's jar when
# it is installed, else against the newest one, which is newer and so still
# knows every attribute the pinned level does. Older than minSdk is refused.
function Set-TargetSdk([int] $level, [string] $from) {
    if ($level -lt $MinSdk) { throw "$from asks for target SDK $level, below minSdk $MinSdk" }
    if ($level -gt $newestSdk) {
        throw "$from asks for target SDK $level; the newest platform installed is android-$newestSdk (sdkmanager `"platforms;android-$level`")"
    }
    $script:targetSdk = $level
    $pinned = Join-Path $sdk "platforms\android-$level\android.jar"
    $script:androidJar = if (Test-Path $pinned) { $pinned } else { Join-Path $sdkPlatform 'android.jar' }
}
if ($targetSdkAsked -gt 0) { Set-TargetSdk $targetSdkAsked '-TargetSdk' }

$cmake     = Join-Path $cmakeBin   'cmake.exe'
$ninja     = Join-Path $cmakeBin   'ninja.exe'
$aapt2     = Join-Path $buildTools 'aapt2.exe'
$zipalign  = Join-Path $buildTools 'zipalign.exe'
$apksigner = Join-Path $buildTools 'apksigner.bat'
$strip     = Join-Path $ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-strip.exe'
$d8        = Join-Path $buildTools 'd8.bat'

# javac, for DIL's input method bridge (dil/support/android): JAVA_HOME's, or a JDK
# where one usually is. Without one the app still builds, and DIL's editors hear
# raw key events instead of an input method.
$javac = $null
$javacCandidates = @()
if ($env:JAVA_HOME) { $javacCandidates += Join-Path $env:JAVA_HOME 'bin\javac.exe' }
$javacCandidates += @(
    (Join-Path $env:LOCALAPPDATA 'Programs\Android Studio\jbr\bin\javac.exe'),
    'C:\Program Files\Android\Android Studio\jbr\bin\javac.exe')
$javacCandidates += @(Get-ChildItem -ErrorAction SilentlyContinue -Path @(
    'C:\Program Files\Java\*\bin\javac.exe', 'C:\Program Files\Java\*\*\bin\javac.exe',
    'C:\Program Files\Eclipse Adoptium\*\bin\javac.exe', 'C:\Program Files\Microsoft\jdk*\bin\javac.exe') |
    ForEach-Object { $_.FullName })
foreach ($c in $javacCandidates) { if ($c -and (Test-Path $c)) { $javac = $c; break } }
$imeArgs = @()
if ($javac -and (Test-Path $d8)) {
    $imeArgs = @("-DDIL_JAVAC=$javac", "-DDIL_D8=$d8", "-DDIL_ANDROID_JAR=$androidJar")
}

foreach ($t in @($cmake, $ninja, $aapt2, $zipalign, $apksigner, $strip, $androidJar)) {
    if (-not (Test-Path $t)) { throw "missing tool: $t (.\install-deps-windows.ps1 installs what is missing)" }
}

Write-Host "SDK         $sdk"
Write-Host "NDK         $(Split-Path $ndk -Leaf)"
Write-Host "build-tools $(Split-Path $buildTools -Leaf)"
Write-Host "platform    android-$targetSdk   minSdk $MinSdk   stl $Stl"
Write-Host "ime bridge  $(if ($imeArgs) { "javac $javac" } else { 'off: no JDK found (set JAVA_HOME)' })"
Write-Host ''

# ---------------------------------------------------------------------------
# 0. The signing key, before anything is compiled
# ---------------------------------------------------------------------------
# keys\ is not in the repository (.gitignore): each machine has its own copy. A build that
# made a new key whenever the file was missing would sign with a different key than the one
# the apps on your phone were installed with, and Android refuses such an update. So a
# missing key stops the build here, with what to put where. DIL_KEYSTORE (a release key) and
# DIL_MAKE_DEBUG_KEY=1 (make a new debug key, as a clean CI machine wants) both pass.
if (-not $env:DIL_KEYSTORE -and -not (Test-Path (Join-Path $root 'keys\debug.keystore')) -and $env:DIL_MAKE_DEBUG_KEY -ne '1') {
    $keysDir = Join-Path $root 'keys'
    throw @"
no signing key: $keysDir\debug.keystore is missing.

Android builds sign the APK with a keystore that is kept out of the repository. Put this
file in place:

    $keysDir\debug.keystore
        a Java keystore (JKS or PKCS12) holding one key:
        alias "androiddebugkey", store password "android", key password "android"

Use the copy you already sign with if you have one (apps installed with another key cannot
be updated by this build). To make a new one:

    keytool -genkeypair -keystore "$keysDir\debug.keystore" -storepass android -keypass android -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 -dname "CN=Android Debug,O=Android,C=US"

or set DIL_MAKE_DEBUG_KEY=1 and the build makes it. To sign with a release key instead, set
DIL_KEYSTORE, DIL_KEY_ALIAS, DIL_STORE_PASS (and DIL_KEY_PASS): see BUILD.md, "Signing".
"@
}
if ($env:DIL_KEYSTORE) {
    if (-not (Test-Path $env:DIL_KEYSTORE)) { throw "DIL_KEYSTORE names no file: $env:DIL_KEYSTORE" }
    if (-not $env:DIL_KEY_ALIAS -or -not $env:DIL_STORE_PASS) {
        throw 'DIL_KEYSTORE needs DIL_KEY_ALIAS and DIL_STORE_PASS (and DIL_KEY_PASS when it differs)'
    }
}

# What -Aab and -Install need, before anything is compiled too.
if ($Aab) {
    $bundletool = $env:BUNDLETOOL_JAR
    if (-not $bundletool -or -not (Test-Path $bundletool)) {
        throw @'
-Aab needs bundletool: download bundletool-all-<version>.jar from
https://github.com/google/bundletool/releases and set BUNDLETOOL_JAR to its path.
'@
    }
    $java = if ($javac) { Join-Path (Split-Path $javac) 'java.exe' } else { $null }
    $jarsigner = if ($javac) { Join-Path (Split-Path $javac) 'jarsigner.exe' } else { $null }
    if (-not $java -or -not (Test-Path $java) -or -not (Test-Path $jarsigner)) {
        throw '-Aab needs a JDK (java and jarsigner): set JAVA_HOME'
    }
}
if ($Install) {
    $adb = Join-Path $sdk 'platform-tools\adb.exe'
    if (-not (Test-Path $adb)) { throw "adb not found: $adb (.\install-deps-windows.ps1 installs it)" }
    # Without a serial, adb fails with a terse message when several devices are
    # attached. Name them instead.
    if (-not $Serial) {
        $attached = @(& $adb devices | Select-Object -Skip 1 |
                      Where-Object { $_ -match '\sdevice\s*$' })
        if ($attached.Count -eq 0) {
            throw 'no device or emulator attached'
        }
        if ($attached.Count -gt 1) {
            Write-Host 'more than one device attached:' -ForegroundColor Yellow
            $attached | ForEach-Object { Write-Host "  $_" }
            throw 'pass -Serial <serial> to pick one'
        }
    }
}

# ---------------------------------------------------------------------------
# 1. Compile
# ---------------------------------------------------------------------------
if (-not $Project) {
    throw 'name the app: -Project <folder> (or the first argument), relative to the current folder or full -- samples\demo, ..\myapp'
}

$projectDir  = (Resolve-Path -LiteralPath $Project -ErrorAction SilentlyContinue).Path
if (-not $projectDir) { throw "no app project at $Project" }
# A variant with no AndroidManifest.<variant>.xml of its own builds from the
# plain one, its package and label suffixed with the variant below
# (dil/cmake/dil_variants.cmake has the rule for every platform).
$manifestLeaf = if ($Variant) { "AndroidManifest.$Variant.xml" } else { 'AndroidManifest.xml' }
$variantFallback = $false
if ($Variant -and -not (Test-Path (Join-Path $projectDir $manifestLeaf))) {
    $manifestLeaf = 'AndroidManifest.xml'
    $variantFallback = $true
}
foreach ($needed in @('CMakeLists.txt', $manifestLeaf)) {
    if (-not (Test-Path (Join-Path $projectDir $needed))) {
        throw "$Project is not a DIL app project: it has no $needed"
    }
}

# The app's name is its directory's; the package and the label are its
# manifest's. aapt2 reads the manifest itself -- these are for naming the build
# directory and the APK, and for `adb install` and `am start` afterwards. A
# variant appends its name to both, so build\<abi>-<app>-<variant>\ and
# out\<app>-<variant>.apk sit beside the other variants of the same project.
$app      = Get-DilAppName $projectDir
$appFull  = if ($Variant) { "$app-$Variant" } else { $app }
$manifest = Join-Path $projectDir $manifestLeaf
$mx       = [xml](Get-Content $manifest -Raw -Encoding UTF8)
$andns    = 'http://schemas.android.com/apk/res/android'
$package  = $mx.manifest.GetAttribute('package')
$label    = $mx.manifest.application.GetAttribute('label', $andns)
if (-not $package) { throw "$manifest declares no package" }
# AndroidManifest[.<variant>].json, Android's optional platform manifest: its
# keys over Manifest.json's (the central manifest every platform reads first;
# dil/cmake/dil_manifest.cmake, which checks the file's keys), and "abis", the
# ABIs this app ships.
$centralName = ''
$manifestAbis = @()
$centralPath = Join-Path $projectDir 'Manifest.json'
if (Test-Path -LiteralPath $centralPath) {
    $central = Get-Content -LiteralPath $centralPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($central.name) { $centralName = [string]$central.name }
}
$androidLeaf = if ($Variant) { "AndroidManifest.$Variant.json" } else { 'AndroidManifest.json' }
if ($Variant -and -not (Test-Path -LiteralPath (Join-Path $projectDir $androidLeaf))) { $androidLeaf = 'AndroidManifest.json' }
$androidPath = Join-Path $projectDir $androidLeaf
if (Test-Path -LiteralPath $androidPath) {
    $own = Get-Content -LiteralPath $androidPath -Raw -Encoding UTF8 | ConvertFrom-Json
    if ($own -isnot [System.Management.Automation.PSCustomObject]) { throw "${androidLeaf}: not a JSON object" }
    if ($own.PSObject.Properties['name'] -and $own.name) { $centralName = [string]$own.name }
    if ($own.PSObject.Properties['abis']) {
        $known = 'arm64-v8a', 'armeabi-v7a', 'x86_64'
        $manifestAbis = @($own.abis)
        $bad = @($manifestAbis | Where-Object { $_ -isnot [string] -or $_ -cnotin $known })
        if ($own.abis -isnot [array] -or $manifestAbis.Count -lt 1 -or $bad.Count -gt 0 -or
            @($manifestAbis | Select-Object -Unique).Count -ne $manifestAbis.Count) {
            throw "${androidLeaf}: abis is a list of one or more of $($known -join ', '), each once; the first is the main lane"
        }
    }
}
# The label: the manifest's android:label, else the name those two give,
# written into the copy aapt2 links -- else the app's folder name.
$labelFromCentral = $false
if (-not $label -and $centralName) {
    $label = $centralName
    # aapt2 takes a value starting with @ or ? as a resource reference: a name is text.
    $text = if ($label -match '^[@?]') { '\' + $label } else { $label }
    $mx.manifest.application.SetAttribute('label', $andns, $text)
    $labelFromCentral = $true
}
# The lanes: -Abi's, else the manifest's "abis", else arm64-v8a; -Armv7 adds
# armeabi-v7a to any of them. The first is the main lane: the build directory,
# the assets and the dex are its.
$abis = @($Abi)
if ($manifestAbis.Count -gt 0) {
    if ($PSBoundParameters.ContainsKey('Abi')) {
        Write-Host "note: -Abi $Abi replaces ${androidLeaf}'s abis ($($manifestAbis -join ' '))"
    } else {
        $abis = $manifestAbis
        $Abi = $abis[0]
    }
}
if ($Armv7 -and $abis -notcontains 'armeabi-v7a') { $abis += 'armeabi-v7a' }
Write-Host "abi         $($abis -join ' ')"
if (-not $label)   { $label = $appFull }
# The fallback: aapt2 renames the package (--rename-manifest-package keeps the
# manifest's relative class names pointing at the original one), and a literal
# label -- not an @string -- gets " (<variant>)".
$renameArgs = @()
if ($variantFallback) {
    $segment = $Variant -replace '[^A-Za-z0-9_]', '_'
    if ($segment -match '^[0-9]') { $segment = "v$segment" }
    $package = "$package.$segment"
    $renameArgs = @('--rename-manifest-package', $package)
    if (-not $label.StartsWith('@')) {
        $label = "$label ($Variant)"
        $mx.manifest.application.SetAttribute('label', $andns, $label)
    }
}

$build   = Join-Path $root "build\$Abi-$appFull$modeSuffix"
$apkName = "$appFull$modeSuffix.apk"
$out     = if ($OutDir) { [IO.Path]::GetFullPath((Join-Path $root $OutDir)) } else { Join-Path $root 'out' }

Write-Host "app        $appFull   $package   `"$label`""
if ($DebugBuild) { Write-Host "mode        debug (-O0 -g, debuggable, dilc --debug-lines)" }
Write-Host "project     $projectDir"
if ($Variant) { Write-Host "variant     $Variant" }
Write-Host ''
if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }
Clear-MovedDilBuild $build $projectDir
New-Item -ItemType Directory -Force -Path $out | Out-Null
if ($variantFallback -or $labelFromCentral) {
    # The plain manifest with the variant's label and/or Manifest.json's name,
    # for aapt2 and the merge.
    New-Item -ItemType Directory -Force -Path (Join-Path $build 'gen') | Out-Null
    $manifest = Join-Path $build 'gen\AndroidManifest.variant.xml'
    $mx.Save($manifest)
}

& $cmake -S $projectDir -B $build -G Ninja `
    "-DCMAKE_MAKE_PROGRAM=$ninja" `
    "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" `
    "-DANDROID_ABI=$Abi" `
    "-DANDROID_PLATFORM=android-$MinSdk" `
    "-DANDROID_STL=$Stl" `
    "-DDIL_APP_VARIANT=$Variant" `
    "-DCMAKE_BUILD_TYPE=$buildType" `
    @debugArgs `
    @imeArgs
if ($LASTEXITCODE) { throw 'cmake configure failed' }

& $cmake --build $build
if ($LASTEXITCODE) { throw 'build failed' }

# ---------------------------------------------------------------------------
# 2. Strip a copy (build\<abi>-<app>\libmain.so stays symbolised for ndk-stack)
# ---------------------------------------------------------------------------
$soIn  = Join-Path $build 'libmain.so'
$soOut = Join-Path $build 'libmain.stripped.so'
& $strip --strip-all -o $soOut $soIn
if ($LASTEXITCODE) { throw 'strip failed' }

# The native lanes: the main one, and every other ABI beside it -- the same
# project built again by the NDK in build\<abi>-<app>\. Only libmain.so and
# the lane's own SHARED_LIBS come from another lane; the manifest, the dex and
# the assets are the first's.
$lanes = @(@{ Abi = $Abi; Build = $build; So = $soOut; Unstripped = $soIn })
foreach ($laneAbi in ($abis | Select-Object -Skip 1)) {
    $laneBuild = Join-Path $root "build\$laneAbi-$appFull$modeSuffix"
    if ($Clean -and (Test-Path $laneBuild)) { Remove-Item $laneBuild -Recurse -Force }
    Clear-MovedDilBuild $laneBuild $projectDir
    Write-Host "lane        $laneAbi -> $laneBuild"
    & $cmake -S $projectDir -B $laneBuild -G Ninja `
        "-DCMAKE_MAKE_PROGRAM=$ninja" `
        "-DCMAKE_TOOLCHAIN_FILE=$ndk/build/cmake/android.toolchain.cmake" `
        "-DANDROID_ABI=$laneAbi" `
        "-DANDROID_PLATFORM=android-$MinSdk" `
        "-DANDROID_STL=$Stl" `
        "-DDIL_APP_VARIANT=$Variant" `
        "-DCMAKE_BUILD_TYPE=$buildType" `
        @debugArgs `
        @imeArgs
    if ($LASTEXITCODE) { throw "cmake configure failed ($laneAbi)" }
    & $cmake --build $laneBuild
    if ($LASTEXITCODE) { throw "build failed ($laneAbi)" }
    $laneIn  = Join-Path $laneBuild 'libmain.so'
    $laneOut = Join-Path $laneBuild 'libmain.stripped.so'
    & $strip --strip-all -o $laneOut $laneIn
    if ($LASTEXITCODE) { throw "strip failed ($laneAbi)" }
    $lanes += @{ Abi = $laneAbi; Build = $laneBuild; So = $laneOut; Unstripped = $laneIn }
}

# ---------------------------------------------------------------------------
# 3. Resources + manifest -> base APK
# ---------------------------------------------------------------------------
$apkRaw     = Join-Path $out 'raw.apk'
$apkAligned = Join-Path $out 'aligned.apk'
$apk        = Join-Path $out $apkName
Remove-Item $apkRaw, $apkAligned, $apk -ErrorAction SilentlyContinue

# An app's own res/ (the launcher icon, mipmap-*/ic_launcher.png; anything
# else aapt2 compiles), if it has one -- compiled to a flat archive first,
# since aapt2 link takes compiled resources, not source ones. Optional: a
# manifest with no android:icon and no res/ links exactly as it always did. A
# variant with its own icon names a res.<variant>\ of its own; falls back to
# the shared res\ when it has none.
$resDir = if ($Variant -and (Test-Path (Join-Path $projectDir "res.$Variant"))) {
    Join-Path $projectDir "res.$Variant"
} else {
    Join-Path $projectDir 'res'
}
$aapt2ResArgs = @()
if (Test-Path $resDir) {
    $compiledRes = Join-Path $build 'compiled-res.zip'
    & $aapt2 compile --dir $resDir -o $compiledRes
    if ($LASTEXITCODE) { throw 'aapt2 compile (resources) failed' }
    $aapt2ResArgs = @('-R', $compiledRes)
    Write-Host "resources   $resDir"
}

# The app's own manifest, used as it is: the package and the label are written
# there, not patched in here. The version is the exception: dil_android_app()
# (VERSION_NAME / VERSION_CODE, or project(VERSION)) writes gen\dil_version.txt,
# "<name>TAB<code>", and it wins over any versionName/versionCode in the manifest.
# dil_app(... TARGET_SDK n) writes gen\dil_target_sdk.txt; -TargetSdk wins over it.
$targetSdkFile = Join-Path $build 'gen\dil_target_sdk.txt'
if ($targetSdkAsked -le 0 -and (Test-Path $targetSdkFile)) {
    Set-TargetSdk ([int]((Get-Content $targetSdkFile -Raw).Trim())) 'dil_app(TARGET_SDK)'
}
Write-Host "targetSdk   $targetSdk$(if ($targetSdk -ne $newestSdk) { "   (pinned; newest installed android-$newestSdk)" })   jar $androidJar"

$versionArgs = @()
$expectVersionName = $null; $expectVersionCode = $null
$versionFile = Join-Path $build 'gen\dil_version.txt'
if (Test-Path $versionFile) {
    $vp = ((Get-Content $versionFile -Raw).Trim()) -split "`t", 2
    if ($vp.Count -eq 2) {
        $expectVersionName = $vp[0]; $expectVersionCode = $vp[1]
        $versionArgs = @('--version-name', $expectVersionName, '--version-code', $expectVersionCode)
        Write-Host "version     $expectVersionName ($expectVersionCode)"
    }
}
# The APK's own dex (dil_android_app()'s FILE_PROVIDER, RESULT_ACTIVITY,
# NOTIFICATIONS, BACKGROUND_WORK, DOWNLOADS, PUSH): gen\dil_app_dex\classes*.dex,
# packed in step 4. Absent when no flag asked for Java in the APK, or no JDK
# was found at configure time (a warning was already printed then).
$appDexDir = Join-Path $build 'gen\dil_app_dex'
$appDex = @()
if (Test-Path $appDexDir) {
    $appDex = @(Get-ChildItem $appDexDir -Filter 'classes*.dex' |
        Sort-Object { if ($_.BaseName -eq 'classes') { 1 } else { [int]($_.BaseName -replace 'classes', '') } })
}

# What the flags need in the manifest -- services,
# receivers, permissions, and with PUSH Firebase's own AARs' entries -- listed
# by dil_android_app() in gen\dil_manifest_additions.txt, one fragment file per
# line, and merged here into a copy of the app's manifest. The app's own
# manifest stays the app's: nothing is written back to it.
function Merge-DilManifest([string] $Base, [string[]] $Fragments, [string] $Package, [bool] $HasCode, [string] $Out) {
    $toolsNs = 'http://schemas.android.com/tools'
    $doc = New-Object System.Xml.XmlDocument
    $doc.PreserveWhitespace = $false
    $doc.Load($Base)
    $man = $doc.DocumentElement
    $app = $man.SelectSingleNode('application')
    if (-not $app) { throw "$Base has no <application>" }

    function Key($e) { "$($e.LocalName)|$($e.GetAttribute('name', $andns))" }
    # key -> the element already there. An element that comes again (Firebase's
    # ComponentDiscoveryService, declared by every AAR with a registrar of its
    # own) has its children merged into the first, as Gradle's merger does.
    $have = @{}
    foreach ($e in @($man.ChildNodes) + @($app.ChildNodes)) {
        if ($e.NodeType -eq 'Element') { $have[(Key $e)] = $e }
    }

    function Merge-Children($from, $into) {
        $there = @{}
        foreach ($c in @($into.ChildNodes)) { if ($c.NodeType -eq 'Element') { $there[(Key $c)] = $c } }
        foreach ($c in @($from.ChildNodes)) {
            if ($c.NodeType -ne 'Element') { continue }
            $k = Key $c
            # An intent-filter has no name: compare it whole.
            if ($c.LocalName -eq 'intent-filter') { $k = 'intent-filter|' + $c.InnerXml }
            if ($there.ContainsKey($k)) { continue }
            $n = $doc.ImportNode($c, $true)
            Clean $n
            [void]$into.AppendChild($n)
            $there[$k] = $n
        }
    }

    function Clean($e) {
        # tools: attributes are Gradle's merge instructions; ${applicationId}
        # is the package.
        foreach ($a in @($e.Attributes)) {
            if ($a.NamespaceURI -eq $toolsNs -or $a.Name -eq 'xmlns:tools') { [void]$e.Attributes.Remove($a); continue }
            if ($a.Value -like '*${applicationId}*') { $a.Value = $a.Value.Replace('${applicationId}', $Package) }
        }
        foreach ($c in @($e.ChildNodes)) { if ($c.NodeType -eq 'Element') { Clean $c } }
    }

    function Add-All($from, $to) {
        foreach ($e in @($from)) {
            if ($e.NodeType -ne 'Element') { continue }
            if ($e.GetAttribute('node', $toolsNs) -eq 'remove') { continue }
            # DilFcmInit initialises Firebase from google-services.json;
            # Firebase's own provider would look for resources the Gradle
            # plugin makes and a DIL build does not.
            if ($e.GetAttribute('name', $andns) -eq 'com.google.firebase.provider.FirebaseInitProvider') { continue }
            $k = Key $e
            if ($have.ContainsKey($k)) { Merge-Children $e $have[$k]; continue }
            $n = $doc.ImportNode($e, $true)
            Clean $n
            [void]$to.AppendChild($n)
            $have[$k] = $n
        }
    }

    foreach ($f in $Fragments) {
        if (-not $f.Trim()) { continue }
        $fd = New-Object System.Xml.XmlDocument
        $fd.Load($f)
        $root = $fd.DocumentElement
        if ($root.LocalName -eq 'dil-manifest-additions') {
            $m = $root.SelectSingleNode('manifest'); if ($m) { Add-All $m.ChildNodes $man }
            $a = $root.SelectSingleNode('application'); if ($a) { Add-All $a.ChildNodes $app }
        } elseif ($root.LocalName -eq 'manifest') {
            # An AAR's own manifest.
            Add-All (@($root.ChildNodes) | Where-Object { $_.LocalName -notin @('application', 'uses-sdk') }) $man
            $a = $root.SelectSingleNode('application'); if ($a) { Add-All $a.ChildNodes $app }
        } else {
            throw "$f`: not a manifest fragment"
        }
    }
    # <application> must come after the permissions it uses, as aapt2 wants.
    [void]$man.RemoveChild($app)
    [void]$man.AppendChild($app)
    if ($HasCode) { [void]$app.SetAttribute('hasCode', $andns, 'true') }
    $doc.Save($Out)
}

$linkManifest = $manifest
# A debug build is debuggable (run-as, and lldb-server running as the app's
# user, need it): a copy of the manifest with android:debuggable="true".
if ($DebugBuild) {
    $dbgDoc = New-Object System.Xml.XmlDocument
    $dbgDoc.Load($manifest)
    $dbgApp = $dbgDoc.DocumentElement.SelectSingleNode('application')
    [void]$dbgApp.SetAttribute('debuggable', $andns, 'true')
    New-Item -ItemType Directory -Force -Path (Join-Path $build 'gen') | Out-Null
    $manifest = Join-Path $build 'gen\AndroidManifest.debug.xml'
    $dbgDoc.Save($manifest)
    $linkManifest = $manifest
}
$additionsList = Join-Path $build 'gen\dil_manifest_additions.txt'
if (Test-Path $additionsList) {
    $linkManifest = Join-Path $build 'gen\AndroidManifest.merged.xml'
    Merge-DilManifest -Base $manifest -Fragments (Get-Content $additionsList -Encoding UTF8) -Package $package `
        -HasCode ($appDex.Count -gt 0) -Out $linkManifest
    Write-Host "manifest    merged with $(@(Get-Content $additionsList | Where-Object { $_.Trim() }).Count) fragment(s) -> $linkManifest"
} elseif ($appDex.Count -gt 0 -and $mx.manifest.application.GetAttribute('hasCode', $andns) -eq 'false') {
    Write-Warning "$manifestLeaf says hasCode=`"false`" but the APK has a classes.dex"
}

# Library resources (PUSH: Firebase's AARs), "<package>TAB<res dir>" per line
# in gen\dil_aar_res.txt: compiled, linked as overlays under the app's, and
# their R classes generated, for step 4 to dex -- library code reads its own
# strings and integers through R, which Gradle would have generated.
$aarRes = @()
$aarResList = Join-Path $build 'gen\dil_aar_res.txt'
if (Test-Path $aarResList) { $aarRes = @(Get-Content $aarResList -Encoding UTF8 | Where-Object { $_.Trim() }) }
$libResArgs = @()
$rJavaDir = Join-Path $build 'gen\r-java'
if ($aarRes.Count) {
    $libCompiled = Join-Path $build 'compiled-lib-res'
    New-Item -ItemType Directory -Force -Path $libCompiled | Out-Null
    $pkgs = @()
    $i = 0
    foreach ($line in $aarRes) {
        $p = $line -split "`t", 2
        $flat = Join-Path $libCompiled ("lib{0:D3}.zip" -f $i); $i++
        & $aapt2 compile --dir $p[1] -o $flat
        if ($LASTEXITCODE) { throw "aapt2 compile failed for $($p[1])" }
        $libResArgs += @('-R', $flat)
        $pkgs += $p[0]
    }
    if (Test-Path $rJavaDir) { Remove-Item $rJavaDir -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $rJavaDir | Out-Null
    $libResArgs += @('--auto-add-overlay', '--java', $rJavaDir, '--extra-packages', (($pkgs | Select-Object -Unique) -join ':'))
    Write-Host "resources   $($aarRes.Count) librar$(if ($aarRes.Count -eq 1) { 'y' } else { 'ies' }) (AAR)"
}

& $aapt2 link -o $apkRaw -I $androidJar `
    --manifest $linkManifest `
    --min-sdk-version $MinSdk --target-sdk-version $targetSdk `
    @versionArgs `
    @renameArgs `
    @libResArgs `
    @aapt2ResArgs
if ($LASTEXITCODE) { throw 'aapt2 link failed' }

# The R classes the link wrote, dexed as one more classes<N>.dex after the app's.
if ($aarRes.Count) {
    if (-not $javac) { throw 'PUSH needs a JDK for the libraries'' R classes (set JAVA_HOME)' }
    $rClasses = Join-Path $build 'r-classes'
    $rDex = Join-Path $build 'r-dex'
    foreach ($d in @($rClasses, $rDex)) {
        if (Test-Path $d) { Remove-Item $d -Recurse -Force }
        New-Item -ItemType Directory -Force -Path $d | Out-Null
    }
    $rSources = @(Get-ChildItem $rJavaDir -Recurse -Filter 'R.java' | ForEach-Object { $_.FullName })
    & $javac -source 8 -target 8 -Xlint:-options -nowarn -encoding UTF-8 -d $rClasses @rSources
    if ($LASTEXITCODE) { throw 'javac (R classes) failed' }
    $rClassFiles = @(Get-ChildItem $rClasses -Recurse -Filter '*.class' | ForEach-Object { $_.FullName })
    # (UTF-8 without a byte order mark, which d8 reads: a path may have an accent)
    [IO.File]::WriteAllLines((Join-Path $build 'r-d8-args.txt'), [string[]](
        @('--release', '--min-api', "$MinSdk", '--lib', $androidJar, '--output', $rDex) + $rClassFiles))
    & $d8 "@$(Join-Path $build 'r-d8-args.txt')"
    if ($LASTEXITCODE) { throw 'd8 (R classes) failed' }
    $appDex += @(Get-ChildItem $rDex -Filter 'classes*.dex')
}

# ---------------------------------------------------------------------------
# 4. Inject the native library at lib/<abi>/libmain.so
#    (Deflated: extractNativeLibs=true in the manifest, so the smallest APK
#     wins over uncompressed-and-page-aligned.)
# ---------------------------------------------------------------------------
#
#    The same pass packs the pictures. dilc writes one <name>.dil.assets beside
#    each generated source, listing "<the path the .dil asked for>TAB<the file on
#    this machine>"; each goes in at assets/<path>, which is exactly what
#    AAssetManager_open() is handed at run time. A picture dilc embedded is
#    packed too: it costs a few KB and it means the same source works whether it
#    was written as a literal or built from data.
Add-Type -AssemblyName System.IO.Compression.FileSystem

$assets = @{}
foreach ($list in (Get-ChildItem -Path (Join-Path $build 'gen') -Filter '*.dil.assets' -ErrorAction SilentlyContinue)) {
    foreach ($line in (Get-Content $list.FullName -Encoding UTF8)) {
        if (-not $line.Trim()) { continue }
        $parts = $line -split "`t", 2
        if ($parts.Count -ne 2) { continue }
        $path, $file = $parts[0], $parts[1]
        if (-not (Test-Path $file)) { throw "$($list.Name): there is no file at $file" }
        if ($assets.ContainsKey($path) -and $assets[$path] -ne $file) {
            throw "two .dil files both want assets/$path`: $($assets[$path]) and $file"
        }
        $assets[$path] = $file
    }
}

# Extra prebuilt shared libraries (PDFium, or anything else dil_android_app()'s
# SHARED_LIBS named), written as one manifest -- "<name in the APK>\t<file on
# this machine>" -- by dil_android_app() in dil/CMakeLists.txt.
function Read-SharedLibs([string] $laneBuild) {
    $libs = @{}
    $list = Join-Path $laneBuild 'gen\dil_shared_libs.txt'
    if (Test-Path $list) {
        foreach ($line in (Get-Content $list -Encoding UTF8)) {
            if (-not $line.Trim()) { continue }
            $parts = $line -split "`t", 2
            if ($parts.Count -ne 2) { continue }
            $name, $file = $parts[0], $parts[1]
            if (-not (Test-Path $file)) { throw "dil_shared_libs.txt: there is no library at $file" }
            $libs[$name] = $file
        }
    }
    return $libs
}
foreach ($lane in $lanes) { $lane.SharedLibs = Read-SharedLibs $lane.Build }
$sharedLibs = $lanes[0].SharedLibs

# The APK's dex ($appDex, found in step 3): classes the system instantiates
# from the manifest before any native code runs -- a ContentProvider, a
# JobService, a receiver -- so they cannot be the embedded-in-libmain.so trick
# the input method bridge uses. Packed as classes.dex, classes2.dex, ... in
# the order step 3 put them in.

$apkZip = [System.IO.Compression.ZipFile]::Open($apkRaw, 'Update')
try {
    foreach ($lane in $lanes) {
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $apkZip, $lane.So, "lib/$($lane.Abi)/libmain.so",
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        foreach ($name in ($lane.SharedLibs.Keys | Sort-Object)) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $apkZip, $lane.SharedLibs[$name], "lib/$($lane.Abi)/$name",
                [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
        }
    }

    foreach ($path in ($assets.Keys | Sort-Object)) {
        # A font is stored, not deflated: DIL reads a bundled font straight out
        # of the mapped APK (dil::map_asset), which only a stored entry allows
        # without inflating a copy first. zipalign below aligns it.
        $level = [System.IO.Compression.CompressionLevel]::Optimal
        if ($path -match '\.(ttf|otf|ttc)$') {
            $level = [System.IO.Compression.CompressionLevel]::NoCompression
        }
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $apkZip, $assets[$path], "assets/$path", $level) | Out-Null
    }

    for ($i = 0; $i -lt $appDex.Count; ++$i) {
        $entry = if ($i -eq 0) { 'classes.dex' } else { "classes$($i + 1).dex" }
        [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
            $apkZip, $appDex[$i].FullName, $entry,
            [System.IO.Compression.CompressionLevel]::Optimal) | Out-Null
    }
} finally { $apkZip.Dispose() }

if ($assets.Count) {
    Write-Host ("packed {0} asset(s) into assets/" -f $assets.Count)
}
if ($sharedLibs.Count) {
    Write-Host ("packed {0} shared librar{1} into lib/{2}/: {3}" -f `
        $sharedLibs.Count, $(if ($sharedLibs.Count -eq 1) { 'y' } else { 'ies' }), $Abi, `
        (($sharedLibs.Keys | Sort-Object) -join ', '))
}
if ($appDex.Count) {
    Write-Host ("packed {0} dex file(s): {1:N0} bytes" -f $appDex.Count, (($appDex | Measure-Object Length -Sum).Sum))
}

# ---------------------------------------------------------------------------
# 5. Align, then sign (apksigner preserves alignment, so this order matters)
# ---------------------------------------------------------------------------
& $zipalign -f 4 $apkRaw $apkAligned
if ($LASTEXITCODE) { throw 'zipalign failed' }

$ks = Join-Path $root 'keys\debug.keystore'
$ksAlias = 'androiddebugkey'; $ksPass = 'android'; $keyPass = 'android'
if ($env:DIL_KEYSTORE) {
    # A release key: DIL_KEYSTORE, DIL_KEY_ALIAS, DIL_STORE_PASS, DIL_KEY_PASS.
    $ks = $env:DIL_KEYSTORE
    if (-not (Test-Path $ks)) { throw "DIL_KEYSTORE names no file: $ks" }
    if (-not $env:DIL_KEY_ALIAS -or -not $env:DIL_STORE_PASS) {
        throw 'DIL_KEYSTORE needs DIL_KEY_ALIAS and DIL_STORE_PASS (and DIL_KEY_PASS when it differs)'
    }
    $ksAlias = $env:DIL_KEY_ALIAS; $ksPass = $env:DIL_STORE_PASS
    $keyPass = if ($env:DIL_KEY_PASS) { $env:DIL_KEY_PASS } else { $ksPass }
}
if (-not (Test-Path $ks)) {
    # only with DIL_MAKE_DEBUG_KEY=1: step 0 stopped the build otherwise
    $keytool = Resolve-Keytool
    Write-Host "generating keys\debug.keystore using $keytool"
    New-Item -ItemType Directory -Force (Split-Path $ks) | Out-Null
    & $keytool -genkeypair -keystore $ks -storepass android -keypass android `
        -alias androiddebugkey -keyalg RSA -keysize 2048 -validity 10000 `
        -dname 'CN=Android Debug,O=Android,C=US'
    if ($LASTEXITCODE) { throw 'keytool failed' }
}

# The passwords reach apksigner and jarsigner through this process's
# environment (env:NAME, -storepass:env NAME), never on a command line, where a
# CI log that echoes commands -- or anyone listing processes -- would see them.
$env:DIL_SIGN_KS_PASS_  = $ksPass
$env:DIL_SIGN_KEY_PASS_ = $keyPass

# v1 (JAR) signing off: it would add META-INF entries, and minSdk 24 verifies v2.
& $apksigner sign --ks $ks --ks-key-alias $ksAlias --ks-pass env:DIL_SIGN_KS_PASS_ --key-pass env:DIL_SIGN_KEY_PASS_ `
    --min-sdk-version $MinSdk `
    --v1-signing-enabled false --v2-signing-enabled true --v3-signing-enabled false `
    --out $apk $apkAligned
if ($LASTEXITCODE) { throw 'apksigner failed' }
Remove-Item $apkRaw, $apkAligned -ErrorAction SilentlyContinue

# ---------------------------------------------------------------------------
# Report
# ---------------------------------------------------------------------------
Write-Host ''
Write-Host ('{0,-28} {1,10:N0} bytes' -f 'libmain.so (unstripped)', (Get-Item $soIn).Length)
Write-Host ('{0,-28} {1,10:N0} bytes' -f 'libmain.so (stripped)',   (Get-Item $soOut).Length)
foreach ($lane in ($lanes | Select-Object -Skip 1)) {
    Write-Host ('{0,-28} {1,10:N0} bytes' -f "libmain.so ($($lane.Abi))", (Get-Item $lane.So).Length)
}
Write-Host ('{0,-28} {1,10:N0} bytes' -f 'APK',                     (Get-Item $apk).Length)
Write-Host ''
Write-Host "-> $apk"

# A debug build's symbols: the unstripped libraries LLDB reads (the APK carries
# stripped ones; LLDB pairs them by build id), and the .dilmap sidecars.
if ($DebugBuild) {
    $symDir = Join-Path $out "$appFull-debug-symbols"
    if (Test-Path $symDir) { Remove-Item $symDir -Recurse -Force }
    foreach ($lane in $lanes) {
        $d = Join-Path $symDir $lane.Abi
        New-Item -ItemType Directory -Force -Path $d | Out-Null
        Copy-Item $lane.Unstripped (Join-Path $d 'libmain.so')
    }
    $maps = @(Get-ChildItem -Path (Join-Path $build 'gen') -Filter '*.dilmap' -ErrorAction SilentlyContinue)
    if ($maps.Count) {
        $mapDir = Join-Path $symDir 'dilmap'
        New-Item -ItemType Directory -Force -Path $mapDir | Out-Null
        foreach ($m in $maps) { Copy-Item $m.FullName $mapDir }
    }
    # What DILdbg needs to attach: the package, and where the sources are.
    @{ package = $package; project = $projectDir; abi = $Abi; apk = $apk } |
        ConvertTo-Json | Set-Content -Path (Join-Path $symDir 'debug-target.json') -Encoding UTF8
    Write-Host "-> $symDir"
}

# ---------------------------------------------------------------------------
# 6. -Aab: the App Bundle, and the native debug symbols
# ---------------------------------------------------------------------------
#
#    The base module bundletool wants is the APK's content in other places: the
#    manifest and the resource table as protobuf (aapt2 link --proto-format) at
#    manifest/AndroidManifest.xml and resources.pb, res/ as it is, dex/ for the
#    classes, lib/<abi>/ and assets/ as in the APK. BundleConfig.json keeps what
#    the APK does: native libraries compressed (extractNativeLibs), fonts stored.
if ($Aab) {   # (bundletool and the JDK: found before the build, step 0)
    $aabWork = Join-Path $build 'aab'
    if (Test-Path $aabWork) { Remove-Item $aabWork -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $aabWork | Out-Null
    $protoApk = Join-Path $aabWork 'proto.apk'
    & $aapt2 link --proto-format -o $protoApk -I $androidJar `
        --manifest $linkManifest `
        --min-sdk-version $MinSdk --target-sdk-version $targetSdk `
        @versionArgs `
        @renameArgs `
        @libResArgs `
        @aapt2ResArgs
    if ($LASTEXITCODE) { throw 'aapt2 link --proto-format failed' }

    $baseZip = Join-Path $aabWork 'base.zip'
    $src = [System.IO.Compression.ZipFile]::OpenRead($protoApk)
    $dst = [System.IO.Compression.ZipFile]::Open($baseZip, 'Create')
    try {
        foreach ($e in $src.Entries) {
            $name = if ($e.FullName -eq 'AndroidManifest.xml') { 'manifest/AndroidManifest.xml' } else { $e.FullName }
            $n = $dst.CreateEntry($name, [System.IO.Compression.CompressionLevel]::Optimal)
            $in = $e.Open(); $outS = $n.Open()
            try { $in.CopyTo($outS) } finally { $in.Dispose(); $outS.Dispose() }
        }
        foreach ($lane in $lanes) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $dst, $lane.So, "lib/$($lane.Abi)/libmain.so") | Out-Null
            foreach ($name in ($lane.SharedLibs.Keys | Sort-Object)) {
                [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                    $dst, $lane.SharedLibs[$name], "lib/$($lane.Abi)/$name") | Out-Null
            }
        }
        foreach ($path in ($assets.Keys | Sort-Object)) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($dst, $assets[$path], "assets/$path") | Out-Null
        }
        for ($i = 0; $i -lt $appDex.Count; ++$i) {
            $entry = if ($i -eq 0) { 'dex/classes.dex' } else { "dex/classes$($i + 1).dex" }
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile($dst, $appDex[$i].FullName, $entry) | Out-Null
        }
    } finally { $src.Dispose(); $dst.Dispose() }

    # Native libraries kept compressed (extractNativeLibs, as the APK), fonts stored; ABI splits only.
    $bundleConfig = [IO.Path]::Combine($root, "tools", "android", "BundleConfig.json")
    $aabFile = Join-Path $out "$appFull.aab"
    & $java -jar $bundletool build-bundle "--modules=$baseZip" "--output=$aabFile" "--config=$bundleConfig" --overwrite
    if ($LASTEXITCODE) { throw 'bundletool build-bundle failed' }
    & $jarsigner -keystore $ks -storepass:env DIL_SIGN_KS_PASS_ -keypass:env DIL_SIGN_KEY_PASS_ `
        -sigalg SHA256withRSA -digestalg SHA-256 $aabFile $ksAlias | Out-Null
    if ($LASTEXITCODE) { throw 'jarsigner failed' }

    # The unstripped libraries, <abi>/<name>.so, as Play's "native debug symbols" upload takes them.
    $symbols = Join-Path $out "$appFull-native-debug-symbols.zip"
    if (Test-Path $symbols) { Remove-Item $symbols -Force }
    $sz = [System.IO.Compression.ZipFile]::Open($symbols, 'Create')
    try {
        foreach ($lane in $lanes) {
            [System.IO.Compression.ZipFileExtensions]::CreateEntryFromFile(
                $sz, $lane.Unstripped, "$($lane.Abi)/libmain.so") | Out-Null
        }
    } finally { $sz.Dispose() }

    Write-Host ('{0,-28} {1,10:N0} bytes' -f 'AAB', (Get-Item $aabFile).Length)
    Write-Host ('{0,-28} {1,10:N0} bytes' -f 'native debug symbols', (Get-Item $symbols).Length)
    Write-Host "-> $aabFile"
}

if ($Install) {   # (adb and the device: found before the build, step 0)
    $target = if ($Serial) { @('-s', $Serial) } else { @() }

    Write-Host ''
    Write-Host "installing to $(if ($Serial) { $Serial } else { 'the attached device' })"
    & $adb @target install -r $apk
    if ($LASTEXITCODE) { throw 'adb install failed' }

    # The installed package must report the version this build was given.
    if ($expectVersionName) {
        $dump = (& $adb @target shell dumpsys package $package) -join "`n"
        $gotName = if ($dump -match 'versionName=(\S+)') { $Matches[1] } else { '' }
        $gotCode = if ($dump -match 'versionCode=(\d+)')  { $Matches[1] } else { '' }
        if ($gotName -ne $expectVersionName -or $gotCode -ne $expectVersionCode) {
            throw "installed $package reports versionName=$gotName versionCode=$gotCode, expected $expectVersionName ($expectVersionCode)"
        }
        Write-Host "verified    dumpsys package: versionName=$gotName versionCode=$gotCode"
    }

    # The activity to start is the manifest's launcher activity -- an alarm
    # clock names dil.DilActivity (dil_app ALARMS) rather than NativeActivity.
    $activity = 'android.app.NativeActivity'
    $acts = @($mx.manifest.application.activity)
    $launcher = $acts | Where-Object {
        $_.'intent-filter' | Where-Object { @($_.category) | Where-Object { $_.name -eq 'android.intent.category.LAUNCHER' } }
    } | Select-Object -First 1
    if ($launcher -and $launcher.name) { $activity = $launcher.name }
    elseif ($acts.Count -gt 0 -and $acts[0].name) { $activity = $acts[0].name }
    & $adb @target shell am start -n "$package/$activity"
    if ($LASTEXITCODE) { throw 'adb am start failed' }
}
