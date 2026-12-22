// The registry, trees built from C++ by name, and Host --
// dyn_screen.dil driven headless through dil::test::Screen<T>.
//
//   .\tests\runtime-dyn\dyn-test.ps1

#include "dyn_screen.dil.h"
#include "theme.dil.h"

#include "dil/dyn/dil_dyn.h"
#include "dil/dyn/dil_host.h"
#include "dil/runtime/dil_builtins.h"
#include "dil/support/dil_desktop.h"
#include "dil/runtime/dil_log.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <new>
#include <string>

using dil::test::Screen;
namespace dyn = dil::dyn;

namespace {

// The test's first tree: the twin of dyn_screen.dil's `twin` Column.
std::unique_ptr<dyn::Tree> first_tree()
{
    auto t = std::make_unique<dyn::Tree>();
    std::string err;
    const int col = t->add("Column", -1, &err);
    const int box = t->add("Rectangle", col, &err);
    t->set(box, "width", dyn::Value::real(200));
    t->set(box, "height", dyn::Value::real(50));
    t->set(box, "color", dyn::Value::color_of(dil::Color::rgba(0x33, 0x66, 0xff, 0xff)));
    t->set(box, "radius", dyn::Value::real(8));
    const int txt = t->add("Text", col, &err);
    t->set(txt, "text", dyn::Value::string("hello"));
    t->set(txt, "font.pixelSize", dyn::Value::real(20));
    return t;
}

dil::Host& host_of(Screen<ui::DynScreen>& s) { return *s.find("#host").as<dil::Host>(); }
dil::Item& item_of(Screen<ui::DynScreen>& s, const char* id) { return *s.find(id).item(); }

} // namespace

DIL_TEST(Dyn, the_registry_names_primitives_and_their_properties)
{
    const dyn::KindDef* rect = dyn::find_kind("Rectangle");
    VERIFY(rect != nullptr);
    VERIFY(rect->container);
    VERIFY(dyn::find_prop(*rect, "color") != nullptr);
    VERIFY(dyn::find_prop(*rect, "width") != nullptr);       // Item's, through the common base
    VERIFY(dyn::find_prop(*rect, "visible") != nullptr);
    VERIFY(dyn::find_prop(*rect, "colour") == nullptr);
    const dyn::KindDef* text = dyn::find_kind("Text");
    VERIFY(text && !text->container);
    const dyn::PropDef* wrap = dyn::find_prop(*text, "wrapMode");
    VERIFY(wrap && wrap->type == dyn::VType::Enum && wrap->enum_count > 1);
    VERIFY(dyn::find_kind("Button") != nullptr);             // opted in with --dyn Button
    VERIFY(dyn::find_kind("Slider") == nullptr);             // not opted in

    dyn::Tree t;
    std::string err;
    VERIFY(t.add("Nonsense", -1, &err) < 0);
    VERIFY2(err.find("Nonsense") != std::string::npos, err);
    const int r = t.add("Text", -1, &err);
    VERIFY(t.add("Text", r, &err) < 0);                      // a Text holds nothing
    VERIFY(!t.set(r, "text", dyn::Value::real(3), &err));     // wrong type
    VERIFY(!t.set(r, "wrapMode", dyn::Value::enumerated("Sideways"), &err));
    VERIFY(t.set(r, "wrapMode", dyn::Value::enumerated("WordWrap"), &err));
}

// An int property's number past an int (review 2026-11-04b): a document's
// 3000000000 was narrowed from int64 and wrapped negative, and a real handed
// to Tree::set reached the generated setter's (int)v_.num, undefined past an
// int. Both arrive held to the int's range now.
DIL_TEST(Dyn, an_int_property_holds_numbers_past_an_int)
{
    const dyn::KindDef* text = dyn::find_kind("Text");
    VERIFY(text != nullptr);
    const dyn::PropDef* col = dyn::find_prop(*text, "Layout.column");
    VERIFY(col && col->type == dyn::VType::Int);
    dil::json::Value doc;
    VERIFY(dil::json::parse("[3000000000, -3000000000, 1e300]", doc));
    dyn::Value  v;
    std::string err;
    VERIFY(dyn::convert(doc[0], *col, v, err));
    COMPARE(v.num, (double)INT_MAX);
    VERIFY(dyn::convert(doc[1], *col, v, err));
    COMPARE(v.num, (double)INT_MIN);
    VERIFY(dyn::convert(doc[2], *col, v, err));
    COMPARE(v.num, (double)INT_MAX);

    dyn::Tree t;
    const int r = t.add("Text", -1, &err);
    VERIFY(t.set(r, "Layout.column", dyn::Value::real(1e300), &err));
    t.apply_all(1.0f);   // written at a scale, as attaching does
    dil::Item* it = t.item(r);
    VERIFY(it && it->layout);
    COMPARE(it->layout->column, INT_MAX);
}

DIL_TEST(Dyn, a_built_tree_measures_as_its_compiled_twin)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    VERIFY2(s.find("#host").as<dil::Host>() != nullptr, "no #host");
    VERIFY2(s.find("#below").item() != nullptr, "no #below");
    VERIFY2(s.find("#twin").item() != nullptr, "no #twin");
    const float below_before = item_of(s, "#below").frame.y;

    host_of(s).set_content(first_tree());
    s.frames(1);   // the screen around the Host re-lays out in the same frame
    const dil::Rect twin = item_of(s, "#twin").frame;
    const dil::Rect host = host_of(s).frame;
    COMPARE((int)std::lround(host.h), (int)std::lround(twin.h));
    VERIFY2(twin.h > 50.0f * dil::test::ScreenOptions{}.scale, std::to_string(twin.h));
    COMPARE((int)std::lround(item_of(s, "#below").frame.y - below_before), (int)std::lround(twin.h));

    // The box inside is where and as big as the twin's.
    dil::Item* box = host_of(s).content()->item(1);
    COMPARE((int)std::lround(box->frame.w), (int)std::lround(item_of(s, "#twinBox").frame.w));
    COMPARE((int)std::lround(box->frame.h), (int)std::lround(item_of(s, "#twinBox").frame.h));
    COMPARE((int)std::lround(box->frame.y - host.y), (int)std::lround(item_of(s, "#twinBox").frame.y - twin.y));
}

