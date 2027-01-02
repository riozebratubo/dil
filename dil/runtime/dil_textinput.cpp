// DIL device runtime: TextInput and TextEdit.
//
// See dil_text_edit.h. The buffer and the validators are translation units of
// their own; this is the item: keys, the pointer, the picture, and the touch
// selection drawn above it. A TextEdit is a TextInput whose line breaks are
// text: both lay out what they show as lines, and a TextInput has one.

#include <ctype.h>
#include "dil/runtime/dil.h"
#include "dil/runtime/dil_case.h"
#include "dil/runtime/dil_screen.h"
#include "dil/runtime/dil_framework_strings.h"
#include "dil/runtime/dil_i18n.h"
#include "dil/render/dil_linebreak.h"

#include <math.h>
#include <string.h>

#include <algorithm>

namespace dil {
namespace {
// Whether there is text to offer to paste, asked of the host without reading it where the host can (iOS: no "allow paste" prompt
// on every focus); read as before elsewhere.
bool g_private_clip = false;

// The editors' clipboard: the system's, or the process's own (clipboard::set_private).
std::string clip_get()
{
    return g_private_clip ? clipboard::private_text() : clipboard_text();
}
void clip_put(const std::string& text)
{
    if (g_private_clip)
        clipboard::private_text() = text;
    else
        set_clipboard_text(text);
}

bool clip_has_text()
{
    if (g_private_clip)
        return !clipboard::private_text().empty();
    bool has = false;
    if (clipboard::has_text_known(has))
        return has;
    return !clipboard_text().empty();
}
} // namespace

namespace clipboard {
void set_private(bool on) { g_private_clip = on; }
bool is_private() { return g_private_clip; }
std::string& private_text()
{
    static std::string text;
    return text;
}
} // namespace clipboard

namespace {

const double kBlinkHalf = 0.5;   // s the cursor shows, and then hides

// How many frames after the caret moves an editor asks to have it shown.
constexpr int kFollowFrames = 3;
const double kDoubleTap = 0.4;   // s between two taps that make a double
const double kLongPress = 0.5;   // s a still finger takes to select a word
const double kPasteLook = 1.0;   // s between looks at the clipboard, for canPaste

// The bar's words, in the active language (dil_framework_strings.cpp).
std::u32string menu_label(int action)
{
    return utf32_of(framework_string((FrameworkString)action).c_str());
}

int clamp_to(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

bool printable(char32_t c)
{
    return c >= 0x20 && c != 0x7F && !(c >= 0x80 && c < 0xA0);
}

bool inside(const Rect& r, Vec2 p, float slop)
{
    return p.x >= r.x - slop && p.x <= r.x + r.w + slop && p.y >= r.y - slop && p.y <= r.y + r.h + slop;
}

// A single line takes no line breaks: each becomes a space.
std::u32string one_line(const std::u32string& s)
{
    std::u32string out;
    out.reserve(s.size());
    for (char32_t c : s)
    {
        if (c == '\r')
            continue;
        out += (c == '\n' || c == 0x2028 || c == 0x2029) ? (char32_t)' ' : c;
    }
    return out;
}

// For each byte offset of `s`, and its end, the position its character lands
// at in clean(utf32_of(s)) -- what set_text() puts in the buffer: utf32_of()'s
// reading (a code point, or U+FFFD for each byte that is not one), less the
// '\r' clean() drops (before a '\n' on several lines; every one on one line).
// Kept in step with both by hand.
std::vector<int> cleaned_positions(const std::string& s, bool multi)
{
    static const char32_t kLeast[] = { 0, 0, 0x80, 0x800, 0x10000 };
    const size_t     n = s.size();
    std::vector<int> at(n + 1, 0);
    int              out = 0;
    for (size_t i = 0; i < n;)
    {
        const unsigned char b0 = (unsigned char)s[i];
        size_t   len = 0;
        char32_t cp  = 0;
        if (b0 < 0x80)                { cp = b0;        len = 1; }
        else if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; len = 2; }
        else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; len = 3; }
        else if ((b0 & 0xF8) == 0xF0) { cp = b0 & 0x07; len = 4; }
        bool ok = len > 0 && i + len <= n;
        for (size_t k = 1; ok && k < len; ++k)
        {
            const unsigned char b = (unsigned char)s[i + k];
            ok = (b & 0xC0) == 0x80;
            cp = (cp << 6) | (b & 0x3F);
        }
        if (ok && (cp < kLeast[len] || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF))
            ok = false;
        if (!ok)
            len = 1;
        const bool dropped = b0 == '\r' && (!multi || (i + 1 < n && s[i + 1] == '\n'));
        for (size_t k = 0; k < len; ++k)
            at[i + k] = out;
        if (!dropped)
            ++out;
        i += len;
    }
    at[n] = out;
    return at;
}

// Several lines keep their breaks, each as a '\n'.
std::u32string many_lines(const std::u32string& s)
{
    std::u32string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i)
    {
        char32_t c = s[i];
        if (c == '\r')
        {
            if (i + 1 < s.size() && s[i + 1] == '\n')
                continue;
            c = '\n';
        }
        if (c == 0x2028 || c == 0x2029)
            c = '\n';
        out += c;
    }
    return out;
}

} // namespace

TextInput::TextInput()
{
    w_mode = SizeMode::Content;
    h_mode = SizeMode::Content;
    press_.attach(*this);
    watch_paint();
}

uint64_t TextInput::paint_sig() const
{
    uint64_t h = paint_mix(0, (uint64_t)(uint32_t)buf_.cursor());
    h = paint_mix(h, (uint64_t)(uint32_t)buf_.anchor());
    h = paint_mix(h, (uint64_t)(uint32_t)buf_.size());
    uint32_t f;
    memcpy(&f, &scroll_, sizeof f);
    h = paint_mix(h, f);
    memcpy(&f, &wrap_w_, sizeof f);
    h = paint_mix(h, f);
    h = paint_mix(h, (uint64_t)preedit_.size());
    h = paint_mix(h, (uint64_t)((focused_ ? 1u : 0u) | (menu_open_ ? 2u : 0u) | (echo_editing_ ? 4u : 0u) |
                                (held_ ? 8u : 0u) | ((uint32_t)grips_ << 4)));
    // The caret's half of its blink, as paint() works it out.
    const bool caret = focused_ && !read_only && fmod(now_ - blink_from_, kBlinkHalf * 2.0) < kBlinkHalf;
    h = paint_mix(h, caret ? 1u : 0u);
    // The lines paint() leaves out as off the screen (bounds_): a recording
    // made while the field sat below the fold held none of its text, and a
    // Flickable scrolling it into view only moves the recording -- an app's
    // ROR sample size showed an empty box until a step changed the number
    // (2026-10-23). The range of lines drawn, not the frame: one wholly on
    // the screen keeps its recordings as it scrolls.
    if (bounds_.w > 0.0f && bounds_.h > 0.0f)
    {
        const float lh = line_px();
        const int   n  = (int)lines().size();
        int first = 0, last = n - 1;
        if (lh > 0.0f)
        {
            // paint()'s test, solved for the line: kept while
            // top + lh >= bounds_.y and top <= the bounds' bottom.
            const double lo = ceil((double)(bounds_.y - frame.y - lh) / lh);
            const double hi = floor((double)(bounds_.y + bounds_.h - frame.y) / lh);
            first = lo > (double)first ? (lo < (double)n ? (int)lo : n) : first;
            last  = hi < (double)last ? (hi > -1.0 ? (int)hi : -1) : last;
        }
        h = paint_mix(h, (uint64_t)(uint32_t)first);
        h = paint_mix(h, (uint64_t)(uint32_t)last);
    }
    return h;
}

TextInput::~TextInput()
{
    ime_hide(*this);
}

TextEdit::TextEdit()
{
    multi_line_    = true;
    maximum_length = 2147483647;
}

std::u32string TextInput::clean(const std::u32string& s) const
{
    return multi_line_ ? many_lines(s) : one_line(s);
}

//-----------------------------------------------------------------------------
// The input method
//-----------------------------------------------------------------------------

void TextInput::ime_apply(const std::u32string& full, int sel_start, int sel_end,
                          int compose_start, int compose_end)
{
    const int  n         = (int)full.size();
    int        ss        = clamp_to(sel_start, 0, n);
    int        se        = clamp_to(sel_end, 0, n);
    int        cs        = compose_start;
    int        ce        = compose_end;
    bool       composing = cs >= 0 && ce > cs && ce <= n;

    // What is committed, and what is still being composed. A line break is one
    // '\n' (on one line, a space), as clean() writes text: a "\r\n" is one
    // break, not the two it was read as before, and every position past its
    // '\r' moves back by one.
    std::u32string   committed;
    std::u32string   composed;
    std::vector<int> dropped;   // where in `full` a '\r' before a '\n' was
    committed.reserve(full.size());
    for (size_t i = 0; i < full.size(); ++i)
    {
        char32_t ch = full[i];
        if (ch == '\r' && i + 1 < full.size() && full[i + 1] == '\n')
        {
            dropped.push_back((int)i);
            continue;
        }
        if (ch == '\r' || ch == '\n' || ch == 0x2028 || ch == 0x2029)
            ch = multi_line_ ? (char32_t)'\n' : (char32_t)' ';
        committed += ch;
    }
    if (!dropped.empty())
    {
        auto shift = [&](int p) {
            int k = 0;
            while (k < (int)dropped.size() && dropped[(size_t)k] < p)
                ++k;
            return p - k;
        };
        ss = shift(ss);
        se = shift(se);
        if (composing)
        {
            cs        = shift(cs);
            ce        = shift(ce);
            composing = ce > cs;   // only a dropped '\r' was being composed: nothing is
        }
    }
    if (composing)
    {
        composed = committed.substr((size_t)cs, (size_t)(ce - cs));
        committed.erase((size_t)cs, (size_t)(ce - cs));
        auto outside = [&](int p) { return p >= ce ? p - (ce - cs) : (p > cs ? cs : p); };
        ss = outside(ss);
        se = outside(se);
    }

    // The committed change as one edit, over the part that differs.
    ime_applying_ = true;
    bool resync   = false;
    if (committed != buf_.text())
    {
        const std::u32string& was  = buf_.text();
        size_t                head = 0;
        while (head < was.size() && head < committed.size() && was[head] == committed[head])
            ++head;
        size_t tail = 0;
        while (tail < was.size() - head && tail < committed.size() - head &&
               was[was.size() - 1 - tail] == committed[committed.size() - 1 - tail])
            ++tail;
        int            from = (int)head;
        int            to   = (int)(was.size() - tail);
        std::u32string with = committed.substr(head, committed.size() - head - tail);
        // Typed over the selection: that is the edit, when the text says so --
        // what stands before and after the selection is still there. The
        // shortest difference can be another one: all of "-A" (a mask's) typed
        // over with "A" read as its '-' deleted, which the mask puts straight
        // back, the caret left before it instead of after the letter typed
        // (review 2026-11-13b, against the same keys typed).
        if (buf_.has_selection())
        {
            const size_t a = (size_t)buf_.sel_start(), b = (size_t)buf_.sel_end();
            const size_t after = was.size() - b;
            if (committed.size() >= a + after && committed.compare(0, a, was, 0, a) == 0 &&
                committed.compare(committed.size() - after, after, was, b, after) == 0)
            {
                from = (int)a;
                to   = (int)b;
                with = committed.substr(a, committed.size() - a - after);
            }
        }
        resync = !edit(from, to, with, true, true) || buf_.text() != committed;
    }

    if (resync)
    {
        preedit_.clear();
        reshow();
        ime_applying_ = false;
        ime_update(*this, true);
        return;
    }

    preedit_     = composed;
    reshow();
    request_layout();   // what is being composed is measured with the text
    if (composing)
        buf_.move(cs, false);   // the preedit shows at the cursor
    else
        buf_.select(ss, se);
    vertical_     = false;   // the caret went where the input method put it
    blink_from_   = now_;
    ime_applying_ = false;
    // The input method still holds the "\r\n" it sent: told the text as it is,
    // or its positions run one past ours from here on.
    if (!dropped.empty())
        ime_update(*this, true);
}

void TextInput::ime_action()
{
    if (multi_line_)
        return;   // a TextEdit's Enter arrives as a key, and types a line break
    if (!preedit_.empty())
        commit(preedit_);
    if (acceptable_input())
    {
        if (on_accepted)
            on_accepted(accepted_ctx);
        if (on_editing_finished)
            on_editing_finished(editing_finished_ctx);
    }
}

//-----------------------------------------------------------------------------
// What it shows
//-----------------------------------------------------------------------------

bool TextInput::masked() const
{
    return echo_mode == EchoMode::Password ||
           (echo_mode == EchoMode::PasswordEchoOnEdit && !echo_editing_);
}

float TextInput::cell_px() const
{
    return px_ * 0.6f;
}

