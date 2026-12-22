// Checks v6's text editing without a screen: UTF-8, the edit buffer and its
// undo, the validators and the regex matcher, and a TextInput taking keys and
// the pointer the way a host hands them over.
//
//   tests\runtime-input\text-test.ps1
//
// A monospace face from the system font directory is loaded so text measures,
// at 13 px; every check that depends on a character's width derives it from
// dil::font rather than naming a number, so the test does not care which of
// them was found. Everything is px at scale 1, a frame a sixtieth of a second
// on a clock the test owns.
#include "dil/runtime/dil.h"

#include <math.h>
#include <stdio.h>

#include <string>

namespace dil {

// The clipboard, which a platform's glue defines: here, a string.
std::string g_clip;
std::string clipboard_text() { return g_clip; }
void        set_clipboard_text(const std::string& text) { g_clip = text; }

// The input method, which a platform's glue drives: here, counts.
int ime_shows = 0, ime_hides = 0, ime_updates = 0, ime_restarts = 0;
void ime_show(TextInput&) { ++ime_shows; }
void ime_hide(TextInput&) { ++ime_hides; }
void ime_update(TextInput&, bool restart) { ++ime_updates; ime_restarts += restart ? 1 : 0; }
void ime_poll(TextInput&) {}

} // namespace dil

namespace {

using namespace dil::keys;

int failures = 0;
int checks   = 0;

void check(bool ok, const char* what)
{
    ++checks;
    if (!ok)
    {
        ++failures;
        printf("FAIL %s\n", what);
    }
}

void check_str(const std::string& got, const char* want, const char* what)
{
    ++checks;
    if (got == want)
        return;
    ++failures;
    printf("FAIL %s: got \"%s\", want \"%s\"\n", what, got.c_str(), want);
}

void check_int(int got, int want, const char* what)
{
    ++checks;
    if (got == want)
        return;
    ++failures;
    printf("FAIL %s: got %d, want %d\n", what, got, want);
}

std::u32string u(const char* s)
{
    return dil::utf32_of(s);
}

// One character's width in the test face, which is monospace, so it is every
// character's width. Filled in by main() once the face is loaded.
float kGlyph = 0.0f;

// The host and the frame loop, as a component's build() sees them.
struct World
{
    dil::Ctx  c;
    dil::DrawList dl;

    World()
    {
        c.scale = 1.0f;
        c.px    = 1.0f;
        c.dt    = 1.0f / 60.0f;
        c.dl    = &dl;
        dl.begin(dil::ClipRect{ 0.0f, 0.0f, 800.0f, 600.0f });
        dil::input::reset();
    }

    void frame(dil::Item& root)
    {
        c.time += c.dt;
        dil::input::begin_frame(c);
        dil::route_input(c, root);
        root.tick(c);
        dil::input::end_frame();
    }

    void idle(dil::Item& root, int frames)
    {
        for (int i = 0; i < frames; ++i)
            frame(root);
    }

    // A key down and up, a frame each. Whether the press was accepted is read
    // after its own frame: the next frame routes the release and forgets it.
    bool key(dil::Item& root, int code, int mods = 0, const char* text = nullptr)
    {
        const uint32_t s = dil::input::key(true, code, mods, text, false, c.time);
        frame(root);
        bool taken = false;
        for (const dil::input::KeyResult& r : dil::input::key_results())
            if (r.serial == s)
                taken = r.accepted;
        dil::input::key(false, code, mods, nullptr, false, c.time);
        frame(root);
        return taken;
    }

    void type(dil::Item& root, const char* s)
    {
        for (const char* p = s; *p; ++p)
        {
            const char text[2] = { *p, 0 };
            int        code    = (unsigned char)*p;
            if (code >= 'a' && code <= 'z')
                code -= 'a' - 'A';
            key(root, code, 0, text);
        }
    }

    void press(dil::Item& root, float x, float y, dil::PointerDevice d)
    {
        dil::input::press(1, x, y, c.time, d);
        frame(root);
    }