DIL_TEST(Dyn, content_swaps_and_the_screen_follows)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    host_of(s).set_content(first_tree());
    s.frames(1);
    const float with_first = item_of(s, "#below").frame.y;

    auto t = std::make_unique<dyn::Tree>();
    const int r = t->add("Rectangle");
    t->set(r, "width", dyn::Value::real(100));
    t->set(r, "height", dyn::Value::real(300));
    const uint32_t rev = host_of(s).revision();
    host_of(s).set_content(std::move(t));
    VERIFY(host_of(s).revision() != rev);
    s.frames(1);
    const float scale = dil::test::ScreenOptions{}.scale;
    COMPARE((int)std::lround(item_of(s, "#below").frame.y - item_of(s, "#above").frame.bottom()), (int)std::lround(300 * scale));
    VERIFY(item_of(s, "#below").frame.y != with_first);

    // A property set after it is shown takes effect, and lays out again.
    host_of(s).content()->set(0, "height", dyn::Value::real(120));
    s.frames(1);
    COMPARE((int)std::lround(item_of(s, "#below").frame.y - item_of(s, "#above").frame.bottom()), (int)std::lround(120 * scale));

    host_of(s).set_content(nullptr);
    s.frames(2);
    COMPARE((int)std::lround(item_of(s, "#below").frame.y), (int)std::lround(item_of(s, "#above").frame.bottom()));
}

DIL_TEST(Dyn, a_component_takes_properties_and_runs_a_named_action)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    std::string got;
    dyn::set_action("confirm", [&](const std::string& id) { got = "confirm:" + id; });

    auto t = std::make_unique<dyn::Tree>();
    std::string err;
    const int col = t->add("Column");
    const int ok  = t->add("Button", col, &err);
    VERIFY2(ok >= 0, err);
    t->set_id(ok, "okButton");
    VERIFY2(t->set(ok, "text", dyn::Value::string("Confirm it"), &err), err);
    VERIFY2(t->on(ok, "clicked", "confirm", &err), err);
    VERIFY(!t->on(ok, "exploded", "confirm", &err));
    host_of(s).set_content(std::move(t));
    s.frames(3);

    s.tap("text:'Confirm it'");
    s.frames(3);
    COMPARE(got, std::string("confirm:okButton"));

    // Replaced: the old button is gone from the screen and the list.
    host_of(s).set_content(nullptr);
    s.frames(3);
    VERIFY(!s.find("text:'Confirm it'").valid());
    dyn::set_action("confirm", nullptr);
}

// Review 2026-11-09: detach() destroys a tree's components, and a tree put away
// lives on (Host::gone_, Repeat::gone): the store and the lists it still listens
// to reached into them.
DIL_TEST(Dyn, a_tree_put_away_leaves_its_destroyed_components_alone)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::store().list("away_rows").clear();
    dyn::store().set("away_label", dil::json::Value("one"));

    dil::json::Value doc;
    VERIFY(dil::json::parse(R"({ "type": "Column", "children": [
        { "type": "Button", "text": "@away_label" },
        { "repeat": "@away_rows", "template": { "type": "Text", "text": "@.t" } },
        { "type": "Button", "text": "after" } ] })", doc));
    dyn::BuildReport rep;
    auto t = dyn::build(doc, rep);
    VERIFY2(rep.ok(), rep.summary());
    dil::Host& host = host_of(s);
    t->attach(host, host.owner, 1.0f);
    s.frames(3);
    VERIFY(s.find("text:'one'").valid());

    // The frames after detach() reap the Buttons; `t` is still here.
    t->detach();
    s.frames(3);

    dyn::store().set("away_label", dil::json::Value("two"));
    dil::json::Value row;
    row.set("t", "x");
    dyn::store().list("away_rows").append(row);
    s.frames(2);
    VERIFY(!s.find("text:'two'").valid());
    t.reset();
    dyn::store().list("away_rows").clear();
}

DIL_TEST(Dyn, a_placeholder_stands_where_a_node_could_not_be_made)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    auto t = std::make_unique<dyn::Tree>();
    const int col = t->add("Column");
    t->add_placeholder("Gizmo", col);
    host_of(s).set_content(std::move(t));
    s.frames(2);
    VERIFY(s.find("text:'[Gizmo]'").valid());
}

//-----------------------------------------------------------------------------
// Stages 3-4: documents, the store, repeats
//-----------------------------------------------------------------------------

namespace {

const char* kDoc = R"({
  "type": "Column", "id": "main",
  "children": [
    { "type": "Rectangle", "id": "box", "width": 200, "height": 50, "color": "#3366ff", "radius": 8 },
    { "type": "Text", "id": "label", "text": "hello", "font": { "pixelSize": 20 } }
  ]
})";

} // namespace

DIL_TEST(DynDoc, a_document_builds_the_twin)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(kDoc), rep);
    VERIFY2(t && rep.ok(), rep.summary());
    COMPARE(rep.nodes, 3);
    VERIFY(t->find("label") == 2);
    host_of(s).set_content(std::move(t));
    s.frames(1);
    COMPARE((int)std::lround(host_of(s).frame.h), (int)std::lround(item_of(s, "#twin").frame.h));
    dil::Item* box = host_of(s).content()->item(1);
    COMPARE((int)std::lround(box->frame.w), (int)std::lround(item_of(s, "#twinBox").frame.w));
}

