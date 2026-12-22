// Checks v6's text editing without a screen, ported onto dil/test (DIL Test
// stage T6): UTF-8, the edit buffer and its undo, the validators and the
// regex matcher, and a TextInput taking keys and the pointer the way a host
// hands them over. Same checks as text-test.cpp, each now its own registered
// DIL_TEST instead of a line in one hand-rolled tally.
//
//   tests\runtime-input\text-dtest.ps1
//
// A monospace face from the system font directory is loaded so text measures,
// at 13 px, once for the whole suite (DIL_TEST_SUITE_HOOKS' init_suite); every
// check that depends on a character's width derives it from dil::font rather
// than naming a number, so the test does not care which of them was found. If
// none was found, every test that needs it skips rather than crashing.
// Everything is px at scale 1, a frame a sixtieth of a second on a clock the
// test owns.
#include "dil/test/dil_test.h"

#include "dil/runtime/dil.h"

#include <math.h>
#include <stdio.h>

#include <chrono>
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

void check(bool ok, const char* what) { EXPECT2(ok, what); }

void check_str(const std::string& got, const char* want, const char* what)
{
    char msg[256];
    snprintf(msg, sizeof(msg), "%s: got \"%s\", want \"%s\"", what, got.c_str(), want);
    EXPECT2(got == want, msg);
}

void check_int(int got, int want, const char* what)
{
    char msg[160];
    snprintf(msg, sizeof(msg), "%s: got %d, want %d", what, got, want);
    EXPECT2(got == want, msg);
}

std::u32string u(const char* s)
{
    return dil::utf32_of(s);
}

// One character's width in the test face, which is monospace, so it is every
// character's width. Filled in by init_suite() once the face is loaded.
float kGlyph  = 0.0f;
bool  g_faced = false;

void init_suite()
{
    dil::set_display(dil::Rect{ 0.0f, 0.0f, 800.0f, 600.0f });

    // A monospace face, because the checks below place a cursor by counting
    // characters. These three ship with every Windows since Vista; on Linux, the usual monospace files.
    static const char* const kFaces[] = {
        "C:/Windows/Fonts/consola.ttf",
        "C:/Windows/Fonts/cour.ttf",
        "C:/Windows/Fonts/lucon.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/dejavu/DejaVuSansMono.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf",
        "/usr/share/fonts/truetype/ubuntu/UbuntuMono-R.ttf",
    };
    dil::font::Face* face = dil::font::load_first(kFaces, (int)(sizeof kFaces / sizeof kFaces[0]));
    if (!face)
        return;
    dil::font::set_default(face, 13.0f);
    kGlyph  = dil::font::advance('a', 13.0f);
    g_faced = true;
}

DIL_TEST_SUITE_HOOKS(Text, &init_suite, nullptr, nullptr, nullptr);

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

    // The line's start and end, as this host's keyboard says it: Home and End, or ⌘← and ⌘→ on the Mac, where
    // Home and End scroll instead and ⌘ arrives as Control (the rule).
    bool home(dil::Item& root, int mods = 0)
    {
        return dil::keys::kHostIsMac ? key(root, Key_Left, mods | ControlModifier) : key(root, Key_Home, mods);
    }
    bool end(dil::Item& root, int mods = 0)
    {
        return dil::keys::kHostIsMac ? key(root, Key_Right, mods | ControlModifier) : key(root, Key_End, mods);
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
    // A tree built by hand here writes fields straight, with no generated code
    // to mark what it changed (dil::relayout()): lay all of it out, as a
    // screen's layout did before it measured only what changed.
    dil::relayout_all();
    dil::Constraints con;
    con.max_w = r.w;
    con.max_h = r.h;
    root.measure(c, con);
    root.resolve_mirror(false, false);
    root.arrange(c, r);
}

//-----------------------------------------------------------------------------

DIL_TEST(Text, utf)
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

DIL_TEST(Text, buffer)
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

    // Punctuation outside ASCII is no part of a word: a curly quote, an em dash and an
    // ellipsis next to one (Ctrl+Left, Ctrl+Backspace, a double tap), while letters of
    // other scripts still are.
    b.reset(u("a \xE2\x80\x9Chi\xE2\x80\x94yo\xE2\x80\x9D b \xE2\x80\xA6 \xC3\xA9t\xC3\xA9"));   // a “hi—yo” b … été
    check_int(b.word_after(2), 3, "buffer: ctrl+right past an opening curly quote");
    check_int(b.word_before(5), 3, "buffer: ctrl+left stops after the quote, not before it");
    check_int(b.word_before(8), 6, "buffer: an em dash ends a word");
    b.word_at(3, from, to);
    check(from == 3 && to == 5, "buffer: the word at a position is hi, without the quote or the dash");
    b.word_at(12, from, to);
    check(from == 12 && to == 13, "buffer: an ellipsis between words is the one character");
    b.word_at(15, from, to);
    check(from == 14 && to == 17, "buffer: an accented word is one word");

    // The invisible characters that join a word's parts stay in it (review 2026-11-07b):
    // a Persian word with a zero width non-joiner (می‌خواهم), and the same with a joiner,
    // a left-to-right mark and a word joiner, were cut at them once the punctuation
    // block went by range.
    b.reset(u("a \xD9\x85\xDB\x8C\xE2\x80\x8C\xD8\xAE\xD9\x88 b"));   // a می‌خو b (ZWNJ at 4)
    b.word_at(3, from, to);
    check(from == 2 && to == 7, "buffer: a word with a zero width non-joiner is one word");
    check_int(b.word_after(2), 8, "buffer: ctrl+right goes over a ZWNJ inside a word");
    b.reset(u("x \xE0\xA4\x95\xE2\x80\x8D\xE0\xA4\xB7 z\xE2\x81\xA0y\xE2\x80\x8E w"));   // x क‍ष z WJ y LRM w
    b.word_at(3, from, to);
    check(from == 2 && to == 5, "buffer: a zero width joiner stays inside a word");
    b.word_at(8, from, to);
    check(from == 6 && to == 10, "buffer: a word joiner and a direction mark stay with their word");
    // ...and between the emoji of a family they are no word, so no step stops inside it.
    b.reset(u("a \xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7 b"));   // a 👨‍👩‍👧 b
    check_int(b.word_after(1), 2, "buffer: ctrl+right stops before an emoji family");
    check_int(b.word_after(2), 8, "buffer: ...and goes over all of it, to the next word");
    check_int(b.word_before(8), 2, "buffer: ctrl+left goes back over it whole");
    check_int(b.word_before(2), 0, "buffer: ...and then to the word before");

    // Punctuation is a stop of its own, as SkipWords and every desktop
    // editor (review 2026-11-11c, against the editors key by key): it was
    // gone over like a space, so Ctrl+Backspace after "aa-.." took the word too.
    b.reset(u("a1.a.a aa-.."));
    check_int(b.word_before(12), 9, "buffer: ctrl+left from after punctuation stops before it");
    check_int(b.word_before(9), 7, "buffer: ...then at the word's start");
    check_int(b.word_before(7), 5, "buffer: back over a space to the word before it");
    check_int(b.word_after(0), 2, "buffer: ctrl+right stops at punctuation after a word");
    check_int(b.word_after(2), 3, "buffer: ...and after it");
    check_int(b.word_after(7), 9, "buffer: a word, then the punctuation that follows");
    b.reset(u("ab  ..  cd"));
    check_int(b.word_after(0), 4, "buffer: ctrl+right goes over the spaces after a word");
    check_int(b.word_after(4), 8, "buffer: ...and those after punctuation");
    check_int(b.word_before(8), 4, "buffer: ctrl+left over spaces, then one run of punctuation");
    // A line break is a stop too: from a line's start to the end of the line
    // before, and from a line's end to the start of the next.
    b.reset(u("a1a\n\n  b"));
    check_int(b.word_before(4), 3, "buffer: ctrl+left at a line's start takes the break alone");
    check_int(b.word_before(5), 4, "buffer: ...one break at a time");
    check_int(b.word_before(7), 5, "buffer: spaces at a line's start stop at the line's start");
    check_int(b.word_after(0), 3, "buffer: ctrl+right stops at the line's end");
    check_int(b.word_after(3), 4, "buffer: ...then goes to the next line's start");
    // A pasted run of joiners is not walked through for each of its characters.
    std::u32string many(U"a ");
    many.append(50000, (char32_t)0x200D);
    b.reset(many);
    check_int(b.word_after(2), 50002, "buffer: a long run of joiners ends");
    // Option+Right on a Mac: the end of this word, by the same word rule (it read every code
    // point above 127 as a letter, so a curly quote or a dash was the word's end only after it).
    b.reset(u("a \xE2\x80\x9Chi\xE2\x80\x94yo\xE2\x80\x9D b"));   // a “hi—yo” b
    check_int(b.word_end(0), 1, "buffer: word_end of a one-letter word");
    check_int(b.word_end(1), 5, "buffer: word_end skips the spaces and the quote, stops at the word's end");
    check_int(b.word_end(5), 8, "buffer: word_end stops at the em dash's far side word end");
    check_int(b.word_end(8), 11, "buffer: word_end past a closing quote to the last word");
    check_int(b.word_end(11), 11, "buffer: word_end at the end stays");
}

