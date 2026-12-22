<#
.SYNOPSIS
    The preview shows a data layout and reloads it when it is
    saved. Runs the dashboard sample's preview with --layout on a copy of
    layouts/overview.json, edits the copy while it runs, and checks the two
    pictures --shot-each-reload took differ where the edit is.

.EXAMPLE
    .\tools\preview.ps1 -Project samples\dashboard --list     # builds the preview once
    .\tests\runtime-dyn\preview-layout-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [string] $Preview = '')

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
if (-not $Preview) {
    $Preview = Get-ChildItem (Join-Path $root 'build') -Recurse -Filter 'dil-preview.exe' -ErrorAction SilentlyContinue |
        Where-Object { $_.FullName -match 'dashboard' } | Select-Object -First 1 -ExpandProperty FullName
}
if (-not $Preview -or -not (Test-Path $Preview)) { throw 'no dashboard preview: run .\tools\preview.ps1 -Project samples\dashboard --list first' }

$work = Join-Path $root 'build\dil-v12-dyn\preview-layout'
New-Item -ItemType Directory -Force -Path $work | Out-Null
Get-ChildItem $work -Filter 'shot.*' -ErrorAction SilentlyContinue | Remove-Item
$doc = Join-Path $work 'live.json'
Copy-Item (Join-Path $root 'samples\dashboard\layouts\overview.json') $doc

$stem = Join-Path $work 'shot'
$log  = Join-Path $work 'preview.log'
$p = Start-Process -FilePath $Preview -WorkingDirectory (Split-Path $Preview) -PassThru `
        -RedirectStandardOutput $log `
        -ArgumentList @('Dashboard', '--no-panel', '--no-watch', '--layout', $doc,
                        '--shot-each-reload', $stem, '--exit-after-reloads', '2')
# The first showing, then the edit: the bar goes red and a line is added.
$deadline = (Get-Date).AddSeconds(30)
while (-not (Test-Path "$stem.1.bmp") -and (Get-Date) -lt $deadline) { Start-Sleep -Milliseconds 200 }
if (-not (Test-Path "$stem.1.bmp")) { $p.Kill(); Get-Content $log; throw 'no first picture' }
$text = Get-Content $doc -Raw
$text = $text.Replace('"color": "@accent"', '"color": "#d02020"').Replace('"Today, updated {@updated}"', '"Edited: updated {@updated}"')
Set-Content -Path $doc -Value $text -Encoding UTF8 -NoNewline
if (-not $p.WaitForExit(30000)) { $p.Kill(); Get-Content $log; throw 'the preview did not reload' }
Get-Content $log | Select-String 'layout' | ForEach-Object { "$_" }

$py = @"
from PIL import Image, ImageChops
a = Image.open(r'$stem.1.bmp').convert('RGB'); b = Image.open(r'$stem.2.bmp').convert('RGB')
box = ImageChops.difference(a, b).getbbox()
reds = sum(1 for p in b.getdata() if p[0] > 180 and p[1] < 60 and p[2] < 60)
print('changed', box, 'red pixels', reds)
raise SystemExit(0 if box and reds > 200 else 1)
"@
python -c $py
if ($LASTEXITCODE) { throw 'the reloaded picture does not show the edit' }
'preview layout reload: PASS'
