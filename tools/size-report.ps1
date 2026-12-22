<#
.SYNOPSIS
    Where the bytes went: ELF section sizes, a per-feature table, the C++
    runtime's share, the largest symbols, and the APK's entries.

.DESCRIPTION
    The per-feature table (v11 stage 4) groups every defined symbol in the
    unstripped .so by the source file its debug information names, then maps
    the file to a DIL feature: a runtime translation unit, a generated screen,
    the renderer, the host. -flto=full inlines freely, so a symbol is charged
    to the file its *definition* is in, and what LTO merged without a file of
    its own shows up as "unattributed".

    -Baseline names an older unstripped libmain.so; the table then shows each
    feature before, after and the difference.

.EXAMPLE
    .\tools\size-report.ps1
    .\tools\size-report.ps1 -Top 40
    .\tools\size-report.ps1 -Baseline build\size-baseline\libmain-before-stage4.so
#>
[CmdletBinding()]
param(
    [string] $Abi = 'arm64-v8a',
    [int]    $Top = 25,
    [string] $So,
    [string] $Baseline,
    [string] $Apk,

    # The Windows exes beside the APKs (tools\windows\size-table.ps1), and nothing else.
    [switch] $Windows
)

$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent

if ($Windows) {
    & (Join-Path $root 'tools\windows\size-table.ps1')
    return
}

$sdk = $env:ANDROID_SDK_ROOT
if (-not $sdk) { $sdk = $env:ANDROID_HOME }
if (-not $sdk) { $sdk = Join-Path $env:LOCALAPPDATA 'Android\Sdk' }

$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory |
    Sort-Object { [version]$_.Name } | Select-Object -Last 1 -ExpandProperty FullName
$llvmBin = Join-Path $ndk 'toolchains\llvm\prebuilt\windows-x86_64\bin'
$nm = Join-Path $llvmBin 'llvm-nm.exe'

if (-not $So)  { $So  = Join-Path $root "build\$Abi\libmain.so" }
if (-not $Apk) { $Apk = Join-Path $root 'out\demo.apk' }
if (-not (Test-Path $So)) { throw "not built yet: $So" }

Write-Host "=== ELF sections (stripped view) ===" -ForegroundColor Cyan
& (Join-Path $llvmBin 'llvm-size.exe') -A -d $So |
    Where-Object { $_ -match '^\s*\.' } |
    ForEach-Object {
        $p = ($_ -split '\s+') | Where-Object { $_ }
        if ($p.Count -ge 2 -and [int]$p[1] -gt 0) {
            '{0,-24} {1,10:N0}' -f $p[0], [int]$p[1]
        }
    }

#------------------------------------------------------------------------------
# Features
#------------------------------------------------------------------------------
#
# The controls library's own file names, so a generated control is told apart
# from a generated screen.
$controlStems = @{}
foreach ($d in 'common', 'material', 'simple') {
    $dir = Join-Path $root "dil\controls\$d"
    if (Test-Path $dir) {
        Get-ChildItem $dir -Filter *.dil | ForEach-Object { $controlStems[$_.BaseName] = $true }
    }
}