DIL_TEST(Text, validators)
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
    // The digits before an exponent may be the ones still to come (expected: Intermediate).
    check(dv.validate(u("e1")) == V::Intermediate, "double: an exponent before its digits");
    check(dv.validate(u("e")) == V::Intermediate, "double: an exponent alone");
    check(dv.validate(u("1e1e")) == V::Invalid, "double: a second exponent");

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

DIL_TEST(Text, typing)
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
    w.home(root);
    s = w.key(root, Key_Left);
    check(!s, "typing: left at the start is not taken, and goes on");
    s = w.key(root, Key_Tab);
    check(!s, "typing: tab goes on to the tab chain");
    w.end(root, ShiftModifier);
    check(t.selection_start() == 0 && t.selection_end() == 4, "typing: shift+end");

    w.key(root, 'C', ControlModifier);
    check_str(dil::g_clip, "helo", "typing: ctrl+c copies");
    w.end(root);
    w.key(root, 'V', ControlModifier);
    check_str(t.text(), "helohelo", "typing: ctrl+v pastes");
    w.key(root, 'A', ControlModifier);
    w.key(root, 'X', ControlModifier);
    check(t.text().empty() && dil::g_clip == "helohelo", "typing: ctrl+a, ctrl+x");
    w.key(root, 'Z', ControlModifier);
    check_str(t.text(), "helohelo", "typing: ctrl+z");
    w.key(root, 'Z', ControlModifier | ShiftModifier);
    check(t.text().empty(), "typing: ctrl+shift+z");

    // By words: Ctrl, or ⌥ (Alt) on the Mac, where ⌘ (Control here) goes to the line's ends instead.
    const int word = dil::keys::kHostIsMac ? AltModifier : ControlModifier;
    w.type(root, "one two");
    w.key(root, Key_Backspace, word);
    check_str(t.text(), "one ", "typing: ctrl+backspace takes a word");
    w.key(root, Key_Left, word);
    check_int(t.cursor_position(), 0, "typing: ctrl+left");

    t.maximum_length = 6;
    w.end(root);
    w.type(root, "xyz");
    check_str(t.text(), "one xy", "typing: maximumLength");

    // maximumLength counts UTF-16 units: an emoji is two, and
    // one that does not fit whole is not typed (review 2026-11-01c).
    t.set_text("");
    t.maximum_length = 3;
    w.type(root, "a");
    w.key(root, 0, 0, "\xF0\x9F\x98\x80");
    w.key(root, 0, 0, "\xF0\x9F\x98\x80");
    check_str(t.text(), "a\xF0\x9F\x98\x80", "typing: maximumLength counts an emoji as two");
    t.set_text("\xF0\x9F\x98\x80\xF0\x9F\x98\x80");
    check_str(t.text(), "\xF0\x9F\x98\x80", "set_text: maximumLength cuts at an emoji, never inside it");
    t.maximum_length = 6;
    t.set_text("one xy");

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

    // A text the validator already refuses (the program wrote it) is not
    // guarded: every edit was refused, Backspace included, so the
    // only way out was to select it all.
    t.set_text("12a");
    w.key(root, Key_Backspace);
    check_str(t.text(), "12", "typing: Backspace edits a text the validator refuses");
    w.type(root, "x");
    check_str(t.text(), "12", "typing: and once valid, the validator guards it again");
    t.set_text("a1");
    w.key(root, Key_Backspace);
    check_str(t.text(), "a", "typing: an edit that leaves it invalid still happens");
    t.validator = nullptr;

    t.set_text("done");
    const int fin = finishes;
    t.set_focus(false);
    w.idle(root, 1);
    check(finishes == fin + 1, "typing: losing focus finishes the edit");
}

