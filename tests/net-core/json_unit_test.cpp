// Standalone unit test for dil::json: the value, the parser and the printer.
//
// No DIL, no dilc, no window, no network -- and, worth saying, no dil::net
// either. What this links is dil_json.cpp, dil_json_net.cpp and this file,
// which is the whole of the claim that Response::json() costs an app that
// never calls it nothing: the bridge builds and links with not one object
// file of the network module in the room.
//
//     .\tests\net-core\json-unit-test.ps1

#include "dil/json/dil_json.h"

#include "dil/net/dil_net.h"

#include <stdio.h>
#include <string.h>

using namespace dil;
using json::Value;

//-----------------------------------------------------------------------------

static int g_fail = 0;

static void check(bool cond, const char* what)
{
    if (!cond)
    {
        printf("FAIL: %s\n", what);
        ++g_fail;
    }
}

static void check_str(const std::string& got, const char* want, const char* what)
{
    if (got != want)
    {
        printf("FAIL: %s -- got '%s', want '%s'\n", what, got.c_str(), want);
        ++g_fail;
    }
}

// The same, when what was wanted was itself built out of strings.
static void check_str(const std::string& got, const std::string& want, const char* what)
{
    check_str(got, want.c_str(), what);
}

static void check_int(long long got, long long want, const char* what)
{
    if (got != want)
    {
        printf("FAIL: %s -- got %lld, want %lld\n", what, got, want);
        ++g_fail;
    }
}

// Parse, and say so if it did not.
static Value ok_parse(const char* text, const char* what,
                      const json::Options& o = json::Options())
{
    Value       v;
    json::Error e;
    if (!json::parse(text, strlen(text), v, &e, o))
    {
        printf("FAIL: %s -- %s\n", what, e.summary().c_str());
        ++g_fail;
    }
    return v;
}

// And the other way: text that must not parse.
static json::Error bad_parse(const char* text, const char* what,
                             const json::Options& o = json::Options())
{
    Value       v;
    json::Error e;
    if (json::parse(text, strlen(text), v, &e, o))
    {
        printf("FAIL: %s -- it parsed\n", what);
        ++g_fail;
    }
    else if (e.message.empty())
    {
        printf("FAIL: %s -- it failed with no message\n", what);
        ++g_fail;
    }
    if (!v.is_null())
    {
        printf("FAIL: %s -- a failed parse left something behind\n", what);
        ++g_fail;
    }
    return e;
}

//-----------------------------------------------------------------------------
// What a value is, and what it reads as
//-----------------------------------------------------------------------------

