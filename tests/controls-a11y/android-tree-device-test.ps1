<#
.SYNOPSIS
    DIL's Android accessibility bridge (dil/support/android/dil/DilAccessView.java)
    on a plugged-in phone: builds and installs samples/a11yguide, turns on
    Android's Accessibility Menu (a real accessibility service that changes
    nothing about touch), and checks that `uiautomator dump` finds DIL's
    controls under the bridge's view -- named nodes, not just the window's
    own. Puts the phone's accessibility settings back as they were.

    It guards the host node: built bare, it was an invisible node with no
    parent, and services skip an invisible node and everything under it, so
    TalkBack reached no DIL control at all (2026-10-29).

    Needs a phone (adb), so no runner calls it: tests\README.md lists it under
    "Run by hand".

.EXAMPLE
    .\tests\controls-a11y\android-tree-device-test.ps1
    .\tests\controls-a11y\android-tree-device-test.ps1 -Serial <serial> -NoBuild
    .\tests\controls-a11y\android-tree-device-test.ps1 -Package org.example.app -NoInstall   # a DIL app already installed

    MIUI asks on the phone before a new app is installed: allow it, or point
    -Package at a DIL app built with ACCESSIBILITY that is already there.
#>
[CmdletBinding()]
param(
    [string] $Serial = $env:ANDROID_SERIAL,
    [switch] $NoBuild,
    [switch] $NoInstall,
    [string] $Package = 'com.example.dil.a11yguide'
)
$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$pkg  = $Package
$menu = 'com.android.systemui.accessibility.accessibilitymenu/com.android.systemui.accessibility.accessibilitymenu.AccessibilityMenuService'
$env:MSYS_NO_PATHCONV = '1'

function Phone { $a = @(); if ($Serial) { $a += @('-s', $Serial) }; & adb.exe @a @args }
function Shell([string] $cmd) { ((Phone shell $cmd) -join "`n").Trim() }

if (-not $NoInstall) {
    $apk = Join-Path $root 'out\a11yguide.apk'
    if (-not $NoBuild) {
        $out = & (Join-Path $root 'build.ps1') -Project (Join-Path $root 'samples\a11yguide') 2>&1
        if ($LASTEXITCODE -or -not (Test-Path $apk)) { $out | Select-Object -Last 30; throw 'a11yguide did not build' }
    }
    Phone install -r $apk | Out-Null
    if ($LASTEXITCODE) { throw "could not install $apk (MIUI: allow the install on the phone, or use -Package with -NoInstall)" }
}
if (-not ((Shell 'pm list packages') -match 'accessibilitymenu')) {
    Write-Host 'SKIP   : this phone has no Accessibility Menu to turn on'
    exit 0
}

$services = Shell 'settings get secure enabled_accessibility_services'
$enabled  = Shell 'settings get secure accessibility_enabled'
$failed = 0
try {
    Shell "settings put secure enabled_accessibility_services $menu" | Out-Null
    Shell 'settings put secure accessibility_enabled 1' | Out-Null
    Start-Sleep -Seconds 3
    Shell "am force-stop $pkg" | Out-Null
    Shell "monkey -p $pkg -c android.intent.category.LAUNCHER 1" | Out-Null
    Start-Sleep -Seconds 4
    Shell 'uiautomator dump /sdcard/dil-a11y.xml' | Out-Null
    $xml   = Shell 'cat /sdcard/dil-a11y.xml'
    $nodes = ([regex]::Matches($xml, "<node[^>]*package=`"$pkg`"")).Count
    $named = ([regex]::Matches($xml, "package=`"$pkg`"[^>]*?(text|content-desc)=`"[^`"]+`"|(text|content-desc)=`"[^`"]+`"[^>]*package=`"$pkg`"")).Count
    if ($nodes -gt 6 -and $named -gt 0) { Write-Host "PASS   : the bridge exposes DIL's controls ($nodes nodes, $named named)" }
    else { Write-Host "FAIL!  : only $nodes nodes ($named named): the bridge's tree is not reachable"; $failed = 1 }
}
finally {
    Shell 'rm -f /sdcard/dil-a11y.xml' | Out-Null
    if ($services -eq 'null' -or $services -eq '') { Shell 'settings delete secure enabled_accessibility_services' | Out-Null }
    else { Shell "settings put secure enabled_accessibility_services $services" | Out-Null }
    Shell "settings put secure accessibility_enabled $(if ($enabled -eq 'null' -or $enabled -eq '') { '0' } else { $enabled })" | Out-Null
    Shell "am force-stop $pkg" | Out-Null
}
exit $failed
