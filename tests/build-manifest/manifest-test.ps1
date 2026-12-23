<#
.SYNOPSIS
    The central Manifest.json (dil/cmake/dil_manifest.cmake), for tests\dil-test.ps1: each platform's
    reader merges it with the platform's own manifest (a key there wins), the version comes from it, and
    the build scripts' helpers (tools\windows\dil-manifest.ps1, tools/linux/manifest_apps.py) find the
    same apps and merge the same way.

.DESCRIPTION
    Runs the real readers -- the function()s of dil/cmake/dil_{windows,linux,macos,ios}.cmake, cut out of
    them -- in CMake's script mode (read-manifest.cmake) over:
      * fixtures written to build\manifest-test: a central-only app with version "1.0", a platform file
        that overrides the version, variants (with and without a file of their own), a description with
        quotes, backslashes and semicolons, and the errors (unknown keys, a bad "platforms", a bad
        version, a platform "platforms" leaves out); for each platform a fixture lists, the CMake
        merge, the PowerShell one and the Python one agree;
      * tools/linux/manifest_variant.py --label, which build.sh uses to put Manifest.json's name into an
        AndroidManifest.xml that has no android:label.
    Builds nothing.

.EXAMPLE
    .\tests\build-manifest\manifest-test.ps1
#>
param([switch] $Quiet)

$ErrorActionPreference = 'Stop'
$repo = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$work = Join-Path $repo 'build\manifest-test'
if (Test-Path $work) { Remove-Item $work -Recurse -Force }
New-Item -ItemType Directory -Force -Path $work | Out-Null

$cmake = (Get-Command cmake -ErrorAction SilentlyContinue).Source
if (-not $cmake) {
    $vs = & "${env:ProgramFiles(x86)}\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -property installationPath
    $cmake = Join-Path $vs 'Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe'
}
$python = (Get-Command python -ErrorAction SilentlyContinue).Source
if (-not $python) { $python = (Get-Command python3).Source }

. (Join-Path $repo 'tools\windows\dil-manifest.ps1')
# manifest_apps.py writes UTF-8 (the copyright signs): read it so.
[Console]::OutputEncoding = New-Object Text.UTF8Encoding $false

# The readers: every top-level function() of the four platform files, in one file.
$readers = Join-Path $work 'readers.cmake'
$fns = foreach ($p in 'windows', 'linux', 'macos', 'ios') {
    $text = Get-Content -LiteralPath (Join-Path $repo "dil\cmake\dil_$p.cmake") -Raw
    [regex]::Matches($text, '(?ms)^function\(.*?^endfunction\(\)') | ForEach-Object { $_.Value }
}
Set-Content -LiteralPath $readers -Value ($fns -join "`n`n") -Encoding UTF8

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

# Runs a reader: @{ Ok; Vars (hashtable); Json (merged, as an object); Log }.
$script:runs = 0
function Read-Manifest([string] $app, [string] $platform, [string] $variant = '', [switch] $CheckPlatform) {
    $script:runs++
    $out = Join-Path $work "out$($script:runs).txt"
    $args_ = @("-DREPO=$repo", "-DREADERS=$readers", "-DAPP=$app", "-DPLATFORM=$platform",
               "-DVARIANT=$variant", "-DOUT=$out")
    if ($CheckPlatform) { $args_ += '-DCHECK_PLATFORM=1' }
    $log = & $cmake @args_ -P (Join-Path $PSScriptRoot 'read-manifest.cmake') 2>&1 | ForEach-Object { "$_" }
    $r = @{ Ok = ($LASTEXITCODE -eq 0); Vars = @{}; Json = $null; Log = ($log -join "`n") }
    if ($r.Ok) {
        foreach ($line in [IO.File]::ReadAllLines($out)) {
            $i = $line.IndexOf('=')
            if ($i -gt 0) { $r.Vars[$line.Substring(0, $i)] = $line.Substring($i + 1) }
        }
        $r.Json = Get-Content -LiteralPath "$out.json" -Raw -Encoding UTF8 | ConvertFrom-Json
    }
    return $r
}