static void test_types()
{
    const Value v = ok_parse(
        "{\"n\": null, \"b\": true, \"i\": 42, \"d\": 1.5, \"s\": \"hi\","
        " \"a\": [1, 2, 3], \"o\": {\"k\": \"v\"}}",
        "a document of one of each");

    check(v.is_object(), "the document is an object");
    check_int((long long)v.size(), 7, "seven members");

    check(v["n"].is_null(), "null is null");
    check(v["b"].is_bool() && v["b"].to_bool(), "true is a bool");
    check(v["i"].is_int() && !v["i"].is_double(), "42 is an int");
    check(v["d"].is_double() && !v["d"].is_int(), "1.5 is a double");
    check(v["i"].is_number() && v["d"].is_number(), "both are numbers");
    check(v["s"].is_string(), "a string is a string");
    check(v["a"].is_array(), "an array is an array");
    check(v["o"].is_object(), "an object is an object");

    check_str(json::type_name(v["a"].type()), "array", "type_name");

    check_int(v["i"].to_int(), 42, "an int reads as an int");
    check(v["i"].to_double() == 42.0, "an int reads as a double");
    check(v["d"].to_double() == 1.5, "a double reads as a double");
    check_int(v["d"].to_int(), 1, "a double reads as an int, truncated");
    check_str(v["s"].to_string(), "hi", "a string reads as a string");
    check_str(v["s"].str(), "hi", "and without a copy");

    // A bool is 1 and 0, because an API that answers 1 for true happens.
    check_int(v["b"].to_int(), 1, "true is 1");
    check(v["i"].to_bool(), "42 is true");

    // Anything but null.
    check((bool)v["i"], "a value that is there is true");
    check(!(bool)v["n"], "a null is false");
    check(!(bool)v["missing"], "and so is what is not there");

    // Arrays.
    check_int((long long)v["a"].size(), 3, "three elements");
    check_int(v["a"][1].to_int(), 2, "an element by index");
    check_int(v["a"][(size_t)2].to_int(), 3, "and by a size_t");

    int sum = 0;
    for (const Value& e : v["a"])
        sum += (int)e.to_int();
    check_int(sum, 6, "iterating an array");

    // Objects are walked by their members, which keep the order they came in.
    const Value& o = v["o"];
    check_int((long long)o.members().size(), 1, "one member");
    check_str(o.members()[0].first, "k", "the member's name");
    check_str(o.members()[0].second.str(), "v", "the member's value");
    check(o.has("k") && !o.has("nope"), "has()");

    // A scalar is an empty range rather than a surprise.
    int seen = 0;
    for (const Value& e : v["s"])
    {
        (void)e;
        ++seen;
    }
    check_int(seen, 0, "iterating a string gives nothing");
    check_int((long long)v["s"].size(), 0, "and its size is 0, not its length");
}

//-----------------------------------------------------------------------------
// Reading never fails
//-----------------------------------------------------------------------------

static void test_forgiving()
{
    const Value v = ok_parse("{\"a\": {\"b\": 7}, \"s\": \"text\"}", "a small document");

    check_int(v["a"]["b"].to_int(), 7, "a member of a member");
    check_int(v["a"]["nope"].to_int(-1), -1, "a member that is not there");
    check_int(v["nope"]["deep"]["deeper"].to_int(-1), -1, "a chain through nothing");
    check_int(v["s"]["b"].to_int(-1), -1, "a member of a string");
    check_int(v["a"][3].to_int(-1), -1, "an index into an object");
    check_int(v["a"]["b"][0].to_int(-1), -1, "an index into a number");
    check_str(v["a"].to_string("none"), "none", "an object read as a string");
    check(v["nope"].to_double(2.5) == 2.5, "a double default");
    check(v["nope"].to_bool(true), "a bool default");
    check(v["nope"].str().empty(), "str() of nothing is empty");

    // Reading through a const Value creates nothing, which is the point of the
    // const overload being the one a parsed document is held behind.
    check_int((long long)v.size(), 2, "and none of that added a member");
}

//-----------------------------------------------------------------------------
// Numbers
//-----------------------------------------------------------------------------

