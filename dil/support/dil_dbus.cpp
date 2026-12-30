// dil::dbus -- see dil_dbus.h.

#include "dil/support/dil_dbus.h"

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

namespace dil {
namespace dbus {

namespace {

const char* const kDaemonName  = "org.freedesktop.DBus";
const char* const kDaemonPath  = "/org/freedesktop/DBus";
const char* const kPeerIface   = "org.freedesktop.DBus.Peer";
const char* const kErrDisconnected = "org.freedesktop.DBus.Error.Disconnected";
const char* const kErrTimeout      = "org.freedesktop.DBus.Error.Timeout";

// A reader may build at most this many Values from one message, so that an
// array of a few million one-byte structs cannot ask for gigabytes.
constexpr int kValueBudget = 1 << 20;

int64_t now_ms()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count();
}

bool is_basic(char c)
{
    return c && strchr("ybnqiuxtdsogh", c) != nullptr;
}

size_t alignment_of(char c)
{
    switch (c) {
    case 'y': case 'g': case 'v': return 1;
    case 'n': case 'q': return 2;
    case 'b': case 'i': case 'u': case 's': case 'o': case 'h': case 'a': return 4;
    case 'x': case 't': case 'd': case '(': case '{': return 8;
    }
    return 1;
}

// One complete type at the start of s, with the nesting of arrays and of
// structs each held to 32.
size_t ctl(const char* s, size_t n, int ad, int sd)
{
    if (n == 0)
        return 0;
    const char c = s[0];
    if (is_basic(c) || c == 'v')
        return 1;
    if (c == 'a') {
        if (ad + 1 > kMaxDepth || n < 2)
            return 0;
        if (s[1] == '{') {
            // a dict entry: only as an array's element, a basic key.
            if (sd + 1 > kMaxDepth || n < 4 || !is_basic(s[2]))
                return 0;
            const size_t v = ctl(s + 3, n - 3, ad + 1, sd + 1);
            if (v == 0 || 3 + v >= n || s[3 + v] != '}')
                return 0;
            return 3 + v + 1;
        }
        const size_t l = ctl(s + 1, n - 1, ad + 1, sd);
        return l ? l + 1 : 0;
    }
    if (c == '(') {
        if (sd + 1 > kMaxDepth)
            return 0;
        size_t pos = 1;
        int count = 0;
        while (pos < n && s[pos] != ')') {
            const size_t l = ctl(s + pos, n - pos, ad, sd + 1);
            if (l == 0)
                return 0;
            pos += l;
            ++count;
        }
        if (pos >= n || count == 0)
            return 0;
        return pos + 1;
    }
    return 0;
}

// An array's element: a complete type, or a dict entry.
bool valid_element(const std::string& e)
{
    if (e.empty())
        return false;
    const std::string a = "a" + e;
    return ctl(a.data(), a.size(), 0, 0) == a.size();
}

bool valid_path(const std::string& s)
{
    if (s.empty() || s[0] != '/')
        return false;
    if (s.size() == 1)
        return true;
    if (s.back() == '/')
        return false;
    for (size_t i = 0; i < s.size(); ++i) {
        const char c = s[i];
        if (c == '/') {
            if (i + 1 < s.size() && s[i + 1] == '/')
                return false;
        } else if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')) {
            return false;
        }
    }
    return true;
}

//-----------------------------------------------------------------------------
// Reader
//-----------------------------------------------------------------------------

struct Reader
{
    const uint8_t* p = nullptr;
    size_t         n = 0;      // the end of what may be read
    size_t         pos = 0;    // from the start of the message: alignment is relative to it
    bool           be = false;
    const int*     fds = nullptr;
    size_t         nfds = 0;
    int            budget = kValueBudget;

    size_t left() const { return pos <= n ? n - pos : 0; }

    bool align(size_t a)
    {
        const size_t pad = (a - (pos & (a - 1))) & (a - 1);
        if (pad > left())
            return false;
        for (size_t i = 0; i < pad; ++i)
            if (p[pos + i] != 0)
                return false;
        pos += pad;
        return true;
    }
    bool u8(uint8_t& v)
    {
        if (left() < 1)
            return false;
        v = p[pos++];
        return true;
    }
    bool u16(uint16_t& v)
    {
        if (!align(2) || left() < 2)
            return false;
        v = be ? uint16_t((p[pos] << 8) | p[pos + 1]) : uint16_t(p[pos] | (p[pos + 1] << 8));
        pos += 2;
        return true;
    }
    bool u32(uint32_t& v)
    {
        if (!align(4) || left() < 4)
            return false;
        uint32_t x = 0;
        for (int i = 0; i < 4; ++i)
            x |= uint32_t(p[pos + size_t(be ? 3 - i : i)]) << (8 * i);
        v = x;
        pos += 4;
        return true;
    }
    bool u64(uint64_t& v)
    {
        if (!align(8) || left() < 8)
            return false;
        uint64_t x = 0;
        for (int i = 0; i < 8; ++i)
            x |= uint64_t(p[pos + size_t(be ? 7 - i : i)]) << (8 * i);
        v = x;
        pos += 8;
        return true;
    }
    // Length-prefixed text with its NUL, no NUL inside.
    bool text(size_t len, std::string& out)
    {
        if (left() < 1 || len > left() - 1)
            return false;
        if (p[pos + len] != 0)
            return false;
        if (len && memchr(p + pos, 0, len))
            return false;
        out.assign(reinterpret_cast<const char*>(p + pos), len);
        pos += len + 1;
        return true;
    }
    bool signature(std::string& out)
    {
        uint8_t len;
        if (!u8(len) || !text(len, out))
            return false;
        return valid_signature(out);
    }
};

bool read_value(Reader& r, const char* sig, size_t len, Value& out, int depth)
{
    if (depth > kMaxDepth || len == 0 || --r.budget < 0)
        return false;
    const char c = sig[0];
    out = Value();
    out.type = c;
    switch (c) {
    case 'y': {
        uint8_t v;
        if (!r.u8(v)) return false;
        out.u = v;
        return true;
    }
    case 'b': {
        uint32_t v;
        if (!r.u32(v) || v > 1) return false;
        out.u = v;
        return true;
    }
    case 'n': {
        uint16_t v;
        if (!r.u16(v)) return false;
        out.i = int16_t(v);
        return true;
    }
    case 'q': {
        uint16_t v;
        if (!r.u16(v)) return false;
        out.u = v;
        return true;
    }
    case 'i': {
        uint32_t v;
        if (!r.u32(v)) return false;
        out.i = int32_t(v);
        return true;
    }
    case 'u': {
        uint32_t v;
        if (!r.u32(v)) return false;
        out.u = v;
        return true;
    }
    case 'x': {
        uint64_t v;
        if (!r.u64(v)) return false;
        out.i = int64_t(v);
        return true;
    }
    case 't': {
        uint64_t v;
        if (!r.u64(v)) return false;
        out.u = v;
        return true;
    }
    case 'd': {
        uint64_t v;
        if (!r.u64(v)) return false;
        memcpy(&out.d, &v, 8);
        return true;
    }
    case 'h': {
        uint32_t idx;
        if (!r.u32(idx) || idx >= r.nfds) return false;
        out.i = r.fds[idx];
        return true;
    }
    case 's':
    case 'o': {
        uint32_t l;
        if (!r.u32(l) || !r.text(l, out.s)) return false;
        return c == 's' || valid_path(out.s);
    }
    case 'g':
        return r.signature(out.s);
    case 'v': {
        std::string inner;
        if (!r.signature(inner) || complete_type_length(inner.data(), inner.size()) != inner.size() || inner.empty())
            return false;
        out.items.emplace_back();
        return read_value(r, inner.data(), inner.size(), out.items[0], depth + 1);
    }
    case 'a': {
        uint32_t alen;
        if (!r.u32(alen) || alen > kMaxArray)
            return false;
        out.elem.assign(sig + 1, len - 1);
        if (!r.align(alignment_of(sig[1])))
            return false;
        if (alen > r.left())
            return false;
        const size_t end = r.pos + alen;
        if (sig[1] == 'y') {
            out.s.assign(reinterpret_cast<const char*>(r.p + r.pos), alen);
            r.pos = end;
            return true;
        }
        const size_t saved = r.n;
        r.n = end;
        while (r.pos < end) {
            out.items.emplace_back();
            if (!read_value(r, sig + 1, len - 1, out.items.back(), depth + 1)) {
                r.n = saved;
                return false;
            }
        }
        r.n = saved;
        return r.pos == end;
    }
    case '(': {
        if (!r.align(8))
            return false;
        size_t pos = 1;
        while (pos < len - 1) {
            const size_t l = ctl(sig + pos, len - 1 - pos, 0, 0);
            if (l == 0)
                return false;
            out.items.emplace_back();
            if (!read_value(r, sig + pos, l, out.items.back(), depth + 1))
                return false;
            pos += l;
        }
        return true;
    }
    case '{': {
        if (!r.align(8) || len < 4)
            return false;
        const size_t vl = ctl(sig + 2, len - 3, 0, 0);
        if (vl == 0 || 2 + vl + 1 != len)
            return false;
        out.items.resize(2);
        return read_value(r, sig + 1, 1, out.items[0], depth + 1) &&
               read_value(r, sig + 2, vl, out.items[1], depth + 1);
    }
    }
    return false;
}

//-----------------------------------------------------------------------------
// Writer
//-----------------------------------------------------------------------------

struct Writer
{
    std::vector<uint8_t> b;
    std::vector<int>     fds;
    bool                 ok = true;