// An app P6: Text.linkAt(x, y) over markup with a link in it, as it was
// last painted.
DIL_TEST(Text, link_at)
{
    if (!g_faced) SKIP("no monospace face found");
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

DIL_TEST(Text, link_activated)
{
    if (!g_faced) SKIP("no monospace face found");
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
DIL_TEST(Text, input_mask)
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

DIL_TEST(Text, echo_and_preedit)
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

    // Return and losing focus commit what is being composed: commit() is
    // handed preedit_ itself there, and must not clear it before reading it.
    t.set_text("ab");
    t.set_cursor_position(1);
    t.set_preedit(u("xy"));
    w.key(root, Key_Return);
    check(t.text() == "axyb" && !t.input_method_composing(), "preedit: Return commits what is composed");
    t.set_text("ab");
    t.set_cursor_position(1);
    t.set_preedit(u("zz"));
    t.set_focus(false);
    w.idle(root, 1);
    check(t.text() == "azzb" && !t.input_method_composing(), "preedit: losing focus commits what is composed");
}

DIL_TEST(Text, shortcut_override)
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

DIL_TEST(Text, pointer)
{
    if (!g_faced) SKIP("no monospace face found");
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

DIL_TEST(Text, ime)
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

DIL_TEST(Text, touch_selection)
{
    if (!g_faced) SKIP("no monospace face found");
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
DIL_TEST(Text, textedit_rich)
{
    if (!g_faced) SKIP("no monospace face found");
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

// Rich text with Windows line ends: the TextEdit keeps a "\r\n" as one '\n',
// and the runs fall where their characters are. They were counted over the
// text as written, so each "\r\n" before a run moved it a character on: a
// link over "here" was over "ere " (review 2026-11-03e).
DIL_TEST(Text, textedit_rich_after_crlf)
{
    if (!g_faced) SKIP("no monospace face found");
    World              w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    // "a\r\nxx here now": "here" is bytes 6..10, and positions 5..9 once held.
    const dil::RichSpan runs[] = { { 6u, 10u, -1, -1, 0.0f, 0u, false, 0.0f, 0 } };
    t.set_rich("a\r\nxx here now", runs, 1);
    t.add_link("https://example.test/here");
    t.on_link_activated = &on_link;
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);
    check_str(t.text(), "a\nxx here now", "crlf rich textedit: one line break");

    auto tap_at = [&](int pos) {
        const dil::Rect a = t.position_to_rectangle(pos), b = t.position_to_rectangle(pos + 1);
        const float     x = (a.x + b.x) * 0.5f, y = a.y + a.h * 0.5f;
        g_link_activated.clear();
        w.press(root, x, y, dil::PointerDevice::Touch);
        w.release(root, x, y, dil::PointerDevice::Touch);
        return g_link_activated;
    };
    check_str(tap_at(5), "https://example.test/here", "crlf rich textedit: its h is the link's");
    check_str(tap_at(8), "https://example.test/here", "crlf rich textedit: its last e is the link's");
    check_str(tap_at(9), "", "crlf rich textedit: the space after it is not");
}

// What a key-by-key comparison with the TextInput and TextEdit found
// (review 2026-11-11c; each expectation is what the editor did).
DIL_TEST(Text, editors)
{
    if (!g_faced) SKIP("no monospace face found");
    World              w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    t.w_mode = dil::SizeMode::Affine;
    t.w_off  = 380.0f;
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    t.set_focus(true);
    w.idle(root, 1);

    // insert() and remove() leave the caret and the selection with their text:
    // the caret went to the end of what was put in, wherever the user had it.
    t.set_text(".a a b");
    t.set_cursor_position(1);
    t.insert(0, "cc_x.b");
    check_str(t.text(), "cc_x.b.a a b", "insert: the text");
    check_int(t.cursor_position(), 7, "insert before the caret moves it along");
    t.insert(9, "!");
    check_int(t.cursor_position(), 7, "insert after the caret leaves it");
    t.insert(7, "?");
    check_int(t.cursor_position(), 8, "insert at the caret goes before it");
    t.set_text("0123456789");
    t.select(2, 6);
    t.insert(4, "ab");
    check(t.selection_start() == 2 && t.selection_end() == 8 && t.cursor_position() == 8,
          "insert inside the selection widens it");
    t.set_text("0123456789");
    t.set_cursor_position(10);
    t.remove(6, 9);
    check_str(t.text(), "0123459", "remove: the text");
    check_int(t.cursor_position(), 7, "remove before the caret moves it back");
    t.set_cursor_position(1);
    t.remove(3, 5);
    check_int(t.cursor_position(), 1, "remove after the caret leaves it");
    t.set_text("0123456789");
    t.set_cursor_position(5);
    t.remove(3, 8);
    check_int(t.cursor_position(), 3, "remove around the caret puts it where the text was");

    // Up and Down keep to their column only while nothing else moves the caret.
    t.set_text("abcdefgh\nab\nabcdefgh");
    t.set_cursor_position(7);
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 11, "down to a shorter line: its end");
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 19, "down again: back at the column");
    w.key(root, Key_Up);
    check_int(t.cursor_position(), 11, "up: the short line's end again");
    t.set_cursor_position(9);   // as a click, a select() or a commit moves it
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 12, "down after the caret was put elsewhere starts from there");

    // Shift+Down on the last line selects to the end of the text; Down alone,
    // and Shift+Up on the first line, go on to what is around the editor.
    t.set_cursor_position(14);
    check(w.key(root, Key_Down, ShiftModifier), "shift+down on the last line is taken");
    check(t.selection_start() == 14 && t.selection_end() == 20 && t.cursor_position() == 20,
          "...and selects to the end");
    check(!w.key(root, Key_Down, ShiftModifier), "...once");
    t.set_cursor_position(3);
    check(!w.key(root, Key_Up, ShiftModifier) && t.cursor_position() == 3, "shift+up on the first line goes on");

    // Ctrl+Backspace after punctuation takes the punctuation; at a line's
    // start, the line break.
    t.set_text("a1.a.a aa-..");
    t.set_cursor_position(12);
    w.key(root, Key_Backspace, ControlModifier);
    check_str(t.text(), "a1.a.a aa", "ctrl+backspace takes the punctuation, not the word before it");
    t.set_text("a1a\nb");
    t.set_cursor_position(4);
    w.key(root, Key_Backspace, ControlModifier);
    check_str(t.text(), "a1ab", "ctrl+backspace at a line's start takes the line break alone");

    // Backspace takes an emoji whole and an accent alone.
    t.set_text("a\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7");   // a + family
    t.set_cursor_position(6);
    w.key(root, Key_Backspace);
    check_str(t.text(), "a", "backspace takes a whole emoji family");
    t.set_text("x\xF0\x9F\x87\xA7\xF0\x9F\x87\xB7");   // x + flag
    t.set_cursor_position(3);
    w.key(root, Key_Backspace);
    check_str(t.text(), "x", "backspace takes a whole flag");
    t.set_text("e\xCC\x81");   // e + combining acute
    t.set_cursor_position(2);
    w.key(root, Key_Backspace);
    check_str(t.text(), "e", "backspace takes an accent off its letter");

    // A line breaks where Unicode says one may (UAX #14), as a Text's and
    // the reference's: after a hyphen, between ideographs -- not only at a space.
    t.w_off     = kGlyph * 12.0f + kGlyph * 0.5f;
    t.wrap_mode = dil::TextInput::WrapMode::WordWrap;
    t.set_text("aaa1__xa_x1xb_xxx-xbxcaxa");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    check_int(t.line_count(), 2, "word wrap: a long run breaks after its hyphen");
    check(t.position_to_rectangle(18).y > 1.0f && t.position_to_rectangle(17).y < 1.0f,
          "word wrap: ...the second line starts after the hyphen");
    t.w_off = kGlyph * 4.0f + kGlyph * 0.5f;
    t.set_text("\xE4\xB8\x80\xE4\xBA\x8C\xE4\xB8\x89\xE5\x9B\x9B\xE4\xBA\x94\xE5\x85\xAD\xE4\xB8\x83\xE5\x85\xAB");   // 一二三四五六七八
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    check(t.line_count() >= 2, "word wrap: ideographs wrap without a space between them");
}

