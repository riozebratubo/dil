<#
.SYNOPSIS
    W7/W9's UI Automation smoke driver: launches a built app, walks its UIA tree
    from outside the process (the .NET UIAutomationClient, i.e. what Inspect and
    Narrator use), invokes a button and checks the app reacted.

    Works on a locked desktop: UIA is cross-process COM, not input.

.EXAMPLE
    tools\windows\uia-smoke.ps1
    tools\windows\uia-smoke.ps1 -App blank -Button 'Tap me'
#>
param(
    [string] $App = 'blank',
    # an exe anywhere (rdil's), instead of out\<App>-win64's
    [string] $ExePath = '',
    [string] $Button = 'Tap me',
    [string] $ExpectAfter = 'Tapped 1 time(s)'
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$exe  = if ($ExePath) { Get-Item $ExePath } else { Get-ChildItem (Join-Path $root "out\$App-win64") -Filter '*.exe' | Select-Object -First 1 }
if (-not $exe) { throw "build $App for Windows first" }
$id = [IO.Path]::GetFileNameWithoutExtension($exe.Name)
Add-Type -AssemblyName UIAutomationClient, UIAutomationTypes

Remove-Item (Join-Path $env:LOCALAPPDATA "$id\files\dil.settings") -ErrorAction SilentlyContinue
$p = Start-Process $exe.FullName -PassThru
$ok = $true
function Check($cond, $pass, $fail) { if ($cond) { "PASS  $pass" } else { "FAIL  $fail"; $script:ok = $false } }
try {
    for ($i = 0; $i -lt 100 -and $p.MainWindowHandle -eq 0; ++$i) { Start-Sleep -Milliseconds 100; $p.Refresh() }
    Start-Sleep -Milliseconds 800
    $win = [Windows.Automation.AutomationElement]::FromHandle($p.MainWindowHandle)

    function Dump($el, $depth) {
        $walker = [Windows.Automation.TreeWalker]::ControlViewWalker
        $c = $walker.GetFirstChild($el)
        while ($c -ne $null) {
            $r = $c.Current.BoundingRectangle
            ('{0}{1} "{2}" [{3}] {4:N0},{5:N0} {6:N0}x{7:N0}{8}' -f ('  ' * $depth), $c.Current.ControlType.ProgrammaticName.Replace('ControlType.', ''),
                $c.Current.Name, $c.Current.AutomationId, $r.X, $r.Y, $r.Width, $r.Height, $(if ($c.Current.IsEnabled) { '' } else { ' (disabled)' }))
            Dump $c ($depth + 1)
            $c = $walker.GetNextSibling($c)
        }
    }
    'the tree:'
    Dump $win 1

    $cond = New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::NameProperty, $Button)
    $btn = $win.FindFirst([Windows.Automation.TreeScope]::Descendants, $cond)
    Check ($btn -ne $null) "found '$Button' by name" "no element named '$Button'"
    if ($btn) {
        Check ($btn.Current.ControlType -eq [Windows.Automation.ControlType]::Button) 'it is a Button' "it is a $($btn.Current.ControlType.ProgrammaticName)"
        Check ($btn.Current.BoundingRectangle.Width -gt 10) 'it has a real bounding box' 'its bounding box is empty'
        $pattern = $null
        Check ($btn.TryGetCurrentPattern([Windows.Automation.InvokePattern]::Pattern, [ref]$pattern)) 'it offers the Invoke pattern' 'it offers no Invoke pattern'
        if ($pattern) {
            $pattern.Invoke()
            Start-Sleep -Milliseconds 800
            $cond2 = New-Object Windows.Automation.PropertyCondition([Windows.Automation.AutomationElement]::NameProperty, $ExpectAfter)
            $after = $win.FindFirst([Windows.Automation.TreeScope]::Descendants, $cond2)
            Check ($after -ne $null) "Invoke pressed it: it now reads '$ExpectAfter'" "after Invoke nothing reads '$ExpectAfter'"
        }
    }
}
finally {
    [void]$p.CloseMainWindow(); [void]$p.WaitForExit(5000); if (-not $p.HasExited) { $p.Kill() }
}
if (-not $ok) { exit 1 }