    void align(size_t a)
    {
        while (b.size() & (a - 1))
            b.push_back(0);
    }
    void u8(uint8_t v) { b.push_back(v); }
    void u16(uint16_t v)
    {
        align(2);
        b.push_back(uint8_t(v));
        b.push_back(uint8_t(v >> 8));
    }
    void u32(uint32_t v)
    {
        align(4);
        for (int i = 0; i < 4; ++i)
            b.push_back(uint8_t(v >> (8 * i)));
    }
    void u64(uint64_t v)
    {
        align(8);
        for (int i = 0; i < 8; ++i)
            b.push_back(uint8_t(v >> (8 * i)));
    }
    void patch32(size_t at, uint32_t v)
    {
        for (int i = 0; i < 4; ++i)
            b[at + size_t(i)] = uint8_t(v >> (8 * i));
    }
    void text(const std::string& s)
    {
        b.insert(b.end(), s.begin(), s.end());
        b.push_back(0);
    }
};

bool write_value(Writer& w, const Value& v, int depth)
{
    if (depth > kMaxDepth || w.b.size() > kMaxMessage)
        return false;
    switch (v.type) {
    case 'y': w.u8(uint8_t(v.u)); return true;
    case 'b': w.u32(v.u ? 1 : 0); return true;
    case 'n': w.u16(uint16_t(int16_t(v.i))); return true;
    case 'q': w.u16(uint16_t(v.u)); return true;
    case 'i': w.u32(uint32_t(int32_t(v.i))); return true;
    case 'u': w.u32(uint32_t(v.u)); return true;
    case 'x': w.u64(uint64_t(v.i)); return true;
    case 't': w.u64(v.u); return true;
    case 'd': {
        uint64_t bits;
        memcpy(&bits, &v.d, 8);
        w.u64(bits);
        return true;
    }
    case 'h':
        w.u32(uint32_t(w.fds.size()));
        w.fds.push_back(int(v.i));
        return true;
    case 's':
    case 'o':
        if (v.s.find('\0') != std::string::npos || v.s.size() > 0xffffffffu)
            return false;
        if (v.type == 'o' && !valid_path(v.s))
            return false;
        w.u32(uint32_t(v.s.size()));
        w.text(v.s);
        return true;
    case 'g':
        if (v.s.size() > 255 || !valid_signature(v.s))
            return false;
        w.u8(uint8_t(v.s.size()));
        w.text(v.s);
        return true;
    case 'v': {
        if (v.items.size() != 1)
            return false;
        const std::string inner = v.items[0].signature();
        // A signature's length is one byte: a variant holding a type spelled
        // past 255 characters wrote its length mod 256 and a message the bus
        // refuses (dilc review 2026-11-04h).
        if (inner.empty() || inner.size() > 255 || complete_type_length(inner.data(), inner.size()) != inner.size())
            return false;
        w.u8(uint8_t(inner.size()));
        w.text(inner);
        return write_value(w, v.items[0], depth + 1);
    }
    case 'a': {
        if (!valid_element(v.elem))
            return false;
        w.u32(0);
        const size_t len_at = w.b.size() - 4;
        w.align(alignment_of(v.elem[0]));
        const size_t start = w.b.size();
        if (v.elem == "y" && v.items.empty()) {
            w.b.insert(w.b.end(), v.s.begin(), v.s.end());
        } else {
            if (!v.s.empty())
                return false;
            for (size_t i = 0; i < v.items.size(); ++i) {
                const Value& e = v.items[i];
                if (e.signature() != v.elem || !write_value(w, e, depth + 1))
                    return false;
            }
        }
        const size_t len = w.b.size() - start;
        if (len > kMaxArray)
            return false;
        w.patch32(len_at, uint32_t(len));
        return true;
    }
    case '(': {
        if (v.items.empty())
            return false;
        w.align(8);
        for (size_t i = 0; i < v.items.size(); ++i)
            if (!write_value(w, v.items[i], depth + 1))
                return false;
        return true;
    }
    case '{':
        if (v.items.size() != 2 || !is_basic(v.items[0].type))
            return false;
        w.align(8);
        return write_value(w, v.items[0], depth + 1) && write_value(w, v.items[1], depth + 1);
    }
    return false;
}

std::string bytes_of(const Value& v)
{
    if (!v.items.empty()) {
        std::string s;
        for (size_t i = 0; i < v.items.size(); ++i)
            s.push_back(char(v.items[i].u));
        return s;
    }
    return v.s;
}

enum Field : uint8_t
{
    FPath = 1, FInterface, FMember, FErrorName, FReplySerial, FDestination, FSender, FSignature, FUnixFds
};

} // namespace

