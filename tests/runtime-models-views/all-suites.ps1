# Runs every DIL test suite against the dilc and runtime as they are now, and
# prints each one's last lines: the case runners of v2.3 to v9, and the
# runtime tests that build their own executables.
#
#   tests\runtime-models-views\all-suites.ps1 [-Out build\all-suites.txt]
#
# Builds nothing but the test executables: dilc must already exist.
[CmdletBinding()]
param([string]$Out = '')

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
Set-Location $root

$suites = @(
    'tests\runtime-models-views\cases.ps1',
    'tests\runtime-models-views\screen-test.ps1 -Name models-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name blocks-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name created-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name views-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name view-runtime-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name sortfilter-runtime-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name stage5-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name pathview-runtime-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name pathview-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name table-runtime-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name table-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name tree-runtime-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name tree-test -Quiet',
    'tests\runtime-models-views\screen-test.ps1 -Name chooser-test -Quiet',
    'tests\runtime-models-views\runtime-test.ps1 -Name queue-runtime-test -Quiet',
    'tests\runtime-anim-states\cases.ps1',
    'tests\runtime-anim-states\anim-elements-test.ps1',
    'tests\runtime-anim-states\states-test.ps1',
    'tests\runtime-anim-states\layout-anim-test.ps1',
    'tests\runtime-anim-states\view-test.ps1',
    'tests\runtime-anim\cases.ps1',
    'tests\runtime-anim\anim-test.ps1',
    'tests\runtime-visuals\cases.ps1',
    'tests\runtime-input\cases.ps1',
    'tests\runtime-layout\cases.ps1',
    'tests\lang-logic-types\stage1-cases.ps1',
    'tests\runtime-png\cases.ps1',
    'tests\runtime-layout\layout-test.ps1',
    'tests\runtime-input\input-test.ps1',
    'tests\runtime-input\text-test.ps1',
    'tests\runtime-visuals\async-test.ps1',
    'tests\runtime-visuals\path-test.ps1'
)

$lines = @()
foreach ($s in $suites) {
    $lines += "=== $s"
    try {
        $parts = $s -split ' ', 2
        $got = if ($parts.Count -gt 1) { Invoke-Expression ".\$s" 2>&1 | ForEach-Object { "$_" } }
               else { & ".\$s" 2>&1 | ForEach-Object { "$_" } }
        $code = $LASTEXITCODE
        $lines += ($got | Where-Object { $_ -match '^FAIL' })
        $lines += ($got | Select-Object -Last 2)
        $lines += "exit $code"
    }
    catch {
        $lines += "THREW $_"
    }
}
if ($Out) { $lines | Set-Content -Path $Out -Encoding UTF8 }
$lines
