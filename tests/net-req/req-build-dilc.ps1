<#
.SYNOPSIS
    Builds dilc on its own, for iterating on the .req front end.

.DESCRIPTION
    The app build builds dilc as a nested CMake project, which is right for a
    build and slow for a compiler edit. This compiles the same sources straight
    with cl into build\dilc-host\dilc.exe, so a change to dil_req_*.cpp is a
    couple of seconds away from a run of req-unit-test.ps1.

    It is not what the app build uses -- that still goes through
    dil/compiler/CMakeLists.txt -- so nothing here can make the two disagree.

.EXAMPLE
    .\tests\net-req\req-build-dilc.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = Join-Path $root 'build\dilc-host'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe  = Join-Path $work 'dilc.exe'

# vcvars64's environment once, in this process; and Invoke-DilBuild, which compiles
# only what changed and leaves dilc.exe alone when nothing did -- a new dilc.exe
# every run made every suite built with it generate and compile its controls again
# (tests\harness\dil-cl.ps1's Get-DilControls keys on dilc's time).
. (Join-Path $root 'tests\harness\dil-cl.ps1')
Use-DilVcEnv
$c    = Join-Path $root 'dil\compiler'
$srcs = @(
    "$c\dil_lexer.cpp", "$c\dil_parser.cpp", "$c\dil_sema.cpp", "$c\dil_emit.cpp", "$c\dil_inherit.cpp", "$c\dil_loader.cpp",
    "$c\dil_main.cpp", "$c\dil_lsp.cpp", "$c\dil_format.cpp", "$c\dil_lint.cpp", "$c\dil_dump_load.cpp", "$c\dil_svg.cpp", "$c\dil_font_subset.cpp", "$c\dil_pack.cpp", "$c\dil_hlsl.cpp",
    # The GLSL subset, SPIR-V and the built-in shaders (as dil/compiler/CMakeLists.txt has them).
    "$c\dil_glsl_subset.cpp", "$c\dil_spirv.cpp", "$c\dil_builtin_shaders.cpp", "$c\dil_msl.cpp",
    "$c\dil_stack.cpp",
    "$c\dil_req_parser.cpp", "$c\dil_req_sema.cpp", "$c\dil_req_emit.cpp",
    # The third front end: .qry. It links the same SQLite the
    # device does, compiled below into sqlite3.obj with the device's -D list.
    "$c\dil_qry_parser.cpp", "$c\dil_qry_expr.cpp", "$c\dil_qry_sema.cpp",
    "$c\dil_qry_check.cpp", "$c\dil_qry_map.cpp", "$c\dil_qry_emit.cpp",
    "$c\dil_nav_front.cpp", "$c\dil_nav_lower.cpp",
    (Join-Path $root 'dil\runtime\dil_png.cpp'),
    (Join-Path $root 'dil\runtime\dil_inflate.cpp'),
    (Join-Path $root 'dil\runtime\dil_jpeg.cpp'),
    (Join-Path $root 'dil\runtime\dil_gif.cpp'),
    # WebP's and HEIF's headers, for a packed picture's size (as dil/compiler/CMakeLists.txt has them).
    (Join-Path $root 'dil\runtime\dil_webp.cpp'),
    (Join-Path $root 'dil\runtime\dil_heif.cpp'),
    # The PNG/JPEG encoders, for --png-to-icons.
    (Join-Path $root 'dil\runtime\dil_png_write.cpp'),
    (Join-Path $root 'dil\runtime\dil_jpeg_write.cpp'),
    (Join-Path $root 'dil\runtime\dil_deflate.cpp'),
    (Join-Path $root 'dil\runtime\dil_rich_parse.cpp'),
    (Join-Path $root 'dil\runtime\dil_rich_md.cpp'),
    # Regex literals, compiled by dilc (as dil/compiler/CMakeLists.txt has them).
    "$c\dil_regex_cxx.cpp", "$c\dil_debug_lines.cpp",
    (Join-Path $root 'dil\runtime\dil_regex_parse.cpp'),
    (Join-Path $root 'dil\runtime\dil_regex_props.cpp'),
    (Join-Path $root 'dil\runtime\dil_unicode.cpp'))

$controls = (Join-Path $root 'dil\controls') -replace '\\', '/'

