// dil::dbus's conformance suite: byte fixtures, round trips of every type, malformed
// input, and the client against a private dbus-daemon, gdbus and busctl.

#include "dil/support/dil_dbus.h"
#include "dil/test/dil_test.h"

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>
#include <thread>
#include <vector>

#include <poll.h>
#include <signal.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

using namespace dil::dbus;

namespace {

typedef std::vector<uint8_t> Bytes;

Bytes hex(const char* s)
{
    Bytes b;
    unsigned v = 0;
    int n = 0;
    for (; *s; ++s) {
        int d = -1;
        if (*s >= '0' && *s <= '9') d = *s - '0';
        else if (*s >= 'a' && *s <= 'f') d = *s - 'a' + 10;
        else if (*s >= 'A' && *s <= 'F') d = *s - 'A' + 10;
        if (d < 0) continue;
        v = v * 16 + unsigned(d);
        if (++n == 2) {
            b.push_back(uint8_t(v));
            v = 0;
            n = 0;
        }
    }
    return b;
}

// The body of an encoded message: the last body_len bytes.
Bytes body_of(const Message& m)
{
    Bytes out;
    std::vector<int> fds;
    if (!encode(m, out, fds))
        return Bytes();
    const uint32_t len = out[4] | (out[5] << 8) | (out[6] << 16) | (uint32_t(out[7]) << 24);
    return Bytes(out.end() - len, out.end());
}

Bytes body_of(const Value& v)
{
    Message m = Message::signal_msg("/p", "a.b", "C", { v });
    m.serial = 1;
    return body_of(m);
}

// Every kind of value there is.
std::vector<Value> all_values()
{
    std::vector<Value> v;
    v.push_back(Value::Byte(0xff));
    v.push_back(Value::Bool(true));
    v.push_back(Value::Bool(false));
    v.push_back(Value::Int16(-2));
    v.push_back(Value::Uint16(65535));
    v.push_back(Value::Int32(INT32_MIN));
    v.push_back(Value::Uint32(0xdeadbeef));
    v.push_back(Value::Int64(INT64_MIN));
    v.push_back(Value::Uint64(UINT64_MAX));
    v.push_back(Value::Double(3.14159));
    v.push_back(Value::Double(-0.0));
    v.push_back(Value::String("h\xc3\xa9llo"));
    v.push_back(Value::String(""));
    v.push_back(Value::Path("/a/b_c/D1"));
    v.push_back(Value::Path("/"));
    v.push_back(Value::Signature("a{sv}"));
    v.push_back(Value::Signature(""));
    v.push_back(Value::Variant(Value::String("in a variant")));
    v.push_back(Value::Variant(Value::Variant(Value::Int32(5))));
    v.push_back(Value::Array("i", { Value::Int32(1), Value::Int32(-2), Value::Int32(3) }));
    v.push_back(Value::Array("i"));
    v.push_back(Value::Array("x"));
    v.push_back(Value::Bytes(std::string("\x01\x02\x00\xff", 4)));
    v.push_back(Value::Bytes(""));
    v.push_back(Value::StringArray({ "a", "bb", "" }));
    v.push_back(Value::Struct({ Value::Byte(1), Value::String("s"), Value::Array("u", { Value::Uint32(9) }) }));
    v.push_back(Value::Array("(yu)", { Value::Struct({ Value::Byte(1), Value::Uint32(2) }),
                                       Value::Struct({ Value::Byte(3), Value::Uint32(4) }) }));
    v.push_back(Value::Array("ai", { Value::Array("i", { Value::Int32(1) }), Value::Array("i") }));
    Value d = Value::Dict();
    d.dict_set("name", Value::String("dil"));
    d.dict_set("count", Value::Uint32(7));
    d.dict_set("nested", Value::Array("s", { Value::String("x") }));
    d.dict_set("ratio", Value::Double(0.5));
    v.push_back(d);
    v.push_back(Value::Dict());
    v.push_back(Value::Array("{ii}", { Value::DictEntry(Value::Int32(1), Value::Int32(2)),
                                       Value::DictEntry(Value::Int32(3), Value::Int32(4)) }));
    v.push_back(Value::Array("{oa{sv}}", { Value::DictEntry(Value::Path("/x"), Value::Dict()) }));
    v.push_back(Value::Array("(a(ys)v)",
                             { Value::Struct({ Value::Array("(ys)", { Value::Struct({ Value::Byte(1), Value::String("q") }) }),
                                               Value::Variant(Value::Uint64(1)) }) }));
    return v;
}

//-----------------------------------------------------------------------------
// A private bus
//-----------------------------------------------------------------------------

struct Daemon
{
    std::string address;
    pid_t       pid = 0;
    bool        ok = false;

