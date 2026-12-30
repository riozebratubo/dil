// dil::dbus -- a D-Bus client of DIL's own: the wire protocol over a Unix socket,
// and nothing else (no libdbus, no sd-bus, no GIO). It is what the Linux
// platform layer reaches the XDG portals, the Secret Service, NetworkManager and
// BlueZ through.
//
//   Value       one marshalled value of any type: the basic ones, strings, object
//               paths, signatures, unix fds, arrays, structs, dict entries and
//               variants (so a{sv} is an array of dict entries of a string and a
//               variant)
//   Message     a method call, a method return, an error or a signal
//   Connection  the socket, the SASL EXTERNAL handshake, Hello(), method calls
//               (asynchronous with a callback, or blocking for start-up), signals
//               with match rules, name ownership and exported objects
//
// The connection is driven from the host's event loop: fd() is the socket to
// poll() for POLLIN, dispatch() reads what has arrived without blocking and
// runs the callbacks, and next_timeout_ms() says when to call it again for a
// call that may time out. One thread: nothing here locks.
//
// The reader is a parser of untrusted input (the bus relays what other
// processes send). Every read is bounds-checked and a message that is
// truncated, oversized (more than 128 MiB, an array of more than 64 MiB),
// nested more than 32 deep, mis-aligned, unterminated or of a bad signature is
// refused as a whole -- never a crash, never a read past the buffer. Big-endian
// messages are accepted; DIL always writes little-endian.

#pragma once

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <string>
#include <vector>

namespace dil {
namespace dbus {

constexpr size_t kMaxMessage = 128u * 1024u * 1024u;
constexpr size_t kMaxArray   = 64u * 1024u * 1024u;
constexpr int    kMaxDepth   = 32;
constexpr size_t kMaxFds     = 64;

//-----------------------------------------------------------------------------
// Value
//-----------------------------------------------------------------------------

// `type` is the signature's first character: y b n q i u x t d s o g h a v ( {.
// Where the number lives: y q u t b in `u`; n i x in `i`; h in `i` (the fd
// itself, not its index in the message); d in `d`; s o g in `s`. An array keeps
// the element's signature in `elem` and its elements in `items` (an array of
// bytes keeps them in `s` instead, see Bytes()); a struct its
// members in `items`; a dict entry its key and value; a variant its one value.
struct Value
{
    char                type = 0;   // 0: no value
    uint64_t            u = 0;
    int64_t             i = 0;
    double              d = 0;
    std::string         s;
    std::string         elem;
    std::vector<Value>  items;

    static Value Byte(uint8_t v);
    static Value Bool(bool v);
    static Value Int16(int16_t v);
    static Value Uint16(uint16_t v);
    static Value Int32(int32_t v);
    static Value Uint32(uint32_t v);
    static Value Int64(int64_t v);
    static Value Uint64(uint64_t v);
    static Value Double(double v);
    static Value String(const std::string& v);
    static Value Path(const std::string& v);
    static Value Signature(const std::string& v);
    static Value Fd(int fd);
    static Value Variant(const Value& inner);
    static Value Array(const std::string& element_sig, std::vector<Value> elems = {});
    static Value Struct(std::vector<Value> members);
    static Value DictEntry(const Value& key, const Value& value);
    // An array of bytes, kept compactly in `s` (what the reader makes of any 'ay').
    static Value Bytes(const std::string& v);
    static Value StringArray(const std::vector<std::string>& v);
    // An empty a{sv}; add with dict_set().
    static Value Dict();

    // The signature of this value (empty for a Value with no type, or one that
    // is not consistent: an array whose elements do not match `elem`).
    std::string signature() const;

    // a{sv} helpers: set or find a key (a dict of any a{s?} works for find).
    void         dict_set(const std::string& key, const Value& v);   // v goes in a variant
    const Value* dict_find(const std::string& key) const;            // the variant's inner value

    // Looks through a variant.
    const Value& unwrap() const;
    // What a caller usually wants, with a default when the type is another.
    std::string  str(const std::string& def = std::string()) const;
    uint64_t     uint(uint64_t def = 0) const;
    int64_t      sint(int64_t def = 0) const;
    bool         boolean(bool def = false) const;
    double       real(double def = 0) const;

