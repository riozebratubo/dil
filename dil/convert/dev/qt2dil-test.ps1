<#
.SYNOPSIS
    The qt2dil host suite: small Qt projects in, expected DIL out.

.DESCRIPTION
    Each directory under dil\convert\dev\cases\ is one case:

        <case>\in\           a tiny Qt project (CMakeLists.txt, main.cpp, qml\, src\ ...)
        <case>\expect\       files the conversion must produce, at their output paths (ui\main.dil,
                             src\app.h ...), compared with line endings and trailing blanks ignored
        <case>\check.txt     optional, one check per line:
                                 metric <name> <op> <n>      conversion.json metrics: todos, elements, elements_ok,
                                                             members, members_ok, cpp_flags, cpp_rewrites, gap_sites
                                 contains <file> <text>      the output file holds the text
                                 absent <file> <text>        ...does not
                                 todo <rule> <count>         exactly that many TODOs of the rule in conversion.json
                                 compiles <file.dil>         dilc (this tree's) accepts the output file
        <case>\args.txt      optional extra qt2dil arguments, one line

    The output goes to build\qt2dil-tests\<case>\, never to converted\, samples\ or out\.

    -Accept rewrites <case>\expect\ from the current output (look at the diff before committing it).
    Run in the foreground; the cases are small.

.EXAMPLE
    .\dil\convert\dev\qt2dil-test.ps1
    .\dil\convert\dev\qt2dil-test.ps1 -Case rule-imports
    .\dil\convert\dev\qt2dil-test.ps1 -Case rule-imports -Accept
#>
[CmdletBinding()]
param(
    [string[]] $Case = @(),
    [switch]   $Accept,
    [string]   $Exe = 'build\qt2dil\bin\qt2dil.exe',
    [string]   $Dilc = 'build\qt2dil\Release\dilc.exe'
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path (Split-Path $PSScriptRoot -Parent) -Parent) -Parent
Set-Location $root
$casesDir = Join-Path $root 'dil\convert\dev\cases'
$outRoot  = Join-Path $root 'build\qt2dil-tests'
if (-not (Test-Path $Exe)) { throw "no ${Exe}: run dil\convert\dev\build-qt2dil.ps1" }

function Norm([string] $s) { ($s -replace "`r`n", "`n").TrimEnd() }

$cases = if ($Case.Count) { $Case } else { (Get-ChildItem $casesDir -Directory | Sort-Object Name).Name }
$pass = 0; $fail = 0
foreach ($name in $cases) {
    $dir = Join-Path $casesDir $name
    $out = Join-Path $outRoot $name
    if (Test-Path $out) { Remove-Item -Recurse -Force $out }
    $extra = @()
    $argsFile = Join-Path $dir 'args.txt'
    if (Test-Path $argsFile) { $extra = (Get-Content $argsFile -Raw).Trim() -split '\s+' }
    $log = & $Exe (Join-Path $dir 'in') $out @extra 2>&1 | Out-String
    $problems = @()
    if ($LASTEXITCODE -ne 0) { $problems += "qt2dil exit $LASTEXITCODE`n$log" }

    $expectDir = Join-Path $dir 'expect'
    if ($Accept) {
        if (Test-Path $expectDir) { Remove-Item -Recurse -Force $expectDir }
        $existing = Join-Path $dir 'expect.list'
        if (Test-Path $existing) {
            foreach ($rel in (Get-Content $existing)) {
                if (-not $rel.Trim()) { continue }
                $dst = Join-Path $expectDir $rel
                New-Item -ItemType Directory -Force (Split-Path $dst) | Out-Null
                Copy-Item (Join-Path $out $rel) $dst
            }
        }
        Write-Host "accepted    $name"
        continue
    }
    if (Test-Path $expectDir) {
        foreach ($f in Get-ChildItem $expectDir -Recurse -File) {
            $rel = $f.FullName.Substring($expectDir.Length + 1)
            $got = Join-Path $out $rel
            if (-not (Test-Path $got)) { $problems += "missing output $rel"; continue }
            if ((Norm (Get-Content $f.FullName -Raw)) -ne (Norm (Get-Content $got -Raw))) {
                $problems += "differs: $rel`n--- expected`n$(Norm (Get-Content $f.FullName -Raw))`n--- got`n$(Norm (Get-Content $got -Raw))"
            }
        }
    }
    $checkFile = Join-Path $dir 'check.txt'
    if (Test-Path $checkFile) {
        $json = $null
        $jsonPath = Join-Path $out 'conversion.json'
        if (Test-Path $jsonPath) { $json = Get-Content $jsonPath -Raw | ConvertFrom-Json }
        foreach ($line in (Get-Content $checkFile)) {
            $l = $line.Trim()
            if (-not $l -or $l.StartsWith('#')) { continue }
            $w = $l -split '\s+', 3
            switch ($w[0]) {
                'metric' {
                    $p = $l -split '\s+'
                    $v = $json.metrics.($p[1]); $n = [double]$p[3]
                    $ok = switch ($p[2]) { '=' { $v -eq $n } '<=' { $v -le $n } '>=' { $v -ge $n } '<' { $v -lt $n } '>' { $v -gt $n } }
                    if (-not $ok) { $problems += "metric $($p[1]) is $v, wanted $($p[2]) $n" }
                }
                'contains' {
                    $parts = $l -split '\s+', 3
                    $t = if (Test-Path (Join-Path $out $parts[1])) { Norm (Get-Content (Join-Path $out $parts[1]) -Raw) } else { '' }
                    if (-not $t.Contains($parts[2])) { $problems += "$($parts[1]) lacks: $($parts[2])" }
                }
                'absent' {
                    $parts = $l -split '\s+', 3
                    $t = if (Test-Path (Join-Path $out $parts[1])) { Norm (Get-Content (Join-Path $out $parts[1]) -Raw) } else { '' }
                    if ($t.Contains($parts[2])) { $problems += "$($parts[1]) still has: $($parts[2])" }
                }
                'todo' {
                    $p = $l -split '\s+'
                    $n = @($json.todos | Where-Object { $_.rule -like "$($p[1])*" }).Count
                    if ($n -ne [int]$p[2]) { $problems += "todo $($p[1]): $n, wanted $($p[2])" }
                }
                'compiles' {
                    $parts = $l -split '\s+', 2
                    # An app that asked for AUDIO (QtMultimedia) has the audio elements.
                    $mod = @()
                    $cm  = Join-Path $out 'CMakeLists.txt'
                    if ((Test-Path $cm) -and (Get-Content $cm -Raw).Contains("`n    AUDIO ")) { $mod = @('--module', 'audio') }
                    $r = & $Dilc (Join-Path $out $parts[1]) --check --style material2 --argb-colors @mod 2>&1 | Out-String
                    if ($LASTEXITCODE -ne 0) { $problems += "dilc refuses $($parts[1]): $r" }
                }
                default { $problems += "unknown check '$l'" }
            }
        }
    }
    if ($problems.Count) {
        $fail++
        Write-Host "FAIL        $name"
        foreach ($p in $problems) { Write-Host ('            ' + ($p -replace "`n", "`n            ")) }
    } else {
        $pass++
        Write-Host "ok          $name"
    }
}
if (-not $Accept) { Write-Host "$pass passed, $fail failed" }
if ($fail) { exit 1 }