    Daemon()
    {
        FILE* p = popen("dbus-daemon --session --fork --print-address=1 --print-pid=1 2>/dev/null", "r");
        if (!p)
            return;
        char line[1024];
        if (fgets(line, sizeof line, p)) {
            address = line;
            while (!address.empty() && (address.back() == '\n' || address.back() == '\r'))
                address.pop_back();
        }
        if (fgets(line, sizeof line, p))
            pid = pid_t(atoi(line));
        pclose(p);
        ok = !address.empty() && pid > 0;
    }
    ~Daemon()
    {
        if (pid > 0)
            kill(pid, SIGTERM);
    }
};

Daemon& daemon_()
{
    static Daemon d;
    return d;
}

std::string run(const std::string& cmd, int* status = nullptr)
{
    std::string out;
    FILE* p = popen((cmd + " 2>&1").c_str(), "r");
    if (!p)
        return out;
    char b[512];
    size_t k;
    while ((k = fread(b, 1, sizeof b, p)) > 0)
        out.append(b, k);
    const int st = pclose(p);
    if (status)
        *status = WIFEXITED(st) ? WEXITSTATUS(st) : -1;
    return out;
}

// A second client that answers calls on /org/dil/Obj from a thread of its own.
struct Service
{
    Connection        conn;
    std::thread       th;
    std::atomic<bool> stop{ false };
    std::atomic<int>  calls{ 0 };
    std::string       name;

    bool start(const std::string& well_known)
    {
        std::string err;
        if (!conn.connect_address(daemon_().address, err))
            return false;
        name = well_known;
        if (conn.request_name(well_known) != kNamePrimaryOwner)
            return false;
        conn.export_object("/org/dil/Obj", [this](const Message& call, std::vector<Value>& out, std::string& en,
                                                  std::string& et) {
            ++calls;
            if (call.member == "Echo") {
                out = call.body;
                return true;
            }
            if (call.member == "Fail") {
                en = "org.dil.Test.Error.Nope";
                et = "refused on purpose";
                return false;
            }
            if (call.member == "EmitPing") {
                conn.send_signal("/org/dil/Obj", "org.dil.Test", "Ping", { Value::String("pong"), Value::Uint32(7) });
                conn.send_signal("/org/dil/Obj", "org.dil.Test", "Other", { Value::String("no") });
                return true;
            }
            en = "org.freedesktop.DBus.Error.UnknownMethod";
            et = "no " + call.member;
            return false;
        });
        // A folder of objects that come and go (export_tree): every path under it whose last part is a
        // number says where it is; the handler refuses the others.
        conn.export_tree("/org/dil/tree/", [this](const Message& call, std::vector<Value>& out, std::string& en,
                                                  std::string& et) {
            ++calls;
            const char last = call.path.empty() ? 'x' : call.path[call.path.size() - 1];
            if (last < '0' || last > '9') {
                en = "org.freedesktop.DBus.Error.UnknownObject";
                et = call.path;
                return false;
            }
            out.push_back(Value::String(call.path));
            return true;
        });
        th = std::thread([this] {
            while (!stop) {
                pollfd p = { conn.fd(), POLLIN, 0 };
                ::poll(&p, 1, 20);
                if (!conn.dispatch())
                    break;
            }
        });
        return true;
    }
    ~Service()
    {
        stop = true;
        if (th.joinable())
            th.join();
    }
};

// Reads and dispatches on `c` until `done()` or the time is up.
template <class F>
bool pump(Connection& c, F done, int ms = 5000)
{
    const auto t0 = std::chrono::steady_clock::now();
    while (!done()) {
        if (std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count() > ms)
            return false;
        pollfd p = { c.fd(), POLLIN, 0 };
        const int t = c.next_timeout_ms();
        ::poll(&p, 1, t >= 0 && t < 20 ? t : 20);
        if (!c.dispatch())
            return done();
    }
    return true;
}

} // namespace

//-----------------------------------------------------------------------------
// Marshalling: hand-made bytes
//-----------------------------------------------------------------------------

DIL_TEST(DBusWire, basic_types_are_little_endian_and_aligned)
{
    COMPARE(body_of(Value::Uint32(0x01020304)), hex("04030201"));
    COMPARE(body_of(Value::Byte(7)), hex("07"));
    COMPARE(body_of(Value::Bool(true)), hex("01000000"));
    COMPARE(body_of(Value::Int16(-2)), hex("feff"));
    COMPARE(body_of(Value::Int32(-1)), hex("ffffffff"));
    COMPARE(body_of(Value::Uint64(0x0102030405060708ULL)), hex("0807060504030201"));
    COMPARE(body_of(Value::Double(1.0)), hex("000000000000f03f"));
    COMPARE(body_of(Value::String("hi")), hex("02000000 686900"));
    COMPARE(body_of(Value::Path("/a")), hex("02000000 2f6100"));
    COMPARE(body_of(Value::Signature("i")), hex("01 6900"));
}

DIL_TEST(DBusWire, containers_follow_the_alignment_rules)
{
    // ay {1,2,3}
    COMPARE(body_of(Value::Bytes(std::string("\x01\x02\x03", 3))), hex("03000000 010203"));
    // (yu): the struct starts on 8, the u32 pads to 4
    COMPARE(body_of(Value::Struct({ Value::Byte(1), Value::Uint32(2) })), hex("01000000 02000000"));
    // v holding an int32: signature, then the value padded to 4
    COMPARE(body_of(Value::Variant(Value::Int32(5))), hex("01 6900 00 05000000"));
    // an empty array of int64 still pads to 8 after its length
    COMPARE(body_of(Value::Array("x")), hex("00000000 00000000"));
    // a{sv} {"k": <u 7>}: length, pad to 8, key, variant signature, value
    Value d = Value::Dict();
    d.dict_set("k", Value::Uint32(7));
    COMPARE(body_of(d), hex("10000000 00000000 01000000 6b00 01 7500 000000 07000000"));
    // as {"a","bb"}
    COMPARE(body_of(Value::StringArray({ "a", "bb" })), hex("0f000000 01000000 6100 0000 02000000 626200"));
}

