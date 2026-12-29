// json_unit_test.cpp ported onto dil/test. Same value,
// parser and printer checks, now DIL_TESTs with dil/test's own runner instead
// of a hand-rolled tally. json_unit_test.cpp/json-unit-test.ps1 stay as they
// are.
//
// No DIL, no dilc, no window, no network -- and, worth saying, no dil::net
// either: dil_json.cpp and dil_json_net.cpp are the whole of the claim that
// Response::json() costs an app that never calls it nothing.
//
//   .\tests\net-core\json-unit-dtest.ps1

#include "dil/json/dil_json.h"

#include "dil/net/dil_net.h"

#include "dil/test/dil_test.h"

#include <locale.h>
#include <string.h>

using namespace dil;
using json::Value;

//-----------------------------------------------------------------------------

namespace {

void check(bool cond, const char* what) { EXPECT2(cond, what); }

void check_str(const std::string& got, const char* want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " -- got '" + got + "', want '" + want + "'");
}

// The same, when what was wanted was itself built out of strings.
void check_str(const std::string& got, const std::string& want, const char* what)
{
    check_str(got, want.c_str(), what);
}

void check_int(long long got, long long want, const char* what)
{
    EXPECT2(got == want, std::string(what) + " -- got " + std::to_string(got) + ", want " +
                             std::to_string(want));
}

// Parse, and say so if it did not.
Value ok_parse(const char* text, const char* what, const json::Options& o = json::Options())
{
    Value       v;
    json::Error e;
    if (!json::parse(text, strlen(text), v, &e, o))
        check(false, (std::string(what) + " -- " + e.summary()).c_str());
    return v;
}

// And the other way: text that must not parse.
json::Error bad_parse(const char* text, const char* what, const json::Options& o = json::Options())
{
    Value       v;
    json::Error e;
    if (json::parse(text, strlen(text), v, &e, o))
        check(false, (std::string(what) + " -- it parsed").c_str());
    else if (e.message.empty())
        check(false, (std::string(what) + " -- it failed with no message").c_str());
    if (!v.is_null())
        check(false, (std::string(what) + " -- a failed parse left something behind").c_str());
    return e;
}

} // namespace

//-----------------------------------------------------------------------------
// What a value is, and what it reads as
//-----------------------------------------------------------------------------

DIL_TEST(Json, types)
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

DIL_TEST(Json, forgiving)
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

DIL_TEST(Json, numbers)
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

// JSON's decimal point is '.', whatever locale the process is in: strtod and
// printf follow LC_NUMERIC, and under one with a decimal comma "1.5" read as 1
// and 1.5 printed as "1,5".
DIL_TEST(Json, numbers_under_a_decimal_comma)
{
    const std::string was = setlocale(LC_NUMERIC, nullptr);
    const char*       set = nullptr;
    for (const char* name : { "de-DE", "de_DE.UTF-8", "de_DE", "pt-BR", "pt_BR.UTF-8", "German", "fr_FR.UTF-8" })
        if ((set = setlocale(LC_NUMERIC, name)) != nullptr)
            break;
    const struct lconv* lc    = localeconv();
    const bool          comma = set && lc && lc->decimal_point && strcmp(lc->decimal_point, ",") == 0;
    if (!comma)
    {
        setlocale(LC_NUMERIC, was.c_str());
        DIL_SKIP("this system has no locale with a decimal comma to set");
    }

    const Value v = ok_parse("[1.5, 0.1, -2.25e3, 3.0]", "doubles, under a decimal comma");
    const bool   read = v[0].to_double() == 1.5 && v[1].to_double() == 0.1 && v[2].to_double() == -2250.0;
    const std::string text = v.dump();
    const std::string hard = ok_parse("[0.30000000000000004]", "an awkward one").dump();
    setlocale(LC_NUMERIC, was.c_str());   // (before the checks: a failed one must not leave it set)

    check(read, "a double is read by JSON's point, not the locale's");
    check_str(text, "[1.5,0.1,-2250.0,3.0]", "and printed with it");
    check_str(hard, "[0.30000000000000004]", "the shortest round trip still holds");
}

//-----------------------------------------------------------------------------
// Strings
//-----------------------------------------------------------------------------

DIL_TEST(Json, strings)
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

