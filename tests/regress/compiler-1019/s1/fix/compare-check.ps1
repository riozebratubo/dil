<#
.SYNOPSIS
    s1 fix round: every .dil under the given roots, `dilc --check` with the
    baseline dilc (build\dilc-host, HEAD) and with this round's, and the files
    whose result differs: a new rule refusing shipped code shows up here.
    Files that fail under both alike (missing --queries and the like) are not
    printed unless -All.
.EXAMPLE
    .\compare-check.ps1
    .\compare-check.ps1 -Roots apps,converted -All
#>
[CmdletBinding()]
param(
    [string[]] $Roots = @('dil\controls', 'apps', 'converted', 'samples'),
    [string] $Base = 'build\dilc-host\dilc.exe',
    [string] $Mine = 'build\fix1019-s1\dilc.exe',
    [switch] $All
)
$root = '.'
$ctl = Join-Path $root 'dil\controls'
$diffs = 0; $n = 0
foreach ($r in $Roots) {
    foreach ($f in Get-ChildItem (Join-Path $root $r) -Recurse -Filter *.dil -File) {
        if ($f.FullName -match '\\(build|out|trash)\\') { continue }
        $n++
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        $a = (& (Join-Path $root $Base) $f.FullName --check --controls $ctl --style material 2>&1 | ForEach-Object { "$_" }) -join "`n"
        $ca = $LASTEXITCODE
        $b = (& (Join-Path $root $Mine) $f.FullName --check --controls $ctl --style material 2>&1 | ForEach-Object { "$_" }) -join "`n"
        $cb = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($ca -ne $cb -or ($a -ne $b) -or $All) {
            if ($ca -eq $cb -and $a -eq $b -and -not $All) { continue }
            if ($ca -ne $cb -or $a -ne $b) { $diffs++ }
            Write-Host "=== $($f.FullName.Substring($root.Length + 1))  base=$ca mine=$cb"
            if ($a -ne $b) {
                Write-Host "  base: $(($a -split "`n" | Select-Object -First 3) -join ' | ')"
                Write-Host "  mine: $(($b -split "`n" | Select-Object -First 3) -join ' | ')"
            }
        }
    }
}
Write-Host "$n files, $diffs differ"