DIL_TEST(DBusWire, a_hand_made_method_call_decodes)
{
    // Ping on /a, serial 1, no body.
    const Bytes le = hex(
        "6c 01 00 01  00000000  01000000  1d000000"
        "01 01 6f 00  02000000  2f 61 00"
        "00 00 00 00 00"
        "03 01 73 00  04000000  50 69 6e 67 00"
        "00 00 00");
    COMPARE(le.size(), size_t(48));
    Message m;
    size_t used = 0, fu = 0;
    COMPARE(decode(le.data(), le.size(), nullptr, 0, m, used, fu), 1);
    COMPARE(used, size_t(48));
    VERIFY(m.type == MessageType::MethodCall);
    COMPARE(m.path, std::string("/a"));
    COMPARE(m.member, std::string("Ping"));
    COMPARE(m.serial, 1u);

    // The same message, big-endian.
    const Bytes be = hex(
        "42 01 00 01  00000000  00000001  0000001d"
        "01 01 6f 00  00000002  2f 61 00"
        "00 00 00 00 00"
        "03 01 73 00  00000004  50 69 6e 67 00"
        "00 00 00");
    Message b;
    COMPARE(decode(be.data(), be.size(), nullptr, 0, b, used, fu), 1);
    COMPARE(b.member, std::string("Ping"));
    COMPARE(b.serial, 1u);
}

DIL_TEST(DBusWire, encode_decode_round_trips_every_value)
{
    const std::vector<Value> vs = all_values();
    for (size_t i = 0; i < vs.size(); ++i) {
        Message m = Message::method_call("a.b", "/x", "a.B", "C", { vs[i], vs[(i + 5) % vs.size()] });
        m.serial = 9;
        Bytes wire;
        std::vector<int> fds;
        VERIFY2(encode(m, wire, fds), vs[i].signature().c_str());
        Message back;
        size_t used = 0, fu = 0;
        COMPARE(decode(wire.data(), wire.size(), nullptr, 0, back, used, fu), 1);
        COMPARE(used, wire.size());
        COMPARE(back.body.size(), size_t(2));
        VERIFY2(back.body[0] == vs[i], vs[i].signature().c_str());
        VERIFY(back.body[1] == vs[(i + 5) % vs.size()]);
        COMPARE(back.signature, vs[i].signature() + vs[(i + 5) % vs.size()].signature());
    }
}

DIL_TEST(DBusWire, signatures_are_checked)
{
    VERIFY(valid_signature(""));
    VERIFY(valid_signature("a{sv}"));
    VERIFY(valid_signature("(ya(ss))ii"));
    VERIFY(!valid_signature("a"));
    VERIFY(!valid_signature("()"));
    VERIFY(!valid_signature("(i"));
    VERIFY(!valid_signature("{ss}"));
    VERIFY(!valid_signature("a{vs}"));
    VERIFY(!valid_signature("a{s}"));
    VERIFY(!valid_signature("z"));
    VERIFY(!valid_signature(std::string(256, 'i')));
    std::string deep;
    for (int i = 0; i < 33; ++i) deep += "a";
    VERIFY(!valid_signature(deep + "i"));
    deep.clear();
    for (int i = 0; i < 32; ++i) deep += "a";
    VERIFY(valid_signature(deep + "i"));
    std::string st;
    for (int i = 0; i < 33; ++i) st += "(";
    st += "i";
    for (int i = 0; i < 33; ++i) st += ")";
    VERIFY(!valid_signature(st));
}

DIL_TEST(DBusWire, encode_refuses_what_is_not_well_formed)
{
    Bytes out;
    std::vector<int> fds;
    Message m = Message::method_call("a.b", "/x", "a.B", "C", { Value::Array("i", { Value::String("no") }) });
    m.serial = 1;
    VERIFY(!encode(m, out, fds));
    m.body = { Value::Path("not/a/path") };
    VERIFY(!encode(m, out, fds));
    m.body = { Value::String(std::string("a\0b", 3)) };
    VERIFY(!encode(m, out, fds));
    m.body = { Value::Struct({}) };
    VERIFY(!encode(m, out, fds));
    m.body = { Value() };
    VERIFY(!encode(m, out, fds));
    Message bad = Message::method_call("a.b", "", "a.B", "C");
    VERIFY(!encode(bad, out, fds));
}

//-----------------------------------------------------------------------------
// Malformed input
//-----------------------------------------------------------------------------

namespace {

std::vector<Bytes> fixtures()
{
    std::vector<Bytes> out;
    const std::vector<Value> vs = all_values();
    for (size_t i = 0; i < vs.size(); ++i) {
        Message m = Message::method_call("a.b", "/x", "a.B", "C", { vs[i] });
        m.serial = uint32_t(i + 1);
        m.sender = ":1.5";
        Bytes wire;
        std::vector<int> fds;
        if (encode(m, wire, fds))
            out.push_back(wire);
    }
    Message e = Message::error_to(Message::method_call("", "/x", "", "C"), "a.B.Err", "text");
    e.serial = 4;
    Bytes wire;
    std::vector<int> fds;
    e.reply_serial = 3;
    if (encode(e, wire, fds))
        out.push_back(wire);
    return out;
}

void set32(Bytes& b, size_t at, uint32_t v)
{
    for (int i = 0; i < 4; ++i)
        b[at + size_t(i)] = uint8_t(v >> (8 * i));
}

} // namespace

