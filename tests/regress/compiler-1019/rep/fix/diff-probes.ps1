<#
.SYNOPSIS
    fix round `rep` (2026-10-20): runs the review's probes for the rep area
    (emit1 / emit2 / sema2 / sema3 / sema4 folders, by pattern) through two
    dilcs -- the review's baseline (build\dilc-host) and the fixed one
    (build\fix1019-rep) -- each followed by the NDK clang -fsyntax-only, and
    prints one line per probe with both results, so a fix shows as
    "error -> clean" and a regression as "clean -> error".

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\rep\fix\diff-probes.ps1
    pwsh -File tests\regress\compiler-1019\rep\fix\diff-probes.ps1 -Only emit2
#>
[CmdletBinding()]
param(
    [string] $Base = 'build\dilc-host\dilc.exe',
    [string] $Fixed = 'build\fix1019-rep\dilc.exe',
    [string] $Only = ''
)
$ErrorActionPreference = 'Continue'
$root = '.'
$rev  = Join-Path $root 'tests\regress\compiler-1019'
$sets = [ordered]@{
    'emit1' = @('forin_*.dil', 'listbuiltin_*.dil', 'listbool_*.dil', 'blockprop_*.dil')
    'emit2' = @('e2_*.dil')
    'sema2' = @('rt_*.dil', 'blockprop_*.dil', 'child_funcs_*.dil', 'child_props_*.dil', 'lm_*.dil', 'bind_*.dil')
    'sema3' = @('s3_twoway_*.dil', 's3_hnd_*.dil', 's3_states_*.dil')
    'sema4' = @('rowwrite_*.dil')
}
$extras = @{ 'e2_rev_collision.dil' = @('--namespace', 'ui') }

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME }
       else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

function Run-One([string] $dilc, [string] $out, [string] $file, [string[]] $x) {
    $log = (& $dilc $file -o $out --controls (Join-Path $root 'dil\controls') --style material @x 2>&1 |
            ForEach-Object { "$_" } | Out-String).Trim()
    if ($LASTEXITCODE -ne 0) {
        $first = ($log -split "`n" | Where-Object { $_ -match 'error' } | Select-Object -First 1)
        $first = if ($first) { ($first -replace '^.*error: ', '') } else { "exit $LASTEXITCODE" }
        if ($first.Length -gt 70) { $first = $first.Substring(0, 70) + '...' }
        return "error: $first"
    }
    $cpp = Join-Path $out ([IO.Path]::GetFileNameWithoutExtension($file) + '.dil.cpp')
    $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 -fno-exceptions -fno-rtti `
                -Wall -Wextra "-I$root" "-I$out" $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    if ($LASTEXITCODE -eq 0 -and -not $diag) { return 'clean' }
    $n = ([regex]::Matches($diag, 'error:')).Count
    $w = ([regex]::Matches($diag, 'warning:')).Count
    return "clang $n err / $w warn"
}

$bOut = Join-Path $root 'build\fix1019-rep\diff-base'
$fOut = Join-Path $root 'build\fix1019-rep\diff-fixed'
foreach ($d in @($bOut, $fOut)) { New-Item -ItemType Directory -Force $d | Out-Null }
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc (Join-Path $root $Base) -Out $bOut | Out-Null
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc (Join-Path $root $Fixed) -Out $fOut | Out-Null

$changed = 0
$total = 0
foreach ($area in $sets.Keys) {
    if ($Only -and $area -ne $Only) { continue }
    foreach ($pat in $sets[$area]) {
        foreach ($f in Get-ChildItem (Join-Path $rev $area) -Filter $pat | Sort-Object Name) {
            $x = @()
            if ($extras.ContainsKey($f.Name)) { $x = $extras[$f.Name] }
            $b = Run-One (Join-Path $root $Base) $bOut $f.FullName $x
            $r = Run-One (Join-Path $root $Fixed) $fOut $f.FullName $x
            $mark = if ($b -ne $r) { '*' } else { ' ' }
            if ($b -ne $r) { $changed++ }
            $total++
            Write-Host ("{0} {1,-6} {2,-34} {3,-40} -> {4}" -f $mark, $area, $f.Name, $b, $r)
        }
    }
}
Write-Host "$total probes, $changed changed"
