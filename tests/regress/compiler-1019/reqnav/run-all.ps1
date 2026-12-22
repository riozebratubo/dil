<#
.SYNOPSIS
    dilc review 2026-10-19, area `reqnav`: every probe of the .req and .nav
    front ends, in order, through run-probe.ps1. Output lands under
    build\compiler-1019\reqnav\<case>\. Read reqnav-report.md (one level up)
    for what each one shows; the interesting ones are those where dilc exits 0
    and clang does not.

.EXAMPLE
    .\tests\regress\compiler-1019\reqnav\run-all.ps1
#>
[CmdletBinding()]
param()
$ErrorActionPreference = 'Continue'
$here = $PSScriptRoot
$root = '.'
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
$ctl  = Join-Path $root 'build\compiler-1019\reqnav\controls'

function Step([string] $title, [scriptblock] $body) {
    Write-Host ""
    Write-Host "===== $title"
    & $body 2>&1 | ForEach-Object { "$_" }
}

# .req -- standalone: dilc + clang on <stem>.req.cpp
foreach ($c in 'req_block_std.req', 'req_block_place.req', 'req_block_result.req', 'req_block_jmap.req',
               'req_block_dil.req', 'reqns.req', 'req_member_std.req', 'req_member_same_as_type.req',
               'req_owned_paths.req', 'req_timeout_big.req', 'req_real_inf.req', 'req_ctype_crlf.req',
               'req_curl_pin.req', 'req_http_form_raw.req', 'req_use_cross_place.req',
               'req_urlless_post.req', 'req_head_json.req') {
    Step $c { & "$here\run-probe.ps1" $c }
}
Step 'req_use_cross_place.req --dump-req' { & $dilc --dump-req "$here\req_use_cross_place.req" }

# .nav -- standalone: dilc + clang on <stem>.nav.cpp
foreach ($c in 'nav_param_dil.nav', 'nav_param_std.nav', 'nav_table_dil.nav', 'nav_table_std.nav',
               'nav_param_names.nav', 'nav_default_brace.nav', 'nav_route_named_reload.nav',
               'nav_reload_after_path.nav', 'nav_reload_before_popup.nav', 'nav_reload.nav',
               'nav_reload_one.nav', 'nav_base_props.nav') {
    Step $c { & "$here\run-probe.ps1" $c }
}

# .nav that import types.dil: the types are compiled into the out dir first.
foreach ($c in 'nav_struct_seg', 'nav_badenum', 'nav_badenum2') {
    Step "$c.nav (+ types.dil)" {
        $o = Join-Path $root "build\compiler-1019\reqnav\$c"
        New-Item -ItemType Directory -Force $o | Out-Null
        & $dilc "$here\types.dil" -o $o | Out-Null
        & "$here\run-probe.ps1" "$c.nav"
    }
}

# Shells: a .dil with a Navigator, compiled against a .nav (needs the controls
# and the Navigator control's header in the controls dir).
Step 'controls/nav/navigator.dil -> controls dir' {
    if (-not (Test-Path (Join-Path $ctl 'button.dil.h'))) {
        & (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $ctl
    }
    & $dilc (Join-Path $root 'dil\controls\nav\navigator.dil') -o $ctl --controls (Join-Path $root 'dil\controls') --style material
}
foreach ($s in @(@('nav_reload_shell.dil', 'nav_reload.nav'),
                 @('nav_reload_one_shell.dil', 'nav_reload_one.nav'),
                 @('nav_oncompleted_shell.dil', 'nav_reload_one.nav'),
                 @('nav_two_comps_shell.dil', 'nav_reload_one.nav'),
                 @('nav_names_shell.dil', 'nav_reload_one.nav'),
                 @('nav_base_props_shell.dil', 'nav_base_props.nav'))) {
    Step "$($s[0]) --routes $($s[1])" { & "$here\run-probe.ps1" $s[0] -Nav $s[1] -Also pages.dil }
}
Step 'nav_reload_shell.dil generated text (DILC_NAV_DUMP=1)' {
    & "$here\run-probe.ps1" nav_reload_shell.dil -Nav nav_reload.nav -Also pages.dil -Dump -NoSyntaxCheck
}

# A component in the file the .nav imports calls the table.
Step 'nav_import_calls_pages.dil --routes nav_import_calls.nav' {
    $o = Join-Path $root 'build\compiler-1019\reqnav\nav_import_calls'
    New-Item -ItemType Directory -Force $o | Out-Null
    & $dilc "$here\nav_import_calls_pages.dil" -o $o --controls (Join-Path $root 'dil\controls') --style material --routes "$here\nav_import_calls.nav"
    Write-Host "rc=$LASTEXITCODE"
}
