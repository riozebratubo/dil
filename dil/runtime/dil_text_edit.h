// DIL - text editing: TextInput, and what it is built from.
//
// An editor edits code points. `text` reads and writes UTF-8, and every
// position -- cursorPosition, selectionStart, what select() takes -- counts code
// points, as DIL's string builtins do. Text is measured and drawn through
// dil/render/dil_font.h, never through the backend or the atlas directly.
//
// Defined in dil_textbuffer.cpp, dil_validator.cpp and dil_textinput.cpp, so a
// screen with no editor links none of it.
#pragma once

#include <string.h>
#include <memory>
#include <string>
#include <vector>

#include "dil/render/dil_font.h"
#include "dil/runtime/dil_rich.h"

namespace dil {

// UTF-8 to code points and back. A byte that does not decode is U+FFFD.
std::u32string utf32_of(const std::string& s);
std::string    utf8_of(const std::u32string& s, size_t from = 0,
                       size_t to = std::u32string::npos);

// The system clipboard's text, and putting text on it. Defined by the platform
// glue -- dil_android.cpp through ClipboardManager, dil_desktop.cpp through
// the platform's clipboard -- and called only from the editors.
std::string clipboard_text();
void        set_clipboard_text(const std::string& text);

// A clipboard of the process's own for the editors, in place of the system's:
// what a dil::test screen turns on, so that a test's Ctrl+C neither replaces
// what the person at the machine had copied nor reads what another test, or
// another program, put there (controls audit 2027-01-01g: a probe's copy took
// the place of the user's, and a busy clipboard made its pastes come back
// empty). private_text() is what was last copied, for a test to look at or
// to set.
namespace clipboard {
void         set_private(bool on);
bool         is_private();
std::string& private_text();
} // namespace clipboard

class TextInput;

// The input method, which a platform's glue drives: dil_android.cpp through its
// bridge, and the preview, which has none, not at all.
//   ime_show    an editor has taken active focus, or was tapped while it had it
//   ime_hide    it has let active focus go, or is going away
//   ime_update  its text or selection changed by something other than the input
//               method; `restart` when the text was replaced rather than edited
//   ime_poll    once a frame while it has active focus, inside build(): whatever
//               the input method did since, applied to it
void ime_show(TextInput& editor);
void ime_hide(TextInput& editor);
void ime_update(TextInput& editor, bool restart);
void ime_poll(TextInput& editor);

//-----------------------------------------------------------------------------
// TextBuffer
//-----------------------------------------------------------------------------

// `count` values moved from `from` to `to` in one array, the two runs over one
// another or not. Towards the start it is a loop: the library's move, for a
// run a place or two from where it is going (one character taken out of a
// long text), goes a byte at a time -- a third of the speed (review
// 2026-11-13f).
template <class T>
inline void slide(T* to, const T* from, size_t count)
{
    if (to < from)
        for (size_t i = 0; i < count; ++i)
            to[i] = from[i];
    else if (to > from)
        memmove(to, from, count * sizeof(T));
}

// What an editor edits: the code points, the cursor and the selection's other
// end, and the steps undo goes back through.
class TextBuffer
{
public:
    const std::u32string& text() const { return text_; }
    int  size() const { return (int)text_.size(); }
    int  cursor() const { return cursor_; }
    int  anchor() const { return anchor_; }
    int  sel_start() const { return cursor_ < anchor_ ? cursor_ : anchor_; }
    int  sel_end() const { return cursor_ < anchor_ ? anchor_ : cursor_; }
    bool has_selection() const { return cursor_ != anchor_; }

    // Everything replaced, as a binding does: the cursor at the end, nothing
    // selected, and nothing to undo.
    void reset(const std::u32string& t);

    // The cursor to `pos`. With `extend` the selection's other end stays where
    // it is; without, it comes along.
    void move(int pos, bool extend);

    // The selection from `from` to `to`: the cursor at `to`.
    void select(int from, int to);

    // [from, to) becomes `with`, the cursor after it and nothing selected; what
    // was there is kept for undo. `typing` grows the previous step when that
    // was typing too and ended where this starts, so undo takes back a word
    // rather than a letter.
    void replace(int from, int to, const std::u32string& with, bool typing);

    bool can_undo() const { return !undo_.empty(); }
    bool can_redo() const { return !redo_.empty(); }
    bool undo();
    bool redo();