DIL_TEST(DBusFuzz, every_truncation_asks_for_more)
{
    const std::vector<Bytes> fx = fixtures();
    VERIFY(fx.size() > 20);
    size_t tried = 0;
    for (size_t f = 0; f < fx.size(); ++f) {
        for (size_t n = 0; n < fx[f].size(); ++n) {
            Message m;
            size_t used = 0, fu = 0;
            const int r = decode(fx[f].data(), n, nullptr, 0, m, used, fu);
            if (r != 0) {
                EXPECT_COMPARE(r, 0);
                return;
            }
            ++tried;
        }
        Message m;
        size_t used = 0, fu = 0;
        COMPARE(decode(fx[f].data(), fx[f].size(), nullptr, 0, m, used, fu), 1);
    }
    VERIFY(tried > 1000);
}

DIL_TEST(DBusFuzz, a_body_cut_short_inside_a_complete_frame_is_refused)
{
    // Shrink body_len by one and drop the last byte: the frame is whole, the body is not.
    const std::vector<Bytes> fx = fixtures();
    int refused = 0, total = 0;
    for (size_t f = 0; f < fx.size(); ++f) {
        Bytes b = fx[f];
        const uint32_t body = b[4] | (b[5] << 8) | (b[6] << 16) | (uint32_t(b[7]) << 24);
        if (body == 0)
            continue;
        b.pop_back();
        set32(b, 4, body - 1);
        Message m;
        size_t used = 0, fu = 0;
        ++total;
        if (decode(b.data(), b.size(), nullptr, 0, m, used, fu) == -1)
            ++refused;
    }
    COMPARE(refused, total);
}

DIL_TEST(DBusFuzz, random_byte_flips_never_crash)
{
    const std::vector<Bytes> fx = fixtures();
    uint64_t seed = 0x9e3779b97f4a7c15ULL;
    auto rnd = [&seed]() {
        seed ^= seed << 13;
        seed ^= seed >> 7;
        seed ^= seed << 17;
        return seed;
    };
    int ok = 0, bad = 0, more = 0;
    for (int it = 0; it < 60000; ++it) {
        Bytes b = fx[rnd() % fx.size()];
        const int flips = 1 + int(rnd() % 4);
        for (int k = 0; k < flips; ++k)
            b[rnd() % b.size()] = uint8_t(rnd());
        // Sometimes cut the tail off too, sometimes append junk.
        if (rnd() % 4 == 0)
            b.resize(1 + rnd() % b.size());
        if (rnd() % 8 == 0)
            b.push_back(uint8_t(rnd()));
        // Offer some descriptors: they must be tolerated, not trusted.
        int fds[2] = { 100, 101 };
        Message m;
        size_t used = 0, fu = 0;
        const int r = decode(b.data(), b.size(), fds, rnd() % 3, m, used, fu);
        VERIFY(r >= -1 && r <= 1);
        if (r == 1) {
            VERIFY(used <= b.size());
            ++ok;
        } else if (r == 0) {
            ++more;
        } else {
            ++bad;
        }
    }
    VERIFY(bad > 1000);
    VERIFY(ok + more + bad == 60000);
}

DIL_TEST(DBusFuzz, huge_lengths_are_refused_not_followed)
{
    const std::vector<Bytes> fx = fixtures();
    // body_len and the header-fields length.
    for (uint32_t huge : { 0xffffffffu, 0x80000000u, 0x08000001u, 0x04000001u }) {
        Bytes b = fx[0];
        Message m;
        size_t used = 0, fu = 0;
        if (huge > 0x08000000u) {   // over 128 MiB; a body of 64 MiB + 1 is allowed, and waits for its bytes
            set32(b, 4, huge);
            COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);
        }
        b = fx[0];
        set32(b, 12, huge);
        COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);
    }
    // serial 0
    Bytes z = fx[0];
    set32(z, 8, 0);
    Message m;
    size_t used = 0, fu = 0;
    COMPARE(decode(z.data(), z.size(), nullptr, 0, m, used, fu), -1);
    // a bad endianness byte, a bad protocol version
    z = fx[0];
    z[0] = 'x';
    COMPARE(decode(z.data(), z.size(), nullptr, 0, m, used, fu), -1);
    z = fx[0];
    z[3] = 2;
    COMPARE(decode(z.data(), z.size(), nullptr, 0, m, used, fu), -1);

    // A string or array length inside the body that claims more than there is.
    Message s = Message::signal_msg("/p", "a.b", "C", { Value::String("abc") });
    s.serial = 1;
    Bytes wire;
    std::vector<int> fds;
    VERIFY(encode(s, wire, fds));
    const size_t body_at = wire.size() - 8;   // length u32 + "abc\0"
    for (uint32_t huge : { 0xffffffffu, 0x7fffffffu, 4u, 100u }) {
        Bytes b = wire;
        set32(b, body_at, huge);
        COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);
    }
    Message a = Message::signal_msg("/p", "a.b", "C", { Value::Array("u", { Value::Uint32(1) }) });
    a.serial = 1;
    wire.clear();
    VERIFY(encode(a, wire, fds));
    for (uint32_t huge : { 0xffffffffu, 0x04000001u, 8u, 3u, 1u }) {
        Bytes b = wire;
        set32(b, wire.size() - 8, huge);
        COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);
    }
}