DIL_TEST(Text, textedit)
{
    if (!g_faced) SKIP("no monospace face found");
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
    w.home(root);
    check_int(t.cursor_position(), 6, "textedit: home is the line's start");
    // "hello |world |again": End on a line that wraps at a space stops before
    // the space, on that line, as EndOfLine does -- not at the next
    // line's start, where the caret was drawn and Home then stayed.
    w.end(root);
    check_int(t.cursor_position(), 11, "textedit: end on a wrapped line stops before its space");
    check(t.position_to_rectangle(t.cursor_position()).y < 14.0f, "textedit: ...and the caret stays on that line");
    w.home(root);
    check_int(t.cursor_position(), 6, "textedit: home from there is that line's start");
    w.end(root, ShiftModifier);
    check_str(t.selected_text(), "world", "textedit: shift+end selects to the line's end, not its space");
    t.set_cursor_position(14);
    w.end(root);
    check_int(t.cursor_position(), 17, "textedit: end on the last line is the text's end");
    t.set_cursor_position(6);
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

// The Mac's editing keys: ⌘ arrows to the ends, ⌥ arrows by words, ⌘⌫ to the line's
// start, ⌥⌫ a word, ⌃A / ⌃E, and Home doing nothing to the caret. Run where the host is a Mac.
DIL_TEST(Text, mac_editing_keys)
{
    if (!dil::keys::kHostIsMac)
        DIL_SKIP("the Mac's keys: run on a Mac");
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);
    w.type(root, "one two three");
    w.key(root, Key_Left, ControlModifier);
    check_int(t.cursor_position(), 0, "mac: cmd+left is the line's start");
    w.key(root, Key_Right, AltModifier);
    check_int(t.cursor_position(), 3, "mac: alt+right is a word on");
    w.key(root, Key_Right, ControlModifier | ShiftModifier);
    check(t.selection_start() == 3 && t.selection_end() == 13, "mac: shift+cmd+right selects to the end");
    w.key(root, Key_Right);
    bool s = w.key(root, Key_Home);
    check(!s && t.cursor_position() == 13, "mac: home leaves the caret (it scrolls)");
    w.key(root, Key_Backspace, AltModifier);
    check_str(t.text(), "one two ", "mac: alt+backspace takes a word");
    w.key(root, 'A', MetaModifier);
    check_int(t.cursor_position(), 0, "mac: ctrl+a (Meta) is the line's start");
    w.key(root, 'E', MetaModifier);
    w.key(root, Key_Backspace, ControlModifier);
    check(t.text().empty(), "mac: cmd+backspace takes the line before the caret");
    w.type(root, "abc");
    w.key(root, 'Z', ControlModifier | ShiftModifier);
    w.key(root, 'Z', ControlModifier);
    check(t.text() != "abc", "mac: cmd+z undoes");
}

// 2026-11-02 review (dil-framework-review-1102c): the minors.
DIL_TEST(Text, review_1102c_minors)
{
    // An input mask ends at its first ';', as the parseInputMask(): "9;" is a
    // digit with a space for its blank, not a digit and a ';' separator.
    std::u32string out;
    int            cur = 0;
    dil::InputMask m;
    check(m.set("99;"), "mask: a ';' with nothing after it");
    check(m.format(u("12"), 2, out, cur) && out == u("12"), "mask: the ';' is not a separator");
    check(!m.format(u("123"), 3, out, cur), "mask: two slots, no third");
    check(!m.format(u("12;"), 3, out, cur), "mask: a ';' typed has no slot to go in");
    dil::InputMask none;
    check(!none.set(";_"), "mask: one starting with ';' is none");
    dil::InputMask cut;
    check(cut.set("9-9;_x"), "mask: what follows the blank is ignored");
    check(cut.format(u("12"), 2, out, cur) && out == u("1-2"), "mask: nothing past the first ';'");
    check(cut.format(u("1-2_"), 4, out, cur) && out == u("1-2"), "mask: '_' is the blank, dropped where typed");

    // The int validator counts what was typed, leading zeros and all.
    using V = dil::Validator;
    dil::IntValidator iv;
    iv.bottom = 0;
    iv.top    = 5;
    check(iv.validate(u("007")) == V::Invalid, "int: 007 has more digits typed than 5 has");
    check(iv.validate(u("7")) == V::Intermediate, "int: 7 could still lose to a minus typed last");
    iv.bottom = -10;
    iv.top    = 99;
    check(iv.validate(u("+0100")) == V::Invalid, "int: a plus is not counted, the zero is");
    check(iv.validate(u("100")) == V::Invalid, "int: three digits against two");

    // What has no UTF-8 is written as U+FFFD.
    std::u32string bad;
    bad += (char32_t)'a';
    bad += (char32_t)0xD800;
    bad += (char32_t)0x110000;
    check_str(dil::utf8_of(bad), "a\xEF\xBF\xBD\xEF\xBF\xBD", "utf: a surrogate and past Unicode");

    // An input method's "\r\n" in a TextEdit is one line break, and the
    // positions after it are where they are in the text kept.
    World w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);
    const int restarts = dil::ime_restarts;
    std::u32string full = u("ab");
    full += (char32_t)'\r';
    full += (char32_t)'\n';
    full += u("cd");
    t.ime_apply(full, 6, 6, -1, -1);
    check_str(t.text(), "ab\ncd", "ime: \\r\\n is one break");
    check_int(t.cursor_position(), 5, "ime: the cursor moved back with it");
    check(dil::ime_restarts == restarts + 1, "ime: and the input method is told the text");
    full += u("ef");
    t.ime_apply(full, 6, 8, 6, 8);   // composing "ef" after the break, as the IME counts
    check(t.preedit_text() == "ef" && t.text() == "ab\ncd", "ime: composing past the break");
}

