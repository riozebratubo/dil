// Dil::json streamed -- Parser, Reader, ElementStream.
//
// The central claim is agreement with json::parse(): for every document in the
// corpus below, split at every byte (and fed a byte at a time), the push parser
// must build the same value parse() builds, or fail with the same message at
// the same line, column and offset. The corpus is every good and bad case the
// v13 suite had, plus the ones only a streamed parse can get wrong -- a split
// inside a surrogate pair, inside a UTF-8 sequence, inside a comment opener.
//
//   .\tests\net-http\json-stream-test.ps1

#include "dil/json/dil_json.h"
#include "dil/json/dil_json_stream.h"

#include "dil/test/dil_test.h"

#include <string.h>

using namespace dil;
using json::Value;

namespace {

// Events in, a Value out -- independently of the library's own builder, so the
// agreement check is not checking the library against itself.
struct Collect : json::Handler
{
    std::vector<Value>       stack;
    std::vector<std::string> keys;
    std::vector<Value>       done;

    void add(Value v)
    {
        if (stack.empty())
        {
            done.push_back(std::move(v));
            return;
        }
        if (stack.back().is_array())
            stack.back().push_back(std::move(v));
        else
            stack.back().set(keys.back(), std::move(v));
    }
    bool begin_object() override
    {
        stack.push_back(json::object());
        keys.push_back(std::string());
        return true;
    }
    bool begin_array() override
    {
        stack.push_back(json::array());
        keys.push_back(std::string());
        return true;
    }
    bool end_object() override { return end(); }
    bool end_array() override { return end(); }
    bool end()
    {
        Value v = std::move(stack.back());
        stack.pop_back();
        keys.pop_back();
        add(std::move(v));
        return true;
    }
    bool key(const std::string& k) override
    {
        keys.back() = k;
        return true;
    }
    bool string(const std::string& s) override
    {
        add(Value(s));
        return true;
    }
    bool integer(int64_t i) override
    {
        add(Value((long long)i));
        return true;
    }
    bool number(double d) override
    {
        add(Value(d));
        return true;
    }
    bool boolean(bool b) override
    {
        add(Value(b));
        return true;
    }
    bool null() override
    {
        add(Value());
        return true;
    }
};

struct Case
{
    std::string text;
    bool        relaxed = false;   // comments + trailing commas
};

std::vector<Case> corpus()
{
    std::vector<Case> c;
    auto good = [&](const std::string& t) { c.push_back({ t, false }); };
    auto relaxed = [&](const std::string& t) { c.push_back({ t, true }); };

    // Good.
    good("{\"n\": null, \"b\": true, \"f\": false, \"i\": 42, \"d\": 1.5, \"s\": \"hi\","
         " \"a\": [1, 2, 3], \"o\": {\"k\": \"v\"}}");
    good("[]");
    good("{}");
    good("  [ [ [ ] ] , { } ]  ");
    good("0");
    good("-0");
    good("12345678901234567890");        // too big for int64: a double
    good("-9223372036854775808");
    good("9223372036854775807");
    good("[1e10, 1E-3, 2.5e+2, -0.0, 0.25]");
    good("\"\\\"\\\\\\/\\b\\f\\n\\r\\t\"");
    good("\"\\u00e9\\u4e2d\\ud83d\\ude00\"");
    good("\"caf\xc3\xa9 \xe4\xb8\xad \xf0\x9f\x98\x80\"");
    good("\xef\xbb\xbf{\"bom\": 1}");
    good("{\"a\": 1, \"a\": 2, \"b\": [true, null]}");
    good("true");
    good("null");
    good("[\"a\", \"b\"]\n");
    relaxed("[1, 2, 3,]");
    relaxed("{\"a\": 1, /* c */ \"b\": 2, // x\n}");
    relaxed("// lead\n[1 /**/, 2]");
    relaxed("[1]//trailing");
    relaxed("[1]/**/");

    // Bad -- json_unit_test's list, and more.
    for (const char* t : { "[01]", "[+1]", "[.5]", "[5.]", "[1e]", "[1e+]", "[NaN]", "[Infinity]", "[-]",
                           "[\"\xff\xfe\"]", "[\"\xc3\"]", "[\"\xc0\xaf\"]", "[\"\xed\xa0\x80\"]",
                           "[\"\\ud83d\"]", "[\"\\ude00\"]", "[\"\\ud83dx\"]", "[\"\\u00g0\"]",
                           "[\"\\x41\"]", "[\"a\nb\"]", "[\"unterminated]", "", "   ", "{} {}",
                           "{\"a\":1}x", "{", "[1,2", "{a:1}", "{\"a\" 1}", "{\"a\":1,}", "[1,]",
                           "[1,,2]", "[1 2]", "tru", "[// a comment\n1]", "{\n  \"a\": 1,\n  \"b\": x\n}",
                           "[1,]",
                           // only a streamed parse could get these wrong
                           "-", "1.", "1e", "1e-", "\"\\u12", "\"\\ud83d\\", "\"\\ud83d\\u",
                           "\"\\ud83d\\ud8", "\"\\ud83d\\u0041\"", "\"\\", "\"abc", "\"\xe4\xb8",
                           "\"\xe4\x41\"", "\xef", "\xef\xbb", "\xef\xbb\xbf", "\xef\x41",
                           "[1]]", "{\"a\"", "{\"a\":", "{\"a\":1", "[", "[1", "[1,", "nul", "nulL",
                           "tRue", "[1.5.2]", "[-a]", "[\x01]", "{\"a\":1 \"b\"}" })
        good(t);
    for (const char* t : { "[1] /* never closed", "[,]", "{,}", "[1] /", "/", "[/1]", "[1 / 2]",
                           "/* x */", "[1]/*", "[1]/**", "{\"a\":1,,}" })
        relaxed(t);
    return c;
}

json::Options options_for(const Case& k)
{
    json::Options o;
    if (k.relaxed)
    {
        o.comments        = true;
        o.trailing_commas = true;
    }
    return o;
}

// What parse() says, as one string: the value's dump or the error's summary
// and offset.
std::string whole(const Case& k)
{
    Value       v;
    json::Error e;
    if (json::parse(k.text, v, &e, options_for(k)))
        return "ok " + v.dump();
    return "error " + e.summary() + " @" + std::to_string(e.offset);
}

std::string streamed(const Case& k, const std::vector<size_t>& cuts)
{
    Collect      h;
    json::Parser p(h, options_for(k));
    size_t       at = 0;
    bool         ok = true;
    for (size_t cut : cuts)
    {
        if (ok)
            ok = p.feed(k.text.data() + at, cut - at);
        at = cut;
    }
    if (ok)
        ok = p.feed(k.text.data() + at, k.text.size() - at);
    if (ok)
        ok = p.finish();
    if (!ok)
        return "error " + p.error().summary() + " @" + std::to_string(p.error().offset);
    if (h.done.size() != 1)
        return "wrong number of values: " + std::to_string(h.done.size());
    return "ok " + h.done[0].dump();
}

std::string printable(const std::string& s)
{
    std::string out;
    for (unsigned char c : s)
    {
        if (c >= 0x20 && c < 0x7f)
            out += (char)c;
        else
        {
            char b[8];
            snprintf(b, sizeof b, "\\x%02x", c);
            out += b;
        }
    }
    return out;
}

} // namespace