DIL_TEST(DBusFuzz, structural_faults_are_refused)
{
    Message m;
    size_t used = 0, fu = 0;
    Bytes wire;
    std::vector<int> fds;

    // An unterminated string: the NUL replaced.
    Message s = Message::signal_msg("/p", "a.b", "C", { Value::String("abc") });
    s.serial = 1;
    VERIFY(encode(s, wire, fds));
    Bytes b = wire;
    b[b.size() - 1] = 'x';
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);
    // A NUL inside a string.
    b = wire;
    b[b.size() - 3] = 0;
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);

    // Non-zero alignment padding: a struct (yu) has 3 pad bytes after the y.
    Message st = Message::signal_msg("/p", "a.b", "C", { Value::Struct({ Value::Byte(1), Value::Uint32(2) }) });
    st.serial = 1;
    wire.clear();
    VERIFY(encode(st, wire, fds));
    b = wire;
    b[b.size() - 6] = 0x55;
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);

    // A boolean that is neither 0 nor 1.
    Message bo = Message::signal_msg("/p", "a.b", "C", { Value::Bool(true) });
    bo.serial = 1;
    wire.clear();
    VERIFY(encode(bo, wire, fds));
    b = wire;
    b[b.size() - 4] = 2;
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);

    // A bad signature in the header: replace the 'u' of the body signature.
    Message u = Message::signal_msg("/p", "a.b", "C", { Value::Uint32(1) });
    u.serial = 1;
    wire.clear();
    VERIFY(encode(u, wire, fds));
    b = wire;
    for (size_t i = 16; i + 3 < b.size(); ++i) {
        if (b[i] == 8 && b[i + 1] == 1 && b[i + 2] == 'g') {   // the SIGNATURE field
            b[i + 5] = 'z';
            break;
        }
    }
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);

    // Extra bytes inside the frame after the body.
    b = wire;
    b.push_back(0);
    set32(b, 4, 5);
    COMPARE(decode(b.data(), b.size(), nullptr, 0, m, used, fu), -1);

    // A descriptor index with none received.
    Message h = Message::signal_msg("/p", "a.b", "C", { Value::Fd(0) });
    h.serial = 1;
    wire.clear();
    fds.clear();
    VERIFY(encode(h, wire, fds));
    COMPARE(fds.size(), size_t(1));
    COMPARE(decode(wire.data(), wire.size(), nullptr, 0, m, used, fu), -1);
    int got = 77;
    COMPARE(decode(wire.data(), wire.size(), &got, 1, m, used, fu), 1);
    COMPARE(fu, size_t(1));
    COMPARE(m.body[0].i, int64_t(77));

    // A variant nested deeper than the limit.
    Value deep = Value::Byte(1);
    for (int i = 0; i < 40; ++i)
        deep = Value::Variant(deep);
    Message dm = Message::signal_msg("/p", "a.b", "C", { deep });
    dm.serial = 1;
    wire.clear();
    fds.clear();
    VERIFY(!encode(dm, wire, fds));
}

DIL_TEST(DBusFuzz, a_hostile_stream_ends_the_connection_quietly)
{
    int sv[2];
    VERIFY(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
    Connection c;
    VERIFY(c.attach(sv[0]));
    bool answered = false;
    std::string last;
    Message call = Message::method_call("x.y", "/x", "x.Y", "Z");
    const uint32_t serial = c.call_async(call, [&](const Message& r) {
        answered = true;
        last = r.error_name;
    }, 0);
    VERIFY(serial != 0);
    const char junk[] = "this is not a D-Bus message at all, not even close....";
    VERIFY(write(sv[1], junk, sizeof junk) > 0);
    pump(c, [&] { return answered; }, 2000);
    VERIFY(answered);
    COMPARE(last, std::string("org.freedesktop.DBus.Error.Disconnected"));
    VERIFY(!c.connected());
    ::close(sv[1]);

    // A header that promises 100 MiB and then stops.
    VERIFY(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
    Connection d;
    VERIFY(d.attach(sv[0]));
    Bytes h = hex("6c 01 00 01  00000040  01000000  00000000");
    VERIFY(write(sv[1], h.data(), h.size()) > 0);
    d.dispatch();
    VERIFY(!d.connected());
    ::close(sv[1]);
}

DIL_TEST(DBusConnection, pending_calls_see_a_peer_that_vanishes)
{
    int sv[2];
    VERIFY(socketpair(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0, sv) == 0);
    Connection c;
    VERIFY(c.attach(sv[0]));
    std::string err_name;
    c.call_async(Message::method_call("x.y", "/x", "x.Y", "Z"),
                 [&](const Message& r) { err_name = r.error_name; });
    ::close(sv[1]);
    pump(c, [&] { return !err_name.empty(); }, 2000);
    COMPARE(err_name, std::string("org.freedesktop.DBus.Error.Disconnected"));
    VERIFY(!c.dispatch());
}

//-----------------------------------------------------------------------------
// Against a real bus
//-----------------------------------------------------------------------------

DIL_TEST(DBusBus, connects_says_hello_and_lists_names)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    VERIFY(c.unique_name().size() > 2 && c.unique_name()[0] == ':');
    VERIFY(c.can_pass_fds());

    Message r;
    VERIFY(c.call(Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "ListNames"), r, err));
    VERIFY(!r.is_error());
    COMPARE(r.signature, std::string("as"));
    bool found = false;
    for (size_t i = 0; i < r.body[0].items.size(); ++i)
        found = found || r.body[0].items[i].s == c.unique_name();
    VERIFY(found);
}

