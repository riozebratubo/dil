<#
.SYNOPSIS
    Baseline for the 2026-10-19 compiler review: the front-end error suites that
    read build\dilc-host\dilc.exe, run one after another, each one's tail kept.
    Output: build\compiler-1019\baseline-host.log (and one log per suite).
#>
$ErrorActionPreference = 'Continue'
$root = '.'
$out  = Join-Path $root 'build\compiler-1019'
New-Item -ItemType Directory -Force $out | Out-Null
$summary = Join-Path $out 'baseline-host.log'
"baseline-host $(Get-Date -Format s)" | Set-Content $summary

$suites = @(
    'tests\qry-core\qry-error-test.ps1',
    'tests\qry-core\qry-element-error-test.ps1',
    'tests\qry-legacy\legacy-error-test.ps1',
    'tests\net-req\req-error-test.ps1',
    'tests\controls-nav\nav-error-test.ps1'
)
foreach ($s in $suites)
{
    $name = [IO.Path]::GetFileNameWithoutExtension($s)
    $log  = Join-Path $out ("baseline-" + $name + ".log")
    $sw   = [Diagnostics.Stopwatch]::StartNew()
    & pwsh -NoProfile -File (Join-Path $root $s) *> $log
    $code = $LASTEXITCODE
    $sw.Stop()
    $tail = (Get-Content $log -Tail 3) -join ' | '
    "{0,-28} exit {1}  {2,6:n0} s  {3}" -f $name, $code, $sw.Elapsed.TotalSeconds, $tail | Add-Content $summary
}
Get-Content $summary