# Two manifests as the same JSON, key order aside.
function ConvertTo-Canonical($obj) {
    if ($null -eq $obj) { return 'null' }
    if ($obj -is [string]) { return (ConvertTo-Json $obj -Compress) }
    if ($obj -is [System.Collections.IDictionary]) {
        $keys = @($obj.Keys | Sort-Object)
        return '{' + (($keys | ForEach-Object { (ConvertTo-Json $_) + ':' + (ConvertTo-Canonical $obj[$_]) }) -join ',') + '}'
    }
    # Not -is [pscustomobject]: that is true of anything the pipeline wrapped, numbers too.
    if ($obj.GetType().FullName -eq 'System.Management.Automation.PSCustomObject') {
        $h = [ordered]@{}
        foreach ($p in $obj.PSObject.Properties) { $h[$p.Name] = $p.Value }
        return ConvertTo-Canonical $h
    }
    if ($obj -is [array]) { return '[' + (($obj | ForEach-Object { ConvertTo-Canonical $_ }) -join ',') + ']' }
    return (ConvertTo-Json $obj -Compress)
}

function Write-Fixture([string] $dir, [hashtable] $files) {
    New-Item -ItemType Directory -Force -Path $dir | Out-Null
    Set-Content -LiteralPath (Join-Path $dir 'CMakeLists.txt') -Value 'cmake_minimum_required(VERSION 3.22)' -Encoding UTF8
    foreach ($k in $files.Keys) {
        [IO.File]::WriteAllText((Join-Path $dir $k), $files[$k], (New-Object Text.UTF8Encoding $false))
    }
}

# --- fixtures -----------------------------------------------------------------------------------------
$fx = Join-Path $work 'fixtures'

# Central only, version "1.0": every platform reads it, the code is 10000.
$a = Join-Path $fx 'apps\central'
Write-Fixture $a @{ 'Manifest.json' = '{ "version": "1.0", "name": "Central", "id": "org.example.central",
  "min_size": [300, 400], "default_size": [600, 800], "single_instance": true }' }
foreach ($p in 'windows', 'linux', 'macos', 'ios') {
    $r = Read-Manifest $a $p
    Check "central only [$p] reads" $r.Ok $r.Log
    if ($r.Ok) {
        Check "central only [$p] name" ($r.Vars.NAME -eq 'Central') $r.Vars.NAME
        Check "central only [$p] version 1.0 -> 10000" ($r.Vars.VERSION -eq '1.0' -and $r.Vars.VERSION_CODE -eq '10000') "$($r.Vars.VERSION) $($r.Vars.VERSION_CODE)"
    }
}
$r = Read-Manifest $a 'windows'
Check 'central only [windows] id and sizes' ($r.Vars.ID -eq 'org.example.central' -and $r.Vars.DEF_W -eq '600' -and $r.Vars.SINGLE -eq 'TRUE') "$($r.Vars.ID) $($r.Vars.DEF_W) $($r.Vars.SINGLE)"