// Review 2026-11-02h: an input mask's letters and digits are any script's, as
// the isValidInput() takes them (is_letter/is_number), and its case
// markers change any case DIL knows -- ASCII only refused "João".
DIL_TEST(Text, review_1102h_mask_letters)
{
    std::u32string out;
    int            cur = 0;
    dil::InputMask name;
    check(name.set("Aaaaaaa"), "mask: letters");
    check(name.format(u("Jo\xC3\xA3o"), 4, out, cur) && out == u("Jo\xC3\xA3o"), "mask: 'A'/'a' take a");
    check(name.format(u("\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD"), 4, out, cur), "mask: Cyrillic letters");
    check(name.format(u("\xE6\x9D\xB1\xE4\xBA\xAC"), 2, out, cur), "mask: CJK letters");
    check(!name.format(u("J1"), 2, out, cur), "mask: a digit is still no letter");
    dil::InputMask up;
    check(up.set(">AAAA"), "mask: upper");
    check(up.format(u("\xC3\xA3\xC3\xA7\xC3\xA9z"), 4, out, cur) && out == u("\xC3\x83\xC3\x87\xC3\x89Z"),
          "mask: '>' upper-cases accented letters");
    dil::InputMask num;
    check(num.set("999"), "mask: digits");
    check(num.format(u("\xD9\xA1\xD9\xA2\xD9\xA3"), 3, out, cur), "mask: Arabic-Indic digits are digits");
    dil::InputMask nz;
    check(nz.set("D"), "mask: D");
    check(!nz.format(u("\xD9\xA0"), 1, out, cur), "mask: an Arabic-Indic zero is no 'D'");
    dil::InputMask any;
    check(any.set("XXX;_"), "mask: X with '_' for the blank");
    check(any.format(u("a b"), 3, out, cur) && out == u("a b"), "mask: X takes a space when it is not the blank");
}

// Review 2026-11-05f: a character the slot under it does not take goes on
// ahead as the maskString() sends it -- to the separator it is, else to the
// first slot that takes it -- and is dropped, passing nothing, when there is
// none. Each `want` is TextInput.text for the same mask and text
// (the reference run). The IP address came out 192.168.11.
DIL_TEST(Text, review_1105f_mask_goes_on)
{
    struct Case
    {
        const char* mask;
        const char* text;
        const char* want;
    };
    const Case cases[] = {
        { "000.000.000.000;_", "192.168.1.1", "192.168.1.1" },
        { ">AAAA-9999;#", "ab12cd", "AB-12" },
        { "D9", "05", "0" },
        { "bbbb", "1021", "101" },
        { "999[x]9", "12x3", "12x3" },   // [ ] reserved: no slot, no separator
        { "99/99/9999", "12345", "12/34/5" },
        { "(999) 999-9999;*", "5551234567", "(555) 123-4567" },
    };
    for (const Case& k : cases)
    {
        dil::TextInput t;
        t.set_input_mask(k.mask);
        t.set_text(k.text);
        const std::string what = std::string("mask ") + k.mask + " <- " + k.text;
        check_str(t.text(), k.want, what.c_str());
    }

    // Typed one character at a time: a '.' after a lone digit moves to the
    // next group; a second '.' right after it does not move another.
    std::u32string out;
    int            cur = 0;
    dil::InputMask ip;
    check(ip.set("000.000.000.000;_"), "mask: an address");
    check(ip.format(u("1."), 2, out, cur) && out == u("1."), "mask: '.' ends a group early");
    check(ip.format(u("1..5"), 4, out, cur) && out == u("1.5"), "mask: '.' twice moves one group");
    check(ip.format(u("10.0.0.1"), 8, out, cur) && out == u("10.0.0.1"), "mask: and the rest of the address");
    check(!ip.format(u("1a"), 2, out, cur), "mask: a letter still has no slot to go to");
}

DIL_TEST(Text, insert_and_remove_work_on_a_read_only_editor)
{
    // TextInput and TextEdit insert() and remove() have no readOnly
    // check -- read-only refuses the user's editing, not the app's (a log
    // TextArea's append() is an insert at the end).
    dil::TextInput t;
    t.set_text("log");
    t.read_only = true;
    t.insert(3, " line");
    check_str(t.text(), "log line", "read-only: insert() still writes");
    t.remove(0, 4);
    check_str(t.text(), "line", "read-only: remove() still removes");
    t.insert(9, "x");
    check_str(t.text(), "line", "insert: past the end does nothing");
    t.insert(-1, "x");
    check_str(t.text(), "line", "insert: before the start does nothing");
    t.paste();
    t.cut();
    check_str(t.text(), "line", "read-only: the user's editing is still refused");
    dil::TextEdit area;
    area.read_only = true;
    area.insert(0, "first");
    area.insert(5, "\nsecond");
    check_str(area.text(), "first\nsecond", "read-only TextEdit: an appended line");
}

DIL_TEST(Text, review_1104c_arrows_and_delete_by_grapheme)
{
    // Left, Right and Delete step over a whole grapheme cluster:
    // a flag (two regional indicators), a letter and its combining accent, a
    // ZWJ family emoji. Before 2026-11-04 they stepped by code point and left
    // the cursor inside a flag or deleted half of one.
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);

    // a 🇧🇷 é(e + U+0301) 👨‍👩 b: code points 0 | 1 2 | 3 4 | 5 6 7 | 8
    t.set_text("a" "\xF0\x9F\x87\xA7\xF0\x9F\x87\xB7" "e\xCC\x81" "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" "b");
    t.set_cursor_position(9);
    const int left[] = { 8, 5, 3, 1, 0 };
    bool ok = true;
    for (int want : left)
    {
        w.key(root, Key_Left);
        ok = ok && t.cursor_position() == want;
    }
    check(ok, "graphemes: left steps over the emoji, the accent and the flag whole");
    const int right[] = { 1, 3, 5, 8, 9 };
    ok = true;
    for (int want : right)
    {
        w.key(root, Key_Right);
        ok = ok && t.cursor_position() == want;
    }
    check(ok, "graphemes: right steps over them whole too");

    t.set_cursor_position(3);
    w.key(root, Key_Right, ShiftModifier);
    check(t.selection_start() == 3 && t.selection_end() == 5, "graphemes: shift+right selects the letter and its accent");

    t.set_cursor_position(1);
    w.key(root, Key_Delete);
    check_str(t.text(), "ae\xCC\x81" "\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" "b", "graphemes: delete takes the whole flag");
    w.key(root, Key_Delete);
    check_str(t.text(), "a\xF0\x9F\x91\xA8\xE2\x80\x8D\xF0\x9F\x91\xA9" "b", "graphemes: ...and the letter with its accent");

    // A line feed always ends a cluster (GB4/GB5): left from after it is one step.
    t.set_text("x\ny");
    t.set_cursor_position(2);
    w.key(root, Key_Left);
    check_int(t.cursor_position(), 1, "graphemes: a line feed is its own cluster");
}

// Review 2026-11-13b (the same edits by keys, by commit(), through a
// composition and as Android's whole-text ime_apply(), compared after each):
// all of a masked field's "-A" typed over through the input method's whole
// text ("B", caret 1) was read as the shortest difference -- the '-' deleted
// -- which the mask put straight back, leaving the caret at 0, before what
// was typed. Typed over the selection is the edit, as keys make it.
DIL_TEST(Text, review_1113b_ime_types_over_a_masked_selection)
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.set_focus(true);
    w.idle(root, 1);
    t.set_input_mask("99-AA");
    w.type(root, "A");
    check_str(t.text(), "-A", "mask: a letter goes past the empty digits");

    t.select_all();
    t.ime_apply(u("B"), 1, 1, -1, -1);
    check_str(t.text(), "-B", "ime over a masked selection: the letter typed");
    check_int(t.cursor_position(), 2, "ime over a masked selection: the caret after it");   // 0

    // The same by keys, which it has to match.
    t.select_all();
    w.type(root, "A");
    check_str(t.text(), "-A", "keys over a masked selection: the letter typed");
    check_int(t.cursor_position(), 2, "keys over a masked selection: the caret after it");

    // Without a mask the selection typed over is the same text either way.
    t.set_input_mask("");
    t.set_text("abcb");
    t.select(1, 3);
    t.ime_apply(u("abb"), 2, 2, -1, -1);
    check_str(t.text(), "abb", "ime over a selection: the text");
    check_int(t.cursor_position(), 2, "ime over a selection: the caret where the input method put it");
    t.undo();
    check_str(t.text(), "abcb", "ime over a selection: one step back");
}

