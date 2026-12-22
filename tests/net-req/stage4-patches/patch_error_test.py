# Stage 4's half of req-error-test.ps1: what a bad `Request` element is told.
#
# The cases above it are .req files compiled on their own; these are .dil files
# compiled against one, which is the only way a Request resolves at all.
import io
import sys

p = 'tests/net-req/req-error-test.ps1'
s = io.open(p, encoding='utf-8').read()

anchor = '''"$($cases.Count + 3) cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)'''

block = r'''#-----------------------------------------------------------------------------
# The other front end: what a bad `Request` element in a .dil is told.
#-----------------------------------------------------------------------------
#
# A Request is resolved against the .req files the compile was given, so each
# case below is compiled with --requests pointing at this one.

$elemreq = Join-Path $work 'elem.req'
Set-Content -Path $elemreq -Encoding UTF8 -Value @'
Common { id: common
    base "https://example.com/" }
GetOk { id: ok
    use request Common
    url  "ok"
    param get string "who": "world"
    result string }
GetPerson { id: person
    use request Common
    url  "person"
    header string "X-Who"
    result json object {
        type "Person"
        member int    "age"
        member string "name" } }
Fragment { id: fragment
    use request Common }
'@
& $dilc $elemreq -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) { throw 'elem.req does not compile; the .dil cases cannot run' }

# name, expected phrase, source
$dilcases = @(
    @{ name = 'no-request'; want = "a Request needs 'request:'"; src = @'
S : Item { Request { id: r } }
'@ },
    @{ name = 'unknown-id'; want = 'no request has the id'; src = @'
S : Item { Request { id: r; request: "nope" } }
'@ },
    @{ name = 'did-you-mean-id'; want = 'did you mean'; src = @'
S : Item { Request { id: r; request: "persn" } }
'@ },
    @{ name = 'id-not-a-literal'; want = 'written out'; src = @'
S : Item {
    property string which: "ok"
    Request { id: r; request: which }
}
'@ },
    @{ name = 'unknown-field'; want = "has no field 'nope'"; src = @'
S : Item { Request { id: r; request: "ok"; nope: "x" } }
'@ },
    @{ name = 'did-you-mean-field'; want = 'did you mean'; src = @'
S : Item { Request { id: r; request: "ok"; whoo: "x" } }
'@ },
    @{ name = 'required-field'; want = 'has to be given one here'; src = @'
S : Item { Request { id: r; request: "person" } }
'@ },
    @{ name = 'writes-a-report'; want = 'is what a Request reports'; src = @'
S : Item { Request { id: r; request: "ok"; busy: true } }
'@ },
    @{ name = 'no-url'; want = 'declares no url'; src = @'
S : Item { Request { id: r; request: "fragment" } }
'@ },
    @{ name = 'unknown-method'; want = 'a Request has no method'; src = @'
S : Item {
    Request { id: r; request: "ok" }
    function go() { r.start() }
}
'@ },
    @{ name = 'send-from-a-binding'; want = 'a binding cannot send or cancel'; src = @'
S : Item {
    property bool go: r.send()
    Request { id: r; request: "ok" }
}
'@ },
    @{ name = 'anchor-to-one'; want = 'has no geometry'; src = @'
S : Item {
    Request { id: r; request: "ok" }
    Text { anchors.top: r.bottom; text: "x" }
}
'@ },
    @{ name = 'holds-elements'; want = 'a Request holds no elements'; src = @'
S : Item { Request { id: r; request: "ok"; Text { text: "x" } } }
'@ },
    @{ name = 'result-has-no-member'; want = "result has no 'nope'"; src = @'
S : Item {
    property string s: ""
    Request { id: r; request: "person"; X_Who: "dil"
              onFinished: { s = result.nope } }
}
'@ },
    @{ name = 'result-of-text'; want = "result has no 'name'"; src = @'
S : Item {
    property string s: ""
    Request { id: r; request: "ok"; onFinished: { s = result.name } }
}
'@ },
    @{ name = 'result-none'; want = 'declares no result'; src = @'
S : Item {
    property string s: ""
    Request { id: r; request: "fragment"; onFinished: { s = result.text } }
}
'@ },
    @{ name = 'own-reqfailure'; want = "'ReqFailure' is DIL's own"; src = @'
enum ReqFailure { Nope }
S : Item { Request { id: r; request: "ok" } }
'@ }
)

foreach ($c in $dilcases) {
    $path = Join-Path $work ($c.name + '.dil')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src

    $out = & $dilc $path -o (Join-Path $work 'gen') --controls (Join-Path $root 'dil\controls') `
                 --requests $elemreq 2>&1 | Out-String
    $code = $LASTEXITCODE

    if ($Show) { "--- $($c.name) ---"; $out.TrimEnd() }

    if ($code -eq 0) {
        "  FAIL  $($c.name): dilc accepted it"
        $failed++
    } elseif ($out -notmatch [regex]::Escape($c.want)) {
        "  FAIL  $($c.name): the message does not say `"$($c.want)`""
        $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
        $failed++
    }
}

# A Request written with no .req behind it at all: the same screen, compiled
# without --requests.
$orphan = Join-Path $work 'orphan.dil'
Set-Content -Path $orphan -Encoding UTF8 -Value @'
S : Item { Request { id: r; request: "ok" } }
'@
$out = & $dilc $orphan -o (Join-Path $work 'gen') --controls (Join-Path $root 'dil\controls') 2>&1 |
       Out-String
if ($LASTEXITCODE -eq 0) {
    '  FAIL  orphan.dil: dilc accepted a Request with no .req behind it'
    $failed++
} elseif ($out -notmatch 'compiled against no \.req file') {
    '  FAIL  orphan.dil: the message does not say which .req is missing'
    $out.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
    $failed++
}

# ...and one that should compile, so this half cannot pass by refusing
# everything either.
$gooddil = Join-Path $work 'good-elem.dil'
Set-Content -Path $gooddil -Encoding UTF8 -Value @'
S : Item {
    id: app
    property string line: ""
    property int    n:    0
    property string who:  "dil"

    Request {
        id: r
        request: "person"
        X_Who: app.who
        onFinished: { app.line = result.name; app.n = result.age }
        onFailed:   { app.line = "{failure}: {message}" }
    }
    Request { id: plain; request: "ok"; who: app.who }

    Text { text: r.busy ? "..." : app.line }
    Text { text: plain.failure == ReqFailure.Offline ? "offline" : "{plain.status}" }
    function go()   { r.send(); plain.send() }
    function stop() { r.cancel() }
}
'@
& $dilc $gooddil -o (Join-Path $work 'gen') --controls (Join-Path $root 'dil\controls') `
        --requests $elemreq 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-elem.dil: dilc refused a Request element that is fine'
    $failed++
}

"$($cases.Count + $dilcases.Count + 5) cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)'''

assert anchor in s, 'the summary line moved'
s = s.replace(anchor, block, 1)
io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
