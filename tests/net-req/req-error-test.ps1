<#
.SYNOPSIS
    Checks that dilc refuses a bad .req, and says something useful about it.

.DESCRIPTION
    The other half of req-unit-test.ps1: that one checks what a correct .req
    compiles to, this one checks what an incorrect one is told. DIL's bargain
    is errors at build time with a file and a line, so the messages are part of
    the feature and worth a test of their own.

    Each case is a tiny .req written into build\req-error-test, compiled, and
    checked for a non-zero exit and for a phrase the message has to contain.

.EXAMPLE
    .\tests\net-req\req-error-test.ps1
#>
[CmdletBinding()]
param([switch] $Quiet, [switch] $Show, [string] $Dilc = '', [string] $Work = '')

$ErrorActionPreference = 'Stop'

$root = Split-Path -Parent (Split-Path -Parent $PSScriptRoot)
$work = if ($Work) { $Work } else { Join-Path $root 'build\req-error-test' }
$dilc = if ($Dilc) { $Dilc } else { Join-Path $root 'build\dilc-host\dilc.exe' }
New-Item -ItemType Directory -Force -Path $work | Out-Null

if (-not (Test-Path $dilc)) {
    & (Join-Path $PSScriptRoot 'req-build-dilc.ps1') -Quiet
}