DIL_TEST(DynDoc, errors_name_their_path_and_the_rest_still_builds)
{
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Column", "children": [
        { "type": "Rectangle", "color": "#zz", "width": "50% - 8", "height": "12px" },
        { "type": "Gizmo" },
        { "type": "Text", "wrapMode": "Sideways", "colour": "red" },
        { "type": "Text", "children": [ { "type": "Text" } ] },
        { "repeat": "rows", "template": { "type": "Text" } },
        { "type": "Button", "onClicked": 3 } ] })"), rep);
    VERIFY(t != nullptr);
    std::string all;
    for (const std::string& e : rep.errors)
        all += e + "\n";
    VERIFY2(all.find("children[0].color:") != std::string::npos, all);
    VERIFY2(all.find("children[1].type:") != std::string::npos, all);
    VERIFY2(all.find("children[2].wrapMode:") != std::string::npos, all);
    VERIFY2(all.find("children[2].colour:") != std::string::npos, all);
    VERIFY2(all.find("children[3].children:") != std::string::npos, all);
    VERIFY2(all.find("children[4].repeat:") != std::string::npos, all);
    VERIFY2(all.find("children[5].onClicked:") != std::string::npos, all);
    COMPARE((int)rep.errors.size(), 7);
    VERIFY(t->size() >= 6);   // the Gizmo's placeholder among them

    dyn::BuildReport bad;
    VERIFY(dyn::build(std::string("{ \"type\": "), bad) == nullptr);
    VERIFY2(bad.errors.size() == 1 && bad.errors[0].find("line") != std::string::npos, bad.summary());
    dyn::BuildReport arr;
    VERIFY(dyn::build(std::string("[1, 2]"), arr) == nullptr);
}

DIL_TEST(DynDoc, limits_hold_an_untrusted_document)
{
    dyn::BuildLimits lim;
    lim.max_depth = 8;
    lim.max_nodes = 50;
    std::string deep = "{\"type\":\"Text\"}";
    for (int i = 0; i < 20; ++i)
        deep = "{\"type\":\"Column\",\"children\":[" + deep + "]}";
    dyn::BuildReport r1;
    auto t1 = dyn::build(deep, r1, nullptr, lim);
    VERIFY(t1 != nullptr);
    COMPARE(t1->size(), 8);
    VERIFY2(r1.summary().find("deeper than 8") != std::string::npos, r1.summary());

    std::string wide = "{\"type\":\"Column\",\"children\":[";
    for (int i = 0; i < 200; ++i)
        wide += std::string(i ? "," : "") + "{\"type\":\"Text\"}";
    wide += "]}";
    dyn::BuildReport r2;
    auto t2 = dyn::build(wide, r2, nullptr, lim);
    VERIFY(t2 != nullptr);
    COMPARE(t2->size(), 50);
    COMPARE((int)r2.errors.size(), 1);

    lim.max_bytes = 16;
    dyn::BuildReport r3;
    VERIFY(dyn::build(wide, r3, nullptr, lim) == nullptr);
}

DIL_TEST(DynStore, one_key_dirties_only_what_reads_it)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    st.set("count", 3);
    st.set("accent", "#ff0000");
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Column", "children": [
        { "type": "Text", "id": "a", "text": "{@count} items of {@total}" },
        { "type": "Text", "id": "b", "text": "@title" },
        { "type": "Rectangle", "id": "c", "width": 10, "height": "@h", "color": "@accent" },
        { "type": "Text", "id": "d", "text": "@@literal" } ] })"), rep, &st);
    VERIFY2(t && rep.ok(), rep.summary());
    dyn::Tree& tree = *t;
    host_of(s).set_content(std::move(t));
    s.frames(1);
    auto text_of = [&](const char* id) { return static_cast<dil::Text*>(tree.item(tree.find(id)))->text; };
    COMPARE(text_of("a"), std::string("3 items of "));
    COMPARE(text_of("d"), std::string("@literal"));
    COMPARE(st.subscriptions(), 5);   // count, total, title, h, accent

    const int before = st.notified();
    st.set("count", 7);
    COMPARE(st.notified() - before, 1);
    COMPARE(text_of("a"), std::string("7 items of "));
    st.set("title", "Hi");
    COMPARE(text_of("b"), std::string("Hi"));
    st.set("unread", 1);
    COMPARE(st.notified() - before, 2);

    st.set("h", 40);
    s.frames(1);
    const float scale = dil::test::ScreenOptions{}.scale;
    COMPARE((int)std::lround(tree.item(tree.find("c"))->frame.h), (int)std::lround(40 * scale));

    host_of(s).set_content(nullptr);
    s.frames(2);
    COMPARE(st.subscriptions(), 0);
}

DIL_TEST(DynStore, a_repeat_follows_its_list)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    dil::VecModel<dil::json::Value>& rows = st.list("rows");
    for (int i = 0; i < 3; ++i)
    {
        dil::json::Value r = dil::json::object();
        r["title"] = "row " + std::to_string(i);
        rows.append(r);
    }
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Column", "children": [
        { "type": "Text", "id": "head", "text": "head" },
        { "repeat": "@rows", "template": { "type": "Text", "text": "@.title", "height": 20 } },
        { "type": "Text", "id": "foot", "text": "foot" } ] })"), rep, &st);
    VERIFY2(t && rep.ok(), rep.summary());
    dyn::Tree& tree = *t;
    host_of(s).set_content(std::move(t));
    s.frames(1);
    COMPARE(tree.copies(0), 3);
    VERIFY(s.find("text:'row 1'").valid());
    const float scale = dil::test::ScreenOptions{}.scale;
    auto foot_y = [&] { return tree.item(tree.find("foot"))->frame.y - tree.item(tree.find("head"))->frame.bottom(); };
    COMPARE((int)std::lround(foot_y()), (int)std::lround(60 * scale));

    dil::json::Value r = dil::json::object();
    r["title"] = "inserted";
    rows.insert(1, r);
    s.frames(1);
    COMPARE(tree.copies(0), 4);
    COMPARE(static_cast<dil::Text*>(tree.copy(0, 1)->item(0))->text, std::string("inserted"));
    COMPARE((int)std::lround(foot_y()), (int)std::lround(80 * scale));
    // In the document's order: head, the rows, foot.
    const std::vector<dil::Item*>* kids = tree.item(0)->child_list();
    COMPARE((int)kids->size(), 6);
    VERIFY((*kids)[0] == tree.item(tree.find("head")));
    VERIFY((*kids)[2] == tree.copy(0, 1)->item(0));
    VERIFY((*kids)[5] == tree.item(tree.find("foot")));

    r["title"] = "changed";
    rows.set(0, r);
    COMPARE(static_cast<dil::Text*>(tree.copy(0, 0)->item(0))->text, std::string("changed"));
    rows.remove(0, 2);
    s.frames(1);
    COMPARE(tree.copies(0), 2);
    COMPARE((int)std::lround(foot_y()), (int)std::lround(40 * scale));
    VERIFY(!s.find("text:'inserted'").valid());
    host_of(s).set_content(nullptr);
    s.frames(2);
}

