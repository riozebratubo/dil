<#
.SYNOPSIS
    The Windows suites, what `tests\dil-test.ps1 -Platform windows`
    runs: the shipping host and Direct3D 11, not the preview.

.DESCRIPTION
      1  hlsl-cases       the GLSL -> HLSL translator's cases and errors
      2  pictures-d3d11   dil/test/proof/t4's goldens (made with OpenGL), drawn with
                          Direct3D 11 and again on WARP -- the GL/D3D11 comparison
      3  samples-gl-d3d11 every built sample, --renderer gl against d3d11 (the samples
                          built with -OpenGL: without it an app has Direct3D 11 alone), within
                          the agreed tolerance (each channel +-2 over 99.9 % of the
                          pixels: Q10)
      4  device-loss      --lose-device: the frame after a lost device is the frame
      5  geometry, input, theme, uia, open   the app driven from outside
      (touch-test.ps1 needs an unlocked session with the touch-injection API and is
      not part of the sweep)

    The apps must be built first: `tools\windows\build-all-windows.ps1` (-Build here
    does it). One table at the end and an exit code of the number of failures.

.EXAMPLE
    tools\windows\windows-suite.ps1
    tools\windows\windows-suite.ps1 -Build
#>
param([switch] $Build)

$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$rows = New-Object System.Collections.Generic.List[object]
function Row($suite, $ok, $note) { $script:rows.Add([pscustomobject]@{ Suite = $suite; Result = $(if ($ok) { 'PASS' } else { 'FAIL' }); Note = $note }) }

if ($Build) {
    & (Join-Path $PSScriptRoot 'build-all-windows.ps1') | ForEach-Object { Write-Host $_ }
}

# 1
Write-Host '=== hlsl-cases ===' -ForegroundColor Cyan
$out = & (Join-Path $PSScriptRoot 'hlsl-cases.ps1') -Quiet 2>&1 | ForEach-Object { "$_" }
$out | ForEach-Object { Write-Host $_ }
Row 'hlsl-cases' ($LASTEXITCODE -eq 0) ($out | Select-Object -Last 1)

# 2
Write-Host '=== pictures-d3d11 ===' -ForegroundColor Cyan
$vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$work = Join-Path $root 'build\w9-t4-d3d'
& $cmake -S (Join-Path $root 'dil\test\proof\t4') -B $work -A x64 -DDIL_TEST_D3D11=ON 2>&1 | Out-Null
$b = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
$exe = Join-Path $work 'Release\t4_pictures.exe'
if (-not (Test-Path $exe)) {
    ($b | Select-String 'error' | Select-Object -First 10) | ForEach-Object { Write-Host $_ }
    Row 'pictures-d3d11' $false 'did not build'
} else {
    Push-Location (Join-Path $root 'dil\test\proof\t4')
    foreach ($mode in @('d3d11', 'warp')) {
        $env:DIL_TEST_RENDERER = 'd3d11'
        if ($mode -eq 'warp') { $env:DIL_TEST_WARP = '1' } else { Remove-Item Env:DIL_TEST_WARP -ErrorAction SilentlyContinue }
        $o = & $exe 2>&1 | ForEach-Object { "$_" }
        $t = $o | Select-String 'Totals: (\d+) passed, (\d+) failed' | Select-Object -Last 1
        $failed = if ($t) { [int]$t.Matches[0].Groups[2].Value } else { 1 }
        Row "pictures-$mode" ($failed -eq 0 -and $t) ($t.Line)
        if ($failed) { $o | Select-Object -Last 15 | ForEach-Object { Write-Host $_ } }
    }
    Remove-Item Env:DIL_TEST_RENDERER, Env:DIL_TEST_WARP -ErrorAction SilentlyContinue
    Pop-Location
}

