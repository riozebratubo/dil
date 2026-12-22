<#
.SYNOPSIS
    The dilc review of 2026-10-28's compile-time cases: dilc run on every
    tests\lang-logic-types\dilc-1028-cases\*.dil with the shipped controls.

.DESCRIPTION
    A case's first line says what must happen:

        // expect: ok        dilc succeeds, and the C++ it wrote is then
                             syntax-checked with cl /Zs against the material
                             controls (generated once into the work folder)
        // expect: <text>    dilc fails -- exits 1, not a crash -- and prints <text>

    and any number of lines after it add to that:

        // has: <text>       dilc prints <text> (a warning, say)
        // absent: <text>    dilc does not print <text>
        // lines: exact      (an ok case) every #line in the C++ that puts the
                             generated file's own numbering back is right
        // emits: <text>     (an ok case) the generated .h or .cpp holds <text>
        // omits: <text>     (an ok case) ...and holds no <text>
        // order: a | b      (an ok case) ...holds a, then b after it
        // also: <file>      a file the case imports, relative to it, compiled
                             first into the same folder (its header is included)

    Generated files go to build\dilc-1028-cases\.

.EXAMPLE
    .\tests\lang-logic-types\dilc-1028-cases-test.ps1
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\dilc\bin\dilc.exe',
    # Print only what failed, and the count.
    [switch] $Quiet
)

$ErrorActionPreference = 'Stop'
$root = Split-Path (Split-Path $PSScriptRoot -Parent) -Parent
$dilc = Join-Path $root $Dilc
if (-not (Test-Path $dilc)) { throw "no dilc at $dilc; build first" }
$ctlRoot = Join-Path $root 'dil\controls'

$work = Join-Path $root 'build\dilc-1028-cases'
# The material controls, for the ok cases' C++ to include: generated once into build\dt-objs,
# shared with the other suites (tests\harness\dil-cl.ps1). Use-DilVcEnv puts cl on the PATH once, not
# vcvars64.bat once a case.
. (Join-Path $root 'tests\harness\dil-cl.ps1')
$gen = Get-DilControls -Dilc $dilc -Style material
Use-DilVcEnv

$failed = 0
$total  = 0
foreach ($case in Get-ChildItem (Join-Path $PSScriptRoot 'dilc-1028-cases') -Filter *.dil | Sort-Object Name) {
    $head   = @(Get-Content $case.FullName -TotalCount 12)
    $expect = ($head[0] -replace '^//\s*expect:\s*', '').Trim()
    $has    = @($head | Where-Object { $_ -match '^//\s*has:' }    | ForEach-Object { ($_ -replace '^//\s*has:\s*', '').Trim() })
    $absent = @($head | Where-Object { $_ -match '^//\s*absent:' } | ForEach-Object { ($_ -replace '^//\s*absent:\s*', '').Trim() })
    $emits  = @($head | Where-Object { $_ -match '^//\s*emits:' }  | ForEach-Object { ($_ -replace '^//\s*emits:\s*', '').Trim() })
    $omits  = @($head | Where-Object { $_ -match '^//\s*omits:' }  | ForEach-Object { ($_ -replace '^//\s*omits:\s*', '').Trim() })
    $also   = @($head | Where-Object { $_ -match '^//\s*also:' }   | ForEach-Object { ($_ -replace '^//\s*also:\s*', '').Trim() })
    $order  = @($head | Where-Object { $_ -match '^//\s*order:' }  | ForEach-Object { ($_ -replace '^//\s*order:\s*', '').Trim() })

    $out = Join-Path $work $case.BaseName
    New-Item -ItemType Directory -Force $out | Out-Null
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    foreach ($a in $also) {
        & $dilc (Join-Path $case.DirectoryName $a) -o $out --controls $ctlRoot --style material 2>&1 | Out-Null
    }
    $log  = (& $dilc $case.FullName -o $out --controls $ctlRoot --style material 2>&1 |
             ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev

    $why = @()
    if ($expect -eq 'ok') {
        if ($code -ne 0) { $why += "dilc exited $code" }
        else {
            $cpp = Join-Path $out ($case.BaseName + '.dil.cpp')
            $cl = (& cmd /d /c "cl /nologo /std:c++17 /EHsc /W4 /Zs /DNOMINMAX /D_CRT_SECURE_NO_WARNINGS /I$root /I$gen /I$out $cpp 2>&1" |
                    ForEach-Object { "$_" } | Where-Object { $_ -match 'error|warning' }) -join "`n"
            if ($LASTEXITCODE -ne 0 -or $cl) { $why += "the C++ does not compile cleanly:`n$cl" }
            $made = (Get-Content -Raw $cpp) + (Get-Content -Raw ($cpp -replace '\.cpp$', '.h'))
            foreach ($t in $emits) { if (-not $made.Contains($t)) { $why += "the C++ has no '$t'" } }
            foreach ($t in $omits) { if ($made.Contains($t))      { $why += "the C++ has '$t'" } }
            # `// order: a | b | c`: each comes after the one before it in the C++.
            foreach ($line in $order) {
                $at = -1
                foreach ($t in ($line -split '\s*\|\s*')) {
                    $next = $made.IndexOf($t, $at + 1)
                    if ($next -lt 0) { $why += "the C++ has no '$t' after the one before it in '$line'"; break }
                    $at = $next
                }
            }
            # `// lines: exact`: every #line that gives the generated file its
            # own numbering back names the line after it.
            if ($head -match '^//\s*lines:\s*exact') {
                $lines = Get-Content $cpp
                for ($i = 0; $i -lt $lines.Count; $i++) {
                    if ($lines[$i] -match '^#line (\d+) ".*\.dil\.cpp"$' -and [int]$Matches[1] -ne $i + 2) {
                        $why += "line $($i + 1) says #line $($Matches[1]), not $($i + 2)"
                        break
                    }
                }
            }
        }
    } else {
        if ($code -ne 1)              { $why += "dilc exited $code, not 1" }
        if (-not $log.Contains($expect)) { $why += "no '$expect'" }
    }
    foreach ($t in $has)    { if (-not $log.Contains($t)) { $why += "no '$t'" } }
    foreach ($t in $absent) { if ($log.Contains($t))      { $why += "'$t' was said" } }

    if (-not $why) {
        if (-not $Quiet) { Write-Host ("PASS  {0}" -f $case.Name) -ForegroundColor Green }
    } else {
        $failed++
        Write-Host ("FAIL  {0}: {1}" -f $case.Name, ($why -join '; ')) -ForegroundColor Red
        ($log -split "`n") | ForEach-Object { Write-Host "      $_" }
    }
    $total++
}

Write-Host ''
if ($failed) { Write-Host "$failed of $total case(s) failed" -ForegroundColor Red }
else         { Write-Host "all $total cases passed" -ForegroundColor Green }
exit $failed