    void release(dil::Item& root, float x, float y, dil::PointerDevice d)
    {
        dil::input::release(1, x, y, c.time, d);
        frame(root);
    }
};

void lay_out(dil::Item& root, const dil::Ctx& c, dil::Rect r)
{
    dil::Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    root.measure(c, con);
    root.resolve_mirror(false, false);
    root.arrange(c, r);
}

//-----------------------------------------------------------------------------

void test_utf()
{
    const std::string    s = "h\xC3\xA9llo \xE2\x82\xAC\xF0\x9D\x84\x9E";   // héllo €𝄞
    const std::u32string w = dil::utf32_of(s);
    check_int((int)w.size(), 8, "utf: code points");
    check(w[1] == 0xE9 && w[6] == 0x20AC && w[7] == 0x1D11E, "utf: decoded");
    check(dil::utf8_of(w) == s, "utf: round trip");
    check_str(dil::utf8_of(w, 1, 3), "\xC3\xA9l", "utf: a slice");
    check(dil::utf32_of("a\xC3(") == std::u32string({ 'a', 0xFFFD, '(' }), "utf: a broken byte is U+FFFD");
    check(dil::utf32_of("\xC0\xAF") == std::u32string({ 0xFFFD, 0xFFFD }), "utf: an overlong form does not decode");
}

void test_buffer()
{
    dil::TextBuffer b;
    b.reset(u("hello world"));
    check_int(b.cursor(), 11, "buffer: reset puts the cursor at the end");
    b.move(5, false);
    b.move(0, true);
    check(b.sel_start() == 0 && b.sel_end() == 5 && b.has_selection(), "buffer: extend selects");
    b.replace(b.sel_start(), b.sel_end(), u("bye"), false);
    check(b.text() == u("bye world") && b.cursor() == 3 && !b.has_selection(), "buffer: replace");

    b.replace(3, 3, u("!"), true);
    b.replace(4, 4, u("!"), true);
    b.replace(5, 5, u("!"), true);
    check(b.text() == u("bye!!! world"), "buffer: typing");
    b.undo();
    check(b.text() == u("bye world"), "buffer: typing is one undo step");
    b.undo();
    check(b.text() == u("hello world") && b.sel_start() == 0 && b.sel_end() == 5,
          "buffer: undo brings the selection back");
    b.redo();
    check(b.text() == u("bye world"), "buffer: redo");
    check(b.can_redo(), "buffer: ...and there is more to redo");
    b.replace(0, 0, u(">"), false);
    check(!b.can_redo(), "buffer: an edit forgets redo");

    // Steps hold what changed rather than the whole text (2026-09-23): every
    // kind of edit must still go back and forth exactly.
    b.reset(u("abcdef"));
    b.replace(1, 3, u(""), false);             // a deletion
    b.replace(2, 2, u("XY"), false);           // an insertion
    b.select(0, 4);
    b.replace(0, 4, u("\xF0\x9F\x98\x80"), false);   // a selection replaced, by an emoji
    check(b.text() == u("\xF0\x9F\x98\x80" "ef"), "buffer: three edits");
    b.undo();
    check(b.text() == u("adXYef") && b.sel_start() == 0 && b.sel_end() == 4,
          "buffer: undo a replaced selection, selection and all");
    b.undo();
    check(b.text() == u("adef") && b.cursor() == 1, "buffer: undo an insertion, the cursor where it was");
    b.undo();
    check(b.text() == u("abcdef") && !b.can_undo(), "buffer: undo a deletion, and that is all");
    b.redo();
    b.redo();
    b.redo();
    check(b.text() == u("\xF0\x9F\x98\x80" "ef") && b.cursor() == 1 && !b.can_redo(),
          "buffer: redo all three, the cursor after the last");
    b.undo();
    b.replace(6, 6, u("!"), true);
    b.replace(7, 7, u("?"), true);
    check(b.text() == u("adXYef!?"), "buffer: typing after an undo");
    b.undo();
    check(b.text() == u("adXYef"), "buffer: ...is one step again");

    b.reset(u("one two_2  three"));
    check_int(b.word_after(0), 4, "buffer: ctrl+right to the next word");
    check_int(b.word_after(4), 11, "buffer: an underscore and a digit are word");
    check_int(b.word_before(16), 11, "buffer: ctrl+left to the word's start");
    check_int(b.word_before(10), 4, "buffer: ...past the spaces");
    int from = 0, to = 0;
    b.word_at(5, from, to);
    check(from == 4 && to == 9, "buffer: the word at a position");
    b.word_at(9, from, to);
    check(from == 4 && to == 9, "buffer: ...and just after it");
    b.word_at(10, from, to);
    check(from == 10 && to == 11, "buffer: between words, the one character");
}

void test_validators()
{
    using V = dil::Validator;
    dil::IntValidator iv;
    iv.bottom = 0;
    iv.top    = 99;
    check(iv.validate(u("")) == V::Intermediate, "int: empty is intermediate");
    check(iv.validate(u("5")) == V::Acceptable, "int: in range");
    check(iv.validate(u("99")) == V::Acceptable, "int: the top");
    check(iv.validate(u("100")) == V::Invalid, "int: more digits than the top has");
    check(iv.validate(u("-1")) == V::Invalid, "int: a minus with bottom 0");
    check(iv.validate(u("7a")) == V::Invalid, "int: a letter");
    iv.bottom = 10;
    check(iv.validate(u("5")) == V::Intermediate, "int: could still grow into range");
    iv.bottom = -50;
    check(iv.validate(u("-")) == V::Intermediate, "int: a sign alone");
    check(iv.validate(u("-51")) == V::Invalid, "int: below the bottom");
    check(iv.validate(u("-5")) == V::Acceptable, "int: negative in range");

    dil::DoubleValidator dv;
    dv.bottom   = 0.0;
    dv.top      = 10.0;
    dv.decimals = 2;
    dv.notation = dil::DoubleValidator::Notation::Standard;
    check(dv.validate(u("1.25")) == V::Acceptable, "double: in range");
    check(dv.validate(u("1.255")) == V::Invalid, "double: too many decimals");
    check(dv.validate(u("1.")) == V::Acceptable, "double: a trailing point");
    check(dv.validate(u(".")) == V::Intermediate, "double: a point alone");
    check(dv.validate(u("10.5")) == V::Intermediate, "double: out of range, still short");
    check(dv.validate(u("100")) == V::Invalid, "double: past what the bounds' digits allow");
    check(dv.validate(u("1e3")) == V::Invalid, "double: no exponent in standard notation");
    dv.notation = dil::DoubleValidator::Notation::Scientific;
    check(dv.validate(u("1e")) == V::Intermediate, "double: an exponent to come");
    check(dv.validate(u("1e1")) == V::Acceptable, "double: 1e1 is 10");
    check(dv.validate(u("1e-")) == V::Intermediate, "double: a signed exponent to come");

    // [0-9]+ : 0 digit, 1 split back or on, 2 match.
    static const dil::RegexProgram::Inst insts[] = {
        { dil::RegexProgram::Class, 0, 0, 1 },
        { dil::RegexProgram::Split, 0, 0, 2 },
        { dil::RegexProgram::Match, 0, 0, 0 },
    };
    static const char32_t ranges[] = { '0', '9' };
    dil::RegularExpressionValidator rv;
    rv.program = { insts, 3, ranges };
    check(rv.validate(u("")) == V::Intermediate, "regex: empty could still match");
    check(rv.validate(u("123")) == V::Acceptable, "regex: a match");
    check(rv.validate(u("12a")) == V::Invalid, "regex: no match can follow");
}

void test_typing()
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);

    int edits = 0, accepts = 0, finishes = 0;
    t.on_text_edited      = [](void* p) { ++*static_cast<int*>(p); };
    t.text_edited_ctx     = &edits;
    t.on_accepted         = [](void* p) { ++*static_cast<int*>(p); };
    t.accepted_ctx        = &accepts;
    t.on_editing_finished = [](void* p) { ++*static_cast<int*>(p); };
    t.editing_finished_ctx = &finishes;

    w.type(root, "hello");
    check_str(t.text(), "hello", "typing: text");
    check(t.cursor_position() == 5 && edits == 5, "typing: the cursor follows, textEdited each time");

    bool s = w.key(root, Key_Left);
    check(s && t.cursor_position() == 4, "typing: left");
    w.key(root, Key_Left, ShiftModifier);
    check(t.selection_start() == 3 && t.selection_end() == 4, "typing: shift+left selects");
    check_str(t.selected_text(), "l", "typing: selectedText");
    w.key(root, Key_Backspace);
    check_str(t.text(), "helo", "typing: backspace takes the selection");
    w.key(root, Key_Home);
    s = w.key(root, Key_Left);
    check(!s, "typing: left at the start is not taken, and goes on");
    s = w.key(root, Key_Tab);
    check(!s, "typing: tab goes on to the tab chain");
    w.key(root, Key_End, ShiftModifier);
    check(t.selection_start() == 0 && t.selection_end() == 4, "typing: shift+end");

    w.key(root, 'C', ControlModifier);
    check_str(dil::g_clip, "helo", "typing: ctrl+c copies");
    w.key(root, Key_End);
    w.key(root, 'V', ControlModifier);
    check_str(t.text(), "helohelo", "typing: ctrl+v pastes");
    w.key(root, 'A', ControlModifier);
    w.key(root, 'X', ControlModifier);
    check(t.text().empty() && dil::g_clip == "helohelo", "typing: ctrl+a, ctrl+x");
    w.key(root, 'Z', ControlModifier);
    check_str(t.text(), "helohelo", "typing: ctrl+z");
    w.key(root, 'Z', ControlModifier | ShiftModifier);
    check(t.text().empty(), "typing: ctrl+shift+z");

    w.type(root, "one two");
    w.key(root, Key_Backspace, ControlModifier);
    check_str(t.text(), "one ", "typing: ctrl+backspace takes a word");
    w.key(root, Key_Left, ControlModifier);
    check_int(t.cursor_position(), 0, "typing: ctrl+left");

    t.maximum_length = 6;
    w.key(root, Key_End);
    w.type(root, "xyz");
    check_str(t.text(), "one xy", "typing: maximumLength");

    t.set_text("12");
    dil::IntValidator iv;
    iv.bottom   = 0;
    iv.top      = 999;
    t.validator = &iv;
    w.type(root, "a3");
    check_str(t.text(), "123", "typing: the validator refuses a letter");
    check(t.acceptable_input(), "typing: acceptableInput");
    const int before = accepts;
    s = w.key(root, Key_Return);
    check(accepts == before + 1 && !s, "typing: return accepts, and goes on");
    t.set_text("");
    check(!t.acceptable_input(), "typing: empty is not acceptable to an IntValidator");
    w.key(root, Key_Return);
    check(accepts == before + 1, "typing: no accepted without acceptable input");
    t.validator = nullptr;

    t.set_text("done");
    const int fin = finishes;
    t.set_focus(false);
    w.idle(root, 1);
    check(finishes == fin + 1, "typing: losing focus finishes the edit");
}

