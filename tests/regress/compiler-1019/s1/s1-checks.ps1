<#
.SYNOPSIS
    s1 fix round (2026-10-19 review): the fixes a case's first line cannot
    lock -- what the generated C++ says (a write that goes to the instance, not
    the root; a key worked out once) and the --accessibility build. Each check
    runs dilc on one file, syntax-checks the C++ with the NDK clang (warnings
    fail), then requires / forbids patterns in the generated .cpp or .h.

    Builds nothing. Controls are generated into -Out (and -Out\a11y with
    --accessibility) first.
.EXAMPLE
    .\s1-checks.ps1 -Dilc build\fix1019-s1\dilc.exe
#>
[CmdletBinding()]
param(
    [string] $Dilc = 'build\fix1019-s1\dilc.exe',
    [string] $Out = 'build\fix1019-s1\s1-checks'
)
$ErrorActionPreference = 'Stop'
$root  = '.'
$dilc  = Join-Path $root $Dilc
$cases = Join-Path $PSScriptRoot '..\cases'
$a11y  = Join-Path $PSScriptRoot 'a11y'
$out   = Join-Path $root $Out
$outA  = Join-Path $out 'a11y'
New-Item -ItemType Directory -Force $out, $outA | Out-Null
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $out
& (Join-Path $root 'tests\controls-core\gen-controls.ps1') -Dilc $dilc -Out $outA -Extra @('--accessibility')

$sdk = if ($env:ANDROID_SDK_ROOT) { $env:ANDROID_SDK_ROOT } elseif ($env:ANDROID_HOME) { $env:ANDROID_HOME } else { Join-Path $env:LOCALAPPDATA 'Android\Sdk' }
$ndk = Get-ChildItem (Join-Path $sdk 'ndk') -Directory | Sort-Object { [version]$_.Name } | Select-Object -Last 1
$clang = Join-Path $ndk.FullName 'toolchains\llvm\prebuilt\windows-x86_64\bin\clang++.exe'

# file, a11y?, @(must match in .cpp), @(must not match in .cpp), @(must match in .h)
$checks = @(
    @{ F = "$cases\s1_inst_changed_bare.dil";   Must = @('n_card_\.root\(\)\.h_off', 'n_card_\.root\(\)\.opacity = 0\.5f'); Not = @('n_root_\.opacity = 0\.5f', 'self\.n_root_\.h_off') }
    @{ F = "$cases\s1_mouse_accepted.dil";      Must = @('\.accepted = false') }
    @{ F = "$cases\s1_mouse_event_byref.dil";   Must = @('fn_decide\(const dil::Ctx& c, dil::MouseEvent& p_mouse\)', 'self\.n_over_\.accepted = \(l0_mouse\)\.accepted') }
    @{ F = "$cases\s1_bind_alias_bound.dil";    Must = @('n_band_\.color = \(on2_ \?'); Not = @('dil_bind\d+_was_') }
    @{ F = "$cases\s1_mouse_event_local_sync.dil"; Must = @('(?s)n1_\.accepted = false;.*dil_p0_ = &l0_mouse;.*fn_seen\(c, l0_mouse\)') }
    @{ F = "$cases\s1_delegate_let_arg.dil";    Must = @('int l\d+_v = l0_q;') }
    @{ F = "$cases\s1_bind_root_prop.dil";      Must = @('dil_bind\d+_was_ = title\(\)', 'set_bandColor\('); Not = @('S_bind\d+_doubled'); H = @('bool dil_bind\d+_on_ = false') }
    @{ F = "$cases\s1_px_in_builtin.dil";       Must = @('max_of\(\(float\)\(\(10\.0f \* c\.px / c\.scale\)\)', 'abs_of\(') }
    @{ F = "$cases\s1_px_block_binding.dil";    Must = @('40\.0f \* c\.px / c\.scale', '10\.0f \* c\.px / c\.scale') }
    @{ F = "$cases\s1_size_statement.dil";      Must = @('const float dil_at0_ = '); Not = @('w_off = \(\(0\.0f \+ fn_bump') }
    @{ F = "$cases\s1_indexof_once.dil";        Must = @('const auto& dil_k\d+_ = fn_bump'); Not = @('== fn_bump') }
    @{ F = "$cases\s1_tc_spy_v.dil";            Must = @('dil_v_\{\}'); Not = @(' v_\{\}') }
    @{ F = "$cases\s1_table_set_width.dil";     Must = @('\[&\]\(float dil_w_\)') }
    @{ F = "$cases\s1_windows_macro_names.dil"; H = @('#pragma push_macro\("min"\)', '#undef min', '#pragma pop_macro\("min"\)', '#pragma push_macro\("near"\)') }
    @{ F = "$cases\s1_settings_category_escape.dil"; Must = @('"say \\"hi\\"/m"', '"win\\\\pos/n"') }
    @{ F = "$cases\s1_handle_if_parens.dil";    Must = @('if \(dil::valid\(\[', 'if \(!\(dil::valid\(') }
    @{ F = "$cases\s1_tc_inner_read.dil";       Must = @('\.inc\(\)\.dil_root_\(\)\.enabled', '\.label\(\)\.visible', '\.deep\(\)\.dil_root_\(\)\.opacity'); H = @('const dil::Item& label\(\) const', 'const dil::Item& box\(\) const') }
    @{ F = "$cases\s1_lm_hash_string.dil";      H = @('std::string code') }
    @{ F = "$cases\s1_combo_listmodel.dil";     Must = @('project_text\(dil::model_ptr\(n_fruits_\)') }
    @{ F = "$a11y\s1_a11y_state_root.dil";     A = $true; Must = @('n_s_\.accessible = &n_s_accessible_') }
    @{ F = "$a11y\s1_a11y_state_child.dil";    A = $true; Must = @('n_box_\.accessible = &n_box_accessible_') }
    @{ F = "$a11y\s1_a11y_instance_chain.dil"; A = $true; Must = @('n_s_\.accessible = &n_s_accessible_'); Not = @('n\d+_\.root\(\)\.accessible = &') }
)

