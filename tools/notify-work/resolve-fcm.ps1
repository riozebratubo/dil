<#
.SYNOPSIS
    Resolves a Maven artifact's runtime dependency tree from Google's Maven and
    Maven Central, the way Gradle would pick versions (the highest one asked
    for wins), and prints it -- flagging anything Kotlin.

.DESCRIPTION
    Dil/push/fcm_artifacts.txt is a pinned list of what a
    DIL app with PUSH carries. This is how that list was made, and how to make
    it again for another firebase-messaging version:

        .\tools\notify-work\resolve-fcm.ps1 -Root com.google.firebase:firebase-messaging:23.0.8
        .\tools\notify-work\resolve-fcm.ps1 -Root ... -Out dil\push\fcm_artifacts.txt

    Scopes followed: compile and runtime (test, provided, system and optional
    dependencies are not). POMs are cached under build\_deps\fcm-poms.
#>
param(
    [Parameter(Mandatory)] [string] $Root,
    [string] $Out = '',
    # "group:artifact:version" pins that win over whatever the graph asks for:
    # how androidx.annotation is held at 1.3.0, whose POM (unlike 1.5.0's) does
    # not pull kotlin-stdlib -- its annotations never reach run time either way.
    [string[]] $Force = @(),
    [switch] $Quiet
)
$ErrorActionPreference = 'Stop'
$repoRoot = Resolve-Path (Join-Path $PSScriptRoot '..\..')
$cache = Join-Path $repoRoot 'build\_deps\fcm-poms'
New-Item -ItemType Directory -Force -Path $cache | Out-Null

$repos = @('https://dl.google.com/dl/android/maven2', 'https://repo1.maven.org/maven2')

function Get-Pom([string] $g, [string] $a, [string] $v) {
    $file = Join-Path $cache "$g`_$a`_$v.pom"
    if (-not (Test-Path $file)) {
        $path = ($g -replace '\.', '/') + "/$a/$v/$a-$v.pom"
        $ok = $false
        foreach ($r in $repos) {
            try {
                Invoke-WebRequest -UseBasicParsing -Uri "$r/$path" -OutFile $file
                $ok = $true; break
            } catch { }
        }
        if (-not $ok) { throw "no POM for $g`:$a`:$v" }
    }
    return [xml](Get-Content $file -Raw)
}

# A Maven version range ("[1.2.3]", "[1.0,2.0)") or a plain version: the one to use.
function Resolve-Version([string] $v) {
    if (-not $v) { return $null }
    $v = $v.Trim()
    if ($v -match '^\[([^,\]]+)\]$') { return $matches[1] }
    if ($v -match '^[\[\(]([^,]*),') { if ($matches[1]) { return $matches[1] } }
    return $v
}

function Compare-Version([string] $x, [string] $y) {
    $px = ($x -split '[.-]'); $py = ($y -split '[.-]')
    for ($i = 0; $i -lt [Math]::Max($px.Count, $py.Count); ++$i) {
        $a = if ($i -lt $px.Count) { $px[$i] } else { '0' }
        $b = if ($i -lt $py.Count) { $py[$i] } else { '0' }
        $na = 0; $nb = 0
        if ([int]::TryParse($a, [ref]$na) -and [int]::TryParse($b, [ref]$nb)) {
            if ($na -ne $nb) { return [Math]::Sign($na - $nb) }
        } elseif ($a -ne $b) { return [string]::Compare($a, $b) }
    }
    return 0
}

$forced = @{}
foreach ($f in $Force) { $fg, $fa, $fv = $f -split ':'; $forced["$fg`:$fa"] = $fv }

$chosen = @{}      # "g:a" -> version
$packaging = @{}   # "g:a" -> aar | jar
$parents = @{}     # "g:a" -> who asked first
$queue = New-Object System.Collections.Queue
$rg, $ra, $rv = $Root -split ':'
$queue.Enqueue(@($rg, $ra, $rv, '(root)'))

# Gradle picks the highest version asked for anywhere in the graph, so an
# artifact seen again at a higher version is walked again at that version.
while ($queue.Count) {
    $g, $a, $v, $from = $queue.Dequeue()
    $key = "$g`:$a"
    if ($forced.ContainsKey($key)) { $v = $forced[$key] }
    if ($chosen.ContainsKey($key) -and (Compare-Version $chosen[$key] $v) -ge 0) { continue }
    $chosen[$key] = $v
    if (-not $parents.ContainsKey($key)) { $parents[$key] = $from }
    $pom = Get-Pom $g $a $v
    $pk = $pom.project.packaging
    $packaging[$key] = if ($pk) { $pk } else { 'jar' }
    $props = @{}
    if ($pom.project.properties) {
        foreach ($n in $pom.project.properties.ChildNodes) { $props[$n.LocalName] = $n.InnerText }
    }
    $deps = $pom.project.dependencies.dependency
    foreach ($d in @($deps)) {
        if (-not $d) { continue }
        $scope = if ($d.scope) { $d.scope } else { 'compile' }
        if ($scope -notin @('compile', 'runtime')) { continue }
        if ($d.optional -eq 'true') { continue }
        $dv = $d.version
        if ($dv -match '^\$\{(.+)\}$' -and $props.ContainsKey($matches[1])) { $dv = $props[$matches[1]] }
        $dv = Resolve-Version $dv
        if (-not $dv) { Write-Warning "$key -> $($d.groupId):$($d.artifactId) has no version; skipped"; continue }
        $queue.Enqueue(@($d.groupId, $d.artifactId, $dv, $key))
    }
}

$lines = @()
foreach ($k in ($chosen.Keys | Sort-Object)) {
    $lines += "$k`:$($chosen[$k])`:$($packaging[$k])"
}
if (-not $Quiet) {
    foreach ($k in ($chosen.Keys | Sort-Object)) {
        $flag = if ($k -match 'kotlin') { '   <-- KOTLIN' } else { '' }
        Write-Host ("{0,-70} {1,-5} from {2}{3}" -f "$k`:$($chosen[$k])", $packaging[$k], $parents[$k], $flag)
    }
    Write-Host ''
    Write-Host "$($chosen.Count) artifacts; kotlin: $(@($chosen.Keys | Where-Object { $_ -match 'kotlin' }).Count)"
}
if ($Out) {
    $header = @(
        "# firebase-messaging's runtime dependency tree, pinned.",
        "# group:artifact:version:packaging. Made by tools/notify-work/resolve-fcm.ps1 -Root $Root$(if ($Force) { ' -Force ' + ($Force -join ',') });",
        "# dil/push/dil_fcm.cmake fetches exactly these.")
    Set-Content -Path $Out -Value ($header + $lines) -Encoding ascii
    Write-Host "wrote $Out"
}
