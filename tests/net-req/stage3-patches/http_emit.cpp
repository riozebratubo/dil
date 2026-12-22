//-----------------------------------------------------------------------------
// The same file, as something a person can run
//-----------------------------------------------------------------------------
//
// Two more files beside the generated code, compiled into nothing: a .http an
// editor executes a block of at a time, and a shell script of curl lines. What
// they are for is the moment a request does not do what the .req says it
// should -- being able to fire exactly what the app fires, by hand, from the
// same declaration, without writing it out again.
//
// A declared value is printed as the block wrote it; a field the caller has to
// set is left as the {Name} the .req itself spells it with, which reads as a
// placeholder in both formats. A credential is <redacted> unless dilc was
// given --dump-secrets, because these files sit in the build directory and
// travel more easily than a .req does.

namespace {

// "https://x/y" and not "people/{Number}": whether a url stands on its own.
bool absolute_url(const std::string& url)
{
    const size_t at = url.find("://");
    if (at == std::string::npos || at == 0)
        return false;
    for (size_t i = 0; i < at; ++i)
    {
        const char c = url[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '+' || c == '-' || c == '.';
        if (!ok)
            return false;
    }
    return true;
}

// A JSON string literal, which is not quite a C++ one: a control character is
// \u0000 rather than \x00.
std::string json_quoted(const std::string& s)
{
    std::string out = "\"";
    for (char c : s)
    {
        switch (c)
        {
        case '"':  out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n";  break;
        case '\r': out += "\\r";  break;
        case '\t': out += "\\t";  break;
        default:
            if ((unsigned char)c < 0x20)
            {
                char buf[8];
                snprintf(buf, sizeof(buf), "\\u%04x", (unsigned char)c);
                out += buf;
            }
            else
                out += c;
            break;
        }
    }
    return out + "\"";
}

// Lower case, for looking at a name rather than reading it.
std::string lowered(const std::string& s)
{
    std::string out = s;
    for (char& c : out)
        if (c >= 'A' && c <= 'Z')
            c = (char)(c - 'A' + 'a');
    return out;
}

// What is not printed without --dump-secrets. Deliberately a little eager: a
// header called "X-Api-Key" and one called "Session-Token" are both worth
// keeping out of a file that lands in a build directory.
bool looks_secret(const std::string& name)
{
    static const char* const kWords[] = { "token",    "secret", "password", "passwd",
                                          "apikey",   "key",    "auth",     "credential",
                                          "session",  "cookie", "signature" };
    const std::string        n        = lowered(name);
    for (const char* w : kWords)
        if (n.find(w) != std::string::npos)
            return true;
    return false;
}

// A value as a .http or a curl line shows it.
std::string shown(const std::string& name, const std::string& value, bool secrets)
{
    if (secrets || value.empty() || !looks_secret(name))
        return value;
    return "<redacted>";
}

// 'a b' for a shell, with the one escape a single-quoted string needs.
std::string shell_quoted(const std::string& s)
{
    std::string out = "'";
    for (char c : s)
    {
        if (c == '\'')
            out += "'\\''";
        else
            out += c;
    }
    return out + "'";
}

// base + url, the way dil::net::Url::resolve will: an absolute url stands, and
// a relative one joins with exactly one slash between them.
std::string joined_url(const ReqBlock& b)
{
    const std::string url = b.url.set ? b.url.v : std::string();
    if (!b.base.set || url.empty() || absolute_url(url))
        return url;

    std::string base = b.base.v;
    while (!base.empty() && base.back() == '/')
        base.pop_back();
    return url[0] == '/' ? base + url : base + "/" + url;
}

// What a field is worth in a printed request: its default, or the {Name} that
// says the caller supplies it. `have` is false for a field that is simply left
// out when it was never set.
std::string field_value(const ReqField& f, bool secrets, bool& have)
{
    have = true;
    if (f.has_default)
        return shown(f.wire, f.def, secrets);
    if (f.omit)
    {
        have = false;   // `: null` -- not there unless the caller sets it
        return std::string();
    }
    return "{" + f.wire + "}";   // required, and the .req's own spelling for it
}

// The query string a block's `param get` fields come to, without the '?'.
std::string query_of(const ReqBlock& b, bool secrets)
{
    std::string q;
    auto        add = [&](const std::string& n, const std::string& v) {
        if (!q.empty())
            q += "&";
        q += n + "=" + v;
    };

    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Query)
            continue;
        if (f.type == ReqType::StringList)
        {
            if (f.def_list.empty())
                add(f.wire, "{" + f.wire + "}");
            for (const std::string& one : f.def_list)
                add(f.wire, shown(f.wire, one, secrets));
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            add(f.wire, v);
    }
    return q;
}

struct Printed
{
    std::string              name;    // a field's wire name
    std::string              value;
    const ReqField*          f = nullptr;
};

// The post params, flattened the way the runtime flattens them.
std::vector<Printed> post_of(const ReqBlock& b, bool secrets)
{
    std::vector<Printed> out;
    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Post)
            continue;
        if (f.type == ReqType::StringList)
        {
            if (f.def_list.empty())
                out.push_back({ f.wire, "{" + f.wire + "}", &f });
            for (const std::string& one : f.def_list)
                out.push_back({ f.wire, shown(f.wire, one, secrets), &f });
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            out.push_back({ f.wire, v, &f });
    }
    return out;
}

