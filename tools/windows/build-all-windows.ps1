<#
.SYNOPSIS
    Builds every app project for Windows, one after the other, and prints one
    line per app: first the ones whose Manifest.json lists "windows" (apps\,
    converted\, samples\), then the ones with a WindowsManifest.json and no
    Manifest.json. The Windows twin of build-all-android.ps1.

.EXAMPLE
    tools\windows\build-all-windows.ps1
    tools\windows\build-all-windows.ps1 -Only blank,demo -Compiler msvc
#>
param(
    [string[]] $Only = @(),
    [string] $Compiler = 'clang'
)


# An app is named after its folder, unless its CMakeLists.txt says otherwise
# with set(DIL_APP_NAME <name>) -- for a project whose folder has a generic name
# (an app's android and server folders).
function Get-DilAppName([string] $dir) {
    $cm = Join-Path $dir 'CMakeLists.txt'
    if (Test-Path -LiteralPath $cm) {
        $m = Select-String -LiteralPath $cm -Pattern '^\s*set\(\s*DIL_APP_NAME\s+"?([A-Za-z0-9_.-]+)"?\s*\)' | Select-Object -First 1
        if ($m) { return $m.Matches[0].Groups[1].Value }
    }
    return (Split-Path $dir -Leaf)
}
$ErrorActionPreference = 'Continue'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })

# The app manifests (dil-manifest.ps1): Manifest.json apps first -- every project
# under apps\, converted\ and samples\ whose Manifest.json lists "windows", one
# build per WindowsManifest.<v>.json variant. Then the projects with no
# Manifest.json that have a WindowsManifest*.json, as before.
. (Join-Path $PSScriptRoot 'dil-manifest.ps1')
$apps = @()
foreach ($b in (Find-DilManifestApps $root 'windows')) { $apps += , @($b.Dir, $b.Variant) }
foreach ($pat in @('samples\*')) {
    foreach ($d in (Get-ChildItem (Join-Path $root $pat) -Directory -ErrorAction SilentlyContinue)) {
        if (Test-DilManifestApp $d.FullName) { continue }
        foreach ($m in (Get-ChildItem $d.FullName -Filter 'WindowsManifest*.json')) {
            $variant = ''
            if ($m.Name -match '^WindowsManifest\.(.+)\.json$') { $variant = $Matches[1] }
            $apps += , @($d.FullName, $variant)
        }
    }
}

$started = Get-Date
$failed = @()
foreach ($a in $apps) {
    $name = Get-DilAppName $(if ([IO.Path]::IsPathRooted($a[0])) { $a[0] } else { Join-Path $root $a[0] })
    $label = if ($a[1]) { "$name-$($a[1])" } else { $name }
    if ($Only.Count -and ($Only -notcontains $name) -and ($Only -notcontains $label)) { continue }
    $bargs = @{ Project = $a[0]; Compiler = $Compiler }
    if ($a[1]) { $bargs.Variant = $a[1] }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # (a failed build throws: caught, so the apps after it are built too)
    $log = [Collections.Generic.List[string]]::new()
    try { & (Join-Path $root 'tools\windows\build-windows.ps1') @bargs *>&1 | ForEach-Object { $log.Add("$_") } }
    catch { $log.Add("$_") }
    $exe = Get-ChildItem (Join-Path $root "out\$label-win64") -Filter '*.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
    # The folder is recreated by every successful build (the exe keeps its build time).
    $ok = $exe -and ((Get-Item (Join-Path $root "out\$label-win64")).LastWriteTime -gt $started)
    if ($ok) {
        '{0,-24} ok    {1,5:N0}s   {2,10:N0} bytes' -f $label, $sw.Elapsed.TotalSeconds, $exe.Length
    } else {
        '{0,-24} FAIL  {1,5:N0}s' -f $label, $sw.Elapsed.TotalSeconds
        ($log | Select-Object -Last 25) | ForEach-Object { "    $_" }
        $failed += $label
    }
}
''
if ($failed) { "FAILED: $($failed -join ', ')"; exit 1 } else { 'all built' }