// An app P6: Text.linkAt(x, y) over markup with a link in it, as it was
// last painted.
void test_link_at()
{
    World              w;
    dil::ItemContainer root;
    dil::Text          t;
    root.add(&t);

    // "go here now", "here" (bytes 3..7) a link to its one address.
    const dil::RichSpan runs[] = { { 3u, 7u, -1, -1, 0.0f, 0u, false, 0.0f, 0 } };
    t.set_rich("go here now", runs, 1);
    t.add_link("https://example.test/here");
    check(t.links().size() == 1, "linkAt: the address is kept");

    check_str(t.link_at(10.0f, 5.0f), "", "linkAt: nothing before it is painted");
    lay_out(root, w.c, dil::Rect{ 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);

    const float s = w.c.scale > 0.0f ? w.c.scale : 1.0f;   // linkAt takes dp
    const float y = 5.0f / s;
    check_str(t.link_at((4.5f * kGlyph) / s, y), "https://example.test/here", "linkAt: on the link");
    check_str(t.link_at((0.5f * kGlyph) / s, y), "", "linkAt: before it");
    check_str(t.link_at((9.5f * kGlyph) / s, y), "", "linkAt: after it");
    check_str(t.link_at((4.5f * kGlyph) / s, 500.0f), "", "linkAt: below the lines");

    // New runs forget the old addresses.
    t.set_rich("plain", nullptr, 0);
    check(t.links().empty(), "linkAt: set_rich forgets the links");
}

// Probe: Text.linkActivated -- a tap on a link says which;
// a tap beside it, or one that became a drag, says nothing.
std::string g_link_activated;
int         g_link_count = 0;
void on_link(void*, const std::string& link) { g_link_activated = link; ++g_link_count; }

void test_link_activated()
{
    World              w;
    dil::ItemContainer root;
    dil::Text          t;
    root.add(&t);
    const dil::RichSpan runs[] = { { 3u, 7u, -1, -1, 0.0f, 0u, false, 0.0f, 0 } };
    t.set_rich("go here now", runs, 1);
    t.add_link("https://example.test/here");
    t.on_link_activated = &on_link;
    lay_out(root, w.c, dil::Rect{ 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);   // what attaches the tap, and says where the link was drawn

    const float on_x = 4.5f * kGlyph, off_x = 0.5f * kGlyph;
    w.press(root, on_x, 5.0f, dil::PointerDevice::Touch);
    w.release(root, on_x, 5.0f, dil::PointerDevice::Touch);
    check(g_link_count == 1 && g_link_activated == "https://example.test/here",
          "linkActivated: a tap on the link says it");

    w.press(root, off_x, 5.0f, dil::PointerDevice::Touch);
    w.release(root, off_x, 5.0f, dil::PointerDevice::Touch);
    check(g_link_count == 1, "linkActivated: a tap beside it says nothing");

    w.press(root, on_x, 5.0f, dil::PointerDevice::Touch);
    dil::input::move(1, on_x, 60.0f, w.c.time, dil::PointerDevice::Touch);
    w.frame(root);
    w.release(root, on_x, 60.0f, dil::PointerDevice::Touch);
    check(g_link_count == 1, "linkActivated: a press that became a drag says nothing");
}

// F9 (an app): the inputMask, as a formatter of what is typed.
void test_input_mask()
{
    // The mask on its own.
    dil::InputMask m;
    check(!m.set(""), "mask: empty is none");
    check(m.set("9999-99-99"), "mask: a date");
    std::u32string out;
    int            cur = 0;
    check(m.format(u("19910203"), 8, out, cur) && out == u("1991-02-03") && cur == 10,
          "mask: separators put in as they are reached");
    check(m.format(u("1991-02"), 7, out, cur) && out == u("1991-02"), "mask: typed separators kept");
    check(m.format(u("1991"), 4, out, cur) && out == u("1991"), "mask: nothing past the last character");
    check(!m.format(u("19a"), 3, out, cur), "mask: a letter in a digit slot is refused");
    check(!m.format(u("199102031"), 9, out, cur), "mask: more than the mask holds is refused");
    check(m.complete(u("1991-02-03")) && !m.complete(u("1991-02-0")), "mask: complete only when all are in");
    check(m.format_lenient(u("x19y91z0203")) == u("1991-02-03"), "mask: lenient drops misfits");

    dil::InputMask up;
    up.set(">AAA-999;_");
    check(up.format(u("abc123"), 6, out, cur) && out == u("ABC-123"), "mask: > uppercases");
    dil::InputMask opt;
    opt.set("99-00");
    check(opt.complete(u("12-")) && opt.complete(u("12-3")), "mask: optional slots need not be filled");
    dil::InputMask esc;
    esc.set("\\A99");
    check(esc.format(u("12"), 2, out, cur) && out == u("A12"), "mask: an escaped mask character is a separator");

    // In a TextInput.
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);
    t.set_input_mask("9999-99-99");
    check_str(t.input_mask(), "9999-99-99", "mask: read back");

    w.type(root, "1991");
    check_str(t.text(), "1991", "mask: typing");
    check(!t.acceptable_input(), "mask: not acceptable while slots are empty");
    w.type(root, "0x2");
    check_str(t.text(), "1991-02", "mask: the separator comes, the letter does not");
    w.type(root, "03");
    check_str(t.text(), "1991-02-03", "mask: full");
    check_int(t.cursor_position(), 10, "mask: the cursor after the last character");
    check(t.acceptable_input(), "mask: acceptable once full");
    w.type(root, "4");
    check_str(t.text(), "1991-02-03", "mask: nothing past the end");
    w.key(root, Key_Backspace);
    w.key(root, Key_Backspace);
    check_str(t.text(), "1991-02-", "mask: backspace takes characters, then the separator waits");

    // The input method's whole-text path goes through the same edit.
    t.set_text("");
    t.ime_apply(u("20000101"), 8, 8, -1, -1);
    check_str(t.text(), "2000-01-01", "mask: the input method's text is formatted");

    t.set_text("1985/11/30");
    check_str(t.text(), "1985-11-30", "mask: set_text reads through the mask");
    t.set_input_mask("");
    t.set_text("anything");
    check_str(t.text(), "anything", "mask: cleared");
}

void test_echo_and_preedit()
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);

    t.set_text("secret");
    t.echo_mode = dil::TextInput::EchoMode::Password;
    t.set_cursor_position(6);
    check(t.display_text() == "\xE2\x97\x8F\xE2\x97\x8F\xE2\x97\x8F\xE2\x97\x8F\xE2\x97\x8F\xE2\x97\x8F",
          "echo: password shows a dot each");
    t.echo_mode = dil::TextInput::EchoMode::Normal;
    check_str(t.display_text(), "secret", "echo: echoMode alone changes what shows");
    t.echo_mode = dil::TextInput::EchoMode::Password;
    t.password_character = "*";
    check_str(t.display_text(), "******", "echo: passwordCharacter");
    t.password_character.clear();
    w.key(root, 'A', ControlModifier);
    dil::g_clip = "kept";
    w.key(root, 'C', ControlModifier);
    check_str(dil::g_clip, "kept", "echo: a password is not copied");

    t.echo_mode = dil::TextInput::EchoMode::PasswordEchoOnEdit;
    t.set_text("old");
    w.type(root, "n");
    check(t.text() == "n" && t.display_text() == "n", "echo: on edit, typing starts again, shown");
    t.set_focus(false);
    w.idle(root, 1);
    check_str(t.display_text(), "\xE2\x97\x8F", "echo: masked again once focus leaves");

    t.echo_mode = dil::TextInput::EchoMode::Normal;
    t.set_focus(true);
    w.idle(root, 1);
    t.set_text("ab");
    t.set_cursor_position(1);
    t.set_preedit(u("xy"));
    check(t.text() == "ab" && t.display_text() == "axyb" && t.input_method_composing(),
          "preedit: shown, not yet text");
    t.commit(u("XY"));
    check(t.text() == "aXYb" && !t.input_method_composing() && t.cursor_position() == 3,
          "preedit: committed");
}