// The headers a block sends, auth first, exactly as build() orders them.
std::vector<Printed> headers_of(const ReqBlock& b, bool secrets, bool with_auth = true)
{
    std::vector<Printed> out;

    const ReqSettings& s = b.settings;
    if (with_auth && s.auth.set && s.auth.v == (int)ReqAuth::Bearer)
        out.push_back({ "Authorization",
                        "Bearer " + (secrets ? s.auth_a.v : std::string("<redacted>")), nullptr });
    else if (with_auth && s.auth.set)
        // "Basic <user> <password>", which is the form a REST client turns
        // into the header itself.
        out.push_back({ "Authorization",
                        secrets ? "Basic " + s.auth_a.v + " " + s.auth_b.v
                                : std::string("Basic <redacted> <redacted>"),
                        nullptr });

    for (const ReqField& f : b.fields)
    {
        if (f.place != ReqPlace::Header)
            continue;
        if (f.type == ReqType::StringList)
        {
            for (const std::string& one : f.def_list)
                out.push_back({ f.wire, shown(f.wire, one, secrets), &f });
            if (f.def_list.empty())
                out.push_back({ f.wire, "{" + f.wire + "}", &f });
            continue;
        }
        bool              have = false;
        const std::string v    = field_value(f, secrets, have);
        if (have)
            out.push_back({ f.wire, v, &f });
    }

    if (s.agent.set && !s.agent.v.empty())
        out.push_back({ "User-Agent", s.agent.v, nullptr });
    return out;
}

const char* kBoundary = "DilReqBoundary";

ReqBody body_of(const ReqBlock& b) { return b.body.set ? (ReqBody)b.body.v : ReqBody::Form; }

bool takes_body(const ReqBlock& b)
{
    const dil::net::Method m =
        (dil::net::Method)(b.verb.set ? b.verb.v : (int)dil::net::Method::Get);
    return m == dil::net::Method::Post || m == dil::net::Method::Put ||
           m == dil::net::Method::Patch;
}

// The JSON a `body json` sends, from the declared values.
std::string json_body(const std::vector<Printed>& post)
{
    std::string out = "{";
    std::string list_name;
    for (const Printed& p : post)
    {
        const bool is_list = p.f && p.f->type == ReqType::StringList;
        if (is_list)
        {
            if (list_name != p.name)
            {
                if (!list_name.empty())
                    out += "]";
                if (out.size() > 1)
                    out += ",";
                list_name = p.name;
                out += json_quoted(p.name) + ": [";
            }
            else
                out += ", ";
            out += json_quoted(p.value);
            continue;
        }
        if (!list_name.empty())
        {
            out += "]";
            list_name.clear();
        }
        if (out.size() > 1)
            out += ", ";
        out += json_quoted(p.name) + ": ";
        const bool bare = p.f && (p.f->type == ReqType::Int || p.f->type == ReqType::Real ||
                                  p.f->type == ReqType::Bool) &&
                          p.f->has_default;
        out += bare ? p.value : json_quoted(p.value);
    }
    if (!list_name.empty())
        out += "]";
    return out + "}";
}