DIL_TEST(DynStore, a_thousand_rows)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    dil::VecModel<dil::json::Value>& rows = st.list("rows");
    for (int i = 0; i < 1000; ++i)
    {
        dil::json::Value r = dil::json::object();
        r["n"] = i;
        rows.append(r);
    }
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Column", "children": [
        { "repeat": "@rows", "template": { "type": "Row", "children": [
            { "type": "Text", "text": "#{@.n}" }, { "type": "Text", "text": "{@unit}" } ] } } ] })"), rep, &st);
    VERIFY2(t && rep.ok(), rep.summary());
    dyn::Tree& tree = *t;
    const auto t0 = std::chrono::steady_clock::now();
    host_of(s).set_content(std::move(t));
    s.frames(1);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    COMPARE(tree.copies(0), 1000);
    COMPARE(static_cast<dil::Text*>(tree.copy(0, 999)->item(1))->text, std::string("#999"));
    printf("  1000 rows (3000 nodes): shown and laid out in %.1f ms\n", ms);
    // Every row reads `unit`: one set reaches them all.
    const int before = st.notified();
    st.set("unit", "kg");
    COMPARE(st.notified() - before, 1000);
    COMPARE(static_cast<dil::Text*>(tree.copy(0, 500)->item(2))->text, std::string("kg"));
    host_of(s).set_content(nullptr);
    s.frames(2);
}

//-----------------------------------------------------------------------------
// Stage 5: hardening -- the builder fuzzed, and build time per node
//-----------------------------------------------------------------------------

// Every allocation counted: what a build costs in memory, per node.
static size_t g_alloc_bytes = 0;
void* operator new(size_t n)
{
    g_alloc_bytes += n;
    if (void* p = malloc(n ? n : 1))
        return p;
    throw std::bad_alloc();
}
void operator delete(void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }

namespace {

// xorshift: the same run every time for a seed.
struct Rng
{
    uint64_t s;
    uint32_t next()
    {
        s ^= s << 13;
        s ^= s >> 7;
        s ^= s << 17;
        return (uint32_t)(s >> 11);
    }
    int  below(int n) { return n > 0 ? (int)(next() % (uint32_t)n) : 0; }
    bool one_in(int n) { return below(n) == 0; }
};

const char* const kTypes[] = { "Item", "Rectangle", "Text", "Image", "Row", "Column", "Flow", "Grid",
                               "RowLayout", "ColumnLayout", "GridLayout", "StackLayout", "Button", "Gizmo",
                               "", "text", "Host" };
const char* const kProps[] = { "width", "height", "x", "y", "color", "text", "radius", "spacing", "visible",
                               "opacity", "wrapMode", "font", "font.pixelSize", "Layout.fillWidth", "anchors",
                               "border.width", "source", "clip", "elide", "horizontalAlignment", "colour", "type",
                               "id", "onClicked", "onPressed", "children", "repeat", "template", "z", "padding" };
const char* const kStrings[] = { "", "fill", "content", "100% - 16", "50%", "%", "100% -", "12px", "12dp", "-3",
                                 "1e309", "#3366ff", "#zz", "red", "WordWrap", "Text.WordWrap", "@count", "@.title",
                                 "@", "@.", "{@", "{@count", "{@}", "{@count} of {@total}", "@@x", "save",
                                 "\xff\xfe", "nan", "inf", "assets:/a.png" };

std::string random_value(Rng& r, int depth);

std::string random_node(Rng& r, int depth)
{
    if (depth > 12 || r.one_in(30))
        return r.one_in(2) ? "null" : random_value(r, depth + 1);
    std::string s = "{";
    bool first = true;
    auto key = [&](const std::string& k) {
        s += (first ? "\"" : ",\"") + k + "\":";
        first = false;
    };
    if (!r.one_in(15))
    {
        key("type");
        s += "\"" + std::string(kTypes[r.below(sizeof(kTypes) / sizeof(kTypes[0]))]) + "\"";
    }
    const int props = r.below(6);
    for (int i = 0; i < props; ++i)
    {
        key(kProps[r.below(sizeof(kProps) / sizeof(kProps[0]))]);
        s += random_value(r, depth + 1);
    }
    if (r.one_in(2))
    {
        key("children");
        s += "[";
        const int n = r.below(5);
        for (int i = 0; i < n; ++i)
        {
            if (i)
                s += ",";
            if (r.one_in(5))
                s += "{\"repeat\":" + std::string(r.one_in(3) ? "\"@rows\"" : "\"@list" + std::to_string(r.below(3)) + "\"") +
                     ",\"template\":" + random_node(r, depth + 1) + "}";
            else
                s += random_node(r, depth + 1);
        }
        s += "]";
    }
    return s + "}";
}

std::string random_value(Rng& r, int depth)
{
    switch (r.below(9))
    {
    case 0: return std::to_string((int)r.next() - (1 << 20));
    case 1: return std::to_string(r.below(1000)) + "." + std::to_string(r.below(100));
    case 2: return r.one_in(2) ? "true" : "false";
    case 3: return "null";
    case 4: return depth < 10 ? "[" + random_value(r, depth + 1) + "]" : "[]";
    case 5: return depth < 10 ? random_node(r, depth + 1) : "{}";
    case 6: return "1e308";
    default:
    {
        std::string v = kStrings[r.below(sizeof(kStrings) / sizeof(kStrings[0]))];
        std::string e;
        for (char c : v)
            e += c == '"' || c == '\\' ? std::string("\\") + c : std::string(1, c);
        return "\"" + e + "\"";
    }
    }
}

std::string mutate(Rng& r, std::string s)
{
    const int edits = 1 + r.below(4);
    for (int i = 0; i < edits && !s.empty(); ++i)
    {
        const size_t at = (size_t)r.below((int)s.size());
        switch (r.below(5))
        {
        case 0: s[at] = (char)r.below(256); break;
        case 1: s.erase(at, 1 + (size_t)r.below(8)); break;
        case 2: s.insert(at, 1, "{}[]\",:@%#0"[r.below(11)]); break;
        case 3: s.resize(at); break;
        default: s.insert(at, s.substr(at, (size_t)r.below(32))); break;
        }
    }
    return s;
}

} // namespace

