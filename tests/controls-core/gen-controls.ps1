<#
.SYNOPSIS
    Generates the C++ of every control DIL ships with, for one style, into a
    directory: what a case runner needs so a case that writes `Button { }`
    finds button.dil.h (and what it includes) beside its own output.

.DESCRIPTION
    Since v10 the controls live in dil\controls\common and dil\controls\<style>;
    a file in the style's directory wins over one of the same name in common.
    Each is compiled with --style, so it finds its style's art and Theme.

.EXAMPLE
    .\tests\controls-core\gen-controls.ps1 -Dilc build\dilc\bin\dilc.exe -Out build\x
    .\tests\controls-core\gen-controls.ps1 -Dilc ... -Out build\x -Style simple
#>
[CmdletBinding()]
param(
    [Parameter(Mandatory)] [string] $Dilc,
    [Parameter(Mandatory)] [string] $Out,
    [string] $Style = 'material',
    # More dilc arguments for every control, e.g. @('--dyn', 'Button').
    [string[]] $Extra = @()
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$ctl  = Join-Path $root 'dil\controls'
if (-not (Test-Path (Join-Path $ctl $Style))) { throw "no style '$Style' in $ctl" }

$files = @{}
foreach ($f in Get-ChildItem (Join-Path $ctl 'common') -Filter *.dil) { $files[$f.Name] = $f.FullName }
# A Navigator generated here before it moved to controls/nav
# would still be globbed and linked by a runner: gone.
Get-ChildItem $Out -Filter 'navigator.dil.*' -ErrorAction SilentlyContinue | Remove-Item -Force
foreach ($f in Get-ChildItem (Join-Path $ctl $Style) -Filter *.dil)   { $files[$f.Name] = $f.FullName }

New-Item -ItemType Directory -Force $Out | Out-Null
foreach ($name in ($files.Keys | Sort-Object)) {
    $log = & $Dilc $files[$name] -o $Out --controls $ctl --style $Style @Extra 2>&1 | ForEach-Object { "$_" }
    if ($LASTEXITCODE -ne 0) {
        $log | ForEach-Object { Write-Host $_ }
        throw "dilc failed on $name ($Style)"
    }
}