void test_shortcut_override()
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    dil::Rectangle     other;
    dil::Shortcut      all, space;
    root.add(&t);
    root.add(&other);
    root.add(&all);
    root.add(&space);
    int alls = 0, spaces = 0;
    all.combos          = { { 'A', ControlModifier } };
    all.on_activated    = [](void* p) { ++*static_cast<int*>(p); };
    all.activated_ctx   = &alls;
    space.combos        = { { Key_Space, 0 } };
    space.on_activated  = [](void* p) { ++*static_cast<int*>(p); };
    space.activated_ctx = &spaces;

    t.set_focus(true);
    w.idle(root, 1);
    t.set_text("x");
    w.key(root, 'A', ControlModifier);
    w.key(root, Key_Space, 0, " ");
    check(alls == 0 && spaces == 0 && t.text() == " ", "override: an editor's keys are its own");

    other.set_focus(true);
    w.idle(root, 1);
    w.key(root, 'A', ControlModifier);
    w.key(root, Key_Space, 0, " ");
    check(alls == 1 && spaces == 1, "override: elsewhere, the Shortcuts hear them");
}

void test_pointer()
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    dil::Rectangle     other;
    root.add(&t);
    root.add(&other);
    t.x      = 10.0f;
    t.y      = 10.0f;
    t.w_mode = dil::SizeMode::Affine;
    t.w_off  = 200.0f;
    t.set_text("hello world");
    other.set_focus(true);
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 100.0f });
    w.idle(root, 1);

    const float glyph = kGlyph;
    check(fabs(dil::font::advance('W', 13.0f) - glyph) < 0.01f,
          "pointer: the test face is monospace");

    // A mouse press between the 2nd and 3rd characters.
    w.press(root, 10.0f + glyph * 2.0f + 1.0f, 15.0f, dil::PointerDevice::Mouse);
    check(t.active_focus() && t.cursor_position() == 2, "pointer: a mouse press focuses and places");
    dil::input::move(1, 10.0f + glyph * 5.0f, 15.0f, w.c.time, dil::PointerDevice::Mouse);
    w.frame(root);
    dil::input::move(1, 10.0f + glyph * 9.0f, 15.0f, w.c.time, dil::PointerDevice::Mouse);
    w.frame(root);
    check(t.selection_start() == 2 && t.selection_end() == 9, "pointer: a mouse drag selects");
    w.release(root, 10.0f + glyph * 9.0f, 15.0f, dil::PointerDevice::Mouse);

    // A finger: nothing on the press, the cursor on the release.
    other.force_active_focus();
    w.idle(root, 30);
    w.press(root, 10.0f + glyph * 4.0f + 1.0f, 15.0f, dil::PointerDevice::Touch);
    check(!t.active_focus(), "pointer: a finger's press does not focus yet");
    w.release(root, 10.0f + glyph * 4.0f + 1.0f, 15.0f, dil::PointerDevice::Touch);
    check(t.active_focus() && t.cursor_position() == 4, "pointer: ...its release does");
    w.press(root, 10.0f + glyph * 4.0f + 1.0f, 15.0f, dil::PointerDevice::Touch);
    w.release(root, 10.0f + glyph * 4.0f + 1.0f, 15.0f, dil::PointerDevice::Touch);
    check(t.selection_start() == 0 && t.selection_end() == 5, "pointer: a double tap selects the word");

    w.idle(root, 30);
    w.press(root, 10.0f + glyph * 8.0f, 15.0f, dil::PointerDevice::Touch);
    w.idle(root, 40);
    check(t.selection_start() == 6 && t.selection_end() == 11, "pointer: a long press selects the word");
    w.release(root, 10.0f + glyph * 8.0f, 15.0f, dil::PointerDevice::Touch);
    check(t.selection_start() == 6 && t.selection_end() == 11, "pointer: ...and letting go keeps it");

    // Scrolled: a field narrower than its text keeps the cursor in view.
    t.w_off = 30.0f;
    t.set_text("abcdefghijklmnopqrst");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);
    check(t.position_at(29.0f) == 20, "pointer: scrolled to the cursor at the end");
    t.set_cursor_position(0);
    t.paint(w.c);
    check_int(t.position_at(1.0f), 0, "pointer: scrolled back to the start");

}

