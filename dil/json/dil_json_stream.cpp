// dil::json, streamed -- the engine and its three front ends.
//
// The engine is a state machine that takes one byte at a time, so a document
// may be split anywhere: inside a string, between the two halves of a
// surrogate pair, in the middle of a UTF-8 sequence or of a number. It keeps
// only what the byte it is looking at needs -- the string or number being read,
// the stack of open brackets -- and never the text.
//
// Its rules are json::parse()'s, and so are its errors: each failure is
// reported with the message parse() would give, at the position parse() would
// give it, which the host suite checks by splitting every test document at
// every byte. Where parse() points back at something -- the start of a number,
// the backslash of a bad escape, the opening of a comment -- the engine has
// kept that position.
//
// One translation unit with no dependency but dil_json.cpp's Value.

#include "dil/json/dil_json_stream.h"
#include "dil/json/dil_json_access.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

#include <deque>
#include <unordered_map>

namespace dil {
namespace json {

namespace {

int hex_digit(unsigned char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

void encode_utf8(unsigned cp, std::string& out)
{
    if (cp < 0x80)
        out += (char)cp;
    else if (cp < 0x800)
    {
        out += (char)(0xc0 | (cp >> 6));
        out += (char)(0x80 | (cp & 0x3f));
    }
    else if (cp < 0x10000)
    {
        out += (char)(0xe0 | (cp >> 12));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
    else
    {
        out += (char)(0xf0 | (cp >> 18));
        out += (char)(0x80 | ((cp >> 12) & 0x3f));
        out += (char)(0x80 | ((cp >> 6) & 0x3f));
        out += (char)(0x80 | (cp & 0x3f));
    }
}

// Where a byte is, the way Error says it.
struct Pos
{
    size_t offset = 0;
    int    line   = 1;
    int    column = 1;

    Pos after(unsigned char c) const
    {
        Pos p = *this;
        ++p.offset;
        if (c == '\n')
        {
            ++p.line;
            p.column = 1;
        }
        else
            ++p.column;
        return p;
    }
};

bool is_space(unsigned char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

} // namespace

//-----------------------------------------------------------------------------
// The engine
//-----------------------------------------------------------------------------

namespace detail {

class Engine
{
public:
    Engine(Handler& h, const Options& o, bool multiple)
        : h_(h)
        , opt_(o)
        , multiple_(multiple)
    {
    }

    // Takes bytes until they run out, the text turns out wrong, or yield()
    // was called by the handler -- which the pull reader does after every
    // token. Returns how many bytes it took.
    size_t run(const char* data, size_t n)
    {
        size_t i = 0;
        while (i < n && !failed())
        {
            const unsigned char c = (unsigned char)data[i++];
            byte(c);
            if (yield_)
            {
                yield_ = false;
                break;
            }
        }
        return i;
    }

    bool finish()
    {
        if (failed())
            return false;
        if (finished_)
            return true;
        finished_ = true;

        // A '/' still waiting to see whether it opens a comment was not one.
        if (comment_ == Comment::Slash)
        {
            comment_ = Comment::None;
            structural('/', slash_pos_);
            if (failed())
                return false;
        }
        if (comment_ == Comment::Block || comment_ == Comment::BlockStar)
            return fail("unterminated comment", slash_pos_);
        comment_ = Comment::None;

        switch (mode_)
        {
        case Mode::Bom:
            if (bom_ > 0)
                return fail("not a number", Pos());
            break;   // nothing at all: as for an empty Value below
        case Mode::String:
            return finish_string();
        case Mode::Number:
            if (!end_number_at_end())
                return false;
            break;
        case Mode::Literal:
            return fail("not a value", lit_start_);
        default:
            break;
        }

        switch (mode_)
        {
        case Mode::Bom:
        case Mode::Value:
            if (!stack_.empty() || (!multiple_ && values_ == 0))
                return fail("the text ended where a value was expected", cur_);
            return true;
        case Mode::ObjKeyOrEnd:
        case Mode::ObjKey:
            return fail("a member's name must be a string", cur_);
        case Mode::ObjColon:
            return fail("expected ':' after a member's name", cur_);
        case Mode::ObjNext:
            return fail("expected ',' or '}'", cur_);
        case Mode::ArrValueOrEnd:
        case Mode::ArrValue:
            return fail("the text ended where a value was expected", cur_);
        case Mode::ArrNext:
            return fail("expected ',' or ']'", cur_);
        case Mode::Done:
            return true;
        default:
            return fail("the text ended where a value was expected", cur_);
        }
    }

    void yield() { yield_ = true; }

    bool         failed() const { return !err_.ok(); }
    const Error& error() const { return err_; }
    int          depth() const { return (int)stack_.size(); }
    size_t       values() const { return values_; }
    size_t       offset() const { return cur_.offset; }

    // The handler said stop.
    bool stop() { return fail("stopped", cur_); }

private:
    enum class Mode : uint8_t
    {
        Bom,            // the very start: a byte order mark may be here
        Value,          // a value is next (top level, or after ':')
        ObjKeyOrEnd,    // after '{'
        ObjKey,         // after ',' in an object
        ObjColon,       // after a member's name
        ObjNext,        // after a member's value
        ArrValueOrEnd,  // after '['
        ArrValue,       // after ',' in an array
        ArrNext,        // after an element
        Done,           // after the top-level value
        String,
        Number,
        Literal
    };

    enum class Comment : uint8_t
    {
        None,
        Slash,       // saw '/', not yet known to be a comment
        Line,
        Block,
        BlockStar    // inside /* */, just after a '*'
    };

    enum class Num : uint8_t
    {
        Sign,
        Zero,
        Int,
        FracStart,
        Frac,
        ExpStart,
        ExpSign,
        Exp
    };

    Handler&       h_;
    const Options  opt_;
    const bool     multiple_;

    Error  err_;
    Pos    cur_;
    Mode   mode_    = Mode::Bom;
    Comment comment_ = Comment::None;
    Pos    slash_pos_;
    int    bom_      = 0;
    bool   yield_    = false;
    bool   finished_ = false;
    size_t values_   = 0;

    std::vector<char> stack_;   // '{' or '[' per open container

    // The string being read.
    bool        str_key_ = false;
    std::string str_;
    int         esc_ = 0;        // 0 none, 1 after '\', 2 \u hex, 3 want '\', 4 want 'u', 5 low hex
    Pos         esc_pos_;        // the backslash
    Pos         hex_start_;      // the first hex digit
    Pos         after_hex_;      // just after a high surrogate's digits
    int         hex_n_  = 0;
    unsigned    hex_v_  = 0;
    unsigned    high_   = 0;
    int         u8_rem_ = 0;     // continuation bytes still owed
    int         u8_n_   = 0;
    unsigned    u8_cp_  = 0;
    char        u8_buf_[4] = {};
    Pos         u8_lead_;

    // The number being read.
    Num         num_ = Num::Sign;
    std::string num_text_;
    Pos         num_start_;

    // The literal being read.
    const char* lit_     = nullptr;
    int         lit_at_  = 0;
    Pos         lit_start_;

    bool fail(const char* message, const Pos& at)
    {
        if (!err_.ok())
            return false;
        err_.line    = at.line;
        err_.column  = at.column;
        err_.offset  = at.offset;
        err_.message = message;
        return false;
    }

    //-- one byte ------------------------------------------------------------

    void byte(unsigned char c)
    {
        const Pos here = cur_;
        cur_           = cur_.after(c);

        switch (mode_)
        {
        case Mode::String:
            string_byte(c, here);
            return;
        case Mode::Number:
            number_byte(c, here);
            return;
        case Mode::Literal:
            literal_byte(c, here);
            return;
        case Mode::Bom:
            if (bom_byte(c))
                return;
            break;   // not a BOM: the byte is the text's first
        default:
            break;
        }

        // Structural: space and comments first.
        switch (comment_)
        {
        case Comment::Line:
            if (c == '\n')
                comment_ = Comment::None;
            return;
        case Comment::Block:
            if (c == '*')
                comment_ = Comment::BlockStar;
            return;
        case Comment::BlockStar:
            if (c == '/')
                comment_ = Comment::None;
            else if (c != '*')
                comment_ = Comment::Block;
            return;
        case Comment::Slash:
            if (c == '/')
            {
                comment_ = Comment::Line;
                return;
            }
            if (c == '*')
            {
                comment_ = Comment::Block;
                return;
            }
            // Not a comment after all: the '/' was just a character, and one
            // no structural place allows.
            comment_ = Comment::None;
            structural('/', slash_pos_);
            return;
        case Comment::None:
            break;
        }

        if (is_space(c))
            return;
        if (c == '/' && opt_.comments)
        {
            comment_   = Comment::Slash;
            slash_pos_ = here;
            return;
        }
        structural(c, here);
    }

    // True when the byte belonged to a byte order mark.
    bool bom_byte(unsigned char c)
    {
        static const unsigned char kBom[3] = { 0xef, 0xbb, 0xbf };
        if (c == kBom[bom_])
        {
            if (++bom_ == 3)
            {
                // What follows is the text, and every position counts from it,
                // as json::parse() counts from after the mark.
                cur_  = Pos();
                mode_ = Mode::Value;
            }
            return true;
        }
        if (bom_ > 0)
        {
            // Half a mark is a text that starts with a byte no value can.
            fail("not a number", Pos());
            return true;
        }
        mode_ = Mode::Value;
        return false;
    }

    // A byte outside any string, number or literal, space and comments gone.
    void structural(unsigned char c, const Pos& at)
    {
        switch (mode_)
        {
        case Mode::Bom:
        case Mode::Value:
            start_value(c, at);
            return;

        case Mode::ObjKeyOrEnd:
            if (c == '}')
            {
                close('{');
                return;
            }
            // fall through
        case Mode::ObjKey:
            if (c == '}' && mode_ == Mode::ObjKey && opt_.trailing_commas)
            {
                close('{');
                return;
            }
            if (c != '"')
            {
                fail("a member's name must be a string", at);
                return;
            }
            begin_string(true);
            return;

        case Mode::ObjColon:
            if (c != ':')
            {
                fail("expected ':' after a member's name", at);
                return;
            }
            mode_ = Mode::Value;
            return;

        case Mode::ObjNext:
            if (c == ',')
                mode_ = Mode::ObjKey;
            else if (c == '}')
                close('{');
            else
                fail("expected ',' or '}'", at);
            return;

        case Mode::ArrValueOrEnd:
            if (c == ']')
            {
                close('[');
                return;
            }
            start_value(c, at);
            return;

        case Mode::ArrValue:
            if (c == ']' && opt_.trailing_commas)
            {
                close('[');
                return;
            }
            start_value(c, at);
            return;

        case Mode::ArrNext:
            if (c == ',')
                mode_ = Mode::ArrValue;
            else if (c == ']')
                close('[');
            else
                fail("expected ',' or ']'", at);
            return;

        case Mode::Done:
            if (multiple_)
            {
                start_value(c, at);
                return;
            }
            fail("there is more text after the value", at);
            return;

        default:
            fail("not a value", at);
            return;
        }
    }

    void start_value(unsigned char c, const Pos& at)
    {
        switch (c)
        {
        case '{':
        case '[':
            if ((int)stack_.size() + 1 > opt_.max_depth)
            {
                fail("too deeply nested", at);
                return;
            }
            stack_.push_back((char)c);
            if (!(c == '{' ? h_.begin_object() : h_.begin_array()))
            {
                stop();
                return;
            }
            mode_ = c == '{' ? Mode::ObjKeyOrEnd : Mode::ArrValueOrEnd;
            return;
        case '"':
            begin_string(false);
            return;
        case 't':
            begin_literal("true", at);
            return;
        case 'f':
            begin_literal("false", at);
            return;
        case 'n':
            begin_literal("null", at);
            return;
        default:
            if (c == '-' || (c >= '0' && c <= '9'))
            {
                mode_      = Mode::Number;
                num_start_ = at;
                num_text_.assign(1, (char)c);
                num_ = c == '-' ? Num::Sign : c == '0' ? Num::Zero : Num::Int;
                return;
            }
            fail("not a number", at);
            return;
        }
    }

    void close(char open)
    {
        (void)open;
        stack_.pop_back();
        if (!(open == '{' ? h_.end_object() : h_.end_array()))
        {
            stop();
            return;
        }
        value_done();
    }

    // A value just ended: what may come next depends on what holds it.
    void value_done()
    {
        if (stack_.empty())
        {
            ++values_;
            mode_ = Mode::Done;
        }
        else
            mode_ = stack_.back() == '{' ? Mode::ObjNext : Mode::ArrNext;
    }

    //-- literals ------------------------------------------------------------

    void begin_literal(const char* word, const Pos& at)
    {
        mode_      = Mode::Literal;
        lit_       = word;
        lit_at_    = 1;
        lit_start_ = at;
    }

    void literal_byte(unsigned char c, const Pos& at)
    {
        (void)at;
        if ((unsigned char)lit_[lit_at_] != c)
        {
            fail("not a value", lit_start_);
            return;
        }
        if (lit_[++lit_at_] != '\0')
            return;
        bool go = true;
        if (lit_[0] == 't')
            go = h_.boolean(true);
        else if (lit_[0] == 'f')
            go = h_.boolean(false);
        else
            go = h_.null();
        if (!go)
        {
            stop();
            return;
        }
        value_done();
    }

    //-- numbers -------------------------------------------------------------

    static bool digit(unsigned char c) { return c >= '0' && c <= '9'; }

    void number_byte(unsigned char c, const Pos& at)
    {
        switch (num_)
        {
        case Num::Sign:
            if (c == '0')
                num_ = Num::Zero;
            else if (c >= '1' && c <= '9')
                num_ = Num::Int;
            else
            {
                fail("not a number", num_start_);
                return;
            }
            num_text_ += (char)c;
            return;
        case Num::Zero:
        case Num::Int:
            if (num_ == Num::Int && digit(c))
                break;
            if (c == '.')
            {
                num_ = Num::FracStart;
                break;
            }
            if (c == 'e' || c == 'E')
            {
                num_ = Num::ExpStart;
                break;
            }
            end_number_then(c, at);
            return;
        case Num::FracStart:
            if (!digit(c))
            {
                fail("a decimal point with no digits after it", at);
                return;
            }
            num_ = Num::Frac;
            break;
        case Num::Frac:
            if (digit(c))
                break;
            if (c == 'e' || c == 'E')
            {
                num_ = Num::ExpStart;
                break;
            }
            end_number_then(c, at);
            return;
        case Num::ExpStart:
            if (c == '+' || c == '-')
            {
                num_ = Num::ExpSign;
                break;
            }
            if (!digit(c))
            {
                fail("an exponent with no digits after it", at);
                return;
            }
            num_ = Num::Exp;
            break;
        case Num::ExpSign:
            if (!digit(c))
            {
                fail("an exponent with no digits after it", at);
                return;
            }
            num_ = Num::Exp;
            break;
        case Num::Exp:
            if (digit(c))
                break;
            end_number_then(c, at);
            return;
        }
        num_text_ += (char)c;
    }

    // The byte after a number is not part of it: the number ends, and the byte
    // is taken again as whatever comes next.
    void end_number_then(unsigned char c, const Pos& at)
    {
        if (!emit_number())
            return;
        // Space and comments, then the structural byte -- exactly what byte()
        // would have done with it had the number not been in the way.
        if (is_space(c))
            return;
        if (c == '/' && opt_.comments)
        {
            comment_   = Comment::Slash;
            slash_pos_ = at;
            return;
        }
        structural(c, at);
    }

    bool end_number_at_end()
    {
        switch (num_)
        {
        case Num::Sign:
            return fail("not a number", num_start_);
        case Num::FracStart:
            return fail("a decimal point with no digits after it", cur_);
        case Num::ExpStart:
        case Num::ExpSign:
            return fail("an exponent with no digits after it", cur_);
        default:
            return emit_number();
        }
    }

    bool emit_number()
    {
        const bool whole = num_ == Num::Zero || num_ == Num::Int;
        bool       go    = true;
        bool       done  = false;
        if (whole)
        {
            errno                = 0;
            char*           stop_at = nullptr;
            const long long i    = strtoll(num_text_.c_str(), &stop_at, 10);
            if (errno != ERANGE && stop_at == num_text_.c_str() + num_text_.size())
            {
                go   = h_.integer((int64_t)i);
                done = true;
            }
        }
        if (!done)
            go = h_.number(strtod(num_text_.c_str(), nullptr));
        if (!go)
            return stop();
        value_done();
        return true;
    }

    //-- strings -------------------------------------------------------------

    void begin_string(bool key)
    {
        mode_    = Mode::String;
        str_key_ = key;
        str_.clear();
        esc_    = 0;
        u8_rem_ = 0;
    }

    void end_string()
    {
        if (str_key_)
        {
            if (!h_.key(str_))
            {
                stop();
                return;
            }
            mode_ = Mode::ObjColon;
            return;
        }
        if (!h_.string(str_))
        {
            stop();
            return;
        }
        value_done();
    }

    void string_byte(unsigned char c, const Pos& at)
    {
        if (u8_rem_ > 0)
        {
            if ((c & 0xc0) != 0x80)
            {
                fail("a string is not valid UTF-8", u8_lead_);
                return;
            }
            u8_cp_                = (u8_cp_ << 6) | (c & 0x3fu);
            u8_buf_[u8_n_ - u8_rem_ + 1] = (char)c;
            if (--u8_rem_ > 0)
                return;
            static const unsigned kLeast[4] = { 0, 0x80, 0x800, 0x10000 };
            if (u8_cp_ < kLeast[u8_n_] || u8_cp_ > 0x10ffff || (u8_cp_ >= 0xd800 && u8_cp_ <= 0xdfff))
            {
                fail("a string is not valid UTF-8", u8_lead_);
                return;
            }
            str_.append(u8_buf_, (size_t)(u8_n_ + 1));
            return;
        }

        switch (esc_)
        {
        case 0:
            break;
        case 1:
            esc_ = 0;
            switch (c)
            {
            case '"':  str_ += '"';  return;
            case '\\': str_ += '\\'; return;
            case '/':  str_ += '/';  return;
            case 'b':  str_ += '\b'; return;
            case 'f':  str_ += '\f'; return;
            case 'n':  str_ += '\n'; return;
            case 'r':  str_ += '\r'; return;
            case 't':  str_ += '\t'; return;
            case 'u':
                esc_       = 2;
                hex_n_     = 0;
                hex_v_     = 0;
                hex_start_ = at.after(c);
                return;
            default:
                fail("unknown escape", esc_pos_);
                return;
            }
        case 2:
        case 5:
        {
            const int d = hex_digit(c);
            if (d < 0)
            {
                fail("a \\u escape needs four hex digits", hex_start_);
                return;
            }
            hex_v_ = (hex_v_ << 4) | (unsigned)d;
            if (++hex_n_ < 4)
                return;
            if (esc_ == 2)
            {
                if (hex_v_ >= 0xd800 && hex_v_ <= 0xdbff)
                {
                    high_      = hex_v_;
                    esc_       = 3;
                    after_hex_ = at.after(c);
                    return;
                }
                if (hex_v_ >= 0xdc00 && hex_v_ <= 0xdfff)
                {
                    fail("a low surrogate with no high surrogate before it", at.after(c));
                    return;
                }
                encode_utf8(hex_v_, str_);
                esc_ = 0;
                return;
            }
            if (hex_v_ < 0xdc00 || hex_v_ > 0xdfff)
            {
                fail("a high surrogate followed by something that is not a low one", at.after(c));
                return;
            }
            encode_utf8(0x10000 + ((high_ - 0xd800) << 10) + (hex_v_ - 0xdc00), str_);
            esc_ = 0;
            return;
        }
        case 3:
            if (c != '\\')
            {
                fail("a high surrogate with no low surrogate after it", after_hex_);
                return;
            }
            esc_ = 4;
            return;
        case 4:
            if (c != 'u')
            {
                fail("a high surrogate with no low surrogate after it", after_hex_);
                return;
            }
            esc_       = 5;
            hex_n_     = 0;
            hex_v_     = 0;
            hex_start_ = at.after(c);
            return;
        }

        if (c == '"')
        {
            end_string();
            return;
        }
        if (c == '\\')
        {
            esc_     = 1;
            esc_pos_ = at;
            return;
        }
        if (c < 0x20)
        {
            fail("a control character in a string must be escaped", at);
            return;
        }
        if (c < 0x80)
        {
            str_ += (char)c;
            return;
        }

        if ((c & 0xe0) == 0xc0)      { u8_n_ = 1; u8_cp_ = c & 0x1fu; }
        else if ((c & 0xf0) == 0xe0) { u8_n_ = 2; u8_cp_ = c & 0x0fu; }
        else if ((c & 0xf8) == 0xf0) { u8_n_ = 3; u8_cp_ = c & 0x07u; }
        else
        {
            fail("a string is not valid UTF-8", at);
            return;
        }
        u8_rem_    = u8_n_;
        u8_buf_[0] = (char)c;
        u8_lead_   = at;
    }

    bool finish_string()
    {
        if (u8_rem_ > 0)
            return fail("a string is not valid UTF-8", u8_lead_);
        switch (esc_)
        {
        case 2:
        case 5:
            return fail("a \\u escape needs four hex digits", hex_start_);
        case 3:
        case 4:
            return fail("a high surrogate with no low surrogate after it", after_hex_);
        default:
            return fail("unterminated string", cur_);
        }
    }
};

} // namespace detail

//-----------------------------------------------------------------------------
// Building values out of events
//-----------------------------------------------------------------------------
//
// What the pull reader's read_value() and the element stream share: events in,
// one Value out. Objects are filled the way json::parse() fills them -- a
// duplicate name replaces the member already there, found by a scan while the
// object is small and through an index once it is not.

namespace {

class Builder
{
public:
    bool active() const { return !stack_.empty(); }
    bool done() const { return done_; }

    Value take()
    {
        done_ = false;
        return std::move(result_);
    }

    void reset()
    {
        stack_.clear();
        done_   = false;
        result_ = Value();
    }

    void begin(bool object)
    {
        Level l;
        if (object)
            l.v.make_object();
        else
            l.v.make_array();
        stack_.push_back(std::move(l));
    }

    void key(const std::string& k) { stack_.back().key = k; }

    void end()
    {
        Value v = std::move(stack_.back().v);
        if (stack_.back().indexed)
            ParseAccess::adopt_index(v, std::move(stack_.back().index));
        stack_.pop_back();
        add(std::move(v));
    }

    void add(Value v)
    {
        if (stack_.empty())
        {
            result_ = std::move(v);
            done_   = true;
            return;
        }
        Level& top = stack_.back();
        if (top.v.is_array())
        {
            top.v.push_back(std::move(v));
            return;
        }

        Value::Members&  ms        = ParseAccess::members(top.v);
        constexpr size_t kScanUpTo = 16;
        size_t           at        = (size_t)-1;
        if (!top.indexed && ms.size() >= kScanUpTo)
        {
            top.index.reserve(ms.size() * 2);
            for (size_t i = 0; i < ms.size(); ++i)
                top.index[ms[i].first] = i;
            top.indexed = true;
        }
        if (top.indexed)
        {
            const auto it = top.index.find(top.key);
            if (it != top.index.end())
                at = it->second;
        }
        else
        {
            for (size_t n = ms.size(); n > 0; --n)
                if (ms[n - 1].first == top.key)
                {
                    at = n - 1;
                    break;
                }
        }
        if (at != (size_t)-1)
            ms[at].second = std::move(v);
        else
        {
            if (top.indexed)
                top.index.emplace(top.key, ms.size());
            ms.emplace_back(std::move(top.key), std::move(v));
        }
        top.key.clear();
    }

private:
    struct Level
    {
        Value                                   v;
        std::string                             key;
        std::unordered_map<std::string, size_t> index;
        bool                                    indexed = false;
    };

    std::vector<Level> stack_;
    Value              result_;
    bool               done_ = false;
};

} // namespace

//-----------------------------------------------------------------------------
// Parser
//-----------------------------------------------------------------------------

Parser::Parser(Handler& h, const Options& options, bool multiple)
    : e_(new detail::Engine(h, options, multiple))
{
}

Parser::~Parser() = default;

bool Parser::feed(const char* data, size_t n)
{
    if (!data)
        n = 0;
    size_t at = 0;
    while (at < n && !e_->failed())
        at += e_->run(data + at, n - at);
    return !e_->failed();
}

bool Parser::finish() { return e_->finish(); }

const Error& Parser::error() const { return e_->error(); }
int          Parser::depth() const { return e_->depth(); }
size_t       Parser::values() const { return e_->values(); }
size_t       Parser::offset() const { return e_->offset(); }

//-----------------------------------------------------------------------------
// Reader
//-----------------------------------------------------------------------------

const char* token_name(TokenKind k)
{
    switch (k)
    {
    case TokenKind::BeginObject: return "begin-object";
    case TokenKind::EndObject:   return "end-object";
    case TokenKind::BeginArray:  return "begin-array";
    case TokenKind::EndArray:    return "end-array";
    case TokenKind::Key:         return "key";
    case TokenKind::String:      return "string";
    case TokenKind::Int:         return "int";
    case TokenKind::Double:      return "double";
    case TokenKind::Bool:        return "bool";
    case TokenKind::Null:        return "null";
    case TokenKind::End:         return "end";
    case TokenKind::NeedMore:    return "need-more";
    case TokenKind::Bad:         return "bad";
    }
    return "?";
}

struct Reader::Impl : Handler
{
    std::unique_ptr<detail::Engine> engine;
    std::string                     pending;
    size_t                          used   = 0;
    bool                            closed = false;
    bool                            ended  = false;
    std::deque<Token>               queue;
    Token                           cur;
    int                             depth = 0;

    // skip(): the depth to come back to, and whether the value is still to
    // begin (the last token was a key, or nothing yet).
    bool skipping      = false;
    bool skip_to_begin = false;
    int  skip_depth    = 0;

    // read_value(): what it is building, and the kind of that value's first
    // token, which is what it answers once the value is whole.
    Builder   building;
    TokenKind building_first = TokenKind::Null;
    bool      finish_called  = false;

    Impl(const Options& o, bool multiple)
        : engine(new detail::Engine(*this, o, multiple))
    {
    }

    void push(Token t)
    {
        queue.push_back(std::move(t));
        engine->yield();
    }
    bool simple(TokenKind k)
    {
        Token t;
        t.kind = k;
        push(std::move(t));
        return true;
    }

    bool begin_object() override { return simple(TokenKind::BeginObject); }
    bool end_object() override { return simple(TokenKind::EndObject); }
    bool begin_array() override { return simple(TokenKind::BeginArray); }
    bool end_array() override { return simple(TokenKind::EndArray); }
    bool key(const std::string& k) override
    {
        Token t;
        t.kind = TokenKind::Key;
        t.text = k;
        push(std::move(t));
        return true;
    }
    bool string(const std::string& s) override
    {
        Token t;
        t.kind = TokenKind::String;
        t.text = s;
        push(std::move(t));
        return true;
    }
    bool integer(int64_t i) override
    {
        Token t;
        t.kind = TokenKind::Int;
        t.i    = i;
        t.d    = (double)i;
        push(std::move(t));
        return true;
    }
    bool number(double d) override
    {
        Token t;
        t.kind = TokenKind::Double;
        t.d    = d;
        push(std::move(t));
        return true;
    }
    bool boolean(bool b) override
    {
        Token t;
        t.kind = TokenKind::Bool;
        t.b    = b;
        push(std::move(t));
        return true;
    }
    bool null() override { return simple(TokenKind::Null); }

    // One token, skipping nothing.
    const Token& raw_next()
    {
        for (;;)
        {
            if (!queue.empty())
            {
                cur = std::move(queue.front());
                queue.pop_front();
                if (cur.kind == TokenKind::BeginObject || cur.kind == TokenKind::BeginArray)
                    ++depth;
                else if (cur.kind == TokenKind::EndObject || cur.kind == TokenKind::EndArray)
                    --depth;
                return cur;
            }
            if (engine->failed())
            {
                cur      = Token();
                cur.kind = TokenKind::Bad;
                return cur;
            }
            if (ended)
            {
                cur      = Token();
                cur.kind = TokenKind::End;
                return cur;
            }
            if (used < pending.size())
            {
                used += engine->run(pending.data() + used, pending.size() - used);
                if (used == pending.size())
                {
                    pending.clear();
                    used = 0;
                }
                else if (used > 64 * 1024 && used * 2 > pending.size())
                {
                    pending.erase(0, used);
                    used = 0;
                }
                continue;
            }
            if (closed)
            {
                // The text is all there. finish() may let out one last token
                // -- a number is only known to have ended at the end -- or
                // find the text unfinished, which is Bad, above.
                if (!finish_called)
                {
                    finish_called = true;
                    engine->finish();
                    continue;
                }
                ended = true;
                continue;
            }
            cur      = Token();
            cur.kind = TokenKind::NeedMore;
            return cur;
        }
    }

    // Finishes a skip in progress. False when it could not yet: the token in
    // `cur` (NeedMore or Bad) is then the answer.
    bool run_skip()
    {
        while (skipping)
        {
            const Token& t = raw_next();
            if (t.kind == TokenKind::NeedMore || t.kind == TokenKind::Bad || t.kind == TokenKind::End)
            {
                if (t.kind != TokenKind::NeedMore)
                    skipping = false;
                return false;
            }
            if (skip_to_begin)
            {
                skip_to_begin = false;
                if (t.kind == TokenKind::BeginObject || t.kind == TokenKind::BeginArray)
                {
                    skip_depth = depth - 1;
                    continue;
                }
                skipping = false;   // a scalar: that was the whole value
                return true;
            }
            if ((t.kind == TokenKind::EndObject || t.kind == TokenKind::EndArray) && depth == skip_depth)
                skipping = false;
        }
        return true;
    }
};

Reader::Reader(const Options& options, bool multiple)
    : m_(new Impl(options, multiple))
{
}

Reader::Reader(const char* text, size_t n, const Options& options)
    : m_(new Impl(options, false))
{
    append(text, n);
    close();
}

Reader::Reader(const std::string& text, const Options& options)
    : Reader(text.data(), text.size(), options)
{
}

Reader::~Reader() = default;

void Reader::append(const char* data, size_t n)
{
    if (data && n)
        m_->pending.append(data, n);
}

void Reader::close() { m_->closed = true; }

const Token& Reader::next()
{
    if (m_->skipping && !m_->run_skip())
        return m_->cur;
    return m_->raw_next();
}

bool Reader::skip()
{
    const TokenKind last = m_->cur.kind;
    if (last == TokenKind::Bad)
        return false;
    if (last == TokenKind::BeginObject || last == TokenKind::BeginArray)
    {
        m_->skipping      = true;
        m_->skip_to_begin = false;
        m_->skip_depth    = m_->depth - 1;
    }
    else if (last == TokenKind::Key)
    {
        m_->skipping      = true;
        m_->skip_to_begin = true;
    }
    else
        return true;
    m_->run_skip();
    return m_->cur.kind != TokenKind::Bad;
}

TokenKind Reader::read_value(Value& out)
{
    Builder& b = m_->building;
    for (;;)
    {
        const Token& t = next();
        switch (t.kind)
        {
        case TokenKind::NeedMore:
            return TokenKind::NeedMore;
        case TokenKind::Bad:
            b.reset();
            return TokenKind::Bad;
        case TokenKind::End:
            b.reset();
            return TokenKind::End;
        case TokenKind::Key:
            if (!b.active())
                return TokenKind::Key;
            b.key(t.text);
            continue;
        case TokenKind::EndObject:
        case TokenKind::EndArray:
            if (!b.active())
                return t.kind;
            b.end();
            break;
        case TokenKind::BeginObject:
        case TokenKind::BeginArray:
            if (!b.active())
                m_->building_first = t.kind;
            b.begin(t.kind == TokenKind::BeginObject);
            continue;
        default:
        {
            Value v;
            switch (t.kind)
            {
            case TokenKind::String: v = Value(t.text); break;
            case TokenKind::Int:    v = Value((long long)t.i); break;
            case TokenKind::Double: v = Value(t.d); break;
            case TokenKind::Bool:   v = Value(t.b); break;
            default:                break;
            }
            if (!b.active())
                m_->building_first = t.kind;
            b.add(std::move(v));
            break;
        }
        }
        if (b.done())
        {
            out = b.take();
            return m_->building_first;
        }
    }
}

const Error& Reader::error() const { return m_->engine->error(); }
int          Reader::depth() const { return m_->depth; }

//-----------------------------------------------------------------------------
// ElementStream
//-----------------------------------------------------------------------------

struct ElementStream::Impl : Handler
{
    std::vector<std::string> pointer;
    bool                     ndjson = false;
    Each                     each;
    std::unique_ptr<detail::Engine> engine;

    // Where the parse is: one frame per open container, with the index of the
    // element being read or the name of the member.
    struct Frame
    {
        bool        array = false;
        size_t      index = 0;
        std::string key;
    };
    std::vector<Frame> frames;

    bool   in_target  = false;
    size_t target_len = 0;   // frames.size() while directly inside the array
    bool   seen       = false;
    size_t delivered  = 0;

    Builder building;

    // Does the value about to begin sit exactly where the pointer points?
    bool here_is_target() const
    {
        if (frames.size() != pointer.size())
            return false;
        for (size_t i = 0; i < frames.size(); ++i)
        {
            const Frame& f = frames[i];
            if (f.array ? std::to_string(f.index) != pointer[i] : f.key != pointer[i])
                return false;
        }
        return true;
    }

    // Whether an element of the target begins (or is going on) at this depth.
    bool capturing() const
    {
        if (ndjson)
            return true;
        return in_target && frames.size() >= target_len;
    }

    bool deliver()
    {
        ++delivered;
        Value v = building.take();
        return each ? each(std::move(v)) : true;
    }

    // Bookkeeping when a value (of any kind) completed inside frames.back().
    void completed_in_parent()
    {
        if (!frames.empty() && frames.back().array)
            ++frames.back().index;
    }

    bool begin(bool object)
    {
        if (capturing())
        {
            building.begin(object);
        }
        else if (!object && !in_target && !ndjson && here_is_target())
        {
            in_target  = true;
            seen       = true;
            target_len = frames.size() + 1;
        }
        Frame f;
        f.array = !object;
        frames.push_back(f);
        return true;
    }

    bool end(bool object)
    {
        (void)object;
        frames.pop_back();
        if (in_target && frames.size() + 1 == target_len && !building.active())
        {
            // The target array itself closed.
            in_target = false;
            completed_in_parent();
            return true;
        }
        if (building.active())
        {
            building.end();
            if (building.done())
            {
                completed_in_parent();
                return deliver();
            }
        }
        completed_in_parent();
        return true;
    }

    bool scalar(Value v)
    {
        if (capturing())
        {
            building.add(std::move(v));
            if (building.done())
            {
                completed_in_parent();
                return deliver();
            }
        }
        completed_in_parent();
        return true;
    }

    bool begin_object() override { return begin(true); }
    bool end_object() override { return end(true); }
    bool begin_array() override { return begin(false); }
    bool end_array() override { return end(false); }
    bool key(const std::string& k) override
    {
        if (!frames.empty())
            frames.back().key = k;
        if (building.active())
            building.key(k);
        return true;
    }
    bool string(const std::string& s) override { return scalar(Value(s)); }
    bool integer(int64_t i) override { return scalar(Value((long long)i)); }
    bool number(double d) override { return scalar(Value(d)); }
    bool boolean(bool b) override { return scalar(Value(b)); }
    bool null() override { return scalar(Value()); }
};

namespace {

// RFC 6901: "/a/b" -> {"a", "b"}, "~1" is '/', "~0" is '~'. "" is the root.
std::vector<std::string> split_pointer(const std::string& p)
{
    std::vector<std::string> out;
    if (p.empty())
        return out;
    size_t at = p[0] == '/' ? 1 : 0;   // a missing leading '/' is forgiven
    for (;;)
    {
        const size_t slash = p.find('/', at);
        std::string  raw   = p.substr(at, slash == std::string::npos ? std::string::npos : slash - at);
        std::string  token;
        for (size_t i = 0; i < raw.size(); ++i)
        {
            if (raw[i] == '~' && i + 1 < raw.size() && (raw[i + 1] == '0' || raw[i + 1] == '1'))
            {
                token += raw[i + 1] == '0' ? '~' : '/';
                ++i;
            }
            else
                token += raw[i];
        }
        out.push_back(token);
        if (slash == std::string::npos)
            break;
        at = slash + 1;
    }
    return out;
}

} // namespace

ElementStream::ElementStream(std::string pointer, Each each, const Options& options)
    : m_(new Impl())
{
    m_->pointer = split_pointer(pointer);
    m_->each    = std::move(each);
    m_->engine.reset(new detail::Engine(*m_, options, false));
}

ElementStream::ElementStream() = default;

ElementStream ElementStream::ndjson(Each each, const Options& options)
{
    ElementStream s;
    s.m_.reset(new Impl());
    s.m_->ndjson = true;
    s.m_->each   = std::move(each);
    s.m_->engine.reset(new detail::Engine(*s.m_, options, true));
    return s;
}

ElementStream::ElementStream(ElementStream&&) noexcept            = default;
ElementStream& ElementStream::operator=(ElementStream&&) noexcept = default;
ElementStream::~ElementStream()                                   = default;

bool ElementStream::feed(const char* data, size_t n)
{
    if (!data)
        n = 0;
    detail::Engine& e  = *m_->engine;
    size_t          at = 0;
    while (at < n && !e.failed())
        at += e.run(data + at, n - at);
    return !e.failed();
}

bool ElementStream::finish() { return m_->engine->finish(); }

const Error& ElementStream::error() const { return m_->engine->error(); }
size_t       ElementStream::elements() const { return m_->delivered; }
bool         ElementStream::found() const { return m_->ndjson || m_->seen; }

} // namespace json
} // namespace dil