    bool operator==(const Value& o) const;
    bool operator!=(const Value& o) const { return !(*this == o); }
};

//-----------------------------------------------------------------------------
// Message
//-----------------------------------------------------------------------------

enum class MessageType : uint8_t
{
    Invalid = 0,
    MethodCall = 1,
    MethodReturn = 2,
    Error = 3,
    Signal = 4,
};

constexpr uint8_t kNoReplyExpected = 0x1;
constexpr uint8_t kNoAutoStart     = 0x2;

struct Message
{
    MessageType type = MessageType::Invalid;
    uint8_t     flags = 0;
    uint32_t    serial = 0;         // set by the connection on send
    uint32_t    reply_serial = 0;   // a return or an error
    std::string path, interface, member, error_name, destination, sender;
    std::string signature;          // the body's, filled by decode() and by encode()
    std::vector<Value> body;
    // Unix fds the message carried. On a received message they are the
    // connection's to close once the callback returns -- dup() one to keep it.
    // The Value::Fd in `body` holds the same numbers. A blocking call() hands
    // them to the caller, who calls close_fds().
    std::vector<int> fds;

    static Message method_call(const std::string& dest, const std::string& path,
                               const std::string& iface, const std::string& member,
                               std::vector<Value> args = {});
    static Message signal_msg(const std::string& path, const std::string& iface,
                              const std::string& member, std::vector<Value> args = {});
    static Message reply_to(const Message& call, std::vector<Value> args = {});
    static Message error_to(const Message& call, const std::string& name, const std::string& text);

    bool is_error() const { return type == MessageType::Error; }
    // An error's first body value, when it is a string.
    std::string error_text() const;
    void close_fds();
};

// The wire form. encode() appends one message to `out` (and any fds it names to
// `fds`, in the order the message refers to them); false if a Value is not
// well-formed or the result would be too large. Uses `m.serial` as it is.
bool encode(const Message& m, std::vector<uint8_t>& out, std::vector<int>& fds);

// Reads one message from the front of data[0..n). Returns 1 with `consumed` set
// and `out` filled, 0 when more bytes are needed, -1 when the input is not a
// valid message (the stream cannot be resynchronised: close the connection).
// `fds` are the descriptors received so far; the message takes the number its
// UNIX_FDS field names from the front, and `fds_used` says how many.
int decode(const uint8_t* data, size_t n, const int* fds, size_t nfds, Message& out,
           size_t& consumed, size_t& fds_used);

// The syntax of a signature: zero or more complete types, at most 255 bytes.
bool valid_signature(const std::string& sig);
// The length of the one complete type at the start of `s`, 0 if there is not one.
size_t complete_type_length(const char* s, size_t n);

//-----------------------------------------------------------------------------
// Connection
//-----------------------------------------------------------------------------

constexpr uint32_t kNameAllowReplacement = 0x1;
constexpr uint32_t kNameReplaceExisting  = 0x2;
constexpr uint32_t kNameDoNotQueue       = 0x4;

// RequestName's answers.
constexpr uint32_t kNamePrimaryOwner = 1;
constexpr uint32_t kNameInQueue      = 2;
constexpr uint32_t kNameExists       = 3;
constexpr uint32_t kNameAlreadyOwner = 4;

constexpr int kDefaultTimeoutMs = 25000;

class Connection
{
public:
    using ReplyHandler  = std::function<void(const Message& reply)>;
    using SignalHandler = std::function<void(const Message& signal)>;
    // Answers a method call to an exported object: true with `out` the return
    // values, or false with an error name (and text) to send back.
    using MethodHandler = std::function<bool(const Message& call, std::vector<Value>& out,
                                             std::string& error_name, std::string& error_text)>;

    Connection() = default;
    ~Connection();
    Connection(const Connection&) = delete;
    Connection& operator=(const Connection&) = delete;

    // $DBUS_SESSION_BUS_ADDRESS, else /run/user/<uid>/bus.
    bool connect_session(std::string& err);
    // $DBUS_SYSTEM_BUS_ADDRESS, else /var/run/dbus/system_bus_socket.
    bool connect_system(std::string& err);
    // A bus address as the daemon prints it ("unix:path=...,guid=..." and
    // others separated by ';'; unix:path and unix:abstract are understood).
    // Authenticates (EXTERNAL) and says Hello().
    bool connect_address(const std::string& address, std::string& err);
    // Uses an already-connected socket without any handshake (a socketpair, a
    // test): no unique name, nothing sent. The connection owns the fd.
    bool attach(int fd);

