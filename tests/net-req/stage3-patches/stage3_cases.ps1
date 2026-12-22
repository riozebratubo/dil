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
'@ }
)
