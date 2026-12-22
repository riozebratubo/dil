# md's v14 row, after stage 4.
import io
import sys

p = 'the plan'
s = io.open(p, encoding='utf-8').read()

old = ('scoped with the user 2026-09-20, stages 1 and 2 of five built the same day and '
       'stage 3 on 2026-09-21:')
new = ('scoped with the user 2026-09-20, stages 1 and 2 of five built the same day and '
       'stages 3 and 4 on 2026-09-21:')
assert old in s, 'the v14 row opener moved'
s = s.replace(old, new, 1)

old = ' Stages 4–5 (the `Request` element, the preview panel, the sample and the documentation) not started |'
new = (' Stage 4 built 2026-09-21 — the `Request` element, and with it the two front ends '
       'meeting. `dilc` is now given the app’s `.req` files when it compiles a `.dil` '
       '(`--requests`, wired by `dil_android_app(… REQUESTS …)`), so '
       '`Request { request: "person"; Number: page.number }` is resolved where it is '
       'written: the id, every field name and every field’s type are checked at build '
       'time with a “did you mean”, a field the block declares with no default has to '
       'be given one, and a block with no url says it cannot be sent. What the screen holds '
       'is the generated class itself beside a `dil::RequestNode`, so a field write is that '
       'class’s typed setter and nothing is looked up by name at run time. Ten readable '
       'properties — `busy`, `progress`, `sent`, `received`, `attempt`, `success`, '
       '`status`, `failure`, `message`, `url` — polled once a frame, so a binding follows '
       'a request with no handler wired up at all; `onFinished` and `onFailed`, run in the '
       'element’s tick inside `build()` where every DIL handler runs; `send()` and '
       '`cancel()`, callable from a handler and not from a binding. `failure` is a '
       '`ReqFailure`, an enum dilc writes into the header of any screen that holds a '
       'Request, mirroring `dil::net::req::Failure` name for name, so '
       '`failure == ReqFailure.Offline` is a comparison the compiler checks. `result` is '
       'read a member at a time (question 2 answered): `result.<member>` for the members of '
       'a mapped object whose type DIL has, `text`, `length`, `path`, `filename` or `count` '
       'for the other result forms, and anything else is C++’s or is reached '
       'through the model it filled. A send is always explicit, and a request that was '
       'cancelled, superseded by a second `send()`, or orphaned by its element being '
       'destroyed runs neither handler — one generation counter, shared with the '
       'completion and outliving the element, decides all three, which is what makes a '
       'Request inside a `ListView` delegate safe. `dil/runtime/dil_request.{h,cpp}` is the '
       'one place the core runtime names `dil::net`, and its header reaches a generated '
       '`.dil.h` only when the screen wrote a Request. Verified: a new windowless screen '
       'suite, `req-element-test.ps1`, 38/38 over the v13 fake backend — a bound field '
       'reaching the wire, a mapped answer read member by member, a 404 with its status, a '
       'required field, a mangled header name, bindings watching `busy`, `progress`, '
       '`failure` and `url`, `cancel()` saying nothing, `send()` twice landing once, and a '
       'Request inside a repeated block with one node per copy — the error suite now 72 '
       'cases with 17 bad `.dil` files among them, the v13 and v14 suites unchanged, all '
       'four samples rebuilt and linking no `dil::RequestNode` at all, and `reqapp` fetching '
       'httpbin from two buttons with no C++ behind them. Stage 5 (the preview '
       'panel, `samples/api` and the documentation) not started |')
assert old in s, 'the v14 row tail moved'
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8').write(s)
sys.stdout.write('patched ' + p + '\n')
