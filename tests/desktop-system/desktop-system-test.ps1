<#
.SYNOPSIS
    Builds and runs desktop_system_test.cpp: dil::autostart, dil::volume,
    dil::sysstats and dil::nowplaying against this machine (Windows backends);
    then nowplaying_publish_test.cpp, and bt_win32_test.cpp (dil::bt's power
    watch and scan timer stop when told, with or without a radio).

.EXAMPLE
    .\tests\desktop-system\desktop-system-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\desktop-system-test'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$exe  = Join-Path $work 'desktop-system-test.exe'
$srcs = @(
    (Join-Path $here 'desktop_system_test.cpp'),
    (Join-Path $root 'dil\autostart\dil_autostart.cpp'),
    (Join-Path $root 'dil\volume\dil_volume.cpp'),
    (Join-Path $root 'dil\volume\dil_volume_win32.cpp'),
    (Join-Path $root 'dil\sysstats\dil_sysstats_win32.cpp'),
    (Join-Path $root 'dil\nowplaying\dil_nowplaying.cpp'),
    (Join-Path $root 'dil\nowplaying\dil_nowplaying_win32.cpp'))
# No exceptions, as DIL itself is built: the WinRT backend must not need them.
$cl   = "cl /nologo /std:c++17 /EHs-c- /D_HAS_EXCEPTIONS=0 /W4 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
        ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

. (Join-Path $root 'tests\harness\dil-cl.ps1')
$out = Invoke-DilCl $cl -Work $work
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

# The shared nowplaying publisher over a stub backend: which readings reach
# on_change (a seek while playing must).
$pubWork = Join-Path $work 'publish'
New-Item -ItemType Directory -Force -Path $pubWork | Out-Null
$pubExe = Join-Path $pubWork 'nowplaying-publish-test.exe'
$pubCl  = "cl /nologo /std:c++17 /EHs-c- /D_HAS_EXCEPTIONS=0 /W4 /O2 /I$root " +
          (Join-Path $here 'nowplaying_publish_test.cpp') + ' ' + (Join-Path $root 'dil\nowplaying\dil_nowplaying.cpp') +
          " /Fe$pubExe /Fo$pubWork\ /link /INCREMENTAL:NO"
$out = Invoke-DilCl $pubCl -Work $pubWork
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the publish test did not build'
}

& $pubExe 2>&1 | ForEach-Object { "$_" }
$pubCode = $LASTEXITCODE

# dil::bt's Windows backend: the power watch and a scan's timer stop when told
# (with or without a radio). The real dil::after, with the test host's stubs.
$btWork = Join-Path $work 'bt'
New-Item -ItemType Directory -Force -Path $btWork | Out-Null
$btExe = Join-Path $btWork 'bt-win32-test.exe'
$btSrcs = @(
    (Join-Path $here 'bt_win32_test.cpp'),
    (Join-Path $root 'dil\bt\dil_bt.cpp'),
    (Join-Path $root 'dil\bt\dil_bt_win32.cpp'),
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp'),
    (Join-Path $root 'dil\test\dil_test_host.cpp'))
$btCl = "cl /nologo /std:c++17 /EHs-c- /D_HAS_EXCEPTIONS=0 /W3 /O2 /D_CRT_SECURE_NO_WARNINGS /I$root " +
        ($btSrcs -join ' ') + " /Fe$btExe /Fo$btWork\ /link /INCREMENTAL:NO"
$out = Invoke-DilCl $btCl -Work $btWork
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|LNK' } | ForEach-Object { "$_" }
    throw 'the bt test did not build'
}
& $btExe 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { $pubCode = $LASTEXITCODE }

& $exe 2>&1 | ForEach-Object { "$_" }
if ($LASTEXITCODE -ne 0) { exit $LASTEXITCODE }
exit $pubCode