static void test_numbers()
{
    // The whole point of keeping int64 apart: an id past 2^53 comes back as
    // the number that was sent, not as its nearest double.
    const Value v = ok_parse("{\"id\": 9007199254740993, \"lat\": 0.1}", "a big id");
    check(v["id"].is_int(), "a big whole number is an int");
    check_int(v["id"].to_int(), 9007199254740993LL, "and it is exact");
    check_str(v.dump(), "{\"id\":9007199254740993,\"lat\":0.1}", "and it prints back exactly");

    check_str(ok_parse("[0]", "zero").dump(), "[0]", "0");
    check_str(ok_parse("[-0]", "minus zero").dump(), "[0]", "-0 is 0 as an int");
    check_str(ok_parse("[-17]", "a negative").dump(), "[-17]", "a negative int");
    check_str(ok_parse("[9223372036854775807]", "int64 max").dump(), "[9223372036854775807]",
              "the largest int64");
    check_str(ok_parse("[-9223372036854775808]", "int64 min").dump(),
              "[-9223372036854775808]", "the smallest int64");

    // Past what an int64 holds it is a double, and says so, rather than being
    // clamped to something the server never sent.
    const Value big = ok_parse("[9223372036854775808]", "one past int64 max");
    check(big[0].is_double(), "a whole number too big for an int64 is a double");

    // A double keeps its kind through a round trip: a ".0" rather than a bare
    // integer, so what was sent as 3.0 does not come back as an int.
    check_str(ok_parse("[3.0]", "a whole double").dump(), "[3.0]", "3.0 stays a double");
    check_str(ok_parse("[1e3]", "an exponent").dump(), "[1000.0]", "1e3 is a double");
    check_str(ok_parse("[1.5e-7]", "a small one").dump(), "[1.5e-07]", "1.5e-7");
    check_str(ok_parse("[0.1]", "a tenth").dump(), "[0.1]", "0.1 is not 0.10000000000000001");

    // The shortest text that reads back as this very double, which for some of
    // them is all seventeen digits.
    const char* hard = "[0.30000000000000004,2.2250738585072014e-308,1.7976931348623157e+308]";
    check_str(ok_parse(hard, "the awkward ones").dump(), hard, "the shortest round trip");

    check(!ok_parse("[1.0]", "a double").is_null(), "a document is not null");
    check_int(ok_parse("[1.9]", "truncation")[0].to_int(), 1, "to_int truncates");
    check_int(ok_parse("[-1.9]", "truncation")[0].to_int(), -1, "towards zero");

    // What RFC 8259 does not allow, and what a server therefore may not send.
    bad_parse("[01]", "a leading zero");
    bad_parse("[+1]", "a leading plus");
    bad_parse("[.5]", "a point with no digits before it");
    bad_parse("[5.]", "a point with no digits after it");
    bad_parse("[1e]", "an exponent with no digits");
    bad_parse("[1e+]", "an exponent with a sign and no digits");
    bad_parse("[NaN]", "NaN");
    bad_parse("[Infinity]", "Infinity");
    bad_parse("[-]", "a lone minus");
}

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------

static void test_strings()
{
    const Value v = ok_parse("[\"a\\\"b\", \"c\\\\d\", \"e\\/f\", \"\\b\\f\\n\\r\\t\","
                             " \"\\u0041\", \"\\u00e9\", \"\\u20ac\", \"\\ud83d\\ude00\"]",
                             "every escape");

    check_str(v[0].str(), "a\"b", "an escaped quote");
    check_str(v[1].str(), "c\\d", "an escaped backslash");
    check_str(v[2].str(), "e/f", "an escaped slash");
    check_str(v[3].str(), "\b\f\n\r\t", "the control escapes");
    check_str(v[4].str(), "A", "\\u0041");
    check_str(v[5].str(), "\xc3\xa9", "\\u00e9 is two bytes of UTF-8");
    check_str(v[6].str(), "\xe2\x82\xac", "\\u20ac is three");
    check_str(v[7].str(), "\xf0\x9f\x98\x80", "a surrogate pair is four");

    // What comes out: the seven short escapes, \u00xx for the rest of the
    // control characters, and UTF-8 passed through as the bytes it is.
    check_str(Value(std::string("a\"b\\c\nd\te\x01")).dump(), "\"a\\\"b\\\\c\\nd\\te\\u0001\"",
              "printing escapes what it must and no more");
    check_str(Value(std::string("\xe2\x82\xac")).dump(), "\"\xe2\x82\xac\"",
              "and leaves UTF-8 alone");
    check_str(json::quote("a\nb"), "\"a\\nb\"", "quote() on its own");

    // A string is UTF-8 and is checked, rather than passed on to bite a
    // renderer later.
    bad_parse("[\"\xff\xfe\"]", "bytes that are not UTF-8");
    bad_parse("[\"\xc3\"]", "a lead byte with no continuation");
    bad_parse("[\"\xc0\xaf\"]", "an overlong spelling of '/'");
    bad_parse("[\"\xed\xa0\x80\"]", "a surrogate spelled in UTF-8");
    bad_parse("[\"\\ud83d\"]", "a high surrogate on its own");
    bad_parse("[\"\\ude00\"]", "a low surrogate on its own");
    bad_parse("[\"\\ud83dx\"]", "a high surrogate followed by text");
    bad_parse("[\"\\u00g0\"]", "a \\u escape that is not hex");
    bad_parse("[\"\\x41\"]", "an escape that is not one");
    bad_parse("[\"a\nb\"]", "a raw newline in a string");
    bad_parse("[\"unterminated]", "a string that never ends");

    // Valid UTF-8 straight through the parser, unescaped.
    check_str(ok_parse("[\"\xe2\x82\xac\"]", "UTF-8 in the text")[0].str(), "\xe2\x82\xac",
              "UTF-8 is read as it stands");
}