//-----------------------------------------------------------------------------
// Agreement with json::parse()
//-----------------------------------------------------------------------------

DIL_TEST(JsonStream, every_split_agrees_with_parse)
{
    size_t checked = 0;
    for (const Case& k : corpus())
    {
        const std::string want = whole(k);

        // Whole, then every two-way split, then a byte at a time.
        std::vector<std::vector<size_t>> splits;
        splits.push_back({});
        for (size_t i = 1; i < k.text.size(); ++i)
            splits.push_back({ i });
        std::vector<size_t> bytes;
        for (size_t i = 1; i < k.text.size(); ++i)
            bytes.push_back(i);
        splits.push_back(bytes);

        for (const std::vector<size_t>& cuts : splits)
        {
            const std::string got = streamed(k, cuts);
            ++checked;
            if (got != want)
            {
                std::string where = cuts.empty() ? "whole" : cuts.size() == 1 ? "split at " + std::to_string(cuts[0])
                                                                               : "a byte at a time";
                EXPECT2(false, "'" + printable(k.text) + "' (" + where + "): got [" + got + "], parse() says [" +
                                   want + "]");
                break;
            }
        }
    }
    json::Options none;
    (void)none;
    EXPECT(checked > 500);
}

DIL_TEST(JsonStream, depth_limit_matches)
{
    std::string deep(200, '[');
    deep += std::string(200, ']');
    Case k{ deep, false };
    COMPARE(streamed(k, {}), whole(k));
    COMPARE(streamed(k, { 50, 100, 150 }), whole(k));
}

