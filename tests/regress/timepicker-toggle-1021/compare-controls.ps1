<#
.SYNOPSIS
    Which controls the 2026-10-21 dilc fix (an implicit-size read also depends
    on the counts of the if/for blocks under the element) changes: compiles
    every control of every style with dilc-old.exe and dilc-new.exe and lists
    the generated files that differ, with the binding comments of the masks
    that changed.

.EXAMPLE
    .\tests\regress\timepicker-toggle-1021\compare-controls.ps1
#>
$ErrorActionPreference = 'Stop'
$here = $PSScriptRoot
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $here))
$ctlRoot = Join-Path $root 'dil\controls'
$work = Join-Path $root 'build\compare-controls-1021'
if (Test-Path $work) { Remove-Item $work -Recurse -Force }

$styles = 'material', 'materialyou', 'material2', 'fluent', 'cupertino', 'simple'
$changed = @{}
foreach ($style in $styles) {
    $ctl   = @(Get-ChildItem (Join-Path $ctlRoot $style) -Filter '*.dil')
    $named = $ctl | ForEach-Object { $_.Name }
    $ctl  += Get-ChildItem (Join-Path $ctlRoot 'common') -Filter '*.dil' |
                 Where-Object { $named -notcontains $_.Name }
    foreach ($which in 'old', 'new') {
        $out = Join-Path $work "$style-$which"
        New-Item -ItemType Directory -Force -Path $out | Out-Null
        $exe = Join-Path $here "dilc-$which.exe"
        foreach ($f in $ctl) {
            & $exe $f.FullName -o $out --controls $ctlRoot --style $style 2>&1 | Out-Null
        }
    }
    foreach ($f in Get-ChildItem (Join-Path $work "$style-old") -Filter '*.dil.cpp') {
        $new = Join-Path (Join-Path $work "$style-new") $f.Name
        # The #line directives name the output folder, which differs by design.
        $a = Get-Content $f.FullName | Where-Object { $_ -notmatch '^#line ' }
        $b = Get-Content $new | Where-Object { $_ -notmatch '^#line ' }
        $diff = Compare-Object $a $b
        if ($diff) {
            # The mask lines name the slot they belong to in a trailing comment.
            $what = $diff | Where-Object { $_.SideIndicator -eq '=>' -and $_.InputObject -match 'kM\d+\[' } |
                        ForEach-Object { if ($_.InputObject -match '//\s*(.*)$') { $Matches[1] } }
            $key = $f.Name
            if (-not $changed.ContainsKey($key)) { $changed[$key] = @{ styles = @(); what = @() } }
            $changed[$key].styles += $style
            $changed[$key].what   += $what
        }
    }
}
foreach ($k in ($changed.Keys | Sort-Object)) {
    "{0}  [{1}]" -f $k, (($changed[$k].styles | Select-Object -Unique) -join ', ')
    $changed[$k].what | Select-Object -Unique | ForEach-Object { "    $_" }
}
"{0} generated file(s) differ" -f $changed.Count