//-----------------------------------------------------------------------------
// What a parse will and will not take
//-----------------------------------------------------------------------------

static void test_strictness()
{
    // A document may be any value, not only an object or an array.
    check_int(ok_parse("42", "a bare number").to_int(), 42, "a number is a document");
    check_str(ok_parse("\"hi\"", "a bare string").str(), "hi", "a string is a document");
    check(ok_parse("true", "a bare bool").to_bool(), "a bool is a document");
    check(ok_parse("null", "a bare null").is_null(), "a null is a document");
    check(ok_parse("  {}  ", "space around it").is_object(), "space around it is fine");
    check(ok_parse("\xef\xbb\xbf{}", "a byte order mark").is_object(), "a BOM is skipped");

    bad_parse("", "nothing at all");
    bad_parse("   ", "only space");
    bad_parse("{} {}", "two documents");
    bad_parse("{\"a\":1}x", "something after the document");
    bad_parse("{", "an object that never ends");
    bad_parse("[1,2", "an array that never ends");
    bad_parse("{a:1}", "an unquoted name");
    bad_parse("{\"a\" 1}", "a name with no colon");
    bad_parse("{\"a\":1,}", "a trailing comma in an object");
    bad_parse("[1,]", "a trailing comma in an array");
    bad_parse("[1,,2]", "two commas");
    bad_parse("[1 2]", "a missing comma");
    bad_parse("tru", "a half-written literal");
    bad_parse("[// a comment\n1]", "a comment, by default");

    // Where it stopped, in the terms an editor uses.
    const json::Error e = bad_parse("{\n  \"a\": 1,\n  \"b\": x\n}", "a bad value on line 3");
    check_int(e.line, 3, "the line it stopped on");
    check_int(e.column, 8, "the column");
    check(e.offset == 19, "the offset");
    check(!e.summary().empty(), "and a summary to show");
    check(e.summary().compare(0, 4, "3:8:") == 0, "which leads with where");

    // The recursion is the stack, so there is a limit and it is an error
    // rather than a crash.
    std::string deep;
    for (int i = 0; i < 400; ++i)
        deep += '[';
    for (int i = 0; i < 400; ++i)
        deep += ']';
    bad_parse(deep.c_str(), "400 deep, against a limit of 128");

    json::Options roomy;
    roomy.max_depth = 512;
    check(!ok_parse(deep.c_str(), "400 deep, against a limit of 512", roomy).is_null(),
          "and the limit is what says so");

    // An error may be asked for or not.
    Value v;
    check(!json::parse("{", 1, v), "a parse with nowhere to put the error still fails");
}

//-----------------------------------------------------------------------------
// The two relaxations
//-----------------------------------------------------------------------------

