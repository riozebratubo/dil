<#
.SYNOPSIS
    Builds audio-codecs.cpp (dil::audio's Opus and MP3 encoders, the Opus
    decoder, the converter) with the vendored libopus and shine, runs it, then
    has libsndfile read what it wrote (second-opinion.py).
    -CppOnly skips that second opinion, which needs Python's numpy and soundfile:
    audio-codecs-test.ps1 runs it so, for tests\dil-test.ps1.
#>
param([switch] $CppOnly, [switch] $Quiet)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..')).Path
$work = Join-Path $root 'build\audio-codecs'
New-Item -ItemType Directory -Force $work | Out-Null

$opus  = Join-Path $root 'dil\third_party\opus'
$shine = Join-Path $root 'dil\third_party\shine'
$srcs  = @("$here\audio-codecs.cpp",
           "$root\dil\audio\dil_audio_codec.cpp", "$root\dil\audio\dil_audio_opus.cpp",
           "$root\dil\audio\dil_audio_mp3enc.cpp", "$root\dil\audio\dil_audio_decode.cpp")
$cOpus = Get-Content (Join-Path $opus 'sources.cmake') | Where-Object { $_ -match '"\$\{CMAKE_CURRENT_LIST_DIR\}/(.+)"' } |
         ForEach-Object { Join-Path $opus ($Matches[1] -replace '/', '\') }
$cShine = Get-Content (Join-Path $shine 'sources.cmake') | Where-Object { $_ -match '"\$\{CMAKE_CURRENT_LIST_DIR\}/(.+)"' } |
          ForEach-Object { Join-Path $shine $Matches[1] }

$vs     = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$vcvars = Join-Path $vs 'VC\Auxiliary\Build\vcvars64.bat'
$q = { param($l) ($l | ForEach-Object { "`"$_`"" }) -join ' ' }
$bat = @('@echo off', "call `"$vcvars`" >nul 2>&1",
         "cd /d `"$work`"",
         "if not exist opus mkdir opus",
         "cl /nologo /c /O2 /w /DOPUS_BUILD /DUSE_ALLOCA /I`"$opus\include`" /I`"$opus`" /I`"$opus\celt`" /I`"$opus\silk`" /I`"$opus\silk\float`" /Foopus\ $(& $q $cOpus) || exit /b 1",
         "if not exist shine mkdir shine",
         "cl /nologo /c /O2 /w /FI`"$root\dil\audio\dil_shine_compat.h`" /I`"$shine`" /Foshine\ $(& $q $cShine) || exit /b 1",
         "cl /nologo /std:c++17 /EHsc /O2 /W3 /utf-8 /DNOMINMAX /D_USE_MATH_DEFINES /DDIL_AUDIO=1 /DDIL_AUDIO_OPUS=1 /DDIL_AUDIO_MP3ENC=1 /I`"$root`" /I`"$opus\include`" /I`"$shine`" $(& $q $srcs) opus\*.obj shine\*.obj /Fe`"$work\audio-codecs.exe`" || exit /b 1")
Set-Content -Path (Join-Path $work 'build.bat') -Value $bat -Encoding ASCII
$out = cmd /c (Join-Path $work 'build.bat') 2>&1
if ($LASTEXITCODE) { $out | Where-Object { "$_" -match 'error|unresolved' } | Select-Object -First 30; throw 'audio-codecs did not build' }
Push-Location $work
try {
    & .\audio-codecs.exe
    $a = $LASTEXITCODE
    if ($CppOnly) { exit $a }
    # Not -I: soundfile is in the user's site-packages; the script and its inputs are ours.
    python (Join-Path $here 'second-opinion.py')
    exit ($a + $LASTEXITCODE)
} finally { Pop-Location }