DIL_TEST(DBusBus, a_dict_from_the_daemon_parses)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    Message r;
    VERIFY(c.call(Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "GetConnectionCredentials", { Value::String(c.unique_name()) }), r, err));
    VERIFY(!r.is_error());
    COMPARE(r.signature, std::string("a{sv}"));
    const Value* uid = r.body[0].dict_find("UnixUserID");
    VERIFY(uid != nullptr);
    COMPARE(uid->uint(), uint64_t(getuid()));
    const Value* pid = r.body[0].dict_find("ProcessID");
    VERIFY(pid != nullptr);
    COMPARE(pid->uint(), uint64_t(getpid()));
}

DIL_TEST(DBusBus, errors_come_back_as_errors)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    Message r;
    VERIFY(c.call(Message::method_call("org.nobody.Home", "/x", "a.B", "C"), r, err));
    VERIFY(r.is_error());
    COMPARE(r.error_name, std::string("org.freedesktop.DBus.Error.ServiceUnknown"));
    VERIFY(!r.error_text().empty());

    Service s;
    VERIFY(s.start("org.dil.test.Errors"));
    VERIFY(c.call(Message::method_call("org.dil.test.Errors", "/org/dil/Obj", "org.dil.Test", "Fail"), r, err));
    VERIFY(r.is_error());
    COMPARE(r.error_name, std::string("org.dil.Test.Error.Nope"));
    COMPARE(r.error_text(), std::string("refused on purpose"));
    VERIFY(c.call(Message::method_call("org.dil.test.Errors", "/nowhere", "org.dil.Test", "Echo"), r, err));
    COMPARE(r.error_name, std::string("org.freedesktop.DBus.Error.UnknownObject"));
    VERIFY(c.call(Message::method_call("org.dil.test.Errors", "/org/dil/Obj", "org.dil.Test", "Nothing"), r, err));
    COMPARE(r.error_name, std::string("org.freedesktop.DBus.Error.UnknownMethod"));
}

DIL_TEST(DBusBus, a_tree_answers_for_every_path_under_it)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    Service s;
    VERIFY(s.start("org.dil.test.Tree"));
    Message r;
    VERIFY(c.call(Message::method_call("org.dil.test.Tree", "/org/dil/tree/7", "org.dil.Test", "Where"), r, err));
    VERIFY(!r.is_error());
    COMPARE(r.body.size(), size_t(1));
    COMPARE(r.body[0].str(), std::string("/org/dil/tree/7"));
    VERIFY(c.call(Message::method_call("org.dil.test.Tree", "/org/dil/tree/a/42", "org.dil.Test", "Where"), r, err));
    COMPARE(r.body[0].str(), std::string("/org/dil/tree/a/42"));
    // What the handler refuses, and what is outside the folder.
    VERIFY(c.call(Message::method_call("org.dil.test.Tree", "/org/dil/tree/gone", "org.dil.Test", "Where"), r, err));
    COMPARE(r.error_name, std::string("org.freedesktop.DBus.Error.UnknownObject"));
    VERIFY(c.call(Message::method_call("org.dil.test.Tree", "/org/dil/trees/7", "org.dil.Test", "Where"), r, err));
    COMPARE(r.error_name, std::string("org.freedesktop.DBus.Error.UnknownObject"));
    // An object of its own wins over the folder it would be in.
    VERIFY(c.call(Message::method_call("org.dil.test.Tree", "/org/dil/Obj", "org.dil.Test", "Echo", { Value::Uint32(3) }), r, err));
    COMPARE(r.body.size(), size_t(1));
    COMPARE(r.body[0].uint(), uint64_t(3));
}

DIL_TEST(DBusBus, every_type_survives_a_trip_through_another_client)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Echo"));
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    const std::vector<Value> vs = all_values();
    for (size_t i = 0; i < vs.size(); ++i) {
        Message r;
        VERIFY2(c.call(Message::method_call("org.dil.test.Echo", "/org/dil/Obj", "org.dil.Test", "Echo", { vs[i] }),
                       r, err), err.c_str());
        VERIFY2(!r.is_error(), vs[i].signature().c_str());
        COMPARE(r.body.size(), size_t(1));
        VERIFY2(r.body[0] == vs[i], vs[i].signature().c_str());
    }
    // All at once, as one call with many arguments.
    Message r;
    VERIFY(c.call(Message::method_call("org.dil.test.Echo", "/org/dil/Obj", "org.dil.Test", "Echo", vs), r, err));
    COMPARE(r.body.size(), vs.size());
    for (size_t i = 0; i < vs.size(); ++i)
        VERIFY(r.body[i] == vs[i]);
}

DIL_TEST(DBusBus, a_file_descriptor_goes_there_and_back)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Fd"));
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    int p[2];
    VERIFY(pipe(p) == 0);
    Message r;
    VERIFY(c.call(Message::method_call("org.dil.test.Fd", "/org/dil/Obj", "org.dil.Test", "Echo",
                                       { Value::String("fd"), Value::Fd(p[1]) }), r, err));
    VERIFY(!r.is_error());
    COMPARE(r.fds.size(), size_t(1));
    VERIFY(r.fds[0] != p[1]);   // a new descriptor, the kernel's copy
    COMPARE(r.body[1].type, 'h');
    VERIFY(write(int(r.body[1].i), "x", 1) == 1);
    char got = 0;
    VERIFY(read(p[0], &got, 1) == 1);
    COMPARE(got, 'x');
    r.close_fds();
    ::close(p[0]);
    ::close(p[1]);
}