//-----------------------------------------------------------------------------
// Signatures
//-----------------------------------------------------------------------------

size_t complete_type_length(const char* s, size_t n)
{
    return ctl(s, n, 0, 0);
}

bool valid_signature(const std::string& sig)
{
    if (sig.size() > 255)
        return false;
    size_t pos = 0;
    while (pos < sig.size()) {
        const size_t l = ctl(sig.data() + pos, sig.size() - pos, 0, 0);
        if (l == 0)
            return false;
        pos += l;
    }
    return true;
}

//-----------------------------------------------------------------------------
// Value
//-----------------------------------------------------------------------------

Value Value::Byte(uint8_t v) { Value x; x.type = 'y'; x.u = v; return x; }
Value Value::Bool(bool v) { Value x; x.type = 'b'; x.u = v ? 1 : 0; return x; }
Value Value::Int16(int16_t v) { Value x; x.type = 'n'; x.i = v; return x; }
Value Value::Uint16(uint16_t v) { Value x; x.type = 'q'; x.u = v; return x; }
Value Value::Int32(int32_t v) { Value x; x.type = 'i'; x.i = v; return x; }
Value Value::Uint32(uint32_t v) { Value x; x.type = 'u'; x.u = v; return x; }
Value Value::Int64(int64_t v) { Value x; x.type = 'x'; x.i = v; return x; }
Value Value::Uint64(uint64_t v) { Value x; x.type = 't'; x.u = v; return x; }
Value Value::Double(double v) { Value x; x.type = 'd'; x.d = v; return x; }
Value Value::String(const std::string& v) { Value x; x.type = 's'; x.s = v; return x; }
Value Value::Path(const std::string& v) { Value x; x.type = 'o'; x.s = v; return x; }
Value Value::Signature(const std::string& v) { Value x; x.type = 'g'; x.s = v; return x; }
Value Value::Fd(int fd) { Value x; x.type = 'h'; x.i = fd; return x; }
Value Value::Variant(const Value& inner) { Value x; x.type = 'v'; x.items.push_back(inner); return x; }
Value Value::Array(const std::string& element_sig, std::vector<Value> elems)
{
    Value x;
    x.type = 'a';
    x.elem = element_sig;
    x.items = std::move(elems);
    return x;
}
Value Value::Bytes(const std::string& v)
{
    Value x;
    x.type = 'a';
    x.elem = "y";
    x.s = v;
    return x;
}
Value Value::Struct(std::vector<Value> members) { Value x; x.type = '('; x.items = std::move(members); return x; }
Value Value::DictEntry(const Value& key, const Value& value)
{
    Value x;
    x.type = '{';
    x.items.push_back(key);
    x.items.push_back(value);
    return x;
}
Value Value::StringArray(const std::vector<std::string>& v)
{
    Value x = Array("s");
    for (size_t i = 0; i < v.size(); ++i)
        x.items.push_back(String(v[i]));
    return x;
}
Value Value::Dict() { return Array("{sv}"); }

std::string Value::signature() const
{
    switch (type) {
    case 'y': case 'b': case 'n': case 'q': case 'i': case 'u': case 'x': case 't':
    case 'd': case 's': case 'o': case 'g': case 'h':
        return std::string(1, type);
    case 'v':
        return items.size() == 1 ? "v" : std::string();
    case 'a': {
        if (!valid_element(elem))
            return std::string();
        for (size_t i = 0; i < items.size(); ++i)
            if (items[i].signature() != elem)
                return std::string();
        return "a" + elem;
    }
    case '(': {
        if (items.empty())
            return std::string();
        std::string s = "(";
        for (size_t i = 0; i < items.size(); ++i) {
            const std::string m = items[i].signature();
            if (m.empty())
                return std::string();
            s += m;
        }
        return s + ")";
    }
    case '{': {
        if (items.size() != 2 || !is_basic(items[0].type))
            return std::string();
        const std::string v = items[1].signature();
        if (v.empty())
            return std::string();
        return "{" + items[0].signature() + v + "}";
    }
    }
    return std::string();
}

void Value::dict_set(const std::string& key, const Value& v)
{
    if (type != 'a' || elem.size() < 3 || elem[0] != '{' || elem[1] != 's')
        return;
    const Value entry = DictEntry(String(key), Variant(v));
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i].items.size() == 2 && items[i].items[0].s == key) {
            items[i] = entry;
            return;
        }
    }
    items.push_back(entry);
}

const Value* Value::dict_find(const std::string& key) const
{
    if (type != 'a')
        return nullptr;
    for (size_t i = 0; i < items.size(); ++i) {
        const Value& e = items[i];
        if (e.type == '{' && e.items.size() == 2 && e.items[0].type == 's' && e.items[0].s == key)
            return &e.items[1].unwrap();
    }
    return nullptr;
}

const Value& Value::unwrap() const
{
    const Value* v = this;
    while (v->type == 'v' && v->items.size() == 1)
        v = &v->items[0];
    return *v;
}

std::string Value::str(const std::string& def) const
{
    const Value& v = unwrap();
    return (v.type == 's' || v.type == 'o' || v.type == 'g') ? v.s : def;
}

uint64_t Value::uint(uint64_t def) const
{
    const Value& v = unwrap();
    switch (v.type) {
    case 'y': case 'q': case 'u': case 't': case 'b': return v.u;
    case 'n': case 'i': case 'x': return v.i >= 0 ? uint64_t(v.i) : def;
    }
    return def;
}

int64_t Value::sint(int64_t def) const
{
    const Value& v = unwrap();
    switch (v.type) {
    case 'y': case 'q': case 'u': case 't': case 'b': return v.u <= uint64_t(INT64_MAX) ? int64_t(v.u) : def;
    case 'n': case 'i': case 'x': return v.i;
    }
    return def;
}

bool Value::boolean(bool def) const
{
    const Value& v = unwrap();
    return v.type == 'b' ? v.u != 0 : def;
}

double Value::real(double def) const
{
    const Value& v = unwrap();
    return v.type == 'd' ? v.d : def;
}

bool Value::operator==(const Value& o) const
{
    if (type != o.type)
        return false;
    switch (type) {
    case 'd': return memcmp(&d, &o.d, sizeof d) == 0;
    case 'a':
        if (elem != o.elem)
            return false;
        if (elem == "y")
            return bytes_of(*this) == bytes_of(o);
        break;
    default: break;
    }
    if (u != o.u || i != o.i || s != o.s || items.size() != o.items.size())
        return false;
    for (size_t k = 0; k < items.size(); ++k)
        if (!(items[k] == o.items[k]))
            return false;
    return true;
}

//-----------------------------------------------------------------------------
// Message
//-----------------------------------------------------------------------------

