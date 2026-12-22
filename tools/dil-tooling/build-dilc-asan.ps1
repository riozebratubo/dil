<#
.SYNOPSIS
    Builds dilc with AddressSanitizer into build\dilc-asan\dilc.exe, for
    finding a dilc crash (one that the release build hid as a random exit).

.EXAMPLE
    .\tools\dil-tooling\build-dilc-asan.ps1
    .\build\dilc-asan\dilc.exe samples\demo\main_screen.dil -o build\x --namespace ui --controls dil\controls --style material
#>
$ErrorActionPreference = 'Stop'

$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path $root 'build\dilc-asan'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$asanDir = Split-Path -Parent (Get-ChildItem -Path (Join-Path $vs 'VC\Tools\MSVC') -Recurse -Filter 'clang_rt.asan_dynamic-x86_64.dll' |
            Where-Object { $_.FullName -match 'x64' } | Select-Object -First 1).FullName

$exe  = Join-Path $work 'dilc.exe'
$c    = Join-Path $root 'dil\compiler'
$srcs = @(
    "$c\dil_lexer.cpp", "$c\dil_parser.cpp", "$c\dil_sema.cpp", "$c\dil_emit.cpp", "$c\dil_inherit.cpp", "$c\dil_loader.cpp",
    "$c\dil_main.cpp", "$c\dil_lsp.cpp", "$c\dil_format.cpp", "$c\dil_lint.cpp","$c\dil_svg.cpp", "$c\dil_font_subset.cpp", "$c\dil_pack.cpp", "$c\dil_hlsl.cpp",
    # The GLSL subset, SPIR-V and the built-in shaders (as dil/compiler/CMakeLists.txt has them).
    "$c\dil_glsl_subset.cpp", "$c\dil_spirv.cpp", "$c\dil_msl.cpp", "$c\dil_builtin_shaders.cpp",
    # The .nav front end.
    "$c\dil_nav_front.cpp", "$c\dil_nav_lower.cpp",
    "$c\dil_stack.cpp",
    "$c\dil_req_parser.cpp", "$c\dil_req_sema.cpp", "$c\dil_req_emit.cpp",
    # The .qry front end, and the SQLite it links (the release build's object:
    # tests\net-req\req-build-dilc.ps1 makes it).
    "$c\dil_qry_parser.cpp", "$c\dil_qry_expr.cpp", "$c\dil_qry_sema.cpp",
    "$c\dil_qry_check.cpp", "$c\dil_qry_map.cpp", "$c\dil_qry_emit.cpp",
    "$c\dil_regex_cxx.cpp", "$c\dil_debug_lines.cpp",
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
    (Join-Path $root 'dil\runtime\dil_regex_parse.cpp'),
    (Join-Path $root 'dil\runtime\dil_regex_props.cpp'),
    (Join-Path $root 'dil\runtime\dil_unicode.cpp'))

$sqliteDir = Join-Path $root 'dil\third_party\sqlite'
if (-not (Test-Path (Join-Path $sqliteDir 'sqlite3.c'))) {
    throw "no sqlite3.c in $sqliteDir; run tests\net-req\req-build-dilc.ps1 first (it fetches it)"
}
# The same object the release build links, but with the dynamic CRT this one
# is built with (cl refuses to link the two runtimes together).
$sqliteObj = Join-Path $work 'sqlite3.obj'
if (-not (Test-Path $sqliteObj) -or (Get-Item $sqliteObj).LastWriteTime -lt (Get-Item $PSCommandPath).LastWriteTime) {
    $defs = Get-Content (Join-Path $root 'dil\sql\sqlite_defines.txt') |
        ForEach-Object { ($_ -replace '#.*$', '').Trim() } |
        Where-Object { $_ -and $_ -ne 'SQLITE_OMIT_DECLTYPE' } | ForEach-Object { "/D$_" }
    $defs += '/DSQLITE_ENABLE_COLUMN_METADATA'
    $sbat = Join-Path $work 'build-sqlite.bat'
    Set-Content -Path $sbat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1",
        "cl /nologo /c /O1 /MD /w $($defs -join ' ') /Fo$sqliteObj $(Join-Path $sqliteDir 'sqlite3.c')")
    & cmd /c $sbat 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'sqlite3.c did not build' }
}

# SQLite 3.22.0, Android 9's, for `--sqlite android`, and the
# bundled engine's call table (dilc_sqlite_api.h): as req-build-dilc.ps1 builds
# them, with the dynamic CRT. The 3.22 sources and the renaming header are the
# ones that script fetched and wrote.
$sqlite322Dir = Join-Path $root 'dil\third_party\sqlite-3.22.0'
$renameDir    = Join-Path $root 'build\dilc-host\sqlite322'
if (-not (Test-Path (Join-Path $sqlite322Dir 'sqlite3.c')) -or -not (Test-Path (Join-Path $renameDir 'dilc_sqlite322_rename.h'))) {
    throw "no SQLite 3.22.0 or its renaming header; run tests\net-req\req-build-dilc.ps1 first"
}
$defines322 = Join-Path $root 'dil\sql\sqlite322_defines.txt'
$obj322     = Join-Path $work 'sqlite322.obj'
$src322     = Join-Path $c 'dilc_sqlite_322.c'
if (-not (Test-Path $obj322) -or (Get-Item $obj322).LastWriteTime -lt (Get-Item $PSCommandPath).LastWriteTime -or
    (Get-Item $obj322).LastWriteTime -lt (Get-Item $src322).LastWriteTime) {
    $defs322 = Get-Content $defines322 | ForEach-Object { ($_ -replace '#.*$', '').Trim() } |
        Where-Object { $_ } | ForEach-Object { "/D$_" }
    $defs322 += '/DSQLITE_ENABLE_COLUMN_METADATA'
    $bat322 = Join-Path $work 'build-sqlite322.bat'
    Set-Content -Path $bat322 -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1",
        "cl /nologo /c /O1 /MD /w $($defs322 -join ' ') /I$renameDir /I$sqlite322Dir /I$c /Fo$obj322 $src322")
    & cmd /c $bat322 2>&1 | Out-Null
    if ($LASTEXITCODE -ne 0) { throw 'SQLite 3.22.0 did not build' }
}
$objBundled = Join-Path $work 'dilc_sqlite_bundled.obj'
$batB = Join-Path $work 'build-sqlite-bundled.bat'
Set-Content -Path $batB -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1",
    "cl /nologo /c /Od /MD /fsanitize=address /I$sqliteDir /I$c /Fo$objBundled $(Join-Path $c 'dilc_sqlite_bundled.c')")
& cmd /c $batB 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'dilc_sqlite_bundled.c did not build' }

$controls = (Join-Path $root 'dil\controls') -replace '\\', '/'

$cl = "cl /nologo /std:c++17 /EHsc /permissive- /utf-8 /Od /Zi /MD /fsanitize=address /MP " +
      "/D_CRT_SECURE_NO_WARNINGS /DDILC_CONTROLS_DIR=\`"$controls\`" " +
      "/I$root /I$c /I$sqliteDir " + ($srcs -join ' ') + " $sqliteObj $obj322 $objBundled /Fe$exe /Fo$work\ /Fd$work\ /link /INCREMENTAL:NO /DEBUG"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error' } | ForEach-Object { "$_" }
    throw 'dilc did not build'
}
if ($asanDir) { Copy-Item (Join-Path $asanDir 'clang_rt.asan_dynamic-x86_64.dll') $work -Force }
"built $exe"