//-----------------------------------------------------------------------------
// Parser
//-----------------------------------------------------------------------------

DIL_TEST(JsonStream, handler_can_stop)
{
    struct StopAtSecond : json::Handler
    {
        int  ints = 0;
        bool integer(int64_t) override { return ++ints < 2; }
    } h;
    json::Parser p(h);
    const std::string t = "[1, 2, 3]";
    VERIFY(!p.feed(t));
    COMPARE(h.ints, 2);
    COMPARE(p.error().message, std::string("stopped"));
    VERIFY(!p.finish());
}

DIL_TEST(JsonStream, number_at_end_waits_for_finish)
{
    Collect      h;
    json::Parser p(h);
    VERIFY(p.feed("12"));
    VERIFY(p.feed("34"));
    COMPARE((int)h.done.size(), 0);   // "1234" might go on
    VERIFY(p.finish());
    COMPARE((int)h.done.size(), 1);
    COMPARE(h.done[0].to_int(), (int64_t)1234);
}

DIL_TEST(JsonStream, multiple_values)
{
    Collect      h;
    json::Parser p(h, json::Options(), true);
    VERIFY(p.feed("{\"a\":1}\n{\"a\":2}\n[3] 4 \"five\"\n"));
    VERIFY(p.finish());
    COMPARE((int)h.done.size(), 5);
    COMPARE(p.values(), (size_t)5);
    COMPARE(h.done[3].to_int(), (int64_t)4);

    Collect      empty;
    json::Parser q(empty, json::Options(), true);
    VERIFY(q.finish());   // no values is fine for a sequence
}

DIL_TEST(JsonStream, depth_and_offset)
{
    json::Handler h;
    json::Parser  p(h);
    VERIFY(p.feed("[{\"a\": ["));
    COMPARE(p.depth(), 3);
    COMPARE(p.offset(), (size_t)8);
}

//-----------------------------------------------------------------------------
// Reader
//-----------------------------------------------------------------------------

DIL_TEST(JsonStream, reader_tokens)
{
    json::Reader r("{\"a\": [1, 2.5, \"x\", true, null], \"b\": {}}");
    std::string  got;
    for (;;)
    {
        const json::Token& t = r.next();
        got += json::token_name(t.kind);
        if (t.kind == json::TokenKind::Key || t.kind == json::TokenKind::String)
            got += ":" + t.text;
        got += " ";
        if (t.kind == json::TokenKind::End || t.kind == json::TokenKind::Bad)
            break;
    }
    COMPARE(got, std::string("begin-object key:a begin-array int double string:x bool null end-array "
                             "key:b begin-object end-object end-object end "));
    COMPARE(r.next().kind, json::TokenKind::End);   // and End again
}