# name, expected phrase, source
$cases = @(
    # An id is inferred from the block's name when it says none, so the mistake left is two of them coming out the same.
    @{ name = 'inferred-id-collision'; want = 'so it got its'; src = @'
Get {
    url "https://example.com/x"
}
get {
    url "https://example.com/y"
}
'@ },
    @{ name = 'inferred-id-meets-explicit'; want = 'is already used on line'; src = @'
A { id: thing
    url "https://example.com/a" }
Thing {
    url "https://example.com/b"
}
'@ },
    @{ name = 'duplicate-id'; want = 'already used'; src = @'
A { id: same
    url "https://example.com/a" }
B { id: same
    url "https://example.com/b" }
'@ },
    @{ name = 'duplicate-name'; want = 'already declared'; src = @'
A { id: one
    url "https://example.com/a" }
A { id: two
    url "https://example.com/b" }
'@ },
    @{ name = 'use-unknown'; want = 'there is no block called'; src = @'
A { id: a
    use request Nowhere
    url "https://example.com/a" }
'@ },
    @{ name = 'use-self'; want = 'cannot use itself'; src = @'
A { id: a
    use request A
    url "https://example.com/a" }
'@ },
    @{ name = 'use-cycle'; want = 'uses itself'; src = @'
A { id: a
    use request B
    url "https://example.com/a" }
B { id: b
    use request A }
'@ },
    @{ name = 'setter-collision'; want = 'name one of them with'; src = @'
A { id: a
    url "https://example.com/a"
    header string "Apply-X": ""
    header string "Apply_X": "" }
'@ },
    @{ name = 'digest-no-password'; want = 'auth digest takes a user and a password'; src = @'
A { id: a
    url "https://example.com/a"
    auth digest "u" }
'@ },
    @{ name = 'any-no-password'; want = 'auth any takes a user and a password'; src = @'
A { id: a
    url "https://example.com/a"
    auth any "u" }
'@ },
    @{ name = 'digest-unknown-interpolation'; want = 'nor one of the builtins'; src = @'
A { id: a
    url "https://example.com/a"
    auth digest "u" "{Nope}" }
'@ },
    @{ name = 'auth-unknown-kind'; want = '`digest'; src = @'
A { id: a
    url "https://example.com/a"
    auth negotiate "u" "p" }
'@ },
    @{ name = 'first-byte-not-a-number'; want = 'expected a whole number'; src = @'
A { id: a
    url "https://example.com/a"
    timeout first-byte "soon" }
'@ },
    @{ name = 'first-byte-missing-byte'; want = 'expected `first-byte`'; src = @'
A { id: a
    url "https://example.com/a"
    timeout first - 5 }
'@ },
    @{ name = 'unknown-interpolation'; want = 'nor one of the builtins'; src = @'
A { id: a
    url "https://example.com/{Nope}" }
'@ },
    @{ name = 'list-in-url'; want = 'no single value'; src = @'
A { id: a
    url "https://example.com/{tag}"
    param get list<string> "tag": ["x"] }
'@ },
    @{ name = 'relative-no-base'; want = 'declares no base'; src = @'
A { id: a
    url "people/1" }
'@ },
    @{ name = 'post-param-under-get'; want = 'carries no body'; src = @'
A { id: a
    url "https://example.com/a"
    param post string "name" }
'@ },
    @{ name = 'builtin-field-name'; want = 'the name of a builtin'; src = @'
A { id: a
    url "https://example.com/a"
    param get string "now": "x" }
'@ },
    @{ name = 'two-results'; want = 'exactly one result'; src = @'
A { id: a
    url "https://example.com/a"
    result string
    result bytearray }
'@ },
    @{ name = 'bad-pin'; want = 'a pin is'; src = @'
A { id: a
    url "https://example.com/a"
    tls pin "not-a-pin" }
'@ },
    @{ name = 'bad-type'; want = 'is not a field type'; src = @'
A { id: a
    url "https://example.com/a"
    header number "n" }
'@ },
    @{ name = 'unknown-keyword'; want = 'is not something a request block declares'; src = @'
A { id: a
    url "https://example.com/a"
    sideways "yes" }
'@ },
    @{ name = 'as-collision'; want = 'name one of them with'; src = @'
A { id: a
    url "https://example.com/a"
    header string "One": "" as same
    header string "Two": "" as same }
'@ },
    @{ name = 'use-too-deep'; want = 'deep at'; src = @'
B0 { id: b0  base "https://example.com/" }
B1 { id: b1  use request B0 }
B2 { id: b2  use request B1 }
B3 { id: b3  use request B2 }
B4 { id: b4  use request B3 }
B5 { id: b5  use request B4 }
B6 { id: b6  use request B5 }
B7 { id: b7  use request B6 }
B8 { id: b8  use request B7 }
B9 { id: b9  use request B8 }
A  { id: a   use request B9  url "x" }
'@ },
    @{ name = 'bad-base'; want = 'a base is an absolute URL'; src = @'
A { id: a
    base "not/a/url"
    url "x" }
'@ },
    @{ name = 'file-field-interp'; want = 'a file goes in the body'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    param file "photo"
    body multipart }
'@ },
    @{ name = 'raw-query'; want = 'only an interpolation-only string can be'; src = @'
A { id: a
    url "https://example.com/a"
    param raw get string "q" }
'@ },
    @{ name = 'raw-int'; want = 'only an interpolation-only string can be'; src = @'
A { id: a
    url "https://example.com/{N}"
    param raw int "N": 1 }
'@ },
    @{ name = 'missing-ca'; want = 'cannot read the certificate'; src = @'
A { id: a
    url "https://example.com/a"
    tls ca "no-such-file.pem" }
'@ },

    #-- the mapped results ---------------------------------------------------

    @{ name = 'result-no-type'; want = 'names no type'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        member string "x"
    } }
'@ },
    @{ name = 'result-no-member'; want = 'names no member'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
    } }
'@ },
    @{ name = 'member-not-identifier'; want = 'has to be an identifier'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member string "a-b"
    } }
'@ },
    @{ name = 'member-twice'; want = 'is already a member'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member string "x"
        member int    "x"
    } }
'@ },
    @{ name = 'bad-pointer'; want = 'starts with a /'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member string "x" path "person/x"
    } }
'@ },
    @{ name = 'owned-name-qualified'; want = 'is a struct dilc writes'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "app::Thing"
        member string "x"
    } }
'@ },
    @{ name = 'two-structs-one-name'; want = 'two different structs'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member string "x"
    } }
B { id: b
    url "https://example.com/b"
    result json object {
        type "Thing"
        member int "y"
    } }
'@ },
    @{ name = 'list-type-mismatch'; want = 'but its block says the type is'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member list<app::Tag> "tags" {
            type native "app::Other"
            member string "name"
        }
    } }
'@ },
    @{ name = 'object-without-block'; want = 'saying what one is made of'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member object "home"
    } }
'@ },
    @{ name = 'list-default'; want = 'and no other default'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member list<string> "words": "x"
    } }
'@ },
    @{ name = 'array-without-block'; want = 'says what one element is made of'; src = @'
A { id: a
    url "https://example.com/a"
    result json array path "/people" }
'@ },
    @{ name = 'key-without-model'; want = 'it needs an'; src = @'
A { id: a
    url "https://example.com/a"
    result json array path "/people" key "id" {
        type native "app::Row"
        member string "id"
    } }
'@ },
    @{ name = 'key-not-a-member'; want = 'nothing to merge by'; src = @'
A { id: a
    url "https://example.com/a"
    result json array path "/people" into model "app::rows()" key "nope" {
        type native "app::Row"
        member string "id"
    } }
'@ },
    @{ name = 'nested-no-type'; want = 'the member "home" names no type'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member object "home" {
            member string "city"
        }
    } }
'@ },
    @{ name = 'member-bad-type'; want = 'is not a member type'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member number "x"
    } }
'@ },

    # --- stage 3: bodies, files and uploads ---------------------------------

    @{ name = 'file-field-not-post'; want = 'a file goes in the body'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    param get file "photo"
    body multipart }
'@ },
    @{ name = 'file-field-no-multipart'; want = 'add `body multipart`'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    param post file "photo" }
'@ },
    @{ name = 'body-on-a-get'; want = 'which carries none'; src = @'
A { id: a
    url "https://example.com/a"
    body json }
'@ },
    @{ name = 'post-param-with-raw-body'; want = 'nowhere to put it'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    param post string "name": "x"
    body raw "hello" }
'@ },
    @{ name = 'two-bodies'; want = 'says once what its body is made of'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    body json
    body multipart }
'@ },
    @{ name = 'body-nonsense'; want = 'a body is `form`'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    body yaml }
'@ },
    @{ name = 'empty-raw-body'; want = 'needs something to send'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    body raw "" }
'@ },
    @{ name = 'body-bad-template'; want = 'neither a field of'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    body raw "hello {Nobody}" }
'@ },
    @{ name = 'type-on-a-string'; want = 'only a `file` field says what `type` it is'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    param post string "name" type "image/png"
    body multipart }
'@ },
    @{ name = 'file-result-one-string'; want = 'both are templates'; src = @'
A { id: a
    url "https://example.com/a"
    result file "{cache}" }
'@ },
    @{ name = 'file-result-bad-template'; want = 'neither a field of'; src = @'
A { id: a
    url "https://example.com/a"
    result file "{nowhere}" "x.bin" }
'@ },
    @{ name = 'file-result-no-name'; want = 'needs a name to write under'; src = @'
A { id: a
    url "https://example.com/a"
    result file "{cache}" "" }
'@ },
    @{ name = 'list-in-a-file-name'; want = 'has no single value to put there'; src = @'
A { id: a
    url "https://example.com/a"
    param get list<string> "tag": ["x"]
    result file "{cache}" "{tag}.bin" }
'@ },
    @{ name = 'two-results-file'; want = 'exactly one result'; src = @'
A { id: a
    url "https://example.com/a"
    result string
    result file "{cache}" "x.bin" }
'@ },

    # --- dilc review pass 2, 2026-10-18 --------------------------------------

    @{ name = 'crlf-header-default'; want = 'holds a CR or LF'; src = @'
A { id: a
    url "https://example.com/a"
    header string "X-A": "ok\r\nX-Evil: injected" }
'@ },
    @{ name = 'crlf-bearer'; want = 'the bearer token holds a CR or LF'; src = @'
A { id: a
    url "https://example.com/a"
    auth bearer "tok\r\nX-Evil: boo" }
'@ },
    @{ name = 'crlf-agent'; want = 'User-Agent header'; src = @'
A { id: a
    url "https://example.com/a"
    agent "me\r\nX-Evil: boo" }
'@ },
    @{ name = 'header-name-space'; want = 'is not a header name'; src = @'
A { id: a
    url "https://example.com/a"
    header string "X Token": "v" }
'@ },
    @{ name = 'header-name-colon'; want = 'is not a header name'; src = @'
A { id: a
    url "https://example.com/a"
    header string "X-A: foo": "v" }
'@ },
    @{ name = 'header-name-crlf'; want = 'is not a header name'; src = @'
A { id: a
    url "https://example.com/a"
    header string "Bad\r\nName": "v" }
'@ },
    @{ name = 'int-default-overflow'; want = '64-bit int can hold'; src = @'
A { id: a
    url "https://example.com/a"
    param get int "n": 9999999999999999999 }
'@ },
    @{ name = 'member-int-overflow'; want = '64-bit int can hold'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member int "n": 99999999999999999999
    } }
'@ },
    @{ name = 'two-fields-one-wire'; want = 'two fields of'; src = @'
A { id: a
    url "https://example.com/a"
    header string "X-Token": "h"
    param get string "X-Token": "q" }
'@ },
    @{ name = 'keyword-block-name'; want = 'a C++ keyword cannot be one'; src = @'
switch { id: a
    url "https://example.com/a" }
'@ },
    @{ name = 'keyword-member-name'; want = 'a C++ keyword cannot name one'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member int "class"
    } }
'@ },
    @{ name = 'keyword-owned-type'; want = 'a C++ keyword cannot name one'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "operator"
        member int "n"
    } }
'@ },
    @{ name = 'owned-type-shadows-std'; want = 'would shadow the std:: namespace'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "std"
        member int "n"
    } }
'@ },
    @{ name = 'fragment-in-url'; want = "a fragment never reaches the server"; src = @'
A { id: a
    url "https://example.com/a#frag" }
'@ },
    @{ name = 'fragment-in-base'; want = "a fragment never reaches the server"; src = @'
A { id: a
    base "https://example.com/v1#frag"
    url "x" }
'@ },
    @{ name = 'two-verbs'; want = 'a block has one verb'; src = @'
A { id: a
    url "https://example.com/a"
    verb post
    verb get
    body json }
'@ },
    @{ name = 'two-retries'; want = 'a block has one retry'; src = @'
A { id: a
    url "https://example.com/a"
    retry 1
    retry 5 }
'@ },
    @{ name = 'two-timeout-connect'; want = 'a block has one `timeout connect`'; src = @'
A { id: a
    url "https://example.com/a"
    timeout connect 100
    timeout connect 200 }
'@ },
    @{ name = 'two-agents'; want = 'a block has one agent'; src = @'
A { id: a
    url "https://example.com/a"
    agent "one"
    agent "two" }
'@ },
    @{ name = 'interp-only-list'; want = 'an interpolation-only field cannot be a list'; src = @'
A { id: a
    url "https://example.com/a"
    param list<string> "tags": ["a", "b"] }
'@ },

    # dilc review 2026-10-19 RN-1: a block named like what the generated code
    # declares itself (C++ that did not compile, dilc exit 0).
    @{ name = 'block-std'; want = '"std" is a name the generated code declares itself'; src = @'
std { url "https://example.com/x" }
'@ },
    @{ name = 'block-result'; want = '"Result" is a name the generated code declares itself'; src = @'
Result { url "https://example.com/x" }
'@ },
    @{ name = 'block-place'; want = '"Place" is a name the generated code declares itself'; src = @'
Place { url "https://example.com/x"
    param get string "q" }
'@ },
    @{ name = 'block-register'; want = '"Register" is a name the generated code declares itself'; src = @'
Register { url "https://example.com/x" }
'@ },
    @{ name = 'block-map-prefix'; want = 'how dilc names the mapping functions'; src = @'
map_A_0 { url "https://example.com/x" }
'@ },
    # RN-2: the file's own structs go in `namespace <stem>` (this file is
    # stemns.req), so a block of that name is refused when there is one.
    @{ name = 'stemns'; want = 'is the namespace this file''s own structs'; src = @'
stemns { url "https://example.com/x"
    result json object { type "Thing"
        member int "id" } }
'@ },
    # RN-5 (user decision): a declared Content-Type beside a body kind is
    # refused, pointing at `type`.
    @{ name = 'content-type-and-json'; want = 'say the type as `body json type'; src = @'
A { url "https://example.com/x"
    verb post
    header string "Content-Type": "application/vnd.api+json"
    param post int "n": 1
    body json }
'@ },
    @{ name = 'content-type-and-form'; want = 'is written by `body form` itself'; src = @'
A { url "https://example.com/x"
    verb post
    header string "content-type": "text/x"
    param post int "n": 1 }
'@ },
    @{ name = 'content-type-reused'; want = 'the header comes from Common'; src = @'
Common { header string "Content-Type": "text/x" }
A { use request Common
    url "https://example.com/x"
    verb put
    body raw "x" }
'@ },
    @{ name = 'multipart-type-boundary'; want = "write the type without ``boundary=``"; src = @'
A { url "https://example.com/x"
    verb post
    param post string "a": "1"
    body multipart type "multipart/related; boundary=x" }
'@ },
    # RN-10: a file part's type is a header line.
    @{ name = 'file-part-type-crlf'; want = 'is its part''s Content-Type line'; src = "A { url `"https://example.com/x`"`n    verb post`n    param post file `"photo`" type `"image/png\r\nX: y`"`n    body multipart }" },
    # RN-11: a count past 32 bits wrapped into a misleading range message.
    @{ name = 'retry-too-big'; want = 'does not fit a 32-bit count'; src = @'
A { url "https://example.com/x"
    retry 99999999999 }
'@ },
    @{ name = 'timeout-too-big'; want = 'does not fit a 32-bit count'; src = @'
A { url "https://example.com/x"
    timeout read 99999999999 }
'@ },
    # RN-13: a field of another place does not silently replace a reused one.
    @{ name = 'use-cross-place'; want = 'a field of another place does not replace it'; src = @'
Common { header string "X-Thing": "h" }
A { use headers Common
    url "https://example.com/x"
    param get string "X-Thing": "p" }
'@ },
    # RN-21: HEAD has no body to map.
    @{ name = 'head-with-result'; want = 'is a HEAD request, whose answer carries no body'; src = @'
A { url "https://example.com/x"
    verb head
    result json object { type "T"
        member int "id" } }
'@ }
)

$failed = 0
foreach ($c in $cases) {
    $path = Join-Path $work ($c.name + '.req')
    Set-Content -Path $path -Encoding UTF8 -Value $c.src

    $out = & $dilc $path -o (Join-Path $work 'gen') 2>&1 | Out-String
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

# The `null-and-default` case above only exercises one message; this one checks
# that a case which SHOULD compile still does, so the test cannot pass by
# refusing everything.
$good = Join-Path $work 'good.req'
Set-Content -Path $good -Encoding UTF8 -Value @'
Base { id: base
    base "https://example.com/v1/" }
A { id: a
    use request Base
    url "people/{Number}"
    param string "Number"
    result string }
'@
& $dilc $good -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good.req: dilc refused a .req that is fine'
    $failed++
}

# A block with no `id:` gets its name's, by the rule a .qry uses too, and one
# that says its own keeps it (the ids an app's string-keyed callers already use
# must not move).
$goodids = Join-Path $work 'good-ids.req'
Set-Content -Path $goodids -Encoding UTF8 -Value @'
GetPosts { url "https://example.com/a" }
URLCache { url "https://example.com/b" }
ID { url "https://example.com/c" }
LibraryInfo { id: libraryinfo
    url "https://example.com/d" }
'@
$dumped = & $dilc --dump-req $goodids 2>&1 | Out-String
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-ids.req: dilc refused blocks with no id'
    $failed++
} else {
    foreach ($want in 'id: getPosts', 'id: urlCache', 'id: id', 'id: libraryinfo') {
        if ($dumped -cnotmatch [regex]::Escape($want)) {
            "  FAIL  good-ids.req: the dump does not say `"$want`""
            $failed++
        }
    }
    if ($dumped -cmatch 'id: libraryInfo') {
        '  FAIL  good-ids.req: an explicit id was replaced by an inferred one'
        $failed++
    }
}

$goodjson = Join-Path $work 'good-json.req'
Set-Content -Path $goodjson -Encoding UTF8 -Value @'
A { id: a
    url "https://example.com/people"
    result json array path "/people" into model "app::rows()" key "id" {
        type native "app::Row"
        member string "id"
        member string "name": null
        member object "home" path "/where" {
            type "Home"
            member string "city"
            member list<string> "lines"
        }
    } }
'@
& $dilc $goodjson -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-json.req: dilc refused a mapped result that is fine'
    $failed++
}

# The same for stage 3's own: a multipart upload with a file part, and a file
# result under one of the platform's directories.
$goodbody = Join-Path $work 'good-body.req'
Set-Content -Path $goodbody -Encoding UTF8 -Value @'
Up { id: up
    url  "https://example.com/upload"
    verb post
    param post string "note": "hello"
    param post file   "photo" type "image/png"
    body multipart
    result string }
Down { id: down
    url "https://example.com/photo"
    param string "Number"
    result file "{cache}/photos" "{id}-{Number}.jpg" }
Raw { id: raw
    url  "https://example.com/raw"
    verb put
    param string "Number"
    body raw "n={Number}" type "text/plain"
    result bytearray }
'@
& $dilc $goodbody -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-body.req: dilc refused a body or a file result that is fine'
    $failed++
}

# Two fields under one wire name inside one block is an error now (dilc review
# pass 2, 2026-10-18), but an own declaration replacing a REUSED one is the
# documented overlay and has to stay legal.
$goodoverlay = Join-Path $work 'good-overlay.req'
Set-Content -Path $goodoverlay -Encoding UTF8 -Value @'
Common { id: common
    header string "X-T": "a" }
A { id: a
    use request Common
    url "https://example.com/a"
    header string "X-T": "b" }
'@
& $dilc $goodoverlay -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-overlay.req: an own field no longer beats a reused one'
    $failed++
}

# dilc review 2026-10-19, fix round: what has to compile, and what the .http
# and curl files beside the code have to say.
#   RN-5  `type "..."` after json / form / multipart; the runtime honours it
#   RN-6  one owned type read from two JSON shapes
#   RN-14 a url-less shared block with `param post` and no verb
#   RN-9  curl pins: sha256//, and a cert pin as a comment
#   RN-12 declared query/form values percent-encoded in the .http
#   digest auth: a comment, not an Authorization header no client accepts
$goodfix = Join-Path $work 'good-fix1019.req'
Set-Content -Path $goodfix -Encoding UTF8 -Value @'
J { url "https://example.com/j"
    verb post
    param post int "n": 1
    body json type "application/vnd.api+json" }
F { url "https://example.com/f"
    verb post
    param post string "q": "a b&c=d"
    body form type "application/x-www-form-urlencoded; charset=utf-8" }
M { url "https://example.com/m"
    verb post
    param post string "a": "1"
    body multipart type "multipart/related" }
List { url "https://example.com/people"
    result json array { type "Person"
        member string "name" path "/full_name" } }
One { url "https://example.com/person"
    result json object { type "Person"
        member string "name" } }
Common { param post string "x": "1" }
Send { use request Common
    url "https://example.com/s"
    verb post }
Pin { url "https://example.com/p"
    param get string "s": "x y&z"
    tls pin "sha256/AAAA="
    tls pin "cert-sha256/BBBB=" }
Dig { url "https://example.com/d"
    auth digest "u" "p" }
'@
$gout = Join-Path $work 'gen-fix1019'
$msg = & $dilc $goodfix -o $gout 2>&1 | Out-String
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good-fix1019.req: dilc refused it'
    $msg.TrimEnd().Split("`n") | ForEach-Object { "        $_" }
    $failed++
} else {
    $http = Get-Content -Raw (Join-Path $gout 'good-fix1019.req.http')
    $curl = Get-Content -Raw (Join-Path $gout 'good-fix1019.req.curl.sh')
    $cpp  = Get-Content -Raw (Join-Path $gout 'good-fix1019.req.cpp')
    $checks = @(
        @($http, 'Content-Type: application/vnd.api+json', 'the json body''s declared type'),
        @($http, 'Content-Type: multipart/related; boundary=', 'the multipart body''s declared type'),
        @($http, 'q=a%20b%26c%3Dd', 'the form value percent-encoded'),
        @($http, '?s=x%20y%26z', 'the query value percent-encoded'),
        @($http, '# digest auth answers the server''s challenge', 'the digest comment'),
        @($curl, "--pinnedpubkey 'sha256//AAAA='", 'the key pin in curl''s syntax'),
        @($curl, '# tls pin cert-sha256/BBBB=: a certificate pin, which curl cannot express', 'the cert pin comment'),
        @($cpp, '"application/vnd.api+json"', 'the declared type in the descriptor')
    )
    foreach ($k in $checks) {
        if (-not $k[0].Contains($k[1])) { "  FAIL  good-fix1019.req: no $($k[2]) ($($k[1]))"; $failed++ }
    }
    if ($http.Contains('Authorization: Digest')) { '  FAIL  good-fix1019.req: a Digest Authorization header was printed'; $failed++ }
}

# Warnings, which must not fail the compile: a `param` no template reads, and
# an agent that looks like a template.
$warnreq = Join-Path $work 'warn-fix1019.req'
Set-Content -Path $warnreq -Encoding UTF8 -Value @'
A { url "https://example.com/a/{Id}"
    param string "Id"
    param string "Typo"
    agent "app/{Version}" }
'@
$msg = & $dilc $warnreq -o (Join-Path $work 'gen') 2>&1 | Out-String
if ($LASTEXITCODE -ne 0) { '  FAIL  warn-fix1019.req: refused'; $failed++ }
foreach ($w in 'no template of A names it', 'is not a template and its { } stay as they are') {
    if (-not $msg.Contains($w)) { "  FAIL  warn-fix1019.req: no warning `"$w`""; $failed++ }
}
if ($msg.Contains('"Id" is declared `param` alone')) { '  FAIL  warn-fix1019.req: a param the url reads was called dead'; $failed++ }

# The .http beside the generated code joins base+url the way the device's
# Url::resolve does (dilc review pass 2, 2026-10-18): a relative ref replaces
# the base path's last segment, "/x" the whole path, and dot-segments flatten.
$joinreq = Join-Path $work 'base-join.req'
Set-Content -Path $joinreq -Encoding UTF8 -Value @'
A { base "https://api.example.com/v1"
    url "posts" }
B { base "https://api.example.com/v1"
    url "/posts" }
C { base "https://api.example.com/v1/"
    url "posts" }
D { base "https://api.example.com/v1/"
    url "../admin/x" }
E { base "https://api.example.com/v1/list?page=2"
    url "?page=3" }
'@
& $dilc $joinreq -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  base-join.req: dilc refused a base+url join that is fine'
    $failed++
} else {
    $httpfile = Get-Content (Join-Path $work 'gen\base-join.req.http') -Raw
    foreach ($want in @('GET https://api.example.com/posts',
                        'GET https://api.example.com/v1/posts',
                        'GET https://api.example.com/admin/x',
                        # 2026-11-02i, RFC 3986 5.2.2: a query alone keeps the base's path.
                        'GET https://api.example.com/v1/list?page=3')) {
        if ($httpfile -cnotmatch [regex]::Escape($want)) {
            "  FAIL  base-join.req: the .http does not say `"$want`""
            $failed++
        }
    }
    if ($httpfile -cmatch [regex]::Escape('https://api.example.com/v1/admin')) {
        '  FAIL  base-join.req: ".." did not flatten in the .http'
        $failed++
    }
}

#-----------------------------------------------------------------------------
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

"$($cases.Count + $dilcases.Count + 9) cases, $failed failed"
exit ($failed -eq 0 ? 0 : 1)
