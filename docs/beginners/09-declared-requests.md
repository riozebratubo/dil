# 9. Declared requests: `.req` files and the Request element

**Module:** `dil/net` (`dil_net_req*`) and `dil/compiler` (which reads `.req`
files). **Switch it on:** list your `.req` files under `REQUESTS` in
`dil_app()`.

Writing every request in C++ gets repetitive: the address, the headers, the
timeouts, turning the JSON answer into your own types. A `.req` file
**describes** your API instead, and dilc writes the C++ for you. A screen then
sends a request with a `Request` element — no C++ at all.

## Step 1 — Describe the requests

Create `api.req` next to your `.dil` file:

```req
Common {
    id: common
    base "https://jsonplaceholder.typicode.com/"
}

ListPosts {
    id: posts
    use request Common
    url "posts"
    param get int "userId"
    result json array path "" {
        type "Post"
        member int    "id"
        member string "title"
    }
}

CreatePost {
    id: newpost
    use request Common
    url  "posts"
    verb post
    param post int    "userId"
    param post string "title"
    body json
    result json object {
        type "Created"
        member int "id"
    }
}
```

Reading it:

- Each block (`Common`, `ListPosts`, `CreatePost`) is one request; its `id` is
  the name a screen uses.
- `Common` has no `url`, so it is never sent itself: it holds what the others
  share. `use request Common` takes everything it says.
- `param get int "userId"` is a typed field sent in the address
  (`?userId=1`); `param post` goes in the body. A field with no default must be
  given before sending.
- `result json array ... { ... }` says what comes back, and which members to
  keep.

## Step 2 — Tell the build

```cmake
dil_app(
    SOURCES main.cpp
    DIL      ${CMAKE_CURRENT_SOURCE_DIR}/posts.dil
    REQUESTS ${CMAKE_CURRENT_SOURCE_DIR}/api.req)
```

Add `INTERNET` to `AndroidManifest.xml`, as for any network use.

## Step 3 — Send one from a screen

```dil requests
PostsPage : ColumnLayout {
    id: page
    property int    userId: 1
    property string draft:  ""
    property string line:   ""

    Request {
        id: posts
        request: "posts"                   // the id from api.req, checked at build time
        userId: page.userId                // a field, typed: text here would be an error
        onFinished: { page.line = "{result.count} posts" }
        onFailed:   { page.line = "{failure}: {message}" }
    }

    Request {
        id: poster
        request: "newpost"
        userId: page.userId
        title: page.draft
        onFinished: { page.line = "created post {result.id}" }
    }

    Button { text: "Load"; enabled: !posts.busy; onClicked: { posts.send() } }
    TextField { text: page.draft; onTextEdited: { page.draft = text } }
    Button { text: "Post"; onClicked: { poster.send() } }
    Label { text: posts.busy ? "loading…" : page.line }
}
```

- `send()` sends it; `busy`, `progress`, `success` and `failure` can be read
  at any moment, so the screen can show what is happening with bindings.
- `onFinished` runs when the answer came and was understood; `onFailed`
  otherwise, with `failure` (such as `Offline`, `Timeout`, `HttpStatus`) and
  `message`.
- A misspelt request id, a missing field, or a field of the wrong type is a
  **build** error, with a "did you mean".

## From C++, if you prefer

Each block is also a C++ class in namespace `req`, with a setter per field:

```cpp
#include "api.req.h"

void load_posts(int user)
{
    req::ListPosts r;
    r.set_userId(user);
    r.send([](const req::ListPosts::Result& res) {   // on the frame thread
        if (res.success)
            printf("%zu posts\n", res.rows.size());     // rows: std::vector<api::Post>
        else
            printf("%s\n", res.summary().c_str());     // "HttpStatus 404: Not Found", ...
    });
}
```

## Trying requests by hand

Every build writes `gen/api.req.http` and `gen/api.req.curl.sh` — the same
requests in forms you can run yourself. In the preview, the side panel's
**requests** section lists every request, lets you fill in the fields and
send one, and shows the answer.

## Going further

- `samples/api` — the worked example
- [Declared requests reference](../../dil/README.md#declared-requests-req) —
  headers, authentication, files, `into model`, retries, every option

## Next

[10. SQL databases](10-sql.md)
