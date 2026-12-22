<#
.SYNOPSIS
    Builds every app project in the repository for Android, one after the other,
    and prints one line per app.

.EXAMPLE
    tools\windows\build-all-android.ps1
    tools\windows\build-all-android.ps1 -Only blank,demo
#>
param(
    [string[]] $Only = @()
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

# project path, variant ('' for none). The apps whose Manifest.json lists
# "android" come first, found by dil-manifest.ps1 (apps\, converted\, samples\,
# one build per AndroidManifest.<v>.xml variant); the list below is the projects
# with no Manifest.json, and skips any that has one.
. (Join-Path $PSScriptRoot 'dil-manifest.ps1')
$manifestApps = @(Find-DilManifestApps $root 'android' | ForEach-Object {
    , @($_.Dir.Substring($root.Length).TrimStart('\'), $_.Variant) })
$listed = @(
    @('samples\blank', ''), @('samples\btprobe', ''), @('samples\demo', ''), @('samples\docpage', ''),
    @('samples\effects', ''), @('samples\openprobe', ''), @('samples\fetch', ''), @('samples\icons', ''), @('samples\notes', ''), @('samples\pickprobe', ''),
    @('samples\qry', ''), @('samples\reorderprobe', ''), @('samples\sql', ''), @('samples\winprobe', ''),
    @('tests\qry-core\qryapp', ''), @('tests\regress\canvas-probe', ''), @('tests\net-req\reqapp', '')
)
$apps = $manifestApps + @($listed | Where-Object { -not (Test-DilManifestApp (Join-Path $root $_[0])) })

$Only = @($Only | ForEach-Object { $_ -split ',' } | Where-Object { $_ })
$failed = @()
$started = Get-Date
foreach ($a in $apps) {
    $name = Get-DilAppName $(if ([IO.Path]::IsPathRooted($a[0])) { $a[0] } else { Join-Path $root $a[0] })
    if ($Only.Count -and ($Only -notcontains $name) -and ($Only -notcontains "$name-$($a[1])")) { continue }
    $bargs = @{ Project = (Join-Path $root $a[0]) }
    if ($a[1]) { $bargs.Variant = $a[1] }
    $sw = [Diagnostics.Stopwatch]::StartNew()
    # (a failed build throws: caught, so the apps after it are built too)
    $log = [Collections.Generic.List[string]]::new()
    try { & (Join-Path $root 'build.ps1') @bargs *>&1 | ForEach-Object { $log.Add("$_") } }
    catch { $log.Add("$_") }
    $apkLine = ($log | Where-Object { $_ -match '^-> (.*\.apk)\s*$' } | Select-Object -Last 1)
    $ok = $false
    if ($apkLine -match '^-> (.*\.apk)\s*$') { $ok = (Get-Item $Matches[1]).LastWriteTime -gt $started }
    $label = if ($a[1]) { "$name-$($a[1])" } else { $name }
    if ($ok) {
        '{0,-24} ok    {1,5:N0}s' -f $label, $sw.Elapsed.TotalSeconds
    } else {
        '{0,-24} FAIL  {1,5:N0}s' -f $label, $sw.Elapsed.TotalSeconds
        ($log | Select-Object -Last 25) | ForEach-Object { "    $_" }
        $failed += $label
    }
}
''
if ($failed) { "FAILED: $($failed -join ', ')"; exit 1 } else { 'all built' }