const std::u32string& TextInput::shown() const
{
    if (!shown_dirty_ && shown_echo_ == echo_mode && shown_mask_ == password_character &&
        shown_case_ == capitalization)
        return shown_plain_ ? buf_.text() : shown_;
    shown_dirty_ = false;
    shown_echo_  = echo_mode;
    shown_mask_  = password_character;
    shown_case_  = capitalization;
    xs_px_       = -1.0f;
    // The lines were those of the text as it is being left: they can be
    // brought up to date from what changes (patch_lines()).
    if (!lines_dirty_)
    {
        lines_patch_ = true;
        edit_lines_  = Edit{};
    }
    lines_dirty_ = true;

    size_t kept_head = 0, kept_tail = 0, was_n = 0;
    const bool known = buf_.take_change(0, kept_head, kept_tail, was_n);
    if (echo_mode == EchoMode::NoEcho)
    {
        shown_.clear();
        shown_made_    = false;
        shown_plain_   = false;
        edit_xs_.valid = false;
        adv_ok_        = false;
        lines_patch_   = false;
        return shown_;
    }
    // Shown as it is written -- nothing composed, no mask, no change of case:
    // the buffer's own text, and what changed in it is what the buffer says
    // changed. A copy of a long text, compared with the copy before, was most
    // of what a key cost (review 2026-11-13f).
    if (preedit_.empty() && !masked() &&
        (capitalization == Capitalization::MixedCase || capitalization == Capitalization::SmallCaps))
    {
        if (known && shown_made_ && shown_plain_)
            edit_xs_.add(kept_head, kept_tail, was_n);
        else
        {
            // Not known how this text came of the one measured: the advances
            // kept are of that one, and the next edit must not be taken as an
            // edit of it. Without this a text written whole (as long as the
            // one before), looked at by displayText alone and then edited --
            // all before anything measured it -- kept the old text's widths
            // for the characters the edit left alone (review 2026-11-13g).
            edit_xs_.valid = false;
            adv_ok_        = false;
            lines_patch_   = false;
        }
        if (!shown_plain_)
            std::u32string().swap(shown_);
        shown_plain_ = true;
        shown_made_  = true;
        return buf_.text();
    }
    if (shown_plain_)
        shown_made_ = false;   // no copy of what was shown: nothing to compare with
    shown_plain_ = false;
    std::u32string s = buf_.text();
    if (!preedit_.empty())
        s.insert((size_t)buf_.cursor(), preedit_);
    if (masked())
    {
        const std::u32string mask = utf32_of(password_character);
        const char32_t       m    = mask.empty() ? (char32_t)0x25CF : mask[0];
        for (char32_t& ch : s)
            ch = m;
    }
    else if (capitalization != Capitalization::MixedCase && capitalization != Capitalization::SmallCaps)
    {
        bool in_word = false;
        for (char32_t& ch : s)
        {
            const uint32_t c = (uint32_t)ch;
            if (capitalization == Capitalization::AllUppercase)
                ch = (char32_t)ucase::to_upper(c);
            else if (capitalization == Capitalization::AllLowercase)
                ch = (char32_t)ucase::to_lower(c);
            else if (!in_word && ucase::is_letter(c))
                ch = (char32_t)ucase::to_upper(c);
            // Capitalize's word, as a Text's (dil_case.h capitalize()).
            in_word = ucase::is_letter(c) || (c >= '0' && c <= '9') || c == '\'';
        }
    }
    // What of it is as it was, from the start and from the end.
    if (shown_made_)
    {
        const size_t n = s.size(), o = shown_.size();
        size_t       head = (size_t)(std::mismatch(s.begin(), s.begin() + (std::ptrdiff_t)(n < o ? n : o), shown_.begin()).first -
                                     s.begin());
        size_t       tail = 0;
        while (tail < n - head && tail < o - head && s[n - 1 - tail] == shown_[o - 1 - tail])
            ++tail;
        edit_xs_.add(head, tail, o);
    }
    else
    {
        edit_xs_.valid = false;
        adv_ok_        = false;
        lines_patch_   = false;
    }
    shown_made_ = true;
    shown_      = std::move(s);
    return shown_;
}

float TextInput::x_of(int pos) const
{
    const std::u32string& s = shown();
    if (xs_px_ != px_ || xs_face_ != face() || xs_.size() != s.size() + 1 || xs_letter_ != letter_spacing ||
        xs_word_ != word_spacing || xs_caps_ != capitalization)
    {
        const bool dots = masked() && password_character.empty();
        jx_.clear();   // made again with the lines
        resolve_rich();
        // Spaced and in small capitals as draw() puts the glyphs (edit_style()).
        const font::Style base = edit_style();
        const Edit        edit = edit_xs_;
        edit_xs_.valid         = false;

        // Plain text in one face: a character's advance is its own, and its
        // kerning the pair's, so after an edit only the characters that are
        // new -- and the one after them, for its new neighbour -- are asked
        // of the face again. Every key in a document of 8000 lines asked for
        // all 130 000 of them (review 2026-11-13e).
        //
        // A position is counted from the start of its paragraph, not of the
        // text (review 2026-11-13f): every reader takes the difference of two
        // positions on one line, and counted so an edit moves nothing outside
        // its own paragraph -- the positions after it are the ones they were,
        // a few places further along -- and each paragraph's are the same
        // numbers whatever is written before it.
        if (!dots && rich_cp_.empty())
        {
            const size_t n    = s.size();
            const bool   same = adv_ok_ && adv_px_ == px_ && adv_face_ == face() && adv_letter_ == letter_spacing &&
                                adv_word_ == word_spacing && adv_caps_ == capitalization;
            const bool   inc  = same && edit.valid && adv_.size() == edit.old_n && xs_.size() == edit.old_n + 1 &&
                                edit.head + edit.tail <= n && edit.head + edit.tail <= edit.old_n;
            const size_t old_n = inc ? edit.old_n : 0;
            const size_t head  = inc ? edit.head : 0;
            const size_t tail  = inc ? edit.tail : 0;
            auto kerned = [&](size_t i) {
                return i > 0 && s[i] != '\n' && s[i - 1] != '\n' && s[i] != 0xAD && s[i - 1] != 0xAD
                           ? font::kern(base, s[i - 1], s[i]) : 0.0f;
            };
            if (!inc)
                xs_.assign(n + 1, 0.0f);
            else if (n != old_n)
            {
                // The end slides to where it now stands, positions and all.
                const size_t most = n > old_n ? n : old_n;
                adv_.resize(most);
                adv_kern_.resize(most);
                xs_.resize(most + 1);
                if (tail > 0)
                {
                    slide(adv_.data() + (n - tail), adv_.data() + (old_n - tail), tail);
                    slide(adv_kern_.data() + (n - tail), adv_kern_.data() + (old_n - tail), tail);
                    slide(xs_.data() + (n - tail) + 1, xs_.data() + (old_n - tail) + 1, tail);
                }
            }
            adv_.resize(n);
            adv_kern_.resize(n);
            xs_.resize(n + 1);
            if (tail > 0)
                adv_kern_[n - tail] = kerned(n - tail);   // the first of the end has a new neighbour
            for (size_t i = head; i < n - tail; ++i)
            {
                adv_kern_[i] = kerned(i);
                adv_[i]      = s[i] == '\n' ? 0.0f : font::advance(base, s[i]);
            }
            adv_ok_     = true;
            adv_px_     = px_;
            adv_face_   = face();
            adv_letter_ = letter_spacing;
            adv_word_   = word_spacing;
            adv_caps_   = capitalization;
            // Summed from the character before the first that changed, to the
            // end of the paragraph the change ends in: before and after that
            // the sums are the ones already made, addition for addition.
            const size_t first = inc && head > 0 ? head - 1 : 0;
            if (first == 0)
                xs_[0] = n > 0 ? adv_kern_[0] : 0.0f;
            for (size_t i = first; i < n; ++i)
            {
                if (i > first)
                    xs_[i] = xs_[i] + adv_kern_[i];
                xs_[i + 1] = s[i] == '\n' ? 0.0f : xs_[i] + adv_[i];
                if (inc && s[i] == '\n' && i >= n - tail)
                    break;
            }
            if (inc && lines_patch_)
                edit_lines_.add(head, tail, old_n);
            else
                lines_patch_ = false;
        }
        else
        {
            adv_ok_      = false;
            lines_patch_ = false;
            xs_.assign(s.size() + 1, 0.0f);
        }
        size_t      ri = 0;   // the run at or after i: they are in order
        font::Face* pf = nullptr;   // the face and size of the character before, kerned to
        float       pp = 0.0f;
        for (size_t i = 0; i < s.size() && !adv_ok_; ++i)
        {
            while (ri < rich_cp_.size() && rich_cp_[ri].to <= (int)i)
                ++ri;
            const RichCp* r = ri < rich_cp_.size() && rich_cp_[ri].from <= (int)i ? &rich_cp_[ri] : nullptr;
            font::Style st = base;
            if (r)
                st = spaced(r->style());
            // Kerned as a Text is: the caret before s[i] is where s[i] is drawn.
            font::Face* const f  = r ? r->face : face();
            const float       px = r ? r->run_px : px_;
            if (!dots && i > 0 && f == pf && px == pp && s[i] != '\n' && s[i - 1] != '\n' && s[i] != 0xAD &&
                s[i - 1] != 0xAD)
                xs_[i] += font::kern(st, s[i - 1], s[i]);
            pf = f;
            pp = px;
            xs_[i + 1] = s[i] == '\n' ? 0.0f : xs_[i] + (dots ? cell_px() : font::advance(st, s[i]));
        }
        xs_px_       = px_;
        xs_face_     = face();
        xs_letter_   = letter_spacing;
        xs_word_     = word_spacing;
        xs_caps_     = capitalization;
        lines_dirty_ = true;
    }
    const size_t at = (size_t)clamp_to(pos, 0, (int)s.size());
    return jx_.size() == xs_.size() ? jx_[at] : xs_[at];
}

// A position in the text as a position in what is shown: past the cursor, the
// preedit is in between.
int TextInput::display_pos(int text_pos) const
{
    if (echo_mode == EchoMode::NoEcho)
        return 0;
    return text_pos < buf_.cursor() ? text_pos : text_pos + (int)preedit_.size();
}

// And back: inside the preedit is where the preedit is, the cursor.
int TextInput::text_pos(int shown_pos) const
{
    if (echo_mode == EchoMode::NoEcho)
        return 0;
    if (!preedit_.empty())
    {
        const int c = buf_.cursor(), pe = (int)preedit_.size();
        if (shown_pos > c + pe)
            shown_pos -= pe;
        else if (shown_pos > c)
            shown_pos = c;
    }
    return clamp_to(shown_pos, 0, buf_.size());
}

// What is shown, as lines: a TextInput's one, or a TextEdit's, broken at each
// line break and, with a wrap mode, wherever a line grows past the width.
const std::vector<TextInput::Line>& TextInput::lines() const
{
    const std::u32string& s    = shown();
    x_of(0);   // brings xs_ up to date, which may say the lines are stale
    // A hair of slack: the caret positions are sums of advances, and ten advances added one by one can come out
    // a rounding error past the same width written as ten times one (a monospace face at 7.83 px does).
    const float           wrap = (multi_line_ && wrap_mode != WrapMode::NoWrap) ? (wrap_w_ > 0.0f ? wrap_w_ + 0.001f : wrap_w_) : -1.0f;
    const bool same_keys = lines_wrap_ == wrap && lines_px_ == px_ && lines_mode_ == wrap_mode &&
                           lines_rd_ == mirrored() && lines_jst_ == (h_align == Align::Justify);
    if (!lines_dirty_ && same_keys)
        return lines_;
    // An edit, and the lines of the text before it: only the paragraphs it
    // touched are broken into lines again.
    const bool patch = same_keys && lines_patch_ && edit_lines_.valid;
    lines_patch_      = false;
    edit_lines_.valid = false;
    nat_ok_ = false;
    if (patch && patch_lines(s, wrap))
    {
        lines_dirty_ = false;
        return lines_;
    }
    lines_rd_  = mirrored();
    lines_jst_ = h_align == Align::Justify;
    lines_dirty_ = false;
    lines_wrap_  = wrap;
    lines_px_    = px_;
    lines_mode_  = wrap_mode;
    lines_.clear();

    const int n = (int)s.size();
    int start = 0;
    for (int i = 0; i <= n; ++i)
    {
        if (i < n && s[(size_t)i] != '\n')
            continue;
        wrap_paragraph(s, start, i, wrap, lines_);
        start = i + 1;
    }

    // Text.AlignJustify, a TextEdit's: every line that wraps -- not one a line
    // break or the end ends -- gets its inner spaces widened until it fills the
    // width, as a Text's (font::justify_space()); the positions with them are
    // what x_of() answers from here.
    jx_.clear();
    jextra_.assign(lines_.size(), 0.0f);
    if (multi_line_ && h_align == Align::Justify && wrap > 0.0f && !masked())
    {
        bool any = false;
        for (size_t li = 0; li + 1 < lines_.size(); ++li)
        {
            const Line& l = lines_[li];
            if (lines_[li + 1].from != l.to)
                continue;   // a line break ends it
            int seen = l.to;
            while (seen > l.from && s[(size_t)seen - 1] == ' ')
                --seen;
            int spaces = 0;
            for (int k = l.from; k < seen; ++k)
                spaces += s[(size_t)k] == ' ';
            if (spaces > 0 && l.width < wrap_w_)
            {
                jextra_[li] = (wrap_w_ - l.width) / (float)spaces;
                any         = true;
            }
        }
        if (any)
        {
            jx_.assign(xs_.size(), 0.0f);
            jx_[0] = xs_[0];
            size_t li = 0;
            for (int k = 0; k < n; ++k)
            {
                while (li + 1 < lines_.size() && lines_[li + 1].from <= k)
                    ++li;
                const float extra = s[(size_t)k] == ' ' ? jextra_[li] : 0.0f;
                jx_[(size_t)k + 1] = jx_[(size_t)k] + (xs_[(size_t)k + 1] - xs_[(size_t)k]) + extra;
            }
        }
    }

    // The lines that need more than a glyph per character, laid out whole.
    cx_.clear();
    cx_.resize(lines_.size());
    if (rich_cp_.empty() && !(masked() && password_character.empty()))
    {
        const font::Style st = edit_style();
        for (size_t i = 0; i < lines_.size(); ++i)
        {
            if (!font::edit_complex(st, s, (size_t)lines_[i].from, (size_t)lines_[i].to))
                continue;
            auto e = std::make_unique<font::EditLine>();
            font::edit_layout(*e, st, s, (size_t)lines_[i].from, (size_t)lines_[i].to);
            if (!e->cx)
                continue;
            lines_[i].cx    = true;
            lines_[i].rtl   = e->rtl;
            lines_[i].width = font::edit_width(*e);
            cx_[i]          = std::move(e);
        }
    }
    lines_any_cx_ = false;
    for (const Line& l : lines_)
        lines_any_cx_ = lines_any_cx_ || l.cx;
    return lines_;
}

