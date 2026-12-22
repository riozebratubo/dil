<#
.SYNOPSIS
    Baseline for the 2026-10-19 compiler review: the .dil case corpora, the two
    prior review corpora, lint/format cases and the HLSL cases -- everything that
    reads build\dilc\bin\dilc.exe -- run one after another with -Quiet, each
    one's tail kept. Output: build\compiler-1019\baseline-cmake.log (+ one log
    per suite).
#>
$ErrorActionPreference = 'Continue'
$root = '.'
$out  = Join-Path $root 'build\compiler-1019'
New-Item -ItemType Directory -Force $out | Out-Null
$summary = Join-Path $out 'baseline-cmake.log'
"baseline-cmake $(Get-Date -Format s)" | Set-Content $summary

$ps1 = @(
    'tests\regress\compiler-1018\cases.ps1',
    'tests\regress\compiler-1018-p2\cases.ps1',
    'tests\runtime-png\cases.ps1',
    'tests\runtime-anim\cases.ps1',
    'tests\runtime-layout\cases.ps1',
    'tests\runtime-input\cases.ps1',
    'tests\runtime-visuals\cases.ps1',
    'tests\runtime-anim-states\cases.ps1',
    'tests\runtime-models-views\cases.ps1',
    'tests\controls-core\cases.ps1',
    'tests\runtime-platform\cases.ps1',
    'tests\lang-gfx\cases.ps1',
    'tests\text-strings\cases.ps1',
    'tests\runtime-notify\cases.ps1',
    'tools\windows\hlsl-cases.ps1'
)
foreach ($s in $ps1)
{
    $name = ($s -replace '^tools\\', '' -replace '\\cases\.ps1$', '' -replace '\\', '-' -replace '\.ps1$', '')
    $log  = Join-Path $out ("baseline-" + $name + ".log")
    $sw   = [Diagnostics.Stopwatch]::StartNew()
    & pwsh -NoProfile -File (Join-Path $root $s) -Quiet *> $log
    $code = $LASTEXITCODE
    $sw.Stop()
    $tail = (Get-Content $log -Tail 2) -join ' | '
    "{0,-34} exit {1}  {2,6:n0} s  {3}" -f $name, $code, $sw.Elapsed.TotalSeconds, $tail | Add-Content $summary
}
foreach ($py in @('tests\tooling-format-lint\lint-cases.py', 'tests\tooling-format-lint\format-cases.py'))
{
    $name = [IO.Path]::GetFileNameWithoutExtension($py)
    $log  = Join-Path $out ("baseline-" + $name + ".log")
    $sw   = [Diagnostics.Stopwatch]::StartNew()
    & python (Join-Path $root $py) *> $log
    $code = $LASTEXITCODE
    $sw.Stop()
    $tail = (Get-Content $log -Tail 2) -join ' | '
    "{0,-34} exit {1}  {2,6:n0} s  {3}" -f $name, $code, $sw.Elapsed.TotalSeconds, $tail | Add-Content $summary
}
Get-Content $summary
