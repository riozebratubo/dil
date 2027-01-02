// Prints what the typing controls of text-probe.dil hold and say after the
// same keys. It asserts nothing: it is for reading.
//
//   .\tests\regress\dtest-run.ps1 -Dir ..\..\tools\controls-audit\probes -Dil text-probe.dil -Cpp text_probe_dtest.cpp [-Style neu]
#include "text-probe.dil.h"

#include "dil/runtime/dil_keycodes.h"
#include "dil/test/dil_test.h"
#include "dil/test/dil_test_screen.h"

#include <stdio.h>
#include <stdlib.h>
#include <string>

using dil::test::Screen;
using P = ui::TextProbe;
using S = Screen<P>;
namespace K = dil::keys;
static const dil::PointerDevice M = dil::PointerDevice::Mouse;

namespace {
dil::test::ScreenOptions opts()
{
    dil::test::ScreenOptions o;
    o.width  = 900.0f;
    o.height = 900.0f;
    o.scale  = 1.0f;
    return o;
}
struct Pt { float x, y; };
Pt mid(S& s, const char* sel)
{
    dil::Rect r = s.find(sel).rect();
    return {r.x + r.w * 0.5f, r.y + r.h * 0.5f};
}
void click(S& s, Pt p)
{
    s.hover(p.x, p.y);
    s.press(1, p.x, p.y, M);
    s.release(1, p.x, p.y, M);
    s.frames(3);
}
void focus(S& s, int n)
{
    s.call_with([&](P& p, const dil::Ctx& c) { p.fn_focusOn(c, n); });
    s.frames(2);
}
bool rests(S& s)
{
    s.frame();
    for (int i = 0; i < 200; ++i)
    {
        if (s.at_rest(dil::take_frame_wants()))
            return true;
        s.frame();
    }
    return false;
}
void shot(S& s, const char* name)
{
    if (const char* dir = getenv("DIL_PROBE_SHOTS"))
    {
        char path[512];
        snprintf(path, sizeof path, "%s/%s.png", dir, name);
        s.grab().matches(path);
    }
}
} // namespace

DIL_TEST(Text, text_field_signals)
{
    S s(opts());
    s.frames(3);
    focus(s, 0);
    s.type("abc");
    printf("PROBE TextField typed abc: text='%s' edited=%d changed=%d accepted=%d finished=%d\n", s->tfText().c_str(),
           (int)s->tfEdited(), (int)s->tfChanged(), (int)s->tfAccepted(), (int)s->tfFinished());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setTf(c, "from code"); });
    s.frames(2);
    printf("PROBE  text set from code: text='%s' edited=%d changed=%d cursor=%d canUndo=%d\n", s->tfText().c_str(),
           (int)s->tfEdited(), (int)s->tfChanged(), (int)s->tfCursor(), (int)s->tfUndo());
    s.key(K::Key_Return);
    printf("PROBE  Return: accepted=%d finished=%d focus=%d\n", (int)s->tfAccepted(), (int)s->tfFinished(), (int)s->tfFocus());
    s.key(K::Key_Tab);
    printf("PROBE  Tab: accepted=%d finished=%d focus=%d area focus=%d\n", (int)s->tfAccepted(), (int)s->tfFinished(),
           (int)s->tfFocus(), (int)s->taFocus());
    focus(s, 0);
    s.key(K::Key_A, K::ControlModifier);
    printf("PROBE  Ctrl+A: selected='%s'\n", s->tfSel().c_str());
    s.key('C', K::ControlModifier);
    s.key(K::Key_End);
    s.key('V', K::ControlModifier);
    printf("PROBE  Ctrl+C End Ctrl+V: text='%s' edited=%d\n", s->tfText().c_str(), (int)s->tfEdited());
    s.key(K::Key_Z, K::ControlModifier);
    printf("PROBE  Ctrl+Z: text='%s'\n", s->tfText().c_str());
    s.key(K::Key_Z, K::ControlModifier);
    s.key(K::Key_Z, K::ControlModifier);
    printf("PROBE  Ctrl+Z twice more: text='%s' (did the undo pass the text set from code?)\n", s->tfText().c_str());
    s.key(K::Key_Escape);
    printf("PROBE  Escape: text='%s' focus=%d finished=%d\n", s->tfText().c_str(), (int)s->tfFocus(), (int)s->tfFinished());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_tfOff(c); });
    s.frames(2);
    printf("PROBE  disabled while focused: focus=%d finished=%d\n", (int)s->tfFocus(), (int)s->tfFinished());
}