    // Where Ctrl+Left and Ctrl+Right go from `pos`: back to the start
    // of the word or the run of punctuation before `pos`, forward to the start
    // of what follows the one at `pos`; spaces are gone over and a line break
    // is a stop of its own. word_at() is the word around a position: a run of
    // letters, digits and underscores, or the one other character there.
    int  word_before(int pos) const;
    int  word_after(int pos) const;
    // The end of the word at or after `pos`: where Option+Right goes on a Mac.
    int  word_end(int pos) const;
    void word_at(int pos, int& from, int& to) const;

    // Where Left and Right go from `pos`, and how far Delete reaches: a whole
    // grapheme cluster (UAX #29), as cursor moves and Delete do -- a
    // flag, an emoji with its skin tone or ZWJ family, a letter with its
    // combining accents is one step, not two to seven (review 2026-11-04).
    // Backspace stays a code point, but for an emoji, which goes
    // whole (TextInput::key_press).
    int  grapheme_before(int pos) const;
    int  grapheme_after(int pos) const;

    // What the text has kept since `who` (0 or 1, two readers) last asked: so
    // many characters from its start and so many from its end are the ones
    // that were there, of a text that was `old_n` long. Nothing changed is
    // head == old_n, tail 0. False when it cannot say (reset()): all of it
    // may be new. What an editor shows and measures is brought up to date
    // from this rather than by reading the whole text again.
    bool take_change(int who, size_t& head, size_t& tail, size_t& old_n) const;

private:
    struct Change
    {
        bool   any = false, whole = false;
        size_t head = 0, tail = 0, old_n = 0;
    };
    void note_change(size_t at, size_t removed);   // before text_ is changed
    void put(size_t at, size_t removed, const std::u32string& with);
    mutable Change change_[2];   // taken by readers that are const themselves

    // One edit, as what it changed rather than a copy of the whole text: a
    // hundred steps of a long TextArea were a hundred copies of it. `removed`
    // was at [at, at + removed.size()) and `inserted` took its place; the
    // cursor and anchor are the ones from before.
    struct Step
    {
        int            at = 0;
        std::u32string removed;
        std::u32string inserted;
        int            cursor = 0;
        int            anchor = 0;
    };

    std::u32string    text_;
    int               cursor_ = 0;
    int               anchor_ = 0;
    std::vector<Step> undo_;
    std::vector<Step> redo_;
    bool              typing_ = false;   // the last step was typing, and may grow
};

//-----------------------------------------------------------------------------
// Validators
//-----------------------------------------------------------------------------

// Validators. An edit that would leave the text Invalid is refused;
// Intermediate is allowed, and only Acceptable makes `acceptableInput` true.
class Validator
{
public:
    enum State : uint8_t { Invalid, Intermediate, Acceptable };

    virtual ~Validator() {}
    virtual State validate(const std::u32string& text) const = 0;
};

// Digits with an optional sign, between bottom and top: a number out of range
// is Intermediate while it has no more digits than a bound.
class IntValidator : public Validator
{
public:
    int bottom = -2147483647 - 1;
    int top    = 2147483647;

    State validate(const std::u32string& text) const override;
};

// A decimal number between bottom and top with at most `decimals` digits after
// the point, and an exponent in ScientificNotation.
class DoubleValidator : public Validator
{
public:
    enum class Notation : uint8_t { Standard, Scientific };

    double   bottom   = -1.0e308 * 10.0;   // -infinity
    double   top      = 1.0e308 * 10.0;
    int      decimals = 1000;
    Notation notation = Notation::Scientific;

    State validate(const std::u32string& text) const override;
};

// A regular expression dilc compiled into a Thompson NFA, one instruction per
// state, so the device matches and never parses a pattern.
struct RegexProgram
{
    enum Op : uint8_t
    {
        Class,   // one code point inside ranges [a, a + b) -- outside, with neg -- then on
        Any,     // one code point that is not a newline, then on
        Split,   // on at a and at b
        Jump,    // on at a
        Match,
    };

    struct Inst
    {
        uint8_t  op;
        uint8_t  neg;
        uint16_t a;
        uint16_t b;
    };

    const Inst*     insts  = nullptr;
    int             count  = 0;
    const char32_t* ranges = nullptr;   // pairs, low then high, both inclusive
};

// Matched against the whole text, with Intermediate: the text so far is
// the start of some match.
Validator::State regex_state(const RegexProgram& program, const std::u32string& text);

class RegularExpressionValidator : public Validator
{
public:
    RegexProgram program;

