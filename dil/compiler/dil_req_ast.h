// dilc's second front end: the AST of a .req file.
//
// A .req declares requests the way a .dil declares a screen -- a block per
// request, saying what it carries, where it goes, what settings it runs under
// and what shape the answer is -- and dilc turns each one into a C++ class
// with typed setters plus a static descriptor. The app carries no parser and
// no .req text.
//
// The AST is deliberately flat: a block is a list of declarations and a bag of
// settings, with no expressions and no nesting beyond a result's members. That
// is what keeps a second grammar in one compiler affordable; the lexer is
// shared with .dil unchanged.
#pragma once

#include <memory>
#include <string>
#include <vector>

#include "dil_ast.h"     // Loc, Diags, NativeBlock
#include "dil_lexer.h"   // Token -- the same lexer a .dil goes through

namespace dilc {

//-----------------------------------------------------------------------------
// Fields
//-----------------------------------------------------------------------------

enum class ReqType
{
    String,
    Int,
    Real,
    Bool,
    StringList,  // list<string>
    File         // a path on the device, sent as a multipart file part
};

const char* req_type_name(ReqType t);

// Where a field ends up. `param` with no place, and every field only a {Name}
// reads, is Interp: nowhere on the wire.
enum class ReqPlace
{
    Header,
    Query,    // param get
    Post,     // param post
    Interp    // param, with no place
};

const char* req_place_name(ReqPlace p);

// "GET", "POST", ... for a dil::net::Method held as an int. dilc includes
// dil/net/dil_net.h for the enum, which is a header and links nothing; the
// transport's own method_name() lives in dil_net.cpp, which a build tool has
// no business pulling in.
const char* req_method_name(int m);

struct ReqField
{
    Loc         loc;
    std::string wire;      // the name on the wire, as the .req wrote it
    std::string as;        // `as key`: the setter's name, when one was asked for
    ReqType     type = ReqType::String;
    ReqPlace    place = ReqPlace::Header;

    bool                     has_default = false;
    bool                     omit        = false;   // `: null`
    std::string              def;                   // the default, as text
    std::vector<std::string> def_list;              // a list<string>'s default

    std::string ctype;     // a File field's `type "image/png"`; guessed when empty
    bool        raw = false;   // `param raw string`: interpolated without escaping

    // Filled in by sema.
    std::string setter;    // the mangled name, without the "set_"
    std::string from;      // the block it was reused from; empty when it is the block's own
};

//-----------------------------------------------------------------------------
// `use`
//-----------------------------------------------------------------------------

enum class ReqUseKind
{
    Request,   // everything the named block declares
    Headers,   // only its headers
    Params     // only its params
};

struct ReqUse
{
    Loc         loc;
    ReqUseKind  kind = ReqUseKind::Request;
    std::string name;
};

//-----------------------------------------------------------------------------
// Settings
//-----------------------------------------------------------------------------
//
// Every dil::net setting is a line a block can carry and `use` can share. Each
// one remembers whether it was said, so that resolution can tell a declared
// value from a default -- and so that "an own declaration beats a reused one"
// means something for a value that happens to equal the default.

template <class T>
struct ReqOpt
{
    bool set = false;
    T    v{};
    Loc  loc;

    void put(const T& x, Loc l)
    {
        set = true;
        v   = x;
        loc = l;
    }

    // What resolution does: take the other one only if this block did not say.
    void inherit(const ReqOpt<T>& other)
    {
        if (!set && other.set)
            *this = other;
    }
};

enum class ReqAuth
{
    None,
    Basic,
    Bearer,
    Digest,   // HTTP Digest, answered when the server asks
    Any       // Digest if the server offers it, else Basic
};

struct ReqSettings
{
    ReqOpt<int>  connect_ms;
    ReqOpt<int>  read_ms;
    ReqOpt<int>  first_byte_ms;  // `timeout first-byte`: how long until the answer begins
    ReqOpt<int>  stall_ms;       // `timeout stall`: how long the answer may go quiet
    ReqOpt<int>  retry;
    ReqOpt<int>  redirects;      // 0 means do not follow
    ReqOpt<bool> cookies;

    ReqOpt<std::string> proxy;
    ReqOpt<std::string> agent;

    ReqOpt<int>         auth;    // ReqAuth
    ReqOpt<std::string> auth_a;  // the user, or the bearer token
    ReqOpt<std::string> auth_b;  // the password

    // `tls pin` may be said more than once, so it is a list with a flag of its
    // own rather than a ReqOpt.
    std::vector<std::string> pins;
    bool                     pins_set = false;
    Loc                      pins_loc;

