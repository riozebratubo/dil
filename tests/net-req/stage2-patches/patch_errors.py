import io

p = 'tests/net-req/req-error-test.ps1'
s = io.open(p, encoding='utf-8').read()

# The stage-1 placeholder message is gone: `result json object` compiles now.
old = """    @{ name = 'stage-2-result'; want = 'is not built yet'; src = @'
A { id: a
    url "https://example.com/a"
    result json object }
'@ },
"""
new = """    @{ name = 'stage-3-result'; want = "stage 3's"; src = @'
A { id: a
    url "https://example.com/a"
    result file "x" "y" }
'@ },
"""
assert old in s
s = s.replace(old, new, 1)

old = """    @{ name = 'missing-ca'; want = 'cannot read the certificate'; src = @'
A { id: a
    url "https://example.com/a"
    tls ca "no-such-file.pem" }
'@ }
)
"""

new = """    @{ name = 'missing-ca'; want = 'cannot read the certificate'; src = @'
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
    @{ name = 'model-on-an-object'; want = 'this result is not one'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member string "x"
    }
    result json array into model "app::rows()" {
        type native "app::Row"
        member string "id"
    } }
'@ },
    @{ name = 'member-bad-type'; want = 'is not a member type'; src = @'
A { id: a
    url "https://example.com/a"
    result json object {
        type "Thing"
        member number "x"
    } }
'@ }
)
"""
assert old in s
s = s.replace(old, new, 1)

# ...and a good .req that uses the mapping, so the suite cannot pass by
# refusing everything json.
old = """& $dilc $good -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good.req: dilc refused a .req that is fine'
    $failed++
}
"""
new = """& $dilc $good -o (Join-Path $work 'gen') 2>&1 | Out-Null
if ($LASTEXITCODE -ne 0) {
    '  FAIL  good.req: dilc refused a .req that is fine'
    $failed++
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
"""
assert old in s
s = s.replace(old, new, 1)

s = s.replace('"$($cases.Count + 1) cases, $failed failed"',
              '"$($cases.Count + 2) cases, $failed failed"', 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('error test extended')