    State validate(const std::u32string& text) const override { return regex_state(program, text); }
};

//-----------------------------------------------------------------------------
// Input masks (dil_input_mask.cpp)
//-----------------------------------------------------------------------------

// `inputMask`, as a formatter of what is typed: the mask characters
// (A a N n X x 9 0 D d # H h B b, > < ! for case, \ to escape, ";c" for the
// blank), each character typed checked against the slot it lands in and the
// separators put in as they are reached -- "19910203" into "9999-99-99" is
// "1991-02-03". Empty slots are not drawn (a placeholder does that): the text
// holds what was typed so far, not a full-width template. A character that does
// not fit its place jumps to its separator further on, or goes to the first
// later place that takes it.
class InputMask
{
public:
    // False, and no mask, for an empty string.
    bool set(const std::string& mask);
    bool active() const { return !slots_.empty(); }
    const std::string& source() const { return source_; }

    // `raw` -- anything typed, with or without its separators -- formatted.
    // False when a character fits no slot, or there are more than the mask
    // holds. `raw_cursor` is a position in `raw`; `out_cursor` the same place
    // in `out`.
    bool format(const std::u32string& raw, int raw_cursor, std::u32string& out, int& out_cursor) const;

    // The same, dropping what does not fit instead of refusing: what a text
    // set from outside becomes.
    std::u32string format_lenient(const std::u32string& raw) const;

    // Every required slot filled.
    bool complete(const std::u32string& text) const;

private:
    struct Slot
    {
        char32_t literal = 0;     // a separator, when cls is 0
        char     cls     = 0;     // the mask character: '9', 'A', ...
        bool     required = false;
        int8_t   casing  = 0;     // 1 upper, -1 lower
    };

    // Letters and digits of any script, not only ASCII
    // ('A' takes "ã", '9' takes "٣"); X anything printable but the blank.
    bool        fits(char cls, char32_t c) const;
    bool        is_separator(char32_t c) const;
    // Formats and says which slots were filled; `lenient` drops misfits.
    bool run(const std::u32string& raw, int raw_cursor, bool lenient, std::u32string& out, int& out_cursor,
             std::vector<bool>* filled) const;

    std::vector<Slot> slots_;
    char32_t          blank_ = ' ';
    std::string       source_;
};

//-----------------------------------------------------------------------------
// TextInput
//-----------------------------------------------------------------------------

// TextInput: one line of editable text, drawn by DIL. It takes focus when
// pressed, edits with keys from a keyboard or an input method, selects with a
// mouse drag, a double tap or a long press, and scrolls its text to keep the
// cursor in view.
class TextInput : public Item
{
public:
    TextInput* as_text_input() override { return this; }

    enum class EchoMode : uint8_t { Normal, NoEcho, Password, PasswordEchoOnEdit };
    enum class WrapMode : uint8_t { NoWrap, WordWrap, WrapAnywhere, Wrap };

    TextInput();
    // The caret, the selection, the scroll, the blink, the handles: drawn
    // state no property write says has moved (P1).
    uint64_t paint_sig() const override;
    ~TextInput() override;

    // ---- written by bindings -----------------------------------------------
    Color       color                 = Color::rgba(0, 0, 0, 255);   // black
    Color       selection_color       = Color::rgba(0x7a, 0x5a, 0xf0, 0xff);
    Color       selected_text_color   = Color::rgba(255, 255, 255, 255);
    Color       placeholder_color     = Color::rgba(0, 0, 0, 128);   // the text's, half
    float       pixel_size            = 0.0f;   // 0: the current font's size
    std::string font_family;                       // empty: the default family
    bool        app_font              = false;     // as Text's: dilc sets it in an app's own files
    int         font_weight           = 0;         // 0 is normal; 700 is bold
    bool        font_italic           = false;     // font.italic: the italic face, or the face slanted
    // font.capitalization: what is shown in that case, the text itself
    // as typed. One code point for one (dil_case.h's simple mapping), so every
    // position and caret stays where it is; a sharp s upper-cases to itself.
    Capitalization capitalization     = Capitalization::MixedCase;   // SmallCaps: drawn so
    float       letter_spacing        = 0.0f;      // font.letterSpacing, px, after every character
    float       word_spacing          = 0.0f;      // ...and font.wordSpacing, after every space
    bool        font_strikeout        = false;     // font.strikeout: a line through each line
    bool        font_underline        = false;     // ...and font.underline, under it
    float       cursor_width          = 0.0f;   // px; 0 is one dp
    Align       h_align               = Align::Implicit;
    EchoMode    echo_mode             = EchoMode::Normal;
    std::string password_character;              // empty: a dot, drawn
    int         maximum_length        = 32767;
    bool        read_only             = false;
    bool        active_focus_on_press = true;
    bool        select_by_mouse       = true;
    bool        persistent_selection  = false;
    bool        auto_scroll           = true;
    bool        clip                  = false;
    int         input_method_hints    = 0;       // Dil.Imh* flags
    std::string placeholder_text;
    Validator*  validator             = nullptr;
    WrapMode    wrap_mode             = WrapMode::NoWrap;   // a TextEdit's: a TextInput is one line
    // Text's lineHeight: a multiple of the font's line
    // height, or an absolute number of dp when `line_height_fixed`. Each line
    // is that tall, with its glyphs centred in it; the cursor and the selection
    // cover the whole line.
    float       line_height           = 1.0f;
    bool        line_height_fixed     = false;

