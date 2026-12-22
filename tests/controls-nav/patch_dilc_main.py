"""Wire .nav into dilc main (compile_nav, --routes, --links)."""
import sys

p = sys.argv[1] if len(sys.argv) > 1 else 'dil/compiler/dil_main.cpp'
s = open(p, encoding='utf-8').read()


def rep(a, b):
    global s
    assert s.count(a) == 1, a[:80]
    s = s.replace(a, b, 1)


rep('#include "dil_lexer.h"\n', '#include "dil_lexer.h"\n#include "dil_nav.h"\n')

rep("""//   dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]
""", """//   dilc --registry <out.cpp> <input.dil>... [--namespace <ns>]
//   dilc <input.nav> -o <dir> [--namespace <ns>] [--links <a,b>]
//   dilc <input.dil> -o <dir> --routes <app.nav>...
""")

rep("""        "  --query-namespace <ns>   the namespace those .qry files were compiled into\\n"
        "                           (qry by default)\\n"
""", """        "  --query-namespace <ns>   the namespace those .qry files were compiled into\\n"
        "                           (qry by default)\\n"
        "  --routes <file.nav>      the routes this .dil may call and its Navigator serves\\n"
        "\\n"
        "  --links <a,b>            for a .nav: the app's link prefixes (dil_app LINKS),\\n"
        "                           what Nav.open() strips and <route>Url() builds\\n"
""")

rep("""//-----------------------------------------------------------------------------
// The requests a .dil is compiled against
//-----------------------------------------------------------------------------
""", """//-----------------------------------------------------------------------------
// .nav -- the routes an app declares
//-----------------------------------------------------------------------------
//
// A .nav is lowered to the text of a global (dil_nav_front.cpp) and that text
// goes through the .dil front end, as if a file beside the .nav had written
// it: <stem>.nav.dil, read from an overlay. Its output is <stem>.nav.h and
// <stem>.nav.cpp, in the UI's namespace.

std::string nav_virtual_path(const dilc::NavFile& f)
{
    return (fs::path(f.source).parent_path() / (f.stem + ".nav.dil")).generic_string();
}

int compile_nav(const std::string& input, const std::string& outdir, const std::string& emit_to,
                const std::string& ns, const std::vector<std::string>& links)
{
    std::shared_ptr<dilc::NavFile> nf;
    if (!dilc::nav_load(input, nf))
        return 1;
    const std::string vpath = nav_virtual_path(*nf);
    overlays()[overlay_key(vpath)] = dilc::nav_global_text(*nf, links);

    dilc::Diags           diags(input);
    dilc::File            file;
    std::vector<fs::path> stack;
    if (!load_file(fs::path(vpath), file, diags, stack, false))
        return diags.failed() ? report(diags) : 1;
    for (dilc::GlobalDecl& g : file.globals)
        g.routes = true;

    dilc::SemaOptions sopt;
    sopt.control_names = control_names();
    sopt.dil_names     = true;
    std::vector<dilc::Info> infos;
    if (!dilc::analyze(file, diags, sopt, infos))
        return report(diags);
    if (g_check_only)
        return 0;

    const std::string stem = nf->stem;
    dilc::EmitOptions opt;
    opt.ns          = ns;
    opt.header_name = stem + ".nav.h";
    opt.source_name = line_name(input);
    opt.cpp_name    = line_name((fs::path(outdir) / (stem + ".nav.cpp")).string());
    opt.header_path = line_name((fs::path(outdir) / (stem + ".nav.h")).string());
    opt.app_file    = false;
    const dilc::Output out = dilc::emit(file, infos, opt);

    if (!write_if_changed(fs::path(outdir) / (stem + ".nav.h"), out.header) ||
        !write_if_changed(fs::path(outdir) / (stem + ".nav.cpp"), out.source))
        return 1;
    if (!emit_to.empty())
    {
        write_if_changed(fs::path(emit_to) / (stem + ".nav.h"),   out.header);
        write_if_changed(fs::path(emit_to) / (stem + ".nav.cpp"), out.source);
    }
    return 0;
}

// `--routes app.nav`: each .nav's global joins the .dil being compiled, as an
// import would bring it (<stem>.nav.h included, nothing of it emitted here),
// and every Navigator the file writes is lowered against the tables.
bool add_routes(const std::vector<std::string>& files, dilc::File& file, dilc::Diags& diags,
                dilc::NavCatalog& cat)
{
    for (const std::string& input : files)
    {
        std::shared_ptr<dilc::NavFile> nf;
        if (!dilc::nav_load(input, nf))
            return false;
        if (cat.find(nf->name))
        {
            std::cerr << input << ": error: two .nav files declare `routes " << nf->name << "`\\n";
            return false;
        }
        cat.files.push_back(nf);
        const std::string vpath = nav_virtual_path(*nf);
        // The links only change what the .nav's own unit says; the global's
        // interface is the same without them.
        overlays()[overlay_key(vpath)] = dilc::nav_global_text(*nf, {});
        std::vector<fs::path> stack;
        const size_t          before = file.globals.size();
        if (!load_file(fs::path(vpath), file, diags, stack, true))
            return false;
        for (size_t i = before; i < file.globals.size(); ++i)
            file.globals[i].routes = true;
        const std::string header = nf->stem + ".nav.h";
        if (std::find(file.headers.begin(), file.headers.end(), header) == file.headers.end())
            file.headers.push_back(header);
    }
    return dilc::nav_lower(file, cat, diags);
}

//-----------------------------------------------------------------------------
// The requests a .dil is compiled against
//-----------------------------------------------------------------------------
""")