# ---- SQLite, for the .qry front end ---------------------------------------------
# Fetched by dil\sql\fetch_sqlite.cmake when it is not in dil\third_party\sqlite,
# and compiled once (a minute) into build\dilc-host\sqlite3.obj with exactly the
# -D list the apps ship with (dil\sql\sqlite_defines.txt). Delete the .obj to
# rebuild it; it is rebuilt by itself when the amalgamation or the list is newer.
$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
if (-not (Test-Path (Join-Path $sqliteDir 'sqlite3.c'))) {
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    & $cmake "-DDIR=$sqliteDir" -P (Join-Path $root 'dil\sql\fetch_sqlite.cmake')
    if ($LASTEXITCODE -ne 0) { throw 'could not fetch SQLite' }
}
$definesFile = Join-Path $root 'dil\sql\sqlite_defines.txt'
$sqliteObj   = Join-Path $work 'sqlite3.obj'
$stale = (-not (Test-Path $sqliteObj)) -or
         ((Get-Item $sqliteObj).LastWriteTime -lt (Get-Item (Join-Path $sqliteDir 'sqlite3.c')).LastWriteTime) -or
         ((Get-Item $sqliteObj).LastWriteTime -lt (Get-Item $definesFile).LastWriteTime) -or
         ((Get-Item $sqliteObj).LastWriteTime -lt (Get-Item $PSCommandPath).LastWriteTime)
if ($stale) {
    if (-not $Quiet) { 'compiling sqlite3.c (a minute, once)...' }
    # The device's list, but for one API difference (see dil\compiler\CMakeLists.txt): dilc asks
    # a result column where it came from, which wants COLUMN_METADATA and no OMIT_DECLTYPE.
    $defs = Get-Content $definesFile | ForEach-Object { ($_ -replace '#.*$', '').Trim() } |
        Where-Object { $_ -and $_ -ne 'SQLITE_OMIT_DECLTYPE' } | ForEach-Object { "/D$_" }
    $defs += '/DSQLITE_ENABLE_COLUMN_METADATA'
    $sbat = Join-Path $work 'build-sqlite.bat'
    Set-Content -Path $sbat -Encoding ASCII -Value @('@echo off', 
        "cl /nologo /c /O2 /w $($defs -join ' ') /Fo$sqliteObj $(Join-Path $sqliteDir 'sqlite3.c')")
    $sout = & cmd /c $sbat 2>&1
    if ($LASTEXITCODE -ne 0) { $sout | ForEach-Object { "$_" }; throw 'sqlite3.c did not build' }
}

# ---- SQLite 3.22.0, Android 9's, for `--sqlite android` ------------
# As dil\compiler\CMakeLists.txt builds it: fetched into dil\third_party\sqlite-3.22.0,
# every exported name renamed by a header written from its SQLITE_API lines, and
# compiled with Android 9's -D list (dil\sql\sqlite322_defines.txt) into
# sqlite322.obj -- once, and again when any of those is newer.
$sqlite322Dir = Join-Path $root 'dil\third_party\sqlite-3.22.0'
if (-not (Test-Path (Join-Path $sqlite322Dir 'sqlite3.c'))) {
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
    & $cmake "-DDIR=$sqlite322Dir" -DANDROID_FLOOR=ON -P (Join-Path $root 'dil\sql\fetch_sqlite.cmake')
    if ($LASTEXITCODE -ne 0) { throw 'could not fetch SQLite 3.22.0' }
}
$renameDir = Join-Path $work 'sqlite322'
$rename    = Join-Path $renameDir 'dilc_sqlite322_rename.h'
New-Item -ItemType Directory -Force -Path $renameDir | Out-Null
$c322 = Join-Path $sqlite322Dir 'sqlite3.c'
if (-not (Test-Path $rename) -or (Get-Item $rename).LastWriteTime -lt (Get-Item $c322).LastWriteTime) {
    $names = Select-String -Path $c322 -Pattern '^SQLITE_API ' | ForEach-Object {
        if ($_.Line -match '(sqlite3[A-Za-z0-9_]*) *[(;=\[]') { $Matches[1] } } | Sort-Object -Unique
    $text = @('/* Written by tests\net-req\req-build-dilc.ps1 from SQLite 3.22.0''s SQLITE_API lines (as',
              ' * dil/compiler/CMakeLists.txt writes its own copy). */', '#pragma once')
    $text += $names | ForEach-Object { "#define $_ dilc322_$_" }
    Set-Content -Path $rename -Encoding ASCII -Value $text
}
$defines322 = Join-Path $root 'dil\sql\sqlite322_defines.txt'
$obj322     = Join-Path $work 'sqlite322.obj'
$src322     = Join-Path $c 'dilc_sqlite_322.c'
$stale322 = (-not (Test-Path $obj322)) -or
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item $c322).LastWriteTime) -or
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item $defines322).LastWriteTime) -or
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item $src322).LastWriteTime) -or
            # The engine table it fills is declared and written in these two (a member added
            # there left a stale table behind, and dilc crashed under --sqlite android).
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item (Join-Path $c 'dilc_sqlite_api.h')).LastWriteTime) -or
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item (Join-Path $c 'dilc_sqlite_engine.inc')).LastWriteTime) -or
            ((Get-Item $obj322).LastWriteTime -lt (Get-Item $PSCommandPath).LastWriteTime)