# dil/runtime/<file> -> feature. First match wins; a file named nowhere here
# is reported under its own name, so a new one is never silently hidden.
$runtimeFeatures = [ordered]@{
    'animation'                        = '^dil_(anim.*|animation|easing|behavior)$'
    'layouts (Row/Column/Grid/Flow/Stack)' = '^dil_(row|grid|flow|stack)$'
    'input and pointer handlers'       = '^dil_(input|focus|tap|drag|drop|pinch|wheel|mousearea|handlers|keycodes)$'
    'text, rich text and text input'   = '^dil_(textinput|textbuffer|text_edit|rich|rich_parse|fontelems|validator)$'
    'images and decoders'              = '^dil_(image|png|jpeg|gif)$'
    'shapes'                           = '^dil_shape$'
    'vector icons (SVG compiled to paths)' = '^dil_vicon$'
    'scrolling'                        = '^dil_(flick|scrollbar)$'
    'views and models'                 = '^dil_(view|view_transition|model|table|tree|pathview)$'
    'controls runtime (popups, nav, swipe, groups)' = '^dil_(popup|nav|swipe|checkgroup)$'
    'accessibility'                    = '^dil_a11y$'
    'internationalization and dates'      = '^dil_(i18n|date)$'
    'platform (Screen, settings)'      = '^dil_(screen|settings)$'
    'runtime core (items, bindings, timers, loaders)' = '^dil(_item|_builtins|_reflect|_registry|_pool|_created|_loader|_timer)?$'
}
$renderFeatures = @{
    'dil_draw' = 'renderer: draw list'
    'dil_path' = 'renderer: paths'
    'dil_font' = 'renderer: fonts and atlas'
    'dil_gl'   = 'renderer: GL backend'
}

function Get-Feature([string] $file) {
    if (-not $file -or $file -match "^ld-temp") { return "unattributed (merged by LTO)" }
    $f = $file -replace '\\', '/'
    $base = [IO.Path]::GetFileNameWithoutExtension(($f -split '/')[-1])

    if ($f -match '/gen/([A-Za-z0-9_]+)\.dil\.(cpp|h)$') {
        if ($controlStems.ContainsKey($Matches[1])) { return 'generated: controls library' }
        return "generated: screen $($Matches[1])"
    }
    if ($f -match '/gen/dil_icons\.cpp$') { return 'generated: icon data (ICONS)' }
    if ($f -match '/dil/third_party/stb_') { return 'renderer: fonts and atlas' }
    if ($f -match '/third_party/([^/]+)/') { return "third_party/$($Matches[1])" }
    if ($f -match '/dil/render/') {
        if ($renderFeatures.ContainsKey($base)) { return $renderFeatures[$base] }
        return "renderer: $base"
    }
    if ($f -match '/dil_input/dil_input_dex|/dil/support/') { return 'platform support (Android glue, embedded dex)' }
    if ($f -match '/dil/runtime/') {
        foreach ($e in $runtimeFeatures.GetEnumerator()) {
            if ($base -match $e.Value) { return $e.Key }
        }
        return "runtime: $base"
    }
    if ($f -match '/src/') { return 'app host (src/)' }
    if ($f -match '/include/c\+\+/v1/') { return 'libc++ templates (instantiated here)' }
    if ($f -match '^(cxa_|libunwind|Unwind|private_typeinfo|stdlib_|abort_message|fallback_malloc)') {
        return 'C++ runtime: exceptions, unwinder, demangler'
    }
    if ($f -match '^[A-Za-z_]+\.(cpp|c)$') { return 'libc++ compiled (string.cpp, ...)' }
    if ($f -match '/sysroot/|/ndk/') { return 'NDK glue' }
    return "other: $base"
}

function Get-FeatureSizes([string] $path) {
    $table = @{}
    $lines = & $nm -l --print-size --defined-only --radix=d $path 2>$null
    foreach ($line in $lines) {
        # "<addr> <size> <type> <name>[\t<file>:<line>]"
        $tab  = $line.IndexOf("`t")
        $head = if ($tab -ge 0) { $line.Substring(0, $tab) } else { $line }
        $p = $head -split '\s+'
        if ($p.Count -lt 4) { continue }
        $file = if ($tab -ge 0) { $line.Substring($tab + 1) -replace ':\d+$', '' } else { '' }
        $feat = Get-Feature $file
        $table[$feat] = [int64]$table[$feat] + [int64]$p[1]
    }
    return $table
}

Write-Host ''
Write-Host '=== Per-feature size (symbol bytes, by defining source file) ===' -ForegroundColor Cyan
$now = Get-FeatureSizes $So
$was = if ($Baseline) { Get-FeatureSizes $Baseline } else { $null }
$keys = @($now.Keys) + @(if ($was) { $was.Keys }) | Sort-Object -Unique
$rows = foreach ($k in $keys) {
    [pscustomobject]@{ Feature = $k; Before = [int64]($was.$k); After = [int64]$now[$k] }
}
if ($was) {
    '{0,-50} {1,10} {2,10} {3,10}' -f 'feature', 'before', 'after', 'change'
    foreach ($r in ($rows | Sort-Object After, Before -Descending)) {
        '{0,-50} {1,10:N0} {2,10:N0} {3,10:+#,0;-#,0;0}' -f $r.Feature, $r.Before, $r.After, ($r.After - $r.Before)
    }
    $tb = ($rows | Measure-Object Before -Sum).Sum
    $ta = ($rows | Measure-Object After -Sum).Sum
    '{0,-50} {1,10:N0} {2,10:N0} {3,10:+#,0;-#,0;0}' -f 'TOTAL', $tb, $ta, ($ta - $tb)
} else {
    foreach ($r in ($rows | Sort-Object After -Descending)) {
        '{0,-50} {1,10:N0}' -f $r.Feature, $r.After
    }
    '{0,-50} {1,10:N0}' -f 'TOTAL', ($rows | Measure-Object After -Sum).Sum
}

Write-Host ''
Write-Host '=== C++ runtime footprint ===' -ForegroundColor Cyan
#
# DIL uses std::string, which reaches libc++'s prebuilt string.cpp.o. That
# object was built with exceptions, so __cxa_throw is live, and the default
# terminate handler drags in the demangler behind it. This is the cost that was
# accepted when the STL was turned on -- these lines are what it actually came
# to, so a regression is visible rather than a surprise.
$syms = & $nm --print-size --size-sort --radix=d $So 2>$null
$groups = [ordered]@{
    'exception machinery (__cxa_*)' = '^__cxa_|^_ZSt9terminate|^_ZSt13get_terminate'
    'demangler'                     = '^__cxa_demangle|^_ZN12_GLOBAL__N_1'
    'unwinder (_Unwind_*)'          = '^_Unwind_|^unw_'
    'libc++ (std::__ndk1)'          = '^_ZNSt6__ndk1|^_ZNKSt6__ndk1'
}
foreach ($g in $groups.GetEnumerator()) {
    $bytes = 0
    foreach ($line in $syms) {
        $p = $line -split '\s+', 4
        if ($p.Count -ge 4 -and $p[3] -match $g.Value) { $bytes += [int]$p[1] }
    }
    '{0,-32} {1,10:N0}' -f $g.Key, $bytes
}

Write-Host ''
Write-Host "=== Largest $Top symbols ===" -ForegroundColor Cyan
& $nm --print-size --size-sort --demangle --radix=d $So 2>$null |
    Select-Object -Last $Top |
    ForEach-Object {
        $p = $_ -split '\s+', 4
        if ($p.Count -ge 4) { '{0,10:N0}  {1}  {2}' -f [int]$p[1], $p[2], $p[3] }
    } | Sort-Object { -[int]($_ -split '\s+')[0] }

if (Test-Path $Apk) {
    Write-Host ''
    Write-Host '=== APK entries (compressed / uncompressed) ===' -ForegroundColor Cyan
    Add-Type -AssemblyName System.IO.Compression.FileSystem
    $zip = [System.IO.Compression.ZipFile]::OpenRead($Apk)
    try {
        $zip.Entries | Sort-Object CompressedLength -Descending | ForEach-Object {
            '{0,10:N0} {1,10:N0}  {2}' -f $_.CompressedLength, $_.Length, $_.FullName
        }
    } finally { $zip.Dispose() }
    Write-Host ''
    Write-Host ('{0,10:N0}             TOTAL APK' -f (Get-Item $Apk).Length)
}
