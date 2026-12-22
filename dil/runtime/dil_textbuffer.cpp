// DIL device runtime: UTF-8 and code points, and the buffer editors edit.

#include "dil/runtime/dil.h"
#include "dil/runtime/dil_unicode.h"

namespace dil {
namespace {

bool word_char(char32_t c)
{
    if (c < 0x80)
        return c == '_' || (c >= '0' && c <= '9') || (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z');
    if (c < 0xC0 || c == 0xD7 || c == 0xF7)
        return false;
    // Everything else from Latin-1 up is a letter or a mark of some script --
    // except the blocks that are only punctuation and symbols: a smart quote,
    // an em dash, an ellipsis, an arrow, a CJK full stop or an emoji next to a
    // word is not part of it for Ctrl+Left, Ctrl+Backspace or a double click
    // (words break at them too).
    // The undertie and character tie connect letters as an underscore does.
    if (c == 0x203F || c == 0x2040 || c == 0x2054)
        return true;
    if ((c >= 0x2000 && c <= 0x206F) ||    // general punctuation (spaces, dashes, quotes, bullets)
        (c >= 0x20A0 && c <= 0x20CF) ||    // currency
        (c >= 0x2190 && c <= 0x23FF) ||    // arrows, mathematical operators, technical
        (c >= 0x2500 && c <= 0x27BF) ||    // box, shapes, symbols, dingbats
        (c >= 0x2900 && c <= 0x2BFF) ||    // supplemental arrows, math, misc symbols
        (c >= 0x2E00 && c <= 0x2E7F) ||    // supplemental punctuation
        (c >= 0x3000 && c <= 0x3004) || (c >= 0x3008 && c <= 0x3020) || c == 0x3030 ||
        (c >= 0x303D && c <= 0x303F) ||    // CJK symbols and punctuation (not 々 〆 〇)
        (c >= 0xFE30 && c <= 0xFE6F) ||    // CJK compatibility forms, small form variants
        (c >= 0xFF01 && c <= 0xFF0F) || (c >= 0xFF1A && c <= 0xFF20) || (c >= 0xFF3B && c <= 0xFF40) ||
        (c >= 0xFF5B && c <= 0xFF65) ||    // full- and halfwidth punctuation
        (c >= 0x1F000 && c <= 0x1FAFF))    // emoji and pictographs
        return false;
    return true;
}

// The invisible characters that bind what is beside them: the zero width (non-)joiner
// inside Persian, Arabic and Indic words and between the emoji of a family, the bidi
// marks and embeddings, the word joiner, a variation selector. Unicode's word rules
// attach them to the character before them, and so do these (review 2026-11-07b): a
// joiner in the middle of a word is part of the word, and one in the middle of an emoji
// sequence is not -- so Ctrl+Right never stops between the parts of a cluster.
bool joiner(char32_t c)
{
    return c == 0x200C || c == 0x200D || c == 0x200E || c == 0x200F || (c >= 0x202A && c <= 0x202E) ||
           (c >= 0x2060 && c <= 0x206F) || (c >= 0xFE00 && c <= 0xFE0F);
}

// Whether t[i] is part of a word: its own kind, or a joiner's the character before has.
// A run of more than a few joiners is no text anyone wrote, and is not looked through
// (a pasted run of ten thousand would make every step along it a walk of the run).
bool wordy(const std::u32string& t, size_t i)
{
    if (!joiner(t[i]))
        return word_char(t[i]);
    constexpr size_t kLook = 8;
    for (size_t j = i, n = 0; j-- > 0 && n < kLook; ++n)
        if (!joiner(t[j]))
            return word_char(t[j]);
    for (size_t j = i + 1, n = 0; j < t.size() && n < kLook; ++j, ++n)
        if (!joiner(t[j]))
            return word_char(t[j]);
    return false;
}

// White space, as Unicode has it: what a step by words goes over
// without stopping.
bool space_char(char32_t c)
{
    return c == ' ' || (c >= 0x09 && c <= 0x0D) || c == 0x85 || c == 0xA0 || c == 0x1680 ||
           (c >= 0x2000 && c <= 0x200A) || c == 0x2028 || c == 0x2029 || c == 0x202F || c == 0x205F || c == 0x3000;
}

// What a step by words tells apart (skipping words):
// white space, a run of punctuation and symbols, and a word -- and a line
// break, which is a stop by itself: a step from a line's start goes to the end
// of the line before, and no further.
enum class Kind : uint8_t { Space, Mark, Word, Break };

Kind kind(const std::u32string& t, size_t i)
{
    if (t[i] == '\n')
        return Kind::Break;
    if (wordy(t, i))
        return Kind::Word;
    return space_char(t[i]) ? Kind::Space : Kind::Mark;
}

int clamp_to(int v, int lo, int hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

// Undo remembers this many steps; the oldest go first.
const size_t kUndoSteps = 100;

} // namespace

std::u32string utf32_of(const std::string& s)
{
    std::u32string out;
    out.reserve(s.size());
    const size_t n = s.size();
    for (size_t i = 0; i < n;)
    {
        const unsigned char b0 = (unsigned char)s[i];
        int      len = 0;
        char32_t cp  = 0;
        if (b0 < 0x80)                { cp = b0;        len = 1; }
        else if ((b0 & 0xE0) == 0xC0) { cp = b0 & 0x1F; len = 2; }
        else if ((b0 & 0xF0) == 0xE0) { cp = b0 & 0x0F; len = 3; }
        else if ((b0 & 0xF8) == 0xF0) { cp = b0 & 0x07; len = 4; }

        bool ok = len > 0 && i + (size_t)len <= n;
        for (int k = 1; ok && k < len; ++k)
        {
            const unsigned char b = (unsigned char)s[i + (size_t)k];
            ok = (b & 0xC0) == 0x80;
            cp = (cp << 6) | (b & 0x3F);
        }
        // Overlong forms, surrogates and what is past Unicode do not decode.
        static const char32_t kLeast[] = { 0, 0, 0x80, 0x800, 0x10000 };
        if (ok && (cp < kLeast[len] || (cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF))
            ok = false;

        if (ok)
        {
            out += cp;
            i += (size_t)len;
        }
        else
        {
            out += (char32_t)0xFFFD;
            ++i;
        }
    }
    return out;
}

std::string utf8_of(const std::u32string& s, size_t from, size_t to)
{
    if (to > s.size())
        to = s.size();
    std::string out;
    if (from >= to)
        return out;
    out.reserve(to - from);
    for (size_t i = from; i < to; ++i)
    {
        char32_t cp = s[i];
        // A surrogate or what is past Unicode has no UTF-8: U+FFFD, as
        // utf32_of() reads such bytes (a key event or a JNI string can hold one).
        if ((cp >= 0xD800 && cp <= 0xDFFF) || cp > 0x10FFFF)
            cp = 0xFFFD;
        if (cp < 0x80)
        {
            out += (char)cp;
        }
        else if (cp < 0x800)
        {
            out += (char)(0xC0 | (cp >> 6));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else if (cp < 0x10000)
        {
            out += (char)(0xE0 | (cp >> 12));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
        else
        {
            out += (char)(0xF0 | (cp >> 18));
            out += (char)(0x80 | ((cp >> 12) & 0x3F));
            out += (char)(0x80 | ((cp >> 6) & 0x3F));
            out += (char)(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

//-----------------------------------------------------------------------------
// TextBuffer
//-----------------------------------------------------------------------------

// text_[at, at + removed) becomes `with`. A shorter text is slid down by
// slide() rather than by the string's own erase (see there).
void TextBuffer::put(size_t at, size_t removed, const std::u32string& with)
{
    if (with.size() >= removed)
    {
        text_.replace(at, removed, with);
        return;
    }
    const size_t n = text_.size(), less = removed - with.size();
    for (size_t i = 0; i < with.size(); ++i)
        text_[at + i] = with[i];
    slide(&text_[0] + at + with.size(), &text_[0] + at + removed, n - (at + removed));
    text_.resize(n - less);
}

void TextBuffer::note_change(size_t at, size_t removed)
{
    const size_t n = text_.size();
    for (Change& c : change_)
    {
        const size_t tail = n - (at + removed);
        if (!c.any)
        {
            c.any   = true;
            c.head  = at;
            c.tail  = tail;
            c.old_n = n;
            continue;
        }
        // Two edits: what both left alone.
        c.head = at < c.head ? at : c.head;
        c.tail = tail < c.tail ? tail : c.tail;
    }
}

bool TextBuffer::take_change(int who, size_t& head, size_t& tail, size_t& old_n) const
{
    const Change c = change_[who];
    change_[who]   = Change{};
    if (c.whole)
        return false;
    head  = c.any ? c.head : text_.size();
    tail  = c.any ? c.tail : 0;
    old_n = c.any ? c.old_n : text_.size();
    return head + tail <= old_n && head + tail <= text_.size();
}

void TextBuffer::reset(const std::u32string& t)
{
    for (Change& c : change_)
        c.any = c.whole = true;
    text_   = t;
    cursor_ = anchor_ = size();
    undo_.clear();
    redo_.clear();
    typing_ = false;
}

void TextBuffer::move(int pos, bool extend)
{
    cursor_ = clamp_to(pos, 0, size());
    if (!extend)
        anchor_ = cursor_;
    typing_ = false;
}

void TextBuffer::select(int from, int to)
{
    anchor_ = clamp_to(from, 0, size());
    cursor_ = clamp_to(to, 0, size());
    typing_ = false;
}

void TextBuffer::replace(int from, int to, const std::u32string& with, bool typing)
{
    from = clamp_to(from, 0, size());
    to   = clamp_to(to, from, size());

    const bool grow = typing && typing_ && !undo_.empty() && from == to && from == cursor_ &&
                      !has_selection() &&
                      from == undo_.back().at + (int)undo_.back().inserted.size();
    if (grow)
    {
        undo_.back().inserted += with;
    }
    else
    {
        Step s;
        s.at       = from;
        s.removed  = text_.substr((size_t)from, (size_t)(to - from));
        s.inserted = with;
        s.cursor   = cursor_;
        s.anchor   = anchor_;
        undo_.push_back(std::move(s));
        if (undo_.size() > kUndoSteps)
            undo_.erase(undo_.begin());
    }
    redo_.clear();

    note_change((size_t)from, (size_t)(to - from));
    put((size_t)from, (size_t)(to - from), with);
    cursor_ = anchor_ = from + (int)with.size();
    typing_ = typing;
}

bool TextBuffer::undo()
{
    if (undo_.empty())
        return false;
    Step s = std::move(undo_.back());
    undo_.pop_back();
    note_change((size_t)s.at, s.inserted.size());
    put((size_t)s.at, s.inserted.size(), s.removed);
    cursor_ = clamp_to(s.cursor, 0, size());
    anchor_ = clamp_to(s.anchor, 0, size());
    redo_.push_back(std::move(s));
    typing_ = false;
    return true;
}

bool TextBuffer::redo()
{
    if (redo_.empty())
        return false;
    Step s = std::move(redo_.back());
    redo_.pop_back();
    note_change((size_t)s.at, s.removed.size());
    put((size_t)s.at, s.removed.size(), s.inserted);
    cursor_ = anchor_ = s.at + (int)s.inserted.size();
    undo_.push_back(std::move(s));
    typing_ = false;
    return true;
}

int TextBuffer::word_before(int pos) const
{
    // Back over the spaces, then over one run: of punctuation, or of a word.
    // Punctuation is a stop of its own, as in every desktop editor:
    // Ctrl+Backspace after "word..." takes the dots and leaves the word
    // (it took both, and Ctrl+Left went past every sign on the way).
    int p = clamp_to(pos, 0, size());
    if (p > 0 && kind(text_, (size_t)p - 1) == Kind::Break)
        return p - 1;
    while (p > 0 && kind(text_, (size_t)p - 1) == Kind::Space)
        --p;
    if (p == 0 || kind(text_, (size_t)p - 1) == Kind::Break)
        return p;
    const Kind k = kind(text_, (size_t)p - 1);
    while (p > 0 && kind(text_, (size_t)p - 1) == k)
        --p;
    return p;
}

int TextBuffer::grapheme_before(int pos) const
{
    const int p = clamp_to(pos, 0, size());
    return (int)uni::grapheme_start_before(text_.data(), text_.size(), (size_t)p);
}

int TextBuffer::grapheme_after(int pos) const
{
    const int p = clamp_to(pos, 0, size());
    return (int)uni::grapheme_end(text_.data(), text_.size(), (size_t)p);
}

int TextBuffer::word_after(int pos) const
{
    const int n = size();
    int       p = clamp_to(pos, 0, n);
    // Over the run the position is in -- a word, or punctuation -- then over
    // the spaces after it: the start of what comes next.
    if (p < n && kind(text_, (size_t)p) == Kind::Break)
        return p + 1;
    if (p < n && kind(text_, (size_t)p) != Kind::Space)
    {
        const Kind k = kind(text_, (size_t)p);
        while (p < n && kind(text_, (size_t)p) == k)
            ++p;
    }
    while (p < n && kind(text_, (size_t)p) == Kind::Space)
        ++p;
    return p;
}

int TextBuffer::word_end(int pos) const
{
    const int n = size();
    int       p = clamp_to(pos, 0, n);
    while (p < n && !wordy(text_, (size_t)p))
        ++p;
    while (p < n && wordy(text_, (size_t)p))
        ++p;
    return p;
}

void TextBuffer::word_at(int pos, int& from, int& to) const
{
    const int n = size();
    pos = clamp_to(pos, 0, n);
    const bool here   = pos < n && wordy(text_, (size_t)pos);
    const bool before = pos > 0 && wordy(text_, (size_t)pos - 1);
    if (!here && !before)
    {
        from = pos;
        to   = pos < n ? pos + 1 : pos;
        return;
    }
    from = here ? pos : pos - 1;
    to   = from;
    while (from > 0 && wordy(text_, (size_t)from - 1))
        --from;
    while (to < n && wordy(text_, (size_t)to))
        ++to;
}

} // namespace dil