DIL_TEST(Json, strictness)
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

DIL_TEST(Json, options)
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

DIL_TEST(Json, building)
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

// Every integer type a count or an id comes in builds a value: int64_t and
// size_t are long/unsigned long on Android, Linux and macOS, and without their
// own constructors Value(id) and v.size() were ambiguous there (and `long` was
// ambiguous everywhere). An unsigned past INT64_MAX is a double, not a
// negative int.
DIL_TEST(Json, every_integer_type)
{
    const long               l  = -7;
    const unsigned long      ul = 7;
    const int64_t            i6 = -9000000000LL;
    const size_t             sz = 3;
    const std::vector<int>   three(3);
    Value o = json::object();
    o["l"]  = l;
    o["ul"] = ul;
    o["i6"] = i6;
    o["sz"] = sz;
    o.set("count", three.size());
    check_str(o.dump(), "{\"l\":-7,\"ul\":7,\"i6\":-9000000000,\"sz\":3,\"count\":3}", "long, unsigned long, int64_t, size_t");
    check(o["sz"].is_int(), "a size is an int");

    const Value big = (unsigned long long)18446744073709551615ull;
    check(big.is_double(), "UINT64_MAX is a double");
    check(big.to_double() > 1.8e19, "and positive");
    const Value edge = (unsigned long long)9223372036854775807ull;
    check(edge.is_int() && edge.to_int() == INT64_MAX, "INT64_MAX stays an int");
}

//-----------------------------------------------------------------------------
// Printing
//-----------------------------------------------------------------------------

DIL_TEST(Json, printing)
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

namespace {

void round_trip(const char* text, const char* what)
{
    Value       a;
    json::Error e;
    if (!json::parse(text, strlen(text), a, &e))
    {
        check(false, (std::string(what) + " -- " + e.summary()).c_str());
        return;
    }

    const std::string once = a.dump();

    Value b;
    if (!json::parse(once, b, &e))
    {
        check(false, (std::string(what) + " -- the printed form did not parse: " +
                       e.summary()).c_str());
        return;
    }

    check_str(b.dump(), once.c_str(), what);

    // And the pretty form is the same document, printed with room.
    Value c;
    if (!json::parse(a.dump(4), c, &e))
    {
        check(false, (std::string(what) + " -- the pretty form did not parse: " +
                       e.summary()).c_str());
        return;
    }
    check_str(c.dump(), once.c_str(), "the pretty form is the same document");
}

} // namespace

DIL_TEST(Json, round_trip)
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

DIL_TEST(Json, response)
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
// Assigning a value its own child
//-----------------------------------------------------------------------------
//
// "v = v["data"]" -- walking down into a reply -- reads from a member that the
// assignment itself is replacing. Element-wise copying would destroy the
// source half way through (and moving would free it before stealing from it).

DIL_TEST(Json, assigning_a_value_its_own_child)
{
    Value v;
    check(json::parse("{\"a\":1,\"data\":{\"x\":[1,2,3],\"y\":\"why\",\"z\":{\"q\":true}},\"b\":2}", v),
          "parsed");
    v = v["data"];
    check_int((long long)v.size(), 3, "the child's members, by copy");
    check_int((long long)v["x"].size(), 3, "and its array");
    check_str(v["y"].str(), "why", "and its string");
    check(v["z"]["q"].to_bool(), "and its object");

    Value a;
    check(json::parse("[[\"one\",\"two\"],[3]]", a), "parsed an array");
    a = a[0];
    check_int((long long)a.size(), 2, "an array's element, by copy");
    check_str(a[1].str(), "two", "with its contents");

    Value m;
    check(json::parse("{\"k\":{\"p\":[10,20],\"s\":\"str\"},\"other\":[1]}", m), "parsed");
    m = std::move(m["k"]);
    check_int((long long)m.size(), 2, "the child's members, by move");
    check_int(m["p"][1].to_int(), 20, "and its array");
    check_str(m["s"].str(), "str", "and its string");

    Value n;
    check(json::parse("[[\"one\",\"two\"],[3]]", n), "parsed an array");
    n = std::move(n[0]);
    check_int((long long)n.size(), 2, "an array's element, by move");
    check_str(n[0].str(), "one", "with its contents");
}