// One paragraph, [start, end), as the lines it takes at `wrap` (not wrapped
// when that is not above 0), added to `out`.
void TextInput::wrap_paragraph(const std::u32string& s, int start, int end, float wrap, std::vector<Line>& out) const
{
    const int i = end;
    // A line that ends where it wraps does not count the spaces it ends with.
    auto push = [&](int from, int to, bool soft) {
        int seen = to;
        while (soft && seen > from && s[(size_t)seen - 1] == ' ')
            --seen;
        out.push_back({ from, to, xs_[(size_t)seen] - xs_[(size_t)from] });
    };
    // A paragraph, [start, i), wrapped greedily. Where a line may break is
    // Unicode's answer (UAX #14), as a Text's and here: after a hyphen,
    // between ideographs, not only at a space -- a paragraph of Chinese or
    // a long "a-b-c" ran past the edge under WordWrap and broke anywhere
    // under Wrap. Asked only of a paragraph that has to wrap.
    std::vector<uint8_t> brk;
    auto may_break = [&](int q) {   // before s[q], start < q < i
        if (brk.empty())
        {
            brk.resize((size_t)(i - start) + 1);
            linebreak::breaks(s.data() + start, (size_t)(i - start), brk.data());
        }
        return brk[(size_t)(q - start)] != linebreak::kNone;
    };
    int from = start;
    for (;;)
    {
        if (wrap <= 0.0f || xs_[(size_t)i] - xs_[(size_t)from] <= wrap)
        {
            push(from, i, false);
            break;
        }
        int fit = from + 1;   // [from, fit) fits, and holds at least one character
        while (fit < i && xs_[(size_t)fit + 1] - xs_[(size_t)from] <= wrap)
            ++fit;

        int cut = fit;
        if (wrap_mode != WrapMode::WrapAnywhere)
        {
            int space = -1;   // the last place that fits where a line may break
            // Spaces right at the edge hang past it: the break is after them.
            int hung = fit;
            while (hung < i && s[(size_t)hung] == ' ')
                ++hung;
            if (hung > fit && (hung >= i || may_break(hung)))
                space = hung;
            for (int q = fit; q > from && space < 0; --q)
                if (may_break(q))
                    space = q;
            if (space > from)
            {
                cut = space;
            }
            else if (wrap_mode == WrapMode::WordWrap)
            {
                // A word longer than the line runs on past it, to the next
                // place a line may break.
                cut = fit;
                while (cut < i && !may_break(cut))
                    ++cut;
            }
        }
        while (cut < i && s[(size_t)cut] == ' ')
            ++cut;   // the spaces at a break stay with the line that ends there
        if (cut >= i)
        {
            push(from, i, false);
            break;
        }
        push(from, cut, true);
        from = cut;
    }
}

// lines_ brought up to date after an edit (edit_lines_): the paragraphs it
// reached are broken into lines again and the lines after them are the ones
// they were, further along. With positions counted from each paragraph's
// start (x_of()) those are the same lines the whole text broken afresh gives.
// False when it cannot say so -- a line laid out by cx_, a justified text --
// and the whole table is made again.
bool TextInput::patch_lines(const std::u32string& s, float wrap) const
{
    const int n = (int)s.size(), old_n = (int)edit_lines_.old_n;
    const int head = (int)edit_lines_.head, tail = (int)edit_lines_.tail;
    if (lines_.empty() || lines_any_cx_ || !rich_cp_.empty() || head + tail > n || head + tail > old_n ||
        (h_align == Align::Justify && multi_line_) || (masked() && password_character.empty()))
        return false;
    const int delta = n - old_n;
    // From the start of the paragraph the change begins in to the end of the one it ends in.
    int ps = head;
    while (ps > 0 && s[(size_t)ps - 1] != '\n')
        --ps;
    int pe = n - tail;
    while (pe < n && s[(size_t)pe] != '\n')
        ++pe;
    const int pe_old = pe - delta;
    const auto by_from = [](const Line& l, int at) { return l.from < at; };
    const auto a       = std::lower_bound(lines_.begin(), lines_.end(), ps, by_from);
    const auto b       = std::lower_bound(lines_.begin(), lines_.end(), pe_old + 1, by_from);
    if (a == lines_.end() || a->from != ps || b < a)
        return false;

    static thread_local std::vector<Line> fresh;
    fresh.clear();
    int start = ps;
    for (int i = ps; i <= pe; ++i)
    {
        if (i < pe && s[(size_t)i] != '\n')
            continue;
        wrap_paragraph(s, start, i, wrap, fresh);
        start = i + 1;
    }
    const font::Style st = edit_style();
    for (const Line& l : fresh)
        if (font::edit_complex(st, s, (size_t)l.from, (size_t)l.to))
            return false;

    const size_t ia = (size_t)(a - lines_.begin()), ib = (size_t)(b - lines_.begin());
    if (delta != 0)
        for (size_t k = ib; k < lines_.size(); ++k)
        {
            lines_[k].from += delta;
            lines_[k].to += delta;
        }
    if (fresh.size() == ib - ia)
        std::copy(fresh.begin(), fresh.end(), lines_.begin() + (std::ptrdiff_t)ia);
    else
    {
        lines_.erase(lines_.begin() + (std::ptrdiff_t)ia, lines_.begin() + (std::ptrdiff_t)ib);
        lines_.insert(lines_.begin() + (std::ptrdiff_t)ia, fresh.begin(), fresh.end());
    }
    jx_.clear();
    jextra_.assign(lines_.size(), 0.0f);
    cx_.clear();
    cx_.resize(lines_.size());
    return true;
}

font::Style TextInput::edit_style() const
{
    font::Style st;
    st.face        = face();
    st.px          = px_;
    st.fake_italic = fake_italic_;
    st.rtl_default = mirrored();
    st.lang        = i18n::current_language();
    st.tab_stops   = false;   // the caret's x_of() is the characters' own advances
    return spaced(st);
}

// `st` with this editor's letter and word spacing and its small capitals.
font::Style TextInput::spaced(font::Style st) const
{
    st.letter_spacing = letter_spacing;
    st.word_spacing   = word_spacing;
    st.small_caps     = capitalization == Capitalization::SmallCaps;
    return st;
}

// x of a shown position from the left edge of its line's text.
float TextInput::lx(int li, int pos) const
{
    const std::vector<Line>& ls = lines();
    const Line& l = ls[(size_t)li];
    if (l.cx && cx_[(size_t)li])
        return font::edit_caret_x(*cx_[(size_t)li], (size_t)pos);
    return x_of(pos) - x_of(l.from);
}

// Whether a line reads right to left: its own paragraph direction when it has one; a
// line of plain text does when it has no letter to say otherwise and the layout is mirrored.
bool TextInput::line_rtl(int li) const
{
    const std::vector<Line>& ls = lines();
    if (ls.empty())
        return mirrored();
    const Line& l = ls[(size_t)clamp_to(li, 0, (int)ls.size() - 1)];
    if (l.cx)
        return l.rtl;
    if (!mirrored())
        return false;
    const std::u32string& s = shown();
    for (int i = l.from; i < l.to; ++i)
        if ((s[(size_t)i] >= 'A' && s[(size_t)i] <= 'Z') || (s[(size_t)i] >= 'a' && s[(size_t)i] <= 'z') ||
            s[(size_t)i] >= 0xC0)
            return false;
    return true;
}

// implicit alignment follows the text; a written one is mirrored with the layout.
Align TextInput::line_align(int li) const
{
    if (h_align == Align::Implicit || h_align == Align::Justify)
        return line_rtl(li) ? Align::End : Align::Start;
    return mirror_align(h_align);
}

// The line a shown position is on. A position where a line wraps is the next
// line's start; one before a line break is the end of its own.
// The lines' starts only grow, so this is a binary search: painting a long
// TextEdit asks it for every line it draws (review 2026-11-05d).
int TextInput::line_of(int shown_pos) const
{
    const std::vector<Line>& ls = lines();
    const auto after = std::upper_bound(ls.begin(), ls.end(), shown_pos,
                                        [](int p, const Line& l) { return p < l.from; });
    const int i = (int)(after - ls.begin()) - 1;
    return i > 0 ? i : 0;
}

// Where a line's first position is on the screen.
// On the whole pixel at or before it, where font::draw() starts the line's
// glyphs: the selection, the caret, the preedit's underline and hit testing
// then measure from where the glyphs are, rather than up to a pixel right of
// them wherever the box or the scroll sits between two pixels.
float TextInput::line_left(int line) const
{
    if (!multi_line_)
        return font::snap_down(text_left());
    const Line& l    = lines()[(size_t)line];
    const float room = frame.w - cursor_px();
    float       off  = 0.0f;
    if (l.width < room)
    {
        const Align a = line_align(line);
        if (a == Align::Center)
            off = (room - l.width) * 0.5f;
        else if (a == Align::End)
            off = room - l.width;
    }
    return font::snap_down(frame.x + off);
}

// A shown position on the screen: its x, and the top of its line.
Vec2 TextInput::caret(int shown_pos) const
{
    const int   li = line_of(shown_pos);
    const Line& l  = lines()[(size_t)li];
    (void)l;
    return Vec2(line_left(li) + lx(li, shown_pos),
                  frame.y + (float)li * line_px());
}

// The line the cursor is on. A position where a line was broken inside a
// word is both that line's end and the next one's start; it is the start,
// unless End put the caret there (eol_), when it is the end of the line it
// was pressed on -- End took the caret down to the next line, and pressed
// again walked on down the paragraph (review 2026-11-13c).
int TextInput::cursor_line() const
{
    const int p  = display_pos(buf_.cursor());
    const int li = line_of(p);
    const std::vector<Line>& ls = lines();
    if (eol_ && multi_line_ && li > 0 && li < (int)ls.size() && ls[(size_t)li].from == p && ls[(size_t)li - 1].to == p)
        return li - 1;
    return li;
}

// Where the cursor is drawn: caret() of its position, on cursor_line().
Vec2 TextInput::cursor_caret() const
{
    const int p  = display_pos(buf_.cursor());
    const int li = lines().empty() ? 0 : cursor_line();
    if (lines().empty() || li == line_of(p))
        return caret(p);
    return Vec2(line_left(li) + lx(li, p), frame.y + (float)li * line_px());
}

// As Text::style() works its lineHeight out (dil.cpp), the absolute one in dp.
float TextInput::line_px(float px) const
{
    const float font_h = font::line_height(px);
    const float h      = line_height_fixed ? line_height * scale_ : line_height * font_h;
    return h > 0.0f ? h : font_h;
}

Rect TextInput::ime_caret_rect() const
{
    // Where it is drawn (drawn()): a field in a scaled holder had the input
    // method's list at the caret's place unscaled.
    if (lines().empty())
        return drawn(Rect{ frame.x, frame.y, 1.0f, frame.h });
    const Vec2 at = cursor_caret();
    return drawn(Rect{ at.x, at.y, 1.0f, line_px() });
}

float TextInput::content_width() const
{
    float w = 0.0f;
    for (const Line& l : lines())
        if (l.width > w)
            w = l.width;
    return w;
}

float TextInput::content_height() const
{
    return (float)lines().size() * line_px();
}

int TextInput::line_count() const
{
    return (int)lines().size();
}

std::string TextInput::display_text() const
{
    // font.capitalization is how it is drawn, not what it shows: what
    // displayText is the typed text there, as it is with no capitalization.
    if (capitalization != Capitalization::MixedCase && capitalization != Capitalization::SmallCaps && !masked() &&
        echo_mode != EchoMode::NoEcho)
    {
        std::u32string s = buf_.text();
        if (!preedit_.empty())
            s.insert((size_t)buf_.cursor(), preedit_);
        return utf8_of(s);
    }
    return utf8_of(shown());
}

const std::string& TextInput::text() const
{
    if (text_dirty_)
    {
        // What the buffer kept of the text is kept of its UTF-8 too: the
        // bytes between are written again, and no more. Every key in a long
        // text wrote all of it (review 2026-11-13f).
        const std::u32string& t = buf_.text();
        size_t      head = 0, tail = 0, old_n = 0;
        const bool  known = buf_.take_change(1, head, tail, old_n);
        const auto  lead  = [&](size_t i) { return ((unsigned char)text_utf8_[i] & 0xC0) != 0x80; };
        // The byte a character starts at, from the nearest place known.
        const auto  byte_of = [&](size_t cp, size_t from_cp, size_t from_byte) {
            size_t at = from_byte;
            for (; from_cp < cp && at < text_utf8_.size(); ++from_cp)
                for (++at; at < text_utf8_.size() && !lead(at); ++at) {}
            for (; from_cp > cp && at > 0; --from_cp)
                for (--at; at > 0 && !lead(at); --at) {}
            return at;
        };
        const auto  far = [](size_t a, size_t b) { return a > b ? a - b : b - a; };
        if (known && u8_ok_)
        {
            if (head < old_n || old_n != t.size())
            {
                size_t from_cp = 0, from_byte = 0;
                if (far(old_n, head) < far(from_cp, head))
                {
                    from_cp   = old_n;
                    from_byte = text_utf8_.size();
                }
                if (u8_at_cp_ <= old_n && u8_at_byte_ <= text_utf8_.size() && far(u8_at_cp_, head) < far(from_cp, head))
                {
                    from_cp   = u8_at_cp_;
                    from_byte = u8_at_byte_;
                }
                const size_t b0  = byte_of(head, from_cp, from_byte);
                const size_t gone = old_n - tail - head;
                const size_t b1  = gone < tail ? byte_of(old_n - tail, head, b0)
                                               : byte_of(old_n - tail, old_n, text_utf8_.size());
                const std::string in = utf8_of(t, head, t.size() - tail);
                text_utf8_.replace(b0, b1 - b0, in);
                u8_at_cp_   = t.size() - tail;
                u8_at_byte_ = b0 + in.size();
            }
        }
        else
        {
            text_utf8_  = utf8_of(t);
            u8_at_cp_   = 0;
            u8_at_byte_ = 0;
        }
        u8_ok_      = true;
        text_dirty_ = false;
    }
    return text_utf8_;
}

std::string TextInput::selected_text() const
{
    return utf8_of(buf_.text(), (size_t)buf_.sel_start(), (size_t)buf_.sel_end());
}

bool TextInput::acceptable_input() const
{
    if (mask_.active() && !mask_.complete(buf_.text()))
        return false;
    return !validator || validator->validate(buf_.text()) == Validator::Acceptable;
}

bool TextInput::can_paste() const
{
    return !read_only && can_paste_;
}

Rect TextInput::position_to_rectangle(int pos) const
{
    const float lh = line_px();
    if (lines().empty())
        return Rect{ 0.0f, 0.0f, cursor_px(), lh };
    pos           = clamp_to(pos, 0, length());
    // The cursor's own place is where it is drawn (cursor_caret()).
    const Vec2 at = pos == buf_.cursor() ? cursor_caret() : caret(display_pos(pos));
    return Rect{ at.x - frame.x, at.y - frame.y, cursor_px(), lh };
}

// What copy and cut hand the clipboard: the selection, with copy_replace's
// pairs swapped in.
static std::string replaced_for_clipboard(std::string s, const std::vector<std::string>& pairs)
{
    for (size_t i = 0; i + 1 < pairs.size(); i += 2)
    {
        const std::string& from = pairs[i];
        const std::string& to   = pairs[i + 1];
        if (from.empty())
            continue;
        for (size_t at = s.find(from); at != std::string::npos; at = s.find(from, at + to.size()))
            s.replace(at, from.size(), to);
    }
    return s;
}

