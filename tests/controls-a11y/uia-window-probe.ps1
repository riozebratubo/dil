<#
.SYNOPSIS
    Asks UI Automation for a second Window's tree. Starts
    out\multiwin-win64\multiwin.exe, invokes its "Tool window" button through
    UIA (no real input), then reads the tool window's own UIA tree, and also
    opens the Popup over the main window and reads it (E1 on Windows).

    Runs under Windows PowerShell 5.1, which has the managed UIA client:
        powershell -NoProfile -File tests\controls-a11y\uia-window-probe.ps1
#>
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$exe  = Join-Path $root 'out\multiwin-win64\multiwin.exe'
if (-not (Test-Path $exe)) { throw "build it first: .\build.ps1 samples\multiwin -Platform windows" }

$A = [System.Windows.Automation.AutomationElement]
$T = [System.Windows.Automation.TreeScope]
$C = [System.Windows.Automation.Condition]

function Names($el) {
    $all = $el.FindAll($T::Descendants, $C::TrueCondition)
    $out = @()
    foreach ($e in $all) {
        $n = $e.Current.Name
        $t = $e.Current.LocalizedControlType
        if ($n) { $out += "$t '$n'" }
    }
    return $out
}

# A window of the process by name: a top-level one, or one owned by it, which
# UIA lists under its owner.
function Window-Named($procId, $name) {
    $isWin = New-Object System.Windows.Automation.PropertyCondition($A::ControlTypeProperty,
        [System.Windows.Automation.ControlType]::Window)
    for ($i = 0; $i -lt 50; $i++) {
        $cond = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $procId)
        foreach ($w in $A::RootElement.FindAll($T::Children, $cond)) {
            if ($w.Current.Name -eq $name) { return $w }
            foreach ($o in $w.FindAll($T::Descendants, $isWin)) {
                if ($o.Current.Name -eq $name) { return $o }
            }
        }
        Start-Sleep -Milliseconds 100
    }
    return $null
}

function Invoke-Named($el, $name) {
    $cond = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, $name)
    for ($i = 0; $i -lt 50; $i++) {
        $b = $el.FindFirst($T::Descendants, $cond)
        if ($b) {
            $p = $b.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
            $p.Invoke()
            return $true
        }
        Start-Sleep -Milliseconds 100
    }
    return $false
}

$p = Start-Process $exe -PassThru
try {
    $main = Window-Named $p.Id 'MultiWin'
    if (-not $main) { throw 'no MultiWin window' }
    "main window: $((Names $main).Count) named elements"

    if (-not (Invoke-Named $main 'Tool window')) { throw 'no Tool window button' }
    $tool = Window-Named $p.Id 'Tool window'
    if (-not $tool) { throw 'the tool window did not appear' }
    Start-Sleep -Milliseconds 500
    $names = Names $tool
    "tool window:"
    $names | ForEach-Object { "  $_" }
    $want = @("button 'Close'")
    $miss = @($want | Where-Object { $names -notcontains $_ })
    if ($miss.Count) { "FAIL: missing $($miss -join ', ')"; $code = 1 } else { "PASS: the tool window has its own UIA tree"; $code = 0 }

    # E1 on Windows: a menu -- shown in an OS window of its own -- is read in the
    # main window's tree, after the page, at the menu window's place on screen.
    $before = @(Names $main)
    if (Invoke-Named $main 'Menu') {
        Start-Sleep -Milliseconds 700
        $after = @(Names $main)
        $new = @($after | Where-Object { $before -notcontains $_ })
        "main window with the menu open, new: $($new.Count)"
        $new | ForEach-Object { "  $_" }
        if ($new.Count -eq 0) { "FAIL: the open menu is not in the main window's tree"; $code = 1 }
        else {
            $cond = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, ($new[0] -replace "^[^']*'|'$", ''))
            $el = $main.FindFirst($T::Descendants, $cond)
            "  first item's box: $($el.Current.BoundingRectangle)"
        }
    }
} finally {
    Stop-Process -Id $p.Id -ErrorAction SilentlyContinue
}
exit $code