# A platform file over it: its keys win, the rest stay central; it may ship another version.
$b = Join-Path $fx 'apps\override'
Write-Fixture $b @{
    'Manifest.json' = '{ "version": "1.2.3", "version_code": 7, "platforms": ["windows", "linux"], "name": "Over",
      "id": "org.example.over", "description": "central words", "single_instance": true }'
    'WindowsManifest.json' = '{ "id": "over", "publisher": "Me", "version": "2.0.0", "single_instance": false }'
    'LinuxManifest.json' = '{ "description": "q\"uote back\\slash semi;colon", "categories": "Office;" }'
    'LinuxManifest.lite.json' = '{ "name": "Over Lite", "id": "org.example.overlite" }'
}
$r = Read-Manifest $b 'windows'
Check 'override [windows] platform keys win' ($r.Vars.ID -eq 'over' -and $r.Vars.SINGLE -eq 'FALSE' -and $r.Vars.PUBLISHER -eq 'Me') "$($r.Vars.ID) $($r.Vars.SINGLE) $($r.Vars.PUBLISHER)"
Check 'override [windows] central keys stay' ($r.Vars.NAME -eq 'Over' -and $r.Vars.DESCRIPTION -eq 'central words') "$($r.Vars.NAME) / $($r.Vars.DESCRIPTION)"
Check 'override [windows] platform version, its own code' ($r.Vars.VERSION -eq '2.0.0' -and $r.Vars.VERSION_CODE -eq '7') "$($r.Vars.VERSION) $($r.Vars.VERSION_CODE)"
Check 'override [windows] the app headers get the platform version too' ($r.Vars.APP_VERSION -eq '2.0.0' -and $r.Vars.APP_VERSION_CODE -eq '7') "$($r.Vars.APP_VERSION) $($r.Vars.APP_VERSION_CODE)"
$r = Read-Manifest $b 'linux'
Check 'override [linux] the app headers get the central version' ($r.Vars.APP_VERSION -eq '1.2.3') $r.Vars.APP_VERSION
Check 'override [linux] central version and code' ($r.Vars.VERSION -eq '1.2.3' -and $r.Vars.VERSION_CODE -eq '7') "$($r.Vars.VERSION) $($r.Vars.VERSION_CODE)"
Check 'override [linux] quotes, backslashes, semicolons survive the merge' ($r.Vars.DESCRIPTION -ceq 'q"uote back\slash semi;colon') $r.Vars.DESCRIPTION
Check 'override [linux] booleans survive the merge' ($r.Vars.SINGLE -eq 'TRUE') $r.Vars.SINGLE
# Variants: the plain platform file suffixed, or the variant's own file over Manifest.json.
$r = Read-Manifest $b 'windows' 'lite'
Check 'variant without a file [windows] is suffixed' ($r.Vars.NAME -eq 'Over (lite)' -and $r.Vars.ID -eq 'over-lite') "$($r.Vars.NAME) $($r.Vars.ID)"
$r = Read-Manifest $b 'linux' 'lite'
Check 'variant with a file [linux] takes it over Manifest.json' ($r.Vars.NAME -eq 'Over Lite' -and $r.Vars.ID -eq 'org.example.overlite' -and $r.Vars.DESCRIPTION -eq 'central words') "$($r.Vars.NAME) $($r.Vars.ID) $($r.Vars.DESCRIPTION)"
# No version anywhere: 1.0 (code 10000), on Android too; the app headers get it.
$c = Join-Path $fx 'apps\noversion'
Write-Fixture $c @{ 'Manifest.json' = '{ "name": "No Version", "id": "org.example.nover" }' }
foreach ($p in 'android', 'windows') {
    $r = Read-Manifest $c $p
    Check "no version [$p] is 1.0" ($r.Ok -and $r.Vars.VERSION -eq '1.0' -and $r.Vars.VERSION_CODE -eq '10000' -and $r.Vars.APP_VERSION -eq '1.0') "$($r.Vars.VERSION) $($r.Vars.VERSION_CODE) $($r.Vars.APP_VERSION) $($r.Log)"
}
# A byte order mark (Windows PowerShell 5.1's Set-Content -Encoding UTF8), and control characters a
# platform file escapes (\b, \f, \u0001) carried through the merge.
$d = Join-Path $fx 'apps\bom'
New-Item -ItemType Directory -Force -Path $d | Out-Null
Set-Content -LiteralPath (Join-Path $d 'CMakeLists.txt') -Value 'cmake_minimum_required(VERSION 3.22)' -Encoding UTF8
[IO.File]::WriteAllText((Join-Path $d 'Manifest.json'), '{ "version": "3.1", "name": "Bom", "id": "org.example.bom" }', (New-Object Text.UTF8Encoding $true))
[IO.File]::WriteAllText((Join-Path $d 'LinuxManifest.json'), '{ "description": "a\bb\fc\u0001d" }', (New-Object Text.UTF8Encoding $true))
$r = Read-Manifest $d 'linux'
Check 'byte order marks: CMake reads both files' ($r.Ok -and $r.Vars.NAME -eq 'Bom' -and $r.Vars.VERSION -eq '3.1') $r.Log
Check 'control characters survive the merge' ($r.Ok -and $r.Json.description -ceq "a`bb`fc$([char]1)d") $r.Log
$py = (& $python -I -B (Join-Path $repo 'tools\linux\manifest_apps.py') merged $d linux) -join "`n"
Check 'byte order marks: manifest_apps.py reads both files' ($LASTEXITCODE -eq 0 -and ($py | ConvertFrom-Json).name -eq 'Bom') $py
Check 'byte order marks: Get-DilManifest reads both files' ((Get-DilManifest $d 'linux')['name'] -eq 'Bom')

