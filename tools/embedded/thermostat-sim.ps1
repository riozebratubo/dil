<#
.SYNOPSIS
    Builds samples\thermostat for the simulator board and runs it: an embedded
    app on the PC, in a window standing in for the panel.

.DESCRIPTION
    Configures build\thermostat-sim with -DDIL_SOFT=ON (the software renderer)
    and BOARD sim, builds it, and starts it with whatever follows -- the
    simulator's own options (dil\embedded\dil_board_sim.cpp):

        --rotate 90|180|270 (a framebuffer panel mounted turned)
        --panel 320x240   --dpi 160   --format 565|8888   --bands N (0: a framebuffer)
        --budget BYTES    --zoom Z    --mouse
        --click X,Y ...   --shot FILE.bmp   --hidden

    -Bake runs it once unseen, writes its glyphs to build\thermostat-glyphs.bin
    (font::write_baked) and builds again with them carried in the program; the
    device builds pick the same file up.

    -FontBaked builds it with no font files and no TrueType code in it, only the
    baked glyphs (in build\thermostat-sim-baked): what a microcontroller is
    given. With -Check its pictures are also held against the ordinary build's.

    -Check runs it unattended instead: once drawn in bands and once into a
    framebuffer, which must come to the same pixels, and once with taps on "+"
    and on the Away switch; the pictures land in build\thermostat-sim as PNGs.

.EXAMPLE
    .\tools\embedded\thermostat-sim.ps1
    .\tools\embedded\thermostat-sim.ps1 --panel 480x320 --bands 0 --format 8888
    .\tools\embedded\thermostat-sim.ps1 -Check
#>
param(
    [switch] $Check,
    [switch] $Bake,
    [switch] $FontBaked,
    [Parameter(ValueFromRemainingArguments = $true)] [string[]] $SimArgs
)
$ErrorActionPreference = 'Stop'

$root    = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$vswhere = "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe"
$vs      = & $vswhere -latest -products * -property installationPath
$cmake   = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
$work    = Join-Path $root $(if ($FontBaked) { 'build\thermostat-sim-baked' } else { 'build\thermostat-sim' })
$exe     = Join-Path $work 'Release\thermostat.exe'

$glyphs  = Join-Path $root 'build\thermostat-glyphs.bin'

$ErrorActionPreference = 'Continue'
function Build-Sim {
    $cfg = & $cmake -S (Join-Path $root 'samples\thermostat') -B $work -A x64 -DDIL_PREBUILT_DILC=ON -DDIL_SOFT=ON -DDIL_BOARD=sim "-DTHERMOSTAT_FONT_BAKED=$(if ($FontBaked) { 'ON' } else { 'OFF' })" "-DTHERMOSTAT_BAKE_IMAGES=$(if ($FontBaked) { 'ON' } else { 'OFF' })" "-DTHERMOSTAT_GLYPHS=$($glyphs -replace '\\', '/')" 2>&1
    if ($LASTEXITCODE -ne 0) { $cfg | ForEach-Object { Write-Host "$_" }; throw 'thermostat-sim.ps1: the configure failed' }
    $out = & $cmake --build $work --config Release --parallel -- /nologo /verbosity:minimal 2>&1
    if ($LASTEXITCODE -ne 0) {
        $out | Where-Object { "$_" -match 'error C|error LNK|fatal error|error MSB' } | Select-Object -First 40 | ForEach-Object { Write-Host "$_" }
        throw 'thermostat-sim.ps1: the build failed'
    }
}
Build-Sim

if ($Bake) {
    # The app run once, unseen, and its glyphs written out -- every character its
    # faces have, at every size it drew -- then built again with them in it.
    $p = Start-Process -FilePath $exe -ArgumentList @('--panel', '320x240', '--hidden', '--click', '290,90', '--click', '40,205', '--bake-glyphs', $glyphs,
                                                      '--shot', (Join-Path $work 'bake.bmp')) -NoNewWindow -PassThru -Wait
    if (-not (Test-Path $glyphs)) { throw 'thermostat-sim.ps1: the glyphs were not written' }
    "glyphs baked: $glyphs, $((Get-Item $glyphs).Length) bytes"
    Build-Sim
}

if (-not $Check) {
    if (-not $SimArgs) { $SimArgs = @('--panel', '320x240') }
    & $exe @SimArgs
    exit $LASTEXITCODE
}

# One run, ended if it has not ended itself in 20 seconds; its output shown.
function Invoke-Sim([string[]] $a) {
    $o = Join-Path $work 'run.txt'; $e = Join-Path $work 'err.txt'
    $p = Start-Process -FilePath $exe -ArgumentList $a -NoNewWindow -PassThru -RedirectStandardOutput $o -RedirectStandardError $e
    $null = $p.Handle   # (kept, or the exit code is not there to read afterwards)
    if (-not $p.WaitForExit(20000)) { $p.Kill(); Write-Host "  TIMED OUT: $a"; return $false }
    Get-Content $o, $e | ForEach-Object { Write-Host "  $_" }
    if ($p.ExitCode -ne 0) { Write-Host "  FAIL: ended with $($p.ExitCode): $a"; return $false }
    return $true
}

