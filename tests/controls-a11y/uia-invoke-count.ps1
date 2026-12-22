# Diagnostic: how many taps one UIA Invoke makes in multiwin ("Grow" adds 100
# to the tool window's width per tap). Windows PowerShell 5.1:
#   powershell -NoProfile -File tests\controls-a11y\uia-invoke-count.ps1
$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$A = [System.Windows.Automation.AutomationElement]
$T = [System.Windows.Automation.TreeScope]
$p = Start-Process (Join-Path $root 'out\multiwin-win64\multiwin.exe') -ArgumentList '--log' -PassThru
try {
    Start-Sleep -Seconds 2
    $cond = New-Object System.Windows.Automation.PropertyCondition($A::ProcessIdProperty, $p.Id)
    $main = $A::RootElement.FindFirst($T::Children, $cond)
    $label = { ($main.FindAll($T::Descendants, [System.Windows.Automation.Condition]::TrueCondition) |
                Where-Object { $_.Current.Name -like 'tool window at*' } | Select-Object -First 1).Current.Name }
    "before: $(& $label)"
    $nc = New-Object System.Windows.Automation.PropertyCondition($A::NameProperty, 'Grow')
    $g = $main.FindFirst($T::Descendants, $nc).GetCurrentPattern([System.Windows.Automation.InvokePattern]::Pattern)
    $g.Invoke(); Start-Sleep -Milliseconds 700; "after 1: $(& $label)"; $g.Invoke()
    Start-Sleep -Seconds 2
    "after one Invoke: $(& $label)"
} finally { Stop-Process -Id $p.Id -ErrorAction SilentlyContinue }