Message Message::method_call(const std::string& dest, const std::string& path,
                             const std::string& iface, const std::string& member,
                             std::vector<Value> args)
{
    Message m;
    m.type = MessageType::MethodCall;
    m.destination = dest;
    m.path = path;
    m.interface = iface;
    m.member = member;
    m.body = std::move(args);
    return m;
}

Message Message::signal_msg(const std::string& path, const std::string& iface,
                            const std::string& member, std::vector<Value> args)
{
    Message m;
    m.type = MessageType::Signal;
    m.path = path;
    m.interface = iface;
    m.member = member;
    m.body = std::move(args);
    return m;
}

Message Message::reply_to(const Message& call, std::vector<Value> args)
{
    Message m;
    m.type = MessageType::MethodReturn;
    m.reply_serial = call.serial;
    m.destination = call.sender;
    m.body = std::move(args);
    return m;
}

Message Message::error_to(const Message& call, const std::string& name, const std::string& text)
{
    Message m;
    m.type = MessageType::Error;
    m.reply_serial = call.serial;
    m.destination = call.sender;
    m.error_name = name;
    m.body.push_back(Value::String(text));
    return m;
}

std::string Message::error_text() const
{
    return (!body.empty() && body[0].type == 's') ? body[0].s : std::string();
}

void Message::close_fds()
{
    for (size_t i = 0; i < fds.size(); ++i)
        if (fds[i] >= 0)
            ::close(fds[i]);
    fds.clear();
}

//-----------------------------------------------------------------------------
// encode / decode
//-----------------------------------------------------------------------------

bool encode(const Message& m, std::vector<uint8_t>& out, std::vector<int>& fds)
{
    if (m.type == MessageType::Invalid)
        return false;
    // The body first: it starts on an 8-byte boundary, so its alignment is its own.
    Writer body;
    std::string sig;
    for (size_t i = 0; i < m.body.size(); ++i) {
        const std::string s = m.body[i].signature();
        if (s.empty() || !write_value(body, m.body[i], 1))
            return false;
        sig += s;
    }
    if (sig.size() > 255 || body.b.size() > kMaxMessage)
        return false;

    switch (m.type) {
    case MessageType::MethodCall:
        if (m.path.empty() || m.member.empty()) return false;
        break;
    case MessageType::Signal:
        if (m.path.empty() || m.interface.empty() || m.member.empty()) return false;
        break;
    case MessageType::Error:
        if (m.error_name.empty() || m.reply_serial == 0) return false;
        break;
    case MessageType::MethodReturn:
        if (m.reply_serial == 0) return false;
        break;
    default: return false;
    }

    Writer w;
    w.u8('l');
    w.u8(uint8_t(m.type));
    w.u8(m.flags);
    w.u8(1);
    w.u32(uint32_t(body.b.size()));
    w.u32(m.serial);
    w.u32(0);
    const size_t fields_at = w.b.size() - 4;
    const size_t fields_start = w.b.size();

    auto field_str = [&](uint8_t code, char type, const std::string& s) {
        w.align(8);
        w.u8(code);
        w.u8(1);
        w.u8(uint8_t(type));
        w.u8(0);
        if (type == 'g') {
            w.u8(uint8_t(s.size()));
            w.text(s);
        } else {
            w.u32(uint32_t(s.size()));
            w.text(s);
        }
    };
    auto field_u32 = [&](uint8_t code, uint32_t v) {
        w.align(8);
        w.u8(code);
        w.u8(1);
        w.u8('u');
        w.u8(0);
        w.u32(v);
    };
    if (!m.path.empty()) {
        if (!valid_path(m.path)) return false;
        field_str(FPath, 'o', m.path);
    }
    if (!m.interface.empty()) field_str(FInterface, 's', m.interface);
    if (!m.member.empty()) field_str(FMember, 's', m.member);
    if (!m.error_name.empty()) field_str(FErrorName, 's', m.error_name);
    if (m.reply_serial) field_u32(FReplySerial, m.reply_serial);
    if (!m.destination.empty()) field_str(FDestination, 's', m.destination);
    if (!m.sender.empty()) field_str(FSender, 's', m.sender);
    if (!sig.empty()) field_str(FSignature, 'g', sig);
    if (!body.fds.empty()) field_u32(FUnixFds, uint32_t(body.fds.size()));

    w.patch32(fields_at, uint32_t(w.b.size() - fields_start));
    w.align(8);
    if (w.b.size() + body.b.size() > kMaxMessage)
        return false;
    w.b.insert(w.b.end(), body.b.begin(), body.b.end());
    out.insert(out.end(), w.b.begin(), w.b.end());
    fds.insert(fds.end(), body.fds.begin(), body.fds.end());
    return true;
}

