import io

p = 'tests/net-req/req_unit_test.cpp'
s = io.open(p, encoding='utf-8').read()


def sub(old, new):
    global s
    assert old in s, old[:90]
    s = s.replace(old, new, 1)


sub('''// headers, auth, retries, redirects, a non-2xx, `discard body`, both result
// forms, send_blocking(), build(), and the whole string-keyed registry --
// make_request(), prepare_request() and what each of them refuses.''',
    '''// headers, auth, retries, redirects, a non-2xx, `discard body`, the result
// forms -- the plain two and every json one, mapped into the classes in
// req_test_types.h -- send_blocking(), send_into(), build(), and the whole
// string-keyed registry: make_request(), prepare_request() and what each of
// them refuses.''')

# --- the json tests, before the odds and ends --------------------------------
old = '''//-----------------------------------------------------------------------------
// The pieces the rest leans on
//-----------------------------------------------------------------------------

void test_bits()
{'''

new = r'''//-----------------------------------------------------------------------------
// The json results
//-----------------------------------------------------------------------------
//
// The mapping dilc wrote, against the documents tests/net-core/net_fake_backend.h
// serves from /json/<name> -- each of which is wrong in exactly one way, or in
// no way at all.

// Sends one and waits for its handler, which is what every test below does.
template <class Req>
typename Req::Result fetch(Req& r)
{
    typename Req::Result out;
    bool                 done = false;
    r.send([&](const typename Req::Result& res) {
        out  = res;
        done = true;
    });
    if (!pump_until(done))
        printf("  FAIL  a request never came back\n");
    return out;
}

void test_json_untyped()
{
    section("result json object, untyped");

    req::Raw      raw;
    const auto    res = fetch(raw);

    check(res.success, "the document arrived");
    check_eq(res.json["hello"].to_string(), "world", "a member of the document");
    check_eq(res.json["n"].to_int(), 7, "...and a number, as a number");
    check_eq(res.json["deep"]["list"][0].to_int(), 1, "nesting survives");
    check_eq(res.json["nothing"]["at"]["all"].to_string("-"), "-",
             "and reading what is not there cannot fail");
    check(!res.body.empty(), "the raw body is kept beside the mapping");
}

void test_json_object()
{
    section("result json object, mapped");

    req::GetPerson  r;
    const auto      res = fetch(r);
    const app::Person& p = res.value;

    check(res.success, "the answer mapped");
    check_eq(p.age_, 42, "int, through set_age()");
    check_eq(p.sets, 1, "...which is the setter, not the field beside it");
    check_eq(p.name, "Ada", "string, into a plain field");
    check(p.score > 1.49 && p.score < 1.51, "real");
    check(p.active, "bool");
    check_eq(p.nickname, "unset", "a `: null` member the answer does not have is left alone");
    check_eq(p.rank, 9, "...and one with a default takes it");

    // A nested object, into a class that has nothing but setters.
    check_eq(p.home.city(), "Lisbon", "a nested object, through a setter");
    check_eq(p.home.zip(), "1000-001", "...and its second member");

    check_eq((long long)p.tags.size(), 2, "a list of objects");
    check_eq(p.tags[0].name, "red", "an element's member, at a relative path");
    check_eq(p.tags[1].weight, 2, "...and the second element's");

    check_eq((long long)p.words.size(), 2, "list<string>");
    check_eq(p.words[1], "two", "...in order");

    check(res.status == 200, "the facts are the ones every result carries");
    check(res.total_ms >= 0, "...including the timings");
}

void test_json_lenient()
{
    section("what a mapped member will put up with");

    // Everything quoted, a bool as 1, a number where a string was declared,
    // and a null where a default was.
    req::Loose  loose;
    const auto  res = fetch(loose);

    check(res.success, "a server that quotes its numbers still maps");
    check_eq(res.value.age_, 42, "\"42\" as an int");
    check_eq(res.value.name, "7", "7 as a string");
    check(res.value.score > 1.49 && res.value.score < 1.51, "\"1.5\" as a real");
    check(res.value.active, "1 as a bool");
    check_eq(res.value.rank, 9, "a null takes the default, like an absent member");
    check_eq(res.value.home.zip(), "none", "...and so does an absent one");
    check_eq((long long)res.value.tags.size(), 0, "an empty list is a list");

    // ...and what it will not: a null where nothing was declared.
    req::LooseNull nul;
    const auto     nres = fetch(nul);
    check(!nres.success, "a null for a required member is a missing member");
    check(nres.failure == rq::Failure::MissingMember, "...by that name");

    req::NoMember miss;
    const auto    mres = fetch(miss);
    check(!mres.success, "a required member that is not there fails");
    check(mres.failure == rq::Failure::MissingMember, "MissingMember");
    check(mres.message.find("age") != std::string::npos, "...and the message names it");
    check(mres.status == 200, "the answer still says what the server said");

    req::BadMember bad;
    const auto     bres = fetch(bad);
    check(!bres.success, "an object where an int was declared fails");
    check(bres.failure == rq::Failure::BadMember, "BadMember");
    check(bres.message.find("app::Person.age") != std::string::npos,
          "...and the message names the member");
    check(bres.message.find("object") != std::string::npos, "...and what was there instead");

    req::BadJson notjson;
    const auto   jres = fetch(notjson);
    check(!jres.success, "a body that is not json fails");
    check(jres.failure == rq::Failure::BadJson, "BadJson");
    check(jres.message.find("1:") != std::string::npos, "...and says where the parse stopped");

    req::NotObject notobj;
    const auto     ores = fetch(notobj);
    check(!ores.success, "a document that is a list where an object was declared fails");
    check(ores.failure == rq::Failure::BadMember, "BadMember, naming the result");

    // `discard body` with a mapping: the payload only, not a second copy.
    req::QuietPerson quiet;
    const auto       qres = fetch(quiet);
    check(qres.success, "`discard body` still maps");
    check_eq(qres.value.name, "Ada", "...into the same object");
    check(qres.body.empty(), "...and the raw body is not kept");
}

void test_json_owned()
{
    section("the structs dilc writes");

    req::GetHello r;
    const auto    res = fetch(r);

    check(res.success, "a `type \"Hello\"` result maps");
    check_eq(res.value.hello, "world", "a member of the struct dilc wrote");
    check_eq(res.value.n, 7, "...and another");
    check_eq((long long)res.value.deep.list.size(), 3, "a struct inside the struct");
    check_eq(res.value.deep.list[2], "3", "...whose numbers read as strings");
}

void test_json_array()
{
    section("result json array");

    req::ListPeople list;
    const auto      res = fetch(list);

    check(res.success, "the rows arrived");
    check_eq((long long)res.rows.size(), 2, "two of them");
    check_eq(res.rows[0].id, "a", "the first row's key");
    check_eq(res.rows[1].name, "Bob", "the second row's name");
    check_eq(res.rows[1].age, 40, "...and its number");

    req::NoArray none;
    const auto   nres = fetch(none);
    check(!nres.success, "an array that is not where the path says fails");
    check(nres.failure == rq::Failure::MissingMember, "MissingMember, naming the path");
    check(nres.message.find("/people") != std::string::npos, "...and the path is in it");

    req::BadRow badrow;
    const auto  bres = fetch(badrow);
    check(!bres.success, "one row that will not map fails the answer");
    check(bres.failure == rq::Failure::MissingMember, "...as a missing member");
    check_eq((long long)bres.rows.size(), 0, "and half a list is not handed over");
}

void test_json_model()
{
    section("into model");

    app::contacts() = app::Contacts();

    req::FillContacts fill;
    const auto        fres = fetch(fill);

    check(fres.success, "the rows reached the model");
    check_eq(fres.row_count, 2, "...and the result says how many");
    check_eq((long long)app::contacts().rows.size(), 2, "the model holds them");
    check_eq(app::contacts().rows[0].name, "Ann", "in the answer's order");
    check_eq(app::contacts().log, "assign;", "with no key, every row is replaced");

    // The same model, a different answer: one row gone, one kept, one new.
    app::contacts().log.clear();

    req::MergeContacts merge;
    const auto         mres = fetch(merge);

    check(mres.success, "the merge ran");
    check_eq((long long)app::contacts().rows.size(), 2, "two rows after it");
    check_eq(app::contacts().rows[0].id, "b", "the row that survived is first");
    check_eq(app::contacts().rows[0].name, "Bobby", "...and was updated in place");
    check_eq(app::contacts().rows[1].id, "c", "the new one is second");
    check_eq(app::contacts().log, "move 1->0;set 0;insert 1;remove 2,1;",
             "a key merges rather than replacing");
}

void test_json_into_and_blocking()
{
    section("send_into and send_blocking");

    // An object the app already holds: what the answer does not name is left
    // exactly as it was.
    app::Person mine;
    mine.nickname = "kept";
    mine.name     = "was here";

    bool done = false;
    req::GetPerson r;
    req::GetPerson::Result out;
    r.send_into(mine, [&](const req::GetPerson::Result& res) {
        out  = res;
        done = true;
    });
    check(pump_until(done), "send_into came back");
    check(out.success, "...having mapped");
    check_eq(mine.age_, 42, "the app's own object was filled");
    check_eq(mine.name, "Ada", "...member by member");
    check_eq(mine.nickname, "kept", "and what the answer does not name is untouched");
    check_eq(out.value.age_, 0, "Result::value stays empty: the object is where it went");

    // Blocking, on this thread.
    req::GetPerson b;
    const req::GetPerson::Result br = b.send_blocking();
    check(br.success, "send_blocking mapped too");
    check_eq(br.value.name, "Ada", "...into its own Result");

    req::ListPeople lb;
    const req::ListPeople::Result lr = lb.send_blocking();
    check_eq((long long)lr.rows.size(), 2, "and so did a blocking array");

    // The id-keyed API knows the block, and hands back the raw body: only the
    // generated class knows a shape to map into.
    bool       rdone = false;
    rq::Result rres;
    rq::make_request("getperson", net::Fields(), net::Fields(), [&](const rq::Result& res) {
        rres  = res;
        rdone = true;
    });
    check(pump_until(rdone), "make_request found the mapped block by its id");
    check(rres.success, "...and sent it");
    check(rres.body.find("\"age\":42") != std::string::npos, "...giving back the body itself");
}

//-----------------------------------------------------------------------------
// The pieces the rest leans on
//-----------------------------------------------------------------------------

void test_bits()
{'''
sub(old, new)

