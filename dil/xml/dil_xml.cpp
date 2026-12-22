// dil::xml -- see dil_xml.h.
#include "dil/xml/dil_xml.h"

#include <string.h>

#include <algorithm>
#include <unordered_set>

#include <utility>

namespace dil {
namespace xml {

namespace {

constexpr std::string_view kXmlNamespace = "http://www.w3.org/XML/1998/namespace";

// A hostile document can make a few bytes of entities into gigabytes; a real one
// does not need more than this from one token.
constexpr size_t kMaxExpansion   = size_t(1) << 23;
constexpr int    kMaxEntityDepth = 16;
constexpr size_t kMaxEntities    = 4096;

// Looking an attribute or a prefix up is a scan, so a document that declares
// them by the hundred thousand is a way to make a parse quadratic. Real ones
// have a dozen.
constexpr size_t kMaxAttributes  = 4096;
constexpr size_t kMaxNamespaces  = 1024;

inline bool is_space(char c) { return c == ' ' || c == '\t' || c == '\n' || c == '\r'; }

inline bool is_name_start(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return (u >= 'a' && u <= 'z') || (u >= 'A' && u <= 'Z') || u == '_' || u == ':' || u >= 0x80;
}

inline bool is_name_char(char c)
{
    const unsigned char u = static_cast<unsigned char>(c);
    return is_name_start(c) || (u >= '0' && u <= '9') || u == '-' || u == '.';
}

inline bool starts_with(std::string_view s, std::string_view prefix)
{
    return s.size() >= prefix.size() && memcmp(s.data(), prefix.data(), prefix.size()) == 0;
}

bool iequals(std::string_view a, std::string_view b)
{
    if (a.size() != b.size())
        return false;
    for (size_t i = 0; i < a.size(); ++i)
    {
        char x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = char(x + 32);
        if (y >= 'A' && y <= 'Z') y = char(y + 32);
        if (x != y)
            return false;
    }
    return true;
}

void append_utf8(std::string& out, uint32_t cp)
{
    if (cp < 0x80)
        out.push_back(char(cp));
    else if (cp < 0x800)
    {
        out.push_back(char(0xC0 | (cp >> 6)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    }
    else if (cp < 0x10000)
    {
        out.push_back(char(0xE0 | (cp >> 12)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    }
    else
    {
        out.push_back(char(0xF0 | (cp >> 18)));
        out.push_back(char(0x80 | ((cp >> 12) & 0x3F)));
        out.push_back(char(0x80 | ((cp >> 6) & 0x3F)));
        out.push_back(char(0x80 | (cp & 0x3F)));
    }
}

// windows-1252 from 0x80 to 0x9F; the five it leaves undefined stay themselves.
const uint16_t kCp1252[32] = {
    0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
    0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
    0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
    0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

void from_single_byte(const uint8_t* p, size_t n, bool cp1252, std::string& out)
{
    out.reserve(n + n / 8 + 16);
    for (size_t i = 0; i < n; ++i)
    {
        uint32_t c = p[i];
        if (cp1252 && c >= 0x80 && c < 0xA0)
            c = kCp1252[c - 0x80];
        append_utf8(out, c);
    }
}

void from_utf16(const uint8_t* p, size_t n, bool big_endian, std::string& out)
{
    out.reserve(n / 2 * 3 / 2 + 16);
    auto unit = [&](size_t i) -> uint32_t {
        return big_endian ? uint32_t(p[i] << 8 | p[i + 1]) : uint32_t(p[i + 1] << 8 | p[i]);
    };
    for (size_t i = 0; i + 1 < n; i += 2)
    {
        uint32_t u = unit(i);
        if (u >= 0xD800 && u < 0xDC00)
        {
            if (i + 3 < n)
            {
                const uint32_t lo = unit(i + 2);
                if (lo >= 0xDC00 && lo < 0xE000)
                {
                    u = 0x10000 + ((u - 0xD800) << 10) + (lo - 0xDC00);
                    i += 2;
                }
                else
                    u = 0xFFFD;
            }
            else
                u = 0xFFFD;
        }
        else if (u >= 0xDC00 && u < 0xE000)
            u = 0xFFFD;
        append_utf8(out, u);
    }
}

// The value of a pseudo-attribute (version, encoding, standalone) of an XML
// declaration; `decl` runs from "<?xml" to just before "?>".
std::string_view pseudo_attr(std::string_view decl, std::string_view name)
{
    size_t i = 5;
    const size_t n = decl.size();
    while (i < n)
    {
        while (i < n && is_space(decl[i])) ++i;
        const size_t nb = i;
        while (i < n && is_name_char(decl[i])) ++i;
        const std::string_view key = decl.substr(nb, i - nb);
        while (i < n && is_space(decl[i])) ++i;
        if (i >= n || decl[i] != '=' || key.empty())
            return {};
        ++i;
        while (i < n && is_space(decl[i])) ++i;
        if (i >= n || (decl[i] != '"' && decl[i] != '\''))
            return {};
        const char q = decl[i++];
        const size_t end = decl.find(q, i);
        if (end == std::string_view::npos)
            return {};
        if (key == name)
            return decl.substr(i, end - i);
        i = end + 1;
    }
    return {};
}

bool has_byte(std::string_view s, char c)
{
    return !s.empty() && memchr(s.data(), c, s.size()) != nullptr;
}

} // namespace

// ---- input ---------------------------------------------------------------

void Reader::set_data(const char* data, size_t size)
{
    enum class Conv { None, Utf16le, Utf16be, Latin1, Cp1252 } conv = Conv::None;
    const uint8_t* b = reinterpret_cast<const uint8_t*>(data);
    size_t skip = 0;

    if (size >= 3 && b[0] == 0xEF && b[1] == 0xBB && b[2] == 0xBF)
        skip = 3;
    else if (size >= 2 && b[0] == 0xFF && b[1] == 0xFE)
        conv = Conv::Utf16le, skip = 2;
    else if (size >= 2 && b[0] == 0xFE && b[1] == 0xFF)
        conv = Conv::Utf16be, skip = 2;
    else if (size >= 4 && b[0] == '<' && b[1] == 0 && b[2] == '?' && b[3] == 0)
        conv = Conv::Utf16le;
    else if (size >= 4 && b[0] == 0 && b[1] == '<' && b[2] == 0 && b[3] == '?')
        conv = Conv::Utf16be;

    if (conv == Conv::None)
    {
        const std::string_view head(data + skip, size - skip);
        if (head.size() > 5 && starts_with(head, "<?xml") && is_space(head[5]))
        {
            const size_t end = head.find("?>");
            if (end != std::string_view::npos)
            {
                const std::string_view enc = pseudo_attr(head.substr(0, end), "encoding");
                if (iequals(enc, "iso-8859-1") || iequals(enc, "iso_8859-1") || iequals(enc, "latin1") ||
                    iequals(enc, "latin-1") || iequals(enc, "l1") || iequals(enc, "iso-ir-100"))
                    conv = Conv::Latin1;
                else if (iequals(enc, "windows-1252") || iequals(enc, "cp1252"))
                    conv = Conv::Cp1252;
            }
        }
    }

    owned_.clear();
    if (conv == Conv::None)
    {
        data_ = data + skip;
        size_ = size - skip;
    }
    else
    {
        if (conv == Conv::Utf16le || conv == Conv::Utf16be)
            from_utf16(b + skip, size - skip, conv == Conv::Utf16be, owned_);
        else
            from_single_byte(b + skip, size - skip, conv == Conv::Cp1252, owned_);
        data_ = owned_.data();
        size_ = owned_.size();
    }

    doc_data_ = data_;
    doc_size_ = size_;
    frames_.clear();
    frame_ref_ = 0;
    frame_bytes_ = 0;
    pos_ = 0;
    at_offset_ = 0;
    at_line_ = 1;
    at_line_start_ = 0;
    token_ = Token::None;
    token_start_ = 0;
    started_ = false;
    seen_root_ = false;
    pending_end_ = false;
    ended_ = false;
    ended_ns_base_ = 0;
    error_ = Error();
    stack_.clear();
    ns_.clear();
    entities_.clear();
    entity_at_.clear();
    qname_ = prefix_ = local_ = std::string_view();
    uri_.clear();
    attrs_.clear();
    attr_used_ = 0;
    text_view_ = std::string_view();
    pi_target_ = std::string_view();
    cdata_ = false;
    expanded_ = 0;
    decode_error_ = nullptr;
    version_ = encoding_ = std::string_view();
}

// ---- errors and positions -------------------------------------------------

Token Reader::fail(std::string message)
{
    // Inside an entity's text: the error is where the document uses it.
    if (!frames_.empty())
    {
        data_ = doc_data_;
        size_ = doc_size_;
        pos_  = frame_ref_;
        frames_.clear();
    }
    if (pos_ > size_)
        pos_ = size_;
    error_.message = std::move(message);
    error_.offset = pos_;
    position_of(pos_, error_.line, error_.column);
    token_ = Token::Invalid;
    text_view_ = std::string_view();
    attrs_.clear();
    return token_;
}

void Reader::position_of(uint64_t offset, uint64_t& line, uint64_t& column) const
{
    if (offset > doc_size_)
        offset = doc_size_;
    if (offset < at_offset_)
    {
        at_offset_     = 0;
        at_line_       = 1;
        at_line_start_ = 0;
    }
    uint64_t l    = at_line_;
    uint64_t last = at_line_start_;
    for (uint64_t i = at_offset_; i < offset; ++i)
        if (doc_data_[i] == '\n')
        {
            ++l;
            last = i + 1;
        }
    at_offset_     = offset;
    at_line_       = l;
    at_line_start_ = last;
    line = l;
    column = offset - last + 1;
}

uint64_t Reader::line_number() const
{
    uint64_t line = 0, column = 0;
    position_of(token_start_, line, column);
    return line;
}

uint64_t Reader::column_number() const
{
    uint64_t line = 0, column = 0;
    position_of(token_start_, line, column);
    return column;
}

// ---- reading --------------------------------------------------------------

bool Reader::read_declaration()
{
    const std::string_view rest(data_, size_);
    const size_t end = rest.find("?>");
    if (end == std::string_view::npos)
    {
        pos_ = size_;
        fail("Unterminated XML declaration.");
        return false;
    }
    const std::string_view decl = rest.substr(0, end);
    version_ = pseudo_attr(decl, "version");
    encoding_ = pseudo_attr(decl, "encoding");
    pos_ = end + 2;
    return true;
}

Token Reader::read_next()
{
    if (at_end())
        return token_;
    if (ended_)
    {
        ns_.erase(ns_.begin() + static_cast<std::ptrdiff_t>(ended_ns_base_), ns_.end());
        ended_ = false;
    }
    attrs_.clear();
    text_view_ = std::string_view();
    pi_target_ = std::string_view();
    cdata_ = false;
    expanded_ = 0;

    if (!started_)
    {
        started_ = true;
        token_start_ = 0;
        if (size_ > 5 && starts_with(std::string_view(data_, size_), "<?xml") && is_space(data_[5]))
            if (!read_declaration())
                return token_;
        token_ = Token::StartDocument;
        return token_;
    }

    if (pending_end_)
    {
        pending_end_ = false;
        token_start_ = frames_.empty() ? pos_ : frame_ref_;
        return emit_end();
    }

    // An entity's text read to its end: back to the text it stood in, its
    // elements all closed.
    while (pos_ >= size_ && !frames_.empty())
    {
        const Frame f = frames_.back();
        if (stack_.size() != f.depth)
            return fail("An entity's elements have to close inside it.");
        frames_.pop_back();
        data_ = f.data;
        size_ = f.size;
        pos_  = f.resume;
    }

    if (stack_.empty())
        while (pos_ < size_ && is_space(data_[pos_]))
            ++pos_;
    token_start_ = frames_.empty() ? pos_ : frame_ref_;

    if (pos_ >= size_)
    {
        if (!stack_.empty() || !seen_root_)
            return fail("Premature end of document.");
        token_ = Token::EndDocument;
        return token_;
    }

    if (data_[pos_] != '<')
    {
        if (stack_.empty())
            return fail(seen_root_ ? "Extra content at end of document." : "Start tag expected.");
        return read_text();
    }

    if (pos_ + 1 >= size_)
    {
        pos_ = size_;
        return fail("Premature end of document.");
    }
    switch (data_[pos_ + 1])
    {
    case '!':
        return read_bang();
    case '?':
        return read_pi();
    case '/':
        if (stack_.empty())
            return fail(seen_root_ ? "Extra content at end of document." : "Start tag expected.");
        if (!frames_.empty() && stack_.size() <= frames_.back().depth)
            return fail("An entity's elements have to close inside it.");
        return read_end_tag();
    default:
        if (stack_.empty() && seen_root_)
            return fail("Extra content at end of document.");
        return read_start_tag();
    }
}

Token Reader::read_text()
{
    const void* lt = memchr(data_ + pos_, '<', size_ - pos_);
    size_t end = lt ? static_cast<size_t>(static_cast<const char*>(lt) - data_) : size_;
    // An entity whose text is markup is read as markup: the
    // text stops before its reference, and the entity's text is read next as
    // if it stood there.
    for (size_t amp = pos_; amp < end;)
    {
        const void* a = memchr(data_ + amp, '&', end - amp);
        if (!a)
            break;
        amp = static_cast<size_t>(static_cast<const char*>(a) - data_);
        const size_t lim  = std::min(end, amp + 1026);
        const void*  semi = memchr(data_ + amp + 1, ';', lim - (amp + 1));
        if (semi)
        {
            const size_t s = static_cast<size_t>(static_cast<const char*>(semi) - data_);
            Entity* e = s > amp + 1 ? find_entity(std::string_view(data_ + amp + 1, s - amp - 1)) : nullptr;
            if (e && has_markup(*e, 0))
            {
                if (amp > pos_)
                {
                    end = amp;   // the text before it first
                    break;
                }
                return enter_entity(*e, s + 1);
            }
        }
        ++amp;
    }
    const std::string_view raw(data_ + pos_, end - pos_);
    if (!has_byte(raw, '&') && !has_byte(raw, '\r'))
        text_view_ = raw;
    else
    {
        if (!decode(raw, false, text_))
            return fail(decode_error_);
        text_view_ = text_;
    }
    pos_ = end;
    // Text that comes to nothing (an empty entity) is no token.
    if (text_view_.empty())
        return read_next();
    token_ = Token::Characters;
    return token_;
}

Token Reader::read_bang()
{
    const std::string_view rest(data_ + pos_, size_ - pos_);

    if (starts_with(rest, "<!--"))
    {
        const size_t end = rest.find("-->", 4);
        if (end == std::string_view::npos)
        {
            pos_ = size_;
            return fail("Unterminated comment.");
        }
        text_view_ = rest.substr(4, end - 4);
        pos_ += end + 3;
        token_ = Token::Comment;
        return token_;
    }

    if (starts_with(rest, "<![CDATA["))
    {
        if (stack_.empty())
            return fail("CDATA section outside the root element.");
        const size_t end = rest.find("]]>", 9);
        if (end == std::string_view::npos)
        {
            pos_ = size_;
            return fail("Unterminated CDATA section.");
        }
        const std::string_view raw = rest.substr(9, end - 9);
        if (has_byte(raw, '\r'))
        {
            text_.clear();
            for (size_t i = 0; i < raw.size(); ++i)
            {
                if (raw[i] == '\r')
                {
                    text_.push_back('\n');
                    if (i + 1 < raw.size() && raw[i + 1] == '\n')
                        ++i;
                }
                else
                    text_.push_back(raw[i]);
            }
            text_view_ = text_;
        }
        else
            text_view_ = raw;
        cdata_ = true;
        pos_ += end + 3;
        token_ = Token::Characters;
        return token_;
    }

    if (starts_with(rest, "<!DOCTYPE"))
    {
        if (seen_root_ || !stack_.empty())
            return fail("A DOCTYPE is only allowed before the root element.");
        const size_t n = rest.size();
        size_t p = 9;
        bool subset = false;
        for (; p < n; ++p)
        {
            const char ch = rest[p];
            if (ch == '"' || ch == '\'')
            {
                const size_t q = rest.find(ch, p + 1);
                if (q == std::string_view::npos)
                {
                    p = n;
                    break;
                }
                p = q;
            }
            else if (ch == '<' && starts_with(rest.substr(p), "<!--"))
            {
                const size_t q = rest.find("-->", p + 4);
                if (q == std::string_view::npos)
                {
                    p = n;
                    break;
                }
                p = q + 2;
            }
            else if (ch == '[')
                subset = true;
            else if (ch == ']')
                subset = false;
            else if (ch == '>' && !subset)
                break;
        }
        if (p >= n)
        {
            pos_ = size_;
            return fail("Unterminated DOCTYPE.");
        }
        std::string_view body = rest.substr(9, p - 9);
        while (!body.empty() && is_space(body.front()))
            body.remove_prefix(1);
        read_dtd_entities(body);
        text_view_ = body;
        pos_ += p + 1;
        token_ = Token::Dtd;
        return token_;
    }

    return fail("Unexpected markup after '<!'.");
}

Token Reader::read_pi()
{
    const size_t n = size_;
    size_t p = pos_ + 2;
    const size_t nb = p;
    while (p < n && is_name_char(data_[p]))
        ++p;
    if (p == nb || !is_name_start(data_[nb]))
    {
        pos_ = p;
        return fail("Invalid processing instruction target.");
    }
    const std::string_view target(data_ + nb, p - nb);
    if (iequals(target, "xml"))
    {
        pos_ = nb;
        return fail("An XML declaration is only allowed at the start of the document.");
    }
    while (p < n && is_space(data_[p]))
        ++p;
    const std::string_view rest(data_ + p, n - p);
    const size_t end = rest.find("?>");
    if (end == std::string_view::npos)
    {
        pos_ = size_;
        return fail("Unterminated processing instruction.");
    }
    pi_target_ = target;
    text_view_ = rest.substr(0, end);
    pos_ = p + end + 2;
    token_ = Token::ProcessingInstruction;
    return token_;
}

Token Reader::read_start_tag()
{
    if (stack_.size() >= max_depth_)
        return fail("Elements are nested too deeply.");

    size_t p = pos_ + 1;
    const size_t nb = p;
    while (p < size_ && is_name_char(data_[p]))
        ++p;
    if (p == nb || !is_name_start(data_[nb]))
    {
        pos_ = p;
        return fail("StartTag: invalid element name.");
    }
    const std::string_view qname(data_ + nb, p - nb);

    const size_t ns_base = ns_.size();
    attrs_.clear();
    attr_used_ = 0;
    bool empty = false;
    constexpr size_t                     kHashFrom = 32;
    std::unordered_set<std::string_view> seen;   // filled only past kHashFrom

    for (;;)
    {
        const size_t before = p;
        while (p < size_ && is_space(data_[p]))
            ++p;
        if (p >= size_)
        {
            pos_ = size_;
            return fail("Premature end of document.");
        }
        if (data_[p] == '>')
        {
            ++p;
            break;
        }
        if (data_[p] == '/')
        {
            if (p + 1 < size_ && data_[p + 1] == '>')
            {
                p += 2;
                empty = true;
                break;
            }
            pos_ = p;
            return fail("Expected '>' after '/'.");
        }
        if (p == before)
        {
            pos_ = p;
            return fail("Expected whitespace between attributes.");
        }
        if (!is_name_start(data_[p]))
        {
            pos_ = p;
            return fail("Invalid attribute name.");
        }

        const size_t an = p;
        while (p < size_ && is_name_char(data_[p]))
            ++p;
        const std::string_view aname(data_ + an, p - an);
        while (p < size_ && is_space(data_[p]))
            ++p;
        if (p >= size_ || data_[p] != '=')
        {
            pos_ = p;
            return fail("Expected '=' after the attribute name.");
        }
        ++p;
        while (p < size_ && is_space(data_[p]))
            ++p;
        if (p >= size_ || (data_[p] != '"' && data_[p] != '\''))
        {
            pos_ = p;
            return fail("Expected a quoted attribute value.");
        }
        const char quote = data_[p++];
        const void* close = memchr(data_ + p, quote, size_ - p);
        if (!close)
        {
            pos_ = size_;
            return fail("Premature end of document.");
        }
        const size_t vend = static_cast<size_t>(static_cast<const char*>(close) - data_);
        const std::string_view raw(data_ + p, vend - p);
        if (has_byte(raw, '<'))
        {
            pos_ = p + static_cast<size_t>(static_cast<const char*>(memchr(raw.data(), '<', raw.size())) - raw.data());
            return fail("'<' is not allowed in attribute values.");
        }

        if (attrs_.size() >= kMaxAttributes || ns_.size() >= kMaxNamespaces)
        {
            pos_ = an;
            return fail("Too many attributes or namespace declarations.");
        }

        const bool is_default_ns = aname == "xmlns";
        const bool is_prefixed_ns = starts_with(aname, "xmlns:");

        std::string_view value = raw;
        bool stored = false;
        bool needs = false;
        for (char ch : raw)
            if (ch == '&' || ch == '\t' || ch == '\n' || ch == '\r')
            {
                needs = true;
                break;
            }
        if (needs)
        {
            if (attr_used_ == attr_store_.size())
                attr_store_.emplace_back();
            std::string& slot = attr_store_[attr_used_++];
            stored = true;
            if (!decode(raw, true, slot))
            {
                pos_ = p;
                return fail(decode_error_);
            }
            value = slot;
        }

        if (is_default_ns)
            ns_.push_back(Ns{std::string(), std::string(value)});
        else if (is_prefixed_ns)
        {
            // `xmlns:` with no prefix is not a declaration of anything, but
            // books have it (a tool's typo for xmlns=), and it is not worth
            // a book that will not open: it is dropped.
            if (aname.size() > 6)
                ns_.push_back(Ns{std::string(aname.substr(6)), std::string(value)});
        }
        else
        {
            // A dozen are looked through; past kHashFrom they are hashed, or an
            // element with thousands of attributes cost millions of compares
            // (review 2026-11-21b A4). The names point into the input, which
            // stays put while the tag is read.
            bool again = false;
            if (attrs_.size() < kHashFrom)
            {
                for (const Attribute& a : attrs_)
                    again = again || a.qualified_name == aname;
            }
            else
            {
                if (seen.empty())
                    for (const Attribute& a : attrs_)
                        seen.insert(a.qualified_name);
                again = !seen.insert(aname).second;
            }
            if (again)
            {
                pos_ = an;
                return fail("Attribute redefined.");
            }
            Attribute a;
            a.qualified_name = aname;
            a.value = value;
            attrs_.push_back(a);
            stored = false;             // the slot is in use
        }
        if (stored)
            --attr_used_;               // a namespace declaration copied it out

        p = vend + 1;
    }

    // Now that every declaration on the element is known, names can be resolved.
    finish_element_names(qname);
    {
        const std::string_view u = lookup(prefix_, false);
        if (!prefix_.empty() && u.data() == nullptr)
        {
            pos_ = nb;
            return fail("Namespace prefix '" + std::string(prefix_) + "' not declared.");
        }
        uri_.assign(u.data() ? u.data() : "", u.size());
    }
    for (Attribute& a : attrs_)
    {
        const size_t colon = a.qualified_name.find(':');
        if (colon == std::string_view::npos || colon == 0 || colon + 1 >= a.qualified_name.size())
        {
            a.name = a.qualified_name;
            continue;
        }
        a.prefix = a.qualified_name.substr(0, colon);
        a.name = a.qualified_name.substr(colon + 1);
        const std::string_view u = lookup(a.prefix, true);
        if (u.data() == nullptr)
        {
            pos_ = nb;
            return fail("Namespace prefix '" + std::string(a.prefix) + "' not declared.");
        }
        a.namespace_uri = u;
    }

    stack_.push_back(Open{qname, ns_base});
    seen_root_ = true;
    pos_ = p;
    pending_end_ = empty;
    token_ = Token::StartElement;
    return token_;
}

Token Reader::read_end_tag()
{
    size_t p = pos_ + 2;
    const size_t nb = p;
    while (p < size_ && is_name_char(data_[p]))
        ++p;
    const std::string_view qname(data_ + nb, p - nb);
    while (p < size_ && is_space(data_[p]))
        ++p;
    if (p >= size_)
    {
        pos_ = size_;
        return fail("Premature end of document.");
    }
    if (data_[p] != '>')
    {
        pos_ = p;
        return fail("Expected '>' to close the end tag.");
    }
    if (stack_.empty() || stack_.back().qname != qname)
    {
        pos_ = nb;
        return fail("Opening and ending tag mismatch.");
    }
    pos_ = p + 1;
    return emit_end();
}

Token Reader::emit_end()
{
    const Open top = stack_.back();
    finish_element_names(top.qname);
    const std::string_view u = lookup(prefix_, false);
    uri_.assign(u.data() ? u.data() : "", u.size());
    ended_ = true;
    ended_ns_base_ = top.ns_base;
    stack_.pop_back();
    token_ = Token::EndElement;
    return token_;
}

void Reader::finish_element_names(std::string_view qname)
{
    qname_ = qname;
    const size_t colon = qname.find(':');
    if (colon == std::string_view::npos || colon == 0 || colon + 1 >= qname.size())
    {
        prefix_ = std::string_view();
        local_ = qname;
    }
    else
    {
        prefix_ = qname.substr(0, colon);
        local_ = qname.substr(colon + 1);
    }
}

// ---- entities and text ----------------------------------------------------

void Reader::read_dtd_entities(std::string_view dtd)
{
    const size_t n = dtd.size();

    // The index just past the '>' that closes a declaration, quoted text skipped.
    auto past_gt = [&](size_t p) {
        while (p < n)
        {
            const char ch = dtd[p];
            if (ch == '"' || ch == '\'')
            {
                const size_t q = dtd.find(ch, p + 1);
                if (q == std::string_view::npos)
                    return n;
                p = q + 1;
            }
            else if (ch == '>')
                return p + 1;
            else
                ++p;
        }
        return n;
    };

    size_t i = 0;
    while (i < n)
    {
        if (starts_with(dtd.substr(i), "<!--"))
        {
            const size_t q = dtd.find("-->", i + 4);
            if (q == std::string_view::npos)
                return;
            i = q + 3;
            continue;
        }
        if (!starts_with(dtd.substr(i), "<!ENTITY"))
        {
            ++i;
            continue;
        }
        size_t p = i + 8;
        while (p < n && is_space(dtd[p]))
            ++p;
        if (p < n && dtd[p] != '%')     // a parameter entity is not one that text can use
        {
            const size_t nb = p;
            while (p < n && is_name_char(dtd[p]))
                ++p;
            const std::string_view name = dtd.substr(nb, p - nb);
            while (p < n && is_space(dtd[p]))
                ++p;
            if (!name.empty() && p < n && (dtd[p] == '"' || dtd[p] == '\'') && entities_.size() < kMaxEntities)
            {
                const char q = dtd[p];
                const size_t end = dtd.find(q, p + 1);
                if (end != std::string_view::npos)
                {
                    // The first declaration is the one that counts.
                    if (entity_at_.emplace(std::string(name), entities_.size()).second)
                        entities_.push_back(Entity{std::string(name), std::string(dtd.substr(p + 1, end - p - 1))});
                }
            }
        }
        i = past_gt(p);
    }
}

Reader::Entity* Reader::find_entity(std::string_view name)
{
    if (entities_.empty())
        return nullptr;
    const auto it = entity_at_.find(std::string(name));
    return it == entity_at_.end() ? nullptr : &entities_[it->second];
}

// Whether an entity's text holds markup: a '<' of its own, or a reference to
// an entity that holds some. Worked out once; a loop of references is not
// markup (decode() refuses it as recursive).
bool Reader::has_markup(Entity& e, int depth)
{
    if (e.markup >= 0)
        return e.markup != 0;
    if (depth >= kMaxEntityDepth)
        return false;
    bool markup = e.value.find('<') != std::string::npos;
    for (size_t i = 0; !markup && (i = e.value.find('&', i)) != std::string::npos; ++i)
    {
        const size_t semi = e.value.find(';', i + 1);
        if (semi == std::string::npos)
            break;
        if (Entity* inner = find_entity(std::string_view(e.value).substr(i + 1, semi - i - 1)))
            if (inner != &e)
                markup = has_markup(*inner, depth + 1);
    }
    e.markup = markup ? 1 : 0;
    return markup;
}

// Reads `e`'s text in place of the reference that ends at `resume`.
Token Reader::enter_entity(Entity& e, size_t resume)
{
    frame_bytes_ += e.value.size() + 1;
    if (frames_.size() >= static_cast<size_t>(kMaxEntityDepth) || frame_bytes_ > kMaxExpansion)
        return fail("Entity expansion is too large or recursive.");
    if (frames_.empty())
        frame_ref_ = pos_;
    frames_.push_back(Frame{data_, size_, resume, stack_.size()});
    data_ = e.value.data();
    size_ = e.value.size();
    pos_  = 0;
    return read_next();
}

bool Reader::decode(std::string_view raw, bool attribute, std::string& out, int depth)
{
    if (depth == 0)
        out.clear();
    const size_t n = raw.size();
    size_t i = 0;
    while (i < n)
    {
        const char c = raw[i];
        if (c == '&')
        {
            const size_t semi = raw.find(';', i + 1);
            if (semi == std::string_view::npos || semi == i + 1 || semi - i > 1024)
            {
                decode_error_ = "Invalid entity reference: a '&' has to be written &amp;.";
                return false;
            }
            const std::string_view ref = raw.substr(i + 1, semi - i - 1);
            if (ref[0] == '#')
            {
                uint32_t cp = 0;
                bool ok = ref.size() > 1;
                if (ok && (ref[1] == 'x' || ref[1] == 'X'))
                {
                    ok = ref.size() > 2;
                    for (size_t k = 2; ok && k < ref.size(); ++k)
                    {
                        const char d = ref[k];
                        const int v = d >= '0' && d <= '9' ? d - '0' : d >= 'a' && d <= 'f' ? d - 'a' + 10 : d >= 'A' && d <= 'F' ? d - 'A' + 10 : -1;
                        if (v < 0 || cp > 0x10FFFF)
                            ok = false;
                        else
                            cp = cp * 16 + uint32_t(v);
                    }
                }
                else
                    for (size_t k = 1; ok && k < ref.size(); ++k)
                    {
                        const char d = ref[k];
                        if (d < '0' || d > '9' || cp > 0x10FFFF)
                            ok = false;
                        else
                            cp = cp * 10 + uint32_t(d - '0');
                    }
                if (!ok || cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000))
                {
                    decode_error_ = "Invalid character reference.";
                    return false;
                }
                append_utf8(out, cp);
            }
            else if (ref == "amp")
                out.push_back('&');
            else if (ref == "lt")
                out.push_back('<');
            else if (ref == "gt")
                out.push_back('>');
            else if (ref == "quot")
                out.push_back('"');
            else if (ref == "apos")
                out.push_back('\'');
            else
            {
                const Entity* found = find_entity(ref);
                if (!found)
                    out.append(raw.substr(i, semi - i + 1));    // not ours to judge: keep it as written
                else
                {
                    expanded_ += found->value.size();
                    if (depth >= kMaxEntityDepth || expanded_ > kMaxExpansion)
                    {
                        decode_error_ = "Entity expansion is too large or recursive.";
                        return false;
                    }
                    if (!decode(found->value, attribute, out, depth + 1))
                        return false;
                }
            }
            i = semi + 1;
        }
        else if (c == '\r')
        {
            out.push_back(attribute ? ' ' : '\n');
            ++i;
            if (i < n && raw[i] == '\n')
                ++i;
        }
        else if (attribute && (c == '\t' || c == '\n'))
        {
            out.push_back(' ');
            ++i;
        }
        else
        {
            size_t j = i + 1;
            while (j < n && raw[j] != '&' && raw[j] != '\r' && !(attribute && (raw[j] == '\t' || raw[j] == '\n')))
                ++j;
            out.append(raw.data() + i, j - i);
            i = j;
        }
    }
    return true;
}

// ---- lookups ---------------------------------------------------------------

std::string_view Reader::lookup(std::string_view prefix, bool for_attribute) const
{
    if (prefix == "xml")
        return kXmlNamespace;
    if (prefix.empty() && for_attribute)
        return std::string_view();
    for (size_t i = ns_.size(); i-- > 0;)
        if (ns_[i].prefix == prefix)
            return ns_[i].uri;
    return std::string_view();
}

std::string_view Reader::lookup_namespace(std::string_view prefix) const
{
    return lookup(prefix, false);
}

std::string_view Reader::attribute(std::string_view qualified_name) const
{
    for (const Attribute& a : attrs_)
        if (a.qualified_name == qualified_name)
            return a.value;
    return std::string_view();
}

bool Reader::has_attribute(std::string_view qualified_name) const
{
    for (const Attribute& a : attrs_)
        if (a.qualified_name == qualified_name)
            return true;
    return false;
}

std::string_view Reader::attribute(std::string_view namespace_uri, std::string_view name) const
{
    for (const Attribute& a : attrs_)
        if (a.name == name && a.namespace_uri == namespace_uri)
            return a.value;
    return std::string_view();
}

bool Reader::is_whitespace() const
{
    if (token_ != Token::Characters)
        return false;
    for (char c : text_view_)
        if (!is_space(c))
            return false;
    return true;
}

// ---- helpers over whole elements --------------------------------------------

std::string Reader::read_element_text(ElementText mode)
{
    std::string result;
    if (token_ != Token::StartElement)
    {
        fail("read_element_text() has to be called at a start element.");
        return result;
    }
    size_t depth = 0;
    for (;;)
    {
        switch (read_next())
        {
        case Token::Characters:
            result.append(text_view_);
            break;
        case Token::StartElement:
            if (mode == ElementText::ErrorOnUnexpectedElement)
            {
                fail("Unexpected child element in read_element_text().");
                return result;
            }
            if (mode == ElementText::SkipChildElements)
                skip_current_element();
            else
                ++depth;
            break;
        case Token::EndElement:
            if (depth == 0)
                return result;
            --depth;
            break;
        case Token::Invalid:
        case Token::EndDocument:
            return result;
        default:
            break;
        }
    }
}

void Reader::skip_current_element()
{
    size_t depth = 1;
    while (depth > 0)
    {
        const Token t = read_next();
        if (t == Token::StartElement)
            ++depth;
        else if (t == Token::EndElement)
            --depth;
        else if (at_end())
            return;
    }
}

} // namespace xml
} // namespace dil
