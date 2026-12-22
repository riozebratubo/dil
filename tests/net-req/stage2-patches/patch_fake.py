import io

p = 'tests/net-core/net_fake_backend.h'
s = io.open(p, encoding='utf-8').read()


def sub(old, new):
    global s
    assert old in s, old[:80]
    s = s.replace(old, new, 1)


sub('''//   /setcookie        200 with a Set-Cookie header, taken from the query
//   /seen             200, and what the last request carried is recorded
//   anything else     Error::Unsupported, as the real desktop backend does''',
    '''//   /setcookie        200 with a Set-Cookie header, taken from the query
//   /seen             200, and what the last request carried is recorded
//   /json/<name>      200, application/json, one of the documents below --
//                     what the .req mapping test reads
//   anything else     Error::Unsupported, as the real desktop backend does''')

sub('''    if (path == "/seen")
        return answer(200, "OK", "seen");''',
    '''    if (path == "/seen")
        return answer(200, "OK", "seen");

    // The documents the .req mapping test maps. Fixed text rather than
    // anything generated: what each one is for is being read wrongly in
    // exactly one way.
    if (path.compare(0, 6, "/json/") == 0)
    {
        const std::string name = path.substr(6);
        std::string       doc;

        if (name == "person")
            doc = R"({"person":{"age":42,"name":"Ada","score":1.5,"active":true,)"
                  R"("home":{"city":"Lisbon","zip":"1000-001"},)"
                  R"("tags":[{"name":"red","weight":1},{"name":"green","weight":2}],)"
                  R"("words":["one","two"]},"extra":"ignored"})";
        else if (name == "loose")
            // Everything quoted, a bool as 1, a number where a string was
            // declared, and the optional members simply absent.
            doc = R"({"person":{"age":"42","name":7,"score":"1.5","active":1,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "nomember")
            doc = R"({"person":{"name":"Ada","score":1.5,"active":true,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "wrong")
            doc = R"({"person":{"age":{"no":1},"name":"Ada","score":1.5,"active":true,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "null")
            // A null is an absent member: the declared default covers it.
            doc = R"({"person":{"age":null,"name":null,"score":null,"active":null,)"
                  R"("tags":[],"words":[]}})";
        else if (name == "notobject")
            doc = R"([1, 2, 3])";
        else if (name == "bad")
            doc = "{this is not json";
        else if (name == "people")
            doc = R"({"people":[{"id":"a","name":"Ann","age":30},)"
                  R"({"id":"b","name":"Bob","age":40}]})";
        else if (name == "people2")
            // One row gone, one kept, one new: what `key` merges.
            doc = R"({"people":[{"id":"b","name":"Bobby","age":41},)"
                  R"({"id":"c","name":"Cid","age":50}]})";
        else if (name == "nopeople")
            doc = R"({"nothing":true})";
        else if (name == "badrow")
            doc = R"({"people":[{"id":"a","name":"Ann","age":30},{"id":"b","age":40}]})";
        else
            doc = R"({"hello":"world","n":7,"deep":{"list":[1,2,3]}})";

        out.status      = 200;
        out.status_text = "OK";
        out.headers.set("Content-Type", "application/json");
        deliver(t, doc);
        return;
    }''')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('fake backend patched')