# --- the worker hook itself --------------------------------------------------
old = '''    Request big(Method::Get, "http://fake.invalid/big/10000000");'''
new = '''    // The other thing dil::net grew for this: a transform between the answer
    // landing and the completion being queued. Off the frame thread is the
    // whole point of it, so that is what is checked.
    {
        Request          r(Method::Get, "http://fake.invalid/ok");
        r.tls.allow_cleartext = true;

        std::thread::id worker;
        bool            ran = false, done = false;
        r.on_worker = [&](Response& res) {
            worker = std::this_thread::get_id();
            ran    = true;
            res.body += " and then some";
        };

        std::string saw;
        dil::net::send(r, [&](const Response& res) {
            saw  = res.body;
            done = true;
        });
        check(pump_until(done), "the request came back");
        check(ran, "the worker step ran");
        check(worker != std::this_thread::get_id(), "...on the worker, not on this thread");
        check_eq(saw, "hello and then some", "...and what it left is what the handler saw");
    }

    Request big(Method::Get, "http://fake.invalid/big/10000000");'''
sub(old, new)

# --- main --------------------------------------------------------------------
sub('''    test_registry();
    test_bits();''',
    '''    test_registry();
    test_json_untyped();
    test_json_object();
    test_json_lenient();
    test_json_owned();
    test_json_array();
    test_json_model();
    test_json_into_and_blocking();
    test_bits();''')

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('unit test extended')
