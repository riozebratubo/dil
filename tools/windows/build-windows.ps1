<#
.SYNOPSIS
    Builds a DIL app as a native Windows x64 application. This is what
    `build.ps1 -Platform windows` runs.

.DESCRIPTION
    An app is the same directory that builds its APK: CMakeLists.txt calling
    dil_app(), its .dil files, and WindowsManifest.json (the Windows counterpart
    of AndroidManifest.xml). The app builds in build\win64-<app>\ and comes out
    as a folder:

        out\<app>-win64\<id>.exe  (+ pdfium.dll when the app reads PDFs)

    A bundle (dil/cmake/dil_bundle.cmake) is a project of several programs --
    DIL apps as sub-builds, other CMake projects -- that comes out the same
    way: what its gen\dil_bundle.txt lists, copied into out\<app>-win64\.

    The compiler is clang-cl + lld-link from Visual Studio's LLVM (-Compiler
    clang, the default) or cl.exe (-Compiler msvc). CMake runs inside the Visual
    Studio environment, which supplies the Windows SDK. Both build in the same
    directory, so going from one compiler to the other builds the app from
    scratch (the script says when it does).

.EXAMPLE
    tools\windows\build-windows.ps1 samples\blank
    tools\windows\build-windows.ps1 samples\notes -Run
    tools\windows\build-windows.ps1 -Project samples\docpage -Compiler msvc
    tools\windows\build-windows.ps1 samples\calculator -Debug
    tools\windows\build-windows.ps1 ..\myapp -LocalDil

    -LocalDil builds against this working tree's dil/ instead of the version
    the app's Manifest.json names (-DDIL_LOCAL=ON). Without it the configure
    passes -DDIL_LOCAL=OFF, so the build dir goes back to that version
    (DIL_LOCAL=1 in the environment still wins).

    -Debug (PowerShell's common parameter, read here as the build mode) makes a
    debuggable build: -O0 with a PDB beside the exe, dilc's
    --debug-lines and the .dilmap files, in build\win64-<app>-debug\ and
    out\<app>-win64-debug\ so it never overwrites the release build.
#>
[CmdletBinding()]
param(
    # The app: its folder, relative to the current folder or full (also the first argument).
    [Parameter(Position = 0)]
    [string] $Project = '',
    [string] $Variant = '',
    [ValidateSet('clang', 'msvc')]
    [string] $Compiler = 'clang',
    [switch] $Clean,
    # Launch the exe when the build is done.
    [switch] $Run,
    # Sign the exe with signtool and this certificate (.pfx); Q11: unsigned by default.
    [string] $SignCert = '',
    [string] $SignPassword = '',
    # Where the exe folder goes (default: out\ at the repo root).
    [string] $OutDir = '',
    # Build against this working tree's dil/, not the Manifest.json's version.
    [switch] $LocalDil,
    # Link the OpenGL renderer too (--renderer gl, and the fallback when Direct3D 11
    # cannot start), as an app that says OPENGL_FALLBACK: for the GL / D3D11 comparisons.
    [switch] $OpenGL
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
. (Join-Path $root 'tools\dil-root.ps1')   # Clear-MovedDilBuild

# The tree these scripts are (a repo clone or an install): an app's CMakeLists.txt takes
# dil-use.cmake from it (apps outside this repository), so it builds against this tree's dil/.
$env:DIL_ROOT = $root
$env:DIL_ROOT_SET_BY_SCRIPT = $root   # (so a later run does not take it for the user's choice)
# -Debug is CmdletBinding's common parameter; here it is the build mode, and
# Write-Debug's prompts are not wanted.
$DebugBuild = $PSBoundParameters.ContainsKey('Debug') -and [bool]$PSBoundParameters['Debug']
$DebugPreference = 'SilentlyContinue'
$modeSuffix = if ($DebugBuild) { '-debug' } else { '' }

if (-not $Project) {
    throw 'name the app: -Project <folder> (or the first argument), relative to the current folder or full -- samples\demo, ..\myapp'
}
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

$projectDir = (Resolve-Path -LiteralPath $Project -ErrorAction SilentlyContinue).Path
if (-not $projectDir) { throw "no app project at $Project" }

if ($Variant -eq 'all') { throw '-Variant all is build.ps1''s: .\build.ps1 -Platform windows -Variant all' }
# A variant with no WindowsManifest.<variant>.json of its own builds from the
# plain one, its id and name suffixed (dil/cmake/dil_variants.cmake).
$manifestLeaf = if ($Variant -and (Test-Path (Join-Path $projectDir "WindowsManifest.$Variant.json"))) {
    "WindowsManifest.$Variant.json" } else { 'WindowsManifest.json' }
if (-not (Test-Path (Join-Path $projectDir 'CMakeLists.txt'))) {
    throw "$Project cannot be built for Windows: it has no CMakeLists.txt"
}
# The central Manifest.json, with the Windows one's keys over it, is what dil_app()
# reads (dil/cmake/dil_manifest.cmake): either one is enough.
if (-not (Test-Path (Join-Path $projectDir 'Manifest.json')) -and
    -not (Test-Path (Join-Path $projectDir $manifestLeaf))) {
    throw "$Project cannot be built for Windows: it has no Manifest.json or $manifestLeaf"
}

$app     = Get-DilAppName $projectDir
$appFull = if ($Variant) { "$app-$Variant" } else { $app }
$build   = Join-Path $root "build\win64-$appFull$modeSuffix"
$out     = if ($OutDir) { [IO.Path]::GetFullPath((Join-Path $root $OutDir)) } else { Join-Path $root 'out' }
$outDir  = Join-Path $out "$appFull-win64$modeSuffix"

# ---------------------------------------------------------------------------
# The Visual Studio environment and its tools
# ---------------------------------------------------------------------------
$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
if (-not (Test-Path $vswhere)) { throw 'Visual Studio is not installed (vswhere.exe not found): .\install-deps-windows.ps1 installs it' }
$vs = & $vswhere -latest -products * -property installationPath
if (-not $vs) { throw 'no Visual Studio installation found: .\install-deps-windows.ps1 installs it' }
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$cmake  = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$ninja  = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe'
$llvm   = Join-Path $vs 'VC\Tools\Llvm\x64\bin'
foreach ($t in @($vcvars, $cmake, $ninja)) { if (-not (Test-Path $t)) { throw "missing tool: $t (.\install-deps-windows.ps1 adds what is missing)" } }
if ($Compiler -eq 'clang' -and -not (Test-Path (Join-Path $llvm 'clang-cl.exe'))) {
    throw "clang-cl.exe not found in $llvm. Install Visual Studio's 'C++ Clang tools for Windows' (.\install-deps-windows.ps1 adds them), or pass -Compiler msvc."
}
# What -SignCert needs, before anything is compiled.
if ($SignCert) {
    if (-not (Test-Path -LiteralPath $SignCert)) { throw "-SignCert names no file: $SignCert" }
    $signtool = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\signtool.exe" -ErrorAction SilentlyContinue |
        Sort-Object FullName | Select-Object -Last 1
    if (-not $signtool) { throw 'signtool.exe not found: install a Windows SDK (.\install-deps-windows.ps1)' }
}
$toolchain = Join-Path $root "dil\cmake\$(if ($Compiler -eq 'clang') { 'windows-clang-cl' } else { 'windows-msvc' }).cmake"

Write-Host "Visual Studio  $vs"
Write-Host "compiler       $Compiler"
if ($DebugBuild) { Write-Host "mode           debug (-O0, PDB, dilc --debug-lines)" }
Write-Host "app            $appFull   ($projectDir)"
Write-Host ''

# CMake reads the toolchain file only the first time it configures a build
# directory: given another one later it says the variable was "not used" and
# goes on with the compiler it has -- so -Compiler msvc on a directory clang-cl
# configured built with clang-cl, and said nothing. A change of compiler starts
# the directory again. What it was configured for is asked of CMake's own
# record (CMAKE_CXX_COMPILER_ID: Clang, or MSVC); the cache's
# CMAKE_TOOLCHAIN_FILE is only whatever was passed last.
$record = Get-ChildItem (Join-Path $build 'CMakeFiles\*\CMakeCXXCompiler.cmake') -ErrorAction SilentlyContinue |
    Select-Object -First 1
if ($record -and -not $Clean) {
    $idLine = Select-String -Path $record.FullName -Pattern '^set\(CMAKE_CXX_COMPILER_ID "([^"]*)"' | Select-Object -First 1
    if ($idLine) {
        $had = if ($idLine.Matches[0].Groups[1].Value -eq 'MSVC') { 'msvc' } else { 'clang' }
        if ($had -ne $Compiler) {
            Write-Host "build\$(Split-Path $build -Leaf) was configured for $had; starting it again for $Compiler"
            Write-Host ''
            $Clean = $true
        }
    }
}

if ($Clean -and (Test-Path $build)) { Remove-Item $build -Recurse -Force }
Clear-MovedDilBuild $build $projectDir
New-Item -ItemType Directory -Force -Path $build, $out | Out-Null

# ---------------------------------------------------------------------------
# Configure and build, in the VS environment
# ---------------------------------------------------------------------------
$bat = Join-Path $build 'build-windows.bat'
$lines = @(
    '@echo off',
    "call `"$vcvars`" >nul 2>&1",
    'if errorlevel 1 exit /b 1',
    ("`"$cmake`" -S `"$projectDir`" -B `"$build`" -G Ninja -DCMAKE_MAKE_PROGRAM=`"$ninja`" " +
        "-DCMAKE_TOOLCHAIN_FILE=`"$toolchain`" -DDIL_PLATFORM=windows -DDIL_LLVM_BIN=`"$llvm`" " +
        "-DDIL_APP_VARIANT=`"$Variant`" -DCMAKE_BUILD_TYPE=MinSizeRel " +
        "-DDIL_DEBUG=$(if ($DebugBuild) { 'ON' } else { 'OFF' }) " +
        "-DDIL_LOCAL=$(if ($LocalDil) { 'ON' } else { 'OFF' }) " +
        "-DDIL_WINDOWS_OPENGL=$(if ($OpenGL) { 'ON' } else { 'OFF' })"),
    'if errorlevel 1 exit /b 2',
    "`"$cmake`" --build `"$build`"",
    'if errorlevel 1 exit /b 3'
)
# (in the console's code page, which cmd reads a .bat in: a path may have an accent)
$batEncoding = [Console]::OutputEncoding
if ($batEncoding.CodePage -eq 65001) { $batEncoding = New-Object Text.UTF8Encoding $false }   # no byte order mark
[IO.File]::WriteAllLines($bat, [string[]]$lines, $batEncoding)
# The whole log goes to a file (build-windows.log beside the .bat), so a
# failure can be read in full; the errors and the tail are shown here. On a
# console, Ninja's steps are a progress bar meanwhile; with the output going to
# another program there is none (Build All follows the log file itself).
$logFile = Join-Path $build 'build-windows.log'
if ([Console]::IsOutputRedirected) {
    & cmd.exe /c "`"$bat`" > `"$logFile`" 2>&1"
    $code = $LASTEXITCODE
} else {
    Write-Host "building ...   (log: $logFile)"
    $activity = "Building $appFull"
    Write-Progress -Activity $activity -Status 'configuring'
    $logWriter = New-Object IO.StreamWriter($logFile, $false, [Console]::OutputEncoding)
    $logWriter.AutoFlush = $true
    try {
        & cmd.exe /c "`"$bat`" 2>&1" | ForEach-Object {
            $logWriter.WriteLine("$_")
            if ("$_" -match '^\[(\d+)/(\d+)\]\s*(.*)$' -and [int]$Matches[2] -gt 0) {
                Write-Progress -Activity $activity -Status "[$($Matches[1])/$($Matches[2])] $($Matches[3])" `
                    -PercentComplete ([Math]::Min(100, 100 * [int]$Matches[1] / [int]$Matches[2]))
            }
        }
        $code = $LASTEXITCODE
    } finally {
        $logWriter.Dispose()
        Write-Progress -Activity $activity -Completed
    }
}
if ($code) {
    $log = Get-Content $logFile
    $errs = @($log | Select-String -Pattern 'error|FAILED|undefined|Error' | Select-Object -First 40 | ForEach-Object { $_.Line })
    if ($errs.Count) { $errs | ForEach-Object { Write-Host $_.Substring(0, [Math]::Min(300, $_.Length)) } }
    else { $log | Select-Object -Last 30 | ForEach-Object { Write-Host $_ } }
    Write-Host "(full log: $logFile)"
    if ($code -eq 2) { throw 'cmake configure failed' }
    throw 'build failed'
}