    // `text` as a binding or a handler sets it: the cursor goes to the end, and
    // nothing is undone past it.
    void set_text(const std::string& t);
    void set_cursor_position(int pos);

    // inputMask (InputMask, above): typing is checked and formatted by
    // it, and acceptableInput needs every required slot filled.
    void               set_input_mask(const std::string& mask);
    const std::string& input_mask() const { return mask_.source(); }

    // ---- read back ---------------------------------------------------------
    const std::string& text() const;
    std::string display_text() const;
    int  length() const { return buf_.size(); }
    int  cursor_position() const { return buf_.cursor(); }
    int  selection_start() const { return buf_.sel_start(); }
    int  selection_end() const { return buf_.sel_end(); }
    std::string selected_text() const;
    bool acceptable_input() const;
    bool input_method_composing() const { return !preedit_.empty(); }
    std::string preedit_text() const { return utf8_of(preedit_); }
    bool can_undo() const { return !read_only && buf_.can_undo(); }
    bool can_redo() const { return !read_only && buf_.can_redo(); }
    bool can_paste() const;
    bool cursor_visible() const { return focused_; }
    float content_width() const;
    float content_height() const;
    int   line_count() const;
    bool  multi_line() const { return multi_line_; }

    // ---- methods -----------------------------------------------------------
    void select_all();
    void select(int start, int end);
    void deselect();
    void cut();
    void copy();
    void paste();
    void insert(int position, const std::string& s);
    void remove(int start, int end);
    void undo();
    void redo();
    void clear();

    // The position nearest a point, in px from the item's top-left; a
    // TextInput's, along its one line.
    int position_at(float at) const;
    int position_at(float at_x, float at_y) const;

    // positionToRectangle(): the cursor at `pos` (a text position), in px
    // from the item's top-left -- its x, the top of its line, the cursor's
    // width and the line's height. A position where a line wraps is the next
    // line's start.
    Rect position_to_rectangle(int pos) const;

    // `copyReplace`: pairs (from, to) swapped, in order, in what copy() and
    // cut() -- and the touch menu's Copy and Cut -- put on the clipboard.
    std::vector<std::string> copy_replace;

    // ---- signals -----------------------------------------------------------
    void (*on_accepted)(void*)         = nullptr;
    void*  accepted_ctx                = nullptr;
    void (*on_editing_finished)(void*) = nullptr;
    void*  editing_finished_ctx        = nullptr;
    void (*on_text_edited)(void*)      = nullptr;
    void*  text_edited_ctx             = nullptr;

    // Where the caret is, in window pixels: the top-left of the thin bar and its
    // height. What a desktop input method places its candidate list beside.
    Rect ime_caret_rect() const;

    // ---- the input method's half -------------------------------------------
    // What an input method shows under the cursor while it composes: part of
    // the picture, not yet of `text`. Empty ends composing without committing.
    void set_preedit(const std::u32string& preedit);

    // Text the input method commits in place of the selection, as typing it.
    void commit(const std::u32string& s);

    // What the input method did, all at once: its text with what it is
    // composing inside it, and the selection, in code points; a composing
    // region of -1 is none. An edit the maximum length or the validator will
    // not take goes back to the input method as the text it has instead.
    void ime_apply(const std::u32string& text, int sel_start, int sel_end, int compose_start,
                   int compose_end);

    // An editor action -- Done -- as Return is.
    void ime_action();