$failed = 0
foreach ($c in $checks) {
    $o = if ($c.A) { $outA } else { $out }
    $flags = @(); if ($c.A) { $flags += "--accessibility" }
    $name = Split-Path $c.F -Leaf
    $prev = $ErrorActionPreference; $ErrorActionPreference = 'Continue'
    $log = (& $dilc $c.F -o $o @flags 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
    $code = $LASTEXITCODE
    $ErrorActionPreference = $prev
    $why = @()
    if ($code -ne 0) { $why += "dilc exit $code`n$log" }
    else {
        $base = [IO.Path]::GetFileNameWithoutExtension($name)
        $cpp = Join-Path $o ($base + '.dil.cpp')
        $hdr = Join-Path $o ($base + '.dil.h')
        $ErrorActionPreference = 'Continue'
        $diag = (& $clang --target=aarch64-linux-android24 -fsyntax-only -std=c++17 -fno-exceptions -fno-rtti -Wall -Wextra "-I$root" "-I$o" $cpp 2>&1 | ForEach-Object { "$_" } | Out-String).Trim()
        $cc = $LASTEXITCODE
        $ErrorActionPreference = $prev
        if ($cc -ne 0 -or $diag) { $why += "clang: $diag" }
        $text = Get-Content $cpp -Raw
        $htext = Get-Content $hdr -Raw
        foreach ($m in @($c.Must)) { if ($m -and $text -notmatch $m) { $why += "missing in .cpp: $m" } }
        foreach ($m in @($c.Not))  { if ($m -and $text -match $m)    { $why += "present in .cpp: $m" } }
        foreach ($m in @($c.H))    { if ($m -and $htext -notmatch $m) { $why += "missing in .h: $m" } }
    }
    if ($why.Count) { $failed++; Write-Host "FAIL  $name" -ForegroundColor Red; $why | ForEach-Object { Write-Host "      $_" } }
    else { Write-Host "PASS  $name" -ForegroundColor Green }
}
Write-Host ''
if ($failed) { Write-Host "$failed of $($checks.Count) check(s) failed" -ForegroundColor Red } else { Write-Host "all $($checks.Count) checks passed" -ForegroundColor Green }
exit $failed