int decode(const uint8_t* data, size_t n, const int* fds, size_t nfds, Message& out,
           size_t& consumed, size_t& fds_used)
{
    consumed = 0;
    fds_used = 0;
    if (n >= 1 && data[0] != 'l' && data[0] != 'B')
        return -1;
    if (n >= 4 && data[3] != 1)
        return -1;
    if (n < 16)
        return 0;

    Reader r;
    r.p = data;
    r.n = 16;
    r.be = data[0] == 'B';
    const uint8_t type = data[1];
    const uint8_t flags = data[2];
    r.pos = 4;
    uint32_t body_len = 0, serial = 0, flen = 0;
    if (!r.u32(body_len) || !r.u32(serial) || !r.u32(flen))
        return -1;
    if (serial == 0 || flen > kMaxArray || body_len > kMaxMessage)
        return -1;
    const size_t fields_end = 16 + size_t(flen);
    const size_t header_end = (fields_end + 7) & ~size_t(7);
    const size_t total = header_end + size_t(body_len);
    if (total > kMaxMessage)
        return -1;
    if (n < total)
        return 0;

    Message m;
    m.type = type >= 1 && type <= 4 ? MessageType(type) : MessageType::Invalid;
    m.flags = flags;
    m.serial = serial;

    r.n = fields_end;
    r.fds = fds;
    r.nfds = nfds;
    bool has_path = false, has_iface = false, has_member = false, has_err = false, has_reply = false;
    uint32_t nfd_field = 0;
    r.pos = 16;
    while (r.pos < fields_end) {
        uint8_t code;
        std::string vsig;
        if (!r.align(8) || !r.u8(code) || !r.signature(vsig))
            return -1;
        if (vsig.empty() || complete_type_length(vsig.data(), vsig.size()) != vsig.size())
            return -1;
        Value v;
        // A 'h' in a header field is nonsense; give it no fds to point at.
        const size_t keep = r.nfds;
        r.nfds = 0;
        const bool ok = read_value(r, vsig.data(), vsig.size(), v, 2);
        r.nfds = keep;
        if (!ok)
            return -1;
        switch (code) {
        case FPath:        if (v.type != 'o') return -1; m.path = v.s; has_path = true; break;
        case FInterface:   if (v.type != 's') return -1; m.interface = v.s; has_iface = true; break;
        case FMember:      if (v.type != 's' || v.s.empty() || v.s.size() > 255) return -1; m.member = v.s; has_member = true; break;
        case FErrorName:   if (v.type != 's') return -1; m.error_name = v.s; has_err = true; break;
        case FReplySerial: if (v.type != 'u') return -1; m.reply_serial = uint32_t(v.u); has_reply = true; break;
        case FDestination: if (v.type != 's') return -1; m.destination = v.s; break;
        case FSender:      if (v.type != 's') return -1; m.sender = v.s; break;
        case FSignature:   if (v.type != 'g') return -1; m.signature = v.s; break;
        case FUnixFds:     if (v.type != 'u' || v.u > kMaxFds) return -1; nfd_field = uint32_t(v.u); break;
        default: break;   // unknown fields are ignored
        }
    }
    if (r.pos != fields_end)
        return -1;
    r.n = header_end;
    if (!r.align(8) || r.pos != header_end)
        return -1;

    if (m.type == MessageType::Invalid) {
        // An unknown type is skipped, as the spec says -- its descriptors
        // with it: left at the front of the queue they were read as the next
        // message's (dilc review 2026-11-04h). The caller closes them.
        if (nfd_field > nfds)
            return -1;
        consumed = total;
        out = Message();
        for (uint32_t i = 0; i < nfd_field; ++i)
            out.fds.push_back(fds[i]);
        fds_used = nfd_field;
        return 1;
    }
    switch (m.type) {
    case MessageType::MethodCall:   if (!has_path || !has_member) return -1; break;
    case MessageType::Signal:       if (!has_path || !has_iface || !has_member) return -1; break;
    case MessageType::Error:        if (!has_err || !has_reply) return -1; break;
    case MessageType::MethodReturn: if (!has_reply) return -1; break;
    default: break;
    }
    if (nfd_field > nfds)
        return -1;

    r.n = total;
    r.nfds = nfd_field;
    if (body_len > 0 && m.signature.empty())
        return -1;
    size_t pos = 0;
    while (pos < m.signature.size()) {
        const size_t l = complete_type_length(m.signature.data() + pos, m.signature.size() - pos);
        if (l == 0)
            return -1;
        m.body.emplace_back();
        if (!read_value(r, m.signature.data() + pos, l, m.body.back(), 1))
            return -1;
        pos += l;
    }
    if (r.pos != total)
        return -1;

    for (uint32_t i = 0; i < nfd_field; ++i)
        m.fds.push_back(fds[i]);
    consumed = total;
    fds_used = nfd_field;
    out = std::move(m);
    return 1;
}

//-----------------------------------------------------------------------------
// Connection: the socket
//-----------------------------------------------------------------------------

namespace {

std::string unescape_addr(const std::string& s)
{
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size()) {
            auto hex = [](char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; };
            const int a = hex(s[i + 1]), b = hex(s[i + 2]);
            if (a >= 0 && b >= 0) {
                o.push_back(char(a * 16 + b));
                i += 2;
                continue;
            }
        }
        o.push_back(s[i]);
    }
    return o;
}

int connect_unix(const std::string& path, bool abstract_ns, std::string& err)
{
    sockaddr_un sa;
    memset(&sa, 0, sizeof sa);
    sa.sun_family = AF_UNIX;
    const size_t off = abstract_ns ? 1 : 0;
    if (path.size() + off + 1 > sizeof sa.sun_path) {
        err = "bus address too long";
        return -1;
    }
    memcpy(sa.sun_path + off, path.data(), path.size());
    const socklen_t len = socklen_t(offsetof(sockaddr_un, sun_path) + off + path.size() + (abstract_ns ? 0 : 1));
    const int fd = ::socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0) {
        err = std::string("socket: ") + strerror(errno);
        return -1;
    }
    if (::connect(fd, reinterpret_cast<sockaddr*>(&sa), len) < 0) {
        err = std::string("connect ") + path + ": " + strerror(errno);
        ::close(fd);
        return -1;
    }
    return fd;
}

bool write_blocking(int fd, const char* p, size_t n)
{
    while (n) {
        const ssize_t k = ::send(fd, p, n, MSG_NOSIGNAL);
        if (k < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        p += k;
        n -= size_t(k);
    }
    return true;
}

// One CRLF-terminated line of the handshake, a byte at a time so nothing past
// it (the first messages) is consumed.
bool read_line(int fd, std::string& line)
{
    line.clear();
    for (;;) {
        pollfd p = { fd, POLLIN, 0 };
        const int pr = ::poll(&p, 1, 10000);
        if (pr < 0 && errno == EINTR) continue;
        if (pr <= 0) return false;
        char c;
        const ssize_t k = ::recv(fd, &c, 1, 0);
        if (k < 0 && errno == EINTR) continue;
        if (k <= 0) return false;
        line.push_back(c);
        if (line.size() >= 2 && line[line.size() - 2] == '\r' && c == '\n') {
            line.resize(line.size() - 2);
            return true;
        }
        if (line.size() > 4096) return false;
    }
}

} // namespace

Connection::~Connection()
{
    close();
}

void Connection::close()
{
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    for (size_t i = 0; i < infds_.size(); ++i)
        ::close(infds_[i]);
    infds_.clear();
    inbuf_.clear();
    for (size_t i = 0; i < queue_.size(); ++i)
        queue_[i].close_fds();
    queue_.clear();
    pending_.clear();
    matches_.clear();
    objects_.clear();
    tree_prefix_.clear();
    tree_ = MethodHandler();
    unique_name_.clear();
    fds_ok_ = false;
}

bool Connection::attach(int fd)
{
    close();
    if (fd < 0)
        return false;
    const int fl = ::fcntl(fd, F_GETFL);
    ::fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    fd_ = fd;
    fds_ok_ = true;
    return true;
}

bool Connection::connect_session(std::string& err)
{
    const char* a = getenv("DBUS_SESSION_BUS_ADDRESS");
    if (a && *a)
        return connect_address(a, err);
    return connect_address("unix:path=/run/user/" + std::to_string(unsigned(::getuid())) + "/bus", err);
}

bool Connection::connect_system(std::string& err)
{
    const char* a = getenv("DBUS_SYSTEM_BUS_ADDRESS");
    if (a && *a)
        return connect_address(a, err);
    return connect_address("unix:path=/var/run/dbus/system_bus_socket", err);
}