# (no picture of an earlier run to be taken for this one's)
Get-ChildItem $work -Filter *.bmp | Remove-Item
$ok = $true
$ok = (Invoke-Sim @('--panel', '320x240', '--bands', '20', '--hidden', '--shot', (Join-Path $work 'bands.bmp'))) -and $ok
$ok = (Invoke-Sim @('--panel', '320x240', '--bands', '0', '--hidden', '--shot', (Join-Path $work 'fb.bmp'))) -and $ok
$ok = (Invoke-Sim @('--panel', '320x240', '--bands', '20', '--hidden', '--click', '290,90', '--click', '290,90',
                    '--click', '40,205', '--shot', (Join-Path $work 'clicked.bmp'))) -and $ok
# a panel mounted turned: the same picture, turned, and a tap landing where it should
foreach ($r in 90, 180, 270) {
    $panel = if ($r -eq 180) { '320x240' } else { '240x320' }
    $ok = (Invoke-Sim @('--panel', $panel, '--bands', '0', '--rotate', "$r", '--hidden', '--shot', (Join-Path $work "turned$r.bmp"))) -and $ok
}
$ok = (Invoke-Sim @('--panel', '240x320', '--bands', '0', '--rotate', '90', '--hidden', '--click', '150,290', '--click', '150,290',
                    '--click', '35,40', '--shot', (Join-Path $work 'turned-clicked.bmp'))) -and $ok
# with glyphs made ahead of time, and made here: the same picture. (A build with
# no fonts in it can make none: its pictures are held against the other build's.)
$plain = Join-Path $root 'build\thermostat-sim'
if ($FontBaked) {
    foreach ($n in 'fb', 'clicked') {
        if (-not (Test-Path (Join-Path $plain "$n.bmp"))) { throw 'thermostat-sim.ps1: -FontBaked -Check compares with the pictures of a -Check without it: run that first' }
    }
    Copy-Item (Join-Path $plain 'fb.bmp') (Join-Path $work 'unbaked.bmp')
    Copy-Item (Join-Path $plain 'clicked.bmp') (Join-Path $work 'unbaked-clicked.bmp')
} else {
    $ok = (Invoke-Sim @('--panel', '320x240', '--bands', '0', '--hidden', '--bake-glyphs', (Join-Path $work 'again.bin'),
                        '--shot', (Join-Path $work 'unbaked.bmp'))) -and $ok
    Copy-Item (Join-Path $work 'clicked.bmp') (Join-Path $work 'unbaked-clicked.bmp')
}
if (-not $ok) { exit 1 }

$py = @'
import sys
from PIL import Image
d = sys.argv[1]
pics = {n: Image.open(f"{d}/{n}.bmp").convert("RGB") for n in ("bands", "fb", "clicked")}
for n, im in pics.items():
    im.save(f"{d}/{n}.png")
same = pics["bands"].tobytes() == pics["fb"].tobytes()
moved = pics["bands"].tobytes() != pics["clicked"].tobytes()
print("  in bands and into a framebuffer: the same pixels" if same else "  FAIL: bands and framebuffer differ")
print("  the taps changed the screen" if moved else "  FAIL: the taps changed nothing")
ok = same and moved
for r in (90, 180, 270):
    back = Image.open(f"{d}/turned{r}.bmp").convert("RGB").rotate(r, expand=True)
    back.save(f"{d}/turned{r}-back.png")
    t = back.size == pics["fb"].size and back.tobytes() == pics["fb"].tobytes()
    print(f"  a panel turned {r}: the same picture, turned" if t else f"  FAIL: turned {r} is another picture")
    ok = ok and t
back = Image.open(f"{d}/turned-clicked.bmp").convert("RGB").rotate(90, expand=True)
t = back.tobytes() == pics["clicked"].tobytes()
print("  taps on a turned panel land where they do on a straight one" if t else "  FAIL: taps on a turned panel went elsewhere")
u = (Image.open(f"{d}/unbaked.bmp").convert("RGB").tobytes() == pics["fb"].tobytes()
     and Image.open(f"{d}/unbaked-clicked.bmp").convert("RGB").tobytes() == pics["clicked"].tobytes())
print("  glyphs made ahead of time or here: the same pixels" if u else "  FAIL: baked glyphs draw another picture")
sys.exit(0 if ok and t and u else 1)
'@
$script = Join-Path $work 'check.py'
Set-Content -Path $script -Value $py -Encoding UTF8
& python $script $work
$code = $LASTEXITCODE
"pictures: $work"
exit $code