// Review 2026-10-06c: rows appended and removed one at a time at the end of a
// repeat that is its container's last slot take the in-place path (no
// order() per row), and still land in the document's order; the store's
// subscriptions come down with the copies.
DIL_TEST(DynStore, rows_appended_one_by_one_stay_in_order)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    dil::VecModel<dil::json::Value>& rows = st.list("rows");
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Column", "children": [
        { "type": "Text", "id": "head", "text": "head" },
        { "repeat": "@rows", "template": { "type": "Text", "text": "{@.n} {@unit}", "height": 20 } } ] })"),
                        rep, &st);
    VERIFY2(t && rep.ok(), rep.summary());
    dyn::Tree& tree = *t;
    host_of(s).set_content(std::move(t));
    s.frames(1);

    const int n = 5000;
    const auto t0 = std::chrono::steady_clock::now();
    for (int i = 0; i < n; ++i)
    {
        dil::json::Value r = dil::json::object();
        r["n"] = i;
        rows.append(r);
    }
    const double add_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
    s.frames(1);
    COMPARE(tree.copies(0), n);
    COMPARE(st.subscriptions(), n);   // each row reads `unit`
    const std::vector<dil::Item*>* kids = tree.item(0)->child_list();
    COMPARE((int)kids->size(), n + 1);
    VERIFY((*kids)[0] == tree.item(tree.find("head")));
    VERIFY((*kids)[1] == tree.copy(0, 0)->item(0));
    VERIFY((*kids)[(size_t)n] == tree.copy(0, n - 1)->item(0));
    COMPARE(static_cast<dil::Text*>(tree.copy(0, n - 1)->item(0))->text, std::to_string(n - 1) + " ");

    const auto t1 = std::chrono::steady_clock::now();
    for (int i = n - 1; i >= n / 2; --i)
        rows.remove(i, 1);
    const double rm_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t1).count();
    s.frames(1);
    COMPARE(tree.copies(0), n / 2);
    COMPARE((int)kids->size(), n / 2 + 1);
    VERIFY((*kids)[(size_t)(n / 2)] == tree.copy(0, n / 2 - 1)->item(0));
    printf("  %d rows appended one by one in %.1f ms, half removed from the end in %.1f ms\n", n, add_ms, rm_ms);

    const auto t2 = std::chrono::steady_clock::now();
    host_of(s).set_content(nullptr);
    s.frames(2);
    const double down_ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t2).count();
    COMPARE(st.subscriptions(), 0);
    printf("  %d bound copies taken down in %.1f ms\n", n / 2, down_ms);
}

// A number in a template reads as written, not as %g's 6 digits.
DIL_TEST(DynStore, numbers_in_templates_keep_their_digits)
{
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    st.set("price", 1234567.5);
    st.set("small", 0.1);
    st.set("count", 3);
    dyn::BuildReport rep;
    auto t = dyn::build(std::string(R"({ "type": "Text", "id": "a", "text": "{@price}|{@small}|{@count}" })"), rep,
                        &st);
    VERIFY2(t && rep.ok(), rep.summary());
    dyn::Tree& tree = *t;
    host_of(s).set_content(std::move(t));
    s.frames(1);
    COMPARE(static_cast<dil::Text*>(tree.item(0))->text, std::string("1234567.5|0.1|3"));
    host_of(s).set_content(nullptr);
    s.frames(2);
}

DIL_TEST(DynHarden, the_builder_survives_malformed_documents)
{
    const char* env   = getenv("DIL_DYN_FUZZ");
    const int   iters = env ? atoi(env) : 3000;
    Screen<ui::DynScreen> s;
    s.frames(2);
    dyn::Store st;
    for (const char* key : { "rows", "list0", "list1", "list2" })
        for (int i = 0; i < 3; ++i)
        {
            dil::json::Value row = dil::json::object();
            row["title"]         = "t" + std::to_string(i);
            st.list(key).append(row);
        }
    dyn::set_action("save", [](const std::string&) {});
    dyn::BuildLimits lim;
    lim.max_nodes = 400;
    lim.max_depth = 24;
    Rng r{ 0x9e3779b97f4a7c15ull };
    int built = 0, refused = 0;
    const std::string seeds[] = { kDoc, R"({ "type": "Column", "children": [
        { "type": "Text", "text": "{@count} items" },
        { "repeat": "@rows", "template": { "type": "Row", "children": [ { "type": "Text", "text": "@.title" } ] } },
        { "type": "Button", "text": "Save", "onClicked": "save" } ] })" };
    for (int i = 0; i < iters; ++i)
    {
        const std::string doc = r.one_in(2) ? random_node(r, 0) : mutate(r, seeds[r.below(2)]);
        if (getenv("DIL_DYN_FUZZ_TRACE"))
            if (FILE* f = fopen("build/dil-v12-dyn/fuzz-last.json", "wb"))
            {
                fprintf(f, "%d\n%s", i, doc.c_str());
                fclose(f);
            }
        dyn::BuildReport rep;
        auto t = dyn::build(doc, rep, &st, lim);
        if (!t)
        {
            ++refused;
            continue;
        }
        ++built;
        VERIFY2(t->size() <= lim.max_nodes, doc);
        host_of(s).set_content(std::move(t));
        if (r.one_in(3))
            s.frames(1);
        if (r.one_in(4))
        {
            st.set("count", r.below(100));
            st.set("accent", "#00ff00");
            dil::json::Value row = dil::json::object();
            row["title"] = "new";
            dil::VecModel<dil::json::Value>& l = st.list(r.one_in(2) ? "rows" : "list1");
            if ((r.one_in(2) || l.count() == 0) && l.count() < 12)
                l.append(row);
            else
                l.remove(0);
            s.frames(1);
            if (dyn::Tree* shown = host_of(s).content())
                VERIFY2(shown->total_nodes() <= lim.max_nodes, doc);
        }
    }
    host_of(s).set_content(nullptr);
    s.frames(2);
    dyn::set_action("save", nullptr);
    printf("  fuzz: %d documents, %d built, %d refused\n", iters, built, refused);
    VERIFY(built > iters / 4);
}

