<#
.SYNOPSIS
    Builds the preview of a sample (default complextext) and writes a screenshot
    of it as a PNG, for looking at what the text engine drew.

.EXAMPLE
    .\tests\text-layout\shot.ps1 -Out build\dil-text\ct.png
    .\tests\text-layout\shot.ps1 -NoBuild -Out ct.png --device 1
#>
[CmdletBinding(PositionalBinding = $false)]
param(
    [string] $Sample = 'complextext',
    [string] $Out = 'build\dil-text\shot.png',
    [switch] $NoBuild,
    [Parameter(ValueFromRemainingArguments)] [string[]] $Rest
)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not [IO.Path]::IsPathRooted($Out)) { $Out = Join-Path $root $Out }
New-Item -ItemType Directory -Force -Path (Split-Path -Parent $Out) | Out-Null
$bmp = [IO.Path]::ChangeExtension($Out, '.bmp')

if (-not $NoBuild) {
    & (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root "samples\$Sample") -BuildOnly -NoFont 2>&1 |
        Where-Object { "$_" -match 'error|fatal' } | ForEach-Object { "$_" }
    if ($LASTEXITCODE) { throw 'the preview did not build' }
}
& (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root "samples\$Sample") -NoBuild -NoFont --zoom 1.0 --shot $bmp @Rest 2>&1 |
    Select-Object -Last 1
python -c "from PIL import Image; Image.open(r'$bmp').save(r'$Out')"
"-> $Out"
