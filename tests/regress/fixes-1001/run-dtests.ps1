# Runs tests\dil-test.ps1 once per filter, keeps each run's whole output under
# build\dil-fixes-1001\dtests\<filter>.log, and prints only its summary table
# and any line that says something failed -- what a person checking the
# 2026-10-01 compiler fixes wants to read.
#
#   pwsh tests\regress\fixes-1001\run-dtests.ps1 dil-v9,dil-v10
#   pwsh tests\regress\fixes-1001\run-dtests.ps1 -Suites ..\myapp\tests
param(
    [string[]] $Filters = @(),
    [string[]] $Suites = @()
)

$root = (Resolve-Path "$PSScriptRoot\..\..\..").Path
$logs = Join-Path $root "build\dil-fixes-1001\dtests"
New-Item -ItemType Directory -Force $logs | Out-Null
Set-Location $root

function Show([string] $name, [string] $text, [double] $seconds) {
    $lines = $text -split "`r?`n"
    $at = -1
    for ($i = 0; $i -lt $lines.Count; $i++) { if ($lines[$i] -match '^=== summary ===') { $at = $i } }
    "--- $name ({0:n0}s)" -f $seconds
    if ($at -ge 0) { $lines[($at + 1)..($lines.Count - 1)] | Where-Object { $_.Trim() -and $_ -notmatch '^-+\s' -and $_ -notmatch '^Suite\s' } }
    else { "    no summary: see the log" }
    $lines | Where-Object { $_ -match '^FAIL|^XPASS|error C\d+|: error:|fatal error|THREW|did not build' } | Select-Object -First 15
}

foreach ($f in $Filters) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $o = .\tests\dil-test.ps1 -Filter $f *>&1 | Out-String
    $o | Set-Content (Join-Path $logs ("$f.log" -replace '[\\/:]', '_'))
    Show $f $o $sw.Elapsed.TotalSeconds
}
foreach ($s in $Suites) {
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $o = .\tests\dil-test.ps1 -Suites $s *>&1 | Out-String
    $o | Set-Content (Join-Path $logs (("suite-$s.log") -replace '[\\/:]', '_'))
    Show $s $o $sw.Elapsed.TotalSeconds
}