DIL_TEST(Text, text_area_keys)
{
    S s(opts());
    s.frames(3);
    focus(s, 1);
    s.type("one");
    s.key(K::Key_Return);
    s.type("two");
    printf("PROBE TextArea one Return two: lines=%d edited=%d finished=%d\n", (int)s->taLines(), (int)s->taEdited(),
           (int)s->taFinished());
    s.key(K::Key_Tab);
    printf("PROBE  Tab: focus=%d text has a tab=%d finished=%d\n", (int)s->taFocus(),
           (int)(s->taText().find('\t') != std::string::npos), (int)s->taFinished());
    focus(s, 1);
    s.key(K::Key_Return, K::ControlModifier);
    printf("PROBE  Ctrl+Return: lines=%d focus=%d\n", (int)s->taLines(), (int)s->taFocus());
    s.key(K::Key_Escape);
    printf("PROBE  Escape: focus=%d\n", (int)s->taFocus());
    s.key(K::Key_A, K::ControlModifier);
    s.key(K::Key_Backspace);
    printf("PROBE  Ctrl+A Backspace: text='%s' lines=%d\n", s->taText().c_str(), (int)s->taLines());
}

DIL_TEST(Text, kinds_of_field)
{
    S s(opts());
    s.frames(3);
    focus(s, 2);
    s.type("secret");
    printf("PROBE password typed: text='%s' shown='%s'\n", s->pwText().c_str(), s->pwShown().c_str());
    s.key(K::Key_A, K::ControlModifier);
    s.key('C', K::ControlModifier);
    focus(s, 0);
    s.key('V', K::ControlModifier);
    printf("PROBE  copied from the password field and pasted in another: '%s'\n", s->tfText().c_str());
    focus(s, 3);
    s.type("1234567");
    printf("PROBE maximumLength 5, typed 1234567: '%s'\n", s->maxText().c_str());
    focus(s, 0);
    s.key(K::Key_A, K::ControlModifier);
    s.type("abcdefghij");
    s.key(K::Key_A, K::ControlModifier);
    s.key('C', K::ControlModifier);
    focus(s, 3);
    s.key(K::Key_A, K::ControlModifier);
    s.key('V', K::ControlModifier);
    printf("PROBE  pasted ten letters over it: '%s'\n", s->maxText().c_str());
    focus(s, 4);
    s.type("x");
    s.key(K::Key_A, K::ControlModifier);
    printf("PROBE read only: focus=%d typed x text='%s' Ctrl+A selected='%s'\n", (int)s->roFocus(), s->roText().c_str(),
           s->roSel().c_str());
    s.key('V', K::ControlModifier);
    s.key('X', K::ControlModifier);
    s.key(K::Key_Backspace);
    printf("PROBE  paste, cut, Backspace: '%s'\n", s->roText().c_str());
    focus(s, 8);
    s.type("5");
    printf("PROBE validator 10..99, typed 5: text='%s' acceptable=%d\n", s->numText().c_str(), (int)s->numOk());
    s.type("x7");
    printf("PROBE  then x7: text='%s' acceptable=%d\n", s->numText().c_str(), (int)s->numOk());
    s.type("9");
    printf("PROBE  then 9: text='%s' acceptable=%d\n", s->numText().c_str(), (int)s->numOk());
    focus(s, 9);
    s.type("1a234");
    printf("PROBE mask 99:99, typed 1a234: text='%s'\n", s->maskText().c_str());
}

DIL_TEST(Text, spin_box_typing)
{
    S s(opts());
    s.frames(3);
    focus(s, 5);
    s.key(K::Key_A, K::ControlModifier);
    s.type("75");
    printf("PROBE SpinBox 10..200 typed 75: value=%d shown='%s' modified=%d\n", (int)s->spinValue(), s->spinShown().c_str(),
           (int)s->spinModified());
    s.key(K::Key_Return);
    printf("PROBE  Return: value=%d shown='%s' modified=%d focus=%d\n", (int)s->spinValue(), s->spinShown().c_str(),
           (int)s->spinModified(), (int)s->spinFocus());
    s.key(K::Key_A, K::ControlModifier);
    s.type("5");
    s.key(K::Key_Return);
    printf("PROBE  typed 5 (below from), Return: value=%d shown='%s' modified=%d\n", (int)s->spinValue(),
           s->spinShown().c_str(), (int)s->spinModified());
    s.key(K::Key_A, K::ControlModifier);
    s.type("999");
    s.key(K::Key_Tab);
    printf("PROBE  typed 999, Tab: value=%d shown='%s' modified=%d\n", (int)s->spinValue(), s->spinShown().c_str(),
           (int)s->spinModified());
    focus(s, 5);
    s.key(K::Key_A, K::ControlModifier);
    s.key(K::Key_Backspace);
    s.key(K::Key_Return);
    printf("PROBE  emptied, Return: value=%d shown='%s'\n", (int)s->spinValue(), s->spinShown().c_str());
    s.key(K::Key_A, K::ControlModifier);
    s.type("60");
    s.key(K::Key_Up);
    printf("PROBE  typed 60, Up: value=%d shown='%s' modified=%d\n", (int)s->spinValue(), s->spinShown().c_str(),
           (int)s->spinModified());
    s.key(K::Key_A, K::ControlModifier);
    s.type("80");
    s.key(K::Key_Escape);
    printf("PROBE  typed 80, Escape: value=%d shown='%s' focus=%d\n", (int)s->spinValue(), s->spinShown().c_str(),
           (int)s->spinFocus());
    s.key(K::Key_A, K::ControlModifier);
    s.type("90");
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setSpin(c, 120); });
    s.frames(2);
    printf("PROBE  typed 90, value set to 120 from code: value=%d shown='%s'\n", (int)s->spinValue(), s->spinShown().c_str());
}

