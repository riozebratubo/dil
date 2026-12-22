# `result.age` is an int64_t in the mapped class and an int in DIL; `score` is
# a double there and a float here. Cast in the generated read rather than
# leaving the app's compiler to warn about narrowing in code nobody wrote.
#
# ...and a .req's warnings belong to the run that compiles it, not to every
# .dil compiled against it.
import io
import sys

p = 'dil/compiler/dil_emit.cpp'
s = io.open(p, encoding='utf-8').read()

old = '''        for (const ReqResultRead& x : req_result_reads(*el.req->block))
            if (x.name == name)
                return x.member ? "DIL_REQ_GET(" + r + ".value, " + x.cxx + ")"
                                : "(" + r + "." + x.cxx + ")";
        return r;'''
new = '''        for (const ReqResultRead& x : req_result_reads(*el.req->block))
            if (x.name == name)
            {
                // The mapped class holds an int64_t and a double where DIL has
                // an int and a real, so the narrowing is written out here
                // rather than left to warn in code nobody wrote.
                const char* cast = x.type == ReqType::Int    ? "(int)"
                                   : x.type == ReqType::Real ? "(float)"
                                   : x.type == ReqType::Bool ? "(bool)"
                                                             : "";
                const std::string read = x.member
                                             ? "DIL_REQ_GET(" + r + ".value, " + x.cxx + ")"
                                             : r + "." + x.cxx;
                return "(" + std::string(cast) + "(" + read + "))";
            }
        return r;'''
assert old in s, 'the result read is not where it was'
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8').write(s)

p = 'dil/compiler/dil_main.cpp'
s = io.open(p, encoding='utf-8').read()
old = '''        if (!dilc::req_analyze(*file, diags, sopt))
        {
            report(diags);
            return false;
        }
        report_warnings(diags);
'''
new = '''        if (!dilc::req_analyze(*file, diags, sopt))
        {
            report(diags);
            return false;
        }
        // Not report_warnings(): a .req's warnings belong to the run that
        // compiles it, and printing them again for every .dil compiled against
        // it would say the same thing once per screen.
'''
assert old in s, 'load_requests is not where it was'
s = s.replace(old, new, 1)
io.open(p, 'w', encoding='utf-8').write(s)

sys.stdout.write('patched\n')
