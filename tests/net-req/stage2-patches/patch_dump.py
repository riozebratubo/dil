import io

p = 'dil/compiler/dil_req_sema.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''        switch (b.result)
        {
        case ReqResult::None:  break;
        case ReqResult::Text:  o << "    result string\\n";    break;
        case ReqResult::Bytes: o << "    result bytearray\\n"; break;
        }

        o << "}\\n";'''

new = '''        switch (b.result)
        {
        case ReqResult::None:  break;
        case ReqResult::Text:  o << "    result string\\n";      break;
        case ReqResult::Bytes: o << "    result bytearray\\n";   break;
        case ReqResult::Json:  o << "    result json object\\n"; break;

        case ReqResult::JsonObject:
            o << "    result json object {\\n";
            dump_map(o, b.res.native, b.res.cxx, b.res.members, 2);
            o << "    }\\n";
            break;

        case ReqResult::JsonArray:
        case ReqResult::JsonModel:
            o << "    result json array";
            if (b.res.has_path)
                o << " path " << quoted(b.res.path);
            if (b.result == ReqResult::JsonModel)
                o << " into model " << quoted(b.res.model);
            if (!b.res.key.empty())
                o << " key " << quoted(b.res.key);
            o << " {\\n";
            dump_map(o, b.res.native, b.res.cxx, b.res.members, 2);
            o << "    }\\n";
            break;
        }

        o << "}\\n";'''
assert old in s
s = s.replace(old, new, 1)

# the helper, beside quoted()
old = '''std::string quoted(const std::string& s)
{'''
new = '''void dump_map(std::ostringstream& o, bool native, const std::string& cxx,
              const std::vector<ReqMember>& members, int depth);

std::string quoted(const std::string& s)
{'''
assert old in s
s = s.replace(old, new, 1)

old = '''} // namespace

bool req_analyze(ReqFile& f, Diags& d, const ReqSemaOptions& opt)'''
new = '''// A mapped type, as the .req would have written it once `path` has been
// filled in and `use` applied.
void dump_map(std::ostringstream& o, bool native, const std::string& cxx,
              const std::vector<ReqMember>& members, int depth)
{
    const std::string pad(depth * 4, ' ');

    o << pad << "type " << (native ? "native " : "") << quoted(cxx) << "\\n";

    for (const ReqMember& m : members)
    {
        o << pad << "member " << req_member_kind_name(m.kind);
        if (!m.cxx.empty())
            o << "<" << m.cxx << ">";
        o << " " << quoted(m.name) << " path " << quoted(m.path);
        if (m.omit)
            o << ": null";
        else if (m.has_default)
            o << ": " << (m.kind == ReqMemberKind::String ? quoted(m.def) : m.def);
        else if (m.kind != ReqMemberKind::Object && m.kind != ReqMemberKind::ObjectList)
            o << "   // required";
        if (m.kind == ReqMemberKind::Object || m.kind == ReqMemberKind::ObjectList)
        {
            o << " {\\n";
            dump_map(o, m.native, m.cxx, m.members, depth + 1);
            o << pad << "}";
        }
        o << "\\n";
    }
}

} // namespace

bool req_analyze(ReqFile& f, Diags& d, const ReqSemaOptions& opt)'''
assert old in s
s = s.replace(old, new, 1)

io.open(p, 'w', encoding='utf-8', newline='').write(s)
print('dump patched')
