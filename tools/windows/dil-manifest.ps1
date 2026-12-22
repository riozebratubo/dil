<#
.SYNOPSIS
    The app manifests, as the build-all scripts see them: dot-source this file.

.DESCRIPTION
    An app's central Manifest.json (beside its CMakeLists.txt) holds what every
    platform says the same way -- version, name, id, description, icon, sizes --
    and "platforms", the list of platforms it builds for. Each platform's own
    manifest (WindowsManifest.json, LinuxManifest.json, MacManifest.json,
    IosManifest.json) is read over it: a key it has replaces the central one.
    dil/cmake/dil_manifest.cmake does the same merge for dil_app();
    tools/linux/manifest_apps.py is this file for the bash scripts.

        . (Join-Path $root 'tools\windows\dil-manifest.ps1')
        Find-DilManifestApps $root 'windows'          # @{ Dir; Variant } per build, Manifest.json apps first
        Get-DilManifest $dir 'windows' ''             # the merged manifest, a hashtable
#>

$script:DilManifestStems = @{
    android = 'AndroidManifest'; windows = 'WindowsManifest'; linux = 'LinuxManifest'
    macos = 'MacManifest'; ios = 'IosManifest'
}

function Read-DilJson([string] $path) {
    $h = [ordered]@{}
    $obj = Get-Content -LiteralPath $path -Raw -Encoding UTF8 | ConvertFrom-Json
    foreach ($p in $obj.PSObject.Properties) { $h[$p.Name] = $p.Value }
    return $h
}

# Manifest.json under <dir>, merged with <Stem>[.<variant>].json's keys for <platform> (android has no JSON
# manifest of its own: its data is Manifest.json's). $null when there is neither.
function Get-DilManifest([string] $dir, [string] $platform, [string] $variant = '') {
    $merged = [ordered]@{}
    $found = $false
    $central = Join-Path $dir 'Manifest.json'
    if (Test-Path -LiteralPath $central) {
        $merged = Read-DilJson $central
        $found = $true
    }
    if ($platform -ne 'android') {
        $stem = $script:DilManifestStems[$platform]
        $own = Join-Path $dir "$stem.json"
        if ($variant -and (Test-Path -LiteralPath (Join-Path $dir "$stem.$variant.json"))) {
            $own = Join-Path $dir "$stem.$variant.json"
        }
        if (Test-Path -LiteralPath $own) {
            $o = Read-DilJson $own
            foreach ($k in $o.Keys) { $merged[$k] = $o[$k] }
            $found = $true
        }
    }
    if ($found) { return $merged } else { return $null }
}

# The platforms a project's Manifest.json lists; $null with no Manifest.json or no "platforms".
function Get-DilManifestPlatforms([string] $dir) {
    $central = Join-Path $dir 'Manifest.json'
    if (-not (Test-Path -LiteralPath $central)) { return $null }
    $m = Read-DilJson $central
    if (-not $m.Contains('platforms')) { return $null }
    return @($m['platforms'])
}

# The variants a project has for <platform>: '' (the plain build), then one per <Stem>.<v>.json
# (AndroidManifest.<v>.xml on Android).
function Get-DilManifestVariants([string] $dir, [string] $platform) {
    $stem = $script:DilManifestStems[$platform]
    $ext = if ($platform -eq 'android') { 'xml' } else { 'json' }
    $vs = @('')
    foreach ($f in (Get-ChildItem -LiteralPath $dir -File -Filter "$stem.*.$ext" -ErrorAction SilentlyContinue)) {
        if ($f.Name -match "^$stem\.(.+)\.$ext$") { $vs += $Matches[1] }
    }
    return $vs
}

# Every project under <root>\<groups> (any depth, build trees left out) whose Manifest.json lists <platform>,
# one @{ Dir; Variant } per build. A project whose Manifest.json leaves <platform> out is not built for it.
function Find-DilManifestApps([string] $root, [string] $platform, [string[]] $groups = @('samples')) {
    $out = @()
    foreach ($g in $groups) {
        $base = Join-Path $root $g
        if (-not (Test-Path -LiteralPath $base)) { continue }
        $hits = Get-ChildItem -LiteralPath $base -Recurse -File -Filter 'Manifest.json' -ErrorAction SilentlyContinue |
            Where-Object { $_.FullName.Substring($base.Length) -notmatch '\\(build|out|node_modules|\.git)(\\|$)' } |
            Sort-Object FullName
        foreach ($m in $hits) {
            $dir = $m.DirectoryName
            if (-not (Test-Path -LiteralPath (Join-Path $dir 'CMakeLists.txt'))) { continue }
            $platforms = Get-DilManifestPlatforms $dir
            if ($null -ne $platforms -and $platforms -notcontains $platform) { continue }
            foreach ($v in (Get-DilManifestVariants $dir $platform)) {
                $out += [pscustomobject]@{ Dir = $dir; Variant = $v }
            }
        }
    }
    return $out
}

# The apps outside this repository that <root>\external-apps.txt lists, as @{ Name; Dir }
# (Dir absolute), those whose folder is there with a CMakeLists.txt.
function Get-DilExternalApps([string] $root) {
    $list = Join-Path $root 'external-apps.txt'
    $out = @()
    if (-not (Test-Path -LiteralPath $list)) { return $out }
    foreach ($line in (Get-Content -LiteralPath $list)) {
        $t = $line.Trim()
        if (-not $t -or $t.StartsWith('#')) { continue }
        $parts = $t -split '\s+', 2
        if ($parts.Count -lt 2) { continue }
        $path = if ([IO.Path]::IsPathRooted($parts[1])) { $parts[1] } else { Join-Path $root $parts[1] }
        $dir = [IO.Path]::GetFullPath($path)
        if (-not (Test-Path -LiteralPath (Join-Path $dir 'CMakeLists.txt'))) { continue }
        $out += [pscustomobject]@{ Name = $parts[0]; Dir = $dir }
    }
    return $out
}

# The builds of the apps external-apps.txt lists, as Find-DilManifestApps gives them:
# one @{ Dir; Variant } per build, those whose Manifest.json lists <platform> (or has none).
function Find-DilExternalApps([string] $root, [string] $platform) {
    $out = @()
    foreach ($a in (Get-DilExternalApps $root)) {
        $platforms = Get-DilManifestPlatforms $a.Dir
        if ($null -ne $platforms -and $platforms -notcontains $platform) { continue }
        foreach ($v in (Get-DilManifestVariants $a.Dir $platform)) {
            $out += [pscustomobject]@{ Dir = $a.Dir; Variant = $v }
        }
    }
    return $out
}

# True when <dir> has a Manifest.json: the build-all scripts' own lists skip those (found above).
function Test-DilManifestApp([string] $dir) {
    return (Test-Path -LiteralPath (Join-Path $dir 'Manifest.json'))
}