bool Connection::connect_address(const std::string& address, std::string& err)
{
    close();
    err.clear();
    size_t at = 0;
    while (at <= address.size()) {
        size_t semi = address.find(';', at);
        if (semi == std::string::npos)
            semi = address.size();
        const std::string one = address.substr(at, semi - at);
        at = semi + 1;
        if (one.empty())
            continue;
        const size_t colon = one.find(':');
        if (colon == std::string::npos || one.compare(0, colon, "unix") != 0) {
            err = "unsupported bus address: " + one;
            continue;
        }
        std::string path;
        bool abstract_ns = false;
        size_t k = colon + 1;
        while (k <= one.size()) {
            size_t comma = one.find(',', k);
            if (comma == std::string::npos)
                comma = one.size();
            const std::string kv = one.substr(k, comma - k);
            k = comma + 1;
            const size_t eq = kv.find('=');
            if (eq == std::string::npos)
                continue;
            const std::string key = kv.substr(0, eq), val = unescape_addr(kv.substr(eq + 1));
            if (key == "path") { path = val; abstract_ns = false; }
            else if (key == "abstract") { path = val; abstract_ns = true; }
        }
        if (path.empty()) {
            err = "bus address has no path: " + one;
            continue;
        }
        const int fd = connect_unix(path, abstract_ns, err);
        if (fd < 0)
            continue;
        if (handshake(fd, one, err))
            return true;
        close();
    }
    if (err.empty())
        err = "no bus address";
    return false;
}

bool Connection::handshake(int fd, const std::string&, std::string& err)
{
    std::string uid = std::to_string(unsigned(::getuid()));
    std::string hex;
    for (size_t i = 0; i < uid.size(); ++i) {
        char b[3];
        snprintf(b, sizeof b, "%02x", unsigned(uint8_t(uid[i])));
        hex += b;
    }
    const std::string first = std::string(1, '\0') + "AUTH EXTERNAL " + hex + "\r\n";
    std::string line;
    if (!write_blocking(fd, first.data(), first.size()) || !read_line(fd, line)) {
        err = "bus handshake failed";
        ::close(fd);
        return false;
    }
    if (line.compare(0, 3, "OK ") != 0 && line != "OK") {
        err = "bus refused authentication: " + line;
        ::close(fd);
        return false;
    }
    bool fds = false;
    const char* neg = "NEGOTIATE_UNIX_FD\r\n";
    if (write_blocking(fd, neg, strlen(neg)) && read_line(fd, line))
        fds = line.compare(0, 14, "AGREE_UNIX_FD") == 0;
    else {
        err = "bus handshake failed";
        ::close(fd);
        return false;
    }
    const char* begin = "BEGIN\r\n";
    if (!write_blocking(fd, begin, strlen(begin))) {
        err = "bus handshake failed";
        ::close(fd);
        return false;
    }
    if (!attach(fd)) {
        err = "bus handshake failed";
        return false;
    }
    fds_ok_ = fds;

    Message reply;
    if (!call(Message::method_call(kDaemonName, kDaemonPath, kDaemonName, "Hello"), reply, err, 10000))
        return false;
    if (reply.is_error() || reply.body.empty() || reply.body[0].type != 's') {
        err = "Hello failed: " + reply.error_text();
        return false;
    }
    unique_name_ = reply.body[0].s;
    return true;
}

void Connection::drop(const char*)
{
    if (fd_ >= 0)
        ::close(fd_);
    fd_ = -1;
    for (size_t i = 0; i < infds_.size(); ++i)
        ::close(infds_[i]);
    infds_.clear();
    inbuf_.clear();
    fail_all(kErrDisconnected, "The connection was closed");
}

void Connection::fail_all(const char* name, const char* text)
{
    std::map<uint32_t, Pending> all;
    all.swap(pending_);
    std::vector<std::pair<ReplyHandler, Message>> calls;
    for (std::map<uint32_t, Pending>::iterator it = all.begin(); it != all.end(); ++it) {
        Message e;
        e.type = MessageType::Error;
        e.reply_serial = it->first;
        e.error_name = name;
        e.body.push_back(Value::String(text));
        if (it->second.blocking) {
            it->second.got = true;
            it->second.reply = e;
            pending_[it->first] = std::move(it->second);
        } else if (it->second.done) {
            calls.emplace_back(it->second.done, e);
        }
    }
    for (size_t i = 0; i < calls.size(); ++i)
        calls[i].first(calls[i].second);
}

int Connection::fill(int timeout_ms)
{
    if (fd_ < 0)
        return -1;
    if (timeout_ms > 0) {
        pollfd p = { fd_, POLLIN, 0 };
        const int pr = ::poll(&p, 1, timeout_ms);
        if (pr < 0 && errno != EINTR) { drop("poll"); return -1; }
        if (pr <= 0) return 0;
    }
    uint8_t buf[65536];
    alignas(cmsghdr) char ctl[CMSG_SPACE(sizeof(int) * kMaxFds)];
    iovec iov = { buf, sizeof buf };
    msghdr mh;
    memset(&mh, 0, sizeof mh);
    mh.msg_iov = &iov;
    mh.msg_iovlen = 1;
    mh.msg_control = ctl;
    mh.msg_controllen = sizeof ctl;
    ssize_t k;
    do {
        k = ::recvmsg(fd_, &mh, MSG_CMSG_CLOEXEC);
    } while (k < 0 && errno == EINTR);
    if (k < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK)
            return 0;
        drop("recv");
        return -1;
    }
    for (cmsghdr* c = CMSG_FIRSTHDR(&mh); c; c = CMSG_NXTHDR(&mh, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
            const size_t cnt = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
            for (size_t i = 0; i < cnt; ++i) {
                int f;
                memcpy(&f, CMSG_DATA(c) + i * sizeof(int), sizeof f);
                if (infds_.size() < kMaxFds * 4)
                    infds_.push_back(f);
                else
                    ::close(f);
            }
        }
    }
    if (mh.msg_flags & MSG_CTRUNC) {
        drop("control data truncated");
        return -1;
    }
    if (k == 0) {
        drop("closed");
        return -1;
    }
    inbuf_.insert(inbuf_.end(), buf, buf + k);
    return 1;
}

bool Connection::parse_input()
{
    size_t at = 0;
    bool bad = false;
    while (at < inbuf_.size()) {
        Message m;
        size_t used = 0, fused = 0;
        const int r = decode(inbuf_.data() + at, inbuf_.size() - at, infds_.data(), infds_.size(), m, used, fused);
        if (r < 0) {
            bad = true;
            break;
        }
        if (r == 0)
            break;
        at += used;
        infds_.erase(infds_.begin(), infds_.begin() + long(fused));
        if (m.type != MessageType::Invalid)
            queue_.push_back(std::move(m));
        else
            m.close_fds();
    }
    inbuf_.erase(inbuf_.begin(), inbuf_.begin() + long(at));
    if (bad) {
        drop("malformed message");
        return false;
    }
    return true;
}