# "dil" (dil-use.cmake reads it): a version, a selector (DIL_VERSIONS.md) or "local", left alone by
# every platform.
$dk = 0
foreach ($dv in '1.0.0', '1.0.0.1', '1', '1.', '1.*', '1.2.*', '1.2.3.', 'local') {
    $dk++
    $e = Join-Path $fx "dilkey\$dk"   # not under apps\: the discovery checks below count those
    Write-Fixture $e @{ 'Manifest.json' = "{ ""name"": ""D"", ""id"": ""org.example.d"", ""dil"": ""$dv"" }" }
    foreach ($p in 'android', 'windows', 'macos') {
        $r = Read-Manifest $e $p
        Check "dil `"$dv`" [$p] reads" ($r.Ok -and $r.Vars.VERSION -eq '1.0') $r.Log
    }
}

# "platforms" refuses the others.
$r = Read-Manifest $b 'macos' -CheckPlatform
Check 'platforms leaves macos out: refused' ((-not $r.Ok) -and $r.Log -match 'not macos') $r.Log
$r = Read-Manifest $b 'linux' -CheckPlatform
Check 'platforms lists linux: built' $r.Ok $r.Log

# Errors name the file.
$bad = @(
    @{ Name = 'unknown central key'; Files = @{ 'Manifest.json' = '{ "nmae": "x" }' }; P = 'windows'; Want = 'Manifest.json: unknown key "nmae"' },
    @{ Name = 'unknown platform key'; Files = @{ 'Manifest.json' = '{ "name": "x" }'; 'WindowsManifest.json' = '{ "categories": "x" }' }; P = 'windows'; Want = 'WindowsManifest.json: unknown key "categories"' },
    @{ Name = 'bad platforms entry'; Files = @{ 'Manifest.json' = '{ "platforms": ["windows", "amiga"] }' }; P = 'windows'; Want = 'platforms\[1\] "amiga"' },
    @{ Name = 'bad version'; Files = @{ 'Manifest.json' = '{ "version": "1.x" }' }; P = 'linux'; Want = 'version "1.x"' },
    @{ Name = 'bad platform version_code'; Files = @{ 'Manifest.json' = '{ "name": "x" }'; 'LinuxManifest.json' = '{ "version_code": "abc" }' }; P = 'linux'; Want = 'LinuxManifest.json: version_code' },
    @{ Name = 'no manifest at all for Windows'; Files = @{}; P = 'windows'; Want = 'needs a Manifest.json or a WindowsManifest.json' },
    @{ Name = 'bad dil version'; Files = @{ 'Manifest.json' = '{ "name": "x", "dil": "v1.0.0" }' }; P = 'linux'; Want = 'dil "v1.0.0" is a DIL version' },
    @{ Name = 'dil selector past the build part'; Files = @{ 'Manifest.json' = '{ "name": "x", "dil": "1.2.3.4.*" }' }; P = 'linux'; Want = 'dil "1.2.3.4.*" is a DIL version' },
    @{ Name = 'dil selector wildcard in the middle'; Files = @{ 'Manifest.json' = '{ "name": "x", "dil": "1.*.3" }' }; P = 'linux'; Want = 'dil "1.*.3" is a DIL version' },
    @{ Name = 'dil in a platform file'; Files = @{ 'Manifest.json' = '{ "name": "x" }'; 'WindowsManifest.json' = '{ "dil": "1.0.0" }' }; P = 'windows'; Want = 'WindowsManifest.json: unknown key "dil"' }
)
$i = 0
# (`$case`, not `$c`: that is the third app's folder, which the merges below read.)
foreach ($case in $bad) {
    $i++
    $d = Join-Path $fx "bad$i"
    Write-Fixture $d $case.Files
    $r = Read-Manifest $d $case.P
    # CMake wraps a long message: compare it as one line.
    Check "error: $($case.Name)" ((-not $r.Ok) -and ($r.Log -replace '\s+', ' ') -match $case.Want) $r.Log
}

# --- the three merges agree: CMake's, PowerShell's (Get-DilManifest), Python's (manifest_apps.py) ---
foreach ($app in $a, $b, $c) {
    $rel = $app.Substring($fx.Length + 1)
    foreach ($p in (Get-DilManifestPlatforms $app)) {
        $r = Read-Manifest $app $p -CheckPlatform
        if (-not $r.Ok) { continue }
        $fromCmake = ConvertTo-Canonical $r.Json
        $fromPs = ConvertTo-Canonical (Get-DilManifest $app $p '')
        $py = (& $python -I -B (Join-Path $repo 'tools\linux\manifest_apps.py') merged $app $p) -join "`n"
        $fromPy = ConvertTo-Canonical ($py | ConvertFrom-Json)
        Check "$rel [$p] PowerShell merge = CMake merge" ($fromPs -eq $fromCmake) "`n  ps    $fromPs`n  cmake $fromCmake"
        Check "$rel [$p] Python merge = CMake merge" ($fromPy -eq $fromCmake) "`n  py    $fromPy`n  cmake $fromCmake"
    }
}