DIL_TEST(DynHarden, build_time_per_node)
{
    // A 1000-node document: a Column of 333 cards (Row > Rectangle, Text) and the root.
    std::string doc = "{\"type\":\"Column\",\"spacing\":4,\"children\":[";
    for (int i = 0; i < 333; ++i)
        doc += std::string(i ? "," : "") + "{\"type\":\"Row\",\"spacing\":8,\"children\":["
               "{\"type\":\"Rectangle\",\"width\":24,\"height\":24,\"radius\":4,\"color\":\"#3366ff\"},"
               "{\"type\":\"Text\",\"text\":\"Card " + std::to_string(i) + "\",\"font\":{\"pixelSize\":16}}]}";
    doc += "]}";
    const int reps = 20;
    double best = 1e9;
    int nodes = 0;
    for (int i = 0; i < reps; ++i)
    {
        const auto t0 = std::chrono::steady_clock::now();
        dyn::BuildReport rep;
        auto t = dyn::build(doc, rep);
        const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count();
        VERIFY2(t && rep.ok(), rep.summary());
        nodes = t->size();
        best  = std::min(best, ms);
    }
    COMPARE(nodes, 1000);
    const size_t before = g_alloc_bytes;
    {
        dyn::BuildReport rep;
        auto t = dyn::build(doc, rep);
    }
    const size_t bytes = g_alloc_bytes - before;
    printf("  memory: %zu bytes allocated by a build (%zu per node, the parsed JSON included)\n", bytes, bytes / 1000);
    printf("  build: %d nodes, %zu bytes of JSON: %.2f ms (%.2f us/node), best of %d\n", nodes, doc.size(), best,
           best * 1000.0 / nodes, reps);
    VERIFY2(best < 50.0, std::to_string(best));   // the desktop budget; the device's is measured on it
}

//-----------------------------------------------------------------------------
// Stage 5: signed documents (Ed25519). The vectors are RFC 8032 7.1's tests
// 1-3, signed by Python's `cryptography` (tools/dil-v12/sign-doc.py vectors).
//-----------------------------------------------------------------------------

namespace {

// clang-format off
const struct { const char* pk; const char* sig; const char* msg; size_t n; } kVectors[] = {
    { "\xd7\x5a\x98\x01\x82\xb1\x0a\xb7\xd5\x4b\xfe\xd3\xc9\x64\x07\x3a\x0e\xe1\x72\xf3\xda\xa6\x23\x25\xaf\x02\x1a\x68\xf7\x07\x51\x1a",
      "\xe5\x56\x43\x00\xc3\x60\xac\x72\x90\x86\xe2\xcc\x80\x6e\x82\x8a\x84\x87\x7f\x1e\xb8\xe5\xd9\x74\xd8\x73\xe0\x65\x22\x49\x01\x55\x5f\xb8\x82\x15\x90\xa3\x3b\xac\xc6\x1e\x39\x70\x1c\xf9\xb4\x6b\xd2\x5b\xf5\xf0\x59\x5b\xbe\x24\x65\x51\x41\x43\x8e\x7a\x10\x0b",
      "", 0 },
    { "\x3d\x40\x17\xc3\xe8\x43\x89\x5a\x92\xb7\x0a\xa7\x4d\x1b\x7e\xbc\x9c\x98\x2c\xcf\x2e\xc4\x96\x8c\xc0\xcd\x55\xf1\x2a\xf4\x66\x0c",
      "\x92\xa0\x09\xa9\xf0\xd4\xca\xb8\x72\x0e\x82\x0b\x5f\x64\x25\x40\xa2\xb2\x7b\x54\x16\x50\x3f\x8f\xb3\x76\x22\x23\xeb\xdb\x69\xda\x08\x5a\xc1\xe4\x3e\x15\x99\x6e\x45\x8f\x36\x13\xd0\xf1\x1d\x8c\x38\x7b\x2e\xae\xb4\x30\x2a\xee\xb0\x0d\x29\x16\x12\xbb\x0c\x00",
      "\x72", 1 },
    { "\xfc\x51\xcd\x8e\x62\x18\xa1\xa3\x8d\xa4\x7e\xd0\x02\x30\xf0\x58\x08\x16\xed\x13\xba\x33\x03\xac\x5d\xeb\x91\x15\x48\x90\x80\x25",
      "\x62\x91\xd6\x57\xde\xec\x24\x02\x48\x27\xe6\x9c\x3a\xbe\x01\xa3\x0c\xe5\x48\xa2\x84\x74\x3a\x44\x5e\x36\x80\xd7\xdb\x5a\xc3\xac\x18\xff\x9b\x53\x8d\x16\xf2\x90\xae\x67\xf7\x60\x98\x4d\xc6\x59\x4a\x7c\x15\xe9\x71\x6e\xd2\x8d\xc0\x27\xbe\xce\xea\x1e\xc4\x0a",
      "\xaf\x82", 2 },
};
const char* const kLongSig = "\xbd\x7f\x0c\x8f\x4a\x97\xf9\xb0\x65\x5f\x56\x00\xce\x85\x8d\x7b\x2e\xce\xd7\x83\xd3\x6e\x77\xa9\xfe\x03\x73\x97\x1d\xca\xfa\x7e\x58\x9d\xb5\x2a\xc1\xae\x53\x5f\xe1\x46\xfe\xd9\x62\x73\x18\x21\x26\xd8\x8b\x4e\xd5\xae\xfd\xe7\x4a\x38\xdd\x53\x28\xe7\xb5\x0f";
const char* const kPem = "-----BEGIN PUBLIC KEY-----\n" "MCowBQYDK2VwAyEA11qYAYKxCrfVS/7TyWQHOg7hcvPapiMlrwIaaPcHURo=\n" "-----END PUBLIC KEY-----\n";
// clang-format on

std::string hex_of(const uint8_t* p, size_t n)
{
    std::string s;
    char b[3];
    for (size_t i = 0; i < n; ++i)
    {
        snprintf(b, sizeof b, "%02x", p[i]);
        s += b;
    }
    return s;
}

std::string long_message()
{
    std::string m;
    for (int r = 0; r < 3; ++r)
        for (int i = 0; i < 256; ++i)
            m += (char)i;
    return m;
}

} // namespace