    ReqOpt<std::string> ca_pem;      // the PEM itself, read from the file the .req named
    ReqOpt<std::string> ca_from;     // ...and the path it was read from, for --dump-req
    ReqOpt<bool>        cleartext;

    void inherit(const ReqSettings& o);
};

//-----------------------------------------------------------------------------
// The result
//-----------------------------------------------------------------------------

enum class ReqResult
{
    None,        // no result clause
    Text,        // result string
    Bytes,       // result bytearray
    Json,        // result json object, with no block: a dil::json::Value
    JsonObject,  // result json object { ... }
    JsonArray,   // result json array path "..." { ... }
    JsonModel,   // ...the same, `into model`
    File         // result file "<dir>" "<name>": straight to disk
};

// What a block's body is made of, for a verb that carries one.
enum class ReqBody
{
    Form,       // application/x-www-form-urlencoded: what `param post` does by default
    Json,       // the post params as one JSON object
    Multipart,  // multipart/form-data: a part each, and a file part per `file` field
    Raw,        // the text the block wrote
    File        // the file the block named, read as it is sent
};

const char* req_body_name(ReqBody b);

// What a mapped member is. Object and ObjectList carry a type of their own --
// the nested block -- and everything else is read straight out of the answer.
enum class ReqMemberKind
{
    String,
    Int,
    Real,
    Bool,
    StringList,   // list<string>
    Object,       // object<T> { ... }
    ObjectList    // list<T> { ... }
};

const char* req_member_kind_name(ReqMemberKind k);

// One line of a mapped result.
//
//     member int "age" path "/person/age": 10
//
// The name is the C++ member it is written to and, when no `path` is given,
// where it is read from: "/age". An Object or an ObjectList carries the whole
// of its element type here as well -- `native`, `cxx` and `members` -- which
// is what keeps the AST a tree with one node type instead of two.
struct ReqMember
{
    Loc           loc;
    std::string   name;             // the C++ member, and the default path
    ReqMemberKind kind = ReqMemberKind::String;

    std::string path;               // a JSON Pointer, relative to the node above
    bool        has_path = false;

    bool                     has_default = false;
    bool                     omit        = false;   // `: null`
    std::string              def;
    std::vector<std::string> def_list;

    // Object / ObjectList: what the nested block declares.
    std::string            param;          // `list<X>` / `object<X>`, "" when bare
    bool                   native = false; // `type native "app::Tag"`
    std::string            cxx;            // "app::Tag", or a generated struct's name
    std::vector<ReqMember> members;        // a vector of an incomplete type: C++17 allows it

    // Filled in by the emitter.
    std::string fn;      // the mapping function written for this member's type
    std::string where;   // "app::Tag.name at /name", for a message
};

// The `result` clause, whole.
struct ReqResultSpec
{
    // An array's own path: where in the document the array is. Empty means
    // the document itself is the array.
    std::string path;
    bool        has_path = false;

    // `into model "app::contacts()"`, and the member `key "id"` merges by.
    std::string model;
    Loc         model_loc;
    std::string key;
    Loc         key_loc;

    // The type the answer maps into, and its members.
    bool                   native   = false;
    bool                   has_type = false;
    std::string            cxx;
    Loc                    type_loc;
    std::vector<ReqMember> members;

    // `result file "<dir>" "<name>"`: both templates, interpolated when the
    // request is built.
    std::string file_dir;
    std::string file_name;

    std::string fn;   // the mapping function the emitter wrote for it
};

//-----------------------------------------------------------------------------
// A block
//-----------------------------------------------------------------------------

struct ReqBlock
{
    Loc         loc;
    std::string name;      // the block's name, which is also the C++ class

    std::string id;
    Loc         id_loc;
    bool        has_id = false;

    std::vector<ReqUse>   uses;
    std::vector<ReqField> fields;
    ReqSettings           settings;

    ReqOpt<std::string> base;    // joinable, inherited through `use`
    ReqOpt<std::string> url;     // the request's own
    ReqOpt<int>         verb;    // a dil::net::Method, as an int
    ReqOpt<bool>        discard; // `discard body`

    ReqOpt<int>         body;       // ReqBody; Form unless the block said
    ReqOpt<std::string> body_text;  // `body raw "..."` / `body file "..."`
    ReqOpt<std::string> body_type;  // ...and its `type "..."`

    ReqResult     result     = ReqResult::None;
    bool          has_result = false;
    Loc           result_loc;
    ReqResultSpec res;

