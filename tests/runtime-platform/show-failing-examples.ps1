# Prints the README blocks doc-examples.ps1 last reported as failing, each with
# its first error, so they can be fixed in place.
#
#   .\tests\runtime-platform\doc-examples.ps1 -Quiet | Out-File build\doc-examples-now.txt
#   .\tests\runtime-platform\show-failing-examples.ps1
param([string] $Report = 'build\doc-examples-now.txt')

$root  = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$lines = Get-Content (Join-Path $root $Report)
for ($i = 0; $i -lt $lines.Count; $i++) {
    if ($lines[$i] -notmatch '^FAIL\s+(\S+):(\d+)') { continue }
    $doc   = $Matches[1]
    $start = [int]$Matches[2]
    $text  = Get-Content (Join-Path $root $doc)
    Write-Host "=== $doc`:$start  $($lines[$i + 1].Trim())"
    for ($j = $start - 1; $j -lt $text.Count; $j++) {
        $text[$j]
        if ($j -gt $start - 1 -and $text[$j] -match '^```') { break }
    }
}