int TextInput::position_at(float at) const
{
    return position_at(at, 0.0f);
}

int TextInput::position_at(float at_x, float at_y) const
{
    if (echo_mode == EchoMode::NoEcho)
        return 0;
    const std::vector<Line>& ls = lines();
    const float              lh = line_px();
    const int                li = multi_line_ ? clamp_to((int)floor(at_y / lh), 0, (int)ls.size() - 1) : 0;
    const Line&              l  = ls[(size_t)li];
    if (l.cx && cx_[(size_t)li])
    {
        int p = (int)font::edit_position_at(*cx_[(size_t)li], frame.x + at_x - line_left(li));
        p     = clamp_to(p, l.from, l.to);
        if (p == l.to && p > l.from && li + 1 < (int)ls.size() && ls[(size_t)li + 1].from == l.to)
            --p;
        return text_pos(p);
    }
    const float              local = frame.x + at_x - line_left(li) + x_of(l.from);

    int best = l.from;
    while (best < l.to && x_of(best + 1) <= local)
        ++best;
    if (best < l.to && local - x_of(best) > x_of(best + 1) - local)
        ++best;
    // Past the end of a line that wraps is still on it: its last position.
    if (best == l.to && best > l.from && li + 1 < (int)ls.size() && ls[(size_t)li + 1].from == l.to)
        --best;
    return text_pos(best);
}

// Whether a point is past the last character of a line broken inside a
// word: position_at() answers the position before that character there (the
// line's end is the next line's start), and a click or an Up or Down that
// lands there puts the caret at the line's end instead (eol_).
int TextInput::line_end_at(float at_x, float at_y) const
{
    if (!multi_line_ || echo_mode == EchoMode::NoEcho)
        return -1;
    const std::vector<Line>& ls = lines();
    const float              lh = line_px();
    const int                li = clamp_to((int)floor(at_y / lh), 0, (int)ls.size() - 1);
    const Line&              l  = ls[(size_t)li];
    if (li + 1 >= (int)ls.size() || ls[(size_t)li + 1].from != l.to || l.to <= l.from || l.cx ||
        shown()[(size_t)l.to - 1] == U' ')
        return -1;
    const float text_x    = frame.x + at_x - line_left(li);
    const float last = lx(li, l.to - 1), end = lx(li, l.to);
    return text_x - last > end - text_x ? text_pos(l.to) : -1;
}

float TextInput::cursor_px() const
{
    if (cursor_width > 0.0f)
        return cursor_width;
    return scale_ > 1.0f ? (float)floor(scale_ + 0.5f) : 1.0f;
}

// Where a TextInput's text starts on the screen: aligned when it fits, and
// scrolled when it does not.
float TextInput::text_left() const
{
    const float cw   = content_width();
    const float room = frame.w - cursor_px();
    float       off  = 0.0f;
    if (cw <= room)
    {
        const Align a = line_align(0);
        if (a == Align::Center)
            off = (room - cw) * 0.5f;
        else if (a == Align::End)
            off = room - cw;
        return frame.x + off;
    }
    return frame.x - scroll_;
}

void TextInput::keep_cursor_in_view()
{
    // A TextEdit does not scroll itself: a Flickable around it does.
    if (multi_line_)
    {
        scroll_ = 0.0f;
        return;
    }
    const float cw   = content_width();
    const float room = frame.w - cursor_px();
    if (cw <= room)
    {
        scroll_ = 0.0f;
        return;
    }
    // Without the keyboard there is no caret to keep in view, and the line
    // is shown from where it starts (its right-hand end, a line that runs
    // right to left): a field set to a text longer than itself showed the
    // text's end, the caret being there, and "...e box it drops from" says
    // less than how it begins (controls audit 2027-01-01). Not while a
    // selection that persists is shown, which is wherever it was made.
    // (active_focus() too: the focus just given is `focused_` from the next tick.)
    if (auto_scroll && !focused_ && !active_focus() && !(persistent_selection && buf_.has_selection()))
    {
        scroll_ = line_rtl(0) ? cw - room : 0.0f;
        return;
    }
    if (auto_scroll)
    {
        const float cx = lx(0, display_pos(buf_.cursor()));
        if (cx - scroll_ > room)
            scroll_ = cx - room;
        // The line is drawn from a whole pixel (line_left() floors), so a
        // scroll of exactly `cx` left the caret up to a pixel before the box:
        // cut away, and at one pixel wide not on the picture at all. The
        // scroll that puts the snapped line's caret on or after the edge.
        if (font::snap_down(frame.x - scroll_) + cx < frame.x)
            scroll_ = frame.x - ceilf(frame.x - cx);
    }
    if (scroll_ > cw - room)
        scroll_ = cw - room;
    if (scroll_ < 0.0f)
        scroll_ = 0.0f;
}

//-----------------------------------------------------------------------------
// Editing
//-----------------------------------------------------------------------------

void TextInput::changed(bool by_user)
{
    // Rich text is shown, not edited: typing into it makes it plain.
    if (by_user && !rich_cp_.empty())
    {
        rich_cp_.clear();
        links_.clear();
        xs_px_ = -1.0f;
    }
    text_dirty_  = true;
    vertical_    = false;
    eol_         = false;
    reshow();
    blink_from_  = now_;
    repaint(this);   // what is shown has changed (P1)
    // Typed, nothing else would lay it out: a TextArea grows as the lines
    // come. reshow() above has marked it to be measured again.
    if (by_user)
        request_layout();
    // The input method keeps its own copy of the text, so it hears of every
    // change it did not make: an edit by a key moves its selection, and
    // anything else starts it again.
    if (focused_ && !ime_applying_)
        ime_update(*this, !by_user);
    if (by_user)
        hide_grips();
    if (focused_)
        follow_caret();
    if (by_user && on_text_edited)
        on_text_edited(text_edited_ctx);
}

void TextInput::moved()
{
    // Up and Down keep to the x they started from only while nothing else moves
    // the caret: a click, a select() or a commit in between starts again from
    // where it now is (Up, a click elsewhere, Down went to the old column).
    // The Up and Down keys set it again after they call this.
    vertical_ = false;
    eol_      = false;
    if (!preedit_.empty())
        reshow();   // the text being composed moves with the caret
    blink_from_  = now_;
    if (focused_ && !ime_applying_)
        ime_update(*this, false);
    if (focused_)
        follow_caret();
}

// The caret moved, or the text under it changed: what scrolls around the
// editor keeps it in view, as TextArea in a ScrollView does -- a new
// line typed at the bottom brings the view down with it. A few frames of
// asking, since a TextArea that grew is only laid out at its new height on
// the next of them.
void TextInput::follow_caret()
{
    follow_left_ = kFollowFrames;
    want_next_frame();
}

// How long a text counts as: its UTF-16 units, two for a character outside the
// BMP. Of s[from, to).
static int utf16_units(const std::u32string& s, size_t from, size_t to)
{
    int units = 0;
    for (size_t i = from; i < to && i < s.size(); ++i)
        units += s[i] > 0xFFFF ? 2 : 1;
    return units;
}

// `s` cut to at most `units` UTF-16 units, never half a surrogate pair -- where
// Where maximumLength would leave the first half, the character goes whole.
static void fit_utf16(std::u32string& s, int units)
{
    if (units <= 0)
    {
        s.clear();
        return;
    }
    int used = 0;
    for (size_t i = 0; i < s.size(); ++i)
    {
        used += s[i] > 0xFFFF ? 2 : 1;
        if (used > units)
        {
            s.resize(i);
            return;
        }
    }
}

// Whether the validator keeps `next` out. Only a text it does not already
// refuse is guarded (the input was valid): what a program wrote may be
// invalid, and the person must be able to edit their way out of it -- with
// every edit refused, Backspace did nothing in a field showing "12a".
bool TextInput::refused_by_validator(const std::u32string& next) const
{
    return validator && validator->validate(next) == Validator::Invalid &&
           validator->validate(buf_.text()) != Validator::Invalid;
}

bool TextInput::edit(int from, int to, std::u32string with, bool typing, bool by_user, bool program)
{
    if (read_only && !program)
        return false;
    const int n = buf_.size();
    from = clamp_to(from, 0, n);
    to   = clamp_to(to, from, n);

    // PasswordEchoOnEdit: typing starts the text again, shown as it is typed
    // until focus leaves.
    if (typing && echo_mode == EchoMode::PasswordEchoOnEdit && !echo_editing_)
    {
        echo_editing_ = true;
        reshow();
        from          = 0;
        to            = n;
    }

    // maximumLength counts, in UTF-16 units: an emoji is two.
    // (Counted only when there is a limit the text could reach: every key in
    // a long TextEdit, which has none, counted the whole of it.)
    const int room = maximum_length == 2147483647 || (long long)(n + (int)with.size()) * 2 <= (long long)maximum_length
                         ? 2147483647
                         : maximum_length - (utf16_units(buf_.text(), 0, (size_t)n) -
                                             utf16_units(buf_.text(), (size_t)from, (size_t)to));
    fit_utf16(with, room);
    if (from == to && with.empty())
        return false;

    // An input mask: the text as it would be, formatted as the mask says --
    // separators put in, a character that fits no slot refused.
    if (mask_.active())
    {
        std::u32string next = buf_.text();
        next.replace((size_t)from, (size_t)(to - from), with);
        std::u32string formatted;
        int            cursor = 0;
        if (!mask_.format(next, from + (int)with.size(), formatted, cursor))
            return false;
        if (refused_by_validator(formatted))
            return false;
        if (formatted != buf_.text())
        {
            buf_.replace(0, n, formatted, typing);
            buf_.move(cursor, false);
            changed(by_user);
        }
        else
        {
            buf_.move(cursor, false);
            moved();
        }
        return true;
    }

    if (validator)
    {
        std::u32string next = buf_.text();
        next.replace((size_t)from, (size_t)(to - from), with);
        if (refused_by_validator(next))
            return false;
    }

    buf_.replace(from, to, with, typing);
    changed(by_user);
    return true;
}

void TextInput::set_text(const std::string& t)
{
    std::u32string u = clean(utf32_of(t));
    if (mask_.active())
        u = mask_.format_lenient(u);
    fit_utf16(u, maximum_length);
    if (u == buf_.text() && preedit_.empty())
        return;
    preedit_.clear();
    buf_.reset(u);
    // Written, a TextArea starts at its top, as TextEdit does (a fresh
    // a new document); a TextField keeps the caret at the
    // end, as TextInput does. The caret is what a focused editor scrolls
    // to show: at the end, a long text opened scrolled to its bottom.
    if (multi_line_)
        buf_.move(0, false);
    changed(false);
}

void TextInput::set_input_mask(const std::string& mask)
{
    if (mask == mask_.source())
        return;
    mask_.set(mask);
    // What is there already is read through the new mask.
    if (mask_.active())
    {
        const std::u32string formatted = mask_.format_lenient(buf_.text());
        if (formatted != buf_.text())
        {
            buf_.reset(formatted);
            changed(false);
        }
    }
}

void TextInput::set_cursor_position(int pos)
{
    buf_.move(pos, false);
    moved();
}

void TextInput::select_all()
{
    buf_.select(0, buf_.size());
    moved();
}

void TextInput::select(int start, int end)
{
    buf_.select(start, end);
    moved();
}

void TextInput::deselect()
{
    buf_.move(buf_.cursor(), false);
    moved();
}

void TextInput::select_word(int pos)
{
    int from = 0, to = 0;
    buf_.word_at(pos, from, to);
    buf_.select(from, to);
    moved();
}

void TextInput::copy()
{
    if (echo_mode != EchoMode::Normal || !buf_.has_selection())
        return;
    clip_put(replaced_for_clipboard(selected_text(), copy_replace));
}

void TextInput::cut()
{
    if (read_only || echo_mode != EchoMode::Normal || !buf_.has_selection())
        return;
    copy();
    edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, false);
}

void TextInput::paste()
{
    if (read_only)
        return;
    const std::u32string s = clean(utf32_of(clip_get()));
    if (!s.empty())
        edit(buf_.sel_start(), buf_.sel_end(), s, false, false);
}

// The app's own insert() and remove(), as TextInput and TextEdit: they
// work on a read-only editor (only the user's editing is refused there), and
// an insert at a position past either end does nothing.
void TextInput::insert(int position, const std::string& s)
{
    if (position < 0 || position > buf_.size())
        return;
    // The caret and the selection stay with the text they were in
    // do: text put in before them moves them along, and nothing else does
    // (the caret went to the end of what was inserted, wherever the user had it).
    const int cur = buf_.cursor(), anc = buf_.anchor(), n = buf_.size();
    if (!edit(position, position, clean(utf32_of(s)), false, false, true) || mask_.active())
        return;
    const int added = buf_.size() - n;
    buf_.select(anc >= position ? anc + added : anc, cur >= position ? cur + added : cur);
    moved();
}

void TextInput::remove(int start, int end)
{
    const int n    = buf_.size();
    const int from = clamp_to(start < end ? start : end, 0, n);
    const int to   = clamp_to(start < end ? end : start, from, n);
    const int cur  = buf_.cursor(), anc = buf_.anchor();
    if (!edit(from, to, std::u32string(), false, false, true) || mask_.active())
        return;
    // As insert(): what was after the removed text moves back by it, what was
    // inside it lands where it was.
    auto after = [&](int p) { return p <= from ? p : (p >= to ? p - (to - from) : from); };
    buf_.select(after(anc), after(cur));
    moved();
}

void TextInput::undo()
{
    if (!read_only && buf_.undo())
        changed(false);
}

void TextInput::redo()
{
    if (!read_only && buf_.redo())
        changed(false);
}

void TextInput::clear()
{
    preedit_.clear();
    if (buf_.size() > 0)
    {
        buf_.replace(0, buf_.size(), std::u32string(), false);
        changed(false);
    }
    else
    {
        reshow();
    }
}

void TextInput::set_preedit(const std::u32string& preedit)
{
    preedit_     = clean(preedit);
    reshow();
    blink_from_  = now_;
    request_layout();
}

void TextInput::commit(const std::u32string& s)
{
    // Read before the clear: `s` is preedit_ itself on Return and on losing
    // focus, and what was being composed went with it.
    std::u32string text = clean(s);
    preedit_.clear();
    reshow();
    edit(buf_.sel_start(), buf_.sel_end(), std::move(text), true, true);
}