rep("""    std::vector<std::string> query_files;
    std::string              query_ns;
""", """    std::vector<std::string> query_files;
    std::string              query_ns;
    std::vector<std::string> route_files;
    std::vector<std::string> links;
""")

rep("""        else if (a == "--query-namespace") query_ns        = value("--query-namespace");
""", """        else if (a == "--query-namespace") query_ns        = value("--query-namespace");
        else if (a == "--routes")          route_files.push_back(value("--routes"));
        else if (a == "--links")
        {
            // myapp:,https://example.com/app -- comma separated, as dil_inbound.cmake writes it.
            std::string list = value("--links"), one;
            for (size_t k = 0; k <= list.size(); ++k)
            {
                if (k == list.size() || list[k] == ',')
                {
                    if (!one.empty())
                        links.push_back(one);
                    one.clear();
                }
                else
                {
                    one += list[k];
                }
            }
        }
""")

rep("""    const bool is_qry = inputs.size() == 1 && fs::path(inputs[0]).extension() == ".qry";
""", """    const bool is_qry = inputs.size() == 1 && fs::path(inputs[0]).extension() == ".qry";

    const bool is_nav = inputs.size() == 1 && fs::path(inputs[0]).extension() == ".nav";
    if (is_nav)
    {
        if (!registry.empty() || !extract_strings.empty() || compile_catalog ||
            !request_files.empty() || !query_files.empty() || !route_files.empty())
        {
            std::cerr << "dilc: a .nav is compiled on its own; --registry, --extract-strings, "
                         "--compile-catalog, --requests, --queries and --routes are about .dil\\n";
            return usage();
        }
        if (outdir.empty() && !g_check_only)
            return usage();
        return compile_nav(inputs[0], outdir, emit_to, ns.empty() ? "ui" : ns, links);
    }
""")

rep("""    if (!load_file(fs::path(input), file, diags, stack, false))
        return diags.failed() ? report(diags) : 1;

    sopt.control_names = control_names();
""", """    if (!load_file(fs::path(input), file, diags, stack, false))
        return diags.failed() ? report(diags) : 1;

    // The routes the app declares, for the app's own files: the controls
    // name none of them.
    dilc::NavCatalog routes;
    if (!route_files.empty() && !under_controls(fs::path(input)) &&
        !add_routes(route_files, file, diags, routes))
        return diags.failed() ? report(diags) : 1;

    sopt.control_names = control_names();
""")

open(p, 'w', encoding='utf-8', newline='').write(s)
print('ok')