bool Connection::write_all(const std::vector<uint8_t>& bytes, const std::vector<int>& fds)
{
    size_t off = 0;
    bool sent_fds = false;
    while (off < bytes.size()) {
        if (fd_ < 0)
            return false;
        iovec iov = { const_cast<uint8_t*>(bytes.data()) + off, bytes.size() - off };
        msghdr mh;
        memset(&mh, 0, sizeof mh);
        mh.msg_iov = &iov;
        mh.msg_iovlen = 1;
        std::vector<char> ctl;
        if (!fds.empty() && !sent_fds) {
            ctl.assign(CMSG_SPACE(sizeof(int) * fds.size()), 0);
            mh.msg_control = ctl.data();
            mh.msg_controllen = ctl.size();
            cmsghdr* c = CMSG_FIRSTHDR(&mh);
            c->cmsg_level = SOL_SOCKET;
            c->cmsg_type = SCM_RIGHTS;
            c->cmsg_len = CMSG_LEN(sizeof(int) * fds.size());
            memcpy(CMSG_DATA(c), fds.data(), sizeof(int) * fds.size());
        }
        const ssize_t k = ::sendmsg(fd_, &mh, MSG_NOSIGNAL);
        if (k < 0) {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN || errno == EWOULDBLOCK) {
                pollfd p = { fd_, POLLOUT, 0 };
                if (::poll(&p, 1, 5000) <= 0) {
                    drop("send timed out");
                    return false;
                }
                continue;
            }
            drop("send");
            return false;
        }
        sent_fds = true;
        off += size_t(k);
    }
    return true;
}

uint32_t Connection::send(Message& m)
{
    if (fd_ < 0)
        return 0;
    m.serial = next_serial_++;
    if (next_serial_ == 0)
        next_serial_ = 1;
    std::vector<uint8_t> bytes;
    std::vector<int> fds;
    if (!encode(m, bytes, fds))
        return 0;
    if (!fds.empty() && !fds_ok_)
        return 0;
    return write_all(bytes, fds) ? m.serial : 0;
}

//-----------------------------------------------------------------------------
// Connection: calls and dispatch
//-----------------------------------------------------------------------------

uint32_t Connection::call_async(Message m, ReplyHandler done, int timeout_ms)
{
    m.type = MessageType::MethodCall;
    m.flags = uint8_t(m.flags & ~kNoReplyExpected);
    const uint32_t serial = send(m);
    if (serial == 0)
        return 0;
    Pending p;
    p.done = std::move(done);
    p.deadline_ms = timeout_ms > 0 ? now_ms() + timeout_ms : 0;
    pending_[serial] = std::move(p);
    return serial;
}

bool Connection::call(Message m, Message& reply, std::string& err, int timeout_ms)
{
    m.type = MessageType::MethodCall;
    m.flags = uint8_t(m.flags & ~kNoReplyExpected);
    const uint32_t serial = send(m);
    if (serial == 0) {
        err = fd_ < 0 ? "not connected" : "the message could not be sent";
        return false;
    }
    Pending p;
    p.blocking = true;
    pending_[serial] = std::move(p);
    const int64_t deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : kDefaultTimeoutMs);
    for (;;) {
        // Replies for blocking calls come out of the queue; everything else stays.
        for (size_t i = 0; i < queue_.size();) {
            Message& q = queue_[i];
            if ((q.type == MessageType::MethodReturn || q.type == MessageType::Error)) {
                std::map<uint32_t, Pending>::iterator it = pending_.find(q.reply_serial);
                if (it != pending_.end() && it->second.blocking) {
                    it->second.got = true;
                    it->second.reply = std::move(q);
                    queue_.erase(queue_.begin() + long(i));
                    continue;
                }
            }
            ++i;
        }
        std::map<uint32_t, Pending>::iterator mine = pending_.find(serial);
        if (mine != pending_.end() && mine->second.got) {
            reply = std::move(mine->second.reply);
            pending_.erase(mine);
            if (fd_ < 0 && reply.is_error() && reply.error_name == kErrDisconnected) {
                err = "disconnected";
                return false;
            }
            return true;
        }
        if (mine == pending_.end()) {
            err = "disconnected";
            return false;
        }
        const int64_t left = deadline - now_ms();
        if (left <= 0) {
            pending_.erase(serial);
            err = "the call timed out";
            return false;
        }
        if (fd_ < 0) {
            pending_.erase(serial);
            err = "disconnected";
            return false;
        }
        const int r = fill(int(left < 1000 ? left : 1000));
        if (r > 0 && !parse_input()) {
            // drop() already answered every pending call; the loop collects ours.
        }
    }
}

int Connection::next_timeout_ms() const
{
    int64_t best = -1;
    const int64_t now = now_ms();
    for (std::map<uint32_t, Pending>::const_iterator it = pending_.begin(); it != pending_.end(); ++it) {
        if (it->second.blocking || it->second.deadline_ms == 0)
            continue;
        int64_t d = it->second.deadline_ms - now;
        if (d < 0)
            d = 0;
        if (best < 0 || d < best)
            best = d;
    }
    return best < 0 ? -1 : int(best > 0x7fffffff ? 0x7fffffff : best);
}

void Connection::expire()
{
    const int64_t now = now_ms();
    std::vector<std::pair<ReplyHandler, Message>> due;
    for (std::map<uint32_t, Pending>::iterator it = pending_.begin(); it != pending_.end();) {
        if (!it->second.blocking && it->second.deadline_ms && it->second.deadline_ms <= now) {
            Message e;
            e.type = MessageType::Error;
            e.reply_serial = it->first;
            e.error_name = kErrTimeout;
            e.body.push_back(Value::String("Did not receive a reply"));
            due.emplace_back(it->second.done, e);
            it = pending_.erase(it);
        } else {
            ++it;
        }
    }
    for (size_t i = 0; i < due.size(); ++i)
        if (due[i].first)
            due[i].first(due[i].second);
}

bool Connection::dispatch()
{
    if (in_dispatch_)
        return fd_ >= 0;
    in_dispatch_ = true;
    while (fd_ >= 0) {
        const int r = fill(0);
        if (r <= 0)
            break;
        if (!parse_input())
            break;
    }
    while (!queue_.empty()) {
        Message m = std::move(queue_.front());
        queue_.pop_front();
        handle(m);
        m.close_fds();
    }
    expire();
    in_dispatch_ = false;
    return fd_ >= 0;
}

namespace {

bool arg0_is(const Message& m, const std::string& want)
{
    return !m.body.empty() && (m.body[0].type == 's' || m.body[0].type == 'o') && m.body[0].s == want;
}

std::string machine_id()
{
    const char* files[] = { "/etc/machine-id", "/var/lib/dbus/machine-id" };
    for (size_t i = 0; i < 2; ++i) {
        FILE* f = fopen(files[i], "r");
        if (!f)
            continue;
        char b[64] = {};
        const size_t k = fread(b, 1, sizeof b - 1, f);
        fclose(f);
        std::string s(b, k);
        while (!s.empty() && (s.back() == '\n' || s.back() == '\r'))
            s.pop_back();
        if (!s.empty())
            return s;
    }
    return "00000000000000000000000000000000";
}

} // namespace