//-----------------------------------------------------------------------------
// Keys
//-----------------------------------------------------------------------------

bool TextInput::key_press(const Ctx& c, KeyEvent& ev)
{
    using namespace keys;
    now_ = c.time;
    hide_grips();   // a keyboard at work puts the handles away
    const bool was_vertical = vertical_;
    vertical_               = false;

    int  mods = ev.modifiers & ~KeypadModifier;
    int  key  = ev.key;
    const int n   = buf_.size();
    const int cur = buf_.cursor();

    // The Mac's editing keys, as the PC keys below that do the same: ⌘ (Control here,
    // by the usual rule) with an arrow goes to the line's or the text's ends, ⌥ (Alt) with an arrow by words; ⌘⌫ takes
    // the line before the caret, ⌥⌫ and ⌥⌦ a word; ⌃A and ⌃E (Meta) are Emacs's line ends, as everywhere on a Mac.
    // Home and End scroll the view rather than move the caret, as in a Cocoa field: the field lets them go.
    if (keys::kHostIsMac)
    {
        const int sh = mods & ShiftModifier, rest = mods & ~ShiftModifier;
        if (rest == ControlModifier && (key == Key_Left || key == Key_Right))
        {
            key  = key == Key_Left ? Key_Home : Key_End;
            mods = sh;
        }
        else if (rest == ControlModifier && (key == Key_Up || key == Key_Down))
        {
            key  = key == Key_Up ? Key_Home : Key_End;
            mods = sh | ControlModifier;
        }
        else if (rest == AltModifier && (key == Key_Right || key == Key_Delete))
        {
            // Forward by words is to the end of this word on a Mac (the PC's Ctrl+Right is the start of the next).
            // The buffer's own word rule (punctuation and symbols above ASCII are not
            // word characters, joiners belong to the word they sit in).
            int to = buf_.word_end(cur);
            if (key == Key_Right)
            {
                if (!sh && buf_.has_selection())
                    to = buf_.sel_end() > to ? buf_.sel_end() : to;
                if (to == cur && !buf_.has_selection())
                    return false;
                buf_.move(to, sh != 0);
                moved();
                return true;
            }
            if (read_only)
                return false;
            if (buf_.has_selection())
                edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
            else if (to > cur)
                edit(cur, to, std::u32string(), false, true);
            return true;
        }
        else if (rest == AltModifier && (key == Key_Left || key == Key_Backspace))
            mods = sh | ControlModifier;
        else if (rest == MetaModifier && (key == 'A' || key == 'E'))
        {
            key  = key == 'A' ? Key_Home : Key_End;
            mods = sh;
        }
        else if (rest == ControlModifier && key == Key_Backspace && !read_only)
        {
            if (buf_.has_selection())
                edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
            else
            {
                int from = 0;
                if (multi_line_)
                    from = text_pos(lines()[(size_t)cursor_line()].from);
                if (from < cur)
                    edit(from, cur, std::u32string(), false, true);
            }
            return true;
        }
        else if (mods == NoModifier && (key == Key_Home || key == Key_End) && ev.key == key)
            return false;
    }

    const bool shift = (mods & ShiftModifier) != 0;
    const bool ctrl  = (mods & ControlModifier) != 0;
    const bool alt   = (mods & AltModifier) != 0;
    const bool meta  = (mods & MetaModifier) != 0;

    switch (key)
    {
    case Key_Left:
    case Key_Right:
    {
        if (alt || meta)
            return false;
        // In a right-to-left line the left key goes on through the text: logical
        // cursor movement, by the direction of the paragraph.
        const bool left = (key == Key_Left) != line_rtl(cursor_line());
        if (!shift && !ctrl && buf_.has_selection())
        {
            buf_.move(left ? buf_.sel_start() : buf_.sel_end(), false);
            moved();
            return true;
        }
        const int to = clamp_to(ctrl ? (left ? buf_.word_before(cur) : buf_.word_after(cur))
                                     : (left ? buf_.grapheme_before(cur) : buf_.grapheme_after(cur)),
                                0, n);
        // At the end already: the key goes on, so KeyNavigation around the
        // field still works.
        if (to == cur && !(buf_.has_selection() && !shift))
            return false;
        buf_.move(to, shift);
        moved();
        return true;
    }

    case Key_Up:
    case Key_Down:
    {
        if (!multi_line_ || alt || meta || ctrl)
            return false;
        const int li   = cursor_line();
        const int next = li + (key == Key_Up ? -1 : 1);
        if (next < 0 || next >= line_count())
        {
            // Shift+Down on the last line selects to the end of the text, as
            // TextEdit does (there End selects to the line's end).
            if (shift && next > 0 && cur < n)
            {
                buf_.move(n, true);
                moved();
                return true;
            }
            return false;   // past the first or the last line: the key goes on
        }
        // Moving on from one line to the next keeps to the x it started from.
        const float lh = line_px();
        const float gx = was_vertical ? goal_x_ : cursor_caret().x;
        const int end = line_end_at(gx - frame.x, ((float)next + 0.5f) * lh);
        buf_.move(end >= 0 ? end : position_at(gx - frame.x, ((float)next + 0.5f) * lh), shift);
        moved();
        eol_ = end >= 0;
        goal_x_   = gx;
        vertical_ = true;
        return true;
    }

    case Key_Home:
    case Key_End:
        if (alt || meta)
            return false;
        if (multi_line_ && !ctrl)
        {
            const std::vector<Line>& ls = lines();
            const int   li = cursor_line();
            const Line& l  = ls[(size_t)li];
            int         to = l.to;
            // A line that wraps at a space ends before it, as the End key does:
            // its end is otherwise the next line's start,
            // and End took the caret down to that line.
            if (key == Key_End && li + 1 < (int)ls.size() && ls[(size_t)li + 1].from == l.to && to > l.from &&
                shown()[(size_t)to - 1] == ' ')
                --to;
            // Broken inside a word, the line's end is the next one's start too:
            // the caret stays on this line (cursor_line()).
            const bool at_break = key == Key_End && to == l.to && li + 1 < (int)ls.size() && ls[(size_t)li + 1].from == l.to;
            buf_.move(text_pos(key == Key_Home ? l.from : to), shift);
            moved();
            eol_ = at_break;
            if (at_break)
                repaint(this);
            return true;
        }
        else
        {
            buf_.move(key == Key_Home ? 0 : n, shift);
        }
        moved();
        return true;

    case Key_Backspace:
        if (read_only)
            return false;
        if (buf_.has_selection())
            edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
        else if (cur > 0)
        {
            // A code point -- so an accent comes off its letter -- but
            // an emoji goes whole (
            // and every phone): one code point less of a flag or a family is
            // half a flag, or people with a joiner left hanging.
            int from = ctrl ? buf_.word_before(cur) : cur - 1;
            if (!ctrl)
            {
                const int             g = buf_.grapheme_before(cur);
                const std::u32string& t = buf_.text();
                bool                  emoji = false;
                for (int k = g; k < cur && g < cur - 1; ++k)
                    emoji = emoji || (t[(size_t)k] >= 0x1F000 && t[(size_t)k] <= 0x1FAFF) || t[(size_t)k] == 0x20E3 ||
                            t[(size_t)k] == 0xFE0F;
                if (emoji)
                    from = g;
            }
            edit(from, cur, std::u32string(), false, true);
        }
        return true;

    case Key_Delete:
        if (shift && !ctrl)
        {
            cut();
            return true;
        }
        if (read_only)
            return false;
        if (buf_.has_selection())
            edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
        else if (cur < n)
            edit(cur, ctrl ? buf_.word_after(cur) : buf_.grapheme_after(cur), std::u32string(), false, true);
        return true;

    case Key_Insert:
        if (ctrl && !shift)
        {
            copy();
            return true;
        }
        if (shift && !ctrl)
        {
            paste();
            return true;
        }
        return false;

    case Key_Return:
    case Key_Enter:
        // A TextEdit types a line break. A TextInput emits, and lets the key go
        // on: a dialog around the field still hears Return.
        if (multi_line_)
        {
            if (read_only)
                return false;
            edit(buf_.sel_start(), buf_.sel_end(), std::u32string(1, (char32_t)'\n'), true, true);
            return true;
        }
        if (!preedit_.empty())
            commit(preedit_);
        if (acceptable_input())
        {
            if (on_accepted)
                on_accepted(accepted_ctx);
            if (on_editing_finished)
                on_editing_finished(editing_finished_ctx);
        }
        return false;

    // NOT as is usual for a TextEdit/TextArea, whose Tab types a tab character: here
    // Tab is never typed, and goes on to the tab chain -- the user's decision
    // (review 2026-11-02g), so a form's Tab reaches the next field.
    case Key_Tab:
    case Key_Backtab:
    case Key_Escape:
        return false;

    default:
        break;
    }

    if (ctrl && !alt && !meta)
    {
        switch (key)
        {
        case 'A': select_all();                   return true;
        case 'C': copy();                         return true;
        case 'X': if (!read_only) cut();          return !read_only;
        case 'V': if (!read_only) paste();        return !read_only;
        case 'Z':
            if (read_only)
                return false;
            if (shift ? buf_.redo() : buf_.undo())
                changed(true);
            return true;
        case 'Y':
            if (read_only)
                return false;
            if (buf_.redo())
                changed(true);
            return true;
        default:
            return false;
        }
    }

    // Typing. Ctrl+Alt is AltGr on Windows, which types.
    if (!ev.text.empty() && !meta && (!ctrl || alt))
    {
        std::u32string typed;
        for (char32_t ch : utf32_of(ev.text))
            if (printable(ch))
                typed += ch;
        if (typed.empty() || read_only)
            return false;
        edit(buf_.sel_start(), buf_.sel_end(), typed, true, true);
        return true;
    }
    return false;
}

bool TextInput::overrides_shortcut(const KeyEvent& ev) const
{
    using namespace keys;
    const int mods = ev.modifiers & ~KeypadModifier;
    // The Mac's editing chords key_press() takes (⌥ with an arrow or a delete, ⌘ with an up or down arrow, ⌃A, ⌃E).
    if (keys::kHostIsMac)
    {
        const int rest = mods & ~ShiftModifier;
        if (rest == AltModifier && (ev.key == Key_Left || ev.key == Key_Right || ev.key == Key_Backspace ||
                                    ev.key == Key_Delete))
            return true;
        if (rest == ControlModifier && (ev.key == Key_Up || ev.key == Key_Down))
            return true;
        if (rest == MetaModifier && (ev.key == 'A' || ev.key == 'E'))
            return true;
    }
    if (mods == ControlModifier || mods == (ControlModifier | ShiftModifier))
    {
        switch (ev.key)
        {
        case 'A': case 'C': case 'X': case 'V': case 'Z': case 'Y':
        case Key_Left: case Key_Right: case Key_Home: case Key_End:
        case Key_Backspace: case Key_Delete: case Key_Insert:
            return true;
        default:
            return false;
        }
    }
    if (mods == NoModifier || mods == ShiftModifier)
    {
        if (ev.key < Key_Escape)
            return true;   // a character: typing
        switch (ev.key)
        {
        case Key_Delete: case Key_Home: case Key_End:
        case Key_Backspace: case Key_Left: case Key_Right:
            return true;
        case Key_Up: case Key_Down: case Key_Return: case Key_Enter:
            return multi_line_;
        default:
            return false;
        }
    }
    return false;
}

//-----------------------------------------------------------------------------
// The pointer
//-----------------------------------------------------------------------------

TextInput::Press::Press(TextInput& t) : PointerHandler(Kind::MouseArea), t_(t)
{
    item_like = true;
}

// A desktop's own fields: the I-beam where a mouse edits or selects, the hand
// over a link that answers a click, and nothing of its own (what is under it,
// or the arrow) over text that can be neither edited nor selected.
int TextInput::Press::cursor_at(const Ctx&, Vec2 at) const
{
    if (cursor_shape >= 0)
        return cursor_shape;
    if (t_.on_link_activated && !t_.links_.empty() && !t_.link_at_px(t_.to_local(at)).empty())
        return 13;   // Dil.PointingHandCursor
    if (t_.read_only && !t_.select_by_mouse)
        return -1;
    return 4;        // Dil.IBeamCursor
}

// A tap, or a mouse press: focus, and the cursor where it landed -- the word,
// when it follows the last one quickly and close by.
void TextInput::place(const Ctx& c, Vec2 at)
{
    if (active_focus_on_press)
        force_active_focus();
    if (focused_ && !read_only)
        ime_show(*this);   // Done put the keyboard away; a tap brings it back
    const int   pos   = position_at(at.x - frame.x, at.y - frame.y);
    const float dx    = at.x - last_tap_at_.x;
    const float dy    = at.y - last_tap_at_.y;
    const float near  = drag_threshold(c) * 2.0f;
    const bool  again = c.time - last_tap_ < kDoubleTap && dx * dx + dy * dy < near * near;
    word_from_ = word_to_ = -1;
    if (again && mouse_ && taps_ == 2)
    {
        // A mouse's third click: the line, or in an editor of many the
        // paragraph without its newline (selectAll() and its
        // StartOfBlock..EndOfBlock). A fourth starts over.
        int from = 0, to = buf_.size();
        if (multi_line_)
        {
            const std::u32string& t = buf_.text();
            from = pos < to ? pos : to;
            to   = from;
            while (from > 0 && t[(size_t)from - 1] != U'\n')
                --from;
            while (to < (int)t.size() && t[(size_t)to] != U'\n')
                ++to;
        }
        buf_.select(from, to);
        moved();
        taps_     = 0;
        last_tap_ = -1.0e9;
    }
    else if (again)
    {
        select_word(pos);
        // A mouse may click once more, or drag on from the word by words.
        taps_     = mouse_ ? 2 : 0;
        last_tap_ = mouse_ ? c.time : -1.0e9;
        if (mouse_)
        {
            word_from_ = buf_.sel_start();
            word_to_   = buf_.sel_end();
        }
        if (!mouse_ && buf_.has_selection())
            show_grips(Grips::Selection, true);
    }
    else
    {
        // Shift held with a mouse: the selection reaches to the click, its
        // other end staying (`mark`).
        const bool extend = mouse_ && select_by_mouse &&
                            (input::held_modifiers(c.session) & keys::ShiftModifier) != 0;
        // Past the end of a line broken inside a word: the caret after its
        // last character, not before it.
        const int end = line_end_at(at.x - frame.x, at.y - frame.y);
        buf_.move(end >= 0 ? end : pos, extend);
        moved();
        eol_         = end >= 0;
        taps_        = 1;
        last_tap_    = c.time;
        last_tap_at_ = at;
        if (!mouse_ && buf_.size() > 0)
            show_grips(Grips::Cursor, false);
        else
            hide_grips();
    }
}

