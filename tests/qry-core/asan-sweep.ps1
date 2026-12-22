<#
.SYNOPSIS
    Runs the AddressSanitizer build of dilc over every .qry the qry suites use.

.DESCRIPTION
    dilc refuses a bad .qry with exit code 1; that is not what this looks for. It
    looks for the ways a compiler front end goes wrong quietly -- a crash, an
    AddressSanitizer report, an exit code that is neither 0 nor 1 -- over the 200-odd
    files qry-error-test.ps1 writes into build\qry-error-test, the worked
    examples in this directory, and both dump modes.

    Builds build\dilc-asan\dilc.exe first (tools\dil-tooling\build-dilc-asan.ps1;
    it needs build\dilc-host\sqlite3.obj's sources, which req-build-dilc.ps1
    fetches) unless -NoBuild.

.EXAMPLE
    .\tests\qry-core\qry-error-test.ps1      # writes the cases
    .\tests\qry-core\asan-sweep.ps1
#>
[CmdletBinding()]
param([switch] $NoBuild)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$here = $PSScriptRoot
$asan = Join-Path $root 'build\dilc-asan\dilc.exe'

if (-not $NoBuild) { & (Join-Path $root 'tools\dil-tooling\build-dilc-asan.ps1') }

$out = Join-Path $root 'build\qry-asan-sweep'
New-Item -ItemType Directory -Force -Path $out | Out-Null

$files = @()
$files += Get-ChildItem (Join-Path $root 'build\qry-error-test') -Filter *.qry
$files += Get-ChildItem $here -Filter *.qry
$files += Get-ChildItem (Join-Path $here 'qryapp') -Filter *.qry
# legacy-error-test.ps1's cases and its runtime file.
$legacyCases = Join-Path $root 'build\qry-legacy-error-test'
if (Test-Path $legacyCases) { $files += Get-ChildItem $legacyCases -Filter *.qry }
$files += Get-ChildItem (Join-Path $root 'tests\qry-legacy') -Filter *.qry

$bad = 0
$n   = 0
foreach ($f in $files) {
    foreach ($mode in @('compile', 'dump')) {
        ++$n
        $dargs = if ($mode -eq 'dump') { @('--dump-qry', $f.FullName) } else { @($f.FullName, '-o', $out) }
        $text = & $asan @dargs 2>&1 | Out-String
        $code = $LASTEXITCODE
        if ($code -notin 0, 1 -or $text -match 'AddressSanitizer|SUMMARY:') {
            "FAIL $($f.Name) ($mode): exit $code"
            $text.Split("`n") | Select-Object -First 12 | ForEach-Object { "    $_" }
            ++$bad
        }
    }
}
"$n runs over $($files.Count) files, $bad bad"
exit ($bad -eq 0 ? 0 : 1)
