<#
.SYNOPSIS
    Builds tests\text-layout\sizeprobe for Android once per variant
    and prints the stripped libmain.so of each: what localeCompare (the root
    collation), a language's tailoring, normalize() and toLocaleUpperCase() cost.
    Restores the probe's files afterwards.

.EXAMPLE
    .\tests\text-layout\i18n-size-variants.ps1
#>
$ErrorActionPreference = 'Stop'
$root  = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$probe = Join-Path $PSScriptRoot 'textsizeprobe'
$cm    = Join-Path $probe 'CMakeLists.txt'
$dil   = Join-Path $probe 'probe.dil'
$origCm = Get-Content $cm -Raw

$plain   = 'Probe : Item { id: root; property string a: "x"; property string b: "y"; Text { text: root.a + root.b } }'
$compare = 'Probe : Item { id: root; property string a: "x"; property string b: "y"; Text { text: "{root.a.localeCompare(root.b)}" } }'
$norm    = 'Probe : Item { id: root; property string a: "x"; Text { text: root.a.normalize("NFD") } }'
$upper   = 'Probe : Item { id: root; property string a: "x"; Text { text: root.a.toLocaleUpperCase() } }'

$variants = [ordered]@{
    'plain'                    = @($plain, '')
    'localeCompare (root)'     = @($compare, '')
    'LOCALES sv (no compare)'  = @($plain, 'LOCALES sv')
    'LOCALES sv + compare'     = @($compare, 'LOCALES sv')
    'LOCALES de + compare'     = @($compare, 'LOCALES de')
    'LOCALES hu + compare'     = @($compare, 'LOCALES hu')
    'LOCALES ar + compare'     = @($compare, 'LOCALES ar')
    'normalize()'              = @($norm, '')
    'toLocaleUpperCase()'      = @($upper, '')
}
$rows = @()
try {
    foreach ($k in $variants.Keys) {
        Set-Content $dil $variants[$k][0]
        $new = $origCm -replace '(?s)    \)\s*$', ("    " + $variants[$k][1] + ")`n")
        Set-Content $cm $new -NoNewline
        $out = & (Join-Path $root 'build.ps1') -Project $probe *>&1
        $line = $out | Select-String 'libmain.so \(stripped\)'
        if (-not $line) { $out | Select-String 'error' | Select-Object -First 5 | ForEach-Object { "$_" }; throw "$k did not build" }
        $bytes = [int64](("$line" -replace '[^0-9]', ''))
        $rows += [pscustomobject]@{ Variant = $k; Bytes = $bytes }
        "{0,-26} {1,10:N0}" -f $k, $bytes
    }
} finally {
    Set-Content $cm $origCm -NoNewline
    Set-Content $dil $plain
}
""
$base = $rows[0].Bytes
foreach ($r in $rows) { "{0,-26} {1,10:N0}  {2,9:N0}" -f $r.Variant, $r.Bytes, ($r.Bytes - $base) }
