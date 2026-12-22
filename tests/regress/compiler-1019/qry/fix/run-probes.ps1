<#
.SYNOPSIS
    qry fix round (dilc review 2026-10-19): runs every qry1 and qry2 probe
    against one dilc (default build\fix1019-qry\dilc.exe) with the NDK clang
    check, and prints each probe's exit code and messages.
.EXAMPLE
    pwsh -File tests\regress\compiler-1019\qry\fix\run-probes.ps1
    pwsh -File tests\regress\compiler-1019\qry\fix\run-probes.ps1 -Filter p1
#>
param([string] $Dilc = 'build\fix1019-qry\dilc.exe', [string] $Filter = '',
      [switch] $NoClang)
$ErrorActionPreference = 'Continue'
$base = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
foreach ($area in 'qry1', 'qry2') {
    $dir = Join-Path $base $area
    foreach ($f in Get-ChildItem $dir -Filter '*.qry' | Sort-Object Name) {
        if ($Filter -and $f.Name -notlike "*$Filter*") { continue }
        if ($f.Name -like 'p13c_d*' -or $f.Name -like 'p13e*' -or $f.Name -like '*_lib.qry') { continue }
        $extra = @()
        if ($f.Name -like '*322*' -or $f.Name -like '*_10_*' -or $f.Name -like '*_04_*') { $extra = @('--sqlite', 'android') }
        if ($f.Name -like '*with_broken*') { $extra = @('--with', (Join-Path $dir 'qry2_12_with_broken_lib.qry')) }
        "##### $area/$($f.Name) $($extra -join ' ')"
        if ($area -eq 'qry1') {
            $a = @{ Case = $f.Name; Dilc = $Dilc; Extra = $extra }
            if (-not $NoClang) { $a.Clang = $true }
            & (Join-Path $dir 'run.ps1') @a 2>&1 | Out-String | ForEach-Object { $_.TrimEnd() }
        } else {
            $a = @{ Case = $f.BaseName; Dilc = $Dilc; Extra = $extra; NoDump = $true }
            if (-not $NoClang) { $a.Clang = $true }
            & (Join-Path $dir 'run.ps1') @a 2>&1 | Out-String | ForEach-Object { $_.TrimEnd() }
        }
    }
}
