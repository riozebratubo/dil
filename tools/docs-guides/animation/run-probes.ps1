<#
.SYNOPSIS
    Runs dilc over the probes behind docs/ANIMATION.md's notes and prints what
    it says about each.

.DESCRIPTION
    Each probe in probes\ checks one claim the guide makes (or one dilc bug it
    found). This only runs dilc -- the C++ it writes is not compiled -- so for
    the contentY probes look for `content_y_to /` in the generated reader.

.EXAMPLE
    .\tools\docs-guides\animation\run-probes.ps1
#>
param(
    [string] $Dilc = ''
)

$ErrorActionPreference = 'Continue'
$root = Resolve-Path (Join-Path $PSScriptRoot '..\..\..')
if (-not $Dilc) {
    $Dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
}
$out = Join-Path $PSScriptRoot 'probes\gen'
New-Item -ItemType Directory -Force $out | Out-Null

foreach ($p in Get-ChildItem (Join-Path $PSScriptRoot 'probes\*.dil')) {
    Write-Host "== $($p.Name)" -ForegroundColor Cyan
    & $Dilc $p.FullName -o $out --namespace ui --controls (Join-Path $root 'dil\controls') --style material 2>&1 |
        ForEach-Object { "   $_" }
    Write-Host "   exit $LASTEXITCODE"
    $cpp = Join-Path $out ($p.Name + '.cpp')
    if (Test-Path $cpp) {
        $bad = Select-String -Path $cpp -Pattern 'content_y_to /' -SimpleMatch
        if ($bad) { Write-Host "   generated reader reads content_y_to: $($bad.Line.Trim())" -ForegroundColor Yellow }
    }
}
