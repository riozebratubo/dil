import io

p = 'tests/net-req/req-app-build.ps1'
s = io.open(p, encoding='utf-8').read()

old = """    It then reads the symbols out of the unstripped libmain.so to check the
    split the plan promises: an app that only uses the generated classes links
    nothing from dil_net_req_map.cpp, which is where the string-keyed
    make_request() lives."""
new = """    It then reads the symbols out of the unstripped libmain.so to check the
    split the plan promises: an app that only uses the generated classes links
    nothing from dil_net_req_map.cpp, which is where the string-keyed
    make_request() lives, and one whose .req maps a json answer links
    dil_net_req_json.cpp and the parser under it -- while a .req whose results
    are all text generates code that names neither."""
assert old in s
s = s.replace(old, new, 1)

old = """$map = ($syms | Select-String -Pattern '8Prepared|12make_request|15prepare_request' | Measure-Object).Count
$core = ($syms | Select-String -Pattern '3dil3net3req11interpolate' | Measure-Object).Count

"dil_net_req.cpp linked (want > 0):     $core"
"dil_net_req_map.cpp linked (want 0):   $map"

if ($core -eq 0 -or $map -ne 0) { throw 'the pay-for-what-you-use split is not holding' }
'ok'"""

new = """$map  = ($syms | Select-String -Pattern '8Prepared|12make_request|15prepare_request' | Measure-Object).Count
$core = ($syms | Select-String -Pattern '3dil3net3req11interpolate' | Measure-Object).Count
$json = ($syms | Select-String -Pattern '3dil3net3req3map6as_int' | Measure-Object).Count
$parse = ($syms | Select-String -Pattern '3dil4json5parse' | Measure-Object).Count

"dil_net_req.cpp linked (want > 0):      $core"
"dil_net_req_map.cpp linked (want 0):    $map"
"dil_net_req_json.cpp linked (want > 0): $json"
"dil_json.cpp linked (want > 0):         $parse"

if ($core -eq 0 -or $map -ne 0) { throw 'the pay-for-what-you-use split is not holding' }
if ($json -eq 0 -or $parse -eq 0) { throw 'a mapped result did not reach the mapping' }

# The other half of that split, which no app in the tree shows: a .req whose
# results are all text has to generate code that names no JSON at all, so the
# linker never reaches dil_net_req_json.cpp or the parser under it.
$dilc = Join-Path $root 'build\\dilc-host\\dilc.exe'
if (Test-Path $dilc) {
    $work = Join-Path $root 'build\\req-app\\split'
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

'ok'"""
assert old in s
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('app build script patched')