DIL_TEST(DynSign, sha512_matches_hashlib)
{
    uint8_t h[64];
    dyn::sha512("abc", 3, h);
    COMPARE(hex_of(h, 64), std::string("ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d4423643ce80e2a9ac94fa54ca49f"));
    dyn::sha512("", 0, h);
    COMPARE(hex_of(h, 64), std::string("cf83e1357eefb8bdf1542850d66d8007d620e4050b5715dc83f4a921d36ce9ce47d0d13c5d85f2b0ff8318d2877eec2f63b931bd47417a81a538327af927da3e"));
    const std::string m = long_message();
    dyn::sha512(m.data(), m.size(), h);
    COMPARE(hex_of(h, 64), std::string("f1721f49518ee462a3d81def26d81037cd474b4254b85ad7c8f1509594d0177bbb996ee9625813852bacac108c2a72c83a8587050fec1dcda64730d6470953e6"));
}

DIL_TEST(DynSign, ed25519_verifies_rfc8032_and_refuses_tampering)
{
    for (const auto& v : kVectors)
    {
        const uint8_t* pk  = (const uint8_t*)v.pk;
        uint8_t        sig[64];
        memcpy(sig, v.sig, 64);
        VERIFY(dyn::ed25519_verify(sig, v.msg, v.n, pk));
        sig[5] ^= 1;   // R
        VERIFY(!dyn::ed25519_verify(sig, v.msg, v.n, pk));
        sig[5] ^= 1;
        sig[40] ^= 1;  // S
        VERIFY(!dyn::ed25519_verify(sig, v.msg, v.n, pk));
        sig[40] ^= 1;
        sig[63] |= 0xf0;   // S >= L: not canonical
        VERIFY(!dyn::ed25519_verify(sig, v.msg, v.n, pk));
        memcpy(sig, v.sig, 64);
        const std::string other = std::string(v.msg, v.n) + "x";
        VERIFY(!dyn::ed25519_verify(sig, other.data(), other.size(), pk));
        uint8_t pk2[32];
        memcpy(pk2, pk, 32);
        pk2[3] ^= 0x10;
        VERIFY(!dyn::ed25519_verify(sig, v.msg, v.n, pk2));
    }
    const std::string m = long_message();
    VERIFY(dyn::ed25519_verify((const uint8_t*)kLongSig, m.data(), m.size(), (const uint8_t*)kVectors[0].pk));
}

DIL_TEST(DynSign, a_trusted_key_gates_documents)
{
    const std::string doc = "{\"type\":\"Text\",\"text\":\"signed\"}";
    const std::string sig = "RYiAKxWzCWADwybmBnrbbG6arJfbbiXzTnghgy8XFCV9gOwls8ds+ink46Rn98hq7RTq81jGRur5UYEf2SZLDw==";
    dyn::clear_trusted_key();
    dyn::BuildReport r0;
    VERIFY(dyn::build_signed(doc, "", r0) != nullptr);   // no key: anything builds

    VERIFY(!dyn::set_trusted_key("not a key"));
    VERIFY(!dyn::has_trusted_key());
    VERIFY(dyn::set_trusted_key(kPem));
    dyn::BuildReport r1;
    VERIFY2(dyn::build_signed(doc, sig, r1) != nullptr, r1.summary());
    dyn::BuildReport r2;
    VERIFY(dyn::build_signed(doc + " ", sig, r2) == nullptr);   // a byte more
    VERIFY2(r2.summary().find("signature") != std::string::npos, r2.summary());
    dyn::BuildReport r3;
    VERIFY(dyn::build_signed(doc, "", r3) == nullptr);
    // The same key as raw base64, and the raw signature bytes.
    VERIFY(dyn::set_trusted_key("11qYAYKxCrfVS/7TyWQHOg7hcvPapiMlrwIaaPcHURo="));
    const std::string raw = dil::base64_decode(sig);
    COMPARE((int)raw.size(), 64);
    VERIFY(dyn::verify_signature(doc, raw));
    dyn::clear_trusted_key();
    VERIFY(!dyn::verify_signature(doc, raw));
}

DIL_TEST(DynSign, verifying_costs)
{
    const std::string m = long_message();
    const int reps = 50;
    const auto t0 = std::chrono::steady_clock::now();
    bool ok = true;
    for (int i = 0; i < reps; ++i)
        ok = ok && dyn::ed25519_verify((const uint8_t*)kLongSig, m.data(), m.size(), (const uint8_t*)kVectors[0].pk);
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count() / reps;
    VERIFY(ok);
    printf("  ed25519 verify: %.2f ms\n", ms);
}

