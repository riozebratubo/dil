<#
.SYNOPSIS
    Builds and runs audio_dtest.cpp -- dil::audio's
    decoders against tests/media-audio/refs (make_refs.py), the resampler, the
    mixer and Player offline, and WASAPI for real (a sine with no underruns,
    two WAVs overlapped). The device tests make sound.

.EXAMPLE
    .\tests\media-audio\audio-test.ps1
    .\tests\media-audio\audio-test.ps1 -Offline          # no device
    .\tests\media-audio\audio-test.ps1 -TestArgs 'audio_player'
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Offline, [string] $TestArgs = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$work = Join-Path $root 'build\dil-audio'
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$vcvars  = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'

$exe   = Join-Path $work 'audio-test.exe'
$dtest = @('dil_test') | ForEach-Object { Join-Path $root "dil\test\$_.cpp" }
$audio = @('dil_audio', 'dil_audio_mix', 'dil_audio_decode', 'dil_audio_mp3', 'dil_audio_ogg', 'dil_audio_flac',
           'dil_audio_player', 'dil_audio_clip', 'dil_audio_record', 'dil_audio_win32') |   # focus: audio_dtest.cpp's own, counted
    ForEach-Object { Join-Path $root "dil\audio\$_.cpp" }
$srcs  = @((Join-Path $here 'audio_dtest.cpp')) + $audio + @(
    (Join-Path $root 'dil\runtime\dil_after.cpp'),
    (Join-Path $root 'dil\runtime\dil_wav.cpp'),
    (Join-Path $root 'dil\runtime\dil_log.cpp')) + $dtest

$defs = '/DDIL_AUDIO_MP3=1 /DDIL_AUDIO_OGG=1 /DDIL_AUDIO_FLAC=1 /DDIL_AUDIO_RECORD=1 /D_USE_MATH_DEFINES'
$cl = "cl /nologo /std:c++17 /EHsc /W3 /O2 /utf-8 /D_CRT_SECURE_NO_WARNINGS $defs /I$root " +
      ($srcs -join ' ') + " /Fe$exe /Fo$work\ /link /INCREMENTAL:NO"

$bat = Join-Path $work 'build.bat'
Set-Content -Path $bat -Encoding ASCII -Value @('@echo off', "call `"$vcvars`" >nul 2>&1", $cl)
$out = & cmd /c $bat 2>&1
if ($LASTEXITCODE -ne 0) {
    $out | Where-Object { "$_" -match 'error|warning' } | ForEach-Object { "$_" }
    throw 'the test did not build'
}
$ours = $out | Where-Object { "$_" -match 'warning' -and "$_" -notmatch 'dil\\test\\|third_party' }
if ($ours -and -not $Quiet) { $ours | ForEach-Object { "$_" } }
if (-not $Quiet) { "built $exe" }

if ($Offline) { $env:DIL_AUDIO_OFFLINE = '1' } else { Remove-Item Env:DIL_AUDIO_OFFLINE -ErrorAction SilentlyContinue }
Push-Location $root
try {
    & $exe $TestArgs.Split(' ', [System.StringSplitOptions]::RemoveEmptyEntries) 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
} finally { Pop-Location; Remove-Item Env:DIL_AUDIO_OFFLINE -ErrorAction SilentlyContinue }
exit $code