DIL_TEST(Text, plain_spin_box_clicked)
{
    S s(opts());
    s.frames(3);
    dil::Rect r = s.find("#plain").rect();
    click(s, Pt{r.x + r.w * 0.5f, r.y + r.h * 0.5f});
    bool rest = rests(s);
    printf("PROBE plain SpinBox, mouse click on its number: focus=%d ring=%d value=%d at rest=%d\n", (int)s->plainFocus(),
           (int)s->plainRing(), (int)s->plainValue(), (int)rest);
    shot(s, "plain-spin-clicked");
    s.type("7");
    s.key(K::Key_A, K::ControlModifier);
    printf("PROBE  typed 7: value=%d\n", (int)s->plainValue());
    S t(opts());
    t.frames(3);
    focus(t, 10);
    printf("PROBE plain SpinBox, focus from code: at rest=%d\n", (int)rests(t));
}

DIL_TEST(Text, editable_combo)
{
    S s(opts());
    s.frames(3);
    focus(s, 6);
    printf("PROBE editable ComboBox at start: editText='%s' index=%d\n", s->comboEdit().c_str(), (int)s->comboIndex());
    s.key(K::Key_A, K::ControlModifier);
    s.type("ban");
    printf("PROBE  typed ban: editText='%s' index=%d open=%d\n", s->comboEdit().c_str(), (int)s->comboIndex(),
           (int)s->comboOpen());
    s.key(K::Key_Return);
    printf("PROBE  Return: editText='%s' index=%d text='%s' accepted=%d activated=%d\n", s->comboEdit().c_str(),
           (int)s->comboIndex(), s->comboText().c_str(), (int)s->comboAccepted(), (int)s->comboActivated());
    s.key(K::Key_A, K::ControlModifier);
    s.type("Zebra");
    s.key(K::Key_Return);
    printf("PROBE  typed Zebra, Return: editText='%s' index=%d text='%s' accepted=%d\n", s->comboEdit().c_str(),
           (int)s->comboIndex(), s->comboText().c_str(), (int)s->comboAccepted());
    s.key(K::Key_Down);
    printf("PROBE  Down: editText='%s' index=%d open=%d activated=%d\n", s->comboEdit().c_str(), (int)s->comboIndex(),
           (int)s->comboOpen(), (int)s->comboActivated());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setCombo(c, 3); });
    s.frames(2);
    printf("PROBE  index set to 3 from code: editText='%s' text='%s'\n", s->comboEdit().c_str(), s->comboText().c_str());
    s.key(K::Key_A, K::ControlModifier);
    s.type("typed");
    s.key(K::Key_Tab);
    printf("PROBE  typed 'typed', Tab: editText='%s' index=%d accepted=%d\n", s->comboEdit().c_str(), (int)s->comboIndex(),
           (int)s->comboAccepted());
}

DIL_TEST(Text, autocomplete)
{
    S s(opts());
    s.frames(3);
    focus(s, 7);
    s.type("ap");
    s.frames(20);
    printf("PROBE Autocomplete typed ap: open=%d count=%d highlighted=%d edited=%d\n", (int)s->acOpen(), (int)s->acCount(),
           (int)s->acHi(), (int)s->acEdited());
    shot(s, "autocomplete-open");
    s.key(K::Key_Return);
    s.frames(20);
    printf("PROBE  Return with nothing highlighted: text='%s' open=%d accepted=%d activated=%d\n", s->acText().c_str(),
           (int)s->acOpen(), (int)s->acAccepted(), (int)s->acActivated());
    s.key(K::Key_A, K::ControlModifier);
    s.type("ap");
    s.frames(20);
    s.key(K::Key_Down);
    s.key(K::Key_Down);
    printf("PROBE  typed ap, Down Down: highlighted=%d text='%s'\n", (int)s->acHi(), s->acText().c_str());
    s.key(K::Key_Return);
    s.frames(20);
    printf("PROBE  Return: text='%s' open=%d accepted=%d activated=%d edited=%d\n", s->acText().c_str(), (int)s->acOpen(),
           (int)s->acAccepted(), (int)s->acActivated(), (int)s->acEdited());
    s.key(K::Key_A, K::ControlModifier);
    s.type("b");
    s.frames(20);
    s.key(K::Key_Escape);
    s.frames(20);
    printf("PROBE  typed b, Escape: text='%s' open=%d\n", s->acText().c_str(), (int)s->acOpen());
    s.type("a");
    s.frames(20);
    s.key(K::Key_Tab);
    s.frames(20);
    printf("PROBE  typed a (ba), Tab: text='%s' open=%d finished=%d\n", s->acText().c_str(), (int)s->acOpen(),
           (int)s->acFinished());
    s.call_with([](P& p, const dil::Ctx& c) { p.fn_setAc(c, "ch"); });
    s.frames(20);
    printf("PROBE  text set to ch from code, not focused: open=%d count=%d\n", (int)s->acOpen(), (int)s->acCount());
}

