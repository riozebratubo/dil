<#
.SYNOPSIS
    Drives dil-preview's layout editor (--edit-layout,
    --edit-do) on copies of samples\dashboard's overview.json and checks what
    it saved, what it reported and what it signed.

.DESCRIPTION
    Needs samples\dashboard built once (.\build.ps1 samples\dashboard) and its
    preview (.\tools\preview.ps1 -Project samples\dashboard -BuildOnly). The canvas
    commands use device pixels on the default preset at --zoom 0.4, where the
    Visitors tile is at 213,315; a change to the preset or to the dashboard's
    tiles moves them. Screenshots go beside the copies in
    build\tooling-editor-check\, and openssl (Git's) checks the signature.

.EXAMPLE
    .\tests\tooling-format-lint\editor-check.ps1
#>
[CmdletBinding()]
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$dir  = Join-Path $root 'build\tooling-editor-check'
New-Item -ItemType Directory -Force $dir | Out-Null
$src  = Join-Path $root 'samples\dashboard\layouts\overview.json'
$fail = 0

function Check([bool] $ok, [string] $what) {
    if ($ok) { Write-Host "PASS  $what" -ForegroundColor Green }
    else { Write-Host "FAIL  $what" -ForegroundColor Red; $script:fail++ }
}

function Edit([string] $doc, [string] $cmds, [string] $shot, [string[]] $extra = @()) {
    # The script's own switches by name: an array splat would hand them over as
    # plain strings, which preview.ps1 passes on to dil-preview.
    $pa = @('--edit-layout', $doc, '--edit-do', $cmds,
            '--zoom', '0.4', '--shot-delay', '7', '--shot', $shot, '--shot-window') + $extra
    $out = & (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root 'samples\dashboard') -NoBuild -NoFont @pa 2>&1 |
           ForEach-Object { "$_" }
    return ($out -join "`n")
}

# 1. The panel's operations.
$s1 = Join-Path $dir 'check1.json'
Copy-Item $src $s1 -Force
$log = Edit $s1 'select 1; set text=Hello editor; set color=#cc3333; id hello; select 0; add Rectangle; set color=#3366ff; set height=24; up; save' (Join-Path $dir 'check1.bmp')
$d = Get-Content $s1 -Raw | ConvertFrom-Json
Check ($d.children[0].text -eq 'Hello editor' -and $d.children[0].id -eq 'hello') 'set and id on the selected node'
Check ($d.children[3].type -eq 'Rectangle' -and $d.children[3].height -eq 24 -and $d.children[3].color -eq '#3366ff') 'add, set, and up'
Check ((Get-Content $s1 -Raw).IndexOf('"type"') -lt (Get-Content $s1 -Raw).IndexOf('"id"')) 'saved with type first'

# 2. The canvas: select, resize, move between containers, drop, undo, redo.
$log = Edit $s1 'click 105,822; drag 221,855,400,900; drag 213,315,600,1500; drop Text@300,1600; undo; redo; save' (Join-Path $dir 'check2.bmp')
$d = Get-Content $s1 -Raw | ConvertFrom-Json
Check ($d.children[3].width -gt 100 -and $d.children[3].height -gt 30) "the handle resized it ($($d.children[3].width) x $($d.children[3].height))"
Check (@($d.children | Where-Object { $_.id -eq 'visitors' }).Count -eq 1 -and @($d.children[1].children).Count -eq 3) 'a tile dragged out of the Grid into the Column'
Check ($d.children[-1].type -eq 'Text') 'a Text dropped from the palette, kept through undo and redo'

# 3. Problems, signing, and an action the document runs.
$s3 = Join-Path $dir 'check3.json'
Copy-Item $src $s3 -Force
$key = Join-Path $dir 'test-key.pem'
$ossl = 'C:\Program Files\Git\mingw64\bin\openssl.exe'
if (-not (Test-Path $key)) { & $ossl genpkey -algorithm ed25519 -out $key }
& $ossl pkey -in $key -pubout -out (Join-Path $dir 'test-key.pub')
$log = Edit $s3 "select 1; set color=#zz; undo; sign $key; interact" (Join-Path $dir 'check3.bmp') @('--tap-delay', '4', '--tap', '213,315')
Check ($log -match "problem: children\[0\]\.color: '#zz' is not a colour") 'a bad colour is a problem with its path'
Check ($log -match 'action accentBlue   from #visitors') 'a tap in "try it" runs the tile''s action'
$sig = [Convert]::FromBase64String((Get-Content "$s3.sig" -Raw).Trim())
[IO.File]::WriteAllBytes("$s3.sig.bin", $sig)
$v = & $ossl pkeyutl -verify -pubin -inkey (Join-Path $dir 'test-key.pub') -rawin -in $s3 -sigfile "$s3.sig.bin" 2>&1
Check ("$v" -match 'Verified Successfully') 'openssl verifies the signature'

Write-Host ''
if ($fail) { Write-Host "$fail check(s) failed" -ForegroundColor Red } else { Write-Host 'all checks passed' -ForegroundColor Green }
exit $fail