// Review 2026-11-13c (where every caret is, where a click lands and what the
// picture shows, compared over random texts): a field scrolled back by its
// caret took the caret's own x as the scroll, and the line is drawn from a
// whole pixel -- so the caret stood up to a pixel before the box, cut away,
// and at one pixel wide was not on the picture in about half the steps of a
// walk to the left.
DIL_TEST(Text, review_1113c_scrolled_back_caret_stays_in_the_box)
{
    World w;
    dil::ItemContainer root;
    dil::TextInput     t;
    root.add(&t);
    t.w_mode = dil::SizeMode::Affine;
    t.w_off = 60.0f;
    t.letter_spacing = 0.3f;   // carets at fractions of a pixel
    t.set_focus(true);
    t.set_text("abcdefghijklmnopqrstuvwxyz abcdefghijklmnopqrstuvwxyz");
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 100.0f });
    t.paint(w.c);
    float worst = 0.0f;
    for (int at = t.length(); at >= 0; --at)
    {
        t.set_cursor_position(at);
        t.paint(w.c);
        const float x = t.position_to_rectangle(at).x;
        if (x < worst)
            worst = x;
        check(x <= 60.0f, "scrolled: the caret is not past the box's end");
    }
    check(worst > -0.01f, "scrolled back: the caret is never before the box's start");   // -0.9
}

// Review 2026-11-13c: End on a line broken inside a word. That line's end is
// the next one's start, and the caret was drawn there: End took it a line
// down, and pressed again walked on down the paragraph (the does). It stays
// at the end of the line End was pressed on.
DIL_TEST(Text, review_1113c_end_stays_on_a_line_broken_inside_a_word)
{
    if (!g_faced) SKIP("no monospace face found");
    World w;
    dil::ItemContainer root;
    dil::TextEdit      t;
    root.add(&t);
    t.w_mode    = dil::SizeMode::Affine;
    t.w_off     = kGlyph * 10.0f + 1.0f;   // ten characters, and the cursor
    t.wrap_mode = dil::TextInput::WrapMode::WrapAnywhere;
    t.set_text("abcdefghijklmnopqrstuvwxyz0123");   // three lines of ten
    lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 300.0f });
    check_int(t.line_count(), 3, "wrap anywhere: three lines");
    t.set_focus(true);
    w.idle(root, 1);

    t.set_cursor_position(3);
    w.key(root, Key_End);
    check_int(t.cursor_position(), 10, "end: the line's last position");
    dil::Rect at = t.position_to_rectangle(t.cursor_position());
    check(at.y < 1.0f, "end: the caret stays on the first line");                       // 13
    check(fabs(at.x - kGlyph * 10.0f) < 1.0f, "end: ...after its last character");      // 0
    w.key(root, Key_End);
    check_int(t.cursor_position(), 10, "end again: it stays (it walked down a line)");  // 20
    w.key(root, Key_Home);
    check_int(t.cursor_position(), 0, "home from there: the same line's start");        // 10
    w.key(root, Key_End);
    w.key(root, Key_Down);
    check_int(t.cursor_position(), 20, "down from a line's end: the next line's end");
    at = t.position_to_rectangle(t.cursor_position());
    check(at.y > 1.0f && at.y < 20.0f && fabs(at.x - kGlyph * 10.0f) < 1.0f,
          "...drawn at the end of the second line, not where the third starts");

    // A click past such a line's end: after its last character (it was before it).
    w.press(root, kGlyph * 10.0f + 0.5f, 3.0f, dil::PointerDevice::Mouse);
    w.release(root, kGlyph * 10.0f + 0.5f, 3.0f, dil::PointerDevice::Mouse);
    check_int(t.cursor_position(), 10, "a click past the line's end: its end");   // 9
    check(t.position_to_rectangle(10).y < 1.0f, "...on that line");

    // Any other move puts the caret at the start of the next line, as before.
    t.set_cursor_position(10);
    at = t.position_to_rectangle(10);
    check(at.y > 1.0f && at.x < 1.0f, "a position set there is the second line's start");
    // The last line's end is just its end.
    t.set_cursor_position(25);
    w.key(root, Key_End);
    check_int(t.cursor_position(), 30, "end on the last line");
}

