<#
.SYNOPSIS
    Builds tests\net-req\reqapp, the smallest app that declares a request.

.DESCRIPTION
    The build check the two host-side suites cannot do: a real cross-compile
    and a real link, so that `REQUESTS` in dil_android_app(),
    dil_add_requests(), the .req codegen and the two .req translation units in
    dil_support are all exercised as an app actually uses them.

    It then reads the symbols out of the unstripped libmain.so to check the
    split the plan promises: an app that only uses the generated classes links
    nothing from dil_net_req_map.cpp, which is where the string-keyed
    make_request() lives, and one whose .req maps a json answer links
    dil_net_req_json.cpp and the parser under it -- while a .req whose results
    are all text generates code that names neither.

    -Preview builds and photographs the same app on the desktop instead, which
    also fires the request for real -- the preview has WinHTTP under it.

.EXAMPLE
    .\tests\net-req\req-app-build.ps1
    .\tests\net-req\req-app-build.ps1 -Preview
#>
[CmdletBinding()]
param([switch] $Preview, [string] $Abi = 'arm64-v8a')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)

if ($Preview) {
    $bmp = Join-Path $root 'build\req-app\reqapp.bmp'
    New-Item -ItemType Directory -Force -Path (Split-Path $bmp) | Out-Null

    # --shot-delay is in SECONDS, and the tap needs one: without a delay the
    # shot is taken before the gesture is processed. The coordinates are the
    # button's, in device px. Quote them -- an unquoted 606,1571 is a
    # PowerShell array and arrives as two arguments.
    & (Join-Path $root 'tools\preview.ps1') -Project (Join-Path $root 'tests\net-req\reqapp') -NoFont `
        --zoom 0.4 --tap "606,1571" --shot-delay 8 --shot $bmp
    exit $LASTEXITCODE
}

& (Join-Path $root 'build.ps1') -Project (Join-Path $root 'tests\net-req\reqapp') -Abi $Abi
if ($LASTEXITCODE) { throw 'reqapp did not build' }

$so = Join-Path $root "build\$Abi-reqapp\libmain.so"
$nm = Get-ChildItem "$env:LOCALAPPDATA\Android\Sdk\ndk\*\toolchains\llvm\prebuilt\windows-x86_64\bin\llvm-nm.exe" |
      Select-Object -First 1
if (-not $nm) { 'llvm-nm not found; skipping the symbol check'; exit 0 }

$syms = & $nm.FullName --defined-only $so 2>$null

$map  = ($syms | Select-String -Pattern '8Prepared|12make_request|15prepare_request' | Measure-Object).Count
$core = ($syms | Select-String -Pattern '3dil3net3req11interpolate' | Measure-Object).Count
$json = ($syms | Select-String -Pattern '3dil3net3req3map' | Measure-Object).Count
$parse = ($syms | Select-String -Pattern '3dil4json' | Measure-Object).Count

"dil_net_req.cpp linked (want > 0):      $core"
"dil_net_req_map.cpp linked (want 0):    $map"
"dil_net_req_json.cpp linked (want > 0): $json"
"dil_json.cpp linked (want > 0):         $parse"

if ($core -eq 0 -or $map -ne 0) { throw 'the pay-for-what-you-use split is not holding' }
if ($json -eq 0 -or $parse -eq 0) { throw 'a mapped result did not reach the mapping' }

# The other half of that split, which no app in the tree shows: a .req whose
# results are all text has to generate code that names no JSON at all, so the
# linker never reaches dil_net_req_json.cpp or the parser under it.
$dilc = Join-Path $root 'build\dilc-host\dilc.exe'
if (Test-Path $dilc) {
    $work = Join-Path $root 'build\req-app\split'
    New-Item -ItemType Directory -Force -Path $work | Out-Null

    $plain = Join-Path $work 'plain.req'
    Set-Content -Path $plain -Encoding UTF8 -Value @'
A { id: a
    url "https://example.com/a"
    result string }
'@
    & $dilc $plain -o $work | Out-Null
    if ($LASTEXITCODE) { throw 'dilc did not compile plain.req' }

    $gen = (Get-Content (Join-Path $work 'plain.req.h') -Raw) +
           (Get-Content (Join-Path $work 'plain.req.cpp') -Raw)
    if ($gen -match 'dil_json|dil_net_req_json') {
        throw 'a .req with no mapped result generated code that names the JSON layer'
    }
    'text-only .req names no json:           ok'
}

'ok'