//-- the .http file -----------------------------------------------------------

void http_block(std::ostringstream& o, const ReqBlock& b, bool secrets)
{
    o << "\n### " << b.name << "   -- id " << b.id << "\n";

    if (!b.url.set)
    {
        o << "# " << b.name << " declares no url: it is a block other blocks reuse,\n"
          << "# and there is nothing to send.\n";
        return;
    }

    const int         m     = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;
    const std::string query = query_of(b, secrets);

    o << req_method_name(m) << " " << joined_url(b);
    if (!query.empty())
        o << "?" << query;
    o << "\n";

    for (const Printed& h : headers_of(b, secrets))
        o << h.name << ": " << h.value << "\n";

    if (!takes_body(b))
    {
        if (b.result == ReqResult::File)
            o << "# the answer goes to " << b.res.file_dir << "/" << b.res.file_name << "\n";
        return;
    }

    const std::vector<Printed> post = post_of(b, secrets);

    switch (body_of(b))
    {
    case ReqBody::Form:
    {
        o << "Content-Type: application/x-www-form-urlencoded\n\n";
        for (size_t i = 0; i < post.size(); ++i)
            o << (i ? "&" : "") << post[i].name << "=" << post[i].value;
        o << "\n";
        break;
    }

    case ReqBody::Json:
        o << "Content-Type: application/json\n\n" << json_body(post) << "\n";
        break;

    case ReqBody::Multipart:
        o << "Content-Type: multipart/form-data; boundary=" << kBoundary << "\n\n";
        for (const Printed& p : post)
        {
            o << "--" << kBoundary << "\n";
            if (p.f && p.f->type == ReqType::File)
            {
                o << "Content-Disposition: form-data; name=\"" << p.name << "\"; filename=\""
                  << p.name << "\"\n";
                if (p.f && !p.f->ctype.empty())
                    o << "Content-Type: " << p.f->ctype << "\n";
                o << "\n< " << p.value << "\n";
            }
            else
                o << "Content-Disposition: form-data; name=\"" << p.name << "\"\n\n"
                  << p.value << "\n";
        }
        o << "--" << kBoundary << "--\n";
        break;

    case ReqBody::Raw:
        o << "Content-Type: " << (b.body_type.set ? b.body_type.v : std::string("text/plain; charset=utf-8"))
          << "\n\n"
          << (b.body_text.set ? b.body_text.v : std::string()) << "\n";
        break;

    case ReqBody::File:
        if (b.body_type.set)
            o << "Content-Type: " << b.body_type.v << "\n";
        o << "\n< " << (b.body_text.set ? b.body_text.v : std::string()) << "\n";
        break;
    }

    if (b.result == ReqResult::File)
        o << "\n# the answer goes to " << b.res.file_dir << "/" << b.res.file_name << "\n";
}

//-- the curl file ------------------------------------------------------------