void TextInput::Press::handle_press(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (t.point_ >= 0)
        return;
    t.point_ = p.id;
    t.moved_ = false;
    t.held_  = false;
    t.mouse_ = p.device == PointerDevice::Mouse;
    t.now_   = c.time;

    // A mouse acts on the press; a finger on the release, so a finger that
    // was scrolling the list around the field neither focuses it nor moves
    // its cursor.
    // In the field's own coordinates (to_local()): inside something scaled
    // or turned the screen's put the cursor somewhere else along the line.
    if (t.mouse_)
        t.place(c, t.to_local(p.pos));

    p.accepted = true;
    grab_exclusive(c, p);
}

void TextInput::Press::handle_move(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.point_)
        return;
    if (p.distance_from_press() > drag_threshold(c))
        t.moved_ = true;
    // A mouse selects from its first move, unlike a desktop's own
    // fields do: waiting for the drag threshold, one narrow letter could not
    // be picked without overshooting it. (A move that stays on one position
    // changes nothing, so a click that trembles is still a click.)
    if (t.mouse_ && t.select_by_mouse)
    {
        const Vec2 at  = t.to_local(p.pos);
        const int  pos = t.position_at(at.x - t.frame.x, at.y - t.frame.y);
        if (t.word_from_ >= 0 && t.word_to_ > t.buf_.size())
            t.word_from_ = t.word_to_ = -1;   // the text changed under the press
        if (t.word_from_ >= 0)
        {
            // After a double click: by words, the word it began with kept.
            int from = pos, to = pos;
            if (pos < t.word_from_ || pos > t.word_to_)
                t.buf_.word_at(pos, from, to);
            if (pos < t.word_from_)
                t.buf_.select(t.word_to_, from < t.word_from_ ? from : t.word_from_);
            else if (pos > t.word_to_)
                t.buf_.select(t.word_from_, to > t.word_to_ ? to : t.word_to_);
            else
                t.buf_.select(t.word_from_, t.word_to_);
            t.moved();
        }
        else if (pos != t.buf_.cursor())
        {
            t.buf_.move(pos, true);
            t.moved();
        }
    }
}

void TextInput::Press::handle_release(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.point_)
        return;
    t.point_     = -1;
    t.word_from_ = t.word_to_ = -1;
    if (!t.mouse_ && !t.moved_ && !t.held_)
        t.place(c, t.to_local(p.pos));
    if (!t.moved_ && !t.held_ && t.on_link_activated && !t.links_.empty())
    {
        const std::string link = t.link_at_px(t.to_local(p.pos));
        if (!link.empty())
            t.on_link_activated(t.link_activated_ctx, link);
    }
}

void TextInput::Press::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id == t_.point_)
    {
        t_.point_     = -1;
        t_.word_from_ = t_.word_to_ = -1;
    }
}

// A mouse dragged across the text selects it, and nothing around the editor
// -- a SwipeView's pages, a ScrollView, a TextArea's own view -- takes that
// drag away to scroll: TextInput/TextEdit keep the mouse grab once a
// selectByMouse drag starts. A finger is still taken (it scrolls what is
// around; a long press selects), where selectByMouse is the mouse's.
bool TextInput::Press::approves_takeover(const PointerHandler& by) const
{
    if (t_.point_ >= 0 && t_.mouse_ && t_.select_by_mouse)
        return false;
    return PointerHandler::approves_takeover(by);
}

void TextInput::Press::handle_hold(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.point_ || t.mouse_ || t.moved_ || t.held_)
        return;
    if (c.time - p.press_frame < kLongPress)
    {
        want_frame_at(p.press_frame + kLongPress);
        return;
    }
    t.held_ = true;
    if (t.active_focus_on_press)
        t.force_active_focus();
    {
        const Vec2 at = t.to_local(p.pos);
        t.select_word(t.position_at(at.x - t.frame.x, at.y - t.frame.y));
    }
    t.show_grips(t.buf_.has_selection() ? Grips::Selection : Grips::Cursor, true);
}

//-----------------------------------------------------------------------------
// The item protocol
//-----------------------------------------------------------------------------

font::Face* TextInput::face() const
{
    return face_ ? face_ : font::default_face();
}

void TextInput::pick_face()
{
    const font::Selected sel = font::select(font::text_family(font_family, app_font), font_weight, font_italic);
    face_        = sel.face;
    // A slant changes no advance, so the carets and the measuring stay as
    // they are; only the drawing leans (edit_style()).
    fake_italic_ = sel.face && sel.fake_italic;
}

Size TextInput::measure_content(const Ctx& c, Constraints con)
{
    px_    = font::text_px(pixel_size, app_font);
    pick_face();
    scale_ = c.scale;
    if (multi_line_ && wrap_mode != WrapMode::NoWrap)
    {
        if (bounded(con.max_w))
            wrap_w_ = con.max_w - cursor_px();
        else
        {
            // What it would be with all the room there is, read off the lines
            // it has at the width it has: asked for this at every layout, the
            // lines were made for no width, then made again for its own --
            // the whole text broken into lines twice at every key.
            float w = 0.0f, h = 0.0f;
            if (wrap_w_ > 0.0f && natural_size(w, h))
                return { w + cursor_px(), h };
            wrap_w_ = -1.0f;
        }
    }
    return { content_width() + cursor_px(), content_height() };
}

// The size of the text with no line wrapped, from the lines as they are
// wrapped now: a paragraph is as wide as its last position (positions are
// counted from its start), and there is a line for each. False when a line is
// laid out by cx_, whose width is that layout's.
bool TextInput::natural_size(float& w, float& h) const
{
    const std::vector<Line>& ls = lines();
    if (lines_any_cx_ || ls.empty() || xs_.empty())
        return false;
    if (nat_ok_)
    {
        w = nat_w_;
        h = (float)nat_paragraphs_ * line_px();
        return true;
    }
    float  widest = 0.0f;
    size_t paragraphs = 0;
    for (size_t k = 0; k < ls.size(); ++k)
    {
        // The last line of its paragraph: the next one does not start where it ends.
        if (k + 1 < ls.size() && ls[k + 1].from == ls[k].to)
            continue;
        size_t first = k;
        while (first > 0 && ls[first - 1].to == ls[first].from)
            --first;
        const float pw = xs_[(size_t)ls[k].to] - xs_[(size_t)ls[first].from];
        widest = pw > widest ? pw : widest;
        ++paragraphs;
    }
    nat_ok_         = true;
    nat_w_          = widest;
    nat_paragraphs_ = paragraphs;
    w = widest;
    h = (float)paragraphs * line_px();
    return true;
}

Size TextInput::implicit_size(const Ctx& c)
{
    Size s = measure_content(c, Constraints{});
    // Measured last at the width it has, so the wrap width it is left with is
    // the one arrange() gave it.
    if (multi_line_ && wrap_mode != WrapMode::NoWrap && frame.w > 0.0f)
    {
        Constraints at;
        at.max_w = frame.w;
        s.h      = measure_content(c, at).h;
    }
    return implicit_bounded(s);
}

void TextInput::arrange(const Ctx& c, Rect final_rect)
{
    Item::arrange(c, final_rect);
    if (multi_line_ && wrap_mode != WrapMode::NoWrap)
        wrap_w_ = frame.w - cursor_px();
}

float TextInput::baseline() const
{
    // The first line's, its glyphs centred in what lineHeight makes of it.
    const float px = font::text_px(pixel_size, app_font);
    return (line_px(px) - font::line_height(px)) * 0.5f + font::ascent(face(), px);
}

namespace {

// How many frames after it gains focus, or after the room it has changes, an editor
// asks what scrolls around it to show it; and how many of those it draws a frame
// for, if none would come.
constexpr int kRevealAsks   = 30;
constexpr int kRevealForced = 3;

} // namespace

void TextInput::tick(const Ctx& c)
{
    now_ = c.time;

    // While it has focus the caret blinks, and whether there is anything to
    // paste is looked at now and then.
    if (focused_)
    {
        // The look at the clipboard rides the caret's frames, which come twice
        // as often: asking for its own as well woke a screen at rest with a
        // focused field three times a second instead of two. Only a field
        // with no caret to blink asks for it.
        // One that is read only has no caret and can paste nothing
        // (can_paste()): it asks for no frame at all. It asked for the look
        // at the clipboard, once a second for as long as it had the focus --
        // a SpinBox's number after a click on it, a read-only field (controls
        // audit 2027-01-01g).
        if (!read_only)
            want_frame_at(blink_from_ + (floor((c.time - blink_from_) / kBlinkHalf) + 1.0) * kBlinkHalf);
    }

    const bool focused = active_focus();
    if (focused && !read_only && c.time - pasted_look_ >= kPasteLook)
    {
        pasted_look_ = c.time;
        can_paste_   = clip_has_text();
    }
    if (focused == focused_)
    {
        if (focused)
        {
            ime_poll(*this);

            // The screen has less room than it had -- the keyboard came up, the
            // phone turned -- and the caret may be under what took it: a few
            // frames of asking what scrolls around this editor to show it, as
            // the layout settles to the new room.
            if (c.bounds != seen_bounds_)
            {
                seen_bounds_ = c.bounds;
                reveal_left_ = kRevealAsks;
            }
            if (reveal_left_ > 0)
            {
                --reveal_left_;
                reveal_above_keyboard(c);
                // The first few asks are given frames of their own, for the layout
                // to settle under them. After that it asks on whatever frames come
                // anyway -- the keyboard sliding in is one each step -- and a scroll
                // that moved wants its own: a screen at rest with a focused field
                // draws nothing but the caret.
                if (reveal_left_ >= kRevealAsks - kRevealForced)
                    want_next_frame();
            }
            if (follow_left_ > 0)
            {
                --follow_left_;
                reveal_above_keyboard(c);
                if (follow_left_ > 0)
                    want_next_frame();
            }
        }
        return;
    }
    focused_     = focused;
    blink_from_  = c.time;
    seen_bounds_ = c.bounds;
    reveal_left_ = focused ? kRevealAsks : 0;
    if (focused && read_only)
    {
        // A read-only editor (a licence text) takes focus for selecting and
        // copying, but asks for no keyboard.
        return;
    }
    if (focused)
    {
        ime_show(*this);
        return;
    }
    blur_done();
}

// Whatever scrolls around this editor is asked to show its caret line -- the
// whole of a single line -- with a little air below it. What is asked is the
// nearest scrolling ancestor first; one that moved has done it.
void TextInput::reveal_above_keyboard(const Ctx& c)
{
    // What the person sees as the field is the control around this -- a
    // TextField's box, with its padding -- rather than the text item inside it:
    // when the parent is such a box (holds the frame and is not much taller), it
    // is what is shown, and its padding is what a caret line is shown with.
    // A TextArea pads its text from inside -- the editor sits in a page
    // layout flush with it -- so a multi-line editor looks past those to the
    // outermost such box: TextArea scrolls a caret on the first line to
    // its own top (cursorRectangle.top - topPadding), not to the text's.
    const auto holds = [&](const Item* p) {
        return p->frame.w > 0.0f && p->frame.h > 0.0f &&
               p->frame.y <= frame.y && p->frame.y + p->frame.h >= frame.y + frame.h &&
               p->frame.h <= frame.h + 80.0f * c.scale;
    };
    const Item* box = parent && holds(parent) ? parent : nullptr;
    if (box && multi_line_)
        while (box->parent && holds(box->parent))
            box = box->parent;
    float pad_top = 0.0f, pad_bottom = 0.0f;
    if (box)
    {
        pad_top    = frame.y - box->frame.y;
        pad_bottom = box->frame.y + box->frame.h - (frame.y + frame.h);
    }

    Rect r = frame;
    if (multi_line_ && !lines().empty())
    {
        const float lh = line_px();
        const Vec2  at = cursor_caret();
        r              = Rect{ frame.x, at.y, frame.w, lh };
        // Lines that do not wrap run past the view that scrolls them: the
        // caret itself is what has to be in sight, not the whole of a line
        // that may be many views wide (a view that reveals sideways brings
        // it there: Flickable::reveal_h, a TextArea's).
        if (wrap_mode == WrapMode::NoWrap)
        {
            r.x = at.x;
            r.w = cursor_px();
        }
        if (at.y <= frame.y + 0.5f)
            r.y -= pad_top, r.h += pad_top;
        if (at.y + lh >= frame.y + frame.h - 0.5f)
            r.h += pad_bottom;
    }
    else
    {
        r.y -= pad_top;
        r.h += pad_top + pad_bottom;
    }
    const float margin = 8.0f * c.scale;
    for (Item* p = parent; p; p = p->parent)
        if (p->reveal(r, margin))
            return;
}

// The screen no longer shows it, so no tick will notice focus going.
void TextInput::blur()
{
    if (!focused_)
        return;
    focused_ = false;
    blur_done();
}

void TextInput::blur_done()
{
    // Focus has left: what is being composed is committed, the selection goes
    // unless it persists, a PasswordEchoOnEdit field is masked again, and the
    // edit is finished if what is there is acceptable.
    if (!preedit_.empty())
        commit(preedit_);
    ime_hide(*this);
    hide_grips();
    if (!persistent_selection && buf_.has_selection())
        deselect();
    if (echo_editing_)
    {
        echo_editing_ = false;
        reshow();
    }
    if (acceptable_input() && on_editing_finished)
        on_editing_finished(editing_finished_ctx);
}

void TextInput::resolve_rich() const
{
    if (rich_cp_.empty() || (rich_font_gen_ == font::generation() && rich_px_ == px_ &&
                             rich_cp_[0].face))
        return;
    rich_font_gen_ = font::generation();
    rich_px_       = px_;
    const char* family = font::text_family(font_family, app_font);
    for (const RichCp& r : rich_cp_)
    {
        const int  w  = r.bold > 0 ? font::WeightBold : (r.bold == 0 ? 0 : font_weight);
        const bool it = r.italic > 0 || (r.italic < 0 && font_italic);
        const font::Selected sel = font::select(family, w, it);
        r.face        = sel.face ? sel.face : face();
        r.fake_bold   = sel.face ? sel.fake_bold : 0;
        r.fake_italic = sel.face && sel.fake_italic;
        r.run_px = r.px > 0.0f ? r.px : (r.scale > 0.0f ? px_ * r.scale : px_);
    }
    xs_px_ = -1.0f;   // the advances follow the faces
}

