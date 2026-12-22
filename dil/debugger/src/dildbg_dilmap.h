// DILdbg's reading of the .dilmap files: the
// names dilc made up, in DIL's terms. Names only -- with no map, or a stale
// one, the C++ names show and nothing else changes.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace dildbg {

struct MapFunction
{
    std::string component;   // "CalcKey"
    std::string name;        // "area.onPressed", "sum()"
    std::string source;      // the .dil
    int         line = 0;
    std::map<std::string, std::string> locals;   // "l0_s" -> "s", "p_x" -> "x"
};

struct MapBinding
{
    std::string component;
    std::string name;        // "caption.text", "doubled"
};

class DilMap
{
public:
    void clear();
    // Every *.dilmap in `dir`. Returns how many components it named.
    int load_dir(const std::string& dir);
    bool empty() const { return functions_.empty() && components_.empty(); }

    // The function a frame is in, from its C++ name (any decoration).
    const MapFunction* function(const std::string& cxx_qualified) const;
    // A binding written at source:line, if one is.
    const MapBinding* binding(const std::string& source, int line) const;
    // "ui::CalcKey" -> "CalcKey"; "" when not a component of the map.
    std::string component(const std::string& cxx_class) const;
    // The .dil a component is declared in.
    std::string component_source(const std::string& name) const;
    // Every component's setter for a property, "ui::CalcKey::set_label" for
    // "CalcKey.label" -- what a breakpoint on a property change is set on.
    std::string setter(const std::string& component_dot_property) const;

private:
    std::map<std::string, MapFunction>                       functions_;   // "ui::CalcKey::h5_"
    std::map<std::pair<std::string, int>, MapBinding>        bindings_;    // (source, line)
    std::map<std::string, std::string>                       components_;  // "ui::CalcKey" -> "CalcKey"
    std::map<std::string, std::string>                       sources_;     // "CalcKey" -> the .dil
    std::map<std::string, std::string>                       cxx_of_;      // "CalcKey" -> "ui::CalcKey"
};

// "void __cdecl ui::CalcKey::flush(struct dil::Ctx const &, int)" ->
// "ui::CalcKey::flush": a frame's name without return type, calling
// convention, access and parameters.
std::string bare_function_name(const std::string& frame_name);

} // namespace dildbg
