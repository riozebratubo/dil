<#
.SYNOPSIS
    dilc review 2026-10-18 pass 2, .qry stack: the probes and what each must do.

.DESCRIPTION
    Each case is a .qry in this folder, compiled with build\dilc\bin\dilc.exe
    (out-qry\<name>). `fail` cases must refuse with the phrase; `pass` cases
    must compile clean. The BUG lines say which probes document open findings
    (see the pass-2 report): for those, the expectation written here is the
    behaviour OBSERVED on 2026-10-18, not necessarily the desired one.

.EXAMPLE
    .\tests\regress\compiler-1018-p2\qry_run_all.ps1
#>
[CmdletBinding()]
param([switch] $Show)

$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$here = $PSScriptRoot
$out  = Join-Path $here 'out-qry'
New-Item -ItemType Directory -Force -Path $out | Out-Null

# name, expect ('pass'|'fail'), phrase for a fail, extra args
$cases = @(
    @{ n = 'qry_sanity_group_returning'; e = 'fail'; p = 'group carries defaults only' },
    @{ n = 'qry_bind_in_string';         e = 'fail'; p = 'parameter mark' },             # BUG D: message is for the opposite direction
    @{ n = 'qry_bind_in_comment';        e = 'fail'; p = 'parameter mark' },             # BUG D
    @{ n = 'qry_ensure_check_not';       e = 'fail'; p = 'NOT NULL with no default' },   # BUG A: false positive (see control)
    @{ n = 'qry_ensure_check_not_control'; e = 'pass' },                                 # BUG A control: same ALTER accepted
    @{ n = 'qry_ensure_neg_default';     e = 'pass' },
    @{ n = 'qry_returning_star_baseline';  e = 'fail'; p = 'order differently' },        # control: hand-written * refused
    @{ n = 'qry_returning_star_baseline2'; e = 'pass' },                                 # BUG B: returning "*" escapes the guard
    @{ n = 'qry_insert_default_values';  e = 'fail'; p = 'no column list' },             # BUG C: DEFAULT VALUES false positive
    @{ n = 'qry_dil_versions_select';    e = 'fail'; p = 'no such table' },              # BUG E: runtime makes dil_versions
    @{ n = 'qry_dil_versions_create';    e = 'pass' },                                   # BUG E: compiles, fails on every device
    @{ n = 'qry_hole_edges';             e = 'fail'; p = 'a lone }' },                   # literal } in a fragment wants \}
    @{ n = 'qry_hole_multistmt';         e = 'fail'; p = 'one statement' },
    @{ n = 'qry_hole_in_sql_string';     e = 'pass' },
    @{ n = 'qry_map_nested_member';      e = 'fail'; p = 'expected a declaration' },     # poor message for map a -> x.y
    @{ n = 'qry_text_pk_nullable';       e = 'pass' },                                   # BUG J: TEXT pk inferred non-null (dump)
    @{ n = 'qry_join_dup_columns';       e = 'pass' },                                   # note: later same-named column wins silently
    @{ n = 'qry_upsert_322';             e = 'pass'; a = @('--sqlite', 'android') },
    @{ n = 'qry_upsert_322_default_target'; e = 'pass'; a = @('--sqlite', 'android') },  # BUG G: WHERE "k" = NULL dead UPDATE
    @{ n = 'qry_enum_dup_values';        e = 'pass' },                                   # BUG F: emits duplicate case labels
    @{ n = 'qry_list_bind_eq';           e = 'pass' },                                   # BUG I: list bind outside IN compiles
    @{ n = 'qry_use_twice';              e = 'pass' },                                   # note: where/require silently doubled
    @{ n = 'qry_values_col_count';       e = 'pass' },                                   # BUG H: forms differ, expect_columns pinned
    @{ n = 'qry_baseline_trigger_ws';    e = 'pass' },
    @{ n = 'qry_baseline_trigger_diff';  e = 'fail'; p = 'trigger BUMP is not the same' }
)

$bad = 0
foreach ($c in $cases)
{
    $args = @()
    if ($c.a) { $args = $c.a }
    $o = & $dilc @args (Join-Path $here ($c.n + '.qry')) -o (Join-Path $out $c.n) 2>&1 | Out-String
    $failed = $o -match 'error:'
    $ok = if ($c.e -eq 'fail') { $failed -and ($o -like ('*' + $c.p + '*')) } else { -not $failed }
    if ($ok) { if (-not $Show) { "  ok    $($c.n)" } }
    else     { "  FAIL  $($c.n)`n$o"; ++$bad }
    if ($Show) { "  ----  $($c.n)`n$o" }
}
if ($bad) { "FAILED: $bad case(s) changed behaviour"; exit 1 }
"all $($cases.Count) probes behave as recorded (2026-10-18)"
exit 0