if ($stale322) {
    if (-not $Quiet) { 'compiling SQLite 3.22.0 (a minute, once)...' }
    $defs322 = Get-Content $defines322 | ForEach-Object { ($_ -replace '#.*$', '').Trim() } |
        Where-Object { $_ } | ForEach-Object { "/D$_" }
    $defs322 += '/DSQLITE_ENABLE_COLUMN_METADATA'
    $bat322 = Join-Path $work 'build-sqlite322.bat'
    Set-Content -Path $bat322 -Encoding ASCII -Value @('@echo off', 
        "cl /nologo /c /O2 /w $($defs322 -join ' ') /I$renameDir /I$sqlite322Dir /I$c /Fo$obj322 $src322")
    $out322 = & cmd /c $bat322 2>&1
    if ($LASTEXITCODE -ne 0) { $out322 | ForEach-Object { "$_" }; throw 'SQLite 3.22.0 did not build' }
}
# The bundled engine's table (dilc_sqlite_api.h), by SQLite's own names: C, so on its own.
$objBundled = Join-Path $work 'dilc_sqlite_bundled.obj'
$srcB  = Join-Path $c 'dilc_sqlite_bundled.c'
$newer = @($srcB, (Join-Path $c 'dilc_sqlite_api.h'), (Join-Path $c 'dilc_sqlite_engine.inc'), (Join-Path $sqliteDir 'sqlite3.h'), $PSCommandPath) |
    Where-Object { (Test-Path $_) -and (Test-Path $objBundled) -and (Get-Item $_).LastWriteTime -gt (Get-Item $objBundled).LastWriteTime }
if (-not (Test-Path $objBundled) -or $newer) {
    $batB = Join-Path $work 'build-sqlite-bundled.bat'
    Set-Content -Path $batB -Encoding ASCII -Value @('@echo off', 
        "cl /nologo /c /O2 /W4 /I$sqliteDir /I$c /Fo$objBundled $(Join-Path $c 'dilc_sqlite_bundled.c')")
    $outB = & cmd /c $batB 2>&1
    if ($LASTEXITCODE -ne 0) { $outB | ForEach-Object { "$_" }; throw 'dilc_sqlite_bundled.c did not build' }
}

$flags = @('/std:c++17', '/EHsc', '/W4', '/permissive-', '/utf-8', '/O2', '/D_CRT_SECURE_NO_WARNINGS',
           # A string: the backslashes keep the quotes through cl's response file.
           ('/DDILC_CONTROLS_DIR=\"' + $controls + '\"'))
$out = Invoke-DilBuild -Exe $exe -Work $work -Flags $flags -Includes @($root, $c, $sqliteDir) `
    -Shared @($srcs | Where-Object { Test-DilSharedSource $_ }) -Own @(@{ Srcs = @($srcs | Where-Object { -not (Test-DilSharedSource $_) }); Incs = @($root, $c, $sqliteDir) }) `
    -Inputs @($sqliteObj, $obj322, $objBundled) `
    -LinkOptions @('/INCREMENTAL:NO',
                   # dilc reads UTF-8 paths through the manifest's ACP, as the CMake build
                   # does (dilc review 2026-10-19 T-14); without it a non-ASCII path aborts.
                   '/MANIFEST:EMBED', "/MANIFESTINPUT:$(Join-Path $c 'dilc.manifest')")
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|warning' } | ForEach-Object { "$_" }
    throw 'dilc did not build'
}
$warnings = $out | Where-Object { "$_" -match 'warning' }
if ($warnings) { $warnings | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }
