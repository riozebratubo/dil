// dil::json::write and read (dil/json/dil_json_struct.h): a .dil struct, and
// one of the app's own C++, to JSON and back by their fields' names.
#include "json_struct_probe.dil.h"

#include "dil/json/dil_json_struct.h"
#include "dil/test/dil_test.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace json = dil::json;

// A struct of the app's own, with the one function that lets it take part.
namespace app {
enum class Mode { Off, On };                       // no names: written as its number
struct Server
{
    std::string                host;
    int                        port = 0;
    uint64_t                   seen = 0;
    float                      load = 0.0f;
    Mode                       mode = Mode::Off;
    std::map<std::string, int> limits;
};
template <class V>
void dil_visit_fields(Server& s, V&& v)
{
    v("host", s.host);
    v("port", s.port);
    v("seen", s.seen);
    v("load", s.load);
    v("mode", s.mode);
    v("limits", s.limits);
}
} // namespace app

namespace {

ui::Contact ada()
{
    ui::Contact c;
    c.name    = "Ada \"the first\"";
    c.age     = 36;
    c.score   = 9.5;
    c.starred = true;
    c.kind    = ui::Kind::Work;
    c.tint    = dil::Color::rgba(0x11, 0x22, 0x33, 0xFF);
    c.tags    = { "math", "engines" };
    ui::Phone home;
    home.label  = "home";
    home.number = "555-0100";
    ui::Phone work;
    work.label  = "work";
    work.number = "555-0199";
    c.phones = { home, work };
    c.main   = work;
    c.flags  = { true, false, true };
    c.kinds  = { ui::Kind::Friend, ui::Kind::Other };
    return c;
}

} // namespace

DIL_TEST(JsonStruct, written_by_field_name_in_order)
{
    ui::Phone p;
    p.label  = "home";
    p.number = "555";
    COMPARE(json::write(p).dump(), std::string("{\"label\":\"home\",\"number\":\"555\"}"));

    const json::Value j = json::write(ada());
    COMPARE(j["name"].str(), std::string("Ada \"the first\""));
    VERIFY(j["age"].is_int());
    COMPARE(j["age"].to_int(), int64_t(36));
    VERIFY(j["score"].is_double());
    COMPARE(j["score"].to_double(), 9.5);
    VERIFY(j["starred"].is_bool() && j["starred"].to_bool());
    COMPARE(j["kind"].str(), std::string("Work"));                  // an enum: its name
    COMPARE(j["tint"].str(), std::string("#ff112233"));             // a colour: alpha first
    COMPARE(j["tags"].dump(), std::string("[\"math\",\"engines\"]"));
    COMPARE(j["phones"].size(), size_t(2));
    COMPARE(j["phones"][1]["number"].str(), std::string("555-0199"));
    COMPARE(j["main"]["label"].str(), std::string("work"));
    COMPARE(j["flags"].dump(), std::string("[true,false,true]"));
    COMPARE(j["kinds"].dump(), std::string("[\"Friend\",\"Other\"]"));
    COMPARE(j.members()[0].first, std::string("name"));             // the struct's order
    COMPARE(j.members().size(), size_t(11));
}

DIL_TEST(JsonStruct, there_and_back)
{
    const ui::Contact was  = ada();
    const std::string text = json::write(was).dump();
    json::Value       j;
    VERIFY(json::parse(text, j));
    ui::Contact back;
    VERIFY(json::read(j, back));
    VERIFY(back == was);

    // A list of structs is an array, and reads back as one.
    const std::vector<ui::Contact> all = { was, ui::Contact() };
    json::Value                    arr;
    VERIFY(json::parse(json::write(all).dump(2), arr));
    VERIFY(arr.is_array());
    std::vector<ui::Contact> again = { ui::Contact(), ui::Contact(), ui::Contact() };
    VERIFY(json::read(arr, again));                                 // replaced, not added to
    VERIFY(again == all);
}

DIL_TEST(JsonStruct, what_is_missing_keeps_what_it_had)
{
    json::Value j;
    VERIFY(json::parse("{\"age\": 40, \"tags\": [\"new\"], \"unknown\": 1, \"score\": null}", j));
    ui::Contact c = ada();
    VERIFY(json::read(j, c));
    COMPARE(c.age, 40);
    COMPARE(c.name, std::string("Ada \"the first\""));              // not in the JSON: as it was
    COMPARE(c.score, 9.5);                                          // null: as it was
    COMPARE(c.tags.size(), size_t(1));                              // a list is replaced
    COMPARE(c.phones.size(), size_t(2));

    ui::Contact fresh;                                              // into a fresh one: the defaults
    VERIFY(json::read(j, fresh));
    COMPARE(fresh.age, 40);
    VERIFY(fresh.name.empty());
}

DIL_TEST(JsonStruct, what_is_wrong_is_said_and_the_rest_still_read)
{
    json::Value j;
    VERIFY(json::parse("{\"name\": 7, \"age\": \"old\", \"kind\": \"Enemy\", \"starred\": 1, \"score\": 3,"
                       " \"tint\": \"nonsense!\", \"phones\": [{\"label\": \"a\"}, 5], \"main\": []}",
                       j));
    ui::Contact c = ada();
    VERIFY(!json::read(j, c));
    COMPARE(c.name, std::string("Ada \"the first\""));              // a number is no string
    COMPARE(c.age, 36);                                             // nor a string a number
    VERIFY(c.kind == ui::Kind::Work);                               // no such name
    VERIFY(c.starred);                                              // 1 for true is a thing that happens
    COMPARE(c.score, 3.0);                                          // a whole number is a real
    COMPARE(c.phones.size(), size_t(2));
    COMPARE(c.phones[0].label, std::string("a"));
    VERIFY(c.phones[1].label.empty());                              // the 5: an empty one in its place
    COMPARE(c.main.label, std::string("work"));                     // an array is no object

    ui::Contact d;
    VERIFY(!json::read(json::Value("text"), d));                    // not an object at all
    std::vector<ui::Phone> list = { ui::Phone() };
    VERIFY(!json::read(j, list));                                   // not an array
    COMPARE(list.size(), size_t(1));
}

DIL_TEST(JsonStruct, an_enum_by_name_or_number)
{
    ui::Kind    k = ui::Kind::Friend;
    VERIFY(json::read(json::Value("Other"), k));
    VERIFY(k == ui::Kind::Other);
    VERIFY(json::read(json::Value(1), k));
    VERIFY(k == ui::Kind::Work);
    VERIFY(!json::read(json::Value(1.5), k));
    VERIFY(!json::read(json::Value(true), k));
}

DIL_TEST(JsonStruct, a_struct_of_the_apps_own)
{
    app::Server s;
    s.host   = "example.org";
    s.port   = 8443;
    s.seen   = 18446744073709551615ull;
    s.load   = 0.25f;
    s.mode   = app::Mode::On;
    s.limits = { { "burst", 5 }, { "rate", 60 } };
    const json::Value j = json::write(s);
    COMPARE(j["port"].to_int(), int64_t(8443));
    COMPARE(j["mode"].to_int(), int64_t(1));                        // an enum without names: its number
    COMPARE(j["load"].to_double(), 0.25);
    COMPARE(j["limits"].dump(), std::string("{\"burst\":5,\"rate\":60}"));
    VERIFY(j["seen"].is_double());                                  // past int64: as the parser reads one

    json::Value parsed;
    VERIFY(json::parse("{\"host\":\"h\",\"port\":1,\"mode\":1,\"load\":2,\"limits\":{\"a\":1,\"b\":\"x\"}}", parsed));
    app::Server back;
    VERIFY(!json::read(parsed, back));                              // limits.b is no number
    COMPARE(back.host, std::string("h"));
    VERIFY(back.mode == app::Mode::On);
    COMPARE(back.load, 2.0f);
    COMPARE(back.limits.size(), size_t(2));
    COMPARE(back.limits["a"], 1);
    COMPARE(back.limits["b"], 0);
}

DIL_TEST(JsonStruct, a_property_of_a_screen)
{
    // What a screen holds is the same struct: read into a copy, given back whole.
    json::Value j;
    VERIFY(json::parse("{\"name\":\"Grace\",\"age\":85}", j));
    ui::Contact c;
    VERIFY(json::read(j, c));
    COMPARE(c.name, std::string("Grace"));
    COMPARE(json::write(c)["age"].to_int(), int64_t(85));
}
