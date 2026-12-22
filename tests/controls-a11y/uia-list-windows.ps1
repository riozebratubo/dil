# Diagnostic for uia-window-probe.ps1: after invoking "Tool window" in multiwin,
# lists every top-level UIA element of the process and the HWNDs Win32 knows.
# Windows PowerShell 5.1: powershell -NoProfile -File tests\controls-a11y\uia-list-windows.ps1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$A = [System.Windows.Automation.AutomationElement]
$T = [System.Windows.Automation.TreeScope]
$p = Start-Process (Join-Path $root 'out\multiwin-win64\multiwin.exe') -PassThru
try {
    Start-Sleep -Seconds 2
    $cond = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $p.Id)
    $main = $A::RootElement.FindFirst($T::Children, $cond)
    "main: '$($main.Current.Name)'"
    $nc = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, 'Tool window')
    $b = $main.FindFirst($T::Descendants, $nc)
    "button: $($b.Current.Name) at $($b.Current.BoundingRectangle)"
    $tapLabel = { ($main.FindAll($T::Descendants, [System.Windows.Automation.Condition]::TrueCondition) |
                   Where-Object { $_.Current.Name -like 'taps *' } | Select-Object -First 1).Current.Name }
    "before: $(& $tapLabel)"
    $b.GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern).Invoke()
    Start-Sleep -Seconds 2
    "after:  $(& $tapLabel)"
    foreach ($w in $A::RootElement.FindAll($T::Children, $cond)) {
        "top-level: '$($w.Current.Name)' class '$($w.Current.ClassName)' hwnd $($w.Current.NativeWindowHandle)"
    }
    $log = Join-Path $env:LOCALAPPDATA 'multiwin\logs\multiwin.log'
    if (Test-Path $log) { Get-Content $log -Tail 8 }
} finally { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue }
