<#
.SYNOPSIS
    Builds samples\complextext for Android with each combination of the opt-in text
    features and prints the stripped libmain.so size of each, so the cost of every
    option is a measured number. Restores the sample's CMakeLists.txt afterwards.
#>
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$cm = Join-Path $root 'samples\complextext\CMakeLists.txt'
$orig = Get-Content $cm -Raw
$variants = [ordered]@{
    'none'              = ''
    'bidi'              = 'TEXT bidi'
    'bidi+shaping'      = 'TEXT bidi shaping'
    'bidi+shaping+emoji' = 'TEXT bidi shaping emoji'
    'locales(6)'        = 'LOCALES de fr ar-EG hi fa ja'
    'hyph(en)'          = 'HYPHENATION en'
    'hyph(de)'          = 'HYPHENATION de'
}
try {
    foreach ($k in $variants.Keys) {
        $new = $orig -replace '(?s)    TEXT .*\)\s*$', ("    " + $variants[$k] + ")`n")
        Set-Content $cm $new -NoNewline
        $out = & (Join-Path $root 'build.ps1') -Project (Join-Path $root 'samples\complextext') 2>&1 | Select-String 'libmain.so \(stripped\)'
        "{0,-20} {1}" -f $k, ($out -replace '\s+', ' ')
    }
} finally {
    Set-Content $cm $orig -NoNewline
}
