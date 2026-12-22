// Dil.locale(name) in DIL code (review 2026-11-05f: DIL had no Dil.locale(name),
// and toLocaleString() took no locale, format or precision): the forms the reference
// writes -- Dil.locale(name).name and its other properties, its month and day
// names, Number.toLocaleString(locale, format, precision),
// Number.fromLocaleString(locale, text), and a Locale held in a variable (a
// string, its name, to DIL) -- compile and answer. No locale tables are
// linked, so these are the rules DIL has without one; the answers with the
// tables are tests/text-layout/locale_dtest.cpp's locale_answers.
//
//   .\tests\lang-logic-types\locale-names-dtest.ps1
#include "locale-names-probe.dil.h"

#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

using dil::test::Screen;

DIL_TEST(MakeLocale, the_element_forms_compile_and_answer)
{
    dil::test::ScreenOptions o;
    o.width  = 10.0f;
    o.height = 10.0f;
    o.scale  = 1.0f;
    Screen<ui::LocaleNamesProbe> s(o);
    s.settle();
    COMPARE(s->deName(), std::string("de_DE"));
    COMPARE(s->unknownName(), std::string("C"));
    COMPARE(s->fixedDe(), std::string("1.234,5"));
    COMPARE(s->defaultDe(), std::string("1.234,50"));   // the default: "f", 2
    COMPARE(s->sciEn(), std::string("1.230e-04"));
    COMPARE(s->shortG(), std::string("1.5e+03"));
    COMPARE(s->decimalDe(), std::string(","));
    COMPARE(s->monthDe(), std::string("Januar"));
    COMPARE(s->dayEn(), std::string("Wed"));
    COMPARE(s->firstDayDe(), 1);
    COMPARE(s->directionAr(), 1);
    COMPARE(s->parsedDe(), 1234.5);
    COMPARE(s->viaLocal(), std::string(".|de_DE"));
}
