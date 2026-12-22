// qt2dil - the pipeline; see qt2dil_convert.h.
#include "qt2dil_convert.h"

#include <algorithm>
#include <iostream>

#include "qt2dil_bridge.h"
#include "qt2dil_project.h"
#include "qt2dil_qml.h"
#include "qt2dil_rewrite.h"
#include "qt2dil_ts.h"

namespace qt2dil {

namespace {

bool is_font(const std::string& f)
{
    const std::string l = lower(f);
    return ends_with(l, ".ttf") || ends_with(l, ".otf") || ends_with(l, ".ttc");
}

} // namespace

int run_conversion(const Options& opt, Report& rep)
{
    std::error_code ec;
    fs::create_directories(opt.out_dir, ec);

    Project p = read_project(opt, rep);
    load_surfaces(p, rep);
    if (opt.dump_surface)
    {
        dump_surfaces(p, std::cout);
        return 0;
    }
    const std::vector<std::string> keywords = report_modules(p, rep);

    SkeletonInput sk;
    sk.root_component = p.root_type;
    for (const std::string& k : keywords)
    {
        if (k == "SQL")
            sk.sql = true;
        else if (k == "PDFIUM")
            sk.pdfium = true;
        else if (k == "AUDIO")
            sk.audio = true;
    }

    // the C++ the app keeps, rewritten (or, with --cpp report, copied as written and audited)
    {
        const CxxResult cr = convert_cxx(p, opt, rep);
        sk.cpp_files       = cr.sources;
        if (cr.uses_sql)
        {
            write_text(opt.out_dir / "src" / "dil_compat_sql.h", compat_sql_header());
            rep.file("(generated sql)").dst = "src/dil_compat_sql.h";
        }
    }

    // translations: .ts -> .po, and the catalog C++ dilc compiles from it
    {
        const TsResult ts = convert_ts(p, opt, rep);
        for (const std::string& c : ts.catalog_cpp)
            sk.cpp_files.push_back(c);
        if (!ts.languages.empty())
        {
            std::string langs;
            for (const std::string& l : ts.languages)
                langs += (langs.empty() ? "" : ", ") + l;
            // DIL follows the system's language by default, as the Qt app
            // did with QLocale::system(): nothing to call, only a note of what is linked.
            sk.main_setup.push_back("// The system's language is followed (dil::i18n); catalogs linked: " + langs +
                                    ". dil::i18n::set_language(\"<code>\") here would fix one instead.");
        }
    }

    // what the QML reaches on the C++ side
    collect_qml_ids(p);
    const BridgeResult br = generate_bridge(p, opt, rep);
    std::map<std::string, std::string> extern_types = br.extern_types;
    for (const std::string& g : br.glue_files)
        sk.cpp_files.push_back(g);
    sk.main_includes = br.main_includes;
    sk.main_setup    = br.main_setup;
    sk.include_dirs.push_back("src");
    // the base each quoted include is found under, when it is not the includer's own directory or the root
    {
        std::set<std::string> bases, missing_seen;
        for (const std::string& f : p.cpp_files)
        {
            std::string text;
            if (!read_text(p.in_dir / f, text))
                continue;
            for (const std::string& line : split_lines(text))
            {
                const size_t h = line.find("#");
                const size_t q = line.find("include");
                const size_t b = line.find('"', q == std::string::npos ? 0 : q);
                if (h == std::string::npos || q == std::string::npos || b == std::string::npos)
                    continue;
                const size_t e = line.find('"', b + 1);
                if (e == std::string::npos)
                    continue;
                const std::string name = line.substr(b + 1, e - b - 1);
                std::error_code   ec;
                if (fs::exists(p.in_dir / fs::path(f).parent_path() / name, ec) || fs::exists(p.in_dir / name, ec))
                    continue;
                const std::string tail = "/" + gen(fs::path(name));
                bool              found = false;
                for (const std::string& g : p.cpp_files)
                    if (ends_with(g, tail))
                    {
                        const std::string base = g.substr(0, g.size() - tail.size());
                        if (!base.empty())
                            bases.insert(base);
                        found = true;
                        break;
                    }
                if (!found && missing_seen.insert(name).second && !(p.main.found && f == p.main.path))
                    rep.note("cxx-include", f, 0, "#include \"" + name + "\" is in no file of the project (a library outside it, or generated): not converted");
            }
        }
        for (const std::string& b : bases)
            sk.include_dirs.push_back(b);
    }
    for (const std::string& d : p.cmake.include_dirs)
    {
        std::error_code dec;
        if (d.empty() || d == "." || fs::path(d).is_absolute() || !fs::is_directory(opt.out_dir / d, dec))
            continue;
        if (std::find(sk.include_dirs.begin(), sk.include_dirs.end(), d) == sk.include_dirs.end())
            sk.include_dirs.push_back(d);
    }
    write_text(opt.out_dir / "src" / "dil_compat.h",
               compat_header(p.name.empty() ? "app" : p.name));
    rep.file("(generated)").dst = "src/dil_compat.h";

    // the QML
    const QmlResult qr = convert_qml(p, opt, rep, extern_types, br.renames);
    sk.dil_files = qr.dil_files;
    sk.icons     = qr.icon_dirs;
    if (!br.dil_file.empty())
        sk.dil_files.push_back(br.dil_file);
    for (const std::string& f : br.extra_dil_files)
        sk.dil_files.push_back(f);
    if (const QmlUnit* root = p.unit_by_type(p.root_type))
        sk.root_file_stem = fs::path(root->dst).stem().generic_string();

    // fonts: what main() registered, and any font file the QML named
    {
        std::set<std::string> seen;
        for (const std::string& f : p.main.fonts)
        {
            const std::string file = resolve_resource(p, f, p.main.path);
            if (file.empty())
            {
                rep.note("fonts", p.main.path, 0, "font '" + f + "' was not found in the project");
                continue;
            }
            std::string dst = "ui/" + file;
            for (const QrcEntry& e : p.qrc)
                if (e.file == file)
                {
                    dst = "ui/" + (e.res_path.empty() || e.res_path[0] != '/' ? e.res_path : e.res_path.substr(1));
                    break;
                }
            if (seen.insert(dst).second)
            {
                copy_file_to(p.in_dir / file, opt.out_dir / dst);
                sk.fonts.push_back(dst);
                rep.file(file).dst  = dst;
                rep.file(file).kind = "asset";
            }
        }
        for (const std::string& a : qr.assets)
            if (is_font(a) && seen.insert(a).second)
                sk.fonts.push_back(a);
    }

    write_skeleton(p, opt, sk, rep);

    const std::string app = p.display_name.empty() ? p.name : p.display_name;
    if (opt.report_md)
        write_text(opt.out_dir / "CONVERSION.md", rep.markdown(app, gen(opt.in_dir)));
    if (opt.report_json)
        write_text(opt.out_dir / "conversion.json", rep.json(app, gen(opt.in_dir)));
    return 0;
}

} // namespace qt2dil
