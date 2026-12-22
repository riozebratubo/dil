<#
.SYNOPSIS
    dil::keepalive and the background helpers on a plugged-in phone: builds and
    installs keepalivetest (keepalivetest\), then checks, from logcat (tag "kat") and
    dumpsys:

      1. the service starts and is in the foreground, and its task runs once;
      2. a new picture in MediaStore runs the task again (the ContentObserver);
      3. the service comes back by itself after its process is killed
         (START_STICKY; the build is debuggable so run-as may kill it) --
         except on the ROMs that refuse such restarts to apps they do not
         know (MIUI/HyperOS does even with Autostart and the battery
         exemption granted): there a missing restart is a SKIP, unless
         -StrictRestart;
      4. battery_exempt() matches the phone's own whitelist, and vendor_screen()
         names a screen on a phone whose maker has one (Xiaomi, Huawei, Oppo,
         Vivo, Samsung...).

    The test picture goes into Pictures/keepalivetest and is deleted at the end;
    the app is uninstalled unless -Keep. Needs a phone (adb), so no runner calls
    it: tests\README.md lists it under "Run by hand".

.EXAMPLE
    .\dil\keepalive\test\keepalive-device-test.ps1
    .\dil\keepalive\test\keepalive-device-test.ps1 -Serial <serial> -NoBuild -Keep
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,
    [switch] $NoBuild,
    [switch] $Keep,
    [switch] $StrictRestart
)
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = (Resolve-Path (Join-Path $here '..\..\..')).Path
$pkg  = 'com.dil.keepalivetest'
$env:MSYS_NO_PATHCONV = '1'

function Phone { $a = @(); if ($Serial) { $a += @("-s", $Serial) }; & adb.exe @a @args }
function Shell([string] $cmd) { (Phone shell $cmd) -join "`n" }
function Kat { (Phone logcat -d -s kat:*) -join "`n" }
function ServicePid { $p = (Shell "pidof $pkg").Trim(); if ($p) { [int]($p -split '\s+')[0] } else { 0 } }
function Foreground { (Shell "dumpsys activity services $pkg") -match 'DilKeepAlive[\s\S]*isForeground=true' }
function WaitFor([scriptblock] $cond, [int] $seconds) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $end) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 500 }
    return $false
}
function Runs { ([regex]::Matches((Kat), 'task ran (\d+)') | ForEach-Object { [int]$_.Groups[1].Value } | Measure-Object -Maximum).Maximum }

$failed = @()
function Check([string] $name, [bool] $ok, [string] $detail = '') {
    if ($ok) { Write-Host "PASS   : $name" } else { Write-Host "FAIL!  : $name $detail"; $script:failed += $name }
}

$apk = Join-Path $root 'out\keepalivetest-debug.apk'
if (-not $NoBuild) {
    $out = & (Join-Path $root 'build.ps1') -Project (Join-Path $here 'keepalivetest') -Debug 2>&1
    if ($LASTEXITCODE -or -not (Test-Path $apk)) { $out | Select-Object -Last 30; throw 'keepalivetest did not build' }
}
Phone install -r -g $apk | Out-Null
if ($LASTEXITCODE) { throw "could not install $apk (MIUI: allow the install on the phone)" }

$picDir = '/sdcard/Pictures/keepalivetest'
$maker  = (Shell 'getprop ro.product.manufacturer').Trim().ToLower()
# The makers with a background-start screen of their own (DilBackground.java's table).
$vendorRom = $maker -match 'xiaomi|redmi|poco|huawei|honor|oppo|realme|oneplus|vivo|iqoo|samsung|asus|meizu|letv|htc'
try {
    # 1. Started, in the foreground, the task run once on start.
    Shell "am force-stop $pkg" | Out-Null
    Phone logcat -c
    Shell "monkey -p $pkg -c android.intent.category.LAUNCHER 1" | Out-Null
    $started = WaitFor { (Kat) -match 'helpers available=1 started=1' } 15
    Check 'the service starts' $started (Kat)
    Check 'it is a foreground service' (WaitFor { Foreground } 10)
    Check 'its task runs when it starts' (WaitFor { (Runs) -ge 1 } 10)

    # 2. A new picture runs the task again.
    Shell 'input keyevent KEYCODE_HOME' | Out-Null
    $before = Runs
    Shell "mkdir -p $picDir" | Out-Null
    Phone push (Join-Path $root 'tests\runtime-visuals\cases\images\photo.jpg') "$picDir/kat.jpg" 2>&1 | Out-Null
    Shell "am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE -d file://$picDir/kat.jpg" | Out-Null
    Check 'a new picture runs the task (app in the background)' (WaitFor { (Runs) -gt $before } 20) "runs before=$before now=$(Runs)"

    # 3. Killed, it comes back (the system restarts a sticky service; a few
    # seconds on stock Android).
    $pid1 = ServicePid
    Shell "run-as $pkg kill -9 $pid1" | Out-Null
    $back = WaitFor { $p = ServicePid; $p -ne 0 -and $p -ne $pid1 -and (Foreground) } 60
    if ($back -or $StrictRestart -or -not $vendorRom) {
        Check 'the service comes back after its process is killed' $back "old pid $pid1, now $(ServicePid)"
    } else {
        Write-Host "SKIP   : the service did not come back within 60 s: $maker's ROM refuses sticky restarts to this test app (-StrictRestart to fail)"
    }

    # 4. The helpers agree with the phone.
    $m = [regex]::Match((Kat), 'battery_exempt=(\d) vendor=(\S*)')
    $whitelisted = (Shell 'dumpsys deviceidle whitelist') -match [regex]::Escape($pkg)
    Check 'battery_exempt() matches the whitelist' ($m.Success -and (($m.Groups[1].Value -eq '1') -eq [bool]$whitelisted)) "app=$($m.Groups[1].Value) whitelist=$whitelisted"
    if ($vendorRom) { Check "vendor_screen() names $maker's screen" ($m.Groups[2].Value -ne '') "vendor='$($m.Groups[2].Value)'" }
    else { Write-Host "SKIP   : vendor_screen() ($maker has no known screen; it said '$($m.Groups[2].Value)')" }
}
finally {
    Shell "rm -rf $picDir" | Out-Null
    Shell "am broadcast -a android.intent.action.MEDIA_SCANNER_SCAN_FILE -d file://$picDir/kat.jpg" | Out-Null
    Shell "am force-stop $pkg" | Out-Null
    if (-not $Keep) { Phone uninstall $pkg | Out-Null }
}
if ($failed.Count) { Write-Host "keepalive (device): $($failed.Count) failed"; exit 1 }
Write-Host 'keepalive (device): all passed'