void curl_block(std::ostringstream& o, const ReqBlock& b, bool secrets)
{
    o << "\n# " << b.name << " -- id " << b.id << "\n";

    if (!b.url.set)
    {
        o << "# (no url: a block other blocks reuse)\n";
        return;
    }

    const int         m     = b.verb.set ? b.verb.v : (int)dil::net::Method::Get;
    const std::string query = query_of(b, secrets);

    std::string url = joined_url(b);
    if (!query.empty())
        url += "?" + query;

    std::vector<std::string> args;
    args.push_back("-X " + std::string(req_method_name(m)));
    args.push_back(shell_quoted(url));

    // curl does basic auth itself with -u, so the header is left out of the
    // list when that is what the block declared.
    const ReqSettings& s        = b.settings;
    const bool         use_dash_u = s.auth.set && s.auth.v == (int)ReqAuth::Basic;

    for (const Printed& h : headers_of(b, secrets, !use_dash_u))
        args.push_back("-H " + shell_quoted(h.name + ": " + h.value));

    if (s.connect_ms.set && s.connect_ms.v > 0)
        args.push_back("--connect-timeout " + std::to_string((s.connect_ms.v + 999) / 1000));
    if (s.retry.set && s.retry.v > 0)
        args.push_back("--retry " + std::to_string(s.retry.v));
    if (s.redirects.set && s.redirects.v == 0)
        args.push_back("--max-redirs 0");
    else
        args.push_back("-L");
    if (s.proxy.set && !s.proxy.v.empty())
        args.push_back("-x " + shell_quoted(s.proxy.v));
    if (s.ca_from.set)
        args.push_back("--cacert " + shell_quoted(s.ca_from.v));
    if (!s.pins.empty())
        args.push_back("--pinnedpubkey " + shell_quoted(s.pins.front()));
    if (use_dash_u)
        args.push_back("-u " +
                       shell_quoted(secrets ? s.auth_a.v + ":" + s.auth_b.v
                                            : std::string("<redacted>:<redacted>")));

    if (takes_body(b))
    {
        const std::vector<Printed> post = post_of(b, secrets);
        switch (body_of(b))
        {
        case ReqBody::Form:
            for (const Printed& p : post)
                args.push_back("--data-urlencode " + shell_quoted(p.name + "=" + p.value));
            break;

        case ReqBody::Json:
            args.push_back("-H " + shell_quoted("Content-Type: application/json"));
            args.push_back("--data " + shell_quoted(json_body(post)));
            break;

        case ReqBody::Multipart:
            for (const Printed& p : post)
                args.push_back("-F " +
                               shell_quoted(p.f && p.f->type == ReqType::File
                                                ? p.name + "=@" + p.value +
                                                      (p.f->ctype.empty()
                                                           ? std::string()
                                                           : ";type=" + p.f->ctype)
                                                : p.name + "=" + p.value));
            break;

        case ReqBody::Raw:
            args.push_back("-H " + shell_quoted("Content-Type: " +
                                                (b.body_type.set ? b.body_type.v
                                                                 : "text/plain; charset=utf-8")));
            args.push_back("--data " + shell_quoted(b.body_text.set ? b.body_text.v
                                                                    : std::string()));
            break;

        case ReqBody::File:
            if (b.body_type.set)
                args.push_back("-H " + shell_quoted("Content-Type: " + b.body_type.v));
            args.push_back("--data-binary " +
                           shell_quoted("@" + (b.body_text.set ? b.body_text.v : std::string())));
            break;
        }
    }

    if (b.result == ReqResult::File)
        args.push_back("-o " + shell_quoted(b.res.file_dir + "/" + b.res.file_name));

    o << "curl -sS";
    for (size_t i = 0; i < args.size(); ++i)
        o << " \\\n     " << args[i];
    o << "\n";
}

} // namespace

ReqHttpOutput req_emit_http(const ReqFile& f, const ReqHttpOptions& opt)
{
    ReqHttpOutput      out;
    std::ostringstream http, curl;

    const char* const secrets_note =
        opt.secrets ? "# Values are printed as the .req declares them, --dump-secrets and all.\n"
                    : "# A credential prints as <redacted>; dilc --dump-secrets prints it.\n";

    http << "# Generated by dilc from " << opt.source_name << " -- do not edit.\n"
         << "#\n"
         << "# One request per block, in the format the VS Code REST client and the\n"
         << "# JetBrains HTTP client run: put the cursor in a block and send it. A {Name}\n"
         << "# is a field the caller sets and the .req declares no default for.\n"
         << secrets_note;

    curl << "#!/bin/sh\n"
         << "# Generated by dilc from " << opt.source_name << " -- do not edit.\n"
         << "#\n"
         << "# The same requests as one curl line each: what the app sends, by hand.\n"
         << secrets_note;

    for (const ReqBlock& b : f.blocks)
    {
        http_block(http, b, opt.secrets);
        curl_block(curl, b, opt.secrets);
    }

    out.http = http.str();
    out.curl = curl.str();
    return out;
}
