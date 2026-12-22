<#
.SYNOPSIS
    Parse-area regression sweep (dilc review 2026-10-19 fix round): runs a
    reference dilc and the fixed one with --check on every .dil under apps\ and
    samples\ and reports each file where the two disagree (exit code, or the
    first error line). Builds nothing.

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\parse\fix\apps_check.ps1
#>
[CmdletBinding()]
param(
    [string] $Ref  = 'build\dilc-host\dilc.exe',
    [string] $Dilc = 'build\fix1019-parse\dilc.exe',
    [string] $Out  = 'build\fix1019-parse\apps-check'
)

$ErrorActionPreference = 'Stop'
$root = '.'
$out  = Join-Path $root $Out
New-Item -ItemType Directory -Force $out | Out-Null

function Run([string] $exe, [string] $file) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log  = (& (Join-Path $root $exe) $file -o $out --check 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    return @($code, $log)
}

$files = Get-ChildItem (Join-Path $root 'apps'), (Join-Path $root 'samples') -Recurse -Filter *.dil |
         Where-Object { $_.FullName -notmatch '\\build\\' }
$diff = 0
foreach ($f in $files) {
    $a = Run $Ref $f.FullName
    $b = Run $Dilc $f.FullName
    $ea = ($a[1] -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 1)
    $eb = ($b[1] -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 1)
    if ($a[0] -ne $b[0] -or $ea -ne $eb) {
        $diff++
        Write-Host ("DIFF  {0}  ref={1} new={2}" -f $f.FullName.Substring($root.Length + 1), $a[0], $b[0]) -ForegroundColor Yellow
        if ($ea) { Write-Host "      ref: $ea" }
        if ($eb) { Write-Host "      new: $eb" }
    }
}
Write-Host ''
Write-Host ("{0} files, {1} differ" -f $files.Count, $diff)