DIL_TEST(JsonStream, reader_needs_more)
{
    json::Reader r;
    r.append("[1, 2");
    COMPARE(r.next().kind, json::TokenKind::BeginArray);
    COMPARE(r.next().kind, json::TokenKind::Int);
    // "2" may go on: not a token yet.
    COMPARE(r.next().kind, json::TokenKind::NeedMore);
    r.append("3]");
    const json::Token& t = r.next();
    COMPARE(t.kind, json::TokenKind::Int);
    COMPARE(t.i, (int64_t)23);
    COMPARE(r.next().kind, json::TokenKind::EndArray);
    COMPARE(r.next().kind, json::TokenKind::NeedMore);   // not closed: more may come
    r.close();
    COMPARE(r.next().kind, json::TokenKind::End);
}

DIL_TEST(JsonStream, reader_skip)
{
    json::Reader r("{\"skip\": {\"x\": [1, {\"y\": 2}]}, \"keep\": 7}");
    COMPARE(r.next().kind, json::TokenKind::BeginObject);
    COMPARE(r.next().text, std::string("skip"));
    VERIFY(r.skip());   // after a key: the whole value
    const json::Token& k = r.next();
    COMPARE(k.kind, json::TokenKind::Key);
    COMPARE(k.text, std::string("keep"));
    COMPARE(r.next().i, (int64_t)7);
    COMPARE(r.depth(), 1);

    json::Reader s("[[1, [2, 3]], 4]");
    s.next();                       // [
    COMPARE(s.next().kind, json::TokenKind::BeginArray);
    VERIFY(s.skip());               // the inner array
    COMPARE(s.next().i, (int64_t)4);
}

DIL_TEST(JsonStream, reader_skip_across_appends)
{
    json::Reader r;
    r.append("{\"a\": [1, [2,");
    r.next();
    r.next();
    VERIFY(r.skip());
    COMPARE(r.next().kind, json::TokenKind::NeedMore);
    r.append(" 3]], \"b\": 1}");
    r.close();
    const json::Token& t = r.next();
    COMPARE(t.kind, json::TokenKind::Key);
    COMPARE(t.text, std::string("b"));
}

DIL_TEST(JsonStream, reader_read_value)
{
    json::Reader r;
    r.append("[{\"a\": [1, 2]}, \"s\", {\"b\"");
    COMPARE(r.next().kind, json::TokenKind::BeginArray);
    Value v;
    COMPARE(r.read_value(v), json::TokenKind::BeginObject);
    COMPARE(v.dump(), std::string("{\"a\":[1,2]}"));
    COMPARE(r.read_value(v), json::TokenKind::String);
    COMPARE(v.str(), std::string("s"));
    COMPARE(r.read_value(v), json::TokenKind::NeedMore);
    r.append(": true}]");
    r.close();
    COMPARE(r.read_value(v), json::TokenKind::BeginObject);
    COMPARE(v.dump(), std::string("{\"b\":true}"));
    COMPARE(r.read_value(v), json::TokenKind::EndArray);
    COMPARE(r.read_value(v), json::TokenKind::End);
}

DIL_TEST(JsonStream, reader_bad)
{
    json::Reader r("[1, x]");
    r.next();
    r.next();
    COMPARE(r.next().kind, json::TokenKind::Bad);
    COMPARE(r.next().kind, json::TokenKind::Bad);
    COMPARE(r.error().offset, (size_t)4);
    VERIFY(!r.skip());
}

//-----------------------------------------------------------------------------
// ElementStream
//-----------------------------------------------------------------------------

DIL_TEST(JsonStream, elements_at_pointer)
{
    std::vector<std::string> got;
    json::ElementStream      s("/data/items", [&](Value&& v) {
        got.push_back(v.dump());
        return true;
    });
    const std::string text = "{\"meta\": {\"items\": [0]}, \"data\": {\"n\": 3, \"items\": "
                             "[{\"id\": 1}, [2, 2], \"three\", 4, null]}, \"after\": [9]}";
    // A byte at a time: elements come out as they complete.
    for (char c : text)
        VERIFY(s.feed(&c, 1));
    VERIFY(s.finish());
    VERIFY(s.found());
    COMPARE(s.elements(), (size_t)5);
    COMPARE(got.size(), (size_t)5);
    COMPARE(got[0], std::string("{\"id\":1}"));
    COMPARE(got[1], std::string("[2,2]"));
    COMPARE(got[2], std::string("\"three\""));
    COMPARE(got[4], std::string("null"));
}