# ---------------------------------------------------------------------------
# A bundle (dil/cmake/dil_bundle.cmake): several programs as one app. Its
# gen\dil_bundle.txt ("name<TAB>file", the main exe first) is what goes into
# the folder; there is no exe of the project's own.
# ---------------------------------------------------------------------------
$cache = Join-Path $build 'CMakeCache.txt'
$isBundle = [bool](Select-String -Path $cache -Pattern '^DIL_WINDOWS_BUNDLE:INTERNAL=ON$' -Quiet)
if ($isBundle) {
    $bundleFile = Join-Path $build 'gen\dil_bundle.txt'
    if (-not (Test-Path $bundleFile)) { throw 'a bundle build wrote no gen\dil_bundle.txt' }
    $entries = @()
    foreach ($line in (Get-Content $bundleFile -Encoding UTF8)) {
        if (-not $line.Trim()) { continue }
        $p = $line -split "`t", 2
        if ($p.Count -ne 2) { throw "dil_bundle.txt: '$line' is not name<TAB>file" }
        if (-not (Test-Path -LiteralPath $p[1] -PathType Leaf)) { throw "dil_bundle.txt: the build made no $($p[1])" }
        $entries += [pscustomobject]@{ Name = ($p[0] -replace '/', '\'); File = $p[1] }
    }
    if (-not $entries.Count) { throw 'dil_bundle.txt lists nothing' }

    if (Test-Path $outDir) { Remove-Item $outDir -Recurse -Force }
    New-Item -ItemType Directory -Force -Path $outDir | Out-Null
    foreach ($e in $entries) {
        $dest = Join-Path $outDir $e.Name
        $destDir = Split-Path $dest -Parent
        if (-not (Test-Path $destDir)) { New-Item -ItemType Directory -Force -Path $destDir | Out-Null }
        Copy-Item -LiteralPath $e.File $dest
    }
    $main = Join-Path $outDir $entries[0].Name

    if ($SignCert) {
        $signArgs = @('sign', '/f', $SignCert, '/fd', 'SHA256', '/tr', 'http://timestamp.digicert.com', '/td', 'SHA256')
        if ($SignPassword) { $signArgs += @('/p', $SignPassword) }
        foreach ($e in ($entries | Where-Object { $_.Name -match '\.(exe|dll)$' })) {
            & $signtool.FullName @signArgs (Join-Path $outDir $e.Name)
            if ($LASTEXITCODE) { throw "signtool failed on $($e.Name)" }
        }
    }

    Write-Host ''
    foreach ($e in $entries) { Write-Host ('{0,-28} {1,12:N0} bytes' -f $e.Name, (Get-Item (Join-Path $outDir $e.Name)).Length) }
    Write-Host ''
    Write-Host "-> $outDir"

    if ($Run) { Start-Process $main }
    return
}

# ---------------------------------------------------------------------------
# The folder
# ---------------------------------------------------------------------------
$idFile = Select-String -Path (Join-Path $build 'CMakeCache.txt') -Pattern '^DIL_WINDOWS_ID:INTERNAL=(.*)$' |
    Select-Object -First 1
if (-not $idFile) { throw 'the build did not say which exe it made' }
$id  = $idFile.Matches[0].Groups[1].Value
$exe = Join-Path $build "$id.exe"
if (-not (Test-Path $exe)) { throw "expected $exe" }

if (Test-Path $outDir) { Remove-Item $outDir -Recurse -Force }
New-Item -ItemType Directory -Force -Path $outDir | Out-Null
Copy-Item $exe $outDir
if ($DebugBuild) {
    # The PDB beside the exe, and the .dilmap sidecars (dilc --debug-lines) in
    # dilmap\, for DILdbg to name generated C++ in DIL's terms.
    $pdb = [IO.Path]::ChangeExtension($exe, '.pdb')
    if (-not (Test-Path $pdb)) { throw "a debug build made no PDB: expected $pdb" }
    Copy-Item $pdb $outDir
    $maps = @(Get-ChildItem -Path (Join-Path $build 'gen') -Filter '*.dilmap' -ErrorAction SilentlyContinue)
    if ($maps.Count) {
        $mapDir = Join-Path $outDir 'dilmap'
        New-Item -ItemType Directory -Force -Path $mapDir | Out-Null
        foreach ($m in $maps) { Copy-Item $m.FullName $mapDir }
    }
}

# Libraries that must sit beside the exe ("name<TAB>file", from dil_app()).
$libsFile = Join-Path $build 'gen\dil_shared_libs.txt'
$libs = @()
if (Test-Path $libsFile) {
    foreach ($line in (Get-Content $libsFile -Encoding UTF8)) {
        if (-not $line.Trim()) { continue }
        $p = $line -split "`t", 2
        if ($p.Count -ne 2 -or -not (Test-Path $p[1])) { throw "dil_shared_libs.txt: there is no library at $($p[1])" }
        # The name may hold a folder (OCR's "tessdata/eng.traineddata").
        $dest = Join-Path $outDir ($p[0] -replace '/', '\')
        $destDir = Split-Path $dest -Parent
        if (-not (Test-Path $destDir)) { New-Item -ItemType Directory -Force -Path $destDir | Out-Null }
        Copy-Item $p[1] $dest
        $libs += $p[0]
    }
}

# Folders the app ships beside the exe ("name<TAB>dir", from dil_ship()).
$shipFile = Join-Path $build 'gen\dil_ship.txt'
if (Test-Path $shipFile) {
    foreach ($line in (Get-Content $shipFile -Encoding UTF8)) {
        if (-not $line.Trim()) { continue }
        $p = $line -split "`t", 2
        if ($p.Count -ne 2 -or -not (Test-Path $p[1] -PathType Container)) { throw "dil_ship.txt: there is no folder at $($p[1])" }
        $dest = Join-Path $outDir $p[0]
        New-Item -ItemType Directory -Force -Path $dest | Out-Null
        Copy-Item (Join-Path $p[1] '*') $dest -Recurse -Force
    }
}

if ($SignCert) {
    $signArgs = @('sign', '/f', $SignCert, '/fd', 'SHA256', '/tr', 'http://timestamp.digicert.com', '/td', 'SHA256')
    if ($SignPassword) { $signArgs += @('/p', $SignPassword) }
    & $signtool.FullName @signArgs (Join-Path $outDir "$id.exe")
    if ($LASTEXITCODE) { throw 'signtool failed' }
}

Write-Host ''
Write-Host ('{0,-28} {1,12:N0} bytes' -f "$id.exe", (Get-Item (Join-Path $outDir "$id.exe")).Length)
foreach ($l in $libs) { Write-Host ('{0,-28} {1,12:N0} bytes' -f $l, (Get-Item (Join-Path $outDir $l)).Length) }
Write-Host ''
Write-Host "-> $outDir"

if ($Run) { Start-Process (Join-Path $outDir "$id.exe") }
