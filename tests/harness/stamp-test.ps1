<#
.SYNOPSIS
    The shared build's completion stamps (dil-cl.ps1's Test-DilOk): an object or
    an exe a killed run left behind -- truncated, but newer than its sources --
    is built again rather than trusted.

.DESCRIPTION
    Builds a one-file program through Invoke-DilBuild into build\stamp-test,
    then, as a run reaped half way would, overwrites its object with a few
    bytes of garbage (newer than the source) and builds again: the object must
    be compiled again and the program must link and run. Then the same for the
    exe. 2026-10-31: nine truncated controls objects in build\dt-objs failed
    every link of the material probes until the folder was cleared by hand.

.EXAMPLE
    .\tests\harness\stamp-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
. (Join-Path $root 'tests\harness\dil-cl.ps1')

$work = Join-Path $root 'build\stamp-test'
if (Test-Path $work) { Remove-Item -Recurse -Force $work }
New-Item -ItemType Directory -Force -Path $work | Out-Null
$src = Join-Path $work 'stamp_main.cpp'
Set-Content -Path $src -Encoding ASCII -Value @(
    '#include <cstdio>',
    'int main() { std::printf("stamp ok\n"); return 0; }')
$exe = Join-Path $work 'stamp.exe'

$failed = 0
function Check([bool] $ok, [string] $what) {
    if ($ok) { if (-not $Quiet) { "PASS  $what" } }
    else { "FAIL  $what"; $script:failed++ }
}
function Build() {
    $out = Invoke-DilBuild -Exe $exe -Work $work -Flags @('/std:c++17', '/EHsc', '/O1') -Includes @($root) `
        -Shared @() -Own @(@{ Srcs = @($src); Incs = @($root) })
    return [pscustomobject]@{ Code = $LASTEXITCODE; Out = $out }
}
function Run() { return (& $exe 2>&1 | ForEach-Object { "$_" }) -join '' }

$b = Build
Check ($b.Code -eq 0 -and (Run) -eq 'stamp ok') 'first build links and runs'
$obj = Get-ChildItem $work -Recurse -Filter 'stamp_main.obj' | Select-Object -First 1
Check ($null -ne $obj -and (Test-Path "$($obj.FullName).ok")) 'the object has its stamp'

# A run killed half way: the object truncated, and newer than the source.
Start-Sleep -Milliseconds 50
[IO.File]::WriteAllBytes($obj.FullName, [byte[]](1, 2, 3, 4))
$b = Build
Check ($b.Code -eq 0) ("a truncated object is compiled again, and links: " + (($b.Out | Select-Object -Last 3) -join ' / '))
Check ((Get-Item $obj.FullName).Length -gt 100) 'the object is whole again'
Check ((Run) -eq 'stamp ok') 'and the program runs'

# The same for the exe: truncated, newer than everything.
Start-Sleep -Milliseconds 50
[IO.File]::WriteAllBytes($exe, [byte[]](1, 2, 3, 4))
$b = Build
Check ($b.Code -eq 0 -and (Get-Item $exe).Length -gt 1000) 'a truncated exe is linked again'
Check ((Run) -eq 'stamp ok') 'and runs'

# Nothing changed: nothing built (the stamps match what is there).
$t = (Get-Item $exe).LastWriteTimeUtc
$b = Build
Check ($b.Code -eq 0 -and (Get-Item $exe).LastWriteTimeUtc -eq $t) 'an unchanged build leaves the exe as it was'

if ($failed) { "$failed failed"; exit 1 }
if (-not $Quiet) { 'all passed' }
exit 0