// Return in a field with a button beside it: does anything click?
DIL_TEST(Text, mouse_selection)
{
    S s(opts());
    s.frames(3);
    focus(s, 0);
    s.type("Some words to select");
    dil::Rect r = s.find("#tf").rect();
    Pt p{r.x + 60.0f, r.y + r.h * 0.5f};
    click(s, p);
    click(s, p);
    printf("PROBE double click on a word: selected='%s'\n", s->tfSel().c_str());
    click(s, p);
    printf("PROBE  a third click: selected='%s'\n", s->tfSel().c_str());
    s.mouse_drag(r.x + 20.0f, r.y + r.h * 0.5f, r.x + 120.0f, r.y + r.h * 0.5f);
    printf("PROBE  mouse dragged across: selected='%s'\n", s->tfSel().c_str());
    s.key(K::Key_Left, K::ShiftModifier | K::ControlModifier);
    printf("PROBE  Ctrl+Shift+Left: selected='%s'\n", s->tfSel().c_str());
    dil::Rect o = s.find("#ro").rect();
    s.mouse_drag(o.x + 20.0f, o.y + o.h * 0.5f, o.x + 120.0f, o.y + o.h * 0.5f);
    printf("PROBE read only field, mouse dragged across: selected='%s' focus=%d; the first field's selection now='%s'\n",
           s->roSel().c_str(), (int)s->roFocus(), s->tfSel().c_str());
}

// The same drag on a field that does not have the focus yet.
DIL_TEST(Text, mouse_selection_unfocused)
{
    const char* sels[] = {"#tf", "#ro", "#ta"};
    for (const char* sel : sels)
    {
        S s(opts());
        s.frames(3);
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_setTf(c, "Read only words"); p.fn_setTa(c, "Read only words"); });
        s.frames(3);
        dil::Rect r = s.find(sel).rect();
        const float y = sel[1] == 't' && sel[2] == 'a' ? r.y + 28.0f : r.y + r.h * 0.5f;
        s.mouse_drag(r.x + 20.0f, y, r.x + 120.0f, y);
        printf("PROBE unfocused %s, mouse dragged 20..120: tf='%s' ro='%s' ta='%s'\n", sel, s->tfSel().c_str(),
               s->roSel().c_str(), s->taSel().c_str());
        s.mouse_drag(r.x + 20.0f, y, r.x + 120.0f, y);
        printf("PROBE  the same drag again, focused now: tf='%s' ro='%s' ta='%s'\n", s->tfSel().c_str(), s->roSel().c_str(),
               s->taSel().c_str());
        char name[64];
        snprintf(name, sizeof name, "drag-select-%s", sel + 1);
        shot(s, name);
    }
}

// A double click in one field, then a drag in another: at once, and a second later.
DIL_TEST(Text, mouse_selection_after_a_double_click_elsewhere)
{
    for (int wait = 0; wait < 2; ++wait)
    {
        S s(opts());
        s.frames(3);
        s.call_with([](P& p, const dil::Ctx& c) { p.fn_setTf(c, "Some words to select"); });
        s.frames(3);
        dil::Rect r = s.find("#tf").rect();
        Pt p{r.x + 60.0f, r.y + r.h * 0.5f};
        click(s, p);
        click(s, p);
        if (wait)
            s.idle(1000);
        dil::Rect o = s.find("#ro").rect();
        s.mouse_drag(o.x + 20.0f, o.y + o.h * 0.5f, o.x + 120.0f, o.y + o.h * 0.5f);
        printf("PROBE double click in one field, %s a drag in another: selected='%s' (alone it selects 'ead only wo')\n",
               wait ? "a second later" : "then at once", s->roSel().c_str());
    }
}