    // ---- touch selection ---------------------------------------------------
    // A long press or a double tap selects a word and shows handles at its ends
    // and a bar of what can be done with it; a tap shows a handle under the
    // cursor, which shows the bar when it is tapped. Material's look, every
    // colour and length here for a theme to set. A colour left at 0 follows
    // what the controls already theme (review 2026-11-24d #6): the handles
    // are selection_color made opaque (a style's accent), the bar is the
    // text's own ink (dark on a light window, light on a dark one) and its
    // words black or white, whichever reads on it.
    enum class MenuAction : uint8_t { Cut, Copy, Paste, SelectAll };

    Color handle_color;
    Color menu_color;
    Color menu_text_color;
    float handle_size     = 0.0f;   // px, a handle's radius; 0 is 11 dp
    float menu_pixel_size = 0.0f;   // px; 0 is 14 dp

    bool handles_shown() const { return grips_ != Grips::None; }
    bool has_selection_for_test() const { return buf_.has_selection(); }
    bool menu_shown() const { return menu_open_ && focused_; }

    // Where a handle is -- 0 the cursor's or the selection's start, 1 its end --
    // and where an entry of the bar is, on the screen; empty when not shown.
    Rect handle_rect(int which) const;
    // Whether the line at `at` (a caret's top) shows: inside every clipping
    // item that holds the field -- a ScrollView's viewport. The handles and
    // the bar are drawn over everything, so one that has scrolled out would
    // otherwise float over the rest of the screen.
    bool caret_in_view(Vec2 at) const;
    Rect menu_rect(MenuAction action) const;

    // ---- the item protocol -------------------------------------------------
    void  paint(const Ctx& c) override;
    void  tick(const Ctx& c) override;
    void  blur() override;
    bool  holds_focus() const override { return focused_; }
    void  arrange(const Ctx& c, Rect final_rect) override;
    float baseline() const override;

    // The face the text is measured and drawn in: the family and weight asked
    // for, or the default. Chosen where the size is, at measure and at paint.
    font::Face* face() const;
    void        pick_face();
    bool  key_press(const Ctx& c, KeyEvent& ev) override;
    bool  overrides_shortcut(const KeyEvent& ev) const override;

    // A wrapping TextEdit's implicitHeight is its height at the width it has,
    // as a wrapping Text's is (Text::implicit_size).
    Size implicit_size(const Ctx& c) override;

    // linkActivated(link): a tap on a link of rich text (a TextEdit's
    // textFormat) says which.
    void (*on_link_activated)(void*, const std::string&) = nullptr;
    void* link_activated_ctx = nullptr;
    Color link_color = Color::rgba(0, 0, 255, 255);   // Text's, #0000ff

    // The link of the character under a point in screen pixels, or empty.
    std::string link_at_px(Vec2 p) const;

protected:
    Size measure_content(const Ctx& c, Constraints con) override;

    // A TextEdit: line breaks are text, Return types one, and lines wrap.
    bool multi_line_ = false;

    // Rich runs over the text, in code points (TextEdit::set_rich): each
    // its weight, slant, size and colour and the link it is part of, the
    // face worked out when drawn. Empty: the whole text in the one face.
    struct RichCp
    {
        int      from = 0, to = 0;
        int      bold = -1, italic = -1;   // -1 as the editor's own
        float    px = 0.0f, scale = 0.0f;  // absolute, or relative to the editor's
        uint32_t col = 0;
        bool     has_col = false;
        int      link = -1;
        uint8_t  deco = 0;   // font::kUnderline / kStrikeOut: <u>, <s>, a link
        mutable font::Face* face = nullptr;
        mutable float       run_px = 0.0f;
        mutable int         fake_bold   = 0;       // what the family lacks, synthesised
        mutable bool        fake_italic = false;
        font::Style style() const
        {
            font::Style st;
            st.face        = face;
            st.px          = run_px;
            st.fake_bold   = fake_bold;
            st.fake_italic = fake_italic;
            return st;
        }
    };
    std::vector<RichCp>      rich_cp_;
    std::vector<std::string> links_;
    mutable uint32_t         rich_font_gen_ = 0;
    mutable float            rich_px_       = -1.0f;
    void          resolve_rich() const;   // faces and sizes, when those moved
    const RichCp* rich_at(int pos) const;
    void          rich_changed();          // the runs moved: advances and lines again