static void test_options()
{
    json::Options o;
    o.comments        = true;
    o.trailing_commas = true;

    const char* text =
        "{\n"
        "  // what this is\n"
        "  \"name\": \"config\",   /* and a note in the middle */\n"
        "  \"list\": [1, 2, 3,],\n"
        "}\n";

    const Value v = ok_parse(text, "a file a person wrote", o);
    check_str(v["name"].str(), "config", "the member past the comments");
    check_int((long long)v["list"].size(), 3, "and the list past its trailing comma");
    check_str(v.dump(), "{\"name\":\"config\",\"list\":[1,2,3]}", "printed back as plain JSON");

    check(ok_parse("[1] // trailing", "a comment after the document", o).is_array(),
          "a comment may follow the document");
    check(ok_parse("/* first */ [1]", "a comment before it", o).is_array(),
          "and precede it");

    bad_parse("[1] /* never closed", "an unterminated comment", o);
    bad_parse("[,]", "a comma with nothing before it", o);
    bad_parse("{,}", "the same in an object", o);

    // Off by default is the point: what came off the network is held to plain
    // JSON.
    bad_parse("[1,]", "a trailing comma with the default options");
}

//-----------------------------------------------------------------------------
// Building one
//-----------------------------------------------------------------------------

static void test_building()
{
    Value body = json::object();
    body["from"]    = "DIL";
    body["version"] = 13;
    body["ratio"]   = 0.5;
    body["on"]      = true;
    body["nothing"] = nullptr;

    check_str(body.dump(),
              "{\"from\":\"DIL\",\"version\":13,\"ratio\":0.5,\"on\":true,\"nothing\":null}",
              "a body, built");

    // A member reached for is made, and a null becomes what it is used as.
    Value deep;
    deep["user"]["name"]   = "Ada";
    deep["user"]["tags"][1] = "second";
    check_str(deep.dump(), "{\"user\":{\"name\":\"Ada\",\"tags\":[null,\"second\"]}}",
              "[] builds what is not there");

    // Setting a name again replaces it, in place, rather than adding a second.
    body["version"] = 14;
    body.set("from", "DIL again");
    check_int(body["version"].to_int(), 14, "a member set again");
    check_int((long long)body.size(), 5, "and there is still one of it");
    check_str(body["from"].str(), "DIL again", "set() replaces too");

    check(body.remove("nothing"), "remove() says it removed one");
    check(!body.remove("nothing"), "and that there is no second one");
    check(!body.has("nothing"), "and it is gone");

    Value list = json::array();
    list.push_back(1).push_back("two").push_back(3.5);
    list.push_back(json::object().set("k", "v"));
    check_str(list.dump(), "[1,\"two\",3.5,{\"k\":\"v\"}]", "an array, built");

    check_str(json::object().dump(), "{}", "an empty object");
    check_str(json::array().dump(), "[]", "an empty array");

    Value scalar = 5;
    scalar.clear();
    check(scalar.is_null(), "clear() makes it null again");

    // A value copies and moves like any other.
    const Value copy = list;
    check_str(copy.dump(), list.dump(), "a copy is the same document");
    Value moved = std::move(list);
    check_str(moved[1].str(), "two", "and a move takes it");
}

//-----------------------------------------------------------------------------
// Printing
//-----------------------------------------------------------------------------

static void test_printing()
{
    const Value v = ok_parse("{\"a\":[1,{\"b\":null}],\"c\":\"d\"}", "a nest");

    check_str(v.dump(), "{\"a\":[1,{\"b\":null}],\"c\":\"d\"}", "compact has no spaces at all");

    const char* pretty =
        "{\n"
        "  \"a\": [\n"
        "    1,\n"
        "    {\n"
        "      \"b\": null\n"
        "    }\n"
        "  ],\n"
        "  \"c\": \"d\"\n"
        "}";
    check_str(v.dump(2), pretty, "and two spaces a level when asked");

    check_str(ok_parse("{\"a\":{},\"b\":[]}", "empties").dump(2),
              "{\n  \"a\": {},\n  \"b\": []\n}", "an empty container stays on its line");

    // dump_to() appends, for a caller assembling something larger.
    std::string out = "body=";
    v.dump_to(out);
    check(out.compare(0, 5, "body=") == 0 && out.size() > 5, "dump_to() appends");

    // Members keep the order they were parsed in, which is what makes a round
    // trip readable rather than merely equivalent.
    check_str(ok_parse("{\"z\":1,\"a\":2,\"m\":3}", "order").dump(),
              "{\"z\":1,\"a\":2,\"m\":3}", "members keep their order");

    // A duplicate name: the last one wins, as a browser's JSON.parse() does.
    const Value dup = ok_parse("{\"a\":1,\"a\":2}", "a duplicate name");
    check_int(dup["a"].to_int(), 2, "the last of a duplicate name wins");
    check_int((long long)dup.size(), 1, "and there is one member, not two");
}