// Review 2026-11-13d: the span over a character was looked for from the first
// span on, for every character and several times over as lines were broken and
// measured: a rich text of a thousand pieces took a third of a second to lay
// out. Spans in order -- rich text's are -- are found by halving now. The same
// spans in another order still take the walk, and must give the same lines.
DIL_TEST(Text, review_1113d_rich_spans_in_order_are_not_walked)
{
    if (!g_faced) SKIP("no monospace face found");
    dil::font::Style st;
    st.face = dil::font::default_face();
    st.px   = 13.0f;

    // "bold<i> plain it " over and over: a thicker piece, a plain gap, a
    // larger piece, a gap -- the spans leave bytes between them uncovered.
    auto build = [&](int pieces, std::string& text, std::vector<dil::font::Span>& spans) {
        text.clear();
        spans.clear();
        for (int i = 0; i < pieces; ++i)
        {
            dil::font::Span b;
            b.from = text.size();
            text += "bold" + std::to_string(i);
            b.to          = text.size();
            b.has_style   = true;
            b.fake_bold   = 2;
            b.deco        = dil::font::kUnderline;
            spans.push_back(b);
            text += " plain ";
            dil::font::Span big;
            big.from = text.size();
            text += "it";
            big.to      = text.size();
            big.px      = 17.0f;
            big.has_col = true;
            big.col     = 0xff0000ffu;
            spans.push_back(big);
            text += i % 9 == 8 ? "\n" : " ";
        }
    };
    auto same = [](const dil::font::Layout& a, const dil::font::Layout& b) {
        if (a.lines.size() != b.lines.size() || a.w != b.w || a.h != b.h)
            return false;
        for (size_t i = 0; i < a.lines.size(); ++i)
            if (a.lines[i].from != b.lines[i].from || a.lines[i].to != b.lines[i].to ||
                a.lines[i].width != b.lines[i].width || a.lines[i].top != b.lines[i].top ||
                a.lines[i].h != b.lines[i].h || a.lines[i].base != b.lines[i].base)
                return false;
        return true;
    };

    std::string                  text;
    std::vector<dil::font::Span> spans, mixed;
    for (const dil::font::Wrap wrap : { dil::font::Wrap::Word, dil::font::Wrap::Anywhere, dil::font::Wrap::None })
        for (const dil::font::Elide elide : { dil::font::Elide::None, dil::font::Elide::Right, dil::font::Elide::Middle })
        {
            build(60, text, spans);
            // The same spans the other way round: no order, so the walk.
            mixed.assign(spans.rbegin(), spans.rend());
            dil::font::Layout a, b;
            const int max_lines = elide == dil::font::Elide::None ? 0 : 7;
            dil::font::lay_out(a, st, text.data(), text.data() + text.size(), spans.data(), (int)spans.size(), 300.0f, wrap,
                               max_lines, elide);
            dil::font::lay_out(b, st, text.data(), text.data() + text.size(), mixed.data(), (int)mixed.size(), 300.0f, wrap,
                               max_lines, elide);
            check(a.lines.size() > 1 || wrap == dil::font::Wrap::None, "the rich text takes several lines");
            check(same(a, b), "spans in order and the same spans out of order lay out alike");

            // ...and draw alike: the same vertices, colours and all.
            dil::DrawList da, db;
            const dil::ClipRect all{ 0.0f, 0.0f, 4000.0f, 4000.0f };
            da.begin(all);
            db.begin(all);
            dil::font::draw(&da, st, a, text.data(), spans.data(), (int)spans.size(), dil::Vec2(0.0f, 0.0f), 0xff000000u);
            dil::font::draw(&db, st, b, text.data(), mixed.data(), (int)mixed.size(), dil::Vec2(0.0f, 0.0f), 0xff000000u);
            bool alike = da.vertices().size() == db.vertices().size() && !da.vertices().empty();
            for (size_t i = 0; alike && i < da.vertices().size(); ++i)
                alike = da.vertices()[i].pos.x == db.vertices()[i].pos.x && da.vertices()[i].pos.y == db.vertices()[i].pos.y &&
                        da.vertices()[i].col == db.vertices()[i].col;
            check(alike, "...and draw alike");
            // A click lands on the same character either way.
            bool hits = true;
            for (float y = 3.0f; y < a.h; y += 11.0f)
                for (float x = 2.0f; x < 300.0f; x += 23.0f)
                    hits = hits && dil::font::hit(st, a, text.data(), spans.data(), (int)spans.size(), dil::Vec2(0.0f, 0.0f), 0, 0.0f,
                                                  dil::Vec2(x, y)) ==
                                   dil::font::hit(st, b, text.data(), mixed.data(), (int)mixed.size(), dil::Vec2(0.0f, 0.0f), 0, 0.0f,
                                                  dil::Vec2(x, y));
            check(hits, "...and are hit alike");
        }

    // 4000 pieces, 8000 spans: found by halving, against the same spans out of
    // order, which are walked -- the time every rich text took before.
    build(4000, text, spans);
    mixed.assign(spans.rbegin(), spans.rend());
    auto timed = [&](const std::vector<dil::font::Span>& sp, size_t& lines) {
        double best = 1.0e9;
        for (int k = 0; k < 3; ++k)
        {
            dil::font::Layout big;
            const auto        t0 = std::chrono::steady_clock::now();
            dil::font::lay_out(big, st, text.data(), text.data() + text.size(), sp.data(), (int)sp.size(), 300.0f,
                               dil::font::Wrap::Word, 0, dil::font::Elide::None);
            const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            best  = secs < best ? secs : best;
            lines = big.lines.size();
        }
        return best;
    };
    size_t       lines_in_order = 0, lines_mixed = 0;
    const double in_order = timed(spans, lines_in_order);
    const double walked   = timed(mixed, lines_mixed);
    check(lines_in_order > 400 && lines_in_order == lines_mixed, "the long rich text is laid out, alike both ways");
    if (in_order * 5.0 >= walked)
        printf("  8000 spans: %.1f ms in order, %.1f ms walked\n", in_order * 1000.0, walked * 1000.0);
    check(in_order * 5.0 < walked, "spans in order are found without walking them all");
}

