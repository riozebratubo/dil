// `global X reflect` (2026-11-30): X::reflection() hands C++ the global's
// property table -- the one the preview's panel uses -- in every build. Each
// entry's get() and set() go through the generated getter and setter, so a set
// is a real write: what reads the property is worked out again.
#include "reflect_probe.dil.h"

#include "dil/runtime/dil_reflect.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <cstring>
#include <string>

using dil::test::Screen;

namespace {

const dil::GlobalPropInfo* prop(const char* name)
{
    const dil::GlobalInfo& g = ui::Cfg::reflection();
    for (int k = 0; k < g.prop_count; ++k)
        if (std::strcmp(g.props[k].name, name) == 0)
            return &g.props[k];
    return nullptr;
}

} // namespace

DIL_TEST(GlobalReflect, lists_every_property_in_order)
{
    const dil::GlobalInfo& g = ui::Cfg::reflection();
    COMPARE(std::string(g.name), std::string("Cfg"));
    COMPARE(g.prop_count, 4);
    COMPARE(std::string(g.props[0].name), std::string("delay"));
    COMPARE(std::string(g.props[1].name), std::string("side"));
    COMPARE(std::string(g.props[2].name), std::string("shown"));
    COMPARE(std::string(g.props[3].name), std::string("longDelay"));
    VERIFY(g.props[0].type == dil::ValueType::Struct);
    VERIFY(g.props[1].type == dil::ValueType::Enum);
    VERIFY(g.props[2].type == dil::ValueType::Bool);
    // The same table every time.
    VERIFY(&ui::Cfg::reflection() == &g);
}

DIL_TEST(GlobalReflect, a_struct_reads_by_field_name)
{
    const dil::GlobalPropInfo* p = prop("delay");
    VERIFY(p != nullptr);
    const dil::Value v = p->get();
    const dil::Value* key = dil::field_of(v, "key");
    const dil::Value* max = dil::field_of(v, "max");
    VERIFY(key != nullptr && max != nullptr);
    COMPARE(key->as_string(), std::string("delay"));
    COMPARE(max->as_int(), 2000);
    COMPARE(dil::field_of(v, "value")->as_int(), 300);
    VERIFY(dil::field_of(v, "nope") == nullptr);
}

DIL_TEST(GlobalReflect, a_set_is_a_real_write)
{
    Screen<ui::ReflectProbe> s;
    s.frame();
    COMPARE(s->delayNow(), 300);
    VERIFY(!s->longNow());

    const dil::GlobalPropInfo* p = prop("delay");
    VERIFY(p != nullptr && p->set != nullptr);
    const uint32_t before = ui::Cfg::delay_version();
    dil::Value v = p->get();
    for (int k = 0; k < v.desc->field_count; ++k)
        if (std::strcmp(v.desc->fields[k].name, "value") == 0)
            v.items[(size_t)k] = dil::Value(1500);
    p->set(v);

    COMPARE(ui::Cfg::delay().value, 1500);
    COMPARE(ui::Cfg::delay().max, 2000);   // the other fields as they were
    VERIFY(ui::Cfg::delay_version() != before);
    s.frame();
    COMPARE(s->delayNow(), 1500);
    VERIFY(s->longNow());                  // the derived one followed

    // The same value again is no change.
    const uint32_t after = ui::Cfg::delay_version();
    p->set(p->get());
    COMPARE(ui::Cfg::delay_version(), after);

    // Put back, for the other tests.
    ui::Cfg::set_delay(ui::IntSetting{ "delay", 300, 300, 0, 2000 });
}

DIL_TEST(GlobalReflect, an_enum_travels_by_name)
{
    const dil::GlobalPropInfo* p = prop("side");
    VERIFY(p != nullptr);
    dil::Value v = p->get();
    COMPARE(std::string(dil::enum_name_of(v)), std::string("Bottom"));
    for (int k = 0; k < v.desc->item_count; ++k)
        if (std::strcmp(v.desc->items[k].name, "Left") == 0)
            v.i = v.desc->items[k].value;
    p->set(v);
    VERIFY(ui::Cfg::side() == ui::Side::Left);
    ui::Cfg::set_side(ui::Side::Bottom);
}

DIL_TEST(GlobalReflect, a_derived_property_has_no_setter)
{
    const dil::GlobalPropInfo* p = prop("longDelay");
    VERIFY(p != nullptr);
    VERIFY(p->set == nullptr);
    VERIFY(p->get != nullptr);
    VERIFY(!p->get().as_bool());
}