const TextInput::RichCp* TextInput::rich_at(int pos) const
{
    for (const RichCp& r : rich_cp_)
        if (pos >= r.from && pos < r.to)
            return &r;
    return nullptr;
}

// [a, b) of line text `s`, run by run, on the editor's own baseline. Every run
// carries on from the whole pixel the line's first, at `from`, starts on, so a
// span edge or a selection moves no glyph.
void TextInput::draw_rich(const Ctx& c, const std::u32string& s, int from, int a, int b, float left, float top,
                          bool selected) const
{
    const float base = font::ascent(face(), px_);
    const float x0   = font::snap_down(left + x_of(from)) - x_of(from);
    int i = a;
    while (i < b)
    {
        const RichCp* r   = rich_at(i);
        int           end = b;
        if (r)
            end = r->to < b ? r->to : b;
        else
            for (const RichCp& n : rich_cp_)
                if (n.from > i && n.from < end)
                    end = n.from;
        font::Face* f  = r ? r->face : face();
        const float px = r ? r->run_px : px_;
        font::Style st;
        st.face = f;
        st.px   = px;
        if (r)
            st = r->style();
        st             = spaced(st);
        st.exact_x     = true;
        st.tab_stops   = false;   // the caret's x_of() is the characters' own advances
        st.space_extra = line_space_extra(line_of(from));
        uint32_t    col = color.u32();
        if (selected)
            col = selected_text_color.u32();
        else if (r && r->has_col)
            col = r->col;
        else if (r && r->link >= 0)
            col = link_color.u32();
        const float text_y = top + base - font::ascent(f, px);
        font::draw(c.dl, st, Vec2(x0 + x_of(i), text_y), col, s, (size_t)i, (size_t)end);
        // <u>, <s>, a link: along the run, on the editor's baseline.
        if (r && r->deco)
            font::draw_decoration(c.dl, f, px, st.fake_bold, r->deco, x0 + x_of(i), x0 + x_of(end), top + base, col);
        i = end;
    }
}

std::string TextInput::link_at_px(Vec2 p) const
{
    if (links_.empty() || rich_cp_.empty())
        return {};
    const std::vector<Line>& ls = lines();
    const float lh = line_px();
    if (ls.empty() || lh <= 0.0f || p.y < frame.y)
        return {};
    const int li = (int)((p.y - frame.y) / lh);
    if (li < 0 || li >= (int)ls.size())
        return {};
    const Line& l     = ls[(size_t)li];
    const float local = p.x - line_left(li) + x_of(l.from);
    for (int i = l.from; i < l.to; ++i)
        if (local >= x_of(i) && local < x_of(i + 1))
        {
            const RichCp* r = rich_at(i);
            if (r && r->link >= 0 && (size_t)r->link < links_.size())
                return links_[(size_t)r->link];
            return {};
        }
    return {};
}

void TextEdit::set_rich(const std::string& plain, const rich::Run* spans, int count)
{
    links_.clear();
    rich_cp_.clear();
    TextInput::set_text(plain);
    // Byte offsets as the buffer's positions: the editor counts in code
    // points, of the text as set_text() keeps it. Counted over `plain` as
    // written, every run after a "\r\n" (a document with Windows line ends)
    // landed a character late for each, and a stray byte or maximumLength
    // moved them too.
    const std::vector<int> cp_at = cleaned_positions(plain, multi_line_);
    const int              held  = length();
    for (int k = 0; k < count && spans; ++k)
    {
        const rich::Run& sp = spans[k];
        if (sp.to <= sp.from || sp.from >= plain.size())
            continue;
        RichCp r;
        r.from    = std::min(cp_at[sp.from], held);
        r.to      = std::min(cp_at[std::min<size_t>(sp.to, plain.size())], held);
        r.bold    = sp.bold;
        r.italic  = sp.italic;
        r.px      = sp.px;
        r.scale   = sp.scale;
        r.col     = sp.color;
        r.has_col = sp.has_color;
        r.link    = sp.link;
        r.deco    = (uint8_t)((sp.underline > 0 || sp.link >= 0 ? font::kUnderline : 0) |
                              (sp.strike > 0 ? font::kStrikeOut : 0));
        if (r.to > r.from)
            rich_cp_.push_back(r);
    }
    rich_changed();
}

void TextInput::rich_changed()
{
    rich_font_gen_ = 0;
    xs_px_         = -1.0f;
    lines_dirty_   = true;
    lines_patch_   = false;   // other faces, other sizes: every line again
    relayout(this);
}

void TextInput::paint(const Ctx& c)
{
    if (!visible)
        return;
    px_     = font::text_px(pixel_size, app_font);
    pick_face();
    scale_  = c.scale;
    bounds_ = c.bounds;
    if (multi_line_ && wrap_mode != WrapMode::NoWrap)
        wrap_w_ = frame.w - cursor_px();
    keep_cursor_in_view();

    // One line scrolled sideways to keep the caret in view is cut at the
    // field's sides: a long password's dots ran off the left of
    // the screen (an app, 2026-10-12). Above and below are left alone, for
    // tall glyphs and a caret's own height.
    const bool side_clip = !clip && !multi_line_;
    if (clip)
        c.dl->push_clip(frame.tl(), frame.br());
    else if (side_clip)
        c.dl->push_clip(Vec2(frame.x, frame.y - frame.h), Vec2(frame.x + frame.w + cursor_px(), frame.y + 2.0f * frame.h));

    const std::u32string&    s  = shown();
    const std::vector<Line>& ls = lines();
    const float              lh = line_px();
    const float              gy = glyph_dy();                  // the glyphs, down their line
    const float              gh = font::line_height(px_);      // ...and how tall they are

    if (buf_.size() == 0 && preedit_.empty() && !placeholder_text.empty())
    {
        const std::u32string ph = clean(utf32_of(placeholder_text));
        float                pw = 0.0f;
        char32_t             prev = 0;
        const font::Style pst = edit_style();
        for (char32_t ch : ph)
        {
            pw += ch == '\n' ? 0.0f : font::advance(pst, ch) + font::kern(pst, prev, ch);
            prev = ch;
        }
        const float room = frame.w - cursor_px();
        float       off  = 0.0f;
        if (pw < room && mirror_align(h_align) == Align::Center)
            off = (room - pw) * 0.5f;
        else if (pw < room && mirror_align(h_align) == Align::End)
            off = room - pw;
        font::draw(c.dl, edit_style(), Vec2(frame.x + off, frame.y + gy), placeholder_color.u32(), ph, 0, ph.size());
    }

    const bool selecting = buf_.has_selection() && (focused_ || persistent_selection) &&
                           echo_mode != EchoMode::NoEcho;
    const int  ss        = display_pos(buf_.sel_start());
    const int  se        = display_pos(buf_.sel_end());
    const bool dots      = masked() && password_character.empty();
    const bool culled    = bounds_.w > 0.0f && bounds_.h > 0.0f;

    for (int li = 0; li < (int)ls.size(); ++li)
    {
        const Line& l    = ls[(size_t)li];
        const float top  = frame.y + (float)li * lh;
        if (culled && (top > bounds_.y + bounds_.h || top + lh < bounds_.y))
            continue;
        const float left = line_left(li) - x_of(l.from);   // plus x_of(p) is p's x

        if (l.cx && cx_[(size_t)li])
        {
            // Right to left, shaped or emoji: where each position is is the layout's to say.
            const font::EditLine& e  = *cx_[(size_t)li];
            const float           x0 = line_left(li);
            std::vector<std::pair<float, float>> rects;
            if (selecting && ss <= l.to && se >= l.from)
            {
                font::edit_selection(e, (size_t)(ss > l.from ? ss : l.from), (size_t)(se < l.to ? se : l.to), rects);
                for (const auto& r : rects)
                    c.dl->add_rect_filled(Vec2(x0 + r.first, top), Vec2(x0 + r.second, top + lh),
                                          selection_color.u32());
            }
            font::edit_draw(c.dl, edit_style(), e, Vec2(x0, top + gy), color.u32(), (size_t)(selecting ? ss : 0),
                            (size_t)(selecting ? se : 0), selected_text_color.u32());
            if (!preedit_.empty() && echo_mode != EchoMode::NoEcho)
            {
                const int pa = buf_.cursor(), pb = pa + (int)preedit_.size();
                font::edit_selection(e, (size_t)(pa > l.from ? pa : l.from), (size_t)(pb < l.to ? pb : l.to), rects);
                const float under = top + gy + gh - cursor_px();
                for (const auto& r : rects)
                    c.dl->add_line(Vec2(x0 + r.first, under), Vec2(x0 + r.second, under), color.u32(), cursor_px());
            }
            continue;
        }

        if (selecting && ss <= l.to && se >= l.from)
        {
            const int a  = ss > l.from ? ss : l.from;
            const int b  = se < l.to ? se : l.to;
            float     x0 = left + x_of(a);
            float     x1 = left + x_of(b);
            if (se > l.to && multi_line_)
                x1 += px_ * 0.3f;   // a selected line break shows as a sliver
            if (x1 > x0)
                c.dl->add_rect_filled(Vec2(x0, top), Vec2(x1, top + lh), selection_color.u32());
        }

        if (dots)
        {
            // A password's dots are drawn, not typed: the font has no bullet.
            const float r = px_ * 0.18f;
            for (int i = l.from; i < l.to; ++i)
            {
                const Color col = (selecting && i >= ss && i < se) ? selected_text_color : color;
                c.dl->add_circle_filled(Vec2(left + (x_of(i) + x_of(i + 1)) * 0.5f, top + gy + gh * 0.55f),
                                      r, col.u32(), 12);
            }
        }
        else if (!rich_cp_.empty())
        {
            const int a = selecting ? clamp_to(ss, l.from, l.to) : l.to;
            const int b = selecting ? clamp_to(se, l.from, l.to) : l.to;
            draw_rich(c, s, l.from, l.from, a, left, top + gy, false);
            draw_rich(c, s, l.from, a, b, left, top + gy, true);
            draw_rich(c, s, l.from, b, l.to, left, top + gy, false);
        }
        else if (selecting && ss < l.to && se > l.from)
        {
            const int a = clamp_to(ss, l.from, l.to);
            const int b = clamp_to(se, l.from, l.to);
            // Three runs, the second and third carrying on from the whole
            // pixel the first starts on: selecting moves no glyph.
            font::Style st = edit_style();
            st.space_extra = line_space_extra(li);
            const float x0 = font::snap_down(left + x_of(l.from));
            font::draw(c.dl, st, Vec2(x0, top + gy), color.u32(), s, (size_t)l.from, (size_t)a);
            st.exact_x = true;
            font::draw(c.dl, st, Vec2(x0 + x_of(a) - x_of(l.from), top + gy), selected_text_color.u32(), s, (size_t)a,
                       (size_t)b);
            font::draw(c.dl, st, Vec2(x0 + x_of(b) - x_of(l.from), top + gy), color.u32(), s, (size_t)b,
                       (size_t)l.to);
        }
        else
        {
            font::Style st = edit_style();
            st.space_extra = line_space_extra(li);
            font::draw(c.dl, st, Vec2(left + x_of(l.from), top + gy), color.u32(), s, (size_t)l.from, (size_t)l.to);
        }

        // What is being composed is underlined.
        if (!preedit_.empty() && echo_mode != EchoMode::NoEcho)
        {
            const int pa = buf_.cursor();
            const int pb = pa + (int)preedit_.size();
            const int a  = pa > l.from ? pa : l.from;
            const int b  = pb < l.to ? pb : l.to;
            if (b > a)
            {
                const float under = top + gy + gh - cursor_px();
                c.dl->add_line(Vec2(left + x_of(a), under), Vec2(left + x_of(b), under), color.u32(),
                              cursor_px());
            }
        }
    }

    // font.strikeout / font.underline: under the glyphs' colour, over each
    // line's laid-out extent. Not over a password's dots.
    if ((font_strikeout || font_underline) && !masked())
    {
        // From the baseline by the face's own metrics, as text
        // node places them (Text::draw_text has the same).
        float under = 0.0f, thick = 0.0f;
        font::decoration_metrics(face(), px_, font_weight > 0 ? font_weight : 400, under, thick);
        thick = fmaxf(c.px, thick);
        const float asc = font::ascent(face(), px_);
        for (int li = 0; li < (int)ls.size(); ++li)
        {
            const Line& l = ls[(size_t)li];
            if (l.width <= 0.0f)
                continue;
            const float base = frame.y + (float)li * lh + gy + asc;   // the glyphs'
            const float x0   = line_left(li);
            if (font_strikeout)
            {
                const float line_y = roundf(base - asc / 3.0f);
                c.dl->add_rect_filled(Vec2(x0, line_y), Vec2(x0 + l.width, line_y + thick), color.u32());
            }
            if (font_underline)
            {
                const float line_y = roundf(base + under);
                c.dl->add_rect_filled(Vec2(x0, line_y), Vec2(x0 + l.width, line_y + thick), color.u32());
            }
        }
    }

    if (focused_ && !read_only && fmod(now_ - blink_from_, kBlinkHalf * 2.0) < kBlinkHalf)
    {
        const Vec2 at = cursor_caret();
        c.dl->add_rect_filled(at, Vec2(at.x + cursor_px(), at.y + lh), color.u32());
    }

    if (clip || side_clip)
        c.dl->pop_clip();
}

//-----------------------------------------------------------------------------
// Touch selection: the handles and the bar
//-----------------------------------------------------------------------------

float TextInput::handle_r() const
{
    return handle_size > 0.0f ? handle_size : 11.0f * scale_;
}

float TextInput::menu_px() const
{
    return menu_pixel_size > 0.0f ? menu_pixel_size : 14.0f * scale_;
}

void TextInput::show_grips(Grips g, bool menu)
{
    grips_     = g;
    menu_open_ = menu;
    if (menu)
        can_paste_ = clip_has_text();
    overlay::show(&touch_);
}

void TextInput::hide_grips()
{
    if (grips_ == Grips::None && !menu_open_)
        return;
    grips_      = Grips::None;
    menu_open_  = false;
    grip_point_ = -1;
    overlay::hide(&touch_);
}