    InputMask mask_;

private:
    // The pointer, for the input: a class of its own because a TextInput is an
    // Item, and an Item is not a handler.
    class Press : public PointerHandler
    {
    public:
        explicit Press(TextInput& t);

        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;
        void handle_hold(const Ctx& c, EventPoint& p) override;
        bool approves_takeover(const PointerHandler& by) const override;
        // The I-beam over text a mouse can select or edit, the hand over a link.
        int  cursor_at(const Ctx& c, Vec2 at) const override;

    private:
        TextInput& t_;
    };

    // What it shows: the text with the preedit at the cursor, masked as
    // echoMode says, and where each position of that falls, in px from its start.
    const std::u32string& shown() const;
    float x_of(int display_pos) const;
    int   display_pos(int text_pos) const;
    int   text_pos(int shown_pos) const;

    // What is shown, as lines of shown positions [from, to), and where one is.
    struct Line
    {
        int   from;
        int   to;
        float width;   // px
        bool  cx  = false;   // right to left, shaped or emoji: laid out by cx_[line], not by x_of()
        bool  rtl = false;   // ...and its paragraph runs right to left
    };
    const std::vector<Line>& lines() const;

    // Where positions are on a line, whichever way it runs: x from the line's start
    // edge (see line_left()), and back.
    font::Style edit_style() const;
    float       lx(int line, int shown_pos) const;
    bool        line_rtl(int line) const;
    Align       line_align(int line) const;
    void draw_rich(const Ctx& c, const std::u32string& s, int from, int a, int b, float left, float top,
                   bool selected) const;
    int    line_of(int shown_pos) const;
    float  line_left(int line) const;
    Vec2 caret(int shown_pos) const;   // its x, and its line's top
    int  cursor_line() const;          // the cursor's line (dil_textinput.cpp)
    Vec2 cursor_caret() const;         // ...and where it is drawn
    int  line_end_at(float at_x, float at_y) const;   // a text position, or -1

    // How far apart lines are, in px, at the size `px` (lineHeight), and how
    // far down a line its glyphs start: half of what lineHeight adds.
    float line_px(float px) const;
    float line_px() const { return line_px(px_); }
    float glyph_dy() const { return (line_px() - font::line_height(px_)) * 0.5f; }

    // Text from outside, as the editor holds it: one line, or breaks as '\n'.
    std::u32string clean(const std::u32string& s) const;
    bool  masked() const;
    float cell_px() const;     // how wide one drawn password dot is
    float cursor_px() const;   // how wide the cursor is
    float text_left() const;   // where the shown text starts, on the screen

    // An edit of [from, to) into `with`: read-only, the maximum length and the
    // validator have their say. `typing` merges undo steps; `by_user` is what
    // makes it textEdited. True if it happened. `program`: insert()/remove()
    // called by the app, which a read-only editor takes.
    bool edit(int from, int to, std::u32string with, bool typing, bool by_user, bool program = false);
    bool refused_by_validator(const std::u32string& next) const;
    void changed(bool by_user);
    void moved();
    void follow_caret();
    // What is shown -- the text, what is being composed, the mask -- changed,
    // and so may what it measures to.
    void reshow()
    {
        shown_dirty_ = true;
        relayout(this);
    }
    void keep_cursor_in_view();
    void reveal_above_keyboard(const Ctx& c);   // asks what scrolls around it to show the caret
    void select_word(int pos);
    void place(const Ctx& c, Vec2 at);

    // The handles and the bar: a layer of the overlay, and what hears them.
    enum class Grips : uint8_t { None, Cursor, Selection };

    struct MenuEntry
    {
        MenuAction action;
        Rect       rect;
    };

    class Touch : public OverlayLayer
    {
    public:
        explicit Touch(TextInput& t) : t_(t) {}
        void paint(const Ctx& c) override { t_.paint_touch(c); }
        void hit(const Ctx&, Vec2 p, std::vector<PointerHandler*>& out) override { t_.hit_touch(p, out); }
        bool pressed_elsewhere(const Ctx&, Vec2 p) override;

    private:
        TextInput& t_;
    };

    class Grip : public PointerHandler
    {
    public:
        Grip(TextInput& t, int which);
        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_move(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;

    private:
        TextInput& t_;
        int        which_;
    };

    class Menu : public PointerHandler
    {
    public:
        explicit Menu(TextInput& t);
        void handle_press(const Ctx& c, EventPoint& p) override;
        void handle_release(const Ctx& c, EventPoint& p) override;
        void handle_cancel(const Ctx& c, EventPoint& p) override;

    private:
        TextInput& t_;
        int        pressed_ = -1;
    };

