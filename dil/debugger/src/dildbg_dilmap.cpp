// DILdbg's reading of the .dilmap files -- see dildbg_dilmap.h.
#include "dil/debugger/src/dildbg_dilmap.h"

#include "dil/debugger/src/dildbg_text.h"
#include "dil/json/dil_json.h"

#include <filesystem>

namespace fs = std::filesystem;

namespace dildbg {

void DilMap::clear()
{
    functions_.clear();
    bindings_.clear();
    components_.clear();
    sources_.clear();
    cxx_of_.clear();
}

int DilMap::load_dir(const std::string& dir)
{
    int             n = 0;
    std::error_code ec;
    for (fs::directory_iterator it(fs::u8path(dir), ec), end; !ec && it != end; it.increment(ec))
    {
        const std::string p = it->path().u8string();
        if (extension(p) != "dilmap")
            continue;
        std::string text;
        if (!read_file(p, text))
            continue;
        dil::json::Value m;
        if (!dil::json::parse(text, m))
            continue;
        const std::string source = norm_path(m["source"].to_string());
        for (const auto& c : m["components"])
        {
            const std::string comp = c["name"].to_string();
            const std::string cxx  = c["cxx"].to_string();
            components_[cxx] = comp;
            sources_[comp]   = source;
            cxx_of_[comp]    = cxx;
            ++n;
            for (const auto& h : c["handlers"])
            {
                MapFunction f;
                f.component = comp;
                f.name      = h["name"].to_string();
                f.source    = source;
                f.line      = (int)h["line"].to_int();
                for (const auto& l : h["locals"])
                    f.locals[l["cxx"].to_string()] = l["name"].to_string();
                functions_[h["cxx"].to_string()] = f;
            }
            for (const auto& fn : c["functions"])
            {
                MapFunction f;
                f.component = comp;
                f.name      = fn["name"].to_string() + "()";
                f.source    = source;
                f.line      = (int)fn["line"].to_int();
                for (const auto& l : fn["locals"])
                    f.locals[l["cxx"].to_string()] = l["name"].to_string();
                functions_[fn["cxx"].to_string()] = f;
            }
            for (const auto& b : c["bindings"])
            {
                MapBinding mb;
                mb.component = comp;
                mb.name      = b["name"].to_string();
                bindings_[{ source, (int)b["line"].to_int() }] = mb;
            }
        }
    }
    return n;
}

const MapFunction* DilMap::function(const std::string& cxx_qualified) const
{
    auto it = functions_.find(cxx_qualified);
    if (it != functions_.end())
        return &it->second;
    // A frame name may lack the namespace (an MSVC PDB keeps it; DWARF too, but
    // be lenient): match on the tail.
    for (const auto& kv : functions_)
    {
        const std::string& k = kv.first;
        if (k.size() > cxx_qualified.size() && k.compare(k.size() - cxx_qualified.size(), std::string::npos,
                                                         cxx_qualified) == 0 &&
            k[k.size() - cxx_qualified.size() - 1] == ':')
            return &kv.second;
    }
    return nullptr;
}

const MapBinding* DilMap::binding(const std::string& source, int line) const
{
    auto it = bindings_.find({ norm_path(source), line });
    return it == bindings_.end() ? nullptr : &it->second;
}

std::string DilMap::component(const std::string& cxx_class) const
{
    auto it = components_.find(cxx_class);
    return it == components_.end() ? std::string() : it->second;
}

std::string DilMap::component_source(const std::string& name) const
{
    auto it = sources_.find(name);
    return it == sources_.end() ? std::string() : it->second;
}

std::string DilMap::setter(const std::string& component_dot_property) const
{
    const size_t dot = component_dot_property.find('.');
    if (dot == std::string::npos)
        return std::string();
    const std::string comp = component_dot_property.substr(0, dot);
    const std::string prop = component_dot_property.substr(dot + 1);
    auto it = cxx_of_.find(comp);
    const std::string cls = it == cxx_of_.end() ? "ui::" + comp : it->second;
    return cls + "::set_" + prop;
}

std::string bare_function_name(const std::string& frame_name)
{
    std::string s = frame_name;
    // Parameters: the last top-level "(...)" -- "operator()" keeps its own.
    int depth = 0;
    for (size_t i = s.size(); i-- > 0;)
    {
        const char c = s[i];
        if (c == ')')
            ++depth;
        else if (c == '(')
        {
            --depth;
            if (depth == 0)
            {
                if (i >= 8 && s.compare(i - 8, 8, "operator") == 0)
                    continue;
                s = s.substr(0, i);
                break;
            }
        }
    }
    // Return type, calling convention, access: what is before the last space
    // outside template brackets.
    int    angle = 0;
    size_t cut   = std::string::npos;
    for (size_t i = 0; i < s.size(); ++i)
    {
        if (s[i] == '<')
            ++angle;
        else if (s[i] == '>')
            --angle;
        else if (s[i] == ' ' && angle == 0)
            cut = i;
    }
    if (cut != std::string::npos)
        s = s.substr(cut + 1);
    while (!s.empty() && (s[0] == '*' || s[0] == '&'))
        s.erase(0, 1);
    return s;
}

} // namespace dildbg
