<#
.SYNOPSIS
    v11 stage 4: static subtrees drawn from a recording look exactly like
    static subtrees painted.

.DESCRIPTION
    Shoots every page of the demo screen in the preview twice -- once as built,
    once with --no-paint-cache -- and compares the two BMPs byte for byte. Each
    shot runs 30 frames, so the recordings are made in the first and replayed
    in the other 29. With -Scroll, each page is also shot scrolled part of the
    way down (its ScrollView, if the page has one named `pageScroll`), which
    replays the recordings at a different offset from where they were made.

.EXAMPLE
    .\tests\runtime-platform\paint-cache-test.ps1
    .\tests\runtime-platform\paint-cache-test.ps1 -Pages 0,3,12
#>
[CmdletBinding()]
param(
    [int[]]  $Pages = (0..15),
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$exe  = Join-Path $root 'build\arm64-v8a-demo\dil-preview\bin\dil-preview.exe'
$out  = Join-Path $root 'build\v11s4\paint-cache'
New-Item -ItemType Directory -Force $out | Out-Null
if (-not (Test-Path $exe)) { throw "not built: $exe (run tools\preview.ps1 -BuildOnly)" }

$fail = 0
$same = 0
foreach ($p in $Pages) {
    $shots = @{}
    foreach ($mode in 'cached', 'painted') {
        $file = Join-Path $out ("page{0}-{1}.bmp" -f $p, $mode)
        $args = @('MainScreen', '--no-watch', '--no-font-pull', '--set', "page=$p",
                  '--frame-time', '16ms', '--frames', '30', '--shot', $file) + $Extra
        if ($mode -eq 'painted') { $args += '--no-paint-cache' }
        & $exe @args *> $null
        if (-not (Test-Path $file)) { throw "no shot for page $p ($mode)" }
        $shots[$mode] = [IO.File]::ReadAllBytes($file)
    }
    $a = $shots['cached']; $b = $shots['painted']
    $diff = 0
    if ($a.Length -ne $b.Length) { $diff = -1 }
    else { for ($i = 0; $i -lt $a.Length; $i++) { if ($a[$i] -ne $b[$i]) { $diff++ } } }
    if ($diff -eq 0) { $same++; "page {0,2}: identical" -f $p }
    else { $fail++; "page {0,2}: DIFFERENT ({1} bytes)" -f $p, $diff }
}
""
"{0} identical, {1} different" -f $same, $fail
if ($fail) { exit 1 }
