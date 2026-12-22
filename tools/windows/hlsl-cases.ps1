<#
.SYNOPSIS
    W4's cases: each tools\windows\hlsl-cases\*.dil AND every shared shader
    case in tools\linux\spirv-cases (the one subset, so the same corpus runs
    against every backend -- dilc review 2026-10-18; msl-cases.sh had reused
    it from the start) is compiled by dilc with --hlsl-fxc, and its first
    line says what must happen:

        // expect: ok             the GLSL translates and fxc compiles it
        // expect: <text>         dilc fails, and <text> is part of what it prints

    Builds nothing: dilc must exist (build.ps1 or preview.ps1 made it). Runs in the
    Visual Studio environment only for fxc's path; the SDK's fxc is found.

.EXAMPLE
    tools\windows\hlsl-cases.ps1
#>
param(
    [switch] $Quiet,
    # Another dilc (relative to the repo root), and where its output goes --
    # agents running at once each pass their own (dilc review 2026-10-19).
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    [string] $Out = 'build\hlsl-cases'
)

$ErrorActionPreference = 'Stop'
$root = (Resolve-Path (Join-Path $PSScriptRoot '..\..')).Path
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build an app first" }
$fxc = Get-ChildItem "${env:ProgramFiles(x86)}\Windows Kits\10\bin\*\x64\fxc.exe" |
    Sort-Object FullName | Select-Object -Last 1
if (-not $fxc) { throw 'fxc.exe not found (Windows SDK)' }
$out = Join-Path $root $Out
New-Item -ItemType Directory -Force $out | Out-Null

$pass = 0; $fail = 0
$cases = @(Get-ChildItem (Join-Path $PSScriptRoot 'hlsl-cases') -Filter '*.dil') +
         @(Get-ChildItem (Join-Path $root 'tools\linux\spirv-cases') -Filter '*.dil')
foreach ($case in ($cases | Sort-Object Name)) {
    $first = (Get-Content $case.FullName -TotalCount 1)
    if ($first -notmatch '^// expect: (.*)$') { throw "$($case.Name): no '// expect:' line" }
    $expect = $Matches[1].Trim()
    $ErrorActionPreference = 'Continue'
    $text = (& $dilc $case.FullName -o $out --namespace cases --hlsl-fxc $fxc.FullName 2>&1 | ForEach-Object { "$_" }) -join "`n"
    $code = $LASTEXITCODE
    $ErrorActionPreference = 'Stop'
    $ok = if ($expect -eq 'ok') { $code -eq 0 } else { $code -ne 0 -and $text.Contains($expect) }
    if ($ok) { ++$pass; if (-not $Quiet) { '{0,-30} ok' -f $case.Name } }
    else {
        ++$fail
        '{0,-30} FAIL (expected: {1}; dilc exit {2})' -f $case.Name, $expect, $code
        $text -split "`n" | Select-Object -First 8 | ForEach-Object { "    $_" }
    }
}
"$pass passed, $fail failed"
if ($fail) { exit 1 }
