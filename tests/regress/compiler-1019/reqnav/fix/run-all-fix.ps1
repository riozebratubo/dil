<#
.SYNOPSIS
    dilc review 2026-10-19, fix round, area `reqnav`: everything the fixes were
    checked with, against build\fix1019-reqnav\dilc.exe (or -Dilc). Foreground.

      1. the review's probes (..\*.req, ..\*.nav, the shells) through
         fix\run-probe.ps1 (dilc + NDK clang -fsyntax-only)
      2. the routed-screen probe (RN-7 + held-by-ancestry + reload):
         rs_shell.dil --routes rs_app.nav, rs_pages.dil
      3. req-error-test, nav-error-test (cases inline in the runners)
      4. req-unit / req-element / req-live dtests, navtest (fix\navtest)

.EXAMPLE
    pwsh -File tests\regress\compiler-1019\reqnav\fix\run-all-fix.ps1
#>
[CmdletBinding()]
param([string] $Dilc = 'build\fix1019-reqnav\dilc.exe', [switch] $NoDtests)
$ErrorActionPreference = 'Continue'
$root = '.'
$here = $PSScriptRoot
$up   = Split-Path $here
$out  = Join-Path $root 'build\fix1019-reqnav'
$probe = Join-Path $here 'run-probe.ps1'

function Step([string] $title, [scriptblock] $body) {
    Write-Host ""
    Write-Host "===== $title"
    & $body 2>&1 | ForEach-Object { "$_" }
}

# 1. the review's probes
foreach ($c in 'req_block_std.req', 'req_block_place.req', 'req_block_result.req', 'req_block_jmap.req',
               'req_block_dil.req', 'reqns.req', 'req_member_std.req', 'req_member_same_as_type.req',
               'req_owned_paths.req', 'req_timeout_big.req', 'req_real_inf.req', 'req_ctype_crlf.req',
               'req_curl_pin.req', 'req_http_form_raw.req', 'req_use_cross_place.req',
               'req_urlless_post.req', 'req_head_json.req',
               'nav_param_dil.nav', 'nav_param_std.nav', 'nav_table_dil.nav', 'nav_table_std.nav',
               'nav_param_names.nav', 'nav_default_brace.nav', 'nav_route_named_reload.nav',
               'nav_reload_after_path.nav', 'nav_reload_before_popup.nav', 'nav_reload.nav',
               'nav_reload_one.nav', 'nav_base_props.nav') {
    Step $c { & $probe $c -Dilc $Dilc }
}
foreach ($c in 'nav_struct_seg', 'nav_badenum', 'nav_badenum2') {
    Step "$c.nav (+ types.dil)" {
        $o = Join-Path $out "probes\$c"
        New-Item -ItemType Directory -Force $o | Out-Null
        & $Dilc "$up\types.dil" -o $o | Out-Null
        & $probe "$c.nav" -Dilc $Dilc
    }
}
$ctl = Join-Path $out 'probes\controls'
if (-not (Test-Path (Join-Path $ctl 'button.dil.h'))) {
    & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $Dilc -Out $ctl
}
& $Dilc (Join-Path $root 'dil\controls\nav\navigator.dil') -o $ctl --controls (Join-Path $root 'dil\controls') --style material
foreach ($s in @(@('nav_reload_shell.dil', 'nav_reload.nav'),
                 @('nav_reload_one_shell.dil', 'nav_reload_one.nav'),
                 @('nav_oncompleted_shell.dil', 'nav_reload_one.nav'),
                 @('nav_two_comps_shell.dil', 'nav_reload_one.nav'),
                 @('nav_names_shell.dil', 'nav_reload_one.nav'),
                 @('nav_base_props_shell.dil', 'nav_base_props.nav'))) {
    Step "$($s[0]) --routes $($s[1])" { & $probe $s[0] -Nav $s[1] -Also pages.dil -Dilc $Dilc }
}
Step 'nav_import_calls_pages.dil --routes nav_import_calls.nav (RN-7)' {
    & $probe nav_import_calls_pages.dil -Nav nav_import_calls.nav -Dilc $Dilc
}

# 2. the routed screen
Step 'rs_shell.dil --routes rs_app.nav (+ rs_pages.dil)' {
    & $probe rs_shell.dil -Nav rs_app.nav -Also rs_pages.dil -Dilc $Dilc -Extra '--nav-notes'
}

# 3. the error suites
Step 'req-error-test' { & pwsh -NoProfile -File (Join-Path $root 'tests\net-req\req-error-test.ps1') -Quiet -Dilc $Dilc -Work (Join-Path $out 'req-error-test') }
Step 'nav-error-test' { & pwsh -NoProfile -File (Join-Path $root 'tests\controls-nav\nav-error-test.ps1') -Quiet -Dilc $Dilc -Work (Join-Path $out 'nav-error-test') }

if ($NoDtests) { return }

# 4. the dtests
Step 'req-unit-dtest' { & pwsh -NoProfile -File (Join-Path $root 'tests\net-req\req-unit-dtest.ps1') -Quiet -Dilc $Dilc -Work (Join-Path $out 'req-unit-dtest') }
Step 'req-element-dtest' { & pwsh -NoProfile -File (Join-Path $root 'tests\net-req\req-element-dtest.ps1') -Quiet -Dilc $Dilc -Work (Join-Path $out 'req-element-dtest') }
Step 'req-live-dtest' { & pwsh -NoProfile -File (Join-Path $root 'tests\net-req\req-live-dtest.ps1') -Quiet -Dilc $Dilc -Work (Join-Path $out 'req-live-dtest') }
Step 'navtest (fix\navtest: DILC_EXE = this dilc)' {
    & pwsh -NoProfile -File (Join-Path $root 'tests\harness\cmake-suite.ps1') -Dir (Join-Path $here 'navtest') -Work (Join-Path $out 'navtest')
}
