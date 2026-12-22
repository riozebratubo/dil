import re
p = r'dil\compiler\dil_qry_emit.cpp'
s = open(p, newline='').read()
crlf = '\r\n' in s
s = s.replace('\r\n', '\n')

a = s.index('    // run(), run_async() and the rest of how a query is started')
b = s.index('    //-- the header ---')
new = open(r'tests\qry-core\stage4_run_forms.txt').read()
s = s[:a] + new + s[b:]

# run_params over inst_param
a = s.index('    static std::string run_params(const QryQuery& q)')
b = s.index('    // `connection: per_thread`: the Database')
s = s[:a] + '''    static std::string run_params(const QryQuery& q)
    {
        const std::string p  = "::dil::sql::Database& db";
        const std::string ip = inst_param(q);
        return ip.empty() ? p : p + ", " + ip;
    }

''' + s[b:]

# class_decl: the declarations of run() become run_forms()
marker = '        o << "    // Runs on `db`, on the calling thread. Every way it can fail is in the\\n"\n             "    // Outcome; nothing throws.\\n";\n        if (has_instance(q))'
i = s.index(marker)
j = s.index('        if (!q.props.empty())\n        {\n            o << "\\nprivate:', i)
s = s[:i] + '        run_forms(o, q);\n\n' + s[j:]

if crlf:
    s = s.replace('\n', '\r\n')
open(p, 'w', newline='').write(s)
print('ok')