DIL_TEST(JsonStream, elements_root_and_index)
{
    std::vector<int64_t> got;
    json::ElementStream  root("", [&](Value&& v) {
        got.push_back(v.to_int());
        return true;
    });
    VERIFY(root.feed("[1, 2, 3]"));
    VERIFY(root.finish());
    COMPARE(got.size(), (size_t)3);

    got.clear();
    json::ElementStream nth("/1/rows", [&](Value&& v) {
        got.push_back(v.to_int());
        return true;
    });
    VERIFY(nth.feed("[{\"rows\": [7]}, {\"rows\": [8, 9]}]"));
    VERIFY(nth.finish());
    COMPARE(got.size(), (size_t)2);
    COMPARE(got[0], (int64_t)8);

    // Escapes in a pointer: "a/b" and "m~n".
    got.clear();
    json::ElementStream esc("/a~1b/m~0n", [&](Value&& v) {
        got.push_back(v.to_int());
        return true;
    });
    VERIFY(esc.feed("{\"a/b\": {\"m~n\": [5]}}"));
    VERIFY(esc.finish());
    COMPARE(got.size(), (size_t)1);
}

DIL_TEST(JsonStream, elements_not_found)
{
    int                 n = 0;
    json::ElementStream s("/items", [&](Value&&) {
        ++n;
        return true;
    });
    VERIFY(s.feed("{\"items\": {\"not\": \"an array\"}}"));
    VERIFY(s.finish());
    VERIFY(!s.found());
    COMPARE(n, 0);
}

DIL_TEST(JsonStream, elements_stop_and_bad)
{
    int                 n = 0;
    json::ElementStream s("", [&](Value&&) { return ++n < 2; });
    VERIFY(!s.feed("[1, 2, 3]"));
    COMPARE(n, 2);
    COMPARE(s.error().message, std::string("stopped"));

    json::ElementStream bad("", [&](Value&&) { return true; });
    VERIFY(!bad.feed("[1, 2 3]"));
    COMPARE(bad.error().message, std::string("expected ',' or ']'"));
}

DIL_TEST(JsonStream, ndjson)
{
    std::vector<std::string> got;
    json::ElementStream      s = json::ElementStream::ndjson([&](Value&& v) {
        got.push_back(v.dump());
        return true;
    });
    const std::string text = "{\"a\":1}\n{\"a\":2}\r\n\n[3]\n7\n";
    for (size_t i = 0; i < text.size(); i += 3)
        VERIFY(s.feed(text.data() + i, std::min<size_t>(3, text.size() - i)));
    VERIFY(s.finish());
    COMPARE(got.size(), (size_t)4);
    COMPARE(got[3], std::string("7"));
}

DIL_TEST(JsonStream, big_list_one_element_at_a_time)
{
    // Fifty thousand rows, fed in 1000-byte pieces: each arrives whole.
    std::string text = "{\"rows\": [";
    for (int i = 0; i < 50000; ++i)
    {
        if (i)
            text += ",";
        text += "{\"id\": " + std::to_string(i) + ", \"name\": \"row " + std::to_string(i) + "\"}";
    }
    text += "]}";

    int64_t             sum = 0;
    size_t              n   = 0;
    json::ElementStream s("/rows", [&](Value&& v) {
        sum += v["id"].to_int();
        ++n;
        return v["name"].str() == "row " + std::to_string(v["id"].to_int());
    });
    for (size_t i = 0; i < text.size(); i += 1000)
        VERIFY(s.feed(text.data() + i, std::min<size_t>(1000, text.size() - i)));
    VERIFY(s.finish());
    COMPARE(n, (size_t)50000);
    COMPARE(sum, (int64_t)50000 * 49999 / 2);
}