void Connection::handle(Message& m)
{
    switch (m.type) {
    case MessageType::MethodReturn:
    case MessageType::Error: {
        std::map<uint32_t, Pending>::iterator it = pending_.find(m.reply_serial);
        if (it == pending_.end() || it->second.blocking)
            return;
        ReplyHandler done = std::move(it->second.done);
        pending_.erase(it);
        if (done)
            done(m);
        return;
    }
    case MessageType::Signal: {
        std::vector<uint32_t> ids;
        for (std::map<uint32_t, Match>::iterator it = matches_.begin(); it != matches_.end(); ++it)
            ids.push_back(it->first);
        for (size_t i = 0; i < ids.size(); ++i) {
            std::map<uint32_t, Match>::iterator it = matches_.find(ids[i]);
            if (it == matches_.end())
                continue;
            const Match& x = it->second;
            if (!x.type.empty() && x.type != "signal")
                continue;
            if (!x.sender.empty() && x.sender[0] == ':' && x.sender != m.sender)
                continue;
            if (!x.interface.empty() && x.interface != m.interface)
                continue;
            if (!x.member.empty() && x.member != m.member)
                continue;
            if (!x.path.empty() && x.path != m.path)
                continue;
            if (!x.path_ns.empty() && m.path != x.path_ns &&
                m.path.compare(0, x.path_ns.size() + 1, x.path_ns + "/") != 0)
                continue;
            if (!x.arg0.empty() && !arg0_is(m, x.arg0))
                continue;
            SignalHandler h = x.handler;
            if (h)
                h(m);
        }
        return;
    }
    case MessageType::MethodCall: {
        const bool want_reply = !(m.flags & kNoReplyExpected);
        if (m.interface == kPeerIface) {
            if (!want_reply)
                return;
            Message r;
            if (m.member == "Ping")
                r = Message::reply_to(m);
            else if (m.member == "GetMachineId")
                r = Message::reply_to(m, { Value::String(machine_id()) });
            else
                r = Message::error_to(m, "org.freedesktop.DBus.Error.UnknownMethod", "No such method");
            send(r);
            return;
        }
        std::map<std::string, MethodHandler>::iterator it = objects_.find(m.path);
        const bool in_tree = it == objects_.end() && tree_ && !tree_prefix_.empty() &&
                             m.path.compare(0, tree_prefix_.size(), tree_prefix_) == 0;
        if (it == objects_.end() && !in_tree) {
            if (want_reply) {
                Message r = Message::error_to(m, "org.freedesktop.DBus.Error.UnknownObject",
                                              "No object at " + m.path);
                send(r);
            }
            return;
        }
        MethodHandler h = in_tree ? tree_ : it->second;
        std::vector<Value> out;
        std::string en, et;
        const bool ok = h(m, out, en, et);
        if (!want_reply)
            return;
        Message r = ok ? Message::reply_to(m, std::move(out))
                       : Message::error_to(m, en.empty() ? "org.freedesktop.DBus.Error.Failed" : en, et);
        if (send(r) == 0 && ok) {
            // The return values could not be marshalled: say so rather than stay silent.
            Message e = Message::error_to(m, "org.freedesktop.DBus.Error.Failed", "bad return values");
            send(e);
        }
        return;
    }
    default:
        return;
    }
}

//-----------------------------------------------------------------------------
// Connection: matches, names, objects
//-----------------------------------------------------------------------------

namespace {

// "type='signal',member='X'" -> key/value pairs. Quotes are literal text; a
// backslash outside quotes escapes the next character (the `'\''` idiom).
bool parse_rule(const std::string& rule, std::map<std::string, std::string>& kv)
{
    size_t i = 0;
    while (i < rule.size()) {
        const size_t eq = rule.find('=', i);
        if (eq == std::string::npos)
            return false;
        const std::string key = rule.substr(i, eq - i);
        std::string val;
        i = eq + 1;
        bool quoted = false;
        while (i < rule.size()) {
            const char c = rule[i];
            if (quoted) {
                if (c == '\'')
                    quoted = false;
                else
                    val.push_back(c);
            } else if (c == '\'') {
                quoted = true;
            } else if (c == '\\' && i + 1 < rule.size()) {
                val.push_back(rule[++i]);
            } else if (c == ',') {
                break;
            } else {
                val.push_back(c);
            }
            ++i;
        }
        if (quoted)
            return false;
        ++i;   // the comma
        kv[key] = val;
    }
    return true;
}

} // namespace

uint32_t Connection::add_match(const std::string& rule, SignalHandler h)
{
    std::map<std::string, std::string> kv;
    if (!parse_rule(rule, kv))
        return 0;
    Match x;
    x.rule = rule;
    x.type = kv["type"];
    x.sender = kv["sender"];
    x.interface = kv["interface"];
    x.member = kv["member"];
    x.path = kv["path"];
    x.path_ns = kv["path_namespace"];
    x.arg0 = kv["arg0"];
    x.handler = std::move(h);
    const uint32_t id = next_match_++;
    matches_[id] = std::move(x);
    Message reply;
    std::string err;
    if (!call(Message::method_call(kDaemonName, kDaemonPath, kDaemonName, "AddMatch", { Value::String(rule) }),
              reply, err) || reply.is_error()) {
        matches_.erase(id);
        return 0;
    }
    return id;
}

void Connection::remove_match(uint32_t id)
{
    std::map<uint32_t, Match>::iterator it = matches_.find(id);
    if (it == matches_.end())
        return;
    const std::string rule = it->second.rule;
    matches_.erase(it);
    if (fd_ < 0)
        return;
    Message m = Message::method_call(kDaemonName, kDaemonPath, kDaemonName, "RemoveMatch", { Value::String(rule) });
    m.flags = kNoReplyExpected;
    send(m);
}

uint32_t Connection::request_name(const std::string& name, uint32_t flags)
{
    Message reply;
    std::string err;
    if (!call(Message::method_call(kDaemonName, kDaemonPath, kDaemonName, "RequestName",
                                   { Value::String(name), Value::Uint32(flags) }), reply, err) ||
        reply.is_error() || reply.body.empty() || reply.body[0].type != 'u')
        return 0;
    return uint32_t(reply.body[0].u);
}

uint32_t Connection::release_name(const std::string& name)
{
    Message reply;
    std::string err;
    if (!call(Message::method_call(kDaemonName, kDaemonPath, kDaemonName, "ReleaseName",
                                   { Value::String(name) }), reply, err) ||
        reply.is_error() || reply.body.empty() || reply.body[0].type != 'u')
        return 0;
    return uint32_t(reply.body[0].u);
}

void Connection::export_object(const std::string& path, MethodHandler h)
{
    objects_[path] = std::move(h);
}

void Connection::unexport_object(const std::string& path)
{
    objects_.erase(path);
}

void Connection::export_tree(const std::string& prefix, MethodHandler h)
{
    tree_prefix_ = prefix;
    tree_        = prefix.empty() ? MethodHandler() : std::move(h);
}

bool Connection::send_signal(const std::string& path, const std::string& iface, const std::string& member,
                             std::vector<Value> args, const std::string& destination)
{
    Message m = Message::signal_msg(path, iface, member, std::move(args));
    m.destination = destination;
    return send(m) != 0;
}

} // namespace dbus
} // namespace dil