//-----------------------------------------------------------------------------
// The round trip
//-----------------------------------------------------------------------------
//
// Text -> Value -> text -> Value -> text. The second and third must be the
// same string: that is what says nothing was lost in the middle.

static void round_trip(const char* text, const char* what)
{
    Value       a;
    json::Error e;
    if (!json::parse(text, strlen(text), a, &e))
    {
        printf("FAIL: %s -- %s\n", what, e.summary().c_str());
        ++g_fail;
        return;
    }

    const std::string once = a.dump();

    Value b;
    if (!json::parse(once, b, &e))
    {
        printf("FAIL: %s -- the printed form did not parse: %s\n", what, e.summary().c_str());
        ++g_fail;
        return;
    }

    check_str(b.dump(), once.c_str(), what);

    // And the pretty form is the same document, printed with room.
    Value c;
    if (!json::parse(a.dump(4), c, &e))
    {
        printf("FAIL: %s -- the pretty form did not parse: %s\n", what, e.summary().c_str());
        ++g_fail;
        return;
    }
    check_str(c.dump(), once.c_str(), "the pretty form is the same document");
}

static void test_round_trip()
{
    round_trip("{}", "an empty object");
    round_trip("[]", "an empty array");
    round_trip("null", "a null");
    round_trip("[true,false,null]", "the literals");
    round_trip("[1,-2,3000000000,9007199254740993]", "ints");
    round_trip("[0.5,-0.25,1e+100,1.7976931348623157e+308]", "doubles");
    round_trip("[\"\",\"a\\\"b\",\"\\u0001\",\"\xe2\x82\xac\",\"\xf0\x9f\x98\x80\"]", "strings");
    round_trip("{\"a\":{\"b\":{\"c\":[1,[2,[3]]]}}}", "a nest");
    round_trip(
        "{\"slideshow\":{\"author\":\"Yours Truly\",\"date\":\"date of publication\","
        "\"slides\":[{\"title\":\"Wake up to WonderWidgets!\",\"type\":\"all\"},"
        "{\"items\":[\"Why <em>WonderWidgets</em> are great\",\"Who <em>buys</em> "
        "WonderWidgets\"],\"title\":\"Overview\",\"type\":\"all\"}],"
        "\"title\":\"Sample Slide Show\"}}",
        "what httpbin.org/json answers");
}

//-----------------------------------------------------------------------------
// The bridge
//-----------------------------------------------------------------------------
//
// Response::json() is a translation unit of its own, and this file links it
// without linking dil::net at all -- which is the arrangement that keeps JSON
// off an app that only fetches.

static void test_response()
{
    dil::net::Response r;
    r.status = 200;
    r.body   = "{\"slideshow\":{\"title\":\"Sample Slide Show\",\"slides\":[{\"title\":\"one\"},"
             "{\"title\":\"two\"}]}}";

    const Value v = r.json();
    check_str(v["slideshow"]["title"].str(), "Sample Slide Show", "a response, parsed");
    check_int((long long)v["slideshow"]["slides"].size(), 2, "and its array");
    check_str(v["slideshow"]["slides"][1]["title"].str(), "two", "and into the array");

    // A body that is not JSON is a null value and an error that says why,
    // rather than anything that has to be caught.
    dil::net::Response html;
    html.body = "<!doctype html>";

    json::Error  e;
    const Value  none = html.json(&e);
    check(none.is_null(), "a body that is not JSON parses to null");
    check(!e.ok(), "and the error says so");
    check_int(e.line, 1, "with a line");

    // An empty body is the same, and asking without an error is allowed.
    dil::net::Response empty;
    check(empty.json().is_null(), "an empty body is null");
}

