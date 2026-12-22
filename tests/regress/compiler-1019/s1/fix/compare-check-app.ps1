<#
.SYNOPSIS
    s1 fix round: `dilc --check-app --all <app dir>` for every app under
    converted\, apps\ and samples\ (a directory with a CMakeLists.txt), with
    the baseline dilc and with this round's; prints each app's result and the
    lines only this round's prints.
#>
[CmdletBinding()]
param(
    [string] $Base = 'build\dilc-host\dilc.exe',
    [string] $Mine = 'build\fix1019-s1\dilc.exe'
)
$root = '.'
$ctl = Join-Path $root 'dil\controls'
foreach ($r in 'converted', 'apps', 'samples') {
    foreach ($d in Get-ChildItem (Join-Path $root $r) -Directory) {
        if (-not (Test-Path (Join-Path $d.FullName 'CMakeLists.txt'))) { continue }
        $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
        $a = @(& (Join-Path $root $Base) --check-app --all --controls $ctl $d.FullName 2>&1 | ForEach-Object { "$_" })
        $ca = $LASTEXITCODE
        $b = @(& (Join-Path $root $Mine) --check-app --all --controls $ctl $d.FullName 2>&1 | ForEach-Object { "$_" })
        $cb = $LASTEXITCODE
        $ErrorActionPreference = $prev
        $new = @($b | Where-Object { $a -notcontains $_ })
        Write-Host ("{0,-40} base={1} mine={2} new lines={3}" -f "$r\$($d.Name)", $ca, $cb, $new.Count)
        $new | Select-Object -First 8 | ForEach-Object { Write-Host "    $_" }
    }
}