# 3
Write-Host '=== samples-gl-d3d11 ===' -ForegroundColor Cyan
$gl = Join-Path $root 'build\w9\gl'; $d3 = Join-Path $root 'build\w9\d3d'
Remove-Item $gl, $d3 -Recurse -ErrorAction SilentlyContinue
# Deterministic content only: an app that draws the clock differs run to run.
# an app runs a live synth engine whose controls arrive on its own thread
# a few frames in: two runs catch different frames whatever the renderer.
# notifywork's log starts with the time it was started; an app opens on a page
# slide, and two runs catch it a few pixels apart (seen on Linux too, one renderer).
$skip = @('sql', 'qry', 'demo', 'notifywork')
$only = @(Get-ChildItem (Join-Path $root 'out') -Directory -Filter '*-win64' | ForEach-Object { $_.Name -replace '-win64$', '' } | Where-Object { $skip -notcontains $_ })
& (Join-Path $PSScriptRoot 'win-shots.ps1') -Renderer gl -Out $gl -Only ($only -join ',') | Out-Null
& (Join-Path $PSScriptRoot 'win-shots.ps1') -Renderer d3d11 -Out $d3 -Only ($only -join ',') | Out-Null
$cmp = & python (Join-Path $PSScriptRoot 'compare-shots.py') $gl $d3 --tolerance 2 --fraction 0.001 2>&1 | ForEach-Object { "$_" }
$cmp | Where-Object { $_ -cmatch 'DIFF|MISSING|match' } | ForEach-Object { Write-Host $_ }
$last = $cmp | Select-Object -Last 1
Row 'samples-gl-vs-d3d11' (@($cmp | Where-Object { $_ -cmatch 'DIFF|MISSING' }).Count -eq 0 -and $only.Count -gt 0) "$last, tolerance 2 / 0.1 %"

# 4
Write-Host '=== device-loss ===' -ForegroundColor Cyan
$blank = Join-Path $root 'out\blank-win64\blank.exe'
if (Test-Path $blank) {
    $ref = Join-Path $root 'build\w9\loss-ref.bmp'; $lost = Join-Path $root 'build\w9\loss.bmp'
    foreach ($job in @(@($ref, @()), @($lost, @('--lose-device', '4')))) {
        Remove-Item $job[0] -ErrorAction SilentlyContinue
        $p = Start-Process $blank -ArgumentList (@('--shot', $job[0], '--shot-frames', '14', '--renderer', 'd3d11') + $job[1]) -PassThru
        if (-not $p.WaitForExit(30000)) { $p.Kill() }
    }
    $c = & python (Join-Path $PSScriptRoot 'compare-shots.py') (Split-Path $ref) (Split-Path $lost) 2>&1
    $same = (Test-Path $ref) -and (Test-Path $lost) -and ((Get-FileHash $ref).Hash -eq (Get-FileHash $lost).Hash)
    Row 'device-loss' $same 'the frame after a lost device equals the frame without one'
} else { Row 'device-loss' $false 'blank is not built' }

# 5
foreach ($t in @('geometry-test', 'input-test', 'theme-test', 'uia-smoke', 'open-test')) {
    Write-Host "=== $t ===" -ForegroundColor Cyan
    # Windows PowerShell: these Add-Type System.Drawing / UIAutomation (not in pwsh).
    $o = & powershell.exe -NoProfile -ExecutionPolicy Bypass -File (Join-Path $PSScriptRoot "$t.ps1") 2>&1 | ForEach-Object { "$_" }
    $code = $LASTEXITCODE
    $o | ForEach-Object { Write-Host $_ }
    $bad = @($o | Where-Object { $_ -match '^FAIL' })
    Row $t ($code -eq 0 -and $bad.Count -eq 0) ("{0} checks passed" -f @($o | Where-Object { $_ -match '^PASS' }).Count)
}

Write-Host ''
Write-Host '=== summary ===' -ForegroundColor Cyan
($rows | Format-Table -AutoSize | Out-String -Width 200) -split "`r?`n" | ForEach-Object { Write-Host $_ }
$failed = @($rows | Where-Object { $_.Result -eq 'FAIL' }).Count
exit ([Math]::Min($failed, 127))