//-----------------------------------------------------------------------------

// Big objects: past 16 members a name is found through an index (review
// 2026-11-20c). Every way of changing one must leave lookups right.
static void test_big_objects()
{
    char name[16];
    Value o = json::object();
    for (int i = 0; i < 100; ++i)
    {
        snprintf(name, sizeof name, "k%d", i);
        o[name] = i;
    }
    check_int((long long)o.size(), 100, "100 names built with operator[]");
    check_int(o["k0"].to_int(-1), 0, "big: the first name");
    check_int(o["k99"].to_int(-1), 99, "big: the last name");
    check(!o.has("k100"), "big: a name never set");

    o.set("k50", "fifty");
    check_int((long long)o.size(), 100, "big: set() of a name there replaces it");
    check_str(o["k50"].str(), "fifty", "big: the replaced value");

    check(o.remove("k10"), "big: remove() finds the name");
    check(!o.has("k10"), "big: a removed name is gone");
    check_int(o["k11"].to_int(-1), 11, "big: names after a removed one still found");
    o["k10"] = 1010;
    check_int(o["k10"].to_int(-1), 1010, "big: a name added again after remove()");
    check_int(o["k99"].to_int(-1), 99, "big: the index made again after remove()");
    check_int(o.members().back().second.to_int(-1), 1010, "big: a new name goes last");

    const Value copy = o;
    check_int(copy["k77"].to_int(-1), 77, "big: a copy finds names");
    Value moved = std::move(Value(copy));
    check_int(moved["k3"].to_int(-1), 3, "big: a moved value finds names");
    moved["extra"] = true;
    check(!copy.has("extra"), "big: adding to the copy leaves the original alone");
    check(moved.has("extra"), "big: the name added to the copy");

    Value assigned;
    assigned = copy;
    check_int(assigned["k42"].to_int(-1), 42, "big: an assigned value finds names");
    assigned.clear();
    check(!assigned.has("k42"), "big: clear() forgets the names");
    assigned["z"] = 1;
    check_int(assigned["z"].to_int(-1), 1, "big: a cleared value used again");

    // Parsed: the parser's index is handed over, and a duplicate name still
    // means the last one.
    std::string text = "{";
    for (int i = 0; i < 40; ++i)
    {
        snprintf(name, sizeof name, "\"p%d\":%d,", i, i);
        text += name;
    }
    text += "\"p5\":555,\"tail\":1}";
    Value parsed = ok_parse(text.c_str(), "a big object");
    check_int((long long)parsed.size(), 41, "big parsed: a duplicate replaced, not added");
    check_int(parsed["p5"].to_int(-1), 555, "big parsed: the last of a duplicate wins");
    check_int(parsed["p39"].to_int(-1), 39, "big parsed: a late name");
    check(!parsed.has("p40"), "big parsed: a name not in it");
    parsed["p0"] = "zero";
    check_str(parsed["p0"].str(), "zero", "big parsed: operator[] replaces through the handed index");
    parsed["new"] = 7;
    check_int(parsed["new"].to_int(-1), 7, "big parsed: a name added after the parse");
    check_int((long long)parsed.size(), 42, "big parsed: one name added");
    check_str(parsed.dump().substr(0, 10), "{\"p0\":\"zer", "big parsed: member order kept");
}

int main()
{
    test_big_objects();
    test_types();
    test_forgiving();
    test_numbers();
    test_strings();
    test_strictness();
    test_options();
    test_building();
    test_printing();
    test_round_trip();
    test_response();

    if (g_fail == 0)
        printf("dil::json unit test: all checks passed\n");
    else
        printf("dil::json unit test: %d check(s) failed\n", g_fail);
    return g_fail == 0 ? 0 : 1;
}