DIL_TEST(DBusBus, name_ownership)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection a, b;
    std::string err;
    VERIFY2(a.connect_address(daemon_().address, err), err.c_str());
    VERIFY2(b.connect_address(daemon_().address, err), err.c_str());
    COMPARE(a.request_name("org.dil.test.Owned"), kNamePrimaryOwner);
    COMPARE(a.request_name("org.dil.test.Owned"), kNameAlreadyOwner);
    COMPARE(b.request_name("org.dil.test.Owned", kNameDoNotQueue), kNameExists);
    COMPARE(b.request_name("org.dil.test.Owned", 0), kNameInQueue);
    COMPARE(a.release_name("org.dil.test.Owned"), 1u);   // released
    Message r;
    VERIFY(b.call(Message::method_call("org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                       "GetNameOwner", { Value::String("org.dil.test.Owned") }), r, err));
    COMPARE(r.body[0].s, b.unique_name());   // the queue moved up
}

DIL_TEST(DBusBus, signals_and_match_rules)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Sig"));
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    int pings = 0, others = 0, all = 0;
    std::string text;
    uint32_t number = 0;
    const uint32_t id = c.add_match("type='signal',interface='org.dil.Test',member='Ping',path='/org/dil/Obj'",
                                    [&](const Message& m) {
                                        ++pings;
                                        text = m.body[0].s;
                                        number = uint32_t(m.body[1].u);
                                    });
    VERIFY(id != 0);
    VERIFY(c.add_match("type='signal',interface='org.dil.Test'", [&](const Message&) { ++all; }) != 0);
    VERIFY(c.add_match("type='signal',interface='org.dil.Test',member='Other'", [&](const Message&) { ++others; }) != 0);
    Message r;
    VERIFY(c.call(Message::method_call("org.dil.test.Sig", "/org/dil/Obj", "org.dil.Test", "EmitPing"), r, err));
    VERIFY(pump(c, [&] { return all >= 2; }));
    COMPARE(pings, 1);
    COMPARE(others, 1);
    COMPARE(all, 2);
    COMPARE(text, std::string("pong"));
    COMPARE(number, 7u);

    // After remove_match the handler is silent.
    c.remove_match(id);
    VERIFY(c.call(Message::method_call("org.dil.test.Sig", "/org/dil/Obj", "org.dil.Test", "EmitPing"), r, err));
    VERIFY(pump(c, [&] { return all >= 4; }));
    COMPARE(pings, 1);
}

DIL_TEST(DBusBus, the_daemons_own_signals_arrive)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection c, other;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    VERIFY2(other.connect_address(daemon_().address, err), err.c_str());
    std::string name, new_owner;
    VERIFY(c.add_match("type='signal',sender='org.freedesktop.DBus',interface='org.freedesktop.DBus',"
                       "member='NameOwnerChanged',arg0='org.dil.test.Watched'",
                       [&](const Message& m) {
                           name = m.body[0].s;
                           new_owner = m.body[2].s;
                       }) != 0);
    COMPARE(other.request_name("org.dil.test.Watched"), kNamePrimaryOwner);
    VERIFY(pump(c, [&] { return !name.empty(); }));
    COMPARE(name, std::string("org.dil.test.Watched"));
    COMPARE(new_owner, other.unique_name());
}

DIL_TEST(DBusBus, an_exported_object_answers_gdbus_and_busctl)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Obj"));
    int st = 0;
    std::string out = run("gdbus call --address '" + daemon_().address +
                          "' --dest org.dil.test.Obj --object-path /org/dil/Obj --method org.dil.Test.Echo "
                          "\"'hello'\" \"uint32 5\" \"[1, 2]\" \"{'k': <'v'>}\"", &st);
    if (st == 127)
        SKIP("gdbus is not installed");
    COMPARE(st, 0);
    VERIFY2(out.find("'hello'") != std::string::npos, out.c_str());
    VERIFY2(out.find("uint32 5") != std::string::npos, out.c_str());
    VERIFY2(out.find("{'k': <'v'>}") != std::string::npos, out.c_str());

    out = run("gdbus call --address '" + daemon_().address +
              "' --dest org.dil.test.Obj --object-path /org/dil/Obj --method org.dil.Test.Fail", &st);
    VERIFY(st != 0);
    VERIFY2(out.find("refused on purpose") != std::string::npos, out.c_str());

    out = run("busctl --address='" + daemon_().address + "' call org.dil.test.Obj /org/dil/Obj org.dil.Test Echo s hi",
              &st);
    if (st == 127)
        SKIP("busctl is not installed");
    COMPARE(st, 0);
    VERIFY2(out.find("s \"hi\"") != std::string::npos, out.c_str());
    out = run("busctl --address='" + daemon_().address + "' call org.dil.test.Obj /org/dil/Obj org.dil.Test Echo a{sv} 1 k s v",
              &st);
    COMPARE(st, 0);
    VERIFY2(out.find("a{sv} 1 \"k\" s \"v\"") != std::string::npos, out.c_str());
    // Peer.Ping, which the connection answers by itself.
    out = run("busctl --address='" + daemon_().address + "' call org.dil.test.Obj /org/dil/Obj org.freedesktop.DBus.Peer Ping",
              &st);
    COMPARE(st, 0);
    out = run("busctl --address='" + daemon_().address + "' call org.dil.test.Obj /org/dil/Obj org.freedesktop.DBus.Peer GetMachineId",
              &st);
    COMPARE(st, 0);
    VERIFY2(out.find("s \"") == 0, out.c_str());
}

