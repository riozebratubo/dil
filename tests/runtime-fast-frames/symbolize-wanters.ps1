<#
.SYNOPSIS
    2026-10-20: names the "next asked" stacks a DIL_FRAMES=2 run of a Windows
    -Debug build logged (dil_app_win32.cpp's want probe): sums each stack's
    count over the log lines after -Skip, and symbolizes its four offsets with
    VS's llvm-symbolizer against the exe's PDB.

.EXAMPLE
    .\tests\runtime-fast-frames\symbolize-wanters.ps1 -Exe an app's files -Skip 1200
#>
param(
    [Parameter(Mandatory)][string]$Exe,
    # the app's log: %LOCALAPPDATA%\<App>\logs\<app>.log
    [Parameter(Mandatory)][string]$Log,
    [int]$Skip = 0,
    [int]$Top = 8
)
$sym = 'C:\Program Files\Microsoft Visual Studio\18\Community\VC\Tools\Llvm\bin\llvm-symbolizer.exe'
$tot = @{}
foreach ($l in Get-Content $Log | Select-Object -Skip $Skip) {
    if ($l -match 'next asked (\d+) x by exe\+(0x[0-9a-f]+) < (0x[0-9a-f]+) < (0x[0-9a-f]+) < (0x[0-9a-f]+)') {
        $key = "$($Matches[2]) $($Matches[3]) $($Matches[4]) $($Matches[5])"
        $tot[$key] += [int]$Matches[1]
    }
}
$names = @{}
function Name([string]$off) {
    if (-not $names.ContainsKey($off)) {
        $r = & $sym --obj=$Exe --relative-address $off 2>$null | Select-Object -First 2
        $names[$off] = "$($r[0])  $($r[1])"
    }
    $names[$off]
}
$tot.GetEnumerator() | Sort-Object Value -Descending | Select-Object -First $Top | ForEach-Object {
    "{0,6} x" -f $_.Value
    foreach ($o in $_.Key.Split(' ')) { "         " + (Name $o) }
}
