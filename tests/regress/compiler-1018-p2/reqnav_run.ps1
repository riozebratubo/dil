<#
.SYNOPSIS
    dilc review 2026-10-18, pass 2: .req / .nav probes (reqnav_*).

.DESCRIPTION
    Re-runs every probe of the pass-2 review of the .req and .nav front ends.
    Each case is a tiny .req or .nav in this folder; output lands in
    out-reqnav\<case>. The interesting part is what dilc ACCEPTS silently --
    most of these compile with rc=0 and the bug is in what was emitted:

      r1_dupwire        header and `param get` under one wire name: the header
                        is silently replaced (overlay() dedups own fields).
      r2_crlf           \r\n in a header default / bearer token: accepted, lands
                        raw in the descriptor and the .http (header injection).
      r3_basejoin       the .req.http / .curl.sh join base+url with one slash;
                        the device resolves with Url::resolve (RFC): A, B and D
                        print URLs the app will never request.
      r4_selfdefault    {self} and template-defaults: accepted; a {hole} reads a
                        default VERBATIM while placements interpolate it.
      r5_badheadername  header wire names are not validated (spaces, ':', CRLF).
      r6_bigint         int default 9999999999999999999 silently becomes
                        -9223372036854775808 (double->long long cast in parser).
      r7_twoverbs       two `verb` / `retry` lines: silent last-wins (base/url/
                        body/result do error).
      r8_keywords       block/member/type names that are C++ keywords emit
                        `class switch`, `int64_t class;` -- ill-formed C++.
      r9_interp_list    `param list<string>` in Interp place: accepted though it
                        can never be sent or spliced.
      n1_defaults       .nav defaults never checked against the param type:
                        `string = 5` emits `std::string a0_ = 5;` (ill-formed),
                        `color = 42` hits explicit Color(uint32_t) (ill-formed),
                        `int = 1.5` truncates silently.
      n2_keyword        route named `function` (fine as it happens -- kept as a
                        regression canary).
      n3_kwparam        param named `property` (DIL keyword) -- see log.
      n4_string + shell a good app: inspect dilnav_tries_ (silent give-up after
                        600 frames, no log) and the string-default round trip.
      n5_named          Named route param without import: error correctly mapped
                        to the .nav line, but printed 4 times.

.EXAMPLE
    .\tests\regress\compiler-1018-p2\reqnav_run.ps1
#>
[CmdletBinding()]
param()
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent (Split-Path -Parent (Split-Path -Parent $PSScriptRoot))
$dilc = Join-Path $root 'build\dilc\bin\dilc.exe'
$here = $PSScriptRoot
$out  = Join-Path $here 'out-reqnav'
New-Item -ItemType Directory -Force -Path $out | Out-Null

foreach ($f in @('r1_dupwire', 'r4_selfdefault', 'r7_twoverbs', 'r9_interp_list')) {
    Write-Host "=== --dump-req $f ==="
    & $dilc --dump-req (Join-Path $here "reqnav_$f.req")
    Write-Host "rc=$LASTEXITCODE"
}
foreach ($f in @('r2_crlf', 'r3_basejoin', 'r5_badheadername', 'r6_bigint', 'r8_keywords')) {
    $d = Join-Path $out $f
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    & $dilc (Join-Path $here "reqnav_$f.req") -o $d *> (Join-Path $d 'log.txt')
    Write-Host "req $f rc=$LASTEXITCODE  (out-reqnav\$f)"
}
foreach ($f in @('n1_defaults', 'n2_keyword', 'n3_kwparam', 'n5_named')) {
    $d = Join-Path $out $f
    New-Item -ItemType Directory -Force -Path $d | Out-Null
    & $dilc (Join-Path $here "reqnav_$f.nav") -o $d *> (Join-Path $d 'log.txt')
    Write-Host "nav $f rc=$LASTEXITCODE  (out-reqnav\$f)"
}
# The app with a Navigator: the lower's generated code (defer counter etc).
$d = Join-Path $out 'n4_app'
New-Item -ItemType Directory -Force -Path $d | Out-Null
& $dilc (Join-Path $here 'reqnav_shell.dil') -o $d --controls (Join-Path $root 'dil\controls') `
    --style material --routes (Join-Path $here 'reqnav_n4_string.nav') *> (Join-Path $d 'compile.log')
Write-Host "app n4 rc=$LASTEXITCODE  (out-reqnav\n4_app)"
$d = Join-Path $out 'n4_nav'
New-Item -ItemType Directory -Force -Path $d | Out-Null
& $dilc (Join-Path $here 'reqnav_n4_string.nav') -o $d *> (Join-Path $d 'log.txt')
Write-Host "nav n4 rc=$LASTEXITCODE  (out-reqnav\n4_nav)"