    // Filled in by sema.
    bool resolved  = false;   // `use` has been applied; guards the cycle check
    bool resolving = false;
    int  chain     = 0;       // how deep this block's longest chain of `use` runs
};

struct ReqFile
{
    std::string              native;    // the `native { }` bodies, pasted into the generated header
    std::vector<NativeBlock> natives;   // the same, one by one, for #line
    std::vector<ReqBlock>    blocks;
};

//-----------------------------------------------------------------------------
// The three passes
//-----------------------------------------------------------------------------

// dil_req_parser.cpp
ReqFile req_parse(const std::vector<Token>& toks, Diags& d);

// dil_req_sema.cpp -- `use` resolution, required fields, mangling collisions,
// interpolation names, and everything else that can be said before a line of
// C++ is written. False means the diagnostics say why.
struct ReqSemaOptions
{
    std::string dir;       // the directory the .req sits in, for `tls ca "..."`
    std::string file_ns;   // ReqEmitOptions::file_ns: a block may not take its name
};

bool req_analyze(ReqFile& f, Diags& d, const ReqSemaOptions& opt);

// The resolved file, printed back as a .req: `dilc --dump-req`.
std::string req_dump(const ReqFile& f);

// dil_req_emit.cpp
struct ReqEmitOptions
{
    std::string ns = "req";       // namespace for the generated classes
    std::string file_ns = "req";  // the nested namespace this file's own structs go in
    std::string header_name;      // "api.req.h", as the .cpp includes it
    std::string source_name;      // "app/api.req", for the banner and #line
    std::string cpp_name;         // the generated .cpp's path, for the #line after a native body
};

struct ReqOutput
{
    std::string header;
    std::string source;
};

ReqOutput req_emit(const ReqFile& f, const ReqEmitOptions& opt);

// The same file, as something a person can run: one named request per block in
// the .http format an editor executes, and the curl line that matches it.
// Written beside the generated code, never compiled into anything.
//
// A declared value is printed as the block wrote it, a required field as the
// {Name} placeholder it is, and anything that looks like a credential as
// <redacted> unless `secrets` says otherwise.
struct ReqHttpOptions
{
    std::string source_name;     // "app/api.req", for the banner
    bool        secrets = false; // --dump-secrets: print auth values as they are
};

struct ReqHttpOutput
{
    std::string http;   // <stem>.req.http
    std::string curl;   // <stem>.req.curl.sh
};

ReqHttpOutput req_emit_http(const ReqFile& f, const ReqHttpOptions& opt);

//-----------------------------------------------------------------------------
// The catalog: what a .dil is told about the requests its app declares
//-----------------------------------------------------------------------------
//
// `dilc <screen.dil> --requests api.req` parses and resolves each .req exactly
// as compiling it would, and hands the .dil front end the blocks by their id.
// That is what lets a `Request { request: "person"; Number: ... }` be checked
// where it is written rather than on the device: the field names, their types,
// the members of the mapped result, and whether the block can be sent at all.
//
// It is one more input to a compile, not an output: the .req's own C++ is
// written by its own dilc run, and this side only reads what that run will say.

struct ReqCatalogEntry
{
    const ReqBlock* block  = nullptr;
    std::string     header;    // "api.req.h", as the generated screen includes it
    std::string     ns;        // the namespace its classes went into, "req" by default
    std::string     source;    // "app/api.req", for a message
};

struct ReqCatalog
{
    // Kept alive here: the .req files the catalog points into.
    std::vector<std::shared_ptr<ReqFile>> files;
    std::vector<ReqCatalogEntry>          entries;

    const ReqCatalogEntry* find(const std::string& id) const;

    // Every id, for "did you mean".
    std::vector<std::string> ids() const;

    bool empty() const { return entries.empty(); }
};

// A field of a resolved block, by the name a .dil writes -- which is the
// setter's name, since that is the identifier the wire name was mangled into.
const ReqField* req_field_by_setter(const ReqBlock& b, const std::string& name);

// Every one of them, for "did you mean".
std::vector<std::string> req_field_names(const ReqBlock& b);

// What a .dil can read out of a result: the scalar members of a mapped object,
// and the one or two plain names the other forms carry. Empty when the result
// is one DIL cannot see into.
struct ReqResultRead
{
    std::string name;      // what the .dil writes after `result.`
    ReqType     type = ReqType::String;
    std::string cxx;       // the expression, relative to the Result: "value", "text", ...
    bool        member = false;   // read through DIL_REQ_GET off `value`
};

std::vector<ReqResultRead> req_result_reads(const ReqBlock& b);

} // namespace dilc
