<#
.SYNOPSIS
    The exe beside the APK, for every app built both ways:
    what the phone ships against what Windows ships, in bytes.

.DESCRIPTION
    APK: out\<app>.apk. Windows: the exe (assets embedded), the DLLs beside it
    (pdfium.dll). Reads what is built; builds nothing.
    `tools\size-report.ps1 -Windows` runs this.
#>
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$rows = foreach ($dir in (Get-ChildItem (Join-Path $root 'out') -Directory -Filter '*-win64')) {
    $label = $dir.Name -replace '-win64$', ''
    $exe   = Get-ChildItem $dir.FullName -Filter '*.exe' | Select-Object -First 1
    $dlls  = (Get-ChildItem $dir.FullName -Filter '*.dll' | Measure-Object Length -Sum).Sum
    $apk   = Join-Path $root "out\$label.apk"
    [pscustomobject]@{
        App  = $label
        Apk  = if (Test-Path $apk) { (Get-Item $apk).Length } else { $null }
        Exe  = $exe.Length
        Dlls = [long]$dlls
    }
}
'{0,-24} {1,12} {2,12} {3,12}' -f 'app', 'APK', 'exe', 'DLLs'
foreach ($r in ($rows | Sort-Object App)) {
    '{0,-24} {1,12:N0} {2,12:N0} {3,12:N0}' -f $r.App, $r.Apk, $r.Exe, $r.Dlls
}
