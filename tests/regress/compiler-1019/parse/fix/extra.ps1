<#
.SYNOPSIS
    The parse_ fixes cases.ps1 cannot see from its expect line alone (dilc review
    2026-10-19 fix round, area parse): how many errors a file gives, what the
    generated C++ says, and the linter on a derived root.

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\parse\fix\extra.ps1 -Dilc build\fix1019-parse\dilc.exe
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\fix1019-parse\dilc.exe',
    [string] $Out  = 'build\fix1019-parse\extra'
)

$ErrorActionPreference = 'Stop'
$root  = '.'
$dilc  = Join-Path $root $Dilc
$out   = Join-Path $root $Out
$cases = Join-Path $root 'tests\regress\compiler-1019\cases'
$probe = Join-Path $root 'tests\regress\compiler-1019\parse'
New-Item -ItemType Directory -Force $out | Out-Null

$failed = 0
function Run([string] $file, [string[]] $more = @()) {
    $prev = $ErrorActionPreference
    $ErrorActionPreference = 'Continue'
    $log = (& $dilc $file -o $out @more 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $ErrorActionPreference = $prev
    return $log
}
function Check([string] $name, [bool] $ok, [string] $detail) {
    if ($ok) { Write-Host "PASS  $name" -ForegroundColor Green }
    else {
        $script:failed++
        Write-Host "FAIL  $name" -ForegroundColor Red
        ($detail -split "`n") | ForEach-Object { Write-Host "      $_" }
    }
}
function ErrorCount([string] $log) { return ([regex]::Matches($log, ': error: ')).Count }

# One error each, not a cascade.
foreach ($c in @('parse_p07_local_base_err', 'parse_p12_missing_rhs', 'parse_p12b_missing_value_prop',
                 'parse_p14_try', 'parse_p20_deep_literal', 'parse_i_shader_comment',
                 'parse_p11b_property_noname', 'parse_p11c_alias_noprop', 'parse_p11d_signal_alone')) {
    $log = Run (Join-Path $cases "$c.dil") @('--check')
    Check "$c gives one error" ((ErrorCount $log) -eq 1) $log
}

# P-9: the nested template reads `a`, not the text "{a}".
$log = Run (Join-Path $cases 'parse_p09_nested_template.dil')
$cpp = Get-Content (Join-Path $out 'parse_p09_nested_template.dil.cpp') -Raw
Check 'parse_p09 nested template interpolates' (($cpp -notmatch '"inner \{a\}"') -and ($cpp -match 'inner ')) $log

# P-16: 1.e5 is 100000.
$log = Run (Join-Path $cases 'parse_p16_exponent.dil')
$cpp = Get-Content (Join-Path $out 'parse_p16_exponent.dil.cpp') -Raw
Check 'parse_p16 1.e5 is 100000' ($cpp -match '100000\.0f') $log

# P-1: no write through the null AccessibleAttached.
$log = Run (Join-Path $cases 'parse_p01_a11y_state.dil')
$cpp = Get-Content (Join-Path $out 'parse_p01_a11y_state.dil.cpp') -Raw
Check 'parse_p01 no accessible-> without --accessibility' ($cpp -notmatch 'accessible->') $log

# P-3: the derived delegate picks the row when clicked.
$log = Run (Join-Path $cases 'parse_p03_derived_delegate_index.dil')
$cpp = Get-Content (Join-Path $out 'parse_p03_derived_delegate_index.dil.cpp') -Raw
Check 'parse_p03 derived delegate calls pick' ($cpp -match 'fn_pick\(') $log

# P-10: the linter hears the user's own handler on a derived root without an id.
$log = Run (Join-Path $probe 'p48d_lint_empty_handler_derived.dil') @('--lint')
Check 'p48d lint empty-handler on a derived root' ($log -match 'empty-handler') $log

# P-13: DIL's `if (a + b) / 2 > c { }` still divides.
$log = Run (Join-Path $cases 'parse_p13_regex_after_op.dil')
$cpp = Get-Content (Join-Path $out 'parse_p13_regex_after_op.dil.cpp') -Raw
Check 'parse_p13 if (a) / 2 divides' ($cpp -match '\(float\)\(2\)\) > 0') $log

Write-Host ''
if ($failed) { Write-Host "$failed check(s) failed" -ForegroundColor Red } else { Write-Host 'all checks passed' -ForegroundColor Green }
exit $failed