    void  blur_done();   // what happens once focus has gone: see tick() and blur()
    float handle_r() const;
    float menu_px() const;
    void  show_grips(Grips g, bool menu);
    void  hide_grips();
    void  paint_touch(const Ctx& c);
    void  hit_touch(Vec2 p, std::vector<PointerHandler*>& out);
    void  menu_do(MenuAction action);
    std::vector<MenuEntry> menu_entries() const;

    Touch   touch_{ *this };
    Grip    grip_start_{ *this, 0 };
    Grip    grip_end_{ *this, 1 };
    Menu    menu_handler_{ *this };
    Grips   grips_         = Grips::None;
    bool    menu_open_     = false;
    bool    menu_was_open_ = false;
    int32_t grip_point_    = -1;
    bool    grip_moved_    = false;
    float   grip_offset_   = 0.0f;   // px from where it was held to the position it marks
    float   grip_offset_y_ = 0.0f;
    Rect    bounds_{};                // the screen, as the last frame drew into it

    Press          press_{ *this };
    TextBuffer     buf_;
    std::u32string preedit_;

    mutable std::string        text_utf8_;
    mutable bool               text_dirty_ = true;
    mutable std::u32string     shown_;
    mutable std::vector<float> xs_;
    // Text.AlignJustify (a TextEdit's): the positions with each wrapped line's
    // spaces widened until it fills the width -- what x_of() answers once
    // lines() has made them; xs_ stays the natural ones lines() wraps by --
    // and each line's widening, which its glyphs are drawn with.
    mutable float              xs_letter_ = 0.0f, xs_word_ = 0.0f;   // what xs_ was spaced by
    mutable Capitalization     xs_caps_   = Capitalization::MixedCase;
    mutable std::vector<float> jx_;
    mutable std::vector<float> jextra_;
    font::Style spaced(font::Style st) const;
    float line_space_extra(int li) const
    {
        return li >= 0 && (size_t)li < jextra_.size() ? jextra_[(size_t)li] : 0.0f;
    }
    mutable float              xs_px_  = -1.0f;
    mutable font::Face*        xs_face_ = nullptr;
    // What xs_ is the running sum of: each character's advance and its kerning
    // to the one before, for the text `adv_of_` in the look below. An edit
    // changes a few characters; the rest keep theirs, and only the sum is
    // made again (x_of()).
    mutable std::vector<float> adv_, adv_kern_;
    mutable bool               adv_ok_ = false;
    // What an edit left alone: so many characters the same from the start and
    // so many from the end, of a text that was `old_n` long. shown() notes it
    // (two edits before anyone looks are one, of what both left alone); x_of()
    // takes it for the positions and hands it on for the lines.
    struct Edit
    {
        bool   valid = false;
        size_t head = 0, tail = 0, old_n = 0;
        void   add(size_t h, size_t t, size_t was)
        {
            if (!valid)
            {
                valid = true;
                head  = h;
                tail  = t;
                old_n = was;
                return;
            }
            head = h < head ? h : head;
            tail = t < tail ? t : tail;
        }
    };
    mutable Edit               edit_xs_;      // since xs_ was made
    mutable Edit               edit_lines_;   // since lines_ was made
    mutable bool               shown_made_   = false;   // shown_ has been made once: there is an old text to compare with
    mutable bool               shown_plain_  = false;   // what is shown is the buffer's own text, not a copy in shown_
    // text() kept up to date from what changed: the UTF-8 it was, and one
    // place in it whose character and byte are both known (the last edit's
    // end), from which the next edit's place is a few steps.
    mutable bool               u8_ok_ = false;
    mutable size_t             u8_at_cp_ = 0, u8_at_byte_ = 0;
    // natural_size(), until the lines change.
    mutable bool               nat_ok_ = false;
    mutable float              nat_w_  = 0.0f;
    mutable size_t             nat_paragraphs_ = 0;
    mutable bool               lines_patch_  = false;   // lines_ is the table of the text edit_lines_ started from
    mutable bool               lines_any_cx_ = false;   // some line of it is laid out by cx_
    void wrap_paragraph(const std::u32string& s, int start, int end, float wrap, std::vector<Line>& out) const;
    bool patch_lines(const std::u32string& s, float wrap) const;
    bool natural_size(float& w, float& h) const;
    mutable float              adv_px_ = -1.0f, adv_letter_ = 0.0f, adv_word_ = 0.0f;
    mutable font::Face*        adv_face_ = nullptr;
    mutable Capitalization     adv_caps_ = Capitalization::MixedCase;
    mutable bool               shown_dirty_ = true;   // set through reshow()
    mutable EchoMode           shown_echo_  = EchoMode::Normal;   // what shown_ was made with
    mutable Capitalization     shown_case_  = Capitalization::MixedCase;
    mutable std::string        shown_mask_;
    mutable std::vector<Line>  lines_;
    mutable std::vector<std::unique_ptr<font::EditLine>> cx_;   // the complex lines' layouts, by line
    mutable bool               lines_rd_ = false;   // the mirroring cx_ was made under
    mutable bool               lines_jst_ = false;  // ...and whether they were justified
    mutable bool               lines_dirty_ = true;
    mutable float              lines_wrap_  = -2.0f;   // what lines_ was laid out for
    mutable float              lines_px_    = -1.0f;
    mutable WrapMode           lines_mode_  = WrapMode::NoWrap;