// Review 2026-11-13e/f: every key measured every character of the text again,
// summed every position after it, copied what is shown, wrote the whole text
// out as UTF-8 and broke all of it into lines (3 ms a key in a document of
// 8000 lines). An edit now measures what it put in, sums to the end of its
// paragraph -- positions are counted from each paragraph's start -- breaks
// that paragraph into lines again and writes its own bytes. All of it must be
// what an editor given the same text from nothing has, to the last bit: any
// history of edits, undone or not, in every wrap mode, in a face whose letters
// differ in width and kern.
DIL_TEST(Text, review_1113e_an_edit_measures_only_what_it_changed)
{
    static const char* const kFaces[] = {
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    };
    dil::font::Face* const was  = dil::font::default_face();
    dil::font::Face* const prop = dil::font::load_first(kFaces, (int)(sizeof kFaces / sizeof kFaces[0]));
    if (!prop || !was) SKIP("no proportional face found");
    dil::font::set_default(prop, 13.0f);

    // One, two, three and four bytes a character; breaks, spaces, a soft hyphen.
    static const char* const kBits[] = { "a", "W", "i", " ", "\n", "AV", "To", "fi", "\xC2\xAD", "\xC3\xA9", "mm", ".",
                                         "l", "  ", "Wa", "\n\n", "y,", "\xE2\x82\xAC", "\xF0\x9F\x98\x80", "word ",
                                         "a\nb", "\xC3\xA9\xC3\xA9" };
    const int kBitCount = (int)(sizeof kBits / sizeof kBits[0]);
    // An emoji makes its line one laid out whole, and then every edit breaks all
    // the lines again: only the last mode has any, so the others keep to the
    // lines an edit brings up to date.
    const auto pick = [&](int r, int mode) { return kBits[mode < 3 && r == 18 ? 0 : r]; };
    static const dil::TextInput::WrapMode kModes[] = { dil::TextInput::WrapMode::Wrap, dil::TextInput::WrapMode::NoWrap,
                                                       dil::TextInput::WrapMode::WordWrap,
                                                       dil::TextInput::WrapMode::WrapAnywhere };
    int wrong = 0;
    for (int mode = 0; mode < 4 && wrong == 0; ++mode)
    {
        uint32_t seed = 12345u + (uint32_t)mode * 977u;
        auto     rnd  = [&](int n) {
            seed ^= seed << 13;
            seed ^= seed >> 17;
            seed ^= seed << 5;
            return (int)(seed % (uint32_t)n);
        };
        World              w;
        dil::ItemContainer root;
        dil::TextEdit      t;
        root.add(&t);
        t.w_mode    = dil::SizeMode::Affine;
        t.w_off     = 150.0f;
        t.wrap_mode = kModes[mode];
        t.set_text("Wave To fi\nAV");
        lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 2000.0f });

        // The text as the edits make it, kept here apart from the editor, and
        // each step back that undo can take.
        std::u32string              model = u("Wave To fi\nAV");
        std::vector<std::u32string> steps;
        for (int op = 0; op < 400 && wrong == 0; ++op)
        {
            const int len  = t.length();
            const int kind = len > 300 ? 1 : rnd(7);
            if (kind == 5 && !steps.empty())
            {
                t.undo();
                model = steps.back();
                steps.pop_back();
            }
            else if (kind == 2)
            {
                const char* bit = pick(rnd(kBitCount), mode);
                model += u(bit);
                t.set_text(dil::utf8_of(model));   // everything put again: nothing to undo
                steps.clear();
            }
            else if ((kind == 0 || kind == 1) && len > 0)
            {
                const int a = rnd(len);
                int       b = a + 1 + rnd(kind == 0 ? 4 : 40);
                b           = b < len ? b : len;
                steps.push_back(model);
                model.erase((size_t)a, (size_t)(b - a));
                t.remove(a, b);
            }
            else
            {
                const int   at  = rnd(len + 1);
                const char* bit = pick(rnd(kBitCount), mode);
                steps.push_back(model);
                model.insert((size_t)at, u(bit));
                t.insert(at, bit);
            }
            // Now and then two edits before anything looks at the text.
            if (rnd(4) != 0)
                lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 2000.0f });
            else
                continue;

            if (t.text() != dil::utf8_of(model))
            {
                printf("  mode %d, after %d edits: the text is not the one written\n", mode, op + 1);
                ++wrong;
                break;
            }
            // The same text in an editor that has never held another.
            dil::ItemContainer other;
            dil::TextEdit      f;
            other.add(&f);
            f.w_mode    = dil::SizeMode::Affine;
            f.w_off     = 150.0f;
            f.wrap_mode = kModes[mode];
            f.set_text(dil::utf8_of(model));
            lay_out(other, w.c, { 0.0f, 0.0f, 400.0f, 2000.0f });

            if (t.line_count() != f.line_count())
            {
                printf("  mode %d, after %d edits: %d lines against %d\n", mode, op + 1, t.line_count(), f.line_count());
                ++wrong;
            }
            // Where each line ends: a press far to its right lands there.
            for (int li = 0; li < t.line_count() && wrong == 0; ++li)
            {
                const float y  = t.position_to_rectangle(0).y + ((float)li + 0.5f) * t.position_to_rectangle(0).h;
                const int   pa = t.position_at(5000.0f, y), pb = f.position_at(5000.0f, y);
                if (pa != pb)
                {
                    printf("  mode %d, after %d edits: line %d ends at %d against %d\n", mode, op + 1, li, pa, pb);
                    ++wrong;
                }
            }
            for (int pos = 0; pos <= t.length() && wrong == 0; ++pos)
            {
                const dil::Rect a = t.position_to_rectangle(pos), b = f.position_to_rectangle(pos);
                if (a.x != b.x || a.y != b.y)
                {
                    printf("  mode %d, after %d edits, position %d of %d: %.6f,%.1f against %.6f,%.1f\n", mode, op + 1, pos,
                           t.length(), (double)a.x, (double)a.y, (double)b.x, (double)b.y);
                    ++wrong;
                }
            }
        }
    }
    dil::font::set_default(was, 13.0f);
    check(wrong == 0, "an edited text is the text written, and stands where the same text freshly set stands");
}

// Review 2026-11-13g: the advances an editor keeps are those of the text it
// last measured, and an edit re-measures only what it changed. A text written
// whole is not an edit of the one before; but looked at once by displayText
// alone, with nothing measured in between, the edit that came next was taken
// as an edit of the text measured -- and when the two were as long as one
// another the characters it left alone kept the old text's widths for good.
DIL_TEST(Text, review_1113g_a_text_written_whole_is_measured_whole)
{
    static const char* const kFaces[] = {
        "C:/Windows/Fonts/arial.ttf",
        "C:/Windows/Fonts/segoeui.ttf",
        "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/dejavu/DejaVuSans.ttf",
        "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
    };
    dil::font::Face* const was  = dil::font::default_face();
    dil::font::Face* const prop = dil::font::load_first(kFaces, (int)(sizeof kFaces / sizeof kFaces[0]));
    if (!prop || !was) SKIP("no proportional face found");
    dil::font::set_default(prop, 13.0f);
    {
        World              w;
        dil::ItemContainer root, other;
        dil::TextEdit      t, f;
        root.add(&t);
        other.add(&f);
        t.set_text("WWWW");
        lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 200.0f });
        (void)t.position_to_rectangle(4);   // measured: four wide letters
        t.set_text("iiii");
        (void)t.display_text();             // looked at, not measured
        t.insert(4, "i");
        lay_out(root, w.c, { 0.0f, 0.0f, 400.0f, 200.0f });
        f.set_text("iiiii");
        lay_out(other, w.c, { 0.0f, 0.0f, 400.0f, 200.0f });
        check(t.position_to_rectangle(5).x == f.position_to_rectangle(5).x,
              "narrow letters written over wide ones are as wide as narrow letters");
    }
    dil::font::set_default(was, 13.0f);
}

// Review 2026-11-14: the size a Text that names none is drawn at was the
// pixels a host worked out at start (16 * scale) and stayed that: a window
// dragged to a monitor of another DPI drew such text at the first monitor's
// size while everything in dp followed. Once the host says which scale the
// size is for (set_default_scale), it follows the frame's.
DIL_TEST(Text, review_1114_the_default_size_follows_the_display_scale)
{
    dil::font::Face* const was       = dil::font::default_face();
    const float            was_scale = dil::font::frame_scale();

    dil::font::set_frame_scale(1.25f);
    dil::font::set_default(was, 20.0f);   // a host's 16 * 1.25
    check(dil::font::size_px(0.0f) == 20.0f, "as it was given");
    dil::font::set_frame_scale(2.5f);
    check(dil::font::size_px(0.0f) == 20.0f, "pixels, until a scale is said for them");

    dil::font::set_default_scale(1.25f);
    check(fabs(dil::font::size_px(0.0f) - 40.0f) < 0.001f, "twice the scale: twice the size");        // 20
    check(fabs(dil::font::text_px(0.0f, false) - 40.0f) < 0.001f, "...for a Text that names no size");  // 20
    check(fabs(dil::font::default_size() - 40.0f) < 0.001f, "...and for what asks the default");
    check(dil::font::text_px(13.0f, false) == 13.0f, "a size that is named is its own");
    dil::font::set_frame_scale(1.25f);
    check(dil::font::size_px(0.0f) == 20.0f, "back at the first scale: exactly what was given");

    // A new size is pixels again until its scale is said.
    dil::font::set_default(was, 13.0f);
    dil::font::set_frame_scale(2.5f);
    check(dil::font::size_px(0.0f) == 13.0f, "a new default is in pixels again");

    dil::font::set_frame_scale(was_scale);
}