namespace {

struct Fetched
{
    bool                       done = false;
    std::unique_ptr<dyn::Tree> tree;
    dyn::BuildReport           report;
};

Fetched fetch_now(const std::string& path, const dyn::BuildLimits& lim = dyn::BuildLimits())
{
    Fetched f;
    dyn::fetch("https://docs.example" + path, [&f](std::unique_ptr<dyn::Tree> t, const dyn::BuildReport& r) {
        f.tree   = std::move(t);
        f.report = r;
        f.done   = true;
    }, nullptr, lim);
    dil::test::wait_until([&] { return f.done; });
    return f;
}

} // namespace

DIL_TEST(DynNet, fetch_checks_the_signature_where_it_travels)
{
    Screen<ui::DynScreen> s;   // a frame loop, which runs the handlers
    dyn::clear_trusted_key();
    Fetched open = fetch_now("/unsigned.json");
    VERIFY2(open.done && open.tree, open.report.summary());

    VERIFY(dyn::set_trusted_key(kPem));
    Fetched h = fetch_now("/header.json");
    VERIFY2(h.tree != nullptr, h.report.summary());
    Fetched b = fetch_now("/beside.json");   // no header: <url>.sig
    VERIFY2(b.tree != nullptr, b.report.summary());
    Fetched u = fetch_now("/unsigned.json");   // .sig is a 404
    VERIFY(u.done && !u.tree);
    VERIFY2(u.report.summary().find("(signature)") != std::string::npos, u.report.summary());
    Fetched f = fetch_now("/forged.json");
    VERIFY(f.done && !f.tree);
    VERIFY2(f.report.summary().find("does not match") != std::string::npos, f.report.summary());
    Fetched m = fetch_now("/missing.json");
    VERIFY(m.done && !m.tree);
    VERIFY2(m.report.summary().find("404") != std::string::npos, m.report.summary());
    dyn::clear_trusted_key();
    dyn::BuildLimits lim;
    lim.max_bytes = 1024;
    Fetched big = fetch_now("/big.json", lim);
    VERIFY(big.done && !big.tree);
    VERIFY2(big.report.summary().find("over the limit") != std::string::npos, big.report.summary());

    // Shown like any tree.
    host_of(s).set_content(std::move(h.tree));
    s.frames(2);
    VERIFY(s.find("text:'signed'").valid());
}

// Review 2026-10-06c: the detached signature of an address with a query is
// "<path>.sig?<query>", and plain http is refused in the document's words,
// signed or not.
DIL_TEST(DynNet, the_signature_url_keeps_the_query_and_http_is_refused)
{
    Screen<ui::DynScreen> s;
    VERIFY(dyn::set_trusted_key(kPem));
    Fetched q = fetch_now("/beside.json?v=2");
    VERIFY2(q.tree != nullptr, q.report.summary());

    dyn::clear_trusted_key();
    Fetched plain;
    dyn::fetch("http://docs.example/unsigned.json", [&plain](std::unique_ptr<dyn::Tree> t, const dyn::BuildReport& r) {
        plain.tree   = std::move(t);
        plain.report = r;
        plain.done   = true;
    });
    dil::test::wait_until([&] { return plain.done; });
    VERIFY(!plain.tree);
    VERIFY2(plain.report.summary().find("plain http") != std::string::npos, plain.report.summary());

    VERIFY(dyn::set_trusted_key(kPem));
    Fetched keyed;
    dyn::fetch("http://docs.example/header.json", [&keyed](std::unique_ptr<dyn::Tree> t, const dyn::BuildReport& r) {
        keyed.tree   = std::move(t);
        keyed.report = r;
        keyed.done   = true;
    });
    dil::test::wait_until([&] { return keyed.done; });
    VERIFY(!keyed.tree);
    VERIFY2(keyed.report.summary().find("plain http") != std::string::npos, keyed.report.summary());
    dyn::clear_trusted_key();
}

DIL_TEST(DynHost, source_loads_and_onAction_hears)
{
    dil::desktop::add_asset_root("tests/runtime-dyn");
    dyn::clear_trusted_key();
    Screen<ui::DynScreen> s;
    s.frames(2);
    dil::Host& h = *s.find("#sourced").as<dil::Host>();
    COMPARE(h.status(), (int)dil::Loader::Null);

    s->set_layoutSource("layouts/sourced.json");
    s.frames(3);
    COMPARE(h.status(), (int)dil::Loader::Ready);
    COMPARE(s->loads(), 1);
    VERIFY(s.find("text:'from an asset'").valid());

    s.tap("text:'Go there'");
    s.frames(3);
    COMPARE(s->lastAction(), std::string("fromDoc:go"));
    // A C++ action of the same name runs too, first.
    std::string cpp;
    dyn::set_action("fromDoc", [&](const std::string& id) { cpp = id; });
    s->set_lastAction("");
    s.tap("text:'Go there'");
    s.frames(3);
    COMPARE(cpp, std::string("go"));
    COMPARE(s->lastAction(), std::string("fromDoc:go"));
    dyn::set_action("fromDoc", nullptr);

    // A missing asset: Error, and what was shown stays.
    s->set_layoutSource("layouts/missing.json");
    s.frames(3);
    COMPARE(h.status(), (int)dil::Loader::Error);
    VERIFY2(h.error_string().find("no asset") != std::string::npos, h.error_string());
    VERIFY(s.find("text:'from an asset'").valid());

    // An address: Loading, then Ready (the fake backend), through dil::net.
    s->set_layoutSource("https://docs.example/header.json");
    s.frames(1);
    VERIFY(dil::test::wait_until([&] {
        s.frames(1);
        return h.status() == (int)dil::Loader::Ready;
    }));
    s.frames(2);
    VERIFY(s.find("text:'signed'").valid());
    VERIFY(!s.find("text:'from an asset'").valid());
    COMPARE(s->loads(), 2);

    // "" empties it.
    s->set_layoutSource("");
    s.frames(3);
    COMPARE(h.status(), (int)dil::Loader::Null);
    VERIFY(!s.find("text:'signed'").valid());
}

int main(int argc, char** argv) { return dil::test::run(argc, argv); }
