p = r'dil\compiler\dil_main.cpp'
s = open(p, newline='').read()
crlf = '\r\n' in s
s = s.replace('\r\n', '\n')


def rep(old, new):
    global s
    assert old in s, old[:70]
    s = s.replace(old, new, 1)


rep('''        "       dilc --dump-qry <input.qry> [--with <other.qry>]...\\n"''',
    '''        "       dilc --dump-qry <input.qry> [--with <other.qry>]...\\n"
        "       dilc <input.dil> -o <outdir> --queries <app.qry>...\\n"''')

rep('''        "  --request-namespace <ns> the namespace those .req files were compiled into\\n"
        "                           (req by default), for the classes the screen calls\\n"''',
    '''        "  --request-namespace <ns> the namespace those .req files were compiled into\\n"
        "                           (req by default), for the classes the screen calls\\n"
        "  --queries <file.qry>     the queries this .dil's `Query` elements name;\\n"
        "                           repeatable, checked where they are written\\n"
        "  --query-namespace <ns>   the namespace those .qry files were compiled into\\n"
        "                           (qry by default)\\n"''')

rep('''int main(int argc, char** argv)
{
    std::vector<std::string> inputs;''',
    '''//-----------------------------------------------------------------------------
// The queries a .dil is compiled against
//-----------------------------------------------------------------------------
//
// `--queries app.qry` puts each .qry through the parse, resolve and check that
// compiling it does (each against the others' Databases, as the app's own build
// gives them), and keeps the blocks a `Query` can name by their id. As with
// --requests nothing is emitted from here, and warnings are left to the run that
// compiles the .qry -- they would be said again for every screen.

bool load_queries(const std::vector<std::string>& files, const std::string& ns,
                  dilc::QryCatalog& out)
{
    for (size_t i = 0; i < files.size(); ++i)
    {
        const std::string& input = files[i];
        std::string        src;
        if (!read_file(input, src))
        {
            std::cerr << "dilc: cannot read " << input << "\\n";
            return false;
        }

        dilc::Diags                    diags(input);
        const std::vector<dilc::Token> toks = dilc::lex(src, diags, /*multiline_strings*/ true);
        std::shared_ptr<dilc::QryFile> file(new dilc::QryFile(dilc::qry_parse(toks, diags)));
        if (diags.failed())
        {
            report(diags);
            return false;
        }

        dilc::QrySemaOptions sopt;
        sopt.file = fs::path(input).generic_string();
        sopt.dir  = fs::path(input).parent_path().generic_string();
        for (size_t j = 0; j < files.size(); ++j)
        {
            if (j == i)
                continue;
            std::string text;
            if (!read_file(files[j], text))
            {
                std::cerr << "dilc: cannot read " << files[j] << "\\n";
                return false;
            }
            dilc::Diags                    wd(files[j]);
            const std::vector<dilc::Token> wt = dilc::lex(text, wd, true);
            std::shared_ptr<dilc::QryFile> wf(new dilc::QryFile(dilc::qry_parse(wt, wd)));
            if (wd.failed())
            {
                report(wd);
                return false;
            }
            sopt.context.push_back(wf);
            sopt.context_names.push_back(fs::path(files[j]).generic_string());
            sopt.context_dirs.push_back(fs::path(files[j]).parent_path().generic_string());
        }

        if (!dilc::qry_analyze(*file, diags, sopt) || !dilc::qry_check(*file, diags, sopt))
        {
            report(diags);
            return false;
        }

        const std::string stem = fs::path(input).stem().string();
        for (const dilc::QryQuery& q : file->queries)
        {
            if (!q.has_query || !q.db)
                continue;
            dilc::QryCatalogEntry e;
            e.q      = &q;
            e.db     = q.db;
            e.header = stem + ".qry.h";
            e.ns     = ns;
            e.source = fs::path(input).generic_string();
            if (const dilc::QryCatalogEntry* seen = out.find(q.final_id))
            {
                std::cerr << input << ": error: two queries have the id '" << q.final_id
                          << "'; the other is in " << seen->source << "\\n";
                return false;
            }
            out.entries.push_back(e);
        }
        out.files.push_back(file);
    }
    return true;
}

int main(int argc, char** argv)
{
    std::vector<std::string> inputs;''')

rep('''    std::string              request_ns;
''', '''    std::string              request_ns;
    std::vector<std::string> query_files;
    std::string              query_ns;
''')

rep('''        else if (a == "--request-namespace") request_ns     = value("--request-namespace");''',
    '''        else if (a == "--request-namespace") request_ns     = value("--request-namespace");
        else if (a == "--queries")         query_files.push_back(value("--queries"));
        else if (a == "--query-namespace") query_ns        = value("--query-namespace");''')

rep('''        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty())
        {
            std::cerr << "dilc: a .qry is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog and --requests are about .dil\\n";''',
    '''        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty())
        {
            std::cerr << "dilc: a .qry is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests and --queries are about .dil\\n";''')

rep('''        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty())
        {
            std::cerr << "dilc: a .req is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog and --requests are about .dil\\n";''',
    '''        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty())
        {
            std::cerr << "dilc: a .req is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests and --queries are about .dil\\n";''')

rep('''    sopt.requests = &requests;
''', '''    sopt.requests = &requests;

    // ...and the queries a `Query` element may name, the same way.
    dilc::QryCatalog queries;
    if (!query_files.empty() &&
        !load_queries(query_files, query_ns.empty() ? "qry" : query_ns, queries))
        return 1;
    sopt.queries = &queries;
''')

rep('''    opt.requests    = &requests;''', '''    opt.requests    = &requests;
    opt.queries     = &queries;''')

if crlf:
    s = s.replace('\n', '\r\n')
open(p, 'w', newline='').write(s)
print('ok')