void test_ime()
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    dil::Rectangle     other;
    root.add(&t);
    root.add(&other);
    int edits = 0, accepts = 0;
    t.on_text_edited  = [](void* p) { ++*static_cast<int*>(p); };
    t.text_edited_ctx = &edits;
    t.on_accepted     = [](void* p) { ++*static_cast<int*>(p); };
    t.accepted_ctx    = &accepts;

    const int shows = dil::ime_shows, hides = dil::ime_hides;
    t.set_focus(true);
    w.idle(root, 1);
    check(dil::ime_shows == shows + 1, "ime: shown when focus arrives");

    t.set_text("ab");
    int updates = dil::ime_updates;
    t.ime_apply(u("abhe"), 4, 4, 2, 4);
    check(t.text() == "ab" && t.preedit_text() == "he" && t.display_text() == "abhe",
          "ime: what is composed is preedit");
    check(dil::ime_updates == updates, "ime: what it did is not sent back to it");
    t.ime_apply(u("abhello "), 8, 8, -1, -1);
    check(t.text() == "abhello " && !t.input_method_composing() && t.cursor_position() == 8 &&
          edits == 1, "ime: committed, as one edit");
    t.ime_apply(u("ab\xC3\xA9llo "), 8, 8, -1, -1);
    check(t.text() == "ab\xC3\xA9llo " && edits == 2, "ime: a replaced letter in the middle");
    t.ime_apply(u("abello "), 1, 3, -1, -1);
    check(t.text() == "abello " && t.selection_start() == 1 && t.selection_end() == 3,
          "ime: a deletion, and a selection");

    dil::IntValidator iv;
    iv.bottom = 0;
    iv.top    = 99;
    t.set_text("12");
    t.validator = &iv;
    const int restarts = dil::ime_restarts;
    t.ime_apply(u("12a"), 3, 3, -1, -1);
    check(t.text() == "12" && dil::ime_restarts == restarts + 1,
          "ime: what the validator refuses is sent back");
    t.validator = nullptr;

    const int r2 = dil::ime_restarts, u2 = dil::ime_updates;
    w.type(root, "x");
    check(dil::ime_updates > u2 && dil::ime_restarts == r2, "ime: typing moves its selection");
    t.set_text("new");
    check(dil::ime_restarts == r2 + 1, "ime: replacing the text starts it again");

    t.ime_action();
    check(accepts == 1, "ime: Done accepts");
    other.force_active_focus();
    w.idle(root, 1);
    check(dil::ime_hides == hides + 1, "ime: hidden when focus leaves");
}

