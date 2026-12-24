<#
.SYNOPSIS
    Screenshots of every part of samples\gfx on the attached phone, one per
    scroll offset, from a DIL tree: for comparing a renderer change with the
    tree before it (run it on both, then compare the two folders).

.DESCRIPTION
    A swipe never ends at the same pixel twice, so the page is not scrolled by
    hand: a copy of the sample (samples\gfxab, removed afterwards) is built once
    per offset with its `scroll` property set, installed over
    com.example.dil.gfx, started and photographed once it has settled.
    Install samples\gfx again when done.

.EXAMPLE
    tools\android-gfx-pages.ps1 -Out build\android-ab\new
    tools\android-gfx-pages.ps1 -Tree D:\work\dil-before -Out build\android-ab\base
#>
param(
    [string] $Tree = '',
    [Parameter(Mandatory)] [string] $Out,
    [int[]] $Offsets = @(0, 360, 720, 1080, 1440, 1800, 9000),
    [int] $SettleSeconds = 6
)
$ErrorActionPreference = 'Stop'
if (-not $Tree) { $Tree = (Resolve-Path (Join-Path $PSScriptRoot '..')).Path }
$Out = [IO.Path]::GetFullPath($Out, (Get-Location).Path)
New-Item -ItemType Directory -Force -Path $Out | Out-Null
$copy = Join-Path $Tree 'samples\gfxab'
Remove-Item $copy -Recurse -Force -ErrorAction SilentlyContinue
Copy-Item (Join-Path $Tree 'samples\gfx') $copy -Recurse
$src = [IO.File]::ReadAllText((Join-Path $Tree 'samples\gfx\gfx.dil'))
if (-not $src.Contains('property real scroll: 0')) { throw 'samples\gfx\gfx.dil has no "property real scroll: 0"' }
try {
    foreach ($o in $Offsets) {
        [IO.File]::WriteAllText((Join-Path $copy 'gfx.dil'), $src.Replace('property real scroll: 0', "property real scroll: $o"))
        Push-Location $Tree
        $ErrorActionPreference = 'Continue'
        $log = & .\build.ps1 samples\gfxab -LocalDil -Install *>&1
        $code = $LASTEXITCODE
        $ErrorActionPreference = 'Stop'
        Pop-Location
        if ($code -ne 0) { $log | Select-Object -Last 20; throw "build failed at offset $o" }
        adb shell am force-stop com.example.dil.gfx
        adb shell am start -n com.example.dil.gfx/android.app.NativeActivity | Out-Null
        Start-Sleep -Seconds $SettleSeconds
        adb shell screencap -p /sdcard/dilshot.png | Out-Null
        adb pull /sdcard/dilshot.png (Join-Path $Out "gfx-$o.png") 2>&1 | Out-Null
        "offset $o -> $(Join-Path $Out "gfx-$o.png")"
    }
}
finally {
    adb shell rm -f /sdcard/dilshot.png | Out-Null
    Remove-Item $copy -Recurse -Force -ErrorAction SilentlyContinue
    Remove-Item (Join-Path $Tree 'out\gfxab.apk'), (Join-Path $Tree 'out\gfxab.apk.idsig') -Force -ErrorAction SilentlyContinue
}