Rect TextInput::handle_rect(int which) const
{
    if (grips_ == Grips::None || !focused_ || buf_.size() == 0)
        return Rect{};
    if (grips_ == Grips::Cursor && which != 0)
        return Rect{};
    const int    pos = grips_ == Grips::Cursor ? buf_.cursor()
                                                : (which == 0 ? buf_.sel_start() : buf_.sel_end());
    const Vec2 at  = caret(display_pos(pos));
    const float  lh  = line_px();
    if (!multi_line_ && (at.x < frame.x - 1.0f || at.x > frame.x + frame.w + 1.0f))
        return Rect{};   // scrolled out of the field
    if (bounds_.h > 0.0f && (at.y + lh < bounds_.y || at.y > bounds_.y + bounds_.h))
        return Rect{};   // off the screen
    if (!caret_in_view(at))
        return Rect{};   // scrolled out of what holds the field
    const float r  = handle_r();
    const float hx = at.x;
    const float hy = at.y + lh;
    if (grips_ == Grips::Cursor)
        return Rect{ hx - r, hy, r * 2.0f, r * 2.414f };
    // The start's handle hangs to the left of its position, the end's to the
    // right, each with a square corner at the text.
    return which == 0 ? Rect{ hx - r * 2.0f, hy, r * 2.0f, r * 2.0f } : Rect{ hx, hy, r * 2.0f, r * 2.0f };
}

bool TextInput::caret_in_view(Vec2 at) const
{
    const float lh = line_px();
    for (const Item* it = parent; it; it = it->parent)
    {
        if (!it->clips())
            continue;
        const Rect& f = it->frame;
        // By the middle of the caret's line: one cut by the edge keeps its
        // handle until most of it has gone.
        if (at.y + lh * 0.5f < f.y || at.y + lh * 0.5f > f.y + f.h ||
            at.x < f.x - 1.0f || at.x > f.x + f.w + 1.0f)
            return false;
    }
    return true;
}

std::vector<TextInput::MenuEntry> TextInput::menu_entries() const
{
    std::vector<MenuEntry> out;
    if (!menu_open_ || !focused_)
        return out;

    const bool normal = echo_mode == EchoMode::Normal;
    const bool sel    = buf_.has_selection();
    const bool all    = sel && buf_.sel_start() == 0 && buf_.sel_end() == buf_.size();
    MenuAction acts[4];
    int        n = 0;
    if (sel && normal && !read_only) acts[n++] = MenuAction::Cut;
    if (sel && normal)               acts[n++] = MenuAction::Copy;
    if (!read_only && can_paste_)    acts[n++] = MenuAction::Paste;
    if (buf_.size() > 0 && !all)     acts[n++] = MenuAction::SelectAll;
    if (n == 0)
        return out;

    const float px  = menu_px();
    const float pad = px * 0.9f;
    const float h   = px * 3.0f;
    float       widths[4];
    float       total = 0.0f;
    for (int i = 0; i < n; ++i)
    {
        float    w    = 0.0f;
        char32_t prev = 0;
        for (const char32_t ch : menu_label((int)acts[i]))
        {
            w += font::advance(ch, px) + (prev ? font::kern(prev, ch, px) : 0.0f);
            prev = ch;
        }
        widths[i] = w + pad * 2.0f;
        total += widths[i];
    }

    // Above the text, centred on the selection -- or on its start, when it
    // runs over lines -- or on the cursor; below the handles when there is no
    // room above; and a little way in from the screen's edges.
    const float  lh     = line_px();
    const Vec2 first  = sel ? caret(display_pos(buf_.sel_start())) : cursor_caret();
    const Vec2 last   = sel ? caret(display_pos(buf_.sel_end())) : cursor_caret();
    // Neither end in sight: the bar goes with the handles.
    if (!caret_in_view(first) && !caret_in_view(last))
        return out;
    const float  centre = first.y == last.y ? (first.x + last.x) * 0.5f : first.x;
    const bool   known  = bounds_.w > 0.0f && bounds_.h > 0.0f;
    const float  margin = 8.0f * scale_;
    float        my     = first.y - h - px * 0.6f;
    if (known && my < bounds_.y)
        my = last.y + lh + handle_r() * 2.6f;
    float mx = centre - total * 0.5f;
    if (known)
    {
        if (mx + total > bounds_.x + bounds_.w - margin)
            mx = bounds_.x + bounds_.w - margin - total;
        if (mx < bounds_.x + margin)
            mx = bounds_.x + margin;
    }
    for (int i = 0; i < n; ++i)
    {
        out.push_back({ acts[i], Rect{ mx, my, widths[i], h } });
        mx += widths[i];
    }
    return out;
}

Rect TextInput::menu_rect(MenuAction action) const
{
    for (const MenuEntry& e : menu_entries())
        if (e.action == action)
            return e.rect;
    return Rect{};
}

// The handles and the bar are worked out in the field's own coordinates,
// like its caret, and drawn over everything by the overlay, which knows
// nothing of what holds the field: inside a holder that is scaled or turned
// they are drawn through its transform here, and a pointer is brought back
// through it (to_local()) wherever one is compared with them below. They were
// drawn, and pressed, where the field would be with no scale (review
// 2026-11-13g).
void TextInput::paint_touch(const Ctx& c)
{
    if (!focused_ || grips_ == Grips::None)
        return;
    const Mat2D through = world_transform();
    const bool  turned  = c.dl && !through.identity();
    if (turned)
        c.dl->push_transform(through);
    struct Done
    {
        DrawList* dl;
        ~Done()
        {
            if (dl)
                dl->pop_transform();
        }
    } done{ turned ? c.dl : nullptr };

    const float r  = handle_r();
    const uint32_t hc = handle_color.u32() ? handle_color.u32() : (selection_color.u32() | 0xFF000000u);
    for (int which = 0; which < 2; ++which)
    {
        const Rect h = handle_rect(which);
        if (h.w <= 0.0f)
            continue;
        if (grips_ == Grips::Cursor)
        {
            const float cx = h.x + r;
            const float cy = h.y + r * 1.414f;
            c.dl->add_circle_filled(Vec2(cx, cy), r, hc, 24);
            c.dl->add_triangle_filled(Vec2(cx, h.y), Vec2(cx - r * 0.707f, cy - r * 0.707f),
                                    Vec2(cx + r * 0.707f, cy - r * 0.707f), hc);
        }
        else
        {
            c.dl->add_circle_filled(Vec2(h.x + r, h.y + r), r, hc, 24);
            if (which == 0)
                c.dl->add_rect_filled(Vec2(h.x + r, h.y), Vec2(h.x + r * 2.0f, h.y + r), hc);
            else
                c.dl->add_rect_filled(Vec2(h.x, h.y), Vec2(h.x + r, h.y + r), hc);
        }
    }

    const std::vector<MenuEntry> entries = menu_entries();
    if (entries.empty())
        return;
    const float px    = menu_px();
    const Rect& first = entries.front().rect;
    const Rect& last  = entries.back().rect;
    const uint32_t bar = menu_color.u32() ? menu_color.u32() : (color.u32() | 0xFF000000u);
    uint32_t words = menu_text_color.u32();
    if (!words)
    {
        // Rec. 709 luma of the bar, 0..255: a light bar takes near-black words.
        const float luma = 0.2126f * (float)(bar & 0xFF) + 0.7152f * (float)(bar >> 8 & 0xFF) +
                           0.0722f * (float)(bar >> 16 & 0xFF);
        words = luma > 140.0f ? Color::rgba(0x1d, 0x1d, 0x26, 0xff).u32() : 0xFFFFFFFFu;
    }
    c.dl->add_rect_filled(first.tl(), last.br(), bar, px * 0.6f);
    for (const MenuEntry& e : entries)
    {
        const std::u32string label = menu_label((int)e.action);
        font::draw_at(c.dl, px, e.rect.x + px * 0.9f, e.rect.y + (e.rect.h - px) * 0.5f,
                      words, label, 0, label.size());
    }
}

void TextInput::hit_touch(Vec2 p, std::vector<PointerHandler*>& out)
{
    p = to_local(p);
    for (const MenuEntry& e : menu_entries())
        if (inside(e.rect, p, 0.0f))
        {
            out.push_back(&menu_handler_);
            return;
        }
    const float slop = handle_r() * 0.5f;
    for (int which = 1; which >= 0; --which)
    {
        const Rect h = handle_rect(which);
        if (h.w > 0.0f && inside(h, p, slop))
        {
            out.push_back(which == 0 ? &grip_start_ : &grip_end_);
            return;
        }
    }
}

void TextInput::menu_do(MenuAction action)
{
    switch (action)
    {
    case MenuAction::Cut:
        if (echo_mode == EchoMode::Normal && buf_.has_selection() && !read_only)
        {
            clip_put(replaced_for_clipboard(selected_text(), copy_replace));
            edit(buf_.sel_start(), buf_.sel_end(), std::u32string(), false, true);
        }
        hide_grips();
        return;
    case MenuAction::Copy:
        copy();
        buf_.move(buf_.sel_end(), false);
        moved();
        hide_grips();
        return;
    case MenuAction::Paste:
    {
        const std::u32string s = clean(utf32_of(clip_get()));
        if (!s.empty())
            edit(buf_.sel_start(), buf_.sel_end(), s, false, true);
        hide_grips();
        return;
    }
    case MenuAction::SelectAll:
        select_all();
        show_grips(Grips::Selection, true);
        return;
    }
}

// A press outside the field closes the bar and puts the handles away. The
// press itself still belongs to whatever it landed on.
bool TextInput::Touch::pressed_elsewhere(const Ctx&, Vec2 p)
{
    if (!inside(t_.frame, t_.to_local(p), 0.0f))
        t_.hide_grips();
    return false;
}

TextInput::Grip::Grip(TextInput& t, int which) : PointerHandler(Kind::Drag), t_(t), which_(which)
{
    item_like = true;
}

void TextInput::Grip::handle_press(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (t.grip_point_ >= 0)
        return;
    // Where on the handle it was held, from the position it marks: the line's
    // middle, at the position's x.
    const Rect  h      = t.handle_rect(which_);
    const float mark_x = t.grips_ == Grips::Cursor ? h.x + h.w * 0.5f : (which_ == 0 ? h.x + h.w : h.x);
    const float mark_y = h.y - t.line_px() * 0.5f;
    const Vec2  held   = t.to_local(p.pos);
    t.grip_point_      = p.id;
    t.grip_moved_      = false;
    t.grip_offset_     = held.x - mark_x;
    t.grip_offset_y_   = held.y - mark_y;
    t.menu_was_open_   = t.menu_open_;
    p.accepted         = true;
    grab_exclusive(c, p);
}

void TextInput::Grip::handle_move(const Ctx& c, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.grip_point_)
        return;
    if (!t.grip_moved_ && p.distance_from_press() <= drag_threshold(c))
        return;
    t.grip_moved_ = true;
    t.menu_open_  = false;

    const Vec2 held = t.to_local(p.pos);
    int        pos  = t.position_at(held.x - t.grip_offset_ - t.frame.x, held.y - t.grip_offset_y_ - t.frame.y);
    if (t.grips_ == Grips::Cursor)
    {
        t.buf_.move(pos, false);
    }
    else if (which_ == 0)
    {
        // The start stays before the end: a selection never closes to nothing.
        const int end = t.buf_.sel_end();
        if (pos > end - 1)
            pos = end - 1;
        t.buf_.select(end, pos);
    }
    else
    {
        const int start = t.buf_.sel_start();
        if (pos < start + 1)
            pos = start + 1;
        t.buf_.select(start, pos);
    }
    t.moved();
}

void TextInput::Grip::handle_release(const Ctx&, EventPoint& p)
{
    TextInput& t = t_;
    if (p.id != t.grip_point_)
        return;
    t.grip_point_ = -1;
    if (t.grips_ == Grips::Cursor)
    {
        if (!t.grip_moved_)
        {
            t.menu_open_ = !t.menu_was_open_;
            if (t.menu_open_)
                t.can_paste_ = clip_has_text();
        }
    }
    else
    {
        t.menu_open_ = true;
    }
}

void TextInput::Grip::handle_cancel(const Ctx&, EventPoint& p)
{
    if (p.id != t_.grip_point_)
        return;
    t_.grip_point_ = -1;
    t_.menu_open_  = t_.grips_ == Grips::Selection;
}

TextInput::Menu::Menu(TextInput& t) : PointerHandler(Kind::Tap), t_(t)
{
    item_like = true;
}

void TextInput::Menu::handle_press(const Ctx& c, EventPoint& p)
{
    pressed_ = -1;
    const Vec2 at = t_.to_local(p.pos);
    for (const MenuEntry& e : t_.menu_entries())
        if (inside(e.rect, at, 0.0f))
            pressed_ = (int)e.action;
    if (pressed_ < 0)
        return;
    p.accepted = true;
    grab_exclusive(c, p);
}

void TextInput::Menu::handle_release(const Ctx&, EventPoint& p)
{
    if (pressed_ < 0)
        return;
    const int action = pressed_;
    pressed_         = -1;
    for (const MenuEntry& e : t_.menu_entries())
        if ((int)e.action == action && inside(e.rect, t_.to_local(p.pos), 0.0f))
        {
            t_.menu_do(e.action);
            return;
        }
}

void TextInput::Menu::handle_cancel(const Ctx&, EventPoint&)
{
    pressed_ = -1;
}

namespace {

// A control's validator and its editor, whichever arrived first.
struct ValidatorHandOver
{
    const Item* root   = nullptr;
    Validator*  v      = nullptr;
    TextInput*  editor = nullptr;
};

std::vector<ValidatorHandOver>& handovers()
{
    static std::vector<ValidatorHandOver> h;
    return h;
}

ValidatorHandOver& handover(const Item& root)
{
    for (ValidatorHandOver& h : handovers())
        if (h.root == &root)
            return h;
    handovers().push_back(ValidatorHandOver{ &root, nullptr, nullptr });
    return handovers().back();
}

} // namespace

void validator_to(const Item& control_root, Validator* v)
{
    ValidatorHandOver& h = handover(control_root);
    h.v = v;
    if (h.editor)
        h.editor->validator = v;
}

void validator_take(const Item& control_root, TextInput& editor)
{
    ValidatorHandOver& h = handover(control_root);
    h.editor = &editor;
    if (h.v)
        editor.validator = h.v;
}

void validator_forget(const Item& control_root)
{
    std::vector<ValidatorHandOver>& v = handovers();
    for (size_t i = 0; i < v.size(); ++i)
        if (v[i].root == &control_root)
        {
            v.erase(v.begin() + (long)i);
            return;
        }
}

} // namespace dil