# --- the build scripts' discovery ---------------------------------------------------------------------
$found = @(Find-DilManifestApps $fx 'linux' @('apps') | ForEach-Object { "$($_.Dir.Substring($fx.Length + 1))|$($_.Variant)" })
Check 'Find-DilManifestApps: platforms and variants' (($found -join ',') -eq 'apps\bom|,apps\central|,apps\noversion|,apps\override|,apps\override|lite') ($found -join ',')
$found = @(Find-DilManifestApps $fx 'macos' @('apps') | ForEach-Object { $_.Dir.Substring($fx.Length + 1) })
Check 'Find-DilManifestApps: a platform left out is skipped' (($found -join ',') -eq 'apps\bom,apps\central,apps\noversion') ($found -join ',')
$py = @(& $python -I -B (Join-Path $repo 'tools\linux\manifest_apps.py') list $fx linux apps)
Check 'manifest_apps.py list: the same builds' (($py -join ',') -eq 'apps/bom,apps/central,apps/noversion,apps/override,apps/override:lite') ($py -join ',')

# --- Android: Manifest.json's name into a manifest with no android:label -------------------------------
$xml = Join-Path $fx 'AndroidManifest.xml'
[IO.File]::WriteAllText($xml, "<manifest package=`"org.example.x`" xmlns:android=`"http://schemas.android.com/apk/res/android`">`n    <application`n        android:icon=`"@mipmap/ic_launcher`">`n    </application>`n</manifest>`n")
$outXml = Join-Path $fx 'AndroidManifest.out.xml'
& $python -I -B (Join-Path $repo 'tools\linux\manifest_variant.py') $xml '' $outXml --label 'A & "B"' | Out-Null
$got = [xml](Get-Content -LiteralPath $outXml -Raw)
Check 'manifest_variant.py --label adds the label' ($got.manifest.application.GetAttribute('label', 'http://schemas.android.com/apk/res/android') -eq 'A & "B"') (Get-Content -LiteralPath $outXml -Raw)
& $python -I -B (Join-Path $repo 'tools\linux\manifest_variant.py') $outXml '' $xml --label 'Again' | Out-Null
$got = [xml](Get-Content -LiteralPath $xml -Raw)
Check 'manifest_variant.py --label replaces a label' ($got.manifest.application.GetAttribute('label', 'http://schemas.android.com/apk/res/android') -eq 'Again') (Get-Content -LiteralPath $xml -Raw)
# A name starting with @ or ? is text, not a resource reference: aapt2 wants it escaped.
& $python -I -B (Join-Path $repo 'tools\linux\manifest_variant.py') $xml '' $outXml --label '@Home' | Out-Null
$got = [xml](Get-Content -LiteralPath $outXml -Raw)
Check 'manifest_variant.py --label escapes a leading @' ($got.manifest.application.GetAttribute('label', 'http://schemas.android.com/apk/res/android') -eq '\@Home') (Get-Content -LiteralPath $outXml -Raw)

Write-Host ("Totals: {0} passed, {1} failed" -f $script:passed, $script:failed)
exit ([int]($script:failed -ne 0))