    float  px_           = 13.0f;   // the size last drawn or measured at
    font::Face* face_    = nullptr;  // the face then; null is the default
    bool        fake_italic_ = false;  // font_italic with no italic face: slanted when drawn
    float  scale_        = 1.0f;    // the display scale then
    float  scroll_       = 0.0f;    // px the text is scrolled left by
    float  wrap_w_       = -1.0f;   // px lines wrap at; below 0, they do not
    float  goal_x_       = 0.0f;    // the x Up and Down keep to
    bool   vertical_     = false;   // the last move was Up or Down
    bool   eol_          = false;   // End left the caret at the end of a line broken inside a word
    bool   can_paste_    = false;   // the clipboard had text when last looked at
    double pasted_look_  = -1.0e9;
    bool   focused_      = false;
    Rect   seen_bounds_{};          // the room the screen had when last ticked focused
    int    reveal_left_  = 0;       // asks left, on frames that come, to keep the caret in view
    int    follow_left_  = 0;       // frames left asking after the caret moved or the text changed
    bool   echo_editing_ = false;   // PasswordEchoOnEdit: shown as typed
    bool   ime_applying_ = false;   // what changes now came from the input method
    double now_          = 0.0;
    double blink_from_   = 0.0;

    int32_t point_     = -1;
    bool    moved_     = false;
    bool    held_      = false;
    bool    mouse_     = false;
    double  last_tap_  = -1.0e9;
    Vec2  last_tap_at_{};
    int     taps_      = 0;         // presses in a row, quickly and close by: 2 took a word, 3 the line
    int     word_from_ = -1;        // the word a double click took, while that press is held:
    int     word_to_   = -1;        // a drag goes on by words from it
};

//-----------------------------------------------------------------------------
// TextEdit
//-----------------------------------------------------------------------------

// TextEdit: editable text of any number of lines, drawn by DIL. Return
// types a line break, Up and Down move between lines, and wrapMode wraps a
// line at the width it is given. It does not scroll itself:
// put it in a Flickable. It has no validator, echoMode or maximumLength.
class TextEdit : public TextInput
{
public:
    TextEdit();

    // textFormat: the plain text and the runs over it -- dilc's for a
    // literal, RichTextEdit's and MarkdownTextEdit's parse otherwise -- and
    // the addresses the runs' links index. No runs is plain text again.
    void set_rich(const std::string& plain, const rich::Run* spans, int count);
    void add_link(const std::string& address) { links_.push_back(address); }
    const std::vector<std::string>& links() const { return links_; }
};

// A TextEdit whose `text` is markup or Markdown worked out while it runs
// (dil_rich.cpp, dil_markdown.cpp): `text` is what was written, and what
// shows -- and is selected and copied -- is its plain text.
class RichTextEdit : public TextEdit
{
public:
    void set_text(const std::string& source);
    const std::string& text() const { return source_; }

private:
    std::string source_;
};

class MarkdownTextEdit : public TextEdit
{
public:
    void set_text(const std::string& source);
    const std::string& text() const { return source_; }

private:
    std::string source_;
};

// `validator:` written on a control whose editor is a TextInput inside it --
// TextField, which is the TextInput: dilc hands the validator to the
// control's root here, and the control gives it to its editor with
// validator_take() (in either order). validator_forget() as the control goes.
void validator_to(const Item& control_root, Validator* v);
void validator_take(const Item& control_root, TextInput& editor);
void validator_forget(const Item& control_root);

} // namespace dil