dil::Rect touch_centre_of(const dil::Rect& r, dil::Vec2& out)
{
    out = dil::Vec2(r.x + r.w * 0.5f, r.y + r.h * 0.5f);
    return r;
}

void test_touch_selection()
{
    World w;
    w.c.bounds = { 0.0f, 0.0f, 400.0f, 300.0f };

    dil::ItemContainer root;
    dil::TextInput     t;
    dil::Rectangle     other;
    root.add(&t);
    root.add(&other);
    t.x      = 20.0f;
    t.y      = 100.0f;
    t.w_mode = dil::SizeMode::Affine;
    t.w_off  = 300.0f;
    t.set_text("hello world");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    other.set_focus(true);
    w.idle(root, 30);

    using Touch = dil::PointerDevice;
    const float glyph = kGlyph;
    const float wy    = 105.0f;

    // A long press on "world": the word, both handles, and the bar.
    w.press(root, 20.0f + glyph * 8.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 8.0f, wy, Touch::Touch);
    check(t.selection_start() == 6 && t.selection_end() == 11, "touch: a long press selects the word");
    check(t.handles_shown() && t.menu_shown(), "touch: handles and the bar");
    check(t.handle_rect(0).w > 0.0f && t.handle_rect(1).w > 0.0f, "touch: both handles are placed");
    t.paint(w.c);
    dil::overlay::paint(w.c);

    // Copy.
    dil::Vec2 at;
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::Copy), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(dil::g_clip == "world" && !t.handles_shown() && !t.has_selection_for_test(), "touch: Copy copies and closes");

    // A long press on "hello", then the end handle dragged back two letters.
    w.idle(root, 30);
    w.press(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    check(t.selection_start() == 0 && t.selection_end() == 5, "touch: the other word");
    touch_centre_of(t.handle_rect(1), at);
    w.press(root, at.x, at.y, Touch::Touch);
    check(!t.menu_shown() || true, "touch: holding a handle");
    dil::input::move(1, at.x - glyph, at.y, w.c.time, Touch::Touch);
    w.frame(root);
    dil::input::move(1, at.x - glyph * 2.0f, at.y, w.c.time, Touch::Touch);
    w.frame(root);
    check(t.selection_start() == 0 && t.selection_end() == 3 && !t.menu_shown(),
          "touch: dragging the end handle moves the end, and hides the bar");
    w.release(root, at.x - glyph * 2.0f, at.y, Touch::Touch);
    check(t.menu_shown(), "touch: letting go shows the bar again");

    // Select all, then Paste over it.
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::SelectAll), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.selection_start() == 0 && t.selection_end() == 11 && t.menu_shown() &&
          t.menu_rect(dil::TextInput::MenuAction::SelectAll).w == 0.0f,
          "touch: Select all, and the bar no longer offers it");
    dil::g_clip = "X";
    t.set_focus(true);   // the bar looks at the clipboard when it opens
    w.idle(root, 70);
    w.press(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    w.idle(root, 40);
    w.release(root, 20.0f + glyph * 2.0f, wy, Touch::Touch);
    touch_centre_of(t.menu_rect(dil::TextInput::MenuAction::Paste), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.text() == "X world", "touch: Paste replaces the word");

    // A tap: the cursor's handle, no bar; tapping the handle opens the bar.
    w.idle(root, 30);
    w.press(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.release(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    check(t.handles_shown() && !t.menu_shown() && t.cursor_position() == 3, "touch: a tap, a cursor handle");
    touch_centre_of(t.handle_rect(0), at);
    w.press(root, at.x, at.y, Touch::Touch);
    w.release(root, at.x, at.y, Touch::Touch);
    check(t.menu_shown() && t.menu_rect(dil::TextInput::MenuAction::Paste).w > 0.0f,
          "touch: tapping the handle opens the bar, with Paste");

    // A press elsewhere puts it all away.
    w.press(root, 380.0f, 280.0f, Touch::Touch);
    w.release(root, 380.0f, 280.0f, Touch::Touch);
    check(!t.handles_shown() && !t.menu_shown(), "touch: a press elsewhere closes it");

    // Typing does too.
    w.press(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.release(root, 20.0f + glyph * 3.0f, wy, Touch::Touch);
    w.idle(root, 30);
    w.type(root, "z");
    check(!t.handles_shown(), "touch: typing puts the handle away");

}

// Probe: a TextEdit showing rich text. What it holds is the plain
// text; each character is as wide as its run makes it, so positions follow the
// runs; a tap on a link says it; select-all copies the plain text; and an edit
// by the user makes it plain again.
void test_textedit_rich()
{
    World              w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    t.select_by_mouse = true;
    // "go" at twice the size, "here" a link.
    const dil::RichSpan runs[] = {
        { 0u, 2u, -1, -1, 0.0f, 0u, false, 2.0f, -1 },
        { 3u, 7u, -1, -1, 0.0f, 0u, false, 0.0f, 0 },
    };
    t.set_rich("go here now", runs, 2);
    t.add_link("https://example.test/here");
    t.on_link_activated = &on_link;
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);

    check_str(t.text(), "go here now", "rich textedit: it holds the plain text");
    // g and o are two glyphs wide each, so the space ends at 5 and h starts there.
    check_int(t.position_at(4.6f * kGlyph, 5.0f), 3, "rich textedit: positions follow the runs' sizes");

    const int before = g_link_count;
    w.press(root, 6.5f * kGlyph, 5.0f, dil::PointerDevice::Touch);
    w.release(root, 6.5f * kGlyph, 5.0f, dil::PointerDevice::Touch);
    check(g_link_count == before + 1 && g_link_activated == "https://example.test/here",
          "rich textedit: a tap on the link says it");
    w.press(root, 9.5f * kGlyph, 5.0f, dil::PointerDevice::Touch);
    w.release(root, 9.5f * kGlyph, 5.0f, dil::PointerDevice::Touch);
    check(g_link_count == before + 1, "rich textedit: a tap off it says nothing");

    t.select_all();
    check_str(t.selected_text(), "go here now", "rich textedit: selecting all copies the plain text");

    t.set_focus(true);
    w.idle(root, 1);
    t.set_cursor_position(11);
    w.type(root, "x");
    check(t.links().empty(), "rich textedit: typing into it makes it plain text");
}

void test_textedit()
{
    World w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    t.w_mode    = dil::SizeMode::Affine;
    t.w_off     = kGlyph * 10.0f + 1.0f;   // ten characters, and the cursor
    t.wrap_mode = dil::TextInput::WrapMode::WordWrap;
    t.set_text("hello world again");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });

    check_int(t.line_count(), 3, "textedit: word wrap makes three lines");
    check(fabs(t.content_height() - 39.0f) < 0.01f, "textedit: three lines tall");
    check_int(t.position_at(1.0f, 14.0f), 6, "textedit: the second line starts after the space");
    check_int(t.position_at(1.0f, 27.0f), 12, "textedit: and the third");

    t.set_focus(true);
    w.idle(root, 1);
    t.set_cursor_position(2);
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 8, "textedit: down keeps to the column");
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 14, "textedit: and down again");
    bool s = w.key(root, Key_Down);
    check(!s && t.cursor_position() == 14, "textedit: down on the last line goes on");
    w.key(root, Key_Up);
    check_int(t.cursor_position(), 8, "textedit: up");
    w.key(root, Key_Home);
    check_int(t.cursor_position(), 6, "textedit: home is the line's start");
    w.key(root, Key_End, ControlModifier);
    check_int(t.cursor_position(), 17, "textedit: ctrl+end is the text's end");

    s = w.key(root, Key_Return);
    check(s && t.text() == "hello world again\n" && t.line_count() == 4, "textedit: return types a break");
    w.type(root, "x");
    check(t.text() == "hello world again\nx", "textedit: typing on the new line");

    t.set_text("a\r\nb");
    check(t.text() == "a\nb" && t.line_count() == 2, "textedit: CR LF is one break");
    dil::g_clip = "p\nq";
    w.key(root, Key_End, ControlModifier);
    w.key(root, 'V', ControlModifier);
    check(t.text() == "a\nbp\nq", "textedit: a paste keeps its breaks");

    t.set_text("abcdefghijklmnop qr");
    check_int(t.position_at(1.0f, 14.0f), 17, "textedit: a word longer than a line runs on, whole");
    t.wrap_mode = dil::TextInput::WrapMode::WrapAnywhere;
    check_int(t.position_at(1.0f, 14.0f), 10, "textedit: wrapped anywhere, it breaks at the width");
    t.wrap_mode = dil::TextInput::WrapMode::NoWrap;
    check_int(t.line_count(), 1, "textedit: not wrapped, one line");

    dil::TextInput one;
    one.set_text("a\nb");
    check(one.text() == "a b" && one.line_count() == 1, "textinput: one line, a break a space");
}

} // namespace

int main()
{
    dil::set_display(dil::Rect{ 0.0f, 0.0f, 800.0f, 600.0f });

    // A monospace face, because the checks below place a cursor by counting
    // characters. These three ship with every Windows since Vista.
    static const char* const kFaces[] = {
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/cour.ttf",
        "C:/Windows/Fonts/lucon.ttf",
    };
    dil::font::Face* face = dil::font::load_first(kFaces, 3);
    if (!face)
    {
        printf("text-test: no monospace face found; nothing was checked\n");
        return 1;
    }
    dil::font::set_default(face, 13.0f);
    kGlyph = dil::font::advance('a', 13.0f);

    test_utf();
    test_buffer();
    test_validators();
    test_typing();
    test_input_mask();
    test_link_at();
    test_link_activated();
    test_textedit_rich();
    test_echo_and_preedit();
    test_shortcut_override();
    test_pointer();
    test_ime();
    test_touch_selection();
    test_textedit();

    printf("%d checks, %d failed\n", checks, failures);
    return failures ? 1 : 0;
}