DIL_TEST(DBusBus, our_marshalling_matches_busctl_and_gdbus_on_the_wire)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    // busctl emits a signal (gdbus emit has no Hello, so the daemon will not route it); we receive and decode it.
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    int got = 0;
    Message seen;
    VERIFY(c.add_match("type='signal',interface='org.dil.Emitted'", [&](const Message& m) {
        ++got;
        seen = m;
    }) != 0);
    int st = 0;
    const std::string emitted = run("busctl --address='" + daemon_().address +
                                    "' emit -- /org/dil/E org.dil.Emitted Sig 'a{sv}(ybd)' 2 a u 1 b 'a(sx)' 1 x -2 7 true 1.5",
                                    &st);
    if (st == 127)
        SKIP("busctl is not installed");
    VERIFY2(st == 0, emitted.c_str());
    VERIFY2(pump(c, [&] { return got >= 1; }), (c.connected() ? "no signal arrived" : "the connection dropped"));
    COMPARE(seen.signature, std::string("a{sv}(ybd)"));
    const Value* a = seen.body[0].dict_find("a");
    VERIFY(a && a->uint() == 1);
    const Value* b = seen.body[0].dict_find("b");
    VERIFY(b && b->type == 'a' && b->items.size() == 1);
    COMPARE(b->items[0].items[0].s, std::string("x"));
    COMPARE(b->items[0].items[1].i, int64_t(-2));
    COMPARE(seen.body[1].items[0].u, uint64_t(7));
    VERIFY(seen.body[1].items[1].boolean());
    VERIFY(std::fabs(seen.body[1].items[2].real() - 1.5) < 1e-12);
}

DIL_TEST(DBusBus, calls_time_out)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Connection mute, c;
    std::string err;
    VERIFY2(mute.connect_address(daemon_().address, err), err.c_str());
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    COMPARE(mute.request_name("org.dil.test.Mute"), kNamePrimaryOwner);   // owns it, never answers

    bool done = false;
    std::string name;
    VERIFY(c.call_async(Message::method_call("org.dil.test.Mute", "/x", "a.B", "C"),
                        [&](const Message& r) {
                            done = true;
                            name = r.error_name;
                        }, 150) != 0);
    VERIFY(c.next_timeout_ms() >= 0);
    VERIFY(pump(c, [&] { return done; }, 3000));
    COMPARE(name, std::string("org.freedesktop.DBus.Error.Timeout"));
    COMPARE(c.next_timeout_ms(), -1);

    Message r;
    VERIFY(!c.call(Message::method_call("org.dil.test.Mute", "/x", "a.B", "C"), r, err, 150));
    VERIFY(err.find("timed out") != std::string::npos);
    VERIFY(c.connected());
}

DIL_TEST(DBusBus, async_calls_run_their_callbacks_from_dispatch)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Async"));
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    int done = 0;
    for (int i = 0; i < 20; ++i) {
        VERIFY(c.call_async(Message::method_call("org.dil.test.Async", "/org/dil/Obj", "org.dil.Test", "Echo",
                                                 { Value::Int32(i) }),
                            [&, i](const Message& r) {
                                if (!r.is_error() && r.body[0].i == i)
                                    ++done;
                            }) != 0);
    }
    VERIFY(pump(c, [&] { return done == 20; }));
    COMPARE(done, 20);
}

DIL_TEST(DBusBus, a_big_message_goes_through)
{
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    Service s;
    VERIFY(s.start("org.dil.test.Big"));
    Connection c;
    std::string err;
    VERIFY2(c.connect_address(daemon_().address, err), err.c_str());
    std::string blob(3 * 1024 * 1024, 'q');
    for (size_t i = 0; i < blob.size(); i += 997)
        blob[i] = char(i);
    Message r;
    VERIFY2(c.call(Message::method_call("org.dil.test.Big", "/org/dil/Obj", "org.dil.Test", "Echo",
                                        { Value::Bytes(blob) }), r, err, 20000), err.c_str());
    VERIFY(!r.is_error());
    VERIFY(r.body[0] == Value::Bytes(blob));
}

DIL_TEST(DBusBus, addresses_are_parsed)
{
    Connection c;
    std::string err;
    VERIFY(!c.connect_address("tcp:host=localhost,port=1", err));
    VERIFY(!err.empty());
    VERIFY(!c.connect_address("unix:guid=abc", err));
    VERIFY(!c.connect_address("unix:path=/nonexistent/dil-bus", err));
    VERIFY(err.find("/nonexistent/dil-bus") != std::string::npos);
    if (!daemon_().ok)
        SKIP("dbus-daemon could not be started");
    // A list: the first fails, the second works; guid and escapes are tolerated.
    VERIFY2(c.connect_address("unix:path=/nonexistent/x;" + daemon_().address, err), err.c_str());
    VERIFY(c.connected());
}