    void close();
    bool connected() const { return fd_ >= 0; }
    // The socket to poll() for POLLIN. -1 when not connected.
    int  fd() const { return fd_; }
    // Whether file descriptors can be passed on this connection.
    bool can_pass_fds() const { return fds_ok_; }
    const std::string& unique_name() const { return unique_name_; }

    // Reads what is there (never blocks), runs the callbacks, expires timed-out
    // calls. false once the connection is gone (every pending call has then been
    // answered with org.freedesktop.DBus.Error.Disconnected).
    bool dispatch();
    // Milliseconds until the next call times out; -1 when none will.
    int  next_timeout_ms() const;

    // Sends `m` (giving it a serial) and returns the serial, 0 on failure.
    uint32_t send(Message& m);

    // Sends a call and runs `done` with the reply (or an error message: the
    // remote's, org.freedesktop.DBus.Error.Timeout, or ...Disconnected).
    uint32_t call_async(Message m, ReplyHandler done, int timeout_ms = kDefaultTimeoutMs);
    // Sends a call and waits for the answer, reading only; other traffic that
    // arrives meanwhile is kept for dispatch(). false (with `err`) only when
    // the connection fails or the call times out; a remote error is a reply
    // with is_error().
    bool call(Message m, Message& reply, std::string& err, int timeout_ms = kDefaultTimeoutMs);

    // AddMatch for `rule` ("type='signal',interface='org.x.Y',member='Z'") and a
    // handler run for each signal that satisfies it (type, sender, interface,
    // member, path and arg0 are checked here too). Returns an id for
    // remove_match(), 0 on failure.
    uint32_t add_match(const std::string& rule, SignalHandler h);
    void     remove_match(uint32_t id);

    // org.freedesktop.DBus.RequestName / ReleaseName. Returns the daemon's
    // answer (kNamePrimaryOwner ...), 0 on failure.
    uint32_t request_name(const std::string& name, uint32_t flags = kNameDoNotQueue);
    uint32_t release_name(const std::string& name);

    // Answers calls to `path` (any interface and member; the handler looks). The
    // connection itself answers org.freedesktop.DBus.Peer. A call to a path
    // with no object gets org.freedesktop.DBus.Error.UnknownObject.
    void export_object(const std::string& path, MethodHandler h);
    void unexport_object(const std::string& path);
    // Answers calls to every path that begins with `prefix` and has no object of
    // its own -- objects that come and go faster than they could be exported
    // one by one (the accessibility tree's nodes). One prefix at a time; an
    // empty one takes it back. The handler says which paths exist: for one that
    // does not it answers false with org.freedesktop.DBus.Error.UnknownObject.
    void export_tree(const std::string& prefix, MethodHandler h);

    bool send_signal(const std::string& path, const std::string& iface, const std::string& member,
                     std::vector<Value> args = {}, const std::string& destination = std::string());

private:
    struct Pending
    {
        ReplyHandler done;
        int64_t      deadline_ms = 0;   // 0: never
        bool         blocking = false;
        bool         got = false;
        Message      reply;
    };
    struct Match
    {
        std::string type, sender, interface, member, path, path_ns, arg0;
        SignalHandler handler;
        std::string rule;
    };

    bool     handshake(int fd, const std::string& address, std::string& err);
    int      fill(int timeout_ms);                // one recvmsg after an optional poll: 1 data, 0 none yet, -1 gone
    bool     parse_input();                       // messages out of inbuf_ into queue_; false: bad stream
    void     handle(Message& m);
    void     fail_all(const char* name, const char* text);
    void     expire();
    bool     write_all(const std::vector<uint8_t>& bytes, const std::vector<int>& fds);
    void     drop(const char* why);

    int         fd_ = -1;
    bool        fds_ok_ = false;
    uint32_t    next_serial_ = 1;
    uint32_t    next_match_ = 1;
    std::string unique_name_;
    std::vector<uint8_t> inbuf_;
    std::vector<int>     infds_;
    std::deque<Message>  queue_;   // taken from the front: a burst of messages was quadratic as a vector
    std::map<uint32_t, Pending> pending_;
    std::map<uint32_t, Match>   matches_;
    std::map<std::string, MethodHandler> objects_;
    std::string   tree_prefix_;
    MethodHandler tree_;
    bool        in_dispatch_ = false;
};

} // namespace dbus
} // namespace dil
