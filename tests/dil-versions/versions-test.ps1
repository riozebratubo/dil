<#
.SYNOPSIS
    Installed DIL versions (dil-install.cmake, dil-use.cmake, dil/cmake/dil_shared_support.cmake's
    DIL_SHARED_SUPPORT_BUILD), for tests\dil-test.ps1, end to end.

.DESCRIPTION
    Works in build\versions-test, never in C:\DIL or this repository's tags:

      * a throwaway git repository holding the working tree's dil/ as it is now (tracked and new
        files), committed and tagged with the version dil/dil_version.h says, and with 9.9.9 too;
        DIL_INSTALL_REPO points the installer at it and DIL_HOME at build\versions-test\home;
      * the installer's refusals: a version that is not major.minor.patch[.build] (or has a leading
        zero), a missing tag, a tag
        whose dil_version.h says another version (and no folder left behind);
      * the install itself through dil-install.ps1: dil/ at the tag, dilc built and saying the
        version, installed.txt naming the commit, -List; asking again does nothing;
      * dil-use.cmake's choice in a configure: a version (the version's dil/ and its toolchain file
        in place of the working tree's), "local", no "dil", DIL_LOCAL=1 over a version, and the errors;
      * an app (samples\blank's sources, its Manifest.json naming the version) built for Windows with
        build.ps1: dil_support is built once into the version's support\<key>\ and linked; built
        again, the same key and nothing rebuilt; the same build dir switched to the working tree
        (DIL_LOCAL=1: CMake's platform record and cache made over) and back; the two exes the same
        size. -SkipApp leaves the app out (the slow half: a few minutes).

.EXAMPLE
    .\tests\dil-versions\versions-test.ps1
    .\tests\dil-versions\versions-test.ps1 -SkipApp
#>
param([switch] $Quiet, [switch] $SkipApp)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path $repo 'build\versions-test'
$appName = 'dilversionsblank'
$appBuild = Join-Path $repo "build\win64-$appName"
foreach ($d in $work, $appBuild) {
    if (Test-Path $d) { Remove-Item $d -Recurse -Force }
}
New-Item -ItemType Directory -Force -Path $work | Out-Null

$vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio\Installer\vswhere.exe'
$vs = & $vswhere -latest -products * -property installationPath
$cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'

$script:passed = 0
$script:failed = 0
function Check([string] $what, [bool] $ok, [string] $detail = '') {
    if ($ok) {
        $script:passed++
        if (-not $Quiet) { Write-Host "PASS   : $what" }
    } else {
        $script:failed++
        Write-Host "FAIL   : $what $detail"
    }
}
function Join-Log($lines) { return (($lines | ForEach-Object { "$_" }) -join "`n") }
function Flat([string] $s) { return ($s -replace '\s+', ' ') }

$version = ''
foreach ($l in [IO.File]::ReadAllLines((Join-Path $repo 'dil\dil_version.h'))) {
    if ($l -match '#define DIL_VERSION_STRING "([^"]+)"') { $version = $Matches[1] }
}
Check "dil_version.h names a version" ($version -match '^\d+\.\d+\.\d+(\.\d+)?$') $version
# The string and the numbers DIL_VERSION_HEX is made from say the same version: three parts when BUILD
# is 0, four otherwise (a bump that misses one of them leaves dil::version() and the stamp stale).
$parts = @{}
foreach ($l in [IO.File]::ReadAllLines((Join-Path $repo 'dil\dil_version.h'))) {
    if ($l -match '^#define DIL_VERSION_(MAJOR|MINOR|PATCH|BUILD) (\d+)\s*$') { $parts[$Matches[1]] = [int]$Matches[2] }
}
$spelled = "$($parts.MAJOR).$($parts.MINOR).$($parts.PATCH)" + $(if ($parts.BUILD) { ".$($parts.BUILD)" } else { '' })
Check "dil_version.h: DIL_VERSION_STRING matches MAJOR/MINOR/PATCH/BUILD" ($parts.Count -eq 4 -and $spelled -eq $version) "string $version, numbers $spelled"

$home_ = Join-Path $work 'home'
$saved = @{ DIL_HOME = $env:DIL_HOME; DIL_INSTALL_REPO = $env:DIL_INSTALL_REPO; DIL_LOCAL = $env:DIL_LOCAL }
try {
    # --- a repository with the working tree's dil/, tagged ------------------------------------------
    $tr = Join-Path $work 'repo'
    New-Item -ItemType Directory -Force -Path $tr | Out-Null
    $files = @(git -C $repo ls-files -co --exclude-standard -- dil)
    foreach ($f in $files) {
        $src = Join-Path $repo $f
        if (-not (Test-Path -LiteralPath $src -PathType Leaf)) { continue }   # deleted, not yet staged
        $dst = Join-Path $tr $f
        [IO.Directory]::CreateDirectory((Split-Path -Parent $dst)) | Out-Null
        [IO.File]::Copy($src, $dst, $true)
    }
    git -C $tr init -q 2>&1 | Out-Null
    git -C $tr add -A 2>&1 | Out-Null
    git -C $tr -c user.name=versions-test -c user.email=versions-test@example.invalid -c core.autocrlf=false `
        commit -q -m 'dil/ for versions-test' 2>&1 | Out-Null
    git -C $tr tag $version
    git -C $tr tag 9.9.9
    git -C $tr tag 9.9.9.9
    $commit = (git -C $tr rev-parse HEAD).Trim()
    Check 'throwaway repository tagged' ($LASTEXITCODE -eq 0 -and $commit.Length -eq 40) $commit

    $env:DIL_HOME = $home_
    $env:DIL_INSTALL_REPO = $tr
    Remove-Item env:DIL_LOCAL -ErrorAction SilentlyContinue
    $installer = Join-Path $repo 'dil-install.cmake'

    # --- the installer's refusals ------------------------------------------------------------------
    $log = Join-Log (& $cmake '-DVERSION=v1.0' -P $installer 2>&1)
    Check 'refuses a version that is not major.minor.patch' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'a version is major\.minor\.patch') $log
    $log = Join-Log (& $cmake '-DVERSION=7.7.7' -P $installer 2>&1)
    Check 'refuses a version with no tag' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'DIL "7\.7\.7": no version matches it') $log
    # 9.9.9.0 is exact, and is the tag 9.9.9 (a bare 9.9.9 would select 9.9.9.9).
    $log = Join-Log (& $cmake '-DVERSION=9.9.9.0' -P $installer 2>&1)
    Check 'refuses a tag whose dil_version.h says another version' ($LASTEXITCODE -ne 0 -and (Flat $log) -match ([regex]::Escape("tag 9.9.9 (")) -and (Flat $log) -match ([regex]::Escape("is DIL `"$version`" by its dil/dil_version.h"))) $log
    Check '...and leaves no folder for it' (-not (Test-Path (Join-Path $home_ '9.9.9')))
    # Four parts are a version too: 9.9.9.9 gets as far as the tag's dil_version.h.
    $log = Join-Log (& $cmake '-DVERSION=9.9.9.9' -P $installer 2>&1)
    Check 'a four-part version: taken from its tag, checked against dil_version.h' ($LASTEXITCODE -ne 0 -and (Flat $log) -match ([regex]::Escape("tag 9.9.9.9 (")) -and (Flat $log) -match 'by its dil/dil_version.h' -and -not (Test-Path (Join-Path $home_ '9.9.9.9'))) $log
    # Comparing versions: three parts are the same as four with build 0, and nothing else is the same.
    $cmp = Join-Path $work 'same-version.cmake'
    $pairs = @(
        @('1.0.0', '1.0.0.0', 'ON'), @('1.0.0.0', '1.0.0', 'ON'), @('1.2.3', '1.2.3', 'ON'),
        @('1.2.3.4', '1.2.3.4', 'ON'), @('1.0.0', '1.0.0.1', 'OFF'), @('1.0.0.1', '1.0.1', 'OFF'),
        @('1.0.0', '1.0.1', 'OFF'), @('', '1.0.0', 'OFF'), @('1.0', '1.0.0', 'OFF'), @('1.0.0.0.0', '1.0.0', 'OFF'),
        @('1.00.0', '1.0.0', 'OFF'), @('01.0.0', '1.0.0', 'OFF'), @('1.0.0', '1.0.0.00', 'OFF'), @('1.10.0', '1.10.0.0', 'ON'))
    $body = "cmake_minimum_required(VERSION 3.20)`ninclude(`"$($installer -replace '\\', '/')`")`n"
    foreach ($p in $pairs) {
        $body += "dil_install_same_version(_s `"$($p[0])`" `"$($p[1])`")`nmessage(`"SAME $($p[0])|$($p[1])=`${_s}`")`n"
    }
    [IO.File]::WriteAllText($cmp, $body)
    $log = Join-Log (& $cmake -P $cmp 2>&1)
    foreach ($p in $pairs) {
        $want = "SAME $($p[0])|$($p[1])=$($p[2])"
        Check "same version: '$($p[0])' vs '$($p[1])' is $($p[2])" ($log -match [regex]::Escape($want)) $log
    }
    # Ordering (dil_version_compare) and the newest of a list (dil_version_max), DIL_VERSIONS.md's rules:
    # part by part as numbers of any size, build 0 when missing, four parts winning a tie.
    $ord = @(
        @('1.2.3', '1.2.10', '-1'), @('1.10.0', '1.9.9.9', '1'), @('1.0.0', '1.0.0.0', '0'), @('1.0.0.1', '1.0.0', '1'),
        @('2.0.0', '10.0.0', '-1'), @('99999999999999999999.0.0', '99999999999999999998.0.0.5', '1'))
    $maxes = @(
        @('1.0.0 1.0.0.0 0.9.9', '1.0.0.0'), @('1.0.0.0 1.0.0 0.9.9', '1.0.0.0'), @('1.2.10 1.2.9.99 1.10.0 1.9.0', '1.10.0'),
        @('3.0.0', '3.0.0'), @('', ''))
    $sels = @(
        @('1', '1'), @('1.', '1'), @('1.*', '1'), @('1.2', '1.2'), @('1.2.', '1.2'), @('1.2.*', '1.2'),
        @('1.2.3', '1.2.3'), @('1.2.3.', '1.2.3'), @('1.2.3.*', '1.2.3'), @('1.2.3.4', '1.2.3.4'))
    $body = "cmake_minimum_required(VERSION 3.20)`ninclude(`"$($installer -replace '\\', '/')`")`n"
    foreach ($p in $ord) { $body += "dil_version_compare(_c `"$($p[0])`" `"$($p[1])`")`nmessage(`"CMP $($p[0])|$($p[1])=`${_c}`")`n" }
    foreach ($p in $maxes) { $body += "dil_version_max(_m $($p[0]))`nmessage(`"MAX $($p[0])=[`${_m}]`")`n" }
    foreach ($p in $sels) { $body += "dil_version_selector(_s `"$($p[0])`")`nmessage(`"SEL $($p[0])=[`${_s}]`")`n" }
    $ordFile = Join-Path $work 'order.cmake'
    [IO.File]::WriteAllText($ordFile, $body)
    $log = Join-Log (& $cmake -P $ordFile 2>&1)
    foreach ($p in $ord) { Check "order: '$($p[0])' vs '$($p[1])' is $($p[2])" ($log -match [regex]::Escape("CMP $($p[0])|$($p[1])=$($p[2])")) $log }
    foreach ($p in $maxes) { Check "newest of '$($p[0])' is '$($p[1])'" ($log -match [regex]::Escape("MAX $($p[0])=[$($p[1])]")) $log }
    foreach ($p in $sels) { Check "selector '$($p[0])' fixes '$($p[1])'" ($log -match [regex]::Escape("SEL $($p[0])=[$($p[1])]")) $log }
    foreach ($bad in '1.2.3.4.', '1.2.3.4.*', '*', '01', '1.02', '1.*.3', '1..2', 'v1', '1.2.3.4.5') {
        [IO.File]::WriteAllText($ordFile, "include(`"$($installer -replace '\\', '/')`")`ndil_version_selector(_s `"$bad`")`n")
        $log = Join-Log (& $cmake -P $ordFile 2>&1)
        Check "selector '$bad' refused" ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'a version is major\.minor\.patch') $log
    }
    $log = Join-Log (& $cmake '-DVERSION=01.0.0' -P $installer 2>&1)
    Check 'refuses a leading zero' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'no leading zeros') $log
    $log = Join-Log (& $cmake '-DVERSION=1.0.0.0.1' -P $installer 2>&1)
    Check 'refuses a five-part version' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'a version is major\.minor\.patch\[\.build\]') $log
    # A dil/ from before installed versions (no cmake/shared_support): refused, whatever it says it is.
    git -C $tr rm -q -r dil/cmake/shared_support 2>&1 | Out-Null
    git -C $tr -c user.name=versions-test -c user.email=versions-test@example.invalid commit -q -m old 2>&1 | Out-Null
    git -C $tr tag 0.0.1
    git -C $tr checkout -q $commit 2>&1 | Out-Null
    $log = Join-Log (& $cmake '-DVERSION=0.0.1' -P $installer 2>&1)
    Check 'refuses a tag from before installed versions' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'predates installable DIL versions' -and -not (Test-Path (Join-Path $home_ '0.0.1'))) $log

    # --- the install ---------------------------------------------------------------------------------
    $t = [Diagnostics.Stopwatch]::StartNew()
    $log = Join-Log (& (Join-Path $repo 'dil-install.ps1') $version 2>&1)
    $code = $LASTEXITCODE
    $root = Join-Path $home_ $version
    Check "dil-install.ps1 $version" ($code -eq 0) $log
    if (-not $Quiet) { Write-Host "         (install: $([int]$t.Elapsed.TotalSeconds) s)" }
    Check 'dil/ at the tag' (Test-Path (Join-Path $root 'dil\dil_version.h'))
    $dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
    $said = if (Test-Path $dilc) { (& $dilc --version | Out-String).Trim() } else { '<no dilc>' }
    Check 'dilc built and says the version' ($said -eq "dilc $version") $said
    $mark = Join-Path $root 'installed.txt'
    $markText = if (Test-Path $mark) { [IO.File]::ReadAllText($mark) } else { '' }
    Check 'installed.txt names the version and the commit' ($markText -match "version $([regex]::Escape($version))" -and $markText -match "commit $commit") $markText
    $log = Join-Log (& (Join-Path $repo 'dil-install.ps1') -List 2>&1)
    Check '-List shows it' ($log -match ([regex]::Escape("$version $commit"))) $log
    $before = (Get-Item $mark).LastWriteTimeUtc
    $t = [Diagnostics.Stopwatch]::StartNew()
    $log = Join-Log (& $cmake "-DVERSION=$version" -P $installer 2>&1)
    Check 'asked again: nothing to do' ($LASTEXITCODE -eq 0 -and (Get-Item $mark).LastWriteTimeUtc -eq $before -and $t.Elapsed.TotalSeconds -lt 30) $log

    # --- resolving a selector against tags + installed versions ------------------------------------------
    # Tags (some not versions), one version installed with no tag (6.0.0.7, its manifest reader from before
    # selectors) and a half-made install (6.0.0.9, no installed.txt).
    foreach ($t in '5.0.0', '5.0.0.0', '5.1.5', '5.1.10', '5.10.0', '5.2.0.4', 'v5.99.0', '05.0.0', 'release') {
        git -C $tr tag $t $commit 2>&1 | Out-Null
    }
    $fake = Join-Path $home_ '6.0.0.7'
    New-Item -ItemType Directory -Force -Path (Join-Path $fake 'dil\cmake'), (Join-Path $fake 'build\dilc\bin'), (Join-Path $home_ '6.0.0.9') | Out-Null
    [IO.File]::WriteAllText((Join-Path $fake 'installed.txt'), "version 6.0.0.7`ncommit 0`n")
    [IO.File]::WriteAllText((Join-Path $fake 'build\dilc\bin\dilc.exe'), '')
    [IO.File]::WriteAllText((Join-Path $fake 'dil\cmake\dil_manifest.cmake'), "# a reader from before selectors`n")
    $res = @(
        @('5', '5.10.0'), @('5.', '5.10.0'), @('5.*', '5.10.0'), @('5.1', '5.1.10'), @('5.1.*', '5.1.10'),
        @('5.0', '5.0.0.0'), @('5.0.0', '5.0.0.0'), @('5.0.0.0', '5.0.0.0'), @('5.2.0', '5.2.0.4'), @('5.2.0.4', '5.2.0.4'),
        @('5.1.5', '5.1.5'), @('6', '6.0.0.7'), @('6.0.0.', '6.0.0.7'), @('9', '9.9.9.9'), @('9.9.9', '9.9.9.9'))
    foreach ($p in $res) {
        [IO.File]::WriteAllText($ordFile, "include(`"$($installer -replace '\\', '/')`")`ndil_version_resolve(_v `"$($p[0])`")`nmessage(`"RES=[`${_v}]`")`n")
        $log = Join-Log (& $cmake -P $ordFile 2>&1)
        Check "resolve '$($p[0])' -> $($p[1])" ($LASTEXITCODE -eq 0 -and $log -match [regex]::Escape("RES=[$($p[1])]")) $log
    }
    foreach ($s in '5.2.0.0', '5.99', '7', '6.0.0.9') {
        [IO.File]::WriteAllText($ordFile, "include(`"$($installer -replace '\\', '/')`")`ndil_version_resolve(_v `"$s`")`n")
        $log = Join-Log (& $cmake -P $ordFile 2>&1)
        Check "resolve '$s': nothing matches" ($LASTEXITCODE -ne 0 -and (Flat $log) -match ([regex]::Escape("DIL `"$s`": no version matches it"))) $log
    }

    # --- dil-use.cmake's choice ----------------------------------------------------------------------
    $use = (Join-Path $repo 'dil-use.cmake') -replace '\\', '/'
    $tc = (Join-Path $repo 'dil\cmake\windows-msvc.cmake') -replace '\\', '/'
    $n = 0
    # $manifest untyped: a [string] would turn $null ("no Manifest.json") into an empty file.
    function Use-Dil($manifest, [hashtable] $envs = @{}, [string] $toolchain = $tc) {
        $script:n++
        $d = Join-Path $work "use$script:n"
        New-Item -ItemType Directory -Force -Path $d | Out-Null
        [IO.File]::WriteAllText((Join-Path $d 'CMakeLists.txt'),
            "cmake_minimum_required(VERSION 3.22)`ninclude(`"$use`")`n" +
            "message(STATUS `"DIR=`${DIL_DIR}`")`nmessage(STATUS `"VER=`${DIL_USE_VERSION}`")`n" +
            "message(STATUS `"SS=`${DIL_SHARED_SUPPORT_DIR}`")`n" +
            "message(STATUS `"TC=`${CMAKE_TOOLCHAIN_FILE}`")`nproject(t NONE)`n")
        if ($null -ne $manifest) {
            [IO.File]::WriteAllText((Join-Path $d 'Manifest.json'), $manifest, (New-Object Text.UTF8Encoding $false))
        }
        foreach ($k in $envs.Keys) { Set-Item "env:$k" $envs[$k] }
        try {
            $out = Join-Log (& $cmake -S $d -B (Join-Path $d 'b') "-DCMAKE_TOOLCHAIN_FILE=$toolchain" 2>&1)
        } finally {
            foreach ($k in $envs.Keys) { Remove-Item "env:$k" -ErrorAction SilentlyContinue }
        }
        $r = @{ Ok = ($LASTEXITCODE -eq 0); Log = $out; Dir = ''; Ver = ''; Tc = ''; Ss = '' }
        if ($out -match '-- DIR=([^\r\n]*)') { $r.Dir = $Matches[1] }
        if ($out -match '-- VER=([^\r\n]*)') { $r.Ver = $Matches[1] }
        if ($out -match '-- TC=([^\r\n]*)') { $r.Tc = $Matches[1] }
        if ($out -match '-- SS=([^\r\n]*)') { $r.Ss = $Matches[1] }
        return $r
    }
    $rootFwd = $root -replace '\\', '/'
    $treeDil = ($repo -replace '\\', '/') + '/dil'
    $r = Use-Dil "{ `"name`": `"t`", `"dil`": `"$version`" }"
    Check 'a version: its dil/' ($r.Ok -and $r.Dir -eq "$rootFwd/dil" -and $r.Ver -eq $version) $r.Log
    Check "a version: its toolchain file for the working tree's" ($r.Tc -eq "$rootFwd/dil/cmake/windows-msvc.cmake") $r.Tc
    Check 'a version: its shared dil_support' ($r.Ss -eq "$rootFwd/support") $r.Ss
    # The other way: a version's toolchain file (what CMake writes back into the cache) for the working tree.
    $r = Use-Dil '{ "name": "t", "dil": "local" }' @{} "$rootFwd/dil/cmake/windows-msvc.cmake"
    Check "the working tree: its toolchain file for a version's" ($r.Ok -and $r.Tc -eq $tc) $r.Tc
    # Windows paths compare without case: a toolchain path spelled in other case is still the tree's.
    $r = Use-Dil "{ `"name`": `"t`", `"dil`": `"$version`" }" @{} $tc.ToUpperInvariant()
    Check 'a version: the toolchain file swapped whatever its case' ($r.Ok -and $r.Tc -eq "$rootFwd/dil/cmake/windows-msvc.cmake") $r.Tc
    # A relative DIL_HOME is refused (each app's configure would read it against its own dir), by the
    # installer and by an app's configure alike.
    Push-Location $work
    try { $log = Join-Log (& $cmake -DLIST=ON -DDIL_HOME=relhome -P $installer 2>&1) } finally { Pop-Location }
    Check 'a relative DIL_HOME: the installer refuses it' ($LASTEXITCODE -ne 0 -and (Flat $log) -match 'is relative') $log
    $r = Use-Dil "{ `"name`": `"t`", `"dil`": `"$version`" }" @{ DIL_HOME = 'relhome' }
    Check 'a relative DIL_HOME: an app configure refuses it' ((-not $r.Ok) -and (Flat $r.Log) -match 'is relative') $r.Log
    $r = Use-Dil '{ "name": "t", "dil": "local" }' @{ DIL_HOME = 'relhome' }
    Check 'a relative DIL_HOME: no matter to an app on the working tree' ($r.Ok -and $r.Dir -eq $treeDil) $r.Log
    $env:DIL_HOME = $home_
    $r = Use-Dil '{ "name": "t", "dil": "local" '
    # (CMake's "-- Building for ..." on stdout can land inside the stderr message: R20, 2026-12-13)
    $said = ("$($r.Log)" -split "`n" | Where-Object { $_ -notmatch '^\s*-- ' }) -join ' '
    Check 'error: Manifest.json not JSON, said at once' ((-not $r.Ok) -and (Flat $said) -match 'not a JSON object') $r.Log
    # The tag moved after the install: said, the install kept.
    git -C $tr -c user.name=versions-test -c user.email=versions-test@example.invalid commit -q --allow-empty -m moved 2>&1 | Out-Null
    git -C $tr tag -f $version 2>&1 | Out-Null
    $log = Join-Log (& $cmake "-DVERSION=$version" -P $installer 2>&1)
    Check 'a moved tag: warned, the install kept' ($LASTEXITCODE -eq 0 -and (Flat $log) -match 'but the tag' -and (Get-Item $mark).LastWriteTimeUtc -eq $before) $log
    git -C $tr tag -f $version $commit 2>&1 | Out-Null
    $r = Use-Dil '{ "name": "t", "dil": "local" }'
    Check '"local": the working tree' ($r.Ok -and $r.Dir -eq $treeDil -and $r.Tc -eq $tc) $r.Log
    # A four-part version's toolchain file (left in a cache) is a DIL tree's too: swapped for the working tree's.
    $homeFwd = $home_ -replace '\\', '/'
    $r = Use-Dil '{ "name": "t", "dil": "local" }' @{} "$homeFwd/9.9.9.9/dil/cmake/windows-msvc.cmake"
    Check "the working tree: its toolchain file for a four-part version's" ($r.Ok -and $r.Tc -eq $tc) "$($r.Tc)`n$($r.Log)"
    $r = Use-Dil '{ "name": "t" }'
    Check 'no "dil": the working tree' ($r.Ok -and $r.Dir -eq $treeDil -and $r.Ver -eq 'local') $r.Log
    $r = Use-Dil $null
    Check 'no Manifest.json: the working tree' ($r.Ok -and $r.Dir -eq $treeDil) $r.Log
    $r = Use-Dil "{ `"name`": `"t`", `"dil`": `"$version`" }" @{ DIL_LOCAL = '1' }
    Check 'DIL_LOCAL=1 over a version: the working tree, and says so' ($r.Ok -and $r.Dir -eq $treeDil -and $r.Log -match 'DIL_LOCAL; Manifest.json asks for') $r.Log
    $r = Use-Dil '{ "dil": 5 }'
    Check 'error: "dil" not a string' ((-not $r.Ok) -and (Flat $r.Log) -match '"dil" is a version string') $r.Log
    $r = Use-Dil '{ "dil": "1.0.x" }'
    Check 'error: "dil" neither a version nor a selector' ((-not $r.Ok) -and (Flat $r.Log) -match 'a version is major\.minor\.patch') $r.Log
    # A selector: resolved once, the version used for everything after (its dil/, its toolchain file).
    $sel = ($version -split '\.')[0..1] -join '.'
    $r = Use-Dil "{ `"name`": `"t`", `"dil`": `"$sel.*`" }"
    Check "a selector ($sel.*): the version it picks" ($r.Ok -and $r.Ver -eq $version -and $r.Dir -eq "$rootFwd/dil" -and $r.Tc -eq "$rootFwd/dil/cmake/windows-msvc.cmake" -and $r.Log -match ([regex]::Escape("for Manifest.json's `"$sel.*`""))) $r.Log
    # A selector picking a version whose own manifest reader predates selectors: said by dil-use.
    $r = Use-Dil '{ "dil": "6" }'
    Check 'a selector picking a version from before selectors: said plainly' ((-not $r.Ok) -and (Flat $r.Log) -match 'picks DIL 6\.0\.0\.7' -and (Flat $r.Log) -match 'from before version selectors') $r.Log
    $r = Use-Dil '{ "dil": "7.7.7" }'
    Check 'error: a version with no tag' ((-not $r.Ok) -and (Flat $r.Log) -match 'DIL "7\.7\.7": no version matches it') $r.Log
    $r = Use-Dil '{ "dil": "7.7.7.7" }'
    Check 'a four-part "dil": accepted, looked up as a tag' ((-not $r.Ok) -and (Flat $r.Log) -match 'DIL "7\.7\.7\.7": no version matches it') $r.Log
    $r = Use-Dil '{ "dil": "7.7.7.7.7" }'
    Check 'error: a five-part "dil"' ((-not $r.Ok) -and (Flat $r.Log) -match 'a version is major\.minor\.patch\[\.build\]') $r.Log

    # --- an app on the version -------------------------------------------------------------------------
    if (-not $SkipApp) {
        $app = Join-Path $work $appName
        New-Item -ItemType Directory -Force -Path $app | Out-Null
        foreach ($f in 'main.cpp', 'blank.dil', 'AndroidManifest.xml') {
            Copy-Item (Join-Path $repo "samples\blank\$f") $app
        }
        [IO.File]::WriteAllText((Join-Path $app 'CMakeLists.txt'),
            "cmake_minimum_required(VERSION 3.22)`ninclude(`"$use`")`nproject($appName CXX C)`n" +
            "include(`${DIL_DIR}/CMakeLists.txt)`n" +
            "dil_app(SOURCES main.cpp DIL `${CMAKE_CURRENT_SOURCE_DIR}/blank.dil)`n")
        [IO.File]::WriteAllText((Join-Path $app 'Manifest.json'),
            "{ `"version`": `"1.0`", `"dil`": `"$version`", `"platforms`": [`"windows`"], `"name`": `"Versions Blank`", " +
            "`"id`": `"$appName`" }", (New-Object Text.UTF8Encoding $false))
        $buildLog = Join-Path $appBuild 'build-windows.log'
        $outDir = Join-Path $repo "out\$appName-win64"
        function Build-App([string] $what, [hashtable] $envs = @{}) {
            foreach ($k in $envs.Keys) { Set-Item "env:$k" $envs[$k] }
            try {
                $t = [Diagnostics.Stopwatch]::StartNew()
                $console = Join-Log (& (Join-Path $repo 'build.ps1') -Project $app -Platform windows *>&1)
                $ok = $?
            } catch {
                $console = "$_"
                $ok = $false
            } finally {
                foreach ($k in $envs.Keys) { Remove-Item "env:$k" -ErrorAction SilentlyContinue }
            }
            $log = if (Test-Path $buildLog) { [IO.File]::ReadAllText($buildLog) } else { '' }
            $exe = Get-ChildItem $outDir -Filter '*.exe' -ErrorAction SilentlyContinue | Select-Object -First 1
            $key = if ($log -match 'dil_support shared as ([0-9a-f]{12})') { $Matches[1] } else { '' }
            if (-not $Quiet) { Write-Host "         (${what}: $([int]$t.Elapsed.TotalSeconds) s)" }
            return @{ Ok = $ok; Log = $log; Console = $console; Key = $key; Exe = $exe;
                      Built = ($log -match 'DIL: building dil_support') }
        }
        $b1 = Build-App 'build on the version'
        Check 'app on the version builds' ($b1.Ok -and $b1.Exe) "$($b1.Console)`n$($b1.Log)"
        Check '...dil_support built once into the version' ($b1.Built -and $b1.Key -and (Test-Path (Join-Path $root "support\$($b1.Key)\lib\MinSizeRel\built.ok"))) $b1.Key
        Check '...dilc not built by the app' ($b1.Log -notmatch 'dilc_host') ''
        $size1 = if ($b1.Exe) { $b1.Exe.Length } else { 0 }
        $b2 = Build-App 'again'
        Check 'built again: the same key, nothing rebuilt' ($b2.Ok -and $b2.Key -eq $b1.Key -and -not $b2.Built) "$($b2.Key) built=$($b2.Built)"
        $b3 = Build-App 'the working tree' @{ DIL_LOCAL = '1' }
        Check 'the same build dir on the working tree builds' ($b3.Ok -and $b3.Exe) "$($b3.Console)`n$($b3.Log)"
        Check '...with the working tree toolchain file' ($b3.Log -match 'the platform is looked at again' -and $b3.Log -match "DIL: the working tree's dil/") ''
        Check '...and its own dil_support' (-not $b3.Key) $b3.Key
        $size3 = if ($b3.Exe) { $b3.Exe.Length } else { 0 }
        Check 'the same exe size from the version and the working tree' ($size1 -gt 0 -and [Math]::Abs($size1 - $size3) -le 512) "$size1 vs $size3"
        $b4 = Build-App 'back on the version'
        Check 'back on the version: the same key, nothing rebuilt' ($b4.Ok -and $b4.Key -eq $b1.Key -and -not $b4.Built) "$($b4.Key) built=$($b4.Built)`n$($b4.Log)"
        Remove-Item $outDir -Recurse -Force -ErrorAction SilentlyContinue
    }
} finally {
    foreach ($k in $saved.Keys) {
        if ($null -eq $saved[$k]) { Remove-Item "env:$k" -ErrorAction SilentlyContinue } else { Set-Item "env:$k" $saved[$k] }
    }
}

Write-Host ("Totals: {0} passed, {1} failed" -f $script:passed, $script:failed)
exit ([int]($script:failed -ne 0))
