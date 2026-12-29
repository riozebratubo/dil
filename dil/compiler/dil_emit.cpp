#include "dil_emit.h"

#include "dil/dil_version.h"
#include "dil_cxx_literal.h"
#include "dil_cxx_names.h"
#include "dil_debug_lines.h"
#include "dil_svg.h"
#include "dil/runtime/dil_regex.h"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <cstdio>
#include <cstdlib>
#include <functional>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <unordered_map>

namespace dilc {
namespace {

//-----------------------------------------------------------------------------
// Small helpers
//-----------------------------------------------------------------------------

// The generated class a typed handle names: a component, or the class of an
// inline Component's copies, which is nested in the component it is written in.
std::string handle_cls(const Type& t)
{
    if (t.tmpl && t.owner)
        return t.owner->name + "::Rep" + std::to_string(t.tmpl->repeat_index);
    return t.name;
}

// "osy::ParamMeta" -> "osy_ParamMeta": a valid identifier, for the free
// namespace a native struct's field-changed flags live in (see field_flag()).
std::string sanitize_cxx_name(const std::string& cxx)
{
    std::string s = cxx;
    for (char& c : s)
        if (!std::isalnum((unsigned char)c) && c != '_')
            c = '_';
    return s;
}

// "osy::ParamMeta" -> ns="osy", bare="ParamMeta"; "Blob" -> ns="", bare="Blob".
// Splits a native struct's C++ type so its equality operator can be written
// in its own namespace (see Emitter::types()), where ADL will actually find it.
void split_cxx_ns(const std::string& cxx, std::string& ns, std::string& bare)
{
    const size_t p = cxx.rfind("::");
    if (p == std::string::npos)
    {
        ns.clear();
        bare = cxx;
    }
    else
    {
        ns   = cxx.substr(0, p);
        bare = cxx.substr(p + 2);
    }
}

// Which field of a row changed, as `dil::Model::changed()` and a Repeater's
// dil_row_changed_() take it: a bit, named `F_<field>`. A DIL-defined row
// struct has it as its own static member (`Row::F_field`); a native one
// (F5) is the app's C++ type, which dilc cannot add a member to, so its
// flags live in a free `dil_flags_<sanitized>` namespace generated beside it
// (see Emitter::types()) instead.
std::string field_flag(const StructDecl& st, const std::string& field_cxx)
{
    if (st.native)
        return "dil_flags_" + sanitize_cxx_name(st.cxx) + "::F_" + field_cxx;
    return st.cxx + "::F_" + field_cxx;
}

std::string cxx_type(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Void:   return "void";
    case TypeKind::Int:    return "int";
    case TypeKind::Real:   return "double";
    case TypeKind::Bool:   return "bool";
    case TypeKind::String: return "std::string";
    case TypeKind::Color:  return "dil::Color";
    case TypeKind::Enum:   return t.name;
    case TypeKind::Struct: return t.st ? t.st->cxx : t.name;
    case TypeKind::List:   return "std::vector<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">";
    case TypeKind::Map:    return "std::map<" + (t.key ? cxx_type(*t.key) : std::string("int")) +
                                  ", " + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">";
    case TypeKind::Model:  return "dil::Model<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    case TypeKind::Table:  return "dil::TableModel<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    case TypeKind::Tree:   return "dil::TreeModel<" + (t.elem ? cxx_type(*t.elem) : std::string("int")) + ">*";
    case TypeKind::Handle: return (t.comp || t.tmpl) ? "dil::Handle<" + handle_cls(t) + ">"
                                                     : std::string("dil::HandleRef");
    // An element named by its id is the item it contributes, and
    // nothing else: no lookup, no ownership, no generation to check.
    case TypeKind::Element: return "dil::Item*";
    case TypeKind::Native: return (t.nt ? t.nt->cls : std::string("void")) + "*";
    default:               return "int";
    }
}

// A model's row type, as C++ names it.
std::string row_cxx(const Type& model)
{
    return model.elem ? cxx_type(*model.elem) : std::string("int");
}

// How a property is taken by a setter or a function parameter.
std::string cxx_param(const Type& t)
{
    return type_is_heavy(t) ? "const " + cxx_type(t) + "&" : cxx_type(t);
}

// Whether reflection can carry a type: every type a .dil can write, enums,
// structs and lists included.
static bool reflected_in(const Type& t, std::vector<const StructDecl*>& open)
{
    switch (t.kind)
    {
    case TypeKind::Int:
    case TypeKind::Real:
    case TypeKind::Bool:
    case TypeKind::String:
    case TypeKind::Color:
    case TypeKind::Enum:   return true;
    // A struct is carried field by field, so it is only as far as each of
    // them is: one holding a map (or a list of handles) had its to_value
    // written against a conversion that does not exist, and the C++ did not
    // compile (review 2026-11-11d). Like a map, it is then left out.
    case TypeKind::Struct:
    {
        if (!t.st)
            return true;
        for (const StructDecl* s : open)
            if (s == t.st)
                return true;   // a struct holding a list of itself: decided by its other fields
        open.push_back(t.st);
        bool all = true;
        for (const FieldDecl& fd : t.st->fields)
            all = all && reflected_in(fd.type, open);
        open.pop_back();
        return all;
    }
    case TypeKind::List:   return t.elem && reflected_in(*t.elem, open);   // not a list of handles
    // A map is not reflected: it exists for a screen's own
    // point/pad bookkeeping, not for dil::test or the preview inspector, so
    // it stays out of scope on purpose -- falls to `default`.
    default:               return false;
    }
}

bool reflected(const Type& t)
{
    std::vector<const StructDecl*> open;
    return reflected_in(t, open);
}

// A type as part of a C++ name: list<Mood> is listof_Mood.
std::string mangle(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::List:   return "listof_" + (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Map:    return "mapof_" + (t.key ? mangle(*t.key) : std::string("x")) + "_" +
                                  (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Model:  return "modelof_" + (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Table:  return "tableof_" + (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Tree:   return "treeof_" + (t.elem ? mangle(*t.elem) : std::string("x"));
    case TypeKind::Enum:
    case TypeKind::Struct: return t.name;
    default:               return type_name(t);
    }
}

// What a new element of this type starts as, as a C++ expression.
std::string default_expr(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:  return "0";
    case TypeKind::Real: return "0.0";
    case TypeKind::Bool: return "false";
    case TypeKind::Enum:
        if (t.en && !t.en->items.empty())
            return t.name + "::" + t.en->items[0].name;
        return cxx_type(t) + "()";
    default:             return cxx_type(t) + "()";
    }
}

// The function describing an enum, a struct or a list, from inside dil_types_r;
// null for the primitives, which need no description.
std::string desc_fn(const Type& t)
{
    const bool described = t.kind == TypeKind::Enum || t.kind == TypeKind::Struct ||
                           t.kind == TypeKind::List;
    return described ? "&desc_" + mangle(t) : std::string("nullptr");
}

bool reflected_params(const std::vector<Param>& ps)
{
    for (const Param& p : ps)
        if (!reflected(p.type))
            return false;
    return true;
}

// What a member of this type starts as when nothing sets it. An enum starts at
// its first value, which need not be 0.
std::string default_init(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:  return " = 0";
    case TypeKind::Real: return " = 0.0";
    case TypeKind::Bool: return " = false";
    case TypeKind::Model: return " = nullptr";
    case TypeKind::Table: return " = nullptr";
    case TypeKind::Tree:  return " = nullptr";
    case TypeKind::Native: return " = nullptr";
    case TypeKind::Enum:
        return (t.en && !t.en->items.empty()) ? " = " + t.name + "::" + t.en->items[0].name
                                              : std::string("{}");
    default:             return "{}";
    }
}

// Reflection: the dil::ValueType for a DIL type, and the dil::Value accessor
// that reads one back.
std::string value_type(const Type& t)
{
    switch (t.kind)
    {
    case TypeKind::Int:    return "dil::ValueType::Int";
    case TypeKind::Real:   return "dil::ValueType::Real";
    case TypeKind::Bool:   return "dil::ValueType::Bool";
    case TypeKind::String: return "dil::ValueType::String";
    case TypeKind::Enum:   return "dil::ValueType::Enum";
    case TypeKind::Struct: return "dil::ValueType::Struct";
    case TypeKind::List:   return "dil::ValueType::List";
    default:               return "dil::ValueType::Color";
    }
}

// See dil_cxx_literal.h: escaped, and cut into pieces MSVC accepts.
std::string cxx_string(const std::string& s)
{
    return cxx_string_literal(s);
}

// A string as a value an expression can hold. A literal, unless the string
// has a NUL in it ("a\0b"): a literal would be read up to the NUL wherever it
// became a std::string, so that one is written with its length.
std::string cxx_text(const std::string& s)
{
    if (s.find('\0') == std::string::npos)
        return cxx_string_literal(s);
    return "std::string(" + cxx_string_literal(s) + ", " + std::to_string(s.size()) + ")";
}

std::string cxx_float(double v)
{
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.9g", v);

    // "%g" prints 40.0 as "40", and "40f" is not a float literal. Anything
    // without a '.' or an exponent needs one before the suffix goes on.
    std::string s = buf;
    if (s.find_first_of(".eEnif") == std::string::npos)
        s += ".0";
    return s + "f";
}

// A real of the .dil's own -- a literal, a property's value -- which is a C++
// double (dilc review 2026-10-28: it was a float, and an int divided came out
// wrong past 2^24). The fewest digits that read back as the same double.
std::string cxx_real(double v)
{
    char buf[64];
    for (int digits = 15; digits <= 17; ++digits)
    {
        std::snprintf(buf, sizeof(buf), "%.*g", digits, v);
        if (std::strtod(buf, nullptr) == v)
            break;
    }
    std::string s = buf;
    if (s.find_first_of(".eEnif") == std::string::npos)
        s += ".0";
    return s;
}

std::string cxx_int(double v)
{
    // Sema keeps an int literal in int range; a value past what a long long
    // holds would be undefined to cast, so it is clamped rather than trusted.
    if (v >= 9.2e18)  v = 9.2e18;
    if (v <= -9.2e18) v = -9.2e18;
    // INT_MIN written as it is would be -(2147483648), a long (E1-17).
    if (v == -2147483648.0)
        return "(-2147483647 - 1)";
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%lld", (long long)v);
    return buf;
}

std::string cxx_color(unsigned v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "dil::Color(0x%08Xu)", v);
    return buf;
}

std::string hex64(uint64_t v)
{
    char buf[32];
    std::snprintf(buf, sizeof(buf), "0x%016llXull", (unsigned long long)v);
    return buf;
}

std::string align_enum(const std::string& s)
{
    if (s == "center")  return "dil::Align::Center";
    if (s == "end")     return "dil::Align::End";
    if (s == "stretch") return "dil::Align::Stretch";
    if (s == "justify") return "dil::Align::Justify";
    return "dil::Align::Start";
}

std::string fill_enum(const std::string& s)
{
    if (s == "PreserveAspectFit")  return "dil::FillMode::PreserveAspectFit";
    if (s == "PreserveAspectCrop") return "dil::FillMode::PreserveAspectCrop";
    if (s == "Tile")               return "dil::FillMode::Tile";
    if (s == "TileVertically")     return "dil::FillMode::TileVertically";
    if (s == "TileHorizontally")   return "dil::FillMode::TileHorizontally";
    if (s == "Pad")                return "dil::FillMode::Pad";
    return "dil::FillMode::Stretch";
}

std::string tile_enum(const std::string& s)
{
    return s == "Repeat" ? "dil::BorderImage::TileMode::Repeat"
         : s == "Round"  ? "dil::BorderImage::TileMode::Round"
                         : "dil::BorderImage::TileMode::Stretch";
}

// An attached element wired by name in element_defaults(), rather than by the
// generic attach_to() a scroll bar goes through. Everything here is a value on
// the element it was written in -- a gradient's stops, a transform's steps, a
// shape's paths -- and none of it is an item.
bool attached_by_hand(const std::string& at)
{
    return at == "header" || at == "footer" || at == "highlight" ||
           at == "validator" || at == "transform" || at == "gradient" ||
           at == "gradientStop" || at == "shapePath" || at == "pathStep" ||
           at == "shaderEffect" || at == "animation" || at == "behavior" ||
           at == "states" || at == "stateItem" || at == "groups" || at == "path" || at == "pathMark" ||
           at == "pathIgnored" || at == "fillGradient" || at == "mesh" || at == "layer.effect" ||
           at == "objectItem" || at == "barpart";
}

// An animation element, and the one at the top of a group, which is what
// the component ticks.
bool is_anim_elem(const Element& e)
{
    return e.attached_as == "animation";
}

bool anim_top(const Element& e)
{
    // A positioner's transition is not ticked: the positioner plays it.
    return is_anim_elem(e) && !e.pseudo && !e.view_role &&
           !(e.parent && (is_anim_elem(*e.parent) || e.parent->attached_as == "behavior"));
}

// The positioner a transition, or an animation inside one, belongs to.
const Element* view_owner(const Element& e)
{
    if (e.view_role)
        return e.parent;
    return e.view_top ? e.view_top->parent : nullptr;
}

// Whether a positioner has transitions, and whether any of their values reads
// ViewTransition.* -- which the setup function then sets.
bool has_view_setup(const Info& info, const Element& pos)
{
    for (const Element* e : info.elements)
        if (view_owner(*e) == &pos)
            for (const Assignment& a : e->props)
                if (a.per_item)
                    return true;
    return false;
}

bool any_anim_elem(const Info& info)
{
    for (const Element* e : info.elements)
        if (is_anim_elem(*e) && !e->owning_repeat && !e->pseudo)
            return true;
    return false;
}

// The spec a property's setter moves it by. Given before the component's first
// recompute (dil_settled_ still false) -- what its holder binds it to, set as
// the instance is made -- the value is a jump: it is the property's first, as
// dil_anim.h has it ("nothing animates into the first frame"), not a change
// from the default the constructor seeded the animation with. A repeater's new
// copy eased from that default instead: an app's task buttons slid in from the
// row's start each time a bar's rows were made anew (2026-12-06). Changes
// after it, Component.onCompleted's too, animate as before.
std::string first_value_jumps(const Info& info, const std::string& spec)
{
    if (!any_anim_elem(info))
        return spec;   // no dil_settled_ here
    return "dil_settled_ ? " + spec + " : dil::AnimSpec{}";
}

std::string anim_id(const Element& e, size_t i)
{
    return std::to_string(e.index) + "_" + std::to_string(i) + "_";
}

std::string cap_enum(const std::string& s)
{
    if (s == "Square") return "dil::Cap::Square";
    if (s == "Round")  return "dil::Cap::Round";
    return "dil::Cap::Flat";
}

std::string join_enum(const std::string& s)
{
    if (s == "Bevel") return "dil::Join::Bevel";
    if (s == "Round") return "dil::Join::Round";
    return "dil::Join::Miter";
}

std::string rule_enum(const std::string& s)
{
    return s == "Winding" ? "dil::FillRule::Winding" : "dil::FillRule::OddEven";
}

// What a path element sets `kind` to. PathMove and the rest are one struct at
// run time, so this is the only thing that tells them apart.
std::string path_step_kind(const std::string& kind)
{
    if (kind == "PathMove")  return "dil::PathStep::Kind::Move";
    if (kind == "PathQuad")  return "dil::PathStep::Kind::Quad";
    if (kind == "PathCubic") return "dil::PathStep::Kind::Cubic";
    if (kind == "PathArc")   return "dil::PathStep::Kind::Arc";
    if (kind == "PathSvg")   return "dil::PathStep::Kind::Svg";
    if (kind == "PathLine" || kind == "PathMove") return "dil::PathStep::Kind::Line";
    return "dil::PathStep::Kind::Ext";
}

// The function an extended path element is added by (PathStep::ext), or empty for
// the six the runtime knows itself. Written only where the element is, so an
// app links only the ones its screens use.
std::string path_step_ext(const std::string& kind)
{
    if (kind == "PathAngleArc")  return "&dil::path_step_angle_arc";
    if (kind == "PathRectangle") return "&dil::path_step_rectangle";
    if (kind == "PathPolyline")  return "&dil::path_step_polyline";
    if (kind == "PathMultiline") return "&dil::path_step_multiline";
    if (kind == "PathCurve")     return "&dil::path_step_curve";
    if (kind == "PathText")      return "&dil::path_step_text";
    return "";
}

// One of an enum's names as the runtime's value, for the families whose
// value can be worked out while running (see enum_family()). What a word maps
// to is the same mapping the constant path uses, so the two cannot drift.
std::string align_enum(const std::string& s);
std::string fill_enum(const std::string& s);
std::string text_wrap_enum(const std::string& s);
std::string elide_enum(const std::string& s);

std::string enum_word_cxx(Sink sink, const std::string& w);

// The start of a family's mapper: the number for a word, as a number given
// to the property arrives -- `elide: 1`, an int bound to it, written out as
// text (dilc review 2026-10-21d #1). A fraction is cut; a
// number that stands for no word is the default, as an unknown name is.
void enum_number_arm(std::ostream& o, Sink s, const EnumFamily& fam)
{
    o << "    if (!n_.empty() && ((n_[0] >= '0' && n_[0] <= '9') || n_[0] == '-'))\n"
         "    {\n"
         "        long v_ = 0;\n"
         "        for (size_t i_ = n_[0] == '-' ? 1 : 0; i_ < n_.size() && n_[i_] >= '0' && n_[i_] <= '9' && "
         "v_ < 100000; ++i_)\n"
         "            v_ = v_ * 10 + (n_[i_] - '0');\n"
         "        switch (n_[0] == '-' ? -v_ : v_)\n"
         "        {\n";
    for (int i = 0; i < fam.num_count; ++i)
        o << "        case " << fam.nums[i].n << ": return " << enum_word_cxx(s, fam.nums[i].word) << ";\n";
    o << "        default: return " << enum_word_cxx(s, fam.names[0]) << ";\n"
         "        }\n"
         "    }\n";
}

std::string enum_word_cxx(Sink sink, const std::string& w)
{
    switch (sink)
    {
    case Sink::AlignEnum: return align_enum(w);
    case Sink::FillEnum:  return fill_enum(w);
    case Sink::TWrapEnum: return text_wrap_enum(w);
    case Sink::ElideEnum: return elide_enum(w);
    case Sink::EchoEnum:  return "dil::TextInput::EchoMode::" + w;
    case Sink::WrapEnum:  return "dil::TextInput::WrapMode::" + w;
    case Sink::RoleEnum:  return "dil::AccessibleRole::" + w;
    case Sink::CaseEnum:  return "dil::Capitalization::" + w;
    case Sink::TStyleEnum: return "dil::TextStyle::" + w;
    default:              return std::string();
    }
}

std::string text_wrap_enum(const std::string& s)
{
    if (s == "WordWrap")     return "dil::font::Wrap::Word";
    if (s == "WrapAnywhere") return "dil::font::Wrap::Anywhere";
    if (s == "Wrap")         return "dil::font::Wrap::WordOrAny";
    return "dil::font::Wrap::None";
}

std::string elide_enum(const std::string& s)
{
    if (s == "ElideLeft")   return "dil::font::Elide::Left";
    if (s == "ElideMiddle") return "dil::font::Elide::Middle";
    if (s == "ElideMiddleStart") return "dil::font::Elide::MiddleStart";
    if (s == "ElideMiddleEnd")   return "dil::font::Elide::MiddleEnd";
    if (s == "ElideRight")  return "dil::font::Elide::Right";
    return "dil::font::Elide::None";
}

std::string origin_enum(const std::string& s)
{
    if (s == "topLeft")     return "dil::TransformOrigin::TopLeft";
    if (s == "top")         return "dil::TransformOrigin::Top";
    if (s == "topRight")    return "dil::TransformOrigin::TopRight";
    if (s == "left")        return "dil::TransformOrigin::Left";
    if (s == "right")       return "dil::TransformOrigin::Right";
    if (s == "bottomLeft")  return "dil::TransformOrigin::BottomLeft";
    if (s == "bottom")      return "dil::TransformOrigin::Bottom";
    if (s == "bottomRight") return "dil::TransformOrigin::BottomRight";
    return "dil::TransformOrigin::Center";
}

std::string size_enum(SizeMode m)
{
    switch (m)
    {
    case SizeMode::Content: return "dil::SizeMode::Content";
    case SizeMode::Fill:    return "dil::SizeMode::Fill";
    default:                return "dil::SizeMode::Affine";
    }
}

void words(std::ostringstream& o, const std::vector<uint64_t>& w)
{
    o << "{ ";
    for (size_t i = 0; i < w.size(); ++i)
    {
        if (i) o << ", ";
        o << hex64(w[i]);
    }
    o << " }";
}

// What generated code compares, frame to frame, to see that something scrolled:
// a ScrollView's offset, or a Flickable's serial, which moves on either axis.
const char* scroll_probe(const Element& e)
{
    return is_flick_kind(e.kind) ? ".scroll_serial()" : ".offset()";
}

// Whether anything is polled after tick(): a scroll position, or an
// element's effective `enabled`.
bool has_scroll(const Info& info)
{
    for (const Slot& s : info.slots)
        if (s.is_scroll || s.is_enabled || s.is_shown || s.is_poll ||
            (s.is_model_rev && (s.prop || (s.elem && (s.elem->kind == "SortFilterModel" ||
                                                     s.elem->kind == "DelegateModel" ||
                                                     s.elem->kind == "TreeRows")))))
            return true;
    return false;
}

bool has_global(const Info& info)
{
    for (const Slot& s : info.slots)
        if (s.is_global)
            return true;
    return false;
}

// F4: at least one keyed native global function call.
bool has_keyed(const Info& info)
{
    for (const Slot& s : info.slots)
        if (s.is_keyed)
            return true;
    return false;
}

// Where an expression is being emitted.
//
// Inside a repeated block's instance class there are two objects in play: the
// instance, which holds that block's own elements, and the component that owns
// it, which holds everything else and all the state. `self` reaches the first
// and `outer` the second; everywhere else they are the same thing.
struct Ek
{
    const char*    self   = "";        // "self." inside a handler trampoline, "" in a member
    bool           length = false;     // evaluated in dp and scaled once at the top
    const char*    outer  = nullptr;   // null: the same object as `self`
    const Element* repeat = nullptr;   // the repeated block whose instance this is

    const char* out() const { return outer ? outer : self; }

    // The same place, for a sub-expression. Rebuilding an Ek by hand loses
    // `outer` and `repeat`, and then a copy of a repeated block reads the
    // component's members as if they were its own.
    Ek plain()  const { return Ek{ self, false, outer, repeat }; }
    Ek scaled() const { return Ek{ self, true,  outer, repeat }; }

    // Which object an element lives in: this copy, a copy it is inside, or
    // the component.
    std::string of(const Element* e) const
    {
        if (!repeat)
            return out();
        return scope(e->owning_repeat);
    }

    // The object that is `blk`'s copy, from here: this one, one this one is
    // inside, or -- for null -- the component.
    std::string copy_of(const Element* blk) const
    {
        return scope(blk);
    }

    std::string scope(const Element* blk) const
    {
        if (!blk || !repeat)
            return out();
        std::string p = self;
        for (const Element* r = repeat; r; r = r->owning_repeat)
        {
            if (r == blk)
                return p;
            p += "dil_up_->";
        }
        return out();
    }
};

//-----------------------------------------------------------------------------
// Emitter
//-----------------------------------------------------------------------------

class Emitter
{
public:
    Emitter(const File& f, const std::vector<Info>& infos, const EmitOptions& opt)
        : f_(f), infos_(infos), opt_(opt) {}

    // What is kept between calls (fans()) is dropped: other Infos from here on.
    static void new_run() { ++fan_epoch(); }

    Output run()
    {
        // Everything this file declares itself. What it imported is compiled by
        // that file's own run; here it is only used.
        for (const Info& info : infos_)
            if (info.comp && !info.comp->imported)
                own_infos_.push_back(&info);
        for (const EnumDecl& e : f_.enums)
            if (!e.imported)
                own_enums_.push_back(&e);
        for (const StructDecl& s : f_.structs)
            if (!s.imported)
                own_structs_.push_back(&s);
        for (const GlobalDecl& g : f_.globals)
            if (!g.imported)
                own_globals_.push_back(&g);

        for (const Info& info : infos_)
            infos_for_ref_.push_back(&info);

        for (const Info* info : own_infos_)
            mark_paint_caches(*info);

        Output out;
        out.header = header();
        out.source = guard_source_macros(source());
        // The markers the emitters left become #line directives
        // (dil_debug_lines.h), now that each file is whole: a native body's
        // always, the statements' with debug lines.
        std::string cpp = opt_.cpp_name;
        if (cpp.empty() && opt_.header_name.size() > 2)
            cpp = opt_.header_name.substr(0, opt_.header_name.size() - 2) + ".cpp";
        const std::string hdr = opt_.header_path.empty() ? opt_.header_name : opt_.header_path;
        out.header = dl::finish(out.header, opt_.source_name, hdr);
        out.source = dl::finish(out.source, opt_.source_name, cpp);
        if (opt_.debug_lines)
            out.dilmap = dilmap();
        return out;
    }

private:
    const File&              f_;
    const std::vector<Info>& infos_;
    // The component being written: a block binding's or an inlined function's
    // statements (ExprKind::Stmts) are emitted against it.
    mutable const Info*      cur_info_ = nullptr;
    const EmitOptions&       opt_;
    // The enum families a read or a handler's write maps while running, whose
    // mappers enum_defs() then writes (dilc review 2026-10-21b #2).
    mutable std::vector<Sink> enum_used_;
    const std::string&       enum_use(Sink s, const std::string& v) const
    {
        if (std::find(enum_used_.begin(), enum_used_.end(), s) == enum_used_.end())
            enum_used_.push_back(s);
        return v;
    }

    // An enum family's value from a DIL string: the word written out, known
    // now, or the mapper while running. Empty for a sink with no family.
    std::string enum_value(const PropSpec* spec, const Expr& v, const Ek& k) const
    {
        const EnumFamily* fam = spec ? enum_family(spec->sink) : nullptr;
        if (!fam)
            return std::string();
        if (v.kind == ExprKind::StringLit)
        {
            const std::string w = enum_word_of(*fam, v.text);
            if (!w.empty())
                return enum_word_cxx(spec->sink, w);
        }
        return std::string(fam->fn) + "(" + enum_use(spec->sink, ex(v, k.plain())) + ")";
    }

    std::vector<const Info*>       own_infos_;
    std::vector<const EnumDecl*>   own_enums_;
    std::vector<const StructDecl*> own_structs_;
    std::vector<const GlobalDecl*> own_globals_;

    // How ex() reads a percentage literal; see with_pct().
    mutable bool pct_unit_ = false;

    // Every component this run knows, for a machine's assigned state.
    std::vector<const Info*> infos_for_ref_;

    static bool contains(const Expr& in, const Expr* x)
    {
        if (&in == x)
            return true;
        for (const ExprPtr& a : in.a)
            if (a && contains(*a, x))
                return true;
        return false;
    }

    // Whether a string expression is a `const char*` in the C++ written for
    // it: a literal, or a choice between two of them.
    static bool c_string(const Expr& e)
    {
        if (e.type.kind != TypeKind::String)
            return false;
        if (e.kind == ExprKind::StringLit)
            return (e.op.empty() || e.op[0] != '/') && !e.coerced_color && !e.coerced_image;
        if (e.kind == ExprKind::Ternary && e.a.size() == 3)
            return c_string(*e.a[1]) && c_string(*e.a[2]);
        return false;
    }

    // How many `else if`s are written as that -- each, to MSVC, a block inside
    // the one before, of which it takes 128. A longer chain is written as ifs
    // in a row (the If case of stmt()).
    static constexpr size_t kNestedIfs = 100;

    // Whether a block always ends by leaving: a return, a break, a continue,
    // or an if whose two sides both do.
    static bool leaves(const Block& b)
    {
        if (b.empty() || !b.back())
            return false;
        const Stmt& s = *b.back();
        switch (s.kind)
        {
        case StmtKind::Return:
        case StmtKind::Break:
        case StmtKind::Continue: return true;
        case StmtKind::Block:    return !s.handler_part && leaves(s.body);
        case StmtKind::If:       return !s.else_body.empty() && leaves(s.body) && leaves(s.else_body);
        default:                 return false;
        }
    }

    // What ex() wrote inside one pair of parentheses, without them.
    static std::string unwrapped(const std::string& s)
    {
        return s.size() >= 2 && s.front() == '(' && s.back() == ')' ? s.substr(1, s.size() - 2) : s;
    }

    // Whether ex() writes this as `(a op b)`, by the last line of its Binary
    // case: not one of the operators it writes as a call or a conversion.
    static bool plain_binary(const Expr& e)
    {
        if (e.kind != ExprKind::Binary || e.a.size() != 2 || !e.a[0] || !e.a[1])
            return false;
        if (e.op == "as" || e.op == "/" || e.op == "%" || e.op == "<<" || e.op == ">>" || e.op == ">>>")
            return false;
        if (e.op == "+" && e.type.kind == TypeKind::String)
            return false;
        if ((e.op == "||" || e.op == "&&") && e.type != Type::Bool)
            return false;   // one of two values, written as a lambda
        return chain_class(e.op) != 0;
    }

    // An int `+`, `-` or `*`, which wraps at 32 bits (dilc review 2026-10-28):
    // C++ leaves a signed overflow undefined, and an optimiser may assume it
    // never happens, so the sum is taken in uint32_t, where wrapping is
    // defined, and turned back into an int.
    static bool wraps(const Expr& e)
    {
        return e.kind == ExprKind::Binary && e.a.size() == 2 && e.a[0] && e.a[1] &&
               (e.op == "+" || e.op == "-" || e.op == "*") && e.type == Type::Int &&
               e.a[0]->type == Type::Int && e.a[1]->type == Type::Int;
    }

    // `e` (wraps()) as uint32_t arithmetic, without the conversion back. A
    // chain of one class, a + b - c + ..., is written in a row, as the plain
    // operators are (chain_class()).
    std::string wrapped(const Expr& e, const Ek& k) const
    {
        const Expr& l = *e.a[0];
        const Expr& r = *e.a[1];
        // Not into a side that calls a function, or that sequenced() took into
        // a temporary: those go through ex(), which keeps their operands in
        // order and hands back the temporary. `f() + (g() + h())` written
        // around ex() lost its order (dilc review 2026-10-29 #2).
        const auto inline_ok = [&](const Expr& x) { return wraps(x) && !impure(x) && !seq_slots_.count(&x); };
        const std::string left  = inline_ok(l) && chain_class(l.op) == chain_class(e.op)
                                ? wrapped(l, k)
                                : "(uint32_t)(" + ex(l, k) + ")";
        const std::string right = inline_ok(r) ? "(" + wrapped(r, k) + ")" : "(uint32_t)(" + ex(r, k) + ")";
        return left + " " + e.op + " " + right;
    }

    // Operators C++ gives one precedence and groups from the left, by class:
    // a chain of one class needs no parentheses inside it. A C++ compiler takes
    // a few hundred levels of brackets (clang: 256) and no more, so a sum of
    // 300 terms written one pair per operator is a file it refuses.
    static int chain_class(const std::string& op)
    {
        if (op == "*")              return 1;
        if (op == "+" || op == "-") return 2;
        if (op == "&")              return 3;
        if (op == "|")              return 4;
        if (op == "&&")             return 5;
        if (op == "||")             return 6;
        return 0;
    }

    // Numbers the temporaries of struct literals, so nested ones never shadow.
    mutable int tmp_ = 0;

    //-------------------------------------------------------------------------
    // Left to right
    //-------------------------------------------------------------------------
    //
    // JavaScript evaluates operands and arguments left to right. C++ leaves the
    // order to the compiler, and MSVC ran `f() + g()` and `h(f(), g())` right
    // to left, so an app did things in another order on Windows than on Android
    // (dilc review 2026-10-28b). Where it can matter -- an operand that calls a
    // function, beside another that is not a constant -- the operands up to the
    // last such call are taken into temporaries first, in order, inside a
    // lambda; the expression is then written over the temporaries.

    // An operand sequenced() takes as a reference rather than a copy: the
    // object a method is called on, which it may change -- a Canvas context's
    // translate() changed a copy (dilc review 2026-10-29 #9) -- and what is
    // indexed, which a copy would only make slower.
    static bool seq_by_ref(const Expr& e, const Expr* op)
    {
        return (e.kind == ExprKind::Call && op == e.object.get()) ||
               (e.kind == ExprKind::Index && !e.a.empty() && op == e.a[0].get());
    }

    // Whether evaluating `e` can change something: it calls a function of the
    // app's that writes (sema's FuncDecl::writes; a builtin only reads), or
    // runs statements.
    static bool impure(const Expr& e)
    {
        if (e.kind == ExprKind::Stmts)
            return true;
        if (e.kind == ExprKind::Call)
        {
            switch (e.callee)
            {
            case Callee::None:
            case Callee::Builtin:
                break;
            case Callee::ModelMethod:
                if (e.text != "get")
                    return true;
                break;
            case Callee::Function:
            case Callee::InstanceMethod:
            case Callee::HandleMethod:
                if (!e.func || e.func->writes)
                    return true;
                break;
            // A global's native function changes nothing when it says what it
            // reads (a binding may call only those).
            case Callee::GlobalFunction:
                if (!e.func || e.func->writes || (e.func->is_native && !e.func->has_reads && !e.func->key_reads))
                    return true;
                break;
            default:
                return true;
            }
        }
        if (e.object && impure(*e.object))
            return true;
        for (const ExprPtr& a : e.a)
            if (a && impure(*a))
                return true;
        for (const InterpPart& p : e.parts)
            if (p.expr && impure(*p.expr))
                return true;
        return false;
    }

    // Whether `e` reads the local `local` anywhere (a block of statements is
    // taken to).
    static bool reads_local(const Expr& e, int local)
    {
        if (e.kind == ExprKind::Stmts || (e.ref == Ref::Local && e.local == local))
            return true;
        if (e.object && reads_local(*e.object, local))
            return true;
        for (const ExprPtr& a : e.a)
            if (a && reads_local(*a, local))
                return true;
        for (const InterpPart& p : e.parts)
            if (p.expr && reads_local(*p.expr, local))
                return true;
        return false;
    }

    // `local + a + b ...` over strings, with the local read nowhere but at the
    // start: what assign() adds to the local in place.
    static bool appends_to_local(const Expr& e, int local)
    {
        if (e.kind != ExprKind::Binary || e.op != "+" || e.type.kind != TypeKind::String ||
            e.a.size() != 2 || !e.a[0] || !e.a[1] || reads_local(*e.a[1], local))
            return false;
        const Expr& l = *e.a[0];
        if (l.kind == ExprKind::Ident && l.ref == Ref::Local && l.local == local)
            return l.type.kind == TypeKind::String;
        return appends_to_local(l, local);
    }

    // Whether the C++ text `v` is one parenthesised group from its first
    // character to its last. Literals are stepped over; a raw string (which
    // this does not read) says no.
    static bool one_group(const std::string& v)
    {
        if (v.size() < 2 || v[0] != '(' || v.back() != ')')
            return false;
        int depth = 0;
        for (size_t i = 0; i < v.size(); ++i)
        {
            const char ch = v[i];
            if (ch == '"' || ch == '\'')
            {
                if (ch == '"' && i > 0 && v[i - 1] == 'R')
                    return false;
                for (++i; i < v.size() && v[i] != ch; ++i)
                    if (v[i] == '\\')
                        ++i;
                if (i >= v.size())
                    return false;
            }
            else if (ch == '(')
                ++depth;
            else if (ch == ')' && --depth == 0 && i + 1 != v.size())
                return false;
        }
        return depth == 0;
    }

    // An expression of literals and operators alone, which C++ folds.
    static bool literals_only(const Expr& e)
    {
        if (constant(e))
            return true;
        if (e.kind != ExprKind::Unary && e.kind != ExprKind::Binary)
            return false;
        for (const ExprPtr& a : e.a)
            if (!a || !literals_only(*a))
                return false;
        return true;
    }

    static bool constant(const Expr& e)
    {
        return e.kind == ExprKind::Number || e.kind == ExprKind::BoolLit || e.kind == ExprKind::StringLit;
    }

    // A type a temporary can hold a copy of.
    static bool copyable(const Type& t)
    {
        switch (t.kind)
        {
        case TypeKind::Int: case TypeKind::Real: case TypeKind::Bool: case TypeKind::String:
        case TypeKind::Color: case TypeKind::Enum: case TypeKind::Struct: case TypeKind::List:
        case TypeKind::Map: case TypeKind::Handle: case TypeKind::Native:
            return true;
        default:
            return false;
        }
    }

    // The operands of `e` that C++ would evaluate in an order of its own: a
    // binary operator's two (not the short-circuiting ones, which C++ orders
    // too), a call's object and arguments, and what is indexed and the index
    // (dilc review 2026-10-29 #10: `a()[b()]`).
    static bool seq_operands(const Expr& e, std::vector<const Expr*>& ops)
    {
        if (e.kind == ExprKind::Index)
        {
            if (e.a.size() != 2 || !e.a[0] || !e.a[1])
                return false;
            ops = { e.a[0].get(), e.a[1].get() };
        }
        else if (e.kind == ExprKind::Binary)
        {
            if (e.op == "&&" || e.op == "||" || e.op == "??" || e.op == "as" || e.a.size() != 2 || !e.a[0] ||
                !e.a[1])
                return false;
            ops = { e.a[0].get(), e.a[1].get() };
        }
        else if (e.kind == ExprKind::Call)
        {
            if (e.object)
                ops.push_back(e.object.get());
            for (const ExprPtr& a : e.a)
                if (a)
                    ops.push_back(a.get());
        }
        return ops.size() >= 2;
    }

    // An operand ex() is to write as its temporary, and the Ek it was asked
    // for in, which the temporary is then written with.
    struct SeqSlot
    {
        std::string name;
        bool        asked = false;
        Ek          k;
    };
    mutable std::map<const Expr*, SeqSlot> seq_slots_;
    mutable std::set<const Expr*>          seq_busy_;   // being written over its temporaries

    // `e` with its operands evaluated left to right, or empty when C++'s own
    // order cannot change what it does.
    std::string sequenced(const Expr& e, const Ek& k) const
    {
        std::vector<const Expr*> ops;
        if (seq_busy_.count(&e) || !seq_operands(e, ops))
            return std::string();
        int    last = -1;
        size_t live = 0;
        for (size_t i = 0; i < ops.size(); ++i)
        {
            const bool calls = impure(*ops[i]);
            if (calls)
                last = (int)i;
            // A constant, or an element named (`root.f(...)`), reads the same
            // whenever it is read.
            if (calls || (!constant(*ops[i]) && copyable(ops[i]->type)))
                ++live;
        }
        if (last < 0 || live < 2)
            return std::string();
        std::vector<const Expr*> hoist;
        for (size_t i = 0; i <= (size_t)last; ++i)
        {
            const Expr& op = *ops[i];
            if (constant(op))
                continue;
            // An element or a model is read where it is: naming one changes
            // nothing, and it is no value to copy.
            if (!copyable(op.type))
            {
                if (impure(op))
                    return std::string();
                continue;
            }
            hoist.push_back(&op);
        }
        if (hoist.empty())
            return std::string();
        for (const Expr* op : hoist)
            seq_slots_[op] = SeqSlot{ "dil_q" + std::to_string(tmp_++) + "_" };
        seq_busy_.insert(&e);
        const std::string body = ex(e, k);
        seq_busy_.erase(&e);
        std::vector<SeqSlot> slots;
        for (const Expr* op : hoist)
        {
            slots.push_back(seq_slots_[op]);
            seq_slots_.erase(op);
        }
        // An operand written some other way than through ex() (a struct
        // literal's fields set one by one): left as C++ orders it.
        for (const SeqSlot& s : slots)
            if (!s.asked)
                return std::string();
        std::string s = "([&]() { ";
        for (size_t i = 0; i < hoist.size(); ++i)
            s += std::string(seq_by_ref(e, hoist[i]) ? "auto&& " : "auto ") + slots[i].name + " = " +
                 ex(*hoist[i], slots[i].k) + "; ";
        return s + "return " + body + "; }())";
    }

    //-------------------------------------------------------------------------
    // Expressions
    //-------------------------------------------------------------------------
    //
    // Every size that is read is converted to dp, the unit bindings are written
    // in; every length a binding produces is scaled back to device px exactly
    // once, at the top. `c` is always in scope: flush() takes it, and a handler
    // trampoline declares it from ctx_.

    std::string ex(const Expr& e, const Ek& k) const
    {
        const Ek plain = k.plain();

        // An operand already taken into a temporary (sequenced()).
        if (!seq_slots_.empty())
        {
            const auto it = seq_slots_.find(&e);
            if (it != seq_slots_.end())
            {
                it->second.asked = true;
                it->second.k     = k;
                return it->second.name;
            }
        }
        if (e.kind == ExprKind::Binary || e.kind == ExprKind::Call || e.kind == ExprKind::Index)
        {
            const std::string s = sequenced(e, k);
            if (!s.empty())
                return s;
        }

        switch (e.kind)
        {
        case ExprKind::Number:
            // A percentage only reaches here inside width:/height:; see with_pct().
            if (e.unit == Unit::Percent)
                return pct_unit_ ? cxx_real(e.num / 100.0) : std::string("0.0");
            // Divided by the scale because the whole expression is multiplied
            // by it once at the end, and multiplied by c.px so that what
            // survives is device pixels rather than surface pixels. c.px is 1
            // on a device, so this is the identity there.
            if (k.length && e.unit == Unit::Px)
                return "(" + cxx_real(e.num) + " * c.px / c.scale)";
            // 16sp is 16dp times the system font-size setting. Written
            // out here rather than folded into the scale, so a dp length
            // beside it in the same expression does not move -- which is the
            // whole point of the unit. Sema rejects `sp` outside a length.
            if (e.unit == Unit::Sp)
                return "(" + cxx_real(e.num) + " * dil::screen::font_scale())";
            if (e.type == Type::Int && e.is_int)
                return cxx_int(e.num);
            return cxx_real(e.num);

        case ExprKind::BoolLit:
            return e.bval ? "true" : "false";

        case ExprKind::StringLit:
            // `/.../flags`: one of this file's compiled matchers.
            if (!e.op.empty() && e.op[0] == '/')
                return e.regex >= 0 ? regex_value(e.regex) : std::string("dil::Regex()");
            if (e.coerced_image)
                return "dil::ImageSource{ " + cxx_string(e.text) + " }";
            return e.coerced_color ? cxx_color(e.color_val) : cxx_text(e.text);

        case ExprKind::Interp:
        {
            // An immediately-invoked lambda, so it can sit anywhere an
            // expression can, including inside a ternary.
            std::string s = "[&]() -> std::string { std::string dil_s0_;";
            for (const InterpPart& p : e.parts)
            {
                std::string v = p.is_expr ? ex(*p.expr, plain) : cxx_text(p.literal);
                if (p.is_expr && p.expr->type.kind == TypeKind::Enum)
                    v = "dil_enum_name(" + v + ")";   // an enum prints its name
                s += " dil::append(dil_s0_, " + v + ");";
            }
            return s + " return dil_s0_; }()";
        }

        case ExprKind::Ident:
        case ExprKind::Member:
            return ref(e, k);

        case ExprKind::Call:
            return e.callee == Callee::Builtin ? builtin(e, k) : call(e, k);

        // A binding written as a block: a lambda, called at once.
        case ExprKind::Stmts:
        {
            const Info* bi = cur_info_;
            if (!e.block || !bi)
                return "{}";
            std::ostringstream b;
            block(b, e.block->stmts, *e.block, k, *bi, 2);
            dl::cpp(b, opt_.debug_lines);
            return "([&]() -> " + cxx_type(e.type) + " {\n" + b.str() + "    }())";
        }

        case ExprKind::Unary:
            // JavaScript's truthiness, which sema put where a condition was
            // given something other than a bool.
            // A real given where an int is wanted, truncated as an int
            // properties take one (sema's check()).
            // Through trunc_i, which stops at an int's ends (S4-6): a plain
            // cast of 1e10 is undefined.
            if (e.op == "int")
                return "dil::trunc_i(" + ex(*e.a[0], k) + ")";
            // A string compared with a number (sema's binary()).
            if (e.op == "strnum")
                return "dil::str_to_float(" + ex(*e.a[0], k) + ", dil::i18n::decimal_separator())";
            // ...compared with a number: NaN when it is no number, as in JS.
            // Number(text), as JavaScript reads it (sema's Number()).
            if (e.op == "jsnum")
                return "dil::js_number(" + ex(*e.a[0], k) + ")";
            if (e.op == "strnum_js")
                return "dil::str_to_number(" + ex(*e.a[0], k) + ", dil::i18n::decimal_separator())";
            // A string given where a colour was wanted (sema's check()).
            if (e.op == "strcolor")
                return "dil::color_from_text(" + ex(*e.a[0], k) + ")";
            // A handle given where an element value was wanted (sema's converted()).
            if (e.op == "handleitem")
                return "dil::handle_item(" + ex(*e.a[0], k) + ")";
            // Whether a `property function f(): null` was given a body.
            if (e.op == "fnset" || e.op == "fnunset")
                return std::string("(") + k.out() + "dil_over_" + e.text + "_ " +
                       (e.op == "fnset" ? "!=" : "==") + " nullptr)";
            if (e.op == "?")
            {
                const std::string v = ex(*e.a[0], k);
                switch (e.a[0]->type.kind)
                {
                case TypeKind::String: return "(!std::string_view(" + v + ").empty())";
                // Wrapped, as cond() takes a Unary to be: `if (h)` is
                // `if (dil::valid(h))`, not `if dil::valid(h)`.
                case TypeKind::Handle: return "(dil::valid(" + v + "))";
                case TypeKind::Element:
                case TypeKind::Native: return "((" + v + ") != nullptr)";
                case TypeKind::Struct: return "((" + v + ").index >= 0)";   // a RegexMatch
                // NaN is false, as in JavaScript (dilc review 2026-10-28b).
                case TypeKind::Real:   return "(dil::truthy(" + v + "))";
                default:               return "((" + v + ") != 0)";
                }
            }
            {
                // `-Animation.Infinite` is a minus over the Number -2 sema
                // folded it to: `(- -2)`, not `(--2)`.
                const std::string v = ex(*e.a[0], k);
                // -x of an int wraps as the sums do (wraps()): -INT_MIN is
                // INT_MIN rather than undefined. A literal cannot overflow.
                if (e.op == "-" && e.type == Type::Int && e.a[0]->type == Type::Int &&
                    e.a[0]->kind != ExprKind::Number)
                    return "((int)(0u - (uint32_t)(" + v + ")))";
                const bool        sep = !v.empty() && !e.op.empty() && v[0] == e.op.back() &&
                                 (v[0] == '-' || v[0] == '+');
                return "(" + e.op + (sep ? " " : "") + v + ")";
            }

        case ExprKind::Binary:
            // `h as Card`, which is no instance when it names another type.
            if (e.op == "as")
                return (e.type.comp || e.type.tmpl)
                     ? "dil::handle_as<" + handle_cls(e.type) + ">(" + ex(*e.a[0], plain) + ")"
                     : "dil::HandleRef(" + ex(*e.a[0], plain) + ")";
            // "n = " + n: each side as interpolation writes it.
            if (e.op == "+" && e.type.kind == TypeKind::String)
            {
                // ("a" + b) + c: the left side is a std::string already, and
                // the next piece is added to it in a row, a + b + c + ..., not
                // each sum inside the next -- see chain_class().
                const Expr& l = *e.a[0];
                if (l.kind == ExprKind::Binary && l.op == "+" && l.type.kind == TypeKind::String)
                    return "(" + unwrapped(ex(l, plain)) + " + " + as_string(*e.a[1], plain) + ")";
                return "(std::string(" + as_string(l, plain) + ") + " +
                       as_string(*e.a[1], plain) + ")";
            }
            // `name || "Unnamed"` over two strings or two numbers (sema's
            // binary()): one of the values, the left one's truth tested once.
            if ((e.op == "||" || e.op == "&&") && e.type != Type::Bool)
            {
                const std::string t = cxx_type(e.type);
                const std::string l = "dil_l" + std::to_string(tmp_++) + "_";
                std::string       test;
                switch (e.a[0]->type.kind)
                {
                case TypeKind::String: test = "!std::string_view(" + l + ").empty()"; break;
                case TypeKind::Real:   test = "dil::truthy(" + l + ")"; break;
                default:               test = l + " != 0"; break;
                }
                const std::string r = "(" + t + ")(" + ex(*e.a[1], k) + ")";
                return "([&]() -> " + t + " { const " + t + " " + l + " = " + ex(*e.a[0], k) + "; return " + test +
                       " ? " + (e.op == "||" ? l + " : " + r : r + " : " + l) + "; }())";
            }
            // JavaScript's shifts: the count taken modulo 32, which C++ leaves
            // undefined past 31, as it does a negative shifted left.
            if (e.op == "<<" || e.op == ">>")
                return std::string(e.op == "<<" ? "dil::shl(" : "dil::sar(") + "(int)(" + ex(*e.a[0], k) +
                       "), (int)(" + ex(*e.a[1], k) + "))";
            if (e.op == ">>>")
                return std::string(e.type == Type::Int ? "dil::shr_int(" : "dil::shr(") + "(int)(" +
                       ex(*e.a[0], k) + "), (int)(" + ex(*e.a[1], k) + "))";
            // DIL division is always real division; C++ would truncate two ints.
            // Over a divisor of literals alone through a call: C++ refuses a
            // constant division by zero (MSVC C2124), where `0 / 0` is NaN.
            if (e.op == "/" && literals_only(*e.a[1]))
                return "dil::fdiv((double)(" + ex(*e.a[0], k) + "), (double)(" + ex(*e.a[1], k) + "))";
            if (e.op == "/")
                return "((double)(" + ex(*e.a[0], k) + ") / (double)(" + ex(*e.a[1], k) + "))";
            // C++ has no `%` for reals, and crashes on an int modulo 0.
            if (e.op == "%")
                return e.type == Type::Int
                     ? "dil::mod((int)(" + ex(*e.a[0], k) + "), (int)(" + ex(*e.a[1], k) + "))"
                     : "dil::mod((double)(" + ex(*e.a[0], k) + "), (double)(" + ex(*e.a[1], k) + "))";
            if (wraps(e))
                return "((int)(" + wrapped(e, k) + "))";
            // Two strings that are both literals to C++ -- "a" == "a", or
            // (on ? "a" : "b") == "a" -- would be compared as pointers there:
            // one side as a string_view makes it a comparison of the text.
            if ((e.op == "==" || e.op == "!=" || e.op == "<" || e.op == ">" || e.op == "<=" || e.op == ">=") &&
                c_string(*e.a[0]) && c_string(*e.a[1]))
                return "(std::string_view(" + ex(*e.a[0], k) + ") " + e.op + " " + ex(*e.a[1], k) + ")";
            {
                // (a + b) + c is a + b + c to C++, which groups from the left
                // as DIL's parser did: written in a row, a chain of any length
                // is one level of parentheses instead of one per operator.
                std::string left = ex(*e.a[0], k);
                if (chain_class(e.op) && plain_binary(*e.a[0]) &&
                    chain_class(e.a[0]->op) == chain_class(e.op))
                    left = unwrapped(left);
                return "(" + left + " " + e.op + " " + ex(*e.a[1], k) + ")";
            }

        case ExprKind::Ternary:
        {
            // c ? a : (d ? b : x) is c ? a : d ? b : x to C++, which groups
            // `?:` from the right: a chain of them stays one level deep too.
            std::string other = ex(*e.a[2], k);
            if (e.a[2]->kind == ExprKind::Ternary)
                other = unwrapped(other);
            return "(" + ex(*e.a[0], plain) + " ? " + ex(*e.a[1], k) + " : " + other + ")";
        }

        case ExprKind::StructLit:
        {
            // `{ "text/plain": s }` as a map: its keys as written.
            if (e.type.kind == TypeKind::Map)
            {
                std::string s = cxx_type(e.type) + "{";
                for (size_t i = 0; i < e.a.size() && i < e.fields.size(); ++i)
                    s += std::string(i ? ", " : " ") + "{ " + cxx_string(e.fields[i]) + ", " + ex(*e.a[i], plain) + " }";
                return s + (e.a.empty() ? "}" : " }");
            }
            // A lambda, so a field left out keeps its default and the fields
            // can be written in any order.
            const std::string t = "dil_t" + std::to_string(tmp_++) + "_";
            std::string       s = "[&]() { " + cxx_type(e.type) + " " + t + ";";
            if (const StructDecl* sd = e.type.st)
                for (size_t i = 0; i < e.a.size() && i < e.fields.size(); ++i)
                    for (const FieldDecl& fd : sd->fields)
                        if (fd.name == e.fields[i])
                            s += " " + t + "." + fd.cxx + " = " + ex(*e.a[i], plain) + ";";
            return s + " return " + t + "; }()";
        }

        case ExprKind::ListLit:
        {
            const Type  elem = e.type.elem ? *e.type.elem : Type::Unknown;
            std::string s    = cxx_type(e.type) + "{";
            for (size_t i = 0; i < e.a.size(); ++i)
            {
                std::string v = ex(*e.a[i], plain);
                // Braces refuse to narrow, and an int into a double counts.
                if (elem.kind == TypeKind::Real && e.a[i]->type.kind == TypeKind::Int)
                    v = "(double)(" + v + ")";
                s += (i ? ", " : " ") + v;
            }
            return s + (e.a.empty() ? "}" : " }");
        }

        case ExprKind::Index:
        {
            const std::string container = ex(*e.a[0], plain);
            const std::string idx       = ex(*e.a[1], plain);
            // A missing key reads as the value type's default -- a JS-style
            // `m[missingKey]` is routine, not the bug an
            // out-of-range list index would be.
            if (e.a[0]->type.kind == TypeKind::Map)
                return "dil::map_get(" + container + ", " + idx + ")";
            // Out of range reads the default; see dil::at in dil.h.
            const std::string line = std::to_string(e.loc.line);
            if (e.type.kind == TypeKind::Enum && e.type.en && !e.type.en->items.empty())
                return "dil::at_or(" + container + ", " + idx + ", " + line + ", " + e.type.name +
                       "::" + e.type.en->items[0].name + ")";
            // std::vector<bool> has no bool to refer to: read by value (dilc
            // review 2026-10-19 E1-6).
            if (e.type.kind == TypeKind::Bool && e.a[0]->type.kind == TypeKind::List)
                return "dil::at_or(" + container + ", " + idx + ", " + line + ", false)";
            return "dil::at(" + container + ", " + idx + ", " + line + ")";
        }
        }
        return "0";
    }

    std::string ref(const Expr& e, const Ek& k) const
    {
        const std::string self = e.ref_elem ? k.of(e.ref_elem) : std::string(k.out());

        switch (e.ref)
        {
        // Prefixed, so no DIL name can collide with `c`, `self` or a member.
        case Ref::Param:
            return "p_" + e.text;

        case Ref::Local:
            return local_name(e.local, e.text);

        case Ref::RepeatVar:
            return k.copy_of(e.ref_elem) + "i_";

        // A copy's row, read through what follows the model: the
        // component, or the copy the block is written in.
        case Ref::ModelRow:
            if (e.ref_elem->table_cells)
                return k.scope(e.ref_elem->owning_repeat) + "dil_cell" + std::to_string(e.ref_elem->repeat_index) +
                       "_(" + k.copy_of(e.ref_elem) + "i_, " + k.copy_of(e.ref_elem) + "col_)";
            return k.scope(e.ref_elem->owning_repeat) + "dil_row" +
                   std::to_string(e.ref_elem->repeat_index) + "_(" + k.copy_of(e.ref_elem) + "i_)";

        case Ref::ModelElem:
            // An inline model inside a repeated block is the copy's own
            // (dilc review pass 2, 2026-10-18); of() finds whose member it is.
            return "dil::model_ptr(" + k.of(e.ref_elem) + e.ref_elem->var + ")";

        case Ref::BlockProp:
            return k.copy_of(e.ref_elem->owning_repeat) + e.text + "_";

        case Ref::ModelCount:
            if (e.ref_what == 'g')
                return k.of(e.ref_elem) + e.ref_elem->var + ".group_count(" + std::to_string(e.group_bit) + ")";
            if (e.ref_what == 'r')
                return "((int)" + k.scope(e.ref_elem->owning_repeat) + "rep" +
                       std::to_string(e.ref_elem->repeat_index) + "_.size())";
            return "dil::count_of(" + ex(*e.a[0], k.plain()) + ")";

        // A TestCase reading inside an instance it holds: through the
        // accessors every id gets (`Button& inc()`).
        case Ref::Inner:
            return k.of(e.ref_elem) + e.ref_elem->var + e.inner_cxx;

        // Through a handle, which may name nothing by now: a read
        // then gives the type's default.
        case Ref::Handle:
        {
            // An instance written in the tree, as a handle to itself.
            if (e.ref_what == 'i')
                return cxx_type(e.type) + "(" + k.of(e.ref_elem) + e.ref_elem->var + ".dil_handle_())";

            // A ListView's current row.
            if (e.ref_what == 'u')
            {
                const Element* blk = nullptr;
                for (const ElementPtr& ch : e.ref_elem->children)
                    if (ch->in_view)
                        blk = ch.get();
                const std::string t = cxx_type(e.type);
                if (!blk)
                    return t + "()";
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                const std::string p = "dil_p" + std::to_string(tmp_++) + "_";
                return "[&]() -> " + t + " { auto* " + p + " = static_cast<" + info_name(*blk) + "::Rep" +
                       std::to_string(blk->repeat_index) + "*>(" + v + ".copy_at(" + v +
                       ".current_index())); return " + p + " ? " + t + "(" + copy_handle(*blk, p) + ") : " + t +
                       "(); }()";
            }

            // A Loader's item: the copy of whichever of its blocks has one.
            if (e.ref_what == 'l')
            {
                const std::string t = cxx_type(e.type);
                std::string       s = "[&]() -> " + t + " {";
                for (const ElementPtr& ch : e.ref_elem->children)
                    if (ch->repeat && ch->loader_choice && !ch->children.empty())
                    {
                        const std::string v = k.scope(ch->owning_repeat) + rep_vec(*ch);
                        s += " if (!" + v + ".empty()) return " + t + "(" + copy_handle(*ch, v + "[0]") + ");";
                    }
                return s + " return " + t + "(); }()";
            }
            const std::string h = ex(*e.a[0], k.plain());
            if (e.ref_what == 'v')
                return "(dil::valid(" + h + "))";
            const Type& ht = e.a[0]->type;
            // A component's property through its getter; a copy's is a member.
            const std::string read = ht.tmpl ? e.handle_prop->name + "_" : e.handle_prop->name + "()";
            const std::string p    = "dil_p" + std::to_string(tmp_++) + "_";
            return "[&]() -> " + cxx_type(e.type) + " { auto* " + p + " = dil::as<" + handle_cls(ht) + ">(" +
                   h + "); return " + p + " ? " + cxx_type(e.type) + "(" + p + "->" + read + ") : " +
                   default_expr(e.type) + "; }()";
        }

        case Ref::ViewSection:
        {
            const std::string at = k.copy_of(e.ref_elem) + "i_";
            const std::string v  = k.of(e.ref_elem->parent) + e.ref_elem->parent->var;
            return v + ".section_of(" + (e.ref_what == 'c' ? at : e.ref_what == 'p' ? at + " - 1" : at + " + 1") +
                   ")";
        }

        case Ref::TableCell:
        {
            const Element&    blk  = *e.ref_elem;
            const std::string copy = k.copy_of(&blk);
            if (e.ref_what == 'r')
                return copy + "row_";
            if (e.ref_what == 'c')
                return copy + "col_";
            if (e.ref_what == 'D' || e.ref_what == 'E' || e.ref_what == 'H')
            {
                const Element*    tr   = blk.parent ? blk.parent->tree_rows : nullptr;
                const std::string what = e.ref_what == 'D' ? ".depth(" : e.ref_what == 'E' ? ".is_expanded(" : ".has_children(";
                return tr ? k.of(tr) + tr->var + what + copy + "i_)" : std::string(e.ref_what == 'D' ? "0" : "false");
            }
            if (e.ref_what == 'T')
                return "(" + copy + "col_ == 0)";
            // What the view holds about this cell.
            if (e.ref_what == 'S' || e.ref_what == 'U' || e.ref_what == 'G' || e.ref_what == 'A')
            {
                if (!blk.parent)
                    return "false";
                const std::string v = k.of(blk.parent) + blk.parent->var;
                if (e.ref_what == 'A')
                    return "(" + v + ".alternating_rows() && ((" + copy + "row_ & 1) != 0))";
                return v + (e.ref_what == 'S' ? ".is_selected(" : e.ref_what == 'U' ? ".is_current(" : ".is_editing(") +
                       copy + "row_, " + copy + "col_)";
            }
            // display: the column's field of the row, or the row itself, as text.
            // A header counting a table's columns or rows shows each from 1.
            if (blk.model_kind == 'i' || blk.model_kind == 'r')
                return "std::to_string(" + copy + "i_" +
                       (blk.parent && (blk.parent->kind == "HorizontalHeaderView" ||
                                       blk.parent->kind == "VerticalHeaderView") ? " + 1" : "") + ")";
            const std::string row = blk.table_cells
                ? k.scope(blk.owning_repeat) + "dil_cell" + std::to_string(blk.repeat_index) + "_(" + copy + "i_, " +
                      copy + "col_)"
                : k.scope(blk.owning_repeat) + "dil_row" + std::to_string(blk.repeat_index) + "_(" + copy + "i_)";
            const Type& rt = blk.row_type;
            std::string s = "[&]() -> std::string { std::string dil_s0_;";
            if (rt.kind == TypeKind::Struct && rt.st && blk.parent && !blk.parent->table_fields.empty())
            {
                s += " switch (" + copy + "col_) {";
                for (size_t i = 0; i < blk.parent->table_fields.size(); ++i)
                {
                    const FieldDecl& fd = rt.st->fields[(size_t)blk.parent->table_fields[i]];
                    std::string v = row + "." + fd.cxx;
                    if (fd.type.kind == TypeKind::Enum)
                        v = "dil_enum_name(" + v + ")";
                    s += " case " + std::to_string(i) + ": dil::append(dil_s0_, " + v + "); break;";
                }
                s += " default: break; }";
            }
            else
            {
                std::string v = row;
                if (rt.kind == TypeKind::Enum)
                    v = "dil_enum_name(" + v + ")";
                s += " dil::append(dil_s0_, " + v + ");";
            }
            return s + " return dil_s0_; }()";
        }

        case Ref::PathPlace:
        {
            const Element&    view = *e.ref_elem->parent;
            const std::string v    = k.of(&view) + view.var;
            const std::string at   = k.copy_of(e.ref_elem) + "i_" + view_from(*e.ref_elem, k);
            return e.ref_what == 'o' ? v + ".on_path(" + at + ")"
                                     : v + ".attribute(" + at + ", " + std::to_string(e.group_bit) + ")";
        }

        case Ref::DelegateGroup:
        {
            const Element&    dm  = *e.ref_elem->dm_model;
            const std::string v   = k.of(&dm) + dm.var;
            const std::string src = v + ".map_to_source(" + k.copy_of(e.ref_elem) + "i_)";
            return v + (e.ref_what == 'i' ? ".in(" : ".index_in(") + src + ", " + std::to_string(e.group_bit) + ")";
        }

        case Ref::ViewDelay:
            return k.of(e.ref_elem->parent) + e.ref_elem->parent->var + ".delay_remove(" +
                   pointer_to(k.copy_of(e.ref_elem)) + ")";

        case Ref::ViewCurrent:
            return "(" + k.copy_of(e.ref_elem) + "i_" + view_from(*e.ref_elem, k) + " == " +
                   k.of(e.ref_elem->parent) + e.ref_elem->parent->var + ".current_index())";

        case Ref::Created:
        {
            const std::string box  = "&" + element_item(*e.ref_elem, k.of(e.ref_elem));
            const std::string list = k.of(e.ref_elem) + "dil_created_";
            if (e.ref_what == 'n')
                return list + ".count(" + box + ")";
            const Type* el = e.type.elem.get();
            return (el && (el->comp || el->tmpl))
                 ? "dil::children_as<" + handle_cls(*el) + ">(" + list + ", " + box + ")"
                 : "dil::children_refs(" + list + ", " + box + ")";
        }

        case Ref::ViewTransition:
            return e.ref_what == 'i' ? std::string("vt_.index")
                 : e.ref_what == 'd' ? std::string("dil::Point{ vt_.x, vt_.y }")
                                     : std::string("(*vt_.targets)");

        case Ref::StateSet:
        {
            // Only the machine's own `state` reads it.
            std::string prefix = "dil_state";
            for (const Info* info : infos_for_ref_)
                if (e.prop_index >= 0 && e.prop_index < (int)info->machines.size() &&
                    info->machines[(size_t)e.prop_index].prop && info->machines[(size_t)e.prop_index].prop->init &&
                    contains(*info->machines[(size_t)e.prop_index].prop->init, &e))
                    prefix = info->machines[(size_t)e.prop_index].prefix;
            return std::string(k.out()) + prefix + "_set_";
        }

        case Ref::Prop:
            return std::string(k.out()) + e.text + "_";

        case Ref::ElemProp:
        {
            // An instance's declared property is read through its getter; an
            // element's is the runtime field itself.
            if (!e.ref_spec)
                return self + e.ref_elem->var + "." + e.text + "()";
            // An Image keeps its source behind a setter, so that being given
            // one can mean reading a file; reading it back is a getter too.
            if (e.ref_spec->sink == Sink::ImageSrc)
                return self + e.ref_elem->var + ".source()";
            std::string v = element_item(*e.ref_elem, self) + "." + e.ref_spec->field;
            // An Accessible.* of an element that wrote none: there is no
            // dil::AccessibleAttached to read (having one is what makes an
            // element a node of the accessibility tree, so a read does not make
            // it), and the read went through the null pointer -- `text:
            // other.Accessible.name` crashed as the screen was made. It reads
            // as nothing (review 2026-11-14c).
            if (std::string(e.ref_spec->field).compare(0, 12, "accessible->") == 0)
                v = "(" + element_item(*e.ref_elem, self) + ".accessible ? " + v + " : decltype(" + v + ")())";
            // An effect keeps its colours as the 32 bits the draw list takes
            // (Sink::FxColor): read back, a dil::Color again. `fx.shadowColor`
            // and `onShadowColorChanged` gave C++ that did not compile.
            if (e.ref_spec->sink == Sink::FxColor)
                return "dil::Color(" + v + ")";
            // A list of reals the runtime keeps as floats (a ShapePath's
            // dashPattern): read, DIL's list of reals. `let d = path.dashPattern`
            // was C2440, vector<float> to vector<double>.
            if (e.ref_spec->sink == Sink::Field && e.ref_spec->type == TypeKind::List &&
                e.ref_spec->elem == TypeKind::Real)
                return "std::vector<double>(" + v + ".begin(), " + v + ".end())";
            // An instance is reached as the dil::Item its root is, which has
            // no `clip` field (the boxes that clip keep one each): asked
            // through the question every item answers. `field.clip` on a
            // TextField was C2039.
            if (e.ref_elem->instance_of && std::string(e.ref_spec->field) == "clip")
                return element_item(*e.ref_elem, self) + ".clips()";
            // An enum reads as its word, "ElideRight" (dilc review 2026-10-21b #2).
            if (const EnumFamily* fam = enum_family(e.ref_spec->sink))
                return "std::string(" + std::string(fam->fn) + "word_(" + enum_use(e.ref_spec->sink, v) + "))";
            // One side's padding or margin never given: what all four sides have.
            const std::string side = side_read(element_item(*e.ref_elem, self), *e.ref_spec);
            if (!side.empty())
                return "(" + side + " / c.scale)";
            return e.ref_spec->length ? "(" + v + " / c.scale)" : v;
        }

        case Ref::Geom:
        {
            // x and y are relative to the parent; the root's parent is the host.
            // What a parent sees of an instance is its root item.
            const std::string v = (e.ref_content ? self + e.ref_elem->var + ".dil_content_item_()"
                                                 : element_item(*e.ref_elem, self)) + ".frame";
            const Element*    p = e.ref_elem->parent;
            // Relative to what it is placed in: an instance's content item for
            // its content children, the instance for its content item.
            const std::string pf = e.ref_content ? element_item(*e.ref_elem, self) + ".frame"
                                 : p ? (is_content_child(*e.ref_elem) ? parent_item(*e.ref_elem, k.of(p))
                                                                      : element_item(*p, k.of(p))) + ".frame"
                                     : std::string();

            // A ParentChange can move it: relative to wherever it is now. So
            // is a component's root, whose parent is not in this file: the
            // Row or the view an instance of it was put in, or none (the host)
            // for a screen's. It was always the host's corner, so `x` on a
            // crumb a Row placed read where it was in the window, not in the
            // Row  (Files' path bar, 2026-11-16).
            if ((!e.ref_elem->alt_parents.empty() || pf.empty()) && (e.ref_what == 'x' || e.ref_what == 'y'))
            {
                const std::string it = element_item(*e.ref_elem, self);
                const char* const ax = e.ref_what == 'x' ? "x" : "y";
                return "((" + it + ".frame." + ax + " - (" + it + ".parent ? " + it + ".parent->frame." +
                       ax + " : c.bounds." + ax + ")) / c.scale)";
            }
            switch (e.ref_what)
            {
            case 'w': return "(" + v + ".w / c.scale)";
            case 'h': return "(" + v + ".h / c.scale)";
            case 'x': return "((" + v + ".x - " + (pf.empty() ? std::string("c.bounds.x") : pf + ".x") +
                             ") / c.scale)";
            default:  return "((" + v + ".y - " + (pf.empty() ? std::string("c.bounds.y") : pf + ".y") +
                             ") / c.scale)";
            }
        }

        case Ref::BoundSize:
            // A popup given a size: the size it was placed at once it has
            // been (fitted to the room it opened in), the one given until then.
            if (e.ref_elem->overlay && (e.ref_what == 'w' || e.ref_what == 'h'))
            {
                const std::string it = element_item(*e.ref_elem, self);
                const char* const ax = e.ref_what == 'w' ? "w" : "h";
                return std::string("((") + it + ".frame." + ax + " > 0.0f ? " + it + ".frame." + ax + " : " + it +
                       "." + ax + "_off) / c.scale)";
            }
            return "(" + element_item(*e.ref_elem, self) +
                   (e.ref_what == 'w' ? ".w_off" : e.ref_what == 'h' ? ".h_off"
                    : e.ref_what == 'x' ? ".x" : ".y") + " / c.scale)";

        case Ref::ParentGeom:
        {
            const std::string it = element_item(*e.ref_elem, self);
            if (e.ref_what == 'p')
                return "(" + it + ".parent != nullptr)";
            return "(dil::parent_frame(" + it + ", " + self + "dil_overlay_parent_)." + (e.ref_what == 'w' ? "w" : "h") + " / c.scale)";
        }

        case Ref::Implicit:
        {
            const std::string axis = e.ref_what == 'w' ? "w" : "h";
            // Measured across a class boundary: what this read saw is kept,
            // for the look after those classes have flushed (measure_checks).
            const bool watched = measure_watched(cur_info_, e.ref_elem);
            if (e.ref_own_size)
            {
                const std::string v = std::string("dil::own_size(") + element_item(*e.ref_elem, self) + ", c, " +
                                      (e.ref_what == 'w' ? "false" : "true") + ")";
                if (watched)
                    return "(dil::seen_size(" + self + "dil_own_" + e.ref_elem->var + "." + axis + ", " + v +
                           ") / c.scale)";
                return "(" + v + " / c.scale)";
            }
            if (watched)
                return "(dil::seen_size(" + self + "dil_meas_" + e.ref_elem->var + ", " +
                       element_item(*e.ref_elem, self) + ".implicit_size(c))." + axis + " / c.scale)";
            // Through dil::implicit_of(): a function that writes nothing is a
            // const member, and Item::implicit_size() is not one -- `function
            // w() -> real { return label.implicitWidth }` was C++ that did not
            // compile (review 2026-11-11g).
            return "(dil::implicit_of(" + element_item(*e.ref_elem, self) + ", c)." + axis + " / c.scale)";
        }

        case Ref::Enabled:
            return "(" + element_item(*e.ref_elem, self) + ".effective_enabled())";

        case Ref::Shown:
            return "(" + element_item(*e.ref_elem, self) + ".effective_visible())";

        // Through an element value (dil_window.h).
        case Ref::Through:
        {
            const std::string b = ex(*e.a[0], k.plain());
            const std::string w(1, e.ref_what);
            if (e.ref_what == 'N')
                return native_through(b, e.through_getter, e.type);
            if (e.through_window)
            {
                if (e.ref_what == 't')
                    return "dil::window_title(" + b + ")";
                if (e.ref_what == 'v')
                    return "(dil::window_read(" + b + ", 'v') != 0.0)";
                return "((int)dil::window_read(" + b + ", '" + w + "'))";
            }
            if (e.ref_what == 'v' || e.ref_what == 'd' || e.ref_what == 'm' || e.ref_what == 'b' ||
                e.ref_what == 'R')
                return "(dil::through_read(" + b + ", '" + w + "') != 0.0)";
            if (e.ref_what == 'Q')
                return "((int)dil::through_read(" + b + ", 'Q'))";
            if (e.ref_what == 'o')
                return "((float)dil::through_read(" + b + ", 'o'))";
            return "((float)dil::through_read(" + b + ", '" + w + "') / c.scale)";
        }

        // The element itself, as `stack.push(detail)` names one.
        case Ref::ElemRef:
            // A native object's id where its type is wanted: the object it holds.
            if (e.type.kind == TypeKind::Native)
                return "(" + element_item(*e.ref_elem, k.of(e.ref_elem)) + ".object())";
            // In a const function the members are const, and an instance's
            // root() is not: what the function hands back is the same item.
            if (const_fn_)
                return e.ref_elem->instance_of
                           ? "&const_cast<" + element_type(*e.ref_elem) + "&>(" + k.of(e.ref_elem) +
                                 e.ref_elem->var + ").root()"
                           : "const_cast<dil::Item*>(static_cast<const dil::Item*>(&" +
                                 k.of(e.ref_elem) + e.ref_elem->var + "))";
            return "&" + element_item(*e.ref_elem, k.of(e.ref_elem));

        // What a pointer handler reports. Lengths are px inside the runtime, as
        // every geometry read is, and come back as dp.
        case Ref::Poll:
        {
            const std::string r = element_item(*e.ref_elem, self) + "." + e.ref_spec->field;
            // A Request's `failure` is an int in the node and a ReqFailure here.
            if (e.ref_spec->enum_type)
                return "((" + std::string(e.ref_spec->enum_type) + ")" + r + ")";
            return e.ref_spec->length ? "(" + r + " / c.scale)" : "(" + r + ")";
        }

        // `result.age` in a Request's handler: off the Result the last answer
        // filled, through the same setter-or-field rule a mapping writes with.
        case Ref::ReqResult:
            return request_result_read(*e.ref_elem, e.text, self);

        // `result.value` in a Query's handler: off the Result the last answer
        // filled.
        case Ref::QryResult:
            return query_result_read(*e.ref_elem, e.text, self);

        case Ref::Scroll:
        {
            const std::string v = self + e.ref_elem->var;
            if (e.ref_what == 'o')
                return "(" + v + ".offset() / c.scale)";
            if (e.ref_what == 'x' || e.ref_what == 'y')
                return "(" + v + (e.ref_what == 'x' ? ".content_x()" : ".content_y()") +
                       " / c.scale)";
            return "(" + v + ".content_size()." + (e.ref_what == 'w' ? "w" : "h") + " / c.scale)";
        }

        case Ref::Field:
            return "(" + ex(*e.a[0], k.plain()) + ")." + e.field->cxx;

        case Ref::Length:
            return "((int)(" + ex(*e.a[0], k.plain()) + ").size())";

        case Ref::EnumValue:
            return e.type.name + "::" + e.text;

        case Ref::Builtin:
            if (e.builtin == Builtin::PI)
                return "3.141592653589793";   // a double, as every real is (it was a float)
            if (e.builtin == Builtin::Infinity)
                return "std::numeric_limits<double>::infinity()";
            if (e.builtin == Builtin::NaN)
                return "std::numeric_limits<double>::quiet_NaN()";
            if (e.builtin >= Builtin::ColorR && e.builtin <= Builtin::ColorA)
                return "dil::color_channel(" + ex(*e.a[0], k.plain()) + ", " +
                       std::to_string((int)e.builtin - (int)Builtin::ColorR) + ")";
            // A Locale's properties: it is its name (Dil.locale(name)).
            if (e.builtin >= Builtin::LocaleDecimalPoint && e.builtin <= Builtin::LocalePmText)
                return "dil::i18n::locale_text(std::string(" + ex(*e.a[0], k.plain()) +
                       "), (dil::i18n::LocaleField)" +
                       std::to_string((int)e.builtin - (int)Builtin::LocaleDecimalPoint) + ")";
            if (e.builtin == Builtin::LocaleFirstDayOfWeek || e.builtin == Builtin::LocaleTextDirection)
                return "dil::i18n::locale_int(std::string(" + ex(*e.a[0], k.plain()) +
                       "), (dil::i18n::LocaleField)" +
                       std::to_string((int)e.builtin - (int)Builtin::LocaleDecimalPoint) + ")";
            if (e.builtin == Builtin::LocaleNameOf)
                return "dil::i18n::dil_locale_name(std::string(" + ex(*e.a[0], k.plain()) + "))";
            // s.isEmpty, and s.characterCount in grapheme clusters.
            if (e.builtin == Builtin::IsEmpty)
                return "std::string_view(" + ex(*e.a[0], k.plain()) + ").empty()";
            if (e.builtin == Builtin::CharacterCount)
                return "dil::str_character_count(" + ex(*e.a[0], k.plain()) + ")";
            // s.length, in code points.
            return "dil::str_length(" + ex(*e.a[0], k.plain()) + ")";

        case Ref::Global:
            return std::string(e.global->name) + "::" +
                   e.global->props[(size_t)e.prop_index].name + "()";

        // Screen.width, Application.state, Clipboard.text -- one read
        // straight out of dil/runtime/dil_screen.h. Every length there is
        // already in dp, which is the unit a binding is evaluated in, so
        // nothing is converted around it.
        case Ref::Platform:
        {
            // A fact of the screen the reading item's window is on (the third gaps round
            // H7): that item, the component's root, or -- a global's -- none.
            std::string r = platform_read_cxx(e.prop_index);
            const size_t at = r.find("$ITEM");
            if (at != std::string::npos)
            {
                std::string item = "static_cast<const dil::Item*>(nullptr)";
                if (e.ref_elem)
                    item = const_fn_ && e.ref_elem->instance_of
                               ? "&const_cast<" + element_type(*e.ref_elem) + "&>(" + k.of(e.ref_elem) +
                                     e.ref_elem->var + ").root()"
                               : "static_cast<const dil::Item*>(&" + element_item(*e.ref_elem, k.of(e.ref_elem)) + ")";
                else if (e.ref_what == 'c')
                    item = "static_cast<const dil::Item*>(&" + k.copy_of(nullptr) + "root())";
                r.replace(at, 5, item);
            }
            return r;
        }

        case Ref::Keyword:
            return e.text;

        default:
            return self + e.text + "_";
        }
    }

    // A length: evaluated in dp, scaled once. Into the item's geometry, which
    // is float where a .dil's real is a double.
    std::string length_ex(const Expr& e, const Ek& k) const
    {
        const std::string s = "(" + ex(e, k.scaled()) + ") * c.scale";
        return type_is_number(e.type) ? "(float)(" + s + ")" : s;   // not a Matrix4x4, say
    }

    // A length's value, unscaled, as the item's float geometry takes it.
    std::string length_value(const Expr& e, const Ek& k) const
    {
        const std::string s = ex(e, k.scaled());
        return type_is_number(e.type) ? "(float)(" + s + ")" : "(" + s + ")";
    }

    // `s`, the C++ for `v`, as the runtime's field `spec` holds it: a real is
    // a double to the .dil and a float to the runtime (dilc review 2026-10-28).
    static std::string for_field(const PropSpec* spec, const Expr& v, const std::string& s)
    {
        // (An int too: `opacity: count` gave the float an int, which cl warns
        // of at /W4 from inside dil.h's set_changed.)
        if (spec && spec->type == TypeKind::Real &&
            (v.type.kind == TypeKind::Real || v.type.kind == TypeKind::Int))
            return "(float)(" + s + ")";
        // A list of them, such as a ShapePath's dashPattern.
        if (spec && spec->type == TypeKind::List && spec->elem == TypeKind::Real)
            return "dil::floats(" + s + ")";
        return s;
    }

    // A width:/height: expression with each percentage literal read either as
    // its fraction (50% -> 0.5) or as 0. Evaluated in dp and left unscaled.
    // The same, keeping `outer` and `repeat`: a copy of a repeated block reads
    // the component's properties through o_, which a bare `self` loses.
    std::string with_pct(const Expr& e, bool as_fraction, const Ek& k) const
    {
        const bool saved = pct_unit_;
        pct_unit_ = as_fraction;
        std::string s = ex(e, k.scaled());
        pct_unit_ = saved;
        return s;
    }

    std::string with_pct(const Expr& e, bool as_fraction, const char* self = "") const
    {
        const bool saved = pct_unit_;
        pct_unit_ = as_fraction;
        std::string s = ex(e, Ek{ self, true });
        pct_unit_ = saved;
        return s;
    }

    static bool has_pct(const Expr& e)
    {
        if (e.kind == ExprKind::Number && e.unit == Unit::Percent)
            return true;
        for (const ExprPtr& a : e.a)
            if (has_pct(*a))
                return true;
        return false;
    }

    // Any value as a std::string, the way interpolation writes it: for `arg`,
    // which takes whatever a label could have shown.
    std::string as_string(const Expr& e, const Ek& k) const
    {
        if (e.type.kind == TypeKind::String)
            return ex(e, k);
        if (e.type.kind == TypeKind::Enum)
            return "std::string(dil_enum_name(" + ex(e, k) + "))";
        return "[&]() -> std::string { std::string dil_s0_; dil::append(dil_s0_, " + ex(e, k) +
               "); return dil_s0_; }()";
    }

    // One builtin, as the C++ it compiles to. Most are one call into
    // dil/runtime/dil_builtins.h or one arithmetic expression.
    std::string builtin(const Expr& e, const Ek& k) const
    {
        const Ek    plain = k.plain();
        const bool  as_int = e.type.kind == TypeKind::Int;
        const char* cast   = as_int ? "(int)(" : "(double)(";

        auto arg = [&](size_t i) { return i < e.a.size() ? ex(*e.a[i], plain) : std::string("0"); };
        // A number for the runtime, whose geometry, colours and canvas are
        // floats; `real` for Math, whose answers are the .dil's own doubles.
        auto num  = [&](size_t i) { return "(float)(" + arg(i) + ")"; };
        auto real = [&](size_t i) { return "(double)(" + arg(i) + ")"; };
        // An argument whose value is the call's: Math.max(10px, w) in a length
        // is still a length, so a px in it keeps its conversion.
        auto larg = [&](size_t i) { return i < e.a.size() ? ex(*e.a[i], k) : std::string("0"); };
        auto obj = [&]() { return e.object ? ex(*e.object, plain) : std::string("\"\""); };
        // An optional argument, or what stands in for it.
        auto numor = [&](size_t i, const char* d) { return i < e.a.size() ? num(i) : std::string(d); };
        auto intor = [&](size_t i, const char* d) {
            return i < e.a.size() ? "(int)(" + arg(i) + ")" : std::string(d);
        };

        switch (e.builtin)
        {
        // Canvas (F2). getContext() is free; the rest are a
        // CanvasContext's own methods, real ones on dil::CanvasContext
        // (dil_canvas.h), so they mutate the local they are called on in
        // place, as ctx.beginPath(); ctx.moveTo(...) needs.
        case Builtin::CanvasGetContext:  return "dil::canvas_get_context(" + arg(0) + ")";
        case Builtin::CanvasReset:       return "(" + obj() + ").reset()";
        case Builtin::CanvasBeginPath:   return "(" + obj() + ").beginPath()";
        case Builtin::CanvasClosePath:   return "(" + obj() + ").closePath()";
        case Builtin::CanvasStroke:      return "(" + obj() + ").stroke()";
        case Builtin::CanvasFill:        return "(" + obj() + ").fill()";
        case Builtin::CanvasMoveTo:
            return "(" + obj() + ").moveTo(" + num(0) + ", " + num(1) + ")";
        case Builtin::CanvasLineTo:
            return "(" + obj() + ").lineTo(" + num(0) + ", " + num(1) + ")";
        case Builtin::CanvasBezierCurveTo:
            return "(" + obj() + ").bezierCurveTo(" + num(0) + ", " + num(1) + ", " + num(2) +
                   ", " + num(3) + ", " + num(4) + ", " + num(5) + ")";
        // The rest of Context2D: a method of the same name on
        // dil::CanvasContext (or CanvasGradient, CanvasStyle), numbers as floats.
        case Builtin::CanvasMethod:
        {
            std::string s = "(" + obj() + ")." + e.text + "(";
            for (size_t i = 0; i < e.a.size(); ++i)
            {
                const TypeKind t = e.a[i]->type.kind;
                const bool reals = t == TypeKind::List && e.a[i]->type.elem &&
                                   e.a[i]->type.elem->kind == TypeKind::Real;
                s += (i ? ", " : "") + ((t == TypeKind::Real || t == TypeKind::Int) ? num(i)
                                        : reals ? "dil::floats(" + arg(i) + ")" : arg(i));
            }
            return s + ")";
        }

        case Builtin::Min:
        case Builtin::Max:
        {
            // Math.min(a, b, c) is min(min(a, b), c).
            const char* fn = e.builtin == Builtin::Min ? "dil::min_of(" : "dil::max_of(";
            std::string s  = std::string(cast) + larg(0) + ")";
            for (size_t i = 1; i < e.a.size(); ++i)
                s = fn + s + ", " + cast + larg(i) + "))";
            return s;
        }
        case Builtin::Abs:
            return "dil::abs_of(" + std::string(cast) + larg(0) + "))";

        // The conversions to int. An int already is one.
        case Builtin::Floor:
        case Builtin::Ceil:
        case Builtin::Round:
        case Builtin::Trunc:
        {
            if (!e.a.empty() && e.a[0]->type.kind == TypeKind::Int)
                return "(" + larg(0) + ")";
            const char* fn = e.builtin == Builtin::Floor ? "floor_i"
                           : e.builtin == Builtin::Ceil  ? "ceil_i"
                           : e.builtin == Builtin::Round ? "round_i" : "trunc_i";
            return "dil::" + std::string(fn) + "((double)(" + larg(0) + "))";
        }

        case Builtin::Sqrt:  return "std::sqrt(" + real(0) + ")";
        case Builtin::Sin:   return "std::sin(" + real(0) + ")";
        case Builtin::Cos:   return "std::cos(" + real(0) + ")";
        case Builtin::Pow:   return "std::pow(" + real(0) + ", " + real(1) + ")";
        case Builtin::Atan2: return "std::atan2(" + real(0) + ", " + real(1) + ")";
        // Math.log/Math.exp: natural log/exp, the same
        // shape as Math.pow/Math.sqrt above -- Knob's exponential-curve
        // parameters (osc.freq, flt.cutoff, ...) need to invert
        // `v = min * (max/min)^pos` and neither side of that has a rational
        // closed form without one.
        case Builtin::Log:   return "std::log(" + real(0) + ")";
        case Builtin::Exp:   return "std::exp(" + real(0) + ")";
        case Builtin::PI:    return "3.141592653589793";
        // The rest of JavaScript's Math (dilc review 2026-10-19).
        case Builtin::Tan:   return "std::tan(" + real(0) + ")";
        case Builtin::Asin:  return "std::asin(" + real(0) + ")";
        case Builtin::Acos:  return "std::acos(" + real(0) + ")";
        case Builtin::Atan:  return "std::atan(" + real(0) + ")";
        case Builtin::Log2:  return "std::log2(" + real(0) + ")";
        case Builtin::Log10: return "std::log10(" + real(0) + ")";
        case Builtin::Cbrt:  return "dil::cbrt_of(" + real(0) + ")";
        case Builtin::Sign:
            return e.type.kind == TypeKind::Int ? "dil::sign_i(" + larg(0) + ")"
                                                : "dil::sign_f(" + real(0) + ")";
        case Builtin::Hypot:
        {
            std::string s = "std::sqrt(0.0";
            for (size_t i = 0; i < e.a.size(); ++i)
                s += " + dil::sq(" + real(i) + ")";
            return s + ")";
        }
        case Builtin::Random: return "dil::random01()";

        // Dil.rgba(r, g, b) is opaque.
        case Builtin::Rgba:
            return "dil::rgba(" + num(0) + ", " + num(1) + ", " + num(2) + ", " +
                   (e.a.size() > 3 ? num(3) : std::string("1.0f")) + ")";
        case Builtin::Hsla:
            return "dil::hsla(" + num(0) + ", " + num(1) + ", " + num(2) + ", " +
                   (e.a.size() > 3 ? num(3) : std::string("1.0f")) + ")";
        case Builtin::Hsva:
            return "dil::hsva(" + num(0) + ", " + num(1) + ", " + num(2) + ", " +
                   (e.a.size() > 3 ? num(3) : std::string("1.0f")) + ")";
        case Builtin::Oklch:
            return "dil::oklch(" + num(0) + ", " + num(1) + ", " + num(2) + ", " +
                   (e.a.size() > 3 ? num(3) : std::string("1.0f")) + ")";
        case Builtin::OklchL:      return "dil::oklch_l(" + arg(0) + ")";
        case Builtin::OklchC:      return "dil::oklch_c(" + arg(0) + ")";
        case Builtin::OklchH:      return "dil::oklch_h(" + arg(0) + ")";
        case Builtin::Luminance:   return "dil::luminance(" + arg(0) + ")";
        case Builtin::Contrasting: return "dil::contrasting(" + arg(0) + ", " + num(1) + ")";
        case Builtin::ColorEqual:
            return "((" + arg(0) + ") == (" + arg(1) + "))";
        case Builtin::Darker:
            return "dil::darker(" + arg(0) + ", " + (e.a.size() > 1 ? num(1) : "2.0f") + ")";
        case Builtin::Lighter:
            return "dil::lighter(" + arg(0) + ", " + (e.a.size() > 1 ? num(1) : "1.5f") + ")";
        case Builtin::Tint:
            return "dil::tint(" + arg(0) + ", " + arg(1) + ")";
        case Builtin::Alpha:
            return "dil::alpha(" + arg(0) + ", " + num(1) + ")";
        case Builtin::MaterialColor:
            return "dil::material_color((int)(" + arg(0) + "), (int)(" + arg(1) + "))";
        case Builtin::MaterialShade:
            return "dil::material_shade(" + arg(0) + ", (int)(" + arg(1) + "), " + arg(2) + ")";
        case Builtin::MaterialShadowOffset:
            return "dil::material_shadow(0, (int)(" + num(0) + "), (int)(" + num(1) + "))";
        case Builtin::MaterialShadowBlur:
            return "dil::material_shadow(1, (int)(" + num(0) + "), (int)(" + num(1) + "))";
        case Builtin::MaterialShadowSpread:
            return "dil::material_shadow(2, (int)(" + num(0) + "), (int)(" + num(1) + "))";

        case Builtin::MakePoint:
            return "dil::Point{ " + num(0) + ", " + num(1) + " }";
        case Builtin::MakeSize:
            return "dil::Size{ " + num(0) + ", " + num(1) + " }";
        case Builtin::MakeRect:
            return "dil::Rect{ " + num(0) + ", " + num(1) + ", " + num(2) + ", " + num(3) + " }";
        case Builtin::MakeVector2D:
            return "dil::Vector2D{ " + num(0) + ", " + num(1) + " }";
        case Builtin::MakeVector3D:
            return "dil::Vector3D{ " + num(0) + ", " + num(1) + ", " + num(2) + " }";
        case Builtin::MakeVector4D:
            return "dil::Vector4D{ " + num(0) + ", " + num(1) + ", " + num(2) + ", " + num(3) + " }";
        case Builtin::MakeMatrix4x4:
        {
            if (e.a.size() != 16)
                return "dil::Matrix4x4{}";
            std::string s = "dil::Matrix4x4{ ";
            for (size_t i = 0; i < 16; ++i)
                s += (i ? ", " : "") + num(i);
            return s + " }";
        }

        // dil::i18n::tr(context, disambiguation, source, n) -- both
        // builtins funnel into the one runtime lookup, whichever argument
        // positions they were written with; n < 0 means "no plural count was
        // given, use the singular/only form."
        case Builtin::DTr:
        case Builtin::DTranslate:
        {
            const bool  translate = e.builtin == Builtin::DTranslate;
            const int   first     = translate ? 2 : 1;    // where source is
            const int   argc      = (int)e.a.size();
            const std::string context = translate ? arg(0) : std::string("\"\"");
            const std::string disamb  = argc > first ? arg((size_t)first) : std::string("\"\"");
            const std::string source  = arg((size_t)(first - 1));
            const std::string count   = argc > first + 1
                                       ? "(int)(" + arg((size_t)(first + 1)) + ")" : "-1";
            return "dil::i18n::tr(" + context + ", " + disamb + ", " + source + ", " + count + ")";
        }

        // Queued, and a frame asked for: work queued after this frame's later
        // pass (a component's onCompleted, a model callback) runs in the next
        // one rather than waiting for some other reason to draw.
        case Builtin::CallLater:
            return "(" + std::string(k.out()) + "later_ |= 1ull << " + std::to_string(e.prop_index) +
                   ", dil::want_next_frame())";

        // A model's rows as the text of one field.
        case Builtin::Project:
            if (!e.field)
                return arg(0);
            return "dil::project_text(" + arg(0) + ", [](const auto& dil_r_) { std::string dil_s0_; "
                   "dil::append(dil_s0_, dil_r_." + e.field->cxx + "); return dil_s0_; })";

        // The platform, from a handler. Both go through the host
        // hooks dil/runtime/dil_screen.h holds; with no host wired up, opening
        // a URL says false and the clipboard is process-local.
        case Builtin::OpenUrlExternally:
            return "dil::url::open_external(" + arg(0) + ")";
        case Builtin::ClipboardSetText:
            return "dil::clipboard::set_text(" + arg(0) + ")";
        case Builtin::ClipboardSetImage:
            return "dil::clipboard::set_image(" + arg(0) + ")";
        case Builtin::ClipboardSaveImage:
            return "dil::clipboard::save_image(" + arg(0) + ")";
        case Builtin::ClipboardSetFiles:
            return "dil::clipboard::set_files(" + arg(0) + ")";
        case Builtin::ClipboardSetHtml:
            return "dil::clipboard::set_html(" + arg(0) + ", " + (e.a.size() > 1 ? arg(1) : std::string("std::string()")) + ")";
        case Builtin::ClipboardSetData:
            return "dil::clipboard::set_data(" + arg(0) + ", " + arg(1) + ")";
        case Builtin::ClipboardHasFormat:
            return "dil::clipboard::has_format(" + arg(0) + ")";
        case Builtin::ClipboardData:
            return "dil::clipboard::data(" + arg(0) + ")";
        case Builtin::PlatformSetFullScreen:
            return "dil::platform::set_full_screen(" + arg(0) + ")";
        case Builtin::PlatformSetKeepAwake:
            return "dil::platform::set_keep_awake(" + arg(0) + ")";
        case Builtin::PlatformSetEdgeToEdge:
            return "dil::platform::set_edge_to_edge(" + arg(0) + ")";
        case Builtin::PlatformSetHideNavigationBar:
            return "dil::platform::set_hide_navigation(" + arg(0) + ")";
        case Builtin::PlatformSetTopGapColor:
            return "dil::platform::set_top_gap_color((" + arg(0) + ").u32())";
        case Builtin::PlatformVibrate:
            return "dil::platform::vibrate(" + arg(0) + ")";
        case Builtin::PlatformHasPermission:
            return "dil::platform::has_permission(" + arg(0) + ")";
        case Builtin::PlatformRequestPermission:
        {
            // The names as one array: an initializer_list's lives to the end
            // of the full expression, which is the call.
            std::string names;
            for (size_t i = 0; i < e.a.size(); ++i)
                names += (i ? ", " : "") + std::string("std::string(") + arg(i) + ")";
            return "dil::platform::request_permissions(std::initializer_list<std::string>{ " + names +
                   " }.begin(), " + std::to_string(e.a.size()) + ")";
        }
        case Builtin::ToastShow:
            return "dil::toast::show(" + arg(0) + ", " + (e.a.size() > 1 ? arg(1) : std::string("0")) + ")";

        // Dil/notify/dil_notify.h and dil/work/dil_work.h.
        case Builtin::SystemToastShow:
            return "dil::toast::system_show(" + arg(0) + ", " + (e.a.size() > 1 ? arg(1) : std::string("0")) + ")";
        case Builtin::NotificationShow:
            return "dil::notify::show_simple(" + arg(0) + ", " + arg(1) + ", " +
                   (e.a.size() > 2 ? arg(2) : std::string("std::string()")) + ")";
        // schedule() is given a date, which is the only thing in a .dil that
        // holds a moment to the millisecond; scheduleIn() a delay.
        case Builtin::NotificationSchedule:
            return "dil::notify::schedule_at(" + arg(0) + ", " + arg(1) + ", (double)dil::date_to_epoch_ms(" +
                   arg(2) + "), " + (e.a.size() > 3 ? arg(3) : std::string("std::string()")) + ")";
        case Builtin::NotificationScheduleIn:
            return "dil::notify::schedule_in(" + arg(0) + ", " + arg(1) + ", (double)(" + arg(2) + "), " +
                   (e.a.size() > 3 ? arg(3) : std::string("std::string()")) + ")";
        case Builtin::NotificationCancel:
            return "dil::notify::cancel((int)(" + arg(0) + "))";
        case Builtin::NotificationCancelAll:
            return "dil::notify::cancel_all()";
        case Builtin::NotificationRequestPermission:
            return "dil::notify::request_permission(nullptr)";
        case Builtin::WorkSchedule:
        case Builtin::WorkSchedulePeriodic:
            return "dil::work::schedule_simple(" + arg(0) + ", " + arg(1) + ", " +
                   (e.builtin == Builtin::WorkSchedule ? "(double)(" + (e.a.size() > 2 ? arg(2) : std::string("0")) + "), 0.0"
                                                 : "0.0, (double)(" + (e.a.size() > 2 ? arg(2) : std::string("0")) + ")") +
                   ")";
        case Builtin::WorkCancel:
            return "dil::work::cancel(" + arg(0) + ")";
        case Builtin::WorkDownload:
        case Builtin::WorkSystemDownload:
            return std::string(e.builtin == Builtin::WorkDownload ? "dil::work::download_simple("
                                                            : "dil::work::system_download_simple(") +
                   arg(0) + ", " + arg(1) + ", " + (e.a.size() > 2 ? arg(2) : std::string("std::string()")) + ")";
        case Builtin::WorkCancelDownload:
            return "dil::work::cancel_download((int64_t)(" + arg(0) + "))";

        // Dil.taskbarProgress.* (dil/taskbar/dil_taskbar_progress.h): a Window
        // left out is the app's own (null).
        case Builtin::TaskbarAvailable:
            return "dil::taskbar_progress::available()";
        case Builtin::TaskbarStart:
        case Builtin::TaskbarPause:
        case Builtin::TaskbarError:
        case Builtin::TaskbarEnd:
        {
            const char* fn = e.builtin == Builtin::TaskbarStart   ? "start"
                           : e.builtin == Builtin::TaskbarPause   ? "pause"
                           : e.builtin == Builtin::TaskbarError   ? "error"
                                                                  : "end";
            return std::string("dil::taskbar_progress::") + fn + "(" +
                   (e.a.empty() ? std::string("nullptr") : arg(0)) + ")";
        }
        case Builtin::TaskbarSet:
            return "dil::taskbar_progress::set((double)(" + arg(0) + "), " +
                   (e.a.size() > 1 ? arg(1) : std::string("nullptr")) + ")";

        // Dates, in dil/runtime/dil_date.h.
        case Builtin::DateNow:
            return e.a.empty() ? std::string("dil::date_now()")
                               : "dil::date_now_in(std::string(" + arg(0) + "))";
        case Builtin::DateToday:   return "dil::date_today()";
        case Builtin::DateInvalid: return "dil::Date{}";
        case Builtin::DateFromString:
            return e.a.size() > 1 ? "dil::date_from_string(std::string(" + arg(0) + "), std::string(" + arg(1) + "))"
                                  : "dil::date_from_string(std::string(" + arg(0) + "))";
        // An unknown zone is handle -1, which makes no date.
        case Builtin::DateFromMs:
        case Builtin::DateFromSecs:
        {
            const std::string ms = e.builtin == Builtin::DateFromMs
                                       ? "(int64_t)(double)(" + arg(0) + ")"
                                       : "(int64_t)((double)(" + arg(0) + ") * 1000.0)";
            return e.a.size() > 1 ? "dil::date_from_epoch_ms(" + ms + ", dil::date_zone(std::string(" + arg(1) + ")))"
                                  : "dil::date_from_epoch_ms(" + ms + ")";
        }
        case Builtin::DateLeapYearOf:    return "dil::date_is_leap_year((int)(" + arg(0) + "))";
        case Builtin::DateDaysInYearOf:  return "dil::date_days_in_year((int)(" + arg(0) + "))";
        case Builtin::DateWeeksInYearOf: return "dil::date_weeks_in_year((int)(" + arg(0) + "))";
        case Builtin::DateDaysInMonthOf:
            return "dil::date_days_in_month((int)(" + arg(0) + "), (int)(" + arg(1) + "))";
        case Builtin::DateLocalZone: return "dil::date_local_zone()";
        case Builtin::DateZones:     return "dil::date_zones()";
        case Builtin::DateFormatDuration:
            return "dil::date_format_duration((int64_t)(double)(" + arg(0) + "))";
        case Builtin::DateFormatRelative:
            return "dil::date_format_relative((int)(" + arg(0) + "), std::string(" + arg(1) + "))";
        case Builtin::DateYmd:
        {
            std::string s = "dil::date_from_ymd(";
            for (size_t i = 0; i < e.a.size(); ++i)
                s += (i ? ", (int)(" : "(int)(") + arg(i) + ")";
            return s + ")";
        }
        case Builtin::DateMonthName:
            return "dil::date_month_name((int)(" + arg(0) + "), " +
                   (e.a.size() > 1 ? "(int)(" + arg(1) + ")" : std::string("0")) + ")";
        case Builtin::DateDayName:
            return "dil::date_day_name((int)(" + arg(0) + "), " +
                   (e.a.size() > 1 ? "(int)(" + arg(1) + ")" : std::string("0")) + ")";
        case Builtin::DateFirstDay: return "dil::date_first_day_of_week()";
        case Builtin::FormatDate:
            return "dil::date_format(" + arg(0) + ", " +
                   (e.a.size() > 1 && e.a[1]->type.kind == TypeKind::String
                        ? "std::string(" + arg(1) + ")" : "(int)(" + arg(1) + ")") + ")";
        case Builtin::FormatTime:
            return e.a.size() > 1 && e.a[1]->type.kind == TypeKind::String
                       ? "dil::date_format(" + arg(0) + ", std::string(" + arg(1) + "))"
                       : "dil::date_time_format(" + arg(0) + ", (int)(" + arg(1) + "))";
        // A pattern writes both; a Locale format is the date's, then the time's.
        case Builtin::FormatDateTime:
            return e.a.size() > 1 && e.a[1]->type.kind == TypeKind::String
                       ? "dil::date_format(" + arg(0) + ", std::string(" + arg(1) + "))"
                       : "dil::date_format_date_time(" + arg(0) + ", (int)(" + arg(1) + "))";
        case Builtin::LocaleTimeFormat:
            return "dil::date_time_pattern((int)(" + arg(0) + "))";
        // Dil.locale(name): the Locale, as its name.
        case Builtin::MakeLocale:
            return "dil::i18n::dil_locale_name(" +
                   (e.a.empty() ? std::string("std::string()") : "std::string(" + arg(0) + ")") + ")";
        case Builtin::LocaleMonthName:
        case Builtin::LocaleStandaloneMonthName:
        case Builtin::LocaleDayName:
        case Builtin::LocaleStandaloneDayName:
        {
            const bool month = e.builtin == Builtin::LocaleMonthName || e.builtin == Builtin::LocaleStandaloneMonthName;
            const bool alone = e.builtin == Builtin::LocaleStandaloneMonthName ||
                               e.builtin == Builtin::LocaleStandaloneDayName;
            return std::string(month ? "dil::date_month_name_in(" : "dil::date_day_name_in(") + "std::string(" +
                   obj() + "), (int)(" + arg(0) + "), " + (e.a.size() > 1 ? "(int)(" + arg(1) + ")" : "0") +
                   ", " + (alone ? "true" : "false") + ")";
        }
        case Builtin::LocaleFromString:
            return "dil::i18n::parse_number_as(std::string(" + arg(0) + "), std::string(" + arg(1) + "))";
        case Builtin::CalendarDays:
            return "dil::date_calendar_days((int)(" + arg(0) + "), (int)(" + arg(1) + "))";
        case Builtin::CalendarWeekdays: return "dil::date_calendar_weekdays()";
        case Builtin::DateYear:       return "dil::date_year(" + obj() + ")";
        case Builtin::DateMonth:      return "dil::date_month(" + obj() + ")";
        case Builtin::DateDay:        return "dil::date_day(" + obj() + ")";
        case Builtin::DateWeekday:    return "dil::date_weekday(" + obj() + ")";
        case Builtin::DateHours:      return "dil::date_hours(" + obj() + ")";
        case Builtin::DateMinutes:    return "dil::date_minutes(" + obj() + ")";
        case Builtin::DateSeconds:    return "dil::date_seconds(" + obj() + ")";
        case Builtin::DateMillis:     return "dil::date_millis(" + obj() + ")";
        case Builtin::DateIsValid:    return "(" + obj() + ").valid()";
        case Builtin::DateStartOfDay: return "dil::date_start_of_day(" + obj() + ")";
        case Builtin::DateAddDays:
            return "dil::date_add_days(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateAddMonths:
            return "dil::date_add_months(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateDaysTo:     return "dil::date_days_to(" + obj() + ", " + arg(0) + ")";
        case Builtin::DateSameDay:    return "dil::date_same_day(" + obj() + ", " + arg(0) + ")";
        case Builtin::DateGetTime:    return "(double)dil::date_to_epoch_ms(" + obj() + ")";
        case Builtin::DateTzOffset:   return "(-dil::date_utc_offset(" + obj() + "))";
        case Builtin::DateUtcOffset:  return "dil::date_utc_offset(" + obj() + ")";
        case Builtin::DateIsDst:      return "dil::date_is_dst(" + obj() + ")";
        case Builtin::DateZoneId:     return "dil::date_zone_id(" + obj() + ")";
        case Builtin::DateToZone:     return "dil::date_to_zone(" + obj() + ", std::string(" + arg(0) + "))";
        case Builtin::DateWithZone:   return "dil::date_with_zone(" + obj() + ", std::string(" + arg(0) + "))";
        case Builtin::DateToUtc:      return "dil::date_to_utc(" + obj() + ")";
        case Builtin::DateToLocal:    return "dil::date_to_local(" + obj() + ")";
        case Builtin::DateToIsoString: return "dil::date_to_iso_string(" + obj() + ")";
        case Builtin::DateDayOfYear:  return "dil::date_day_of_year(" + obj() + ")";
        case Builtin::DateWeekNumber: return "dil::date_iso_week(" + obj() + ")";
        case Builtin::DateWeekYear:   return "dil::date_iso_week_year(" + obj() + ")";
        case Builtin::DateDaysInMonth:
            return "[&](const dil::Date& d_) { return d_.valid() ? dil::date_days_in_month(dil::date_year(d_), "
                   "dil::date_month(d_)) : 0; }(" + obj() + ")";
        case Builtin::DateIsLeapYear:
            return "[&](const dil::Date& d_) { return d_.valid() && dil::date_is_leap_year(dil::date_year(d_)); }(" +
                   obj() + ")";
        case Builtin::DateAddYears:   return "dil::date_add_years(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateAddHours:
            return "dil::date_add_ms(" + obj() + ", (int64_t)((double)(" + arg(0) + ") * 3600000.0))";
        case Builtin::DateAddMinutes:
            return "dil::date_add_ms(" + obj() + ", (int64_t)((double)(" + arg(0) + ") * 60000.0))";
        case Builtin::DateAddSecs:
            return "dil::date_add_ms(" + obj() + ", (int64_t)((double)(" + arg(0) + ") * 1000.0))";
        case Builtin::DateAddMSecs:
            return "dil::date_add_ms(" + obj() + ", (int64_t)(double)(" + arg(0) + "))";
        case Builtin::DateWithYear:   return "dil::date_with_year(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateWithMonth:  return "dil::date_with_month(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateWithDate:   return "dil::date_with_day(" + obj() + ", (int)(" + arg(0) + "))";
        case Builtin::DateWithTime:
        {
            std::string s = "dil::date_with_time(" + obj();
            for (size_t i = 0; i < e.a.size(); ++i)
                s += ", (int)(" + arg(i) + ")";
            return s + ")";
        }
        case Builtin::DateEndOfDay:     return "dil::date_end_of_day(" + obj() + ")";
        case Builtin::DateStartOfWeek:  return "dil::date_start_of_week(" + obj() + ")";
        case Builtin::DateEndOfWeek:    return "dil::date_end_of_week(" + obj() + ")";
        case Builtin::DateStartOfMonth: return "dil::date_start_of_month(" + obj() + ")";
        case Builtin::DateEndOfMonth:   return "dil::date_end_of_month(" + obj() + ")";
        case Builtin::DateStartOfYear:  return "dil::date_start_of_year(" + obj() + ")";
        case Builtin::DateEndOfYear:    return "dil::date_end_of_year(" + obj() + ")";
        case Builtin::DateMonthsTo:   return "dil::date_months_to(" + obj() + ", " + arg(0) + ")";
        case Builtin::DateYearsTo:    return "dil::date_years_to(" + obj() + ", " + arg(0) + ")";
        // secsTo counts whole seconds.
        // Whole seconds, cut toward zero: secsTo is msecsTo / 1000.
        case Builtin::DateSecsTo:     return "(double)(dil::date_ms_to(" + obj() + ", " + arg(0) + ") / 1000)";
        case Builtin::DateMSecsTo:    return "(double)dil::date_ms_to(" + obj() + ", " + arg(0) + ")";
        case Builtin::DateToRelative:
            return e.a.empty() ? "dil::date_relative(" + obj() + ")"
                               : "dil::date_relative(" + obj() + ", " + arg(0) + ")";

        case Builtin::Length:      return "dil::str_length(" + obj() + ")";
        case Builtin::ToUpperCase: return "dil::str_upper(" + obj() + ")";
        case Builtin::ToLowerCase: return "dil::str_lower(" + obj() + ")";
        case Builtin::Trim:        return "dil::str_trim(" + obj() + ")";
        case Builtin::StartsWith:  return "dil::str_starts_with(" + obj() + ", " + arg(0) + ")";
        case Builtin::EndsWith:    return "dil::str_ends_with(" + obj() + ", " + arg(0) + ")";
        case Builtin::Includes:    return "dil::str_includes(" + obj() + ", " + arg(0) + ")";
        case Builtin::Slice:
            return e.a.size() > 1 ? "dil::str_slice(" + obj() + ", " + arg(0) + ", " + arg(1) + ")"
                 : e.a.empty()    ? "dil::str_slice(" + obj() + ", 0)"
                                  : "dil::str_slice(" + obj() + ", " + arg(0) + ")";
        case Builtin::Arg:
            // A number keeps its type, so a %L1 can write it the language's way.
            if (!e.a.empty() && (e.a[0]->type.kind == TypeKind::Int || e.a[0]->type.kind == TypeKind::Real))
                return "dil::str_arg_num(" + obj() + ", " +
                       std::string(e.a[0]->type.kind == TypeKind::Int ? "(int)(" : "(double)(") +
                       ex(*e.a[0], plain) + "))";
            return "dil::str_arg(" + obj() + ", " +
                   (e.a.empty() ? std::string("\"\"") : as_string(*e.a[0], plain)) + ")";
        case Builtin::TrimStart:   return "dil::str_trim_start(" + obj() + ")";
        case Builtin::TrimEnd:     return "dil::str_trim_end(" + obj() + ")";
        case Builtin::Substring:
            return "dil::str_substring(" + obj() + ", " + arg(0) +
                   (e.a.size() > 1 ? ", " + arg(1) : std::string()) + ")";
        case Builtin::CharAt:      return "dil::str_char_at(" + obj() + ", " + arg(0) + ")";
        case Builtin::At:          return "dil::str_at(" + obj() + ", " + arg(0) + ")";
        case Builtin::CodePointAt: return "dil::str_code_point_at(" + obj() + ", " + arg(0) + ")";
        case Builtin::IndexOf:
            return "dil::str_index_of(" + obj() + ", " + arg(0) +
                   (e.a.size() > 1 ? ", " + arg(1) : std::string()) + ")";
        case Builtin::LastIndexOf:
            return "dil::str_last_index_of(" + obj() + ", " + arg(0) +
                   (e.a.size() > 1 ? ", " + arg(1) : std::string()) + ")";
        case Builtin::Repeat:      return "dil::str_repeat(" + obj() + ", " + arg(0) + ")";
        case Builtin::PadStart:
        case Builtin::PadEnd:
            return std::string(e.builtin == Builtin::PadStart ? "dil::str_pad_start("
                                                              : "dil::str_pad_end(") +
                   obj() + ", " + arg(0) + (e.a.size() > 1 ? ", " + arg(1) : std::string()) + ")";
        case Builtin::ToFloat:
            return "dil::str_to_float(" + obj() + ", dil::i18n::decimal_separator())";
        case Builtin::IsFloat:
            return "dil::str_is_float(" + obj() + ", dil::i18n::decimal_separator())";
        case Builtin::ToInt:       return "dil::str_to_int(" + obj() + ")";
        case Builtin::IsInt:       return "dil::str_is_int(" + obj() + ")";
        case Builtin::ParseInt:
            return "dil::js_parse_int(" + obj() + ", " + (e.a.empty() ? std::string("0") : arg(0)) + ")";
        case Builtin::ParseFloat:  return "dil::js_parse_float(" + obj() + ")";
        case Builtin::EqualsIgnoreCase:
            return "dil::str_equals_ignore_case(" + obj() + ", " + arg(0) + ")";
        case Builtin::CompareIgnoreCase:
            return "dil::str_compare_ignore_case(" + obj() + ", " + arg(0) + ")";
        case Builtin::LocaleCompare:
            return "dil::str_locale_compare(" + obj() + ", " + arg(0) +
                   (e.a.size() > 1 ? ", " + arg(1) : std::string()) +
                   (e.a.size() > 2 ? ", " + arg(2) : std::string()) + ")";
        case Builtin::Normalize:
            return "dil::str_normalize(" + obj() + (e.a.empty() ? std::string() : ", " + arg(0)) + ")";
        case Builtin::ToLocaleUpperCase:
            return "dil::str_locale_upper(" + obj() + (e.a.empty() ? std::string() : ", " + arg(0)) + ")";
        case Builtin::ToLocaleLowerCase:
            return "dil::str_locale_lower(" + obj() + (e.a.empty() ? std::string() : ", " + arg(0)) + ")";

        // A string or a regexp, told apart by type now.
        case Builtin::Split:
        {
            const bool re = !e.a.empty() && e.a[0]->type.kind == TypeKind::Struct;
            return std::string(re ? "dil::regex_split(" : "dil::str_split(") + obj() + ", " +
                   arg(0) + (e.a.size() > 1 ? ", " + arg(1) : std::string()) + ")";
        }
        case Builtin::Replace:
        case Builtin::ReplaceAll:
        {
            const bool all = e.builtin == Builtin::ReplaceAll;
            if (!e.a.empty() && e.a[0]->type.kind == TypeKind::Struct)
                return "dil::regex_replace(" + obj() + ", " + arg(0) + ", " + arg(1) + ", " +
                       (all ? "true" : "false") + ")";
            return std::string(all ? "dil::str_replace_all(" : "dil::str_replace(") + obj() +
                   ", " + arg(0) + ", " + arg(1) + ")";
        }
        case Builtin::Match:  return "dil::regex_match(" + obj() + ", " + arg(0) + ")";
        case Builtin::Search: return "dil::regex_search(" + obj() + ", " + arg(0) + ")";

        // xs.join(sep): a list of strings is joined as it is; anything else is
        // written out first, as interpolation writes it.
        case Builtin::ConsoleLog:
            if (e.text == "warn" || e.text == "error" || e.text == "debug")
                return "dil::console_log(" + arg(0) + ", " +
                       (e.text == "warn" ? "2" : e.text == "error" ? "3" : "0") + ")";
            return "dil::console_log(" + arg(0) + ")";

        case Builtin::ListConcat:
        {
            const std::string r = "dil_r" + std::to_string(tmp_++) + "_";
            return "[&]() { auto " + r + " = " + obj() + "; " + bind_of(e.a.empty() ? nullptr : e.a[0].get()) +
                   "dil_b_ = " + arg(0) + "; " + r +
                   ".insert(" + r + ".end(), dil_b_.begin(), dil_b_.end()); return " + r + "; }()";
        }

        case Builtin::ListIndexOf:
        case Builtin::ListIncludes:
        {
            const std::string xs = "dil_xs" + std::to_string(tmp_++) + "_";
            // The key is worked out once, as JavaScript does, not per element.
            const std::string key = "dil_k" + std::to_string(tmp_++) + "_";
            const std::string found =
                "[&]() -> int { " + bind_of(e.object.get()) + xs + " = " + obj() + "; const auto& " + key + " = " +
                arg(0) + "; for (size_t dil_i_ = 0; dil_i_ < " + xs +
                ".size(); ++dil_i_) if (" + xs + "[dil_i_] == " + key + ") return (int)dil_i_; return -1; }()";
            return e.builtin == Builtin::ListIndexOf ? found : "(" + found + " >= 0)";
        }

        case Builtin::MapContains:
        {
            const std::string m = "dil_m" + std::to_string(tmp_++) + "_";
            return "[&]() { " + bind_of(e.object.get()) + m + " = " + obj() + "; return " + m + ".find(" + arg(0) +
                   ") != " + m + ".end(); }()";
        }

        case Builtin::MapKeys:
        {
            const std::string m  = "dil_m" + std::to_string(tmp_++) + "_";
            const std::string r  = "dil_r" + std::to_string(tmp_++) + "_";
            const std::string kt = e.type.elem ? cxx_type(*e.type.elem) : std::string("int");
            return "[&]() { " + bind_of(e.object.get()) + m + " = " + obj() + "; std::vector<" + kt + "> " + r +
                   "; " + r + ".reserve(" + m + ".size()); for (const auto& dil_kv_ : " + m + ") " + r +
                   ".push_back(dil_kv_.first); return " + r + "; }()";
        }

        case Builtin::Join:
        {
            const std::string sep = e.a.empty() ? std::string("\",\"") : arg(0);
            const Type el = e.object && e.object->type.elem ? *e.object->type.elem : Type::Unknown;
            if (el.kind == TypeKind::String)
                return "dil::str_join(" + obj() + ", " + sep + ")";
            const std::string v = el.kind == TypeKind::Enum ? "dil_enum_name(dil_v_)" : "dil_v_";
            return "[&]() -> std::string { std::string dil_s0_; bool dil_first_ = true; "
                   "const std::string dil_sep_ = " + sep + "; " + bind_of(e.object.get()) + "dil_l0_ = " +
                   obj() + "; for (const auto& dil_v_ : dil_l0_) { if (!dil_first_) dil_s0_ += dil_sep_; dil_first_ = false; dil::append(dil_s0_, " + v +
                   "); } return dil_s0_; }()";
        }

        case Builtin::StandardLocations:
            return "dil::platform::standard_locations((int)(" + arg(0) + "))";

        case Builtin::FromCodePoint:
        {
            std::string s = "dil::str_from_code_points({";
            for (size_t i = 0; i < e.a.size(); ++i)
                s += (i ? ", (int)(" : " (int)(") + arg(i) + ")";
            return s + " })";
        }
        case Builtin::EncodeUriComponent: return "dil::url_encode(" + arg(0) + ")";
        case Builtin::DecodeUriComponent: return "dil::url_decode(" + arg(0) + ")";
        case Builtin::Btoa:               return "dil::base64_encode(" + arg(0) + ")";
        case Builtin::Atob:               return "dil::base64_decode(" + arg(0) + ")";

        // A pattern written out is one of the file's compiled matchers; one
        // made while running goes to the REGEX runtime.
        case Builtin::RegExp:
            if (e.regex >= 0)
                return regex_value(e.regex);
            return "dil::regex_runtime(" + arg(0) + ", " +
                   (e.a.size() > 1 ? arg(1) : std::string("std::string()")) + ")";
        case Builtin::RegexTest:
            return "dil::regex_test(" + obj() + ", " + arg(0) + ")";
        case Builtin::RegexExec:
            return "dil::regex_exec(" + obj() + ", " + arg(0) + ")";
        case Builtin::MatchAll:
            return "dil::regex_match_all(" + obj() + ", " + arg(0) + ")";
        case Builtin::RegexGroup:
            return "(" + obj() + ").group(" + arg(0) + ")";

        case Builtin::NumberToString:
            if (!e.a.empty())
                return "dil::int_to_string((int)(" + obj() + "), " + arg(0) + ")";
            return e.object ? as_string(*e.object, plain) : std::string("std::string()");

        case Builtin::ToFixed:
            return "dil::to_fixed(" + (e.object ? "(double)(" + obj() + ")" : std::string("0.0")) +
                   ", " + (e.a.empty() ? std::string("0") : arg(0)) + ")";
        // The form, with a locale: format_number_as(value, locale, format, precision).
        case Builtin::ToLocaleString:
            if (!e.a.empty())
                return "dil::i18n::format_number_as((double)(" + (e.object ? obj() : std::string("0.0")) +
                       "), std::string(" + arg(0) + "), " +
                       (e.a.size() > 1 ? "std::string(" + arg(1) + ")" : std::string("std::string(\"f\")")) +
                       ", " + (e.a.size() > 2 ? "(int)(" + arg(2) + ")" : std::string("2")) + ")";
            return "dil::i18n::format_number(" +
                   (e.object ? "(double)(" + obj() + ")" : std::string("0.0")) + ", " +
                   (e.object && e.object->type.kind == TypeKind::Int ? "0" : "2") + ")";

        // -- TestCase built-ins -------------------------------
        // verify/compare/skip/fail/tryVerify/tryCompare need more than one
        // expression -- each stops the test on failure, which only a
        // statement's `if (...) return;` can do -- so testcase_stmt() below
        // (called from the StmtKind::Expr case) writes those instead; what
        // reaches here is either expectFail/wait/an action (which are always
        // plain calls) or one of the stopping forms used somewhere other
        // than as a bare statement, which cannot stop the test either way and
        // falls back to its plain check, its result simply discarded there.
        case Builtin::TcVerify:
            return e.a.size() >= 2
                       ? "::dil::test::detail::verify_msg((bool)(" + arg(0) + "), " +
                             cxx_string_literal(expr_text(*e.a[0])) + ", " + arg(1) + ", " +
                             testcase_loc(e) + ")"
                       : "::dil::test::detail::verify((bool)(" + arg(0) + "), " +
                             cxx_string_literal(expr_text(*e.a[0])) + ", nullptr, " +
                             testcase_loc(e) + ")";
        case Builtin::TcCompare:
            return "::dil::test::detail::compare(" + arg(0) + ", " + arg(1) + ", " +
                   cxx_string_literal(expr_text(*e.a[0])) + ", " +
                   cxx_string_literal(expr_text(*e.a[1])) + ", " + testcase_loc(e) + ")";
        case Builtin::TcSkip:
            return "(::dil::test::detail::skip(" + arg(0) + ", " + testcase_loc(e) + "), false)";
        case Builtin::TcFail:
            return "(::dil::test::detail::fail(" + arg(0) + ", " + testcase_loc(e) + "), false)";
        case Builtin::TcExpectFail:
            return "::dil::test::detail::expect_fail(" + arg(0) + ", " + arg(1) + ", false, " +
                   testcase_loc(e) + ")";
        case Builtin::TcTryVerify:
            return "::dil::test::detail::verify((bool)(" + arg(0) + "), " +
                   cxx_string_literal(expr_text(*e.a[0])) + ", nullptr, " + testcase_loc(e) + ")";
        case Builtin::TcTryCompare:
            return "::dil::test::detail::compare(" + arg(0) + ", " + arg(1) + ", " +
                   cxx_string_literal(expr_text(*e.a[0])) + ", " +
                   cxx_string_literal(expr_text(*e.a[1])) + ", " + testcase_loc(e) + ")";
        // Virtual time, this instance's own
        // frame clock -- not dil::test::wait() (real time; see dil_test_case.h).
        case Builtin::TcWait:
            return std::string(k.out()) + "dil_test_advance_((int)(" + arg(0) + "))";
        case Builtin::TcTap:
            return e.a.size() == 1
                       ? std::string(k.out()) + "dil_test_tap_sel_(" + arg(0) + ")"
                       : std::string(k.out()) + "dil_test_tap_xy_(" + num(0) + ", " + num(1) + ")";
        case Builtin::TcLongPress:
            return std::string(k.out()) + "dil_test_long_press_(" + arg(0) + ", " +
                   (e.a.size() > 1 ? "(int)(" + arg(1) + ")" : std::string("900")) + ")";
        case Builtin::TcDoubleTap:
            return std::string(k.out()) + "dil_test_double_tap_(" + arg(0) + ")";
        case Builtin::TcSwipe:
            return std::string(k.out()) + "dil_test_swipe_(" + arg(0) + ", " + num(1) + ", " +
                   num(2) + ", " + (e.a.size() > 3 ? "(int)(" + arg(3) + ")" : std::string("250")) + ")";
        case Builtin::TcKeyClick:
            return std::string(k.out()) + "dil_test_key_click_((int)(" + arg(0) + "), " +
                   (e.a.size() > 1 ? "(int)(" + arg(1) + ")" : std::string("0")) + ")";
        case Builtin::TcType:
            return std::string(k.out()) + "dil_test_type_(" + arg(0) + ")";
        case Builtin::TcBack:
            return std::string(k.out()) + "dil_test_back_()";

        // -- TestCase: fuzzyCompare and the rest -------------------------------
        case Builtin::TcFuzzyCompare:
            return "::dil::test::detail::compare_near(" + arg(0) + ", " + arg(1) + ", (double)(" +
                   arg(2) + "), " + cxx_string_literal(expr_text(*e.a[0])) + ", " +
                   cxx_string_literal(expr_text(*e.a[1])) + ", " + testcase_loc(e) + ")";
        case Builtin::TcIgnoreWarning:
            return "::dil::test::detail::expect_log(::dil::LogLevel::Warning, " + arg(0) + ", false, " +
                   testcase_loc(e) + ")";
        case Builtin::TcMouseClick:
        case Builtin::TcMousePress:
        case Builtin::TcMouseRelease:
        case Builtin::TcMouseDoubleClick:
        {
            const char* op = e.builtin == Builtin::TcMouseClick     ? "MouseClick"
                           : e.builtin == Builtin::TcMousePress     ? "MousePress"
                           : e.builtin == Builtin::TcMouseRelease   ? "MouseRelease"
                                                                    : "MouseDoubleClick";
            return std::string(k.out()) + "dil_test_mouse_(::dil::test::TestCaseBase::" + op + ", " +
                   arg(0) + ", " + numor(1, "NAN") + ", " + numor(2, "NAN") + ", " + intor(3, "1") +
                   ", " + intor(4, "0") + ", " + intor(5, "0") + ")";
        }
        case Builtin::TcMouseMove:
            return std::string(k.out()) + "dil_test_mouse_(::dil::test::TestCaseBase::MouseMove, " +
                   arg(0) + ", " + numor(1, "NAN") + ", " + numor(2, "NAN") + ", 1, 0, " +
                   intor(3, "0") + ")";
        case Builtin::TcMouseDrag:
            return std::string(k.out()) + "dil_test_mouse_drag_(" + arg(0) + ", " + num(1) + ", " +
                   num(2) + ", " + num(3) + ", " + num(4) + ", " + intor(5, "1") + ", " +
                   intor(6, "0") + ", " + intor(7, "0") + ")";
        case Builtin::TcMouseWheel:
            return std::string(k.out()) + "dil_test_mouse_wheel_(" + arg(0) + ", " + num(1) + ", " +
                   num(2) + ", " + num(3) + ", " + num(4) + ", " + intor(6, "0") + ", " +
                   intor(7, "0") + ")";
        case Builtin::TcKeyPress:
            return std::string(k.out()) + "dil_test_key_press_((int)(" + arg(0) + "), " + intor(1, "0") +
                   ", " + intor(2, "0") + ")";
        case Builtin::TcKeyRelease:
            return std::string(k.out()) + "dil_test_key_release_((int)(" + arg(0) + "), " +
                   intor(1, "0") + ", " + intor(2, "0") + ")";
        case Builtin::TcKeySequence:
            return std::string(k.out()) + "dil_test_key_sequence_(" + arg(0) + ")";
        case Builtin::TcTouchEvent:
            return std::string(k.out()) + "dil_test_touch_(" +
                   (e.a.empty() ? std::string("std::string()") : arg(0)) + ")";
        case Builtin::TcTouchStep:
        {
            std::string s = (e.object ? ex(*e.object, plain) : std::string()) + "." + e.text + "(";
            if (e.text == "press" || e.text == "move" || e.text == "release")
                s += intor(0, "0") + ", " + arg(1) + ", " + numor(2, "NAN") + ", " + numor(3, "NAN");
            else if (e.text == "stationary")
                s += intor(0, "0");
            return s + ")";
        }
        case Builtin::TcSpyCount:
            return std::string(k.out()) + "dil_spy_" + e.qual + "_.count()";
        case Builtin::TcSpyValid:
            return std::string(k.out()) + "dil_spy_" + e.qual + "_.valid()";
        case Builtin::TcSpyName:
            return std::string(k.out()) + "dil_spy_" + e.qual + "_.signal_name()";
        case Builtin::TcSpyClear:
            return std::string(k.out()) + "dil_spy_" + e.qual + "_.clear()";
        case Builtin::TcSpyWait:
            return std::string(k.out()) + "dil_test_spy_wait_(" + k.out() + "dil_spy_" + e.qual + "_, " +
                   intor(0, "5000") + ")";
        case Builtin::TcSpyArg:
            if (e.type.kind == TypeKind::Unknown || e.a.size() < 2)
                return "0";
            // dil_v_: a property `v` is `v_`, which the index may read.
            return "[&]() { " + cxx_type(e.type) + " dil_v_{}; dil_types_r::from_value(" + k.out() +
                   "dil_spy_" + e.qual + "_.value((int)(" + arg(0) + "), " +
                   std::to_string((long long)e.a[1]->num) + "), dil_v_); return dil_v_; }()";

        default:
            break;
        }
        return "0";
    }

    // Whether the function or handler being written answers a value, for
    // testcase_stmt()'s early return.
    mutable bool stop_returns_value_ = false;
    // The handler being written, for handler_part(): what the event's parameters
    // are called, and which answer ends the ones merged into it.
    mutable const Handler* cur_handler_ = nullptr;
    // Emitting the body of a function the C++ declares const: an element read
    // as a value is reached through a const_cast there (Ref::ElemRef).
    mutable bool const_fn_ = false;

    // `::dil::test::detail::Loc{ "counter.test.dil", 9 }`: where a TestCase
    // check that fails names itself.
    std::string testcase_loc(const Expr& e) const
    {
        return "::dil::test::detail::Loc{ " + cxx_string_literal(opt_.source_name) + ", " +
               std::to_string(e.loc.line) + " }";
    }

    // Reconstructs `e`'s DIL-ish source text, for a TestCase failure message:
    // dilc has no C++ preprocessor to stringize an argument the way
    // DIL_COMPARE's #actual does, so it pretty-prints the parsed expression
    // instead. Covers what a test's own arguments look like in practice;
    // anything else becomes "<expr>" rather than a wrong reconstruction.
    std::string expr_text(const Expr& e) const
    {
        switch (e.kind)
        {
        case ExprKind::Number:
            if (e.is_int)
                return std::to_string((long long)e.num);
            {
                std::ostringstream s;
                s << e.num;
                return s.str();
            }
        case ExprKind::StringLit:
            return "\"" + e.text + "\"";
        case ExprKind::BoolLit:
            return e.bval ? "true" : "false";
        case ExprKind::Ident:
            return e.text;
        case ExprKind::Member:
            return (e.a.empty() || !e.a[0]) ? e.text : expr_text(*e.a[0]) + "." + e.text;
        case ExprKind::Unary:
            return e.op + (e.a.empty() || !e.a[0] ? std::string() : expr_text(*e.a[0]));
        case ExprKind::Binary:
            return e.a.size() < 2 || !e.a[0] || !e.a[1]
                       ? std::string("<expr>")
                       : expr_text(*e.a[0]) + " " + e.op + " " + expr_text(*e.a[1]);
        case ExprKind::Ternary:
            return e.a.size() < 3 || !e.a[0] || !e.a[1] || !e.a[2]
                       ? std::string("<expr>")
                       : expr_text(*e.a[0]) + " ? " + expr_text(*e.a[1]) + " : " + expr_text(*e.a[2]);
        case ExprKind::Index:
            return e.a.size() < 2 || !e.a[0] || !e.a[1]
                       ? std::string("<expr>")
                       : expr_text(*e.a[0]) + "[" + expr_text(*e.a[1]) + "]";
        case ExprKind::Call:
        {
            std::string s = e.object ? expr_text(*e.object) + "." + e.text
                                     : (e.qual.empty() ? e.text : e.qual + "." + e.text);
            s += "(";
            for (size_t i = 0; i < e.a.size(); ++i)
                s += (i ? ", " : "") + (e.a[i] ? expr_text(*e.a[i]) : std::string());
            s += ")";
            return s;
        }
        default:
            return "<expr>";
        }
    }

    // The TestCase built-ins that stop the test on failure (verify, compare,
    // tryVerify, tryCompare) or unconditionally (skip, fail): each compiles
    // to more than the one expression builtin() gives back -- an
    // `if (...) return;`, or a `wait_until()` first -- so a bare-statement
    // call to one is special-cased here, ahead of dilc's ordinary
    // `<expr>;` for a Callee::Builtin statement. Returns whether it wrote one.
    bool testcase_stmt(std::ostringstream& o, const Expr& e, const Ek& k, const std::string& in) const
    {
        if (e.callee != Callee::Builtin)
            return false;
        const Ek    plain = k.plain();
        auto arg = [&](size_t i) { return i < e.a.size() ? ex(*e.a[i], plain) : std::string("0"); };
        auto txt = [&](size_t i) {
            return i < e.a.size() && e.a[i] ? cxx_string_literal(expr_text(*e.a[i])) : std::string("\"\"");
        };
        const std::string loc = testcase_loc(e);
        // How a failed check leaves: a function that answers something
        // answers its type's default, the test having already failed.
        const char* const stop = stop_returns_value_ ? "return {};" : "return;";

        switch (e.builtin)
        {
        case Builtin::TcVerify:
            if (e.a.size() >= 2)
                o << in << "if (!::dil::test::detail::verify_msg((bool)(" << arg(0) << "), "
                  << txt(0) << ", " << arg(1) << ", " << loc << ")) " << stop << "\n";
            else
                o << in << "if (!::dil::test::detail::verify((bool)(" << arg(0) << "), " << txt(0)
                  << ", nullptr, " << loc << ")) " << stop << "\n";
            return true;

        case Builtin::TcCompare:
            o << in << "if (!::dil::test::detail::compare(" << arg(0) << ", " << arg(1) << ", "
              << txt(0) << ", " << txt(1) << ", " << loc << ")) " << stop << "\n";
            return true;

        case Builtin::TcFuzzyCompare:
            o << in << "if (!::dil::test::detail::compare_near(" << arg(0) << ", " << arg(1)
              << ", (double)(" << arg(2) << "), " << txt(0) << ", " << txt(1) << ", " << loc << ")) "
              << stop << "\n";
            return true;

        case Builtin::TcSkip:
            o << in << "{ ::dil::test::detail::skip(" << arg(0) << ", " << loc << "); " << stop << " }\n";
            return true;

        case Builtin::TcFail:
            o << in << "{ ::dil::test::detail::fail(" << arg(0) << ", " << loc << "); " << stop << " }\n";
            return true;

        case Builtin::TcTryVerify:
        {
            const std::string ms = e.a.size() >= 2 ? "(int)(" + arg(1) + ")" : std::string("5000");
            o << in << "::dil::test::wait_until([&]{ return (bool)(" << arg(0) << "); }, " << ms
              << ");\n";
            o << in << "if (!::dil::test::detail::verify((bool)(" << arg(0) << "), " << txt(0)
              << ", nullptr, " << loc << ")) " << stop << "\n";
            return true;
        }

        case Builtin::TcTryCompare:
        {
            const std::string ms = e.a.size() >= 3 ? "(int)(" + arg(2) + ")" : std::string("5000");
            o << in << "::dil::test::wait_until([&]{ return ::dil::test::equal(" << arg(0) << ", "
              << arg(1) << "); }, " << ms << ");\n";
            o << in << "if (!::dil::test::detail::compare(" << arg(0) << ", " << arg(1) << ", "
              << txt(0) << ", " << txt(1) << ", " << loc << ")) " << stop << "\n";
            return true;
        }

        default:
            return false;
        }
    }

    // Whether ex() writes `e` as a reference to something stored -- a
    // property, an element's field, a global, a row, a parameter (which may
    // be one of those) -- rather than a value of its own.
    static bool state_ref(const Expr& e)
    {
        switch (e.kind)
        {
        case ExprKind::Ident:
        case ExprKind::Member:
            switch (e.ref)
            {
            case Ref::Local:
            case Ref::Handle:
            case Ref::Keyword:
            case Ref::EnumValue:
            case Ref::Builtin:
                return false;
            case Ref::Field:
                return !e.a.empty() && e.a[0] && state_ref(*e.a[0]);
            default:
                return true;
            }
        case ExprKind::Index:
            return e.a.size() == 2 && e.a[0] && state_ref(*e.a[0]);
        case ExprKind::Ternary:
            return e.a.size() == 3 && ((e.a[1] && state_ref(*e.a[1])) || (e.a[2] && state_ref(*e.a[2])));
        default:
            return false;
        }
    }

    // Argument i of a call, as the callee is handed it. A string, list, map or
    // struct goes by const reference, so a function that writes what it was
    // handed saw its parameter change under it -- `keep(log)` setting `log`
    // -- or, handed an element of a list it then grew, read freed memory
    // (dilc review 2026-10-29 #1). Such an argument is copied when the callee
    // may write; a temporary, or a local the callee cannot reach, is not.
    std::string call_arg(const Expr& e, size_t i, bool may_write, const Ek& k) const
    {
        const Expr&       a = *e.a[i];
        const std::string v = ex(a, k);
        const bool by_ref = e.func && i < e.func->params.size() && e.func->params[i].by_ref;
        if (!may_write || by_ref || !type_is_heavy(a.type) || seq_slots_.count(&a) || !state_ref(a))
            return v;
        return cxx_type(a.type) + "(" + v + ")";
    }

    std::string call(const Expr& e, const Ek& k) const
    {
        const Ek    plain = k.plain();
        // Whether the callee may change what an argument refers to.
        bool may_write = false;
        switch (e.callee)
        {
        case Callee::Callback:
        case Callee::GlobalSignal:
            may_write = true;   // whatever handlers it has
            break;
        case Callee::Function:
        case Callee::InstanceMethod:
        case Callee::HandleMethod:
        case Callee::GlobalFunction:
            may_write = !e.func || e.func->writes;
            break;
        default:
            break;
        }
        std::string args;
        // The same for a built-in element's own method, whose numbers are
        // floats where a .dil's real is a double (dilc review 2026-10-28).
        std::string rt_args;
        for (size_t i = 0; i < e.a.size(); ++i)
        {
            if (i) args += ", ";
            if (i) rt_args += ", ";
            const std::string a = call_arg(e, i, may_write, plain);
            args += a;
            rt_args += e.a[i]->type.kind == TypeKind::Real ? "(float)(" + a + ")" : a;
        }

        if (e.callee == Callee::Callback)
            return std::string(k.out()) + "emit_" + e.text + "(" + args + ")";

        // Nav.go(2): the global's own static function.
        if (e.callee == Callee::GlobalFunction && e.global)
            return e.global->name + "::fn_" + e.text + "(" + args + ")";

        // UI.settingsRequested(): the global's signal, emitted to its listeners.
        if (e.callee == Callee::GlobalSignal && e.global)
            return e.global->name + "::" + e.text + "(" + args + ")";

        // Made from the pool, given its properties, then owned by
        // the list of the scope holding its container, and attached to this
        // frame so a handler can use it at once.
        // A page pushed by its name: made into the stack's box
        // as anything created is, given its properties, adopted by the stack --
        // which destroys it once it is popped and out of the picture -- and
        // handed to the control's own push, replace or pushImmediate.
        if (e.callee == Callee::Create && e.ref_elem && (e.type.comp || e.type.tmpl) &&
            (e.ref_what == 'P' || e.ref_what == 'R' || e.ref_what == 'I'))
        {
            const std::string t     = handle_cls(e.type);
            const std::string h     = "dil::Handle<" + t + ">";
            const std::string stack = k.of(e.ref_elem) + e.ref_elem->var;
            std::string       made_with;
            if (e.type.tmpl)
            {
                made_with = pointer_to(k.out());
                if (e.type.tmpl->owning_repeat)
                    made_with += ", " + pointer_to(k.copy_of(e.type.tmpl->owning_repeat));
                made_with += ", -1";
            }
            std::string s = "[&]() -> " + h + " { dil::PageStack& dil_s0_ = dil::stack_for(&" + stack +
                            "); if (!dil_s0_.box) return " + h + "(); auto* dil_t_ = dil::pool_of<" + t + ">().make(" +
                            made_with + ");";
            if (e.a.size() > 1 && e.a[1]->kind == ExprKind::StructLit)
            {
                const Expr& lit = *e.a[1];
                for (size_t i = 0; i < lit.a.size() && i < lit.fields.size(); ++i)
                    s += " dil_t_->set_" + lit.fields[i] + "(" + ex(*lit.a[i], plain) + ");";
            }
            const char* fn = e.ref_what == 'P' ? "fn_push" : e.ref_what == 'R' ? "fn_replace" : "fn_pushImmediate";
            return s + " " + h + " dil_h_(" + k.of(e.ref_elem) + "dil_created_.add(dil_t_, *dil_s0_.box, -1, "
                   "&dil::drop_created<" + t + ">, &c)); dil::stack_adopt(&" + stack + ", &dil_t_->dil_item_(), "
                   "dil_h_.ref); " + stack + "." + fn + "(c, &dil_t_->dil_item_()); return dil_h_; }()";
        }
        if (e.callee == Callee::Create && e.ref_elem && (e.type.comp || e.type.tmpl))
        {
            const std::string t = handle_cls(e.type);
            // A copy of an inline Component is made the way its block makes one:
            // with the component, the copy around it, and an index, here none.
            std::string made_with;
            if (e.type.tmpl)
            {
                made_with = pointer_to(k.out());
                if (e.type.tmpl->owning_repeat)
                    made_with += ", " + pointer_to(k.copy_of(e.type.tmpl->owning_repeat));
                made_with += ", -1";
            }
            std::string s = "[&]() { auto* dil_t_ = dil::pool_of<" + t + ">().make(" + made_with + ");";
            size_t next = 1;
            if (e.a.size() > 1 && e.a[1]->kind == ExprKind::StructLit)
            {
                const Expr& lit = *e.a[1];
                for (size_t i = 0; i < lit.a.size() && i < lit.fields.size(); ++i)
                    s += " dil_t_->set_" + lit.fields[i] + "(" + ex(*lit.a[i], plain) + ");";
                next = 2;
            }
            const std::string at = e.a.size() > next ? ex(*e.a[next], plain) : std::string("-1");
            return s + " return dil::Handle<" + t + ">(" + k.of(e.ref_elem) + "dil_created_.add(dil_t_, " +
                   element_item(*e.ref_elem, k.of(e.ref_elem)) + ", " + at + ", &dil::drop_created<" + t +
                   ">, &c)); }()";
        }

        // A connection: to this component, through a trampoline it declares
        // for each one. The sender: a handle, this component, an instance by
        // its id, or a global's signal.
        if (e.callee == Callee::Connect && e.object && e.prop_index >= 0 && cur_info_ &&
            (size_t)e.prop_index < cur_info_->connections.size())
        {
            const Connection& cn   = cur_info_->connections[(size_t)e.prop_index];
            const std::string recv = pointer_to(k.out());
            const std::string tramp = "&" + e.qual + "::dil_conn" + std::to_string(e.prop_index) + "_";
            const bool        on    = e.ref_what == 'c';
            if (cn.sender == Connection::ViaGlobal)
                return std::string(on ? "dil::connect_global(" : "dil::disconnect_global(") + cn.global->name +
                       "::dil_" + cn.global->signals[(size_t)cn.signal].name + "_sig_(), " + recv + ", " + tramp +
                       ")";
            std::string from;
            if (cn.sender == Connection::ViaSelf)
                from = "(" + recv + ")->dil_handle_()";
            else if (cn.sender == Connection::ViaElement)
                from = k.of(cn.elem) + cn.elem->var + ".dil_handle_()";
            else
                from = ex(*e.object->a[0], plain);
            return std::string(on ? "dil::connect(" : "dil::disconnect(") + from + ", " +
                   std::to_string(signal_index(*cn.from, cn.from->callbacks[(size_t)cn.signal].name)) + ", " +
                   recv + ", " + tramp + ")";
        }

        // Through a handle: nothing happens when it names nothing.
        if (e.callee == Callee::HandleMethod && e.object)
        {
            const std::string h = ex(*e.object, plain);
            if (e.ref_what == 'd')
                return "dil::destroy(" + h + ")";
            if (e.func)
            {
                std::string with = args;
                if (e.func->uses_ctx)
                    with = with.empty() ? std::string("c") : "c, " + with;
                const std::string cls  = handle_cls(e.object->type);
                const std::string p    = "dil_p" + std::to_string(tmp_++) + "_";
                const std::string call = p + "->fn_" + e.text + "(" + with + ")";
                if (e.func->ret == Type::Void)
                    return "[&]() { if (auto* " + p + " = dil::as<" + cls + ">(" + h + ")) " + call + "; }()";
                return "[&]() -> " + cxx_type(e.func->ret) + " { auto* " + p + " = dil::as<" + cls + ">(" +
                       h + "); return " + p + " ? " + cxx_type(e.func->ret) + "(" + call + ") : " +
                       default_expr(e.func->ret) + "; }()";
            }
        }

        // A native object's function, through a pointer that may be null.
        if (e.callee == Callee::NativeMethod && e.object && e.func)
        {
            std::string with;
            for (size_t i = 0; i < e.a.size(); ++i)
                with += (i ? ", " : "") + ex(*e.a[i], plain);
            const std::string p    = "dil_p" + std::to_string(tmp_++) + "_";
            const std::string call = p + "->" + e.text + "(" + with + ")";
            const std::string obj  = ex(*e.object, plain);
            if (e.func->ret == Type::Void)
                return "[&]() { if (auto* " + p + " = " + obj + ") " + call + "; }()";
            return "[&]() -> " + cxx_type(e.func->ret) + " { auto* " + p + " = " + obj + "; return " + p +
                   " ? " + cxx_type(e.func->ret) + "(" + call + ") : " + default_expr(e.func->ret) + "; }()";
        }

        // A function of a component held here.
        if (e.callee == Callee::InstanceMethod && e.ref_elem && e.func)
        {
            std::string with = args;
            if (e.func->uses_ctx)
                with = with.empty() ? std::string("c") : "c, " + with;
            return k.of(e.ref_elem) + e.ref_elem->var + ".fn_" + e.text + "(" + with + ")";
        }

        // Row i of a model; the ListModel's other methods are statements.
        if (e.callee == Callee::ModelMethod)
            return "dil::row_at(" + ex(*e.object, plain) + ", " + args + ")";

        // A Timer's start, stop or restart, or dropping what is being dragged.
        if (e.callee == Callee::ElementMethod)
        {
            // A DelegateModel's modelIndex(i) and parentModelIndex(): the path of
            // row i of the node it shows, and of that node's parent.
            if (e.ref_what == 'M')
            {
                const std::string t = k.of(e.ref_elem) + e.ref_elem->var + "tree_";
                if (!e.ref_elem->dm_tree)
                    return "std::vector<int>()";
                if (e.text == "modelIndex" && !e.a.empty())
                    return "[&]() { std::vector<int> dil_p_ = " + t + ".root(); dil_p_.push_back((int)(" +
                           ex(*e.a[0], plain) + ")); return dil_p_; }()";
                return "[&]() { std::vector<int> dil_p_ = " + t + ".root(); if (!dil_p_.empty()) "
                       "dil_p_.pop_back(); return dil_p_; }()";
            }
            // A Repeater's itemAt(i): its copy at i as a handle, or none.
            if (e.ref_what == 'I' && !e.a.empty())
            {
                const std::string t = cxx_type(e.type);
                const std::string r = k.scope(e.ref_elem->owning_repeat) + "rep" +
                                      std::to_string(e.ref_elem->repeat_index) + "_";
                return "[&]() -> " + t + " { const int dil_i_ = (int)(" + ex(*e.a[0], plain) +
                       "); return dil_i_ >= 0 && dil_i_ < (int)" + r + ".size() ? " + t + "(" +
                       copy_handle(*e.ref_elem, r + "[(size_t)dil_i_]") + ") : " + t + "(); }()";
            }
            if (e.ref_what == 'D')
            {
                const std::string it = element_item(*e.ref_elem, k.of(e.ref_elem));
                return "dil::drag_" + e.text + "(" + it + ", *" + it + ".drag)";
            }
            if (e.ref_what == 'F')
                return element_item(*e.ref_elem, k.of(e.ref_elem)) + ".force_active_focus()";
            // The attached ToolTip.show(text, timeout) / ToolTip.hide().
            if (e.ref_what == 'Q')
                return "dil::tip_show(c, " + element_item(*e.ref_elem, k.of(e.ref_elem)) + ", " +
                       (e.a.size() > 0 ? ex(*e.a[0], plain) : std::string("std::string()")) + ", (float)(" +
                       (e.a.size() > 1 ? ex(*e.a[1], plain) : std::string("-1")) + "))";
            if (e.ref_what == 'q')
                return "dil::tip_hide(c, " + element_item(*e.ref_elem, k.of(e.ref_elem)) + ")";
            // mapToGlobal / mapFromGlobal: the item's frame is device px from
            // the window's corner; the answer is dp from the screen's. Through
            // the item's and its holders' scale and rotation (the runtime's
            // Item::map_to_global): written out here as the frame's corner
            // added on, an item in a scaled holder said where it would be
            // with no scale (review 2026-11-13g).
            if ((e.ref_what == '>' || e.ref_what == '<') && e.a.size() == 2)
            {
                const std::string it = element_item(*e.ref_elem, k.of(e.ref_elem));
                return it + (e.ref_what == '>' ? ".map_to_global" : ".map_from_global") + "(c, (float)(" +
                       ex(*e.a[0], plain) + "), (float)(" + ex(*e.a[1], plain) + "))";
            }

            // A Canvas's. requestAnimationFrame hands the
            // Canvas a function that calls the component's, and brings its
            // bindings up to date after, as Dil.callLater's work does.
            if (e.ref_what == 'C')
            {
                const std::string it = element_item(*e.ref_elem, k.of(e.ref_elem));
                if (e.text == "requestAnimationFrame" && e.func && cur_info_ && cur_info_->comp)
                {
                    const std::string cls = cur_info_->comp->name;
                    const std::string o   = k.out();
                    const std::string me  = o.empty() ? std::string("this")
                                          : o.size() > 2 && o.compare(o.size() - 2, 2, "->") == 0
                                              ? o.substr(0, o.size() - 2)
                                              : "&" + o.substr(0, o.size() - 1);
                    std::string call = "fn_" + e.func->name + "(";
                    bool first = true;
                    if (e.func->uses_ctx)
                    {
                        call += "c_";
                        first = false;
                    }
                    if (!e.func->params.empty())
                        call += std::string(first ? "" : ", ") +
                                (e.func->params[0].type == Type::Int ? "dil::trunc_i(t_)" : "t_");
                    call += ")";
                    return it + ".requestAnimationFrame([](void* p_, const dil::Ctx& c_, double t_) { (void)c_; "
                                "(void)t_; auto* s_ = static_cast<" + cls + "*>(p_); s_->" + call +
                           "; s_->update(c_); }, " + me + ")";
                }
                std::string with;
                for (size_t i = 0; i < e.a.size(); ++i)
                    with += (i ? ", " : "") + ex(*e.a[i], plain);
                return it + "." + e.text + "(" + with + ")";
            }

            // A native element's function, which the app's class defines.
            if (e.ref_what == 'N')
            {
                std::string with;
                for (size_t i = 0; i < e.a.size(); ++i)
                    with += (i ? ", " : "") + ex(*e.a[i], plain);
                return k.of(e.ref_elem) + e.ref_elem->var + "." + e.text + "(" + with + ")";
            }

            // A DocumentPage's: x/y in dp, like a handler's own.
            if (e.ref_what == 'P')
            {
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                const std::string& m = e.text;
                if (m == "linkAt" || m == "imageAt")
                    return v + (m == "linkAt" ? ".link_at(" : ".image_at(") + "(" + ex(*e.a[0], plain) +
                           ") * c.scale, (" + ex(*e.a[1], plain) + ") * c.scale)";
                return v + ".anchor_at(" + ex(*e.a[0], plain) + ")";
            }

            // A Request's send() and cancel(). cancel() is the node's own;
            // send() is written out here, because what it hands dil::net is
            // typed and only this file knows the type.
            if (!e.ref_elem->instance_of && e.ref_elem->kind == "Request")
                return request_call(e, k);
            if (!e.ref_elem->instance_of && e.ref_elem->kind == "Query")
                return query_call(e, k);

            // A table's, sizes in dp.
            if (e.ref_what == 'T')
            {
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                auto a = [&](size_t i) { return "(" + ex(*e.a[i], plain) + ")"; };
                const std::string& m = e.text;

                // A TreeView's, on its rows.
                if (const Element* tr = e.ref_elem->tree_rows)
                {
                    const std::string rows = k.of(tr) + tr->var;
                    if (m == "expand")              return rows + ".expand(" + a(0) + ")";
                    if (m == "collapse")            return rows + ".collapse(" + a(0) + ")";
                    if (m == "toggleExpanded")      return rows + ".toggle_expanded(" + a(0) + ")";
                    if (m == "isExpanded")          return rows + ".is_expanded(" + a(0) + ")";
                    if (m == "depth")               return rows + ".depth(" + a(0) + ")";
                    if (m == "hasChildren")         return rows + ".has_children(" + a(0) + ")";
                    if (m == "expandRecursively")   return rows + ".expand_recursively(" + a(0) + ", " + a(1) + ")";
                    if (m == "collapseRecursively") return rows + ".collapse_recursively(" + a(0) + ")";
                    if (m == "expandToPath")        return rows + ".expand_to(" + a(0) + ")";
                }
                // A TreeView given no model has no rows to ask: nothing to do,
                // nothing to say. These fell through to the last of the size
                // getters below -- `tree.expandToPath([1])` was
                // implicit_row_height(std::vector<int>), C2664 (review 2026-11-13b).
                else if (m == "expand" || m == "collapse" || m == "toggleExpanded" || m == "expandRecursively" ||
                         m == "collapseRecursively" || m == "expandToPath")
                    return "(void)0";
                else if (m == "isExpanded" || m == "hasChildren")
                    return "false";
                else if (m == "depth")
                    return "0";
                if (m == "positionViewAtCell")
                    return v + ".position_view_at_cell(" + a(0) + ", " + a(1) + ", " + a(2) + ")";
                if (m == "positionViewAtRow")
                    return v + ".position_view_at_row(" + a(0) + ", " + a(1) + ")";
                if (m == "positionViewAtColumn")
                    return v + ".position_view_at_column(" + a(0) + ", " + a(1) + ")";
                if (m == "forceLayout")
                    return v + ".force_layout()";
                if (m == "setCurrentCell") return v + ".set_current_cell(" + a(0) + ", " + a(1) + ")";
                if (m == "select")         return v + ".select_cell(" + a(0) + ", " + a(1) + ", dil::TableView::Replace)";
                if (m == "toggleSelected") return v + ".select_cell(" + a(0) + ", " + a(1) + ", dil::TableView::Toggle)";
                if (m == "extendSelection") return v + ".select_cell(" + a(0) + ", " + a(1) + ", dil::TableView::Extend)";
                if (m == "selectRange")
                    return v + ".select_range(" + a(0) + ", " + a(1) + ", " + a(2) + ", " + a(3) + ", false)";
                if (m == "selectAll")      return v + ".select_all()";
                if (m == "clearSelection") return v + ".clear_selection()";
                if (m == "isSelected")     return v + ".is_selected(" + a(0) + ", " + a(1) + ")";
                if (m == "isRowSelected")  return v + ".is_row_selected(" + a(0) + ")";
                if (m == "isColumnSelected") return v + ".is_column_selected(" + a(0) + ")";
                if (m == "edit")           return v + ".edit(" + a(0) + ", " + a(1) + ")";
                if (m == "commit")         return v + ".commit_edit()";
                if (m == "closeEditor")    return v + ".close_editor()";
                if (m == "clearColumnWidths")
                    return v + ".clear_column_widths()";
                if (m == "clearRowHeights")
                    return v + ".clear_row_heights()";
                if (m == "setColumnWidth" || m == "setRowHeight")
                    return v + (m == "setColumnWidth" ? ".set_column_width(" : ".set_row_height(") + a(0) +
                           ", [&](float dil_w_) { return dil_w_ < 0.0f ? -1.0f : dil_w_ * c.scale; }((float)(" +
                           a(1) + ")))";   // the width once
                if (m == "isColumnLoaded")
                    return v + ".is_column_loaded(" + a(0) + ")";
                if (m == "isRowLoaded")
                    return v + ".is_row_loaded(" + a(0) + ")";
                if (m == "cellAtPosition")
                    return "[&]() -> dil::Point { int dil_c_ = -1, dil_r_ = -1; " + v + ".cell_at_position(" + a(0) +
                           " * c.scale, " + a(1) + " * c.scale, dil_c_, dil_r_); return dil::Point{ (float)dil_c_, (float)dil_r_ }; }()";
                if (m == "itemAtCell")
                {
                    const Element* blk = nullptr;
                    for (const ElementPtr& ch : e.ref_elem->children)
                        if (ch->in_view)
                            blk = ch.get();
                    const std::string t = cxx_type(e.type);
                    if (!blk)
                        return t + "()";
                    const std::string p = "dil_p" + std::to_string(tmp_++) + "_";
                    return "[&]() -> " + t + " { auto* " + p + " = static_cast<" + info_name(*blk) + "::Rep" +
                           std::to_string(blk->repeat_index) + "*>(" + v + ".copy_at(" + a(1) + ", " + a(0) +
                           ")); return " + p + " ? " + t + "(" + copy_handle(*blk, p) + ") : " + t + "(); }()";
                }
                // The sizes it reports, px to dp; -1 stays -1.
                const std::string get = m == "columnWidth" ? "column_width" : m == "rowHeight" ? "row_height"
                                      : m == "explicitColumnWidth" ? "explicit_column_width"
                                      : m == "explicitRowHeight" ? "explicit_row_height"
                                      : m == "implicitColumnWidth" ? "implicit_column_width" : "implicit_row_height";
                return "[&]() -> float { const float dil_w_ = " + v + "." + get + "(" + a(0) +
                       "); return dil_w_ < 0.0f ? -1.0f : dil_w_ / c.scale; }()";
            }

            // A DelegateModel group's.
            if (e.ref_what == 'G')
            {
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                const std::string g = std::to_string(e.group_bit);
                if (e.text == "get")
                    return "[&]() { static const char* const dil_dm_names_[32] = {" + dm_names(*e.ref_elem) +
                           "}; return " + v + ".item_info(" + g + ", " + args + ", dil_dm_names_); }()";
                if (e.text == "move")
                    return v + ".move(" + g + ", " + args + ")";
                if (e.text == "resolve")
                    return v + ".resolve(" + g + ", " + args + ")";
                if (e.text == "insert" && e.a.size() == 2)
                    return v + ".insert(" + g + ", " + ex(*e.a[0], plain) + ", " + ex(*e.a[1], plain) + ", " +
                           std::to_string(e.group_mask) + "u)";
                if (e.text == "create")
                    return dm_create(e, k, plain);
                const char* how = e.text == "addGroups" ? "Add" : e.text == "setGroups" ? "Set" : "Remove";
                return v + ".change_groups(" + g + ", " + args + ", " + std::to_string(e.group_mask) +
                       "u, dil::GroupsHow::" + how + ")";
            }

            // A SortFilterModel's.
            if (e.ref_what == 'S')
                return k.of(e.ref_elem) + e.ref_elem->var +
                       (e.text == "mapToSource" ? ".map_to_source(" : ".map_from_source(") + args + ")";

            // A ListView's. Positions in dp, as bindings write them.
            if (e.ref_what == 'V')
            {
                const std::string v = k.of(e.ref_elem) + e.ref_elem->var;
                if (e.text == "positionViewAtIndex")
                    return v + ".position_view_at_index(" + args + ")";
                if (e.text == "positionViewAtBeginning")
                    return v + ".position_view_at_beginning()";
                if (e.text == "positionViewAtEnd")
                    return v + ".position_view_at_end()";
                if (e.text == "incrementCurrentIndex")
                    return v + ".increment_current_index()";
                if (e.text == "decrementCurrentIndex")
                    return v + ".decrement_current_index()";
                if (e.text == "forceLayout")
                    return "dil::request_layout()";
                if (e.text == "indexAt" && e.a.size() == 2)
                    return v + ".index_at((float)((" + ex(*e.a[0], plain) + ") * c.scale), (float)((" +
                           ex(*e.a[1], plain) + ") * c.scale))";
                if (e.text == "itemAtIndex" && !e.a.empty())
                {
                    const Element* blk = nullptr;
                    for (const ElementPtr& ch : e.ref_elem->children)
                        if (ch->in_view)
                            blk = ch.get();
                    const std::string t = cxx_type(e.type);
                    if (!blk)
                        return t + "()";
                    const std::string p = "dil_p" + std::to_string(tmp_++) + "_";
                    return "[&]() -> " + t + " { auto* " + p + " = static_cast<" + info_name(*blk) + "::Rep" +
                           std::to_string(blk->repeat_index) + "*>(" + v + ".copy_at(" + ex(*e.a[0], plain) +
                           ")); return " + p + " ? " + t + "(" + copy_handle(*blk, p) + ") : " + t + "(); }()";
                }
            }

            // A TextInput's: selectAll() is select_all(), and positionAt's x is dp.
            if (e.ref_what == 'X')
            {
                std::string name;
                for (char ch : e.text)
                {
                    if (ch >= 'A' && ch <= 'Z')
                    {
                        name += '_';
                        name += (char)(ch - 'A' + 'a');
                    }
                    else
                    {
                        name += ch;
                    }
                }
                std::string with = rt_args;
                if (e.text == "positionAt" && !e.a.empty())
                {
                    with = "(float)((" + ex(*e.a[0], plain) + ") * c.scale)";
                    if (e.a.size() > 1)
                        with += ", (float)((" + ex(*e.a[1], plain) + ") * c.scale)";
                }
                // px back to dp, as the rect's fields are.
                if (e.text == "positionToRectangle")
                    return "[&](dil::Rect dil_r_) { dil_r_.x /= c.scale; dil_r_.y /= c.scale; "
                           "dil_r_.w /= c.scale; dil_r_.h /= c.scale; return dil_r_; }(" +
                           element_item(*e.ref_elem, k.of(e.ref_elem)) + "." + name + "(" + with + "))";
                return element_item(*e.ref_elem, k.of(e.ref_elem)) + "." + name + "(" + with + ")";
            }
            // An animation started here begins with what its bindings say now.
            if (e.ref_elem->attached_as == "animation" && (e.text == "start" || e.text == "restart"))
            {
                const std::string fresh = anim_refresh(*e.ref_elem, k.plain());
                if (!fresh.empty())
                    return "[&]() { " + fresh + " return " + k.of(e.ref_elem) + e.ref_elem->var + "." + e.text +
                           "(); }()";
            }
            return k.of(e.ref_elem) + e.ref_elem->var + "." + e.text + "()";
        }

        // A function that reads a length or geometry, or writes, takes the frame
        // context. `c` is in scope everywhere a call is emitted.
        if (e.func && e.func->uses_ctx)
            args = args.empty() ? std::string("c") : "c, " + args;
        return std::string(k.out()) + "fn_" + e.text + "(" + args + ")";
    }

    // `people.send()` and `people.cancel()`.
    //
    // send() is an expression, so it is written as a lambda run on the spot --
    // the same shape a TableView's cellAtPosition takes. What it does: stop
    // whatever was in flight, take a token for this one, and hand dil::net the
    // completion.
    //
    // The completion captures a pointer to the object holding the element and
    // the token, which is a shared counter the node bumps when it is destroyed
    // or cancelled. So a completion that comes back to a screen that is gone,
    // to a request that was cancelled, or to one a second send() superseded,
    // finds the wrong token and touches nothing -- which is what decides that
    // a cancelled request runs neither handler.
    // The fields of a Request or a Query whose values are bindings, written
    // again at the call. flush() writes them, but only once the handler that
    // changed what they read has returned -- so `app.pickedId = id;
    // posts.send()` would send the last id. A binding holds whenever it is
    // read in a .dil, and send()/run() is the read here.
    //
    // The binding is evaluated where the element is: the call's own copy, or
    // the component when the element is outside every repeated block. An
    // element in an outer copy called from a nested one is left to flush().
    std::string refresh_bound_fields(const Element& el, const std::string& var, const Ek& k) const
    {
        Ek at;
        if (el.owning_repeat == k.repeat)
            at = k.plain();
        else if (!el.owning_repeat)
            at = Ek{ k.out(), false, nullptr, nullptr };
        else
            return std::string();

        std::string s;
        for (const Assignment& a : el.props)
        {
            if (a.slot < 0 || !a.value)
                continue;
            if (a.req_field)
                s += var + "q_.set_" + a.req_field->setter + "(" + ex(*a.value, at) + "); ";
            else if (a.qry_prop)
                s += var + "q_.set_" + a.qry_prop->name + "(" + qry_set_value(el, *a.qry_prop, ex(*a.value, at)) +
                     "); ";
        }
        return s;
    }

    std::string request_call(const Expr& e, const Ek& k) const
    {
        const Element&    el  = *e.ref_elem;
        const std::string on  = k.of(&el);
        const std::string var = on + el.var;

        if (e.text == "cancel")
            return var + ".cancel()";

        const std::string p   = pointer_to(on);
        const std::string cls = request_class(el);

        return "[&]{ " + refresh_bound_fields(el, var, k) +
               "const uint32_t dil_g_ = " + var + ".begin(); "
               "const std::shared_ptr<uint32_t> dil_t_ = " + var + ".token(); "
               "auto* const dil_p_ = " + p + "; " +
               var + ".handle = " + var + "q_.send("
               "[dil_p_, dil_t_, dil_g_](const " + cls + "::Result& dil_r_) { "
               "if (*dil_t_ != dil_g_) return; "
               "dil_p_->" + el.var + "r_ = dil_r_; "
               "dil_p_->" + el.var + ".settle(dil_r_.success, dil_r_.status, (int)dil_r_.failure, dil_r_.message, "
               "dil_r_.url, dil_r_.sent, dil_r_.received, dil_r_.attempts); }, "
               "[dil_p_, dil_t_, dil_g_](const dil::net::Progress& dil_pr_) { "
               "if (*dil_t_ != dil_g_) return; "
               "dil_p_->" + el.var + ".note(dil_pr_); }); }()";
    }

    // `notes.run()` and `notes.cancel()`.
    //
    // The same arrangement as request_call(), over dil::sql::qry's worker: run()
    // stops whatever was in flight, takes a token for this one and hands the
    // worker the query, whose completion comes back on the frame thread. The
    // completion captures the token, which the node bumps when it is destroyed
    // or cancelled, so an answer that arrives for a screen that is gone, a query
    // that was cancelled or one a second run() superseded touches nothing.
    std::string query_call(const Expr& e, const Ek& k) const
    {
        const Element&    el  = *e.ref_elem;
        const std::string on  = k.of(&el);
        const std::string var = on + el.var;

        if (e.text == "cancel")
            return var + ".cancel()";

        const std::string p    = pointer_to(on);
        const std::string cls  = query_class(el);
        const bool        keep = el.qry && !qry_result_reads(*el.qry->q).empty();

        // On the app's connection: the one it handed over, or
        // NotOpen at once when there is none.
        const bool        handed = query_handed(el);
        const std::string dbns   = handed ? "::" + el.qry->ns + "::" + el.qry->q->db->id : std::string();
        const std::string start  = handed
            ? "::dil::sql::Database* const dil_db_ = " + dbns + "::handed(); "
              "if (!dil_db_) { " + var + ".settle(false, (int)::dil::sql::qry::Failure::NotOpen, 0, "
              "std::string(\"the app has handed over no connection for the Database '" + el.qry->q->db->id +
              "': call " + el.qry->ns + "::" + el.qry->q->db->id + "::use(db) after opening it\"), 0, 0, 0, 0); "
              "return; } " + var + ".handle = " + var + "q_.run_async(*dil_db_, "
            : var + ".handle = " + var + "q_.run_async(";
        return "[&]{ " + refresh_bound_fields(el, var, k) +
               "const uint32_t dil_g_ = " + var + ".begin(); "
               "const std::shared_ptr<uint32_t> dil_t_ = " + var + ".token(); "
               "auto* const dil_p_ = " + p + "; " + start +
               "[dil_p_, dil_t_, dil_g_](const " + cls + "::Result& dil_r_) { "
               "if (*dil_t_ != dil_g_) return; " +
               (keep ? "dil_p_->" + el.var + "r_ = dil_r_; " : std::string()) +
               "dil_p_->" + el.var + ".settle(dil_r_.success, (int)dil_r_.failure, dil_r_.sqlite_code, dil_r_.message, "
               "dil_r_.changes, dil_r_.last_rowid, dil_r_.row_count, dil_r_.elapsed_us); }); }()";
    }

    // A pointer to what an access path names: "" is this object, "self." the
    // object a trampoline was handed, "o_->" what a copy points at.
    static std::string pointer_to(const std::string& path)
    {
        if (path.empty())
            return "this";
        if (path.size() > 2 && path.compare(path.size() - 2, 2, "->") == 0)
            return path.substr(0, path.size() - 2);
        if (path.back() == '.')
            return "&" + path.substr(0, path.size() - 1);
        return "this";
    }

    // The component a block is written in, by name: its copies' classes are
    // nested in that component's.
    std::string info_name(const Element& blk) const
    {
        for (const Info* info : infos_for_ref_)
            for (const Element* r : info->repeats)
                if (r == &blk)
                    return info->comp->name;
        return std::string();
    }

    static int signal_index(const Component& c, const std::string& name)
    {
        for (size_t i = 0; i < c.callbacks.size(); ++i)
            if (c.callbacks[i].name == name)
                return (int)i;
        return 0;
    }

    static std::string local_name(int index, const std::string& name)
    {
        return "l" + std::to_string(index) + "_" + name;
    }

    // A condition, parenthesised exactly once: a comparison already comes
    // wrapped, and clang warns about `if ((a == b))`.
    std::string cond(const Expr& e, const Ek& k) const
    {
        const std::string s       = ex(e, k);
        const bool        wrapped = (e.kind == ExprKind::Binary && e.op != "%") ||
                                    e.kind == ExprKind::Unary || e.kind == ExprKind::Ternary;
        return wrapped ? s : "(" + s + ")";
    }

    //-------------------------------------------------------------------------
    // Statements
    //-------------------------------------------------------------------------
    //
    // Function bodies are members and handler bodies are static trampolines,
    // which reach the component through `self.`; k.self says which. Either way
    // `c` is in scope when anything below needs it.

    static bool has_breakable(const Info& info)
    {
        for (const Slot& s : info.slots)
            if (s.breakable)
                return true;
        return false;
    }

    // `const dil::Ctx& c, int p_n`: the context only when the function uses it.
    // A global signal's parameters, as its C++ emitter takes them.
    // Emitting a dil::GlobalSignal -- a global's signal, a fan -- to its raw
    // listeners: their function's type is known here, so an invoker local to
    // the emit casts it and calls it with the arguments `argv` points at.
    static std::string raw_emit(const std::string& ind, const std::string& sig,
                                const std::vector<Param>& params, const std::vector<std::string>& names)
    {
        std::string fn = "void (*)(void*", call;
        for (size_t i = 0; i < params.size(); ++i)
        {
            fn += ", " + cxx_param(params[i].type);
            call += ", *static_cast<const " + cxx_type(params[i].type) + "*>(v_[" + std::to_string(i + 1) + "])";
        }
        fn += ")";
        std::string o = ind + "{\n" + ind + "    struct dil_inv_\n" + ind + "    {\n" + ind +
                        "        static void call(void* c_, dil::GlobalSignal::Raw f_, const void* const* v_)\n" +
                        ind + "        {\n" + ind + "            (void)v_;\n" + ind +
                        "            reinterpret_cast<" + fn + ">(f_)(c_" + call + ");\n" + ind + "        }\n" +
                        ind + "    };\n";
        if (params.empty())
            o += ind + "    const void* const dil_argv_[] = { nullptr };\n" + ind + "    " + sig +
                 ".emit_raw(dil_argv_, &dil_inv_::call);\n";
        else
        {
            o += ind + "    const void* const dil_argv_[] = { nullptr";   // [0]: the sender's
            for (size_t i = 0; i < names.size(); ++i)
                o += ", &" + names[i];
            o += " };\n" + ind + "    " + sig + ".emit_raw(dil_argv_, &dil_inv_::call);\n";
        }
        return o + ind + "}\n";
    }

    static std::string signal_params(const CallbackDecl& k)
    {
        std::string s;
        for (size_t i = 0; i < k.params.size(); ++i)
        {
            if (i) s += ", ";
            s += cxx_param(k.params[i].type) + " dil_a" + std::to_string(i) + "_";
        }
        return s;
    }

    static std::string fn_params(const FuncDecl& fn, bool definition)
    {
        std::string s = fn.uses_ctx ? "const dil::Ctx& c" : "";
        for (size_t i = 0; i < fn.params.size(); ++i)
        {
            if (!s.empty())
                s += ", ";
            if (definition && (fn.is_native || (i < fn.param_used.size() && !fn.param_used[i])))
                s += "[[maybe_unused]] ";
            // A native body is C++ written against the .dil's own names.
            // A MouseEvent is the caller's own (Param::by_ref): writing its
            // `accepted` reaches the MouseArea.
            s += (fn.params[i].by_ref ? cxx_type(fn.params[i].type) + "&" : cxx_param(fn.params[i].type)) +
                 (fn.is_native ? " " : " p_") + fn.params[i].name;
        }
        return s;
    }

    // Every element with an id, as a reference named by that id, for a native
    // body. `self_` is how the body reaches the component; `k` is "const " in a
    // native function that a binding may call.
    void element_refs(std::ostringstream& o, const Info& info, const char* self_,
                      const char* k) const
    {
        // Not an element of a repeated block: it is one per copy, a member of
        // the copy rather than of the component (a native body inside the
        // block names it through the copy; see the block's own handlers).
        for (const Element* e : info.elements)
            if (!e->id.empty() && !e->pseudo && !e->owning_repeat)
            {
                o << "    [[maybe_unused]] " << k << element_type(*e) << "& " << e->id
                  << " = " << self_ << e->var << ";\n";
                // The other names a merged component's root goes by.
                for (const std::string& a : e->id_aliases)
                    o << "    [[maybe_unused]] " << k << element_type(*e) << "& " << a
                      << " = " << self_ << e->var << ";\n";
            }
    }

    // --debug-lines: the .dilmap -- every name dilc
    // made up for this file's components, with the DIL name and line it stands
    // for: elements (n_caption_ is `caption`, n31_ the Rotation on line 57),
    // handlers (CalcKey::h5_ is area.onPressed), bindings by their slot
    // (B68_n_caption_text is caption.text), functions, properties, and the
    // locals and parameters a body renames (l0_x is x, p_x is x). DILdbg reads
    // it for names only; the README documents the format.
    std::string dilmap() const
    {
        std::ostringstream o;
        auto params_of = [](const std::string& decl) {
            // "float p_x, float p_y" -> [p_x, p_y]: the parameters a handler
            // was given, as handler_params() wrote them.
            std::vector<std::string> out;
            for (size_t i = 0; (i = decl.find("p_", i)) != std::string::npos;)
            {
                const bool starts = i == 0 || !(std::isalnum((unsigned char)decl[i - 1]) || decl[i - 1] == '_');
                size_t     j      = i + 2;
                while (j < decl.size() && (std::isalnum((unsigned char)decl[j]) || decl[j] == '_'))
                    ++j;
                if (starts && j > i + 2)
                    out.push_back(decl.substr(i, j - i));
                i = j;
            }
            return out;
        };
        auto locals = [&](const Body& b, const std::vector<std::string>& params) {
            std::string s = "[";
            bool        first = true;
            for (size_t i = 0; i < b.locals.size(); ++i)
            {
                s += (first ? "" : ", ") + std::string("{\"cxx\": ") +
                     json_string(local_name((int)i, b.locals[i].name)) +
                     ", \"name\": " + json_string(b.locals[i].name) + "}";
                first = false;
            }
            for (const std::string& p : params)
            {
                s += (first ? "" : ", ") + std::string("{\"cxx\": ") + json_string(p) +
                     ", \"name\": " + json_string(p.substr(2)) + ", \"param\": true}";
                first = false;
            }
            return s + "]";
        };
        auto elem_name = [](const Element& e) { return e.id.empty() ? e.kind : e.id; };
        const std::string ns = opt_.ns.empty() ? std::string() : opt_.ns + "::";

        o << "{\n  \"dilmap\": 1,\n"
          << "  \"source\": " << json_string(opt_.source_name) << ",\n"
          << "  \"cpp\": " << json_string(opt_.cpp_name) << ",\n"
          << "  \"header\": " << json_string(opt_.header_path) << ",\n"
          << "  \"namespace\": " << json_string(opt_.ns) << ",\n"
          << "  \"components\": [";
        bool first_c = true;
        for (const Info* ip : own_infos_)
        {
            const Info&      info = *ip;
            const Component& c    = *info.comp;
            o << (first_c ? "\n" : ",\n") << "    {\n"
              << "      \"name\": " << json_string(c.name) << ",\n"
              << "      \"cxx\": " << json_string(ns + c.name) << ",\n"
              << "      \"line\": " << c.loc.line << ",\n";
            first_c = false;

            o << "      \"elements\": [";
            bool first = true;
            for (const Element* e : info.elements)
            {
                if (e->var.empty())
                    continue;
                o << (first ? "\n" : ",\n") << "        {\"cxx\": " << json_string(e->var)
                  << ", \"name\": " << json_string(elem_name(*e))
                  << ", \"kind\": " << json_string(e->instance_of ? e->instance_of->name : e->kind)
                  << ", \"id\": " << json_string(e->id) << ", \"line\": " << e->loc.line
                  << (e->owning_repeat ? ", \"in_block\": true" : "") << "}";
                first = false;
            }
            o << (first ? "],\n" : "\n      ],\n");

            o << "      \"properties\": [";
            first = true;
            for (const PropDecl& p : c.props)
            {
                o << (first ? "\n" : ",\n") << "        {\"name\": " << json_string(p.name)
                  << ", \"cxx\": " << json_string(p.name + "_")
                  << ", \"type\": " << json_string(type_name(p.type))
                  << ", \"line\": " << p.loc.line
                  << (p.readonly ? ", \"readonly\": true" : "")
                  << (p.is_alias ? ", \"alias\": true" : "") << "}";
                first = false;
            }
            o << (first ? "],\n" : "\n      ],\n");

            o << "      \"functions\": [";
            first = true;
            for (const FuncDecl& fn : c.funcs)
            {
                std::vector<std::string> ps;
                if (!fn.is_native)
                    for (const Param& pm : fn.params)
                        ps.push_back("p_" + pm.name);
                o << (first ? "\n" : ",\n") << "        {\"cxx\": "
                  << json_string(ns + c.name + "::fn_" + fn.name)
                  << ", \"name\": " << json_string(fn.name) << ", \"line\": " << fn.loc.line
                  << ", \"locals\": " << locals(fn.body, ps) << "}";
                first = false;
            }
            o << (first ? "],\n" : "\n      ],\n");

            o << "      \"handlers\": [";
            first = true;
            auto one_handler = [&](const Element& e, const Handler& h) {
                const std::string cls = scope_cls(info, e.owning_repeat);
                std::vector<std::string> ps;
                if (!h.is_native)
                    ps = params_of(handler_params(h));
                o << (first ? "\n" : ",\n") << "        {\"cxx\": "
                  << json_string(ns + cls + "::h" + std::to_string(h.index) + "_")
                  << ", \"name\": " << json_string(elem_name(e) + "." + h.name)
                  << ", \"line\": " << h.loc.line
                  << ", \"locals\": " << locals(h.body, ps) << "}";
                first = false;
            };
            for (const Element* e : info.elements)
                for (const Handler& h : e->handlers)
                    if (h.index >= 0)
                        one_handler(*e, h);
            for (const Element* rep : info.repeats)
                for (const Handler& h : rep->handlers)
                    if (h.index >= 0)
                        one_handler(*rep, h);
            o << (first ? "],\n" : "\n      ],\n");

            o << "      \"bindings\": [";
            first = true;
            for (const Slot& s : info.slots)
            {
                const int line = slot_line(s);
                if (line <= 0)
                    continue;
                std::string name = s.assign && s.elem ? elem_name(*s.elem) + "." + s.assign->name
                                 : s.prop             ? s.prop->name
                                                      : slot_id(s);
                o << (first ? "\n" : ",\n") << "        {\"slot\": " << json_string(slot_id(s))
                  << ", \"name\": " << json_string(name) << ", \"line\": " << line
                  << ", \"level\": " << s.level << "}";
                first = false;
            }
            o << (first ? "]\n" : "\n      ]\n") << "    }";
        }
        o << (first_c ? "]\n}\n" : "\n  ]\n}\n");
        return o.str();
    }

    // Pastes C++ from the .dil. A #line before it makes the C++ compiler report
    // errors against the .dil; one after it puts the generated file's own
    // numbering back.
    //
    // Line for line from the .dil, then back, as markers finish() turns into
    // #line directives once the file is whole -- with or without debug lines.
    // Counting the lines of `o` here instead counted those of whatever buffer
    // the body was being written into, which is spliced into the file later:
    // every line number after the first native function was off (dilc review
    // 2026-10-28).
    void native_body(std::ostringstream& o, const std::string& text, int line) const
    {
        dl::native(o, true, line);
        o << text;
        if (text.empty() || text.back() != '\n')
            o << "\n";
        dl::cpp(o, true);
    }

    void block(std::ostringstream& o, const Block& b, const Body& body, const Ek& k,
               const Info& info, int depth) const
    {
        for (const StmtPtr& s : b)
            stmt(o, *s, body, k, info, depth);
    }

    // One of the handlers merged into one: a lambda run where it stands, so
    // that its `return` leaves it and the next runs. Of those that answer
    // something -- Back taken, a close refused -- the first that does is the
    // answer, and the rest do not run.
    void handler_part(std::ostringstream& o, const Stmt& s, const Body& body, const Ek& k,
                      const Info& info, int depth) const
    {
        const std::string in((size_t)depth * 4, ' ');
        const bool        answers = stop_returns_value_;
        // true ends onBackPressed and the app's onClosing; false a Window's
        // dil_closing, which answers whether it may close.
        const bool  ends = cur_handler_ != nullptr;
        // C++ sees the parameters under the names it was written against.
        std::string takes, gives;
        if (s.is_native && cur_handler_ && cur_handler_->signal_of)
            for (size_t i = 0; i < s.handler_params.size() && i < cur_handler_->signal_of->params.size(); ++i)
            {
                const std::string &mine = s.handler_params[i], &its = cur_handler_->signal_of->params[i].name;
                if (mine.empty() || its.empty() || mine == its)
                    continue;
                takes += (takes.empty() ? "" : ", ") + std::string("[[maybe_unused]] auto& p_") + mine;
                gives += (gives.empty() ? "" : ", ") + std::string("p_") + its;
            }
        o << in << (answers ? "if ([&](" : "[&](") << takes << (answers ? ") -> bool" : ")") << "\n" << in << "{\n";
        if (s.is_native)
        {
            if (!cur_handler_)   // in a function, which is a member
                o << in << "    [[maybe_unused]] auto& self = *this;\n";
            element_refs(o, info, "self.", "");
            native_body(o, s.native, s.native_line);
        }
        else
            block(o, s.body, body, k, info, depth + 1);
        if (answers && (s.is_native || !leaves(s.body)))
            o << in << "    return " << (ends ? "false" : "true") << ";\n";
        o << in << "}(" << gives << ")";
        if (answers)
            o << (ends ? ")\n" : " == false)\n") << in << "    return " << (ends ? "true" : "false");
        o << ";\n";
    }

    void stmt(std::ostringstream& o, const Stmt& s, const Body& body, const Ek& k,
              const Info& info, int depth) const
    {
        const std::string in((size_t)depth * 4, ' ');
        const Ek          plain = k.plain();

        // --debug-lines: this statement's C++ is its .dil line.
        dl::at(o, opt_.debug_lines, s.loc.line);

        switch (s.kind)
        {
        case StmtKind::Block:
            if (s.handler_part)
            {
                handler_part(o, s, body, k, info, depth);
                return;
            }
            // `benchmark { }`: run again and again, timed (dil_test.h's BenchLoop).
            if (s.name == "benchmark")
                o << in << "for (::dil::test::detail::BenchLoop dil_bench_(::dil::test::detail::Loc{ "
                  << cxx_string_literal(opt_.source_name) << ", " << s.loc.line
                  << " }); dil_bench_.next();)\n";
            o << in << "{\n";
            block(o, s.body, body, k, info, depth + 1);
            o << in << "}\n";
            return;

        case StmtKind::Let:
        {
            const Local& l = body.locals[(size_t)s.local];
            o << in << (l.used ? "" : "[[maybe_unused]] ") << cxx_type(l.type) << " "
              << local_name(s.local, s.name);
            // `var x;` -- no value yet: its type's default, until the first
            // assignment.
            // k, not plain: in a length binding written as a block the value
            // is in the binding's units, so `let w = 10px` stays pixels.
            if (s.value)
                o << " = " << ex(*s.value, k) << ";\n";
            else
                o << default_init(l.type) << ";\n";   // an enum's first value, not 0 (dilc review 2026-10-29 #11)
            return;
        }

        case StmtKind::Assign:
            assign(o, s, k, info, body, in);
            return;

        case StmtKind::Expr:
            if (s.value && s.value->callee == Callee::ListMethod)
                path_write(o, s, k, info, body, in);
            else if (s.value && s.value->callee == Callee::ModelMethod && s.value->text != "get")
                list_model_call(o, *s.value, k, info, in);
            else if (s.value && testcase_stmt(o, *s.value, plain, in))
                ;   // verify/compare/skip/fail/tryVerify/tryCompare: written above
            else if (s.value)
                o << in << ex(*s.value, plain) << ";\n";
            return;

        case StmtKind::If:
        {
            // An `else` that holds one `if` and nothing else is written
            // `else if`, in a row rather than each inside the last: the same
            // thing to C++, without a level of braces for every branch -- of
            // which a C++ compiler takes a couple of hundred (clang: 256), and
            // a `switch` (lowered to this chain) or a long `else if` has more.
            const Stmt* at = &s;

            // A chain longer than a C++ compiler nests: MSVC counts every
            // `else if` as a block inside the last and stops at 128 (C1061).
            // Written as ifs one after another, a flag saying one was taken:
            //
            //     bool took = false;
            //     if (a)          { took = true; ... }
            //     if (!took && b) { took = true; ... }
            //     if (!took)      { ... }                 // the else
            //
            // The conditions are still tried in order and only until one
            // holds. What C++ can no longer see is that a chain whose every
            // branch returns never falls out of its end, so that is said.
            size_t links = 1;
            for (const Stmt* p = &s; p->else_body.size() == 1 && p->else_body[0] &&
                                     p->else_body[0]->kind == StmtKind::If; p = p->else_body[0].get())
                ++links;
            if (links > kNestedIfs)
            {
                const std::string took = "dil_took" + std::to_string(tmp_++) + "_";
                const std::string in1  = in + "    ";
                bool              all_leave = true;
                o << in << "{\n" << in1 << "bool " << took << " = false;\n";
                for (bool first = true;; first = false)
                {
                    const std::string test = cond(*at->value, plain);   // in its own parentheses
                    o << in1 << "if " << (first ? test : "(!" + took + " && " + test + ")") << "\n"
                      << in1 << "{\n" << in1 << "    " << took << " = true;\n";
                    block(o, at->body, body, k, info, depth + 2);
                    o << in1 << "}\n";
                    all_leave = all_leave && leaves(at->body);
                    if (at->else_body.size() != 1 || !at->else_body[0] ||
                        at->else_body[0]->kind != StmtKind::If)
                        break;
                    at = at->else_body[0].get();
                }
                if (!at->else_body.empty())
                {
                    o << in1 << "if (!" << took << ")\n" << in1 << "{\n";
                    block(o, at->else_body, body, k, info, depth + 2);
                    o << in1 << "}\n";
                    if (all_leave && leaves(at->else_body))
                        o << in1 << "std::abort();   // not reached: every branch above leaves\n";
                }
                o << in << "}\n";
                return;
            }

            for (bool first = true;; first = false)
            {
                o << in << (first ? "if " : "else if ") << cond(*at->value, plain) << "\n" << in << "{\n";
                block(o, at->body, body, k, info, depth + 1);
                o << in << "}\n";
                if (at->else_body.size() != 1 || !at->else_body[0] ||
                    at->else_body[0]->kind != StmtKind::If)
                    break;
                at = at->else_body[0].get();
            }
            if (!at->else_body.empty())
            {
                o << in << "else\n" << in << "{\n";
                block(o, at->else_body, body, k, info, depth + 1);
                o << in << "}\n";
            }
            return;
        }

        case StmtKind::While:
            o << in << "while " << cond(*s.value, plain) << "\n" << in << "{\n";
            block(o, s.body, body, k, info, depth + 1);
            o << in << "}\n";
            return;

        // JavaScript's do-while is C++'s: a `continue` in the body goes to
        // the test in both.
        case StmtKind::DoWhile:
            o << in << "do\n" << in << "{\n";
            block(o, s.body, body, k, info, depth + 1);
            o << in << "} while " << (s.value ? cond(*s.value, plain) : std::string("(false)")) << ";\n";
            return;

        case StmtKind::For:
        {
            const std::string v = local_name(s.local, s.name);
            if (!s.end)
            {
                // Over a list's elements, or a map's keys --
                // a `std::map`'s range-for yields `pair<const K,
                // V>`, so the loop variable is bound to `.first` rather than
                // the pair itself. A property's list/map is copied first: the
                // body may change state, and a reference into the property
                // would not survive that.
                const char*       unused = body.locals[(size_t)s.local].used ? "" : "[[maybe_unused]] ";
                const bool        is_map = s.value->type.kind == TypeKind::Map;
                const std::string kv     = "dil_kv" + std::to_string(s.local) + "_";
                if (s.copy)
                {
                    const std::string src = "dil_src" + std::to_string(s.local) + "_";
                    o << in << "{\n"
                      << in << "    const auto " << src << " = " << ex(*s.value, plain) << ";\n";
                    if (is_map)
                        o << in << "    for (const auto& " << kv << " : " << src << ")\n"
                          << in << "    {\n"
                          << in << "        " << unused << "const auto& " << v << " = " << kv << ".first;\n";
                    else
                        o << in << "    for (" << unused << "const auto& " << v << " : " << src << ")\n"
                          << in << "    {\n";
                    block(o, s.body, body, k, info, depth + 2);
                    o << in << "    }\n" << in << "}\n";
                }
                else if (is_map)
                {
                    o << in << "for (const auto& " << kv << " : " << ex(*s.value, plain) << ")\n"
                      << in << "{\n"
                      << in << "    " << unused << "const auto& " << v << " = " << kv << ".first;\n";
                    block(o, s.body, body, k, info, depth + 1);
                    o << in << "}\n";
                }
                else
                {
                    o << in << "for (" << unused << "const auto& " << v << " : "
                      << ex(*s.value, plain) << ")\n" << in << "{\n";
                    block(o, s.body, body, k, info, depth + 1);
                    o << in << "}\n";
                }
                return;
            }

            // The end of the range is evaluated once, before the first pass.
            const std::string end = "dil_e" + std::to_string(s.local) + "_";
            o << in << "for (int " << v << " = " << ex(*s.value, plain) << ", " << end << " = "
              << ex(*s.end, plain) << "; " << v << " < " << end << "; ++" << v << ")\n"
              << in << "{\n";
            block(o, s.body, body, k, info, depth + 1);
            o << in << "}\n";
            return;
        }

        case StmtKind::Return:
            o << in << "return";
            if (s.value)
                o << " " << ex(*s.value, k);   // a length binding's block keeps its units (px)
            o << ";\n";
            return;

        case StmtKind::Break:
            o << in << "break;\n";
            return;

        case StmtKind::Continue:
            o << in << "continue;\n";
            return;
        }
    }

    // A ListModel's append, insert, remove, move, set, setProperty or clear, and
    // then whatever reads its rows outside a delegate hears about it.
    void list_model_call(std::ostringstream& o, const Expr& call, const Ek& k, const Info& info,
                         const std::string& in) const
    {
        const Ek          plain = k.plain();
        const Element&    lm    = *call.ref_elem;
        // An inline model inside a repeated block is the copy's own (dilc
        // review pass 2, 2026-10-18): the call and the dirty bits go to it.
        const std::string m     = k.of(&lm) + lm.var;
        const std::string row   = lm.row_struct ? lm.row_struct->cxx : std::string("int");
        auto arg = [&](size_t i) { return i < call.a.size() ? ex(*call.a[i], plain) : std::string("0"); };
        const std::string& n = call.text;

        o << in << "{\n";
        if (n == "append")
            o << in << "    " << m << ".append(" << arg(0) << ");\n";
        else if (n == "insert")
            o << in << "    " << m << ".insert(" << arg(0) << ", " << arg(1) << ");\n";
        else if (n == "remove")
            o << in << "    " << m << ".remove(" << arg(0) << ", "
              << (call.a.size() > 1 ? arg(1) : std::string("1")) << ");\n";
        else if (n == "move")
            o << in << "    " << m << ".move(" << arg(0) << ", " << arg(1) << ", "
              << (call.a.size() > 2 ? arg(2) : std::string("1")) << ");\n";
        else if (n == "clear")
            o << in << "    " << m << ".clear();\n";
        else if (n == "set" && call.a.size() == 2 && call.a[1]->kind == ExprKind::StructLit)
        {
            // set() changes the roles it names and leaves the rest.
            const Expr& lit = *call.a[1];
            o << in << "    const int dil_i_ = " << arg(0) << ";\n"
              << in << "    if (" << row << "* dil_r_ = " << m << ".edit(dil_i_))\n"
              << in << "    {\n"
              << in << "        uint64_t dil_f_ = 0;\n";
            for (size_t i = 0; i < lit.fields.size() && i < lit.a.size(); ++i)
            {
                // The C++ spelling, as setProperty and path writes use
                // (dilc review 2026-10-19: one of the two would drift).
                std::string f = lit.fields[i];
                if (lm.row_struct)
                    for (const FieldDecl& fd : lm.row_struct->fields)
                        if (fd.name == lit.fields[i])
                            f = fd.cxx;
                o << in << "        {\n"
                  << in << "            const auto dil_v_ = " << ex(*lit.a[i], plain) << ";\n"
                  << in << "            if (dil_r_->" << f << " != dil_v_)\n"
                  << in << "            {\n"
                  << in << "                dil_r_->" << f << " = dil_v_;\n"
                  << in << "                dil_f_ |= "
                  << (lm.row_struct ? field_flag(*lm.row_struct, f) : row + "::F_" + f) << ";\n"
                  << in << "            }\n"
                  << in << "        }\n";
            }
            o << in << "        " << m << ".changed(dil_i_, dil_i_, dil_f_);\n"
              << in << "    }\n";
        }
        else if (n == "set")
            o << in << "    " << m << ".set(" << arg(0) << ", " << arg(1) << ");\n";
        else if (n == "setProperty" && call.field)
        {
            const std::string f = call.field->cxx;
            o << in << "    const int dil_i_ = " << arg(0) << ";\n"
              << in << "    const auto dil_v_ = " << arg(2) << ";\n"
              << in << "    " << row << "* dil_r_ = " << m << ".edit(dil_i_);\n"
              << in << "    if (dil_r_ && dil_r_->" << f << " != dil_v_)\n"
              << in << "    {\n"
              << in << "        dil_r_->" << f << " = dil_v_;\n"
              << in << "        " << m << ".changed(dil_i_, dil_i_, "
              << (lm.row_struct ? field_flag(*lm.row_struct, f) : row + "::F_" + f) << ");\n"
              << in << "    }\n";
        }
        const std::string g = info.comp->name + "_g";
        if (lm.list_rev_slot >= 0)
            o << in << "    " << k.scope(lm.owning_repeat) << "dirty_.or_sparse(" << g << "::kMasks[" << g
              << "::" << slot_id(info.slots[(size_t)lm.list_rev_slot]) << "]);\n";
        o << in << "}\n";
    }

    // The rows a scope's ListModels start with, from their ListElements:
    // the component's in build(), a copy's own in its constructor (dilc
    // review pass 2, 2026-10-18).
    void list_model_rows(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* e : elements_in(info, scope))
        {
            if (e->kind != "ListModel" || !e->row_struct || e->owning_repeat != scope)
                continue;
            int rows = 0;
            for (const ElementPtr& ch : e->children)
                rows += ch->kind == "ListElement" ? 1 : 0;
            // None written (rows appended at run time): nothing to start with,
            // and no array, which C++ cannot make of size 0.
            if (rows == 0)
                continue;
            o << "    {\n"
                 "        static const " << e->row_struct->cxx << "* (*const rows_)() = []() {\n"
                 "            static const " << e->row_struct->cxx << " k[" << rows << "] = {\n";
            for (const ElementPtr& ch : e->children)
            {
                if (ch->kind != "ListElement")
                    continue;
                o << "                { ";
                for (size_t i = 0; i < e->row_struct->fields.size(); ++i)
                {
                    const FieldDecl&  fd = e->row_struct->fields[i];
                    const Assignment* a  = assignment_of(*ch, fd.name);
                    std::string       v  = a && a->value ? ex(*a->value, Ek{}) : default_expr(fd.type);
                    if (fd.type.kind == TypeKind::Real)
                        v = "(double)(" + v + ")";
                    o << (i ? ", " : "") << v;
                }
                o << " },\n";
            }
            o << "            };\n"
                 "            return k;\n"
                 "        };\n";
            if (e->list_mutated)
                o << "        " << e->var << ".assign(std::vector<" << e->row_struct->cxx << ">(rows_(), rows_() + "
                  << rows << "));\n";
            else
                o << "        " << e->var << ".point_at(rows_(), " << rows << ");\n";
            o << "    }\n";
        }
    }

    // A write into part of a local or a property, as in p.a = v or xs[i] = v, or
    // a list method on one. Each index is checked on the way down, and one out of
    // range writes nothing. A property is changed in place, and what reads it is
    // dirtied only if something actually changed.
    void path_write(std::ostringstream& o, const Stmt& s, const Ek& k, const Info& info,
                    const Body& body, const std::string& in) const
    {
        const Ek          plain = k.plain();
        const bool        prop = s.prop != nullptr;
        const std::string line = std::to_string(s.loc.line);
        const Expr*       call = s.kind == StmtKind::Expr ? s.value.get() : nullptr;
        std::string       ind  = in + "    ";

        o << in << "{\n";

        // JavaScript reads where a value goes before the value: `xs[nx()] =
        // nx()` writes xs[1] = 2. When the value calls a function, each index
        // is taken first (dilc review 2026-10-28b); the walk down still comes
        // after the value, which may grow or shrink the list it walks.
        std::vector<std::string> idx(s.path.size());
        // ...and when an index calls one, all of them are taken first too: the
        // value may read what it changes (`xs[nx()] = n`), and a global's or an
        // instance's copy, taken below, must not miss it (dilc review
        // 2026-10-29 #3).
        // A removeAt's index and a map remove's key are values the same way
        // (2026-11-11): written inside the walk, `rows[0].xs.removeAt(next())`
        // ran next() while the walk held pointers into `rows` -- which next()
        // may clear or grow -- and not at all when rows[0] was out of range.
        const bool  takes = call && !call->a.empty() &&
                            (call->text == "append" || call->text == "removeAt" || call->text == "remove" ||
                             call->text == "insert");
        const Expr* value = !call ? s.value.get() : takes ? call->a[0].get() : nullptr;
        // xs.insert(i, v): where it goes, then what goes there, both before the walk.
        const bool  insert = call && call->text == "insert" && call->a.size() == 2;
        bool index_calls = insert && impure(*call->a[1]);
        for (const PathStep& ps : s.path)
            index_calls = index_calls || (!ps.field && ps.index && impure(*ps.index));
        if ((value && impure(*value)) || index_calls)
            for (size_t i = 0; i < s.path.size(); ++i)
                if (!s.path[i].field && s.path[i].index && !constant(*s.path[i].index))
                {
                    idx[i] = "dil_i" + std::to_string(i) + "_";
                    o << ind << "const auto " << idx[i] << " = " << ex(*s.path[i].index, plain) << ";\n";
                }
        const auto index_of = [&](size_t i) { return idx[i].empty() ? ex(*s.path[i].index, plain) : idx[i]; };

        // The value first, before the walk down to where it goes.
        if (!call)
            o << ind << "const " << cxx_type(s.target->type) << " dil_v_ = " << ex(*s.value, plain) << ";\n";
        else if (call->text == "append" && call->object && call->object->type.elem)
            o << ind << "const " << cxx_type(*call->object->type.elem) << " dil_v_ = "
              << ex(*call->a[0], plain) << ";\n";
        else if (insert && call->object && call->object->type.elem)
            o << ind << "const int dil_at_ = " << ex(*call->a[0], plain) << ";\n"
              << ind << "const " << cxx_type(*call->object->type.elem) << " dil_v_ = "
              << ex(*call->a[1], plain) << ";\n";
        // What is removed, taken before the walk too -- unless it is a constant.
        const bool rm_first = call && (call->text == "removeAt" || call->text == "remove") && !call->a.empty() &&
                              !constant(*call->a[0]);
        if (rm_first)
            o << ind << "const auto dil_v_ = " << ex(*call->a[0], plain) << ";\n";
        if (prop)
            o << ind << "bool dil_wrote_ = false;\n";

        // A block's own property lives in the copy (dilc review 2026-10-19
        // S2-12): sema says so with s.elem, the element that declares it.
        bool bprop = false;
        if (prop && s.elem)
            for (const PropDecl& bp : s.elem->block_props)
                bprop = bprop || &bp == s.prop;
        const std::string owner = bprop ? k.copy_of(s.elem->owning_repeat) : std::string(k.out());
        // A global's property or an instance's (dilc review 2026-10-19, fix
        // rep): changed in a copy of it and given back through its setter,
        // which tells whatever watches it.
        std::string setter;
        if (prop && s.global)
        {
            o << ind << "auto dil_c_ = " << s.global->name << "::" << s.prop->name << "();\n";
            setter = s.global->name + "::set_" + s.prop->name;
        }
        else if (prop && !bprop && s.elem && s.elem->instance_of)
        {
            const std::string inst = k.of(s.elem) + s.elem->var;
            o << ind << "auto dil_c_ = " << inst << "." << s.prop->name << "();\n";
            setter = inst + ".set_" + s.prop->name;
        }
        o << ind << "auto* dil_p0_ = &"
          << (!setter.empty() ? std::string("dil_c_")
              : prop          ? owner + s.prop->name + "_"
              : s.path_param  ? "p_" + s.path_param->name   // a MouseEvent, by reference
                              : local_name(s.local, body.locals[(size_t)s.local].name))
          << ";\n";

        // A list a repeated block follows is told which row changed, and
        // which field of it, or where rows came and went.
        const bool        follow = prop && !bprop && setter.empty() && s.prop->as_model;
        const std::string lref   = follow ? std::string(k.out()) + "dil_list_" + s.prop->name + "_"
                                          : std::string();
        const bool        row_write = follow && !s.path.empty() && !s.path[0].field;
        if (row_write)
            o << ind << "const int dil_row_ = " << index_of(0) << ";\n";
        if (follow && s.path.empty() && call && call->text == "removeAt")
            o << ind << "const int dil_row_ = " << (rm_first ? std::string("dil_v_") : ex(*call->a[0], plain))
              << ";\n";
        if (follow && s.path.empty() && call && call->text == "clear")
            o << ind << "const int dil_rows_ = (int)dil_p0_->size();\n";

        std::string ptr = "dil_p0_";
        std::string closing;
        for (size_t i = 0; i < s.path.size(); ++i)
        {
            const std::string next = "dil_p" + std::to_string(i + 1) + "_";
            if (s.path[i].field)
            {
                o << ind << "auto* " << next << " = &" << ptr << "->" << s.path[i].field->cxx << ";\n";
            }
            else if (s.path[i].is_map)
            {
                // A map key always succeeds (dil::map_ptr inserts if it is
                // new), but the same `if (auto ...) { }` shape as a list's
                // still applies cleanly, so the rest of this function need
                // not know the difference. A key it adds is a change by
                // itself, whatever is then written there (dilc review
                // 2026-10-28: `m["new"] = 0` told nobody, and a global's
                // copy was never given back).
                o << ind << "if (auto " << next << " = dil::map_ptr(*" << ptr << ", "
                  << index_of(i) << (prop ? ", &dil_wrote_" : "") << "))\n"
                  << ind << "{\n";
                closing = ind + "}\n" + closing;
                ind += "    ";
            }
            else
            {
                // `auto`, not `auto*`: a list<bool>'s element is a dil::BitPtr.
                o << ind << "if (auto " << next << " = dil::at_ptr(*" << ptr << ", "
                  << (i == 0 && row_write ? std::string("dil_row_") : index_of(i))
                  << ", " << line << "))\n" << ind << "{\n";
                closing = ind + "}\n" + closing;
                ind += "    ";
            }
            ptr = next;
        }

        if (!call)
        {
            if (prop)
                o << ind << "if (*" << ptr << " != dil_v_)\n" << ind << "{\n"
                  << ind << "    *" << ptr << " = dil_v_;\n" << ind << "    dil_wrote_ = true;\n"
                  << ind << "}\n";
            else
                o << ind << "*" << ptr << " = dil_v_;\n";
        }
        else if (call->text == "append")
        {
            o << ind << ptr << "->push_back(dil_v_);\n";
            if (prop)
                o << ind << "dil_wrote_ = true;\n";
        }
        else if (insert)
        {
            const std::string put = "dil::insert_at(*" + ptr + ", dil_at_, dil_v_, " + line + ")";
            if (prop)
                o << ind << "if (" << put << ")\n" << ind << "    dil_wrote_ = true;\n";
            else
                o << ind << put << ";\n";
        }
        else if (call->text == "removeAt")
        {
            const std::string at = (follow && s.path.empty()) ? std::string("dil_row_")
                                 : rm_first                   ? std::string("dil_v_")
                                                              : ex(*call->a[0], plain);
            const std::string rm = "dil::remove_at(*" + ptr + ", " + at + ", " + line + ")";
            if (prop)
                o << ind << "if (" << rm << ")\n" << ind << "    dil_wrote_ = true;\n";
            else
                o << ind << rm << ";\n";
        }
        else if (call->text == "remove")
        {
            // m.remove(k): erase() returns the count
            // removed (0 or 1), which reads as bool exactly as remove_at's
            // does.
            const std::string rm = ptr + "->erase(" +
                                   (rm_first ? std::string("dil_v_") : ex(*call->a[0], plain)) + ")";
            if (prop)
                o << ind << "if (" << rm << ")\n" << ind << "    dil_wrote_ = true;\n";
            else
                o << ind << rm << ";\n";
        }
        else
        {
            o << ind << "if (!" << ptr << "->empty())\n" << ind << "{\n"
              << ind << "    " << ptr << "->clear();\n";
            if (prop)
                o << ind << "    dil_wrote_ = true;\n";
            o << ind << "}\n";
        }

        o << closing;
        if (!setter.empty())
            o << in << "    if (dil_wrote_)\n"
              << in << "        " << setter << "(dil_c_);\n";
        else if (bprop)
            o << in << "    if (dil_wrote_)\n"
              << in << "        " << owner << "dil_bp_" << s.prop->name << "_changed_();\n";
        else if (prop)
        {
            const std::string g  = info.comp->name + "_g";
            const Slot&       sl = info.slots[(size_t)s.prop->slot];
            o << in << "    if (dil_wrote_)\n"
              << in << "    {\n"
              << in << "        " << k.out() << "dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(sl) << "]);\n";
            // Its watcher hears it, as it hears the setter (dilc review
            // 2026-10-29 #6: `xs.append(1)` ran no onXsChanged).
            if (changed_handler(info, s.prop))
                o << in << "        " << k.out() << "changed_.set(" << g << "::" << slot_id(sl) << ");\n";
            if (follow && row_write)
            {
                // The first field below the row, when there is one, is all
                // that can have changed.
                const std::string fields =
                    (s.path.size() > 1 && s.path[1].field && s.prop->type.elem &&
                     s.prop->type.elem->kind == TypeKind::Struct && s.prop->type.elem->st)
                    ? field_flag(*s.prop->type.elem->st, s.path[1].field->cxx)
                    : std::string("dil::kAllFields");
                o << in << "        " << lref << ".changed(dil_row_, dil_row_, " << fields << ");\n";
            }
            else if (follow && call && call->text == "append")
                o << in << "        " << lref << ".inserted(" << lref << ".count() - 1, " << lref
                  << ".count() - 1);\n";
            else if (follow && s.path.empty() && insert)
                o << in << "        " << lref << ".inserted(dil_at_, dil_at_);\n";
            else if (follow && call && call->text == "removeAt")
                o << in << "        " << lref << ".removed(dil_row_, dil_row_);\n";
            else if (follow && call && call->text == "clear")
                o << in << "        " << lref << ".removed(0, dil_rows_ - 1);\n";
            o << in << "    }\n";
        }
        o << in << "}\n";
    }

    void assign(std::ostringstream& o, const Stmt& s, const Ek& k, const Info& info,
                const Body& body, const std::string& in) const
    {
        const Ek          plain = k.plain();
        const std::string self = k.self;

        switch (s.tgt)
        {
        case Target::Path:
            path_write(o, s, k, info, body, in);
            return;

        case Target::Local:
        {
            // `s = s + piece` (and `s += piece`) on a local string: the pieces
            // are added to the string where it is rather than to a copy of it,
            // so a loop that builds a string costs what it adds, not the whole
            // string each turn. Only when nothing else in the value reads the
            // local. (`std::move(s) + piece` would not do: a library may give
            // the sum of two temporaries a buffer of exactly its size, and
            // MSVC's does.)
            const std::string name = local_name(s.local, s.target->text);
            // k, not plain, as its `let`: in a length binding written as a block,
            // `w = w + 5px` adds pixels (2026-12-16).
            const std::string v    = ex(*s.value, k);
            const std::string copy = "(std::string(" + name + ") + ";
            if (appends_to_local(*s.value, s.local) && v.compare(0, copy.size(), copy) == 0 &&
                one_group(v))
            {
                o << in << name << " += (std::string() + " << v.substr(copy.size()) << ";\n";
                return;
            }
            o << in << name << " = " << v << ";\n";
            return;
        }

        case Target::Param:
            o << in << "p_" << s.target->text << " = " << ex(*s.value, plain) << ";\n";
            return;

        case Target::Prop:
            o << in << k.out() << "set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;

        case Target::Global:
            o << in << s.global->name << "::set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;

        case Target::Scroll:
            o << in << k.of(s.elem) << s.elem->var
              << (s.name == "contentX" ? ".set_content_x("
                  : s.name == "contentY" ? ".set_content_y(" : ".set_offset(")
              << length_ex(*s.value, plain) << ");\n";
            return;

        case Target::InstProp:
            // Changed by the states: it lands in what the property goes back to.
            if (const StateOverride* ov = override_of_inst(info, s.elem, s.prop))
            {
                override_write(o, in, info, *ov, *s.value, k);
                return;
            }
            // Animated by a Behavior in this holder: the value is where it heads.
            if (const AnimInfo* an = anim_of_inst(info, s.elem, s.prop))
            {
                const std::string A = k.of(s.elem) + an->var;
                o << in << A << ".to(" << ex(*s.value, plain) << ", "
                  << spec_of(*an, anim_index(info, an), k.out()) << ");\n"
                  << in << k.of(s.elem) << s.elem->var << ".set_" << s.prop->name << "(" << A
                  << ".value());\n";
                return;
            }
            o << in << k.of(s.elem) << s.elem->var << ".set_" << s.prop->name << "("
              << ex(*s.value, plain) << ");\n";
            return;

        case Target::State:
        {
            const StateMachine& m = info.machines[(size_t)s.local];
            o << in << k.out() << m.prefix << "_set_ = " << ex(*s.value, plain) << ";\n"
              << in << k.out() << "dirty_.or_sparse(" << info.comp->name << "_g::kMasks["
              << info.comp->name << "_g::" << slot_id(info.slots[(size_t)m.set_slot]) << "]);\n";
            return;
        }

        case Target::BlockProp:
            o << in << k.copy_of(s.elem->owning_repeat) << "set_" << s.prop->name << "("
              << ex(*s.value, plain) << ");\n";
            return;

        // Through a handle; nothing happens when it names nothing.
        case Target::HandleProp:
        {
            const std::string p = "dil_p" + std::to_string(tmp_++) + "_";
            o << in << "if (auto* " << p << " = dil::as<" << handle_cls(s.target->a[0]->type) << ">("
              << ex(*s.target->a[0], plain) << "))\n"
              << in << "    " << p << "->set_" << s.prop->name << "(" << ex(*s.value, plain) << ");\n";
            return;
        }

        case Target::DelegateGroup:
        {
            const Element&    dm = *s.elem->dm_model;
            const std::string v  = k.of(&dm) + dm.var;
            o << in << v << ".set_in(" << v << ".map_to_source(" << k.copy_of(s.elem) << "i_), " << s.group_bit
              << ", " << ex(*s.value, plain) << ");\n";
            return;
        }

        case Target::ViewDelay:
            o << in << k.of(s.elem->parent) << s.elem->parent->var << ".set_delay_remove("
              << pointer_to(k.copy_of(s.elem)) << ", " << ex(*s.value, plain) << ");\n";
            return;

        case Target::Through:
            if (s.target->ref_what == 't')
                o << in << "dil::window_set_title(" << ex(*s.target->a[0], plain) << ", "
                  << ex(*s.value, plain) << ");\n";
            else
                o << in << "dil::window_set(" << ex(*s.target->a[0], plain) << ", '"
                  << s.target->ref_what << "', (double)(" << ex(*s.value, plain) << "));\n";
            return;

        case Target::HandleParent:
            o << in << "dil::reparent(" << ex(*s.target->a[0], plain) << ", " << k.of(s.elem)
              << "dil_created_, " << element_item(*s.elem, k.of(s.elem)) << ");\n";
            return;

        case Target::ElemProp:
            break;

        default:
            return;
        }

        // `anim.running = true` starts it: with what its bindings say now, as
        // start() does (anim_refresh).
        if (s.elem->attached_as == "animation" && std::string(s.spec->name) == "running")
        {
            const std::string fresh = anim_refresh(*s.elem, plain);
            if (!fresh.empty())
                o << in << fresh << "\n";
        }

        const std::string f = element_item(*s.elem, k.of(s.elem)) + "." + s.spec->field;

        // A property a state changes keeps its own value beside the states', so
        // the write lands there and the states' slot decides what shows.
        if (const StateOverride* ov = override_of(info, s.elem, s.spec))
        {
            override_write(o, in, info, *ov, *s.value, k);
            return;
        }

        if (const AnimInfo* an = anim_of(info, s.elem, s.spec))
        {
            o << in << write_value(s.spec, *s.elem, *s.value, an,
                                   spec_of(*an, anim_index(info, an), k.out()), k) << "\n";
        }
        else if (s.spec->sink == Sink::DragActive || s.spec->sink == Sink::Focus ||
                 s.spec->sink == Sink::Accessor || s.spec->sink == Sink::Tip || s.spec->sink == Sink::Piece)
        {
            o << in << write_value(s.spec, *s.elem, *s.value, nullptr, "", k) << "\n";
        }
        else if (s.spec->sink == Sink::ImageSrc)
        {
            // Reads the file and decodes it, and does nothing when the path is
            // the one it already has.
            o << in << k.of(s.elem) << s.elem->var << ".set_source("
              << ex(*s.value, plain) << ");\n";
        }
        else if (s.spec->sink == Sink::Size)
        {
            if (s.value->ref == Ref::Keyword)
            {
                o << in << f << "_mode = "
                  << (s.value->text == "content" ? "dil::SizeMode::Content" : "dil::SizeMode::Fill")
                  << ";\n";
            }
            else
            {
                // frac * available + off, split as a binding's is.
                // The value at 0% once, kept: it is the offset, and the
                // fraction is the value at 100% less it (a call in the value
                // runs once per percentage it is worked out at, not three
                // times).
                o << in << f << "_mode = dil::SizeMode::Affine;\n"
                  << in << "{\n"
                  << in << "    const float dil_at0_ = (float)(" << with_pct(*s.value, false, k) << ");\n";
                if (has_pct(*s.value))
                    o << in << "    " << f << "_frac = (float)(" << with_pct(*s.value, true, k)
                      << ") - dil_at0_;\n";
                else
                    o << in << "    " << f << "_frac = 0.0f;\n";
                o << in << "    " << f << "_off = dil_at0_ * c.scale;\n"
                  << in << "}\n";
                // Pixels of this frame's scale, which no binding gives again:
                // followed when the scale changes (dil::wrote_px, review 2026-11-14).
                o << in << "dil::wrote_px(&" << f << "_off, c.scale" << wrote_owners(*s.elem, k) << ");\n";
            }
        }
        else if (s.spec->length)
        {
            o << in << f << " = " << length_ex(*s.value, plain) << ";\n";
            o << in << "dil::wrote_px(&" << f << ", c.scale" << wrote_owners(*s.elem, k) << ");\n";
        }
        else if (enum_family(s.spec->sink) && s.value->type == Type::String)
        {
            // An enum given its word (dilc review 2026-10-21b #2).
            o << in << f << " = " << enum_value(s.spec, *s.value, k) << ";\n";
        }
        else if (s.spec->sink == Sink::FxColor)
        {
            // An effect's colour is the 32 bits the draw list takes, as a
            // binding writes it: `fx.shadowColor = "#ff0000"` in a handler
            // gave the field a dil::Color (C2440).
            o << in << f << " = (" << ex(*s.value, plain) << ").u32();\n";
        }
        else
        {
            o << in << f << " = " << for_field(s.spec, *s.value, ex(*s.value, plain)) << ";\n";
        }

        // ...and so is the binding the instance's own component gives its root
        // (`Box : Rectangle { width: big ? 200 : 100 }`, and `box.width = 50`
        // in the screen that holds one): the write took the property over, as
        // one written on the instance does. It was the one binding a handler's
        // write did not replace -- the 50 lasted until `big` next changed
        // (review 2026-11-14).
        if (s.elem->instance_of)
            for (const std::string& n : s.elem->instance_of->root_given)
                if (n == s.spec->name)
                {
                    const std::string& cn = s.elem->instance_of->name;
                    o << in << k.of(s.elem) << s.elem->var << ".dil_given_[" << cn << "::kGivenW_" << given_id(n)
                      << "] |= " << cn << "::kGiven_" << given_id(n) << ";\n";
                    break;
                }

        // Whatever reads the property hears about the write, and a binding the
        // write replaces is not evaluated again.
        // By field, as sema's mark_written() pairs them: `border.color = c`
        // breaks a `borderColor:` binding, one field under two spellings.
        for (const Assignment& a : s.elem->props)
        {
            const bool same = a.name == s.spec->name ||
                              (a.spec && a.spec->sink == s.spec->sink &&
                               std::string(a.spec->field) == s.spec->field);
            if (!same || a.slot < 0)
                continue;
            const Slot&       sl = info.slots[(size_t)a.slot];
            const std::string g  = info.comp->name + "_g";
            const std::string on = k.of(s.elem);
            if (sl.breakable)
                o << in << on << "broken_.set(" << g << "::" << slot_id(sl) << ");\n";
            o << in << on << "dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(sl) << "]);\n";
            const std::string x = exports_of(info, sl.index, on);
            if (!x.empty())
                o << in << x.substr(1) << "\n";
            break;
        }
    }

    //-------------------------------------------------------------------------
    // Header
    //-------------------------------------------------------------------------

    std::string header() const
    {
        std::ostringstream o;
        banner(o);
        bool any_repeat = false;
        for (const Info* info : own_infos_)
            any_repeat = any_repeat || !info->repeats.empty();

        o << "#pragma once\n\n";
        o << "#include \"dil/runtime/dil.h\"\n";
        // The app window's onClosing is given to dil::app_close_query_set().
        o << "#include \"dil/runtime/dil_window.h\"\n";
        // A TestCase's generated class derives from TestCaseBase.
        bool any_testcase = false;
        for (const Info* info : own_infos_)
            any_testcase = any_testcase || info->comp->base == "TestCase";
        if (any_testcase)
            o << "#include \"dil/test/dil_test_case.h\"\n";
        // `date`, and what Calendar.* hands a delegate. Declarations and three small
        // structs: what they do is in dil_date.cpp, which only a screen that
        // calls one links.
        o << "#include \"dil/runtime/dil_date.h\"\n";
        // `regexp`: the value and what a string does with one. Declarations;
        // dil_regex.cpp is linked only by a screen that uses a regexp.
        o << "#include \"dil/runtime/dil_regex.h\"\n";
        // `screeninfo`, what Application.screens lists and a Window's `screen` is.
        // Declarations; dil_screen.cpp is linked anyway.
        o << "#include \"dil/runtime/dil_screen.h\"\n";
        // A persisted list, struct or enum is kept as JSON text.
        if (any_text_persist())
            o << "#include \"dil/json/dil_json.h\"\n#include \"dil/runtime/dil_settings.h\"\n";
        if (any_repeat)
            o << "// Repeated blocks own their copies, and a copy has to keep its address\n"
                 "// while the run of them grows and shrinks.\n"
                 "#include \"dil/runtime/dil_pool.h\"\n";
        // A StackView held here may be pushed a page by its name, made into the
        // stack's box.
        bool any_stack = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_stack = any_stack || (e->instance_of && e->instance_of->name == "StackView");
        if (any_stack)
            o << "#include \"dil/runtime/dil_nav.h\"\n"
              << (any_repeat ? "" : "#include \"dil/runtime/dil_pool.h\"\n");

        // The attached ToolTip, which only a file that writes one pulls in.
        bool any_tip = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_tip = any_tip || e->has_tip;
        if (any_tip)
            o << "#include \"dil/runtime/dil_tip.h\"\n";

        // EditableToolBar.*, which only a file that writes one pulls in.
        bool any_piece = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_piece = any_piece || e->has_piece;
        if (any_piece)
            o << "#include \"dil/runtime/dil_toolbar.h\"\n";

        // Canvas (F2): only a file that declares one pulls in
        // dil::CanvasContext/dil::Canvas.
        bool any_canvas = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_canvas = any_canvas || (!e->instance_of && e->kind == "Canvas");
        if (any_canvas)
            o << "#include \"dil/runtime/dil_canvas.h\"\n";

        // Video: only a file that places one pulls in dil::Video.
        bool any_video = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_video = any_video || (!e->instance_of && e->kind == "Video");
        if (any_video)
            o << "#include \"dil/video/dil_video_item.h\"\n";

        // Host: only a file that places one pulls in dil::dyn.
        bool any_host = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_host = any_host || (!e->instance_of && e->kind == "Host");
        if (any_host)
            o << "#include \"dil/dyn/dil_host.h\"\n";

        // A page's StackView.on* handlers hook into the stack runtime.
        bool any_stack_event = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                for (const Handler& h : e->handlers)
                    any_stack_event = any_stack_event || h.kind == HandlerKind::StackEvent;
        if (any_stack_event)
            o << "#include \"dil/runtime/dil_nav.h\"\n";

        // Models, which only a file that follows one pulls in.
        bool any_model = false;
        for (const Info* info : own_infos_)
            any_model = any_model || uses_models(*info);
        if (any_model)
            o << "#include \"dil/runtime/dil_model.h\"\n";

        // Only a file whose components animate pulls in the animation runtime.
        bool any_anim = false;
        for (const Info* info : own_infos_)
            any_anim = any_anim || info->comp->has_anim;
        if (any_anim)
            o << "#include \"dil/runtime/dil_anim.h\"\n";

        // A positioner with add, move or populate transitions.
        bool any_view = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                any_view = any_view || e->motion_slot >= 0;
        if (any_view)
            o << "#include \"dil/runtime/dil_view_transition.h\"\n";

        // ListView.
        bool any_list = false, any_path_view = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
            {
                any_list      = any_list || (!e->instance_of && is_view_kind(e->kind));
                any_path_view = any_path_view || (!e->instance_of && e->kind == "PathView");
            }
        if (any_list)
            o << "#include \"dil/runtime/dil_view.h\"\n";
        if (any_path_view)
            o << "#include \"dil/runtime/dil_pathview.h\"\n";
        bool any_table = false, any_tree = false;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
            {
                any_table = any_table || (!e->instance_of && is_table_kind(e->kind));
                any_tree  = any_tree || (!e->instance_of && e->kind == "TreeView") ||
                            (e->kind == "DelegateModel" && e->dm_tree);
            }
        // A tree<T> property names dil::TreeModel too, and a
        // table<T> one dil::TableModel: a component that only holds the table
        // -- the TableView is in another file -- did not compile.
        for (const Info* info : own_infos_)
            for (const PropDecl& p : info->comp->props)
            {
                any_tree  = any_tree || p.type.kind == TypeKind::Tree;
                any_table = any_table || p.type.kind == TypeKind::Table;
            }
        if (any_table)
            o << "#include \"dil/runtime/dil_table.h\"\n";
        if (any_tree)
            o << "#include \"dil/runtime/dil_tree.h\"\n";

        // F4: a global with a reads(key ...) function keeps
        // its per-key revisions in an unordered_map.
        bool any_key_reads = false;
        for (const GlobalDecl* gp : own_globals_)
            for (const FuncDecl& fn : gp->funcs)
                any_key_reads = any_key_reads || fn.key_reads;
        if (any_key_reads)
            o << "#include <unordered_map>\n";

        // A Request: the node it is, and the generated header of every .req
        // whose class this file holds. Only a screen that wrote one pays for
        // either -- dil_request.h is the one place the core runtime names
        // dil::net.
        {
            std::vector<std::string> req_headers;
            for (const Info* info : own_infos_)
                for (const Element* e : info->elements)
                    if (e->req)
                    {
                        bool seen = false;
                        for (const std::string& h : req_headers)
                            seen = seen || h == e->req->header;
                        if (!seen)
                            req_headers.push_back(e->req->header);
                    }
            if (!req_headers.empty())
            {
                o << "#include \"dil/runtime/dil_request.h\"\n";
                for (const std::string& h : req_headers)
                    o << "#include \"" << h << "\"\n";
            }
        }

        // A Query: the node it is, and the generated header of every .qry whose
        // class this file holds. dil_query.h names dil::sql::qry, which the core
        // runtime does not, so only a screen that wrote one includes it.
        {
            std::vector<std::string> qry_headers;
            for (const Info* info : own_infos_)
                for (const Element* e : info->elements)
                    if (e->qry)
                    {
                        bool seen = false;
                        for (const std::string& h : qry_headers)
                            seen = seen || h == e->qry->header;
                        if (!seen)
                            qry_headers.push_back(e->qry->header);
                    }
            if (!qry_headers.empty())
            {
                o << "#include \"dil/runtime/dil_query.h\"\n";
                for (const std::string& h : qry_headers)
                    o << "#include \"" << h << "\"\n";
            }
        }

        // Whatever this file imports: its components are held by value here, so
        // their definitions have to be visible.
        for (const std::string& h : f_.headers)
            o << "#include \"" << h << "\"\n";

        // Native types: every one this file can name, its own and its imports',
        // since any declaration below may hold one.
        for (const NativeTypeDecl& t : f_.native_types)
            if (!t.header.empty())
                o << "#include \"" << t.header << "\"\n";

        // Native structs: the app's own C++ type, held by value -- its own and
        // its imports', since any declaration below may hold one.
        for (const StructDecl& s : f_.structs)
            if (s.native && !s.header.empty())
                o << "#include \"" << s.header << "\"\n";

        // Native elements: a file declaring one writes its base class, which is
        // a dil::PaintedItem; a file holding one holds the app's class by value.
        {
            bool declares = false, objects = false;
            for (const NativeElementDecl& d : f_.native_elements)
            {
                declares = declares || (!d.imported && !d.object);
                objects  = objects || (!d.imported && d.object);
            }
            if (declares)
                o << "#include \"dil/runtime/dil_painted.h\"\n";
            if (objects)
                o << "#include \"dil/runtime/dil_native_object.h\"\n";
            std::vector<std::string> held;
            for (const Info* info : own_infos_)
                for (const Element* e : info->elements)
                    if (!e->instance_of)
                        if (const NativeKind* nk = native_kind(e->kind))
                            if (std::find(held.begin(), held.end(), nk->decl->header) == held.end())
                                held.push_back(nk->decl->header);
            for (const std::string& h : held)
                o << "#include \"" << h << "\"\n";
        }

        o << "\n"
             "\n#if defined(DIL_HOOKS)\n"
             "// The class below carries a dil::DebugState and names dil::TypeInfo.\n"
             "#include \"dil/runtime/dil_reflect.h\"\n"
             "#endif\n";
        // A `global X reflect` hands C++ its property table in every build.
        if (any_reflect())
            o << "// A `reflect` global below answers reflection() with a dil::GlobalInfo.\n"
                 "#include \"dil/runtime/dil_reflect.h\"\n";

        // The stamp. A generated header and the runtime headers it is compiled
        // against are one API: everything below is named and typed the way this
        // dilc emits it, and an older runtime may not have what it calls.
        // Saying so here makes that one clear error in the generated file
        // rather than a page of them further in.
        o << "\n// Generated against DIL " DIL_VERSION_STRING ". Regenerate after changing DIL.\n"
             "static_assert(DIL_VERSION_HEX >= " << DIL_VERSION_HEX << ",\n"
             "    \"this file was generated by dilc " DIL_VERSION_STRING ", which is newer \"\n"
             "    \"than the DIL runtime headers it is being compiled against\");\n";

        std::ostringstream d;
        d << "\nnamespace " << opt_.ns << " {\n";

        types(d);
        native_bases(d);
        global_decls(d);
        global_reflection_decl(d);

        for (const Info* info : own_infos_)
            component_decl(d, *info);

        d << "\n} // namespace " << opt_.ns << "\n";

        // A name the declarations use that <windows.h> defines as a macro --
        // a property `min`, an id `near` -- would be eaten by it in an app
        // that includes windows.h first (the usual Windows main.cpp order).
        // The header puts each such macro aside around itself.
        const std::string decls = d.str();
        const std::vector<std::string> macros = windows_macro_names(decls);
        if (!macros.empty())
        {
            o << "\n// Names below that <windows.h> defines as macros, put aside for this header.\n";
            for (const std::string& m : macros)
                o << "#pragma push_macro(\"" << m << "\")\n#undef " << m << "\n";
        }
        o << decls;
        for (size_t i = macros.size(); i-- > 0;)
            o << "#pragma pop_macro(\"" << macros[i] << "\")\n";
        return o.str();
    }

    // The same for the .cpp, which only the header had (review 2026-11-14d): a
    // screen whose file-scope native { } includes <windows.h> reads an
    // instance's `near` as `n_card_.near()` after the header has put the macro
    // back, and its reflection getters (DIL_HOOKS) call `->near()` -- neither
    // compiled. The macros are put aside over what dilc wrote, from the first
    // namespace on (every #include is above it), and given back over each
    // pasted native block, which may mean the macro: `min(a, b)`, `SendMessage`.
    // Done on the text with its markers still in (dil_debug_lines.h), so the
    // #line directives finish() writes afterwards count these lines too.
    static std::string guard_source_macros(const std::string& src)
    {
        std::vector<std::string> lines;
        for (size_t at = 0; at < src.size();)
        {
            const size_t e = src.find('\n', at);
            lines.push_back(src.substr(at, e == std::string::npos ? std::string::npos : e - at));
            if (e == std::string::npos)
                break;
            at = e + 1;
            if (at == src.size())
                lines.push_back(std::string());   // the text ended with its line
        }
        const auto marker = [](const std::string& l, char which) {
            return l.size() >= 2 && l[0] == '\x01' && l[1] == which;
        };

        std::string own;
        bool        pasted = false;
        for (const std::string& l : lines)
        {
            if (!l.empty() && l[0] == '\x01')
                pasted = marker(l, 'N');
            else if (!pasted)
                own += l + "\n";
        }
        const std::vector<std::string> macros = windows_macro_names(own);
        if (macros.empty())
            return src;

        std::string aside, back;
        for (const std::string& m : macros)
            aside += "#pragma push_macro(\"" + m + "\")\n#undef " + m + "\n";
        for (size_t i = macros.size(); i-- > 0;)
            back += "#pragma pop_macro(\"" + macros[i] + "\")\n";

        std::string out;
        out.reserve(src.size() + 256);
        bool on = false;   // the macros are aside
        bool begun = false;
        pasted = false;
        for (size_t i = 0; i < lines.size(); ++i)
        {
            const std::string& l    = lines[i];
            const bool         last = i + 1 == lines.size();
            if (!l.empty() && l[0] == '\x01')
            {
                const bool to_pasted = marker(l, 'N');
                if (to_pasted && on)
                {
                    out += back;
                    on = false;
                }
                out += l;
                if (!last)
                    out += '\n';
                pasted = to_pasted;
                if (!pasted && begun && !on)
                {
                    out += aside;
                    on = true;
                }
                continue;
            }
            if (!begun && !pasted && l.compare(0, 10, "namespace ") == 0)
            {
                out += "// Names below that <windows.h> defines as macros, put aside for what follows.\n";
                out += aside;
                begun = on = true;
            }
            out += l;
            if (!last)
                out += '\n';
        }
        if (on)
        {
            if (!out.empty() && out.back() != '\n')
                out += '\n';
            out += back;
        }
        return out;
    }

    // The identifiers in generated C++ (outside comments, strings and
    // character literals) that dil::cxx::is_windows_macro() names, sorted.
    static std::vector<std::string> windows_macro_names(const std::string& s)
    {
        std::set<std::string> found;
        size_t i = 0;
        const size_t n = s.size();
        while (i < n)
        {
            const char ch = s[i];
            if (ch == '/' && i + 1 < n && s[i + 1] == '/')
            {
                while (i < n && s[i] != '\n')
                    ++i;
            }
            else if (ch == '/' && i + 1 < n && s[i + 1] == '*')
            {
                const size_t e = s.find("*/", i + 2);
                i = e == std::string::npos ? n : e + 2;
            }
            else if (ch == '"' || ch == '\'')
            {
                ++i;
                while (i < n && s[i] != ch)
                    i += s[i] == '\\' ? 2 : 1;
                ++i;
            }
            else if (std::isalpha((unsigned char)ch) || ch == '_')
            {
                const size_t b = i;
                while (i < n && (std::isalnum((unsigned char)s[i]) || s[i] == '_'))
                    ++i;
                const std::string w = s.substr(b, i - b);
                if (dil::cxx::is_windows_macro(w))
                    found.insert(w);
            }
            else if (std::isdigit((unsigned char)ch))
            {
                while (i < n && (std::isalnum((unsigned char)s[i]) || s[i] == '_' || s[i] == '.'))
                    ++i;
            }
            else
                ++i;
        }
        return std::vector<std::string>(found.begin(), found.end());
    }

    // What a native element's property starts at: its literal, or its type's
    // zero. Sema has checked the literal.
    static std::string native_default(const PropDecl& p)
    {
        if (p.type.kind == TypeKind::Native)
            return "nullptr";
        if (!p.init)
            return p.type == Type::String ? std::string() : std::string(p.type == Type::Color
                                                                        ? "dil::Color()"
                                                                        : p.type == Type::Bool
                                                                              ? "false"
                                                                              : "0");
        const Expr* v   = p.init.get();
        const bool  neg = v->kind == ExprKind::Unary && v->a.size() == 1;
        if (neg)
            v = v->a[0].get();
        if (p.type == Type::Bool)
            return v->bval ? "true" : "false";
        if (p.type == Type::String)
            return cxx_string(v->text);
        if (p.type == Type::Color)
        {
            unsigned c = 0;
            if (!parse_color(v->text, c, v->css_color))
                parse_color_name(v->text, c);
            char buf[32];
            snprintf(buf, sizeof buf, "dil::Color(0x%08Xu)", c);
            return buf;
        }
        char buf[64];
        if (p.type == Type::Int)
            snprintf(buf, sizeof buf, "%s%lld", neg ? "-" : "", (long long)v->num);
        else
            snprintf(buf, sizeof buf, "%s%.9gf", neg ? "-" : "", v->num);
        std::string r = buf;
        // "1f" is not C++; "1.f" is.
        if (p.type == Type::Real && r.find_first_of(".e") == std::string::npos)
            r.insert(r.size() - 1, ".");
        return r;
    }

    // The base class of each `native element` this file declares: its
    // properties' storage, getters and setters, a listener per signal, and its
    // functions as pure virtuals. The app's class derives from it and draws.
    void native_bases(std::ostringstream& o) const
    {
        for (const NativeElementDecl& d : f_.native_elements)
        {
            if (d.imported)
                continue;
            const NativeKind* nk = native_kind(d.name);
            if (!nk)
                continue;
            if (d.object)
            {
                native_object_class(o, d, *nk);
                continue;
            }
            const std::string& B = nk->base_cls;
            o << "\n// `native element " << d.name << "`: the class \"" << d.cls << "\" in \""
              << d.header << "\"\n"
                 "// derives from this and overrides paint(dil::Painter&). A setter repaints\n"
                 "// when the value changes. emit_<signal>() runs the DIL handlers at once\n"
                 "// inside a frame, else at the start of the next; frame thread only\n"
                 "// (dil::post from any other).\n"
                 "class " << B << " : public dil::PaintedItem\n{\npublic:\n";

            for (const PropDecl& p : d.props)
            {
                const std::string T = cxx_type(p.type);
                o << "    " << cxx_param(p.type) << " " << p.name << "() const { return " << p.name
                  << "_; }\n"
                     "    void set_" << p.name << "(" << cxx_param(p.type) << " v)\n    {\n"
                     "        if (" << p.name << "_ == v)\n            return;\n"
                     "        " << p.name << "_ = v;\n"
                     "        propertyChanged(\"" << p.name << "\");\n"
                     "        update();\n    }\n";
            }

            for (const CallbackDecl& sg : d.signals)
            {
                std::string types, params, args, caps;
                for (size_t i = 0; i < sg.params.size(); ++i)
                {
                    const std::string a = "a" + std::to_string(i);
                    types  += ", " + cxx_param(sg.params[i].type);
                    params += (i ? ", " : "") + cxx_param(sg.params[i].type) + " " + a;
                    args   += ", " + a;
                    caps   += ", " + a;
                }
                o << "\n    void (*on_" << sg.name << ")(void*" << types << ") = nullptr;\n"
                     "    void*  " << sg.name << "_ctx = nullptr;\n"
                     "    void emit_" << sg.name << "(" << params << ")\n    {\n"
                     "        dil_signal_([this" << caps << "] {\n"
                     "            if (on_" << sg.name << ")\n"
                     "                on_" << sg.name << "(" << sg.name << "_ctx" << args << ");\n"
                     "        });\n    }\n";
            }

            if (!d.funcs.empty())
                o << "\n";
            for (const FuncDecl& fn : d.funcs)
            {
                o << "    virtual " << cxx_type(fn.ret) << " " << fn.name << "(";
                for (size_t i = 0; i < fn.params.size(); ++i)
                    o << (i ? ", " : "") << cxx_param(fn.params[i].type) << " " << fn.params[i].name;
                o << ") = 0;\n";
            }

            o << "\nprotected:\n"
                 "    // After a property changed, before the repaint it asks for.\n"
                 "    virtual void propertyChanged(const char* name) { (void)name; }\n";
            if (!d.props.empty())
                o << "\n";
            for (const PropDecl& p : d.props)
            {
                const std::string init = native_default(p);
                o << "    " << cxx_type(p.type) << " " << p.name << "_"
                  << (init.empty() ? std::string() : " = " + init) << ";\n";
            }
            o << "};\n";
        }
    }

    // A `native object`'s element: the object it holds, and the DIL face of
    // it -- each function forwarded, each property read through its getter and
    // written through its setter, each signal connected to the handlers.
    void native_object_class(std::ostringstream& o, const NativeElementDecl& d, const NativeKind& nk) const
    {
        const std::string& B = nk.base_cls;
        o << "\n// `native object " << d.name << "`: a \"" << d.cls << "\" (\"" << d.header << "\"),\n"
             "// owned by the component that writes `" << d.name << " { }`. Its signals are\n"
             "// members with connect(std::function<...>) and fire on the frame thread.\n"
             "class " << B << " : public dil::NativeObject\n{\npublic:\n"
             "    " << B << "()\n        : obj_(new " << d.cls << "())\n    {\n";
        // Its own members, then those of the native objects it derives from.
        std::vector<const NativeElementDecl*> chain = nk.chain;
        if (chain.empty())
            chain.push_back(&d);
        std::set<std::string> seen;
        auto fresh = [&](const std::string& n) { return seen.insert(n).second; };

        for (const NativeElementDecl* cd : chain)
        for (const CallbackDecl& sg : cd->signals)
        {
            if (!fresh("s:" + sg.name))
                continue;
            std::string params, caps, args;
            for (size_t i = 0; i < sg.params.size(); ++i)
            {
                const std::string a = "a" + std::to_string(i);
                params += (i ? ", " : "") + cxx_type(sg.params[i].type) + " " + a;
                caps   += ", " + a;
                args   += ", " + a;
            }
            o << "        obj_->" << sg.name << ".connect([this](" << params << ") {\n"
                 "            dil_signal_([this" << caps << "] {\n"
                 "                if (on_" << sg.name << ")\n"
                 "                    on_" << sg.name << "(" << sg.name << "_ctx" << args << ");\n"
                 "            });\n        });\n";
        }
        o << "    }\n"
             "    " << B << "(const " << B << "&) = delete;\n"
             "    " << B << "& operator=(const " << B << "&) = delete;\n\n"
             "    // The object, as the native type " << d.name << " carries it.\n"
             "    " << d.cls << "* object() const { return obj_.get(); }\n";

        for (const NativeElementDecl* cd : chain)
        for (size_t i = 0; i < cd->props.size() && i < cd->access.size(); ++i)
        {
            const PropDecl&                  p = cd->props[i];
            const NativeElementDecl::Access& a = cd->access[i];
            if (!fresh("p:" + p.name))
                continue;
            o << "    " << cxx_type(p.type) << " " << p.name << "() const { return (" << cxx_type(p.type)
              << ")obj_->" << a.getter << "(); }\n";
            if (!a.setter.empty())
                o << "    void set_" << p.name << "(" << cxx_param(p.type) << " v) { obj_->" << a.setter
                  << "(v); }\n";
        }

        for (const NativeElementDecl* cd : chain)
        for (const FuncDecl& fn : cd->funcs)
        {
            if (!fresh("f:" + fn.name))
                continue;
            o << "    " << cxx_type(fn.ret) << " " << fn.name << "(";
            std::string args;
            for (size_t i = 0; i < fn.params.size(); ++i)
            {
                o << (i ? ", " : "") << cxx_param(fn.params[i].type) << " " << fn.params[i].name;
                args += (i ? ", " : "") + fn.params[i].name;
            }
            // Returned as the declared type: an enum class the C++ answers
            // with is the int the .dil declared.
            if (fn.ret == Type::Void)
                o << ")" << (fn.has_reads ? " const" : "") << " { obj_->" << fn.name << "(" << args
                  << "); }\n";
            else
                o << ")" << (fn.has_reads ? " const" : "") << " { return " << cxx_type(fn.ret) << "(obj_->"
                  << fn.name << "(" << args << ")); }\n";
        }

        seen.clear();
        for (const NativeElementDecl* cd : chain)
        for (const CallbackDecl& sg : cd->signals)
        {
            if (!fresh("s:" + sg.name))
                continue;
            std::string types;
            for (size_t i = 0; i < sg.params.size(); ++i)
                types += ", " + cxx_param(sg.params[i].type);
            o << "\n    void (*on_" << sg.name << ")(void*" << types << ") = nullptr;\n"
                 "    void*  " << sg.name << "_ctx = nullptr;\n";
        }

        o << "\nprivate:\n    std::unique_ptr<" << d.cls << "> obj_;\n};\n";
    }

    // The enums and structs the .dil declares, at namespace level, before any
    // component that uses them.
    void types(std::ostringstream& o) const
    {
        for (const EnumDecl* ep : own_enums_)
        {
            const EnumDecl& e = *ep;
            // One dilc put there rather than the .dil: two files in one
            // namespace may each hold a Request, and each generated header
            // would then define it. Written once, behind its own guard.
            if (e.builtin)
                o << "\n#ifndef DIL_ENUM_" << e.name << "\n#define DIL_ENUM_" << e.name << "\n";
            o << "\nenum class " << e.name << " : int\n{\n";
            for (const EnumItem& it : e.items)
                o << "    " << it.name << " = " << it.value << ",\n";
            o << "};\n\n"
                 "// What interpolation prints for a value: its name in the .dil.\n"
                 "inline const char* dil_enum_name(" << e.name << " v)\n{\n    switch (v)\n    {\n";
            // A set of states' `base` is the state "": that is what it reads
            // as (it read "base", so `text: root.state` showed the word, and a
            // string kept from it never compared equal to "").
            const auto base_state = [&](const EnumItem& it) { return e.states && it.name == "base"; };
            for (const EnumItem& it : e.items)
                o << "    case " << e.name << "::" << it.name << ": return "
                  << cxx_string(base_state(it) ? std::string() : it.name) << ";\n";
            o << "    }\n    return \"\";\n}\n";
            // ...and back: what a route's link and a persisted line read.
            o << "inline bool dil_enum_from_name(const std::string& n, " << e.name << "& v)\n{\n";
            for (const EnumItem& it : e.items)
            {
                if (base_state(it))
                    o << "    if (n.empty()) { v = " << e.name << "::" << it.name << "; return true; }\n";
                o << "    if (n == " << cxx_string(it.name) << ") { v = " << e.name << "::" << it.name
                  << "; return true; }\n";
            }
            o << "    return false;\n}\n";
            if (e.builtin)
                o << "#endif\n";
        }

        if (own_structs_.empty())
            return;

        // All declared first, so a list can hold a struct defined further down.
        // A native one is the app's own type, already declared by its header.
        o << "\n";
        for (const StructDecl* s : own_structs_)
            if (!s->native)
                o << "struct " << s->name << ";\n";

        // Defined so that a struct held by value comes before what holds it.
        std::vector<const StructDecl*> order;
        for (const StructDecl* s : own_structs_)
            order_struct(*s, order);

        for (const StructDecl* s : order)
        {
            if (s->native)
            {
                // dilc cannot add a static member to the app's own type, so a
                // native struct's changed() flags (see field_flag()) live in a
                // free namespace beside it instead. Only the fields this file
                // declared get one, same as a DIL-defined struct.
                if (s->fields.empty())
                    continue;
                o << "\nnamespace dil_flags_" << sanitize_cxx_name(s->cxx) << "\n{\n";
                for (size_t i = 0; i < s->fields.size(); ++i)
                    o << "    constexpr uint64_t F_" << s->fields[i].cxx << " = "
                      << (i < 63 ? "1ull << " + std::to_string(i) : std::string("~0ull << 63")) << ";\n";
                o << "}\n";
                continue;
            }
            o << "\nstruct " << s->name << "\n{\n";
            for (const FieldDecl& fd : s->fields)
                o << "    " << cxx_type(fd.type) << " " << fd.cxx << default_init(fd.type) << ";\n";
            // Every field by its .dil name, for a route's link;
            // a template, so a program that never asks pays nothing.
            o << "\n    template <class V>\n    friend void dil_visit_fields(" << s->name << "& s, V&& v)\n    {\n";
            for (const FieldDecl& fd : s->fields)
                o << "        v(" << cxx_string(fd.name) << ", s." << fd.cxx << ");\n";
            if (s->fields.empty())
                o << "        (void)s;\n        (void)v;\n";
            o << "    }\n";
            // One flag per field, for a model's changed(): which fields a
            // change touched. Past 63 fields they share the last one.
            if (!s->fields.empty())
                o << "\n    // Fields, as a model's changed() names them.\n";
            for (size_t i = 0; i < s->fields.size(); ++i)
                o << "    static constexpr uint64_t F_" << s->fields[i].cxx << " = "
                  << (i < 63 ? "1ull << " + std::to_string(i) : std::string("~0ull << 63")) << ";\n";
            o << "};\n";
        }

        // Equality out of line, declared before any is defined, so that comparing
        // a list of a struct defined further down finds its operator. dilc's
        // own memberwise equality covers only the fields this file declared,
        // which is what a binding's dirty check needs.
        o << "\n";
        for (const StructDecl* s : order)
            if (!s->native)
                o << "inline bool operator==(const " << s->cxx << "& l, const " << s->cxx << "& r);\n";
        for (const StructDecl* s : order)
        {
            if (s->native)
                continue;
            o << "\ninline bool operator==(const " << s->cxx << "& l, const " << s->cxx << "& r)\n{\n";
            equality_body(o, *s);
            o << "}\n"
                 "inline bool operator!=(const " << s->cxx << "& l, const " << s->cxx
              << "& r) { return !(l == r); }\n";
        }

        // A native struct's equality has to be findable by ADL from inside
        // std::vector's own comparison (list<T> is a std::vector<T>), which
        // looks it up only in the app's type's own namespace, not this file's
        // -- so, unlike above, it is written there, briefly closing and
        // reopening this file's namespace around it.
        for (const StructDecl* s : order)
        {
            if (!s->native || s->fields.empty())
                continue;
            std::string ns, bare;
            split_cxx_ns(s->cxx, ns, bare);
            o << "\n} // namespace " << opt_.ns << "\n";
            if (!ns.empty())
                o << "namespace " << ns << " {\n";
            o << "inline bool operator==(const " << bare << "& l, const " << bare << "& r)\n{\n";
            equality_body(o, *s);
            o << "}\n"
                 "inline bool operator!=(const " << bare << "& l, const " << bare
              << "& r) { return !(l == r); }\n";
            if (!ns.empty())
                o << "} // namespace " << ns << "\n";
            o << "namespace " << opt_.ns << " {\n";
        }
    }

    static void equality_body(std::ostringstream& o, const StructDecl& s)
    {
        if (s.fields.empty())
        {
            o << "    (void)l;\n    (void)r;\n    return true;\n";
            return;
        }
        o << "    return ";
        for (size_t i = 0; i < s.fields.size(); ++i)
            o << (i ? " &&\n           " : "") << "l." << s.fields[i].cxx << " == r."
              << s.fields[i].cxx;
        o << ";\n";
    }

    void order_struct(const StructDecl& s, std::vector<const StructDecl*>& order) const
    {
        if (std::find(order.begin(), order.end(), &s) != order.end())
            return;
        // Not into one another file declared: its header defines it, and is
        // included before this one's (dilc review 2026-10-29 #7).
        for (const FieldDecl& fd : s.fields)
            if (fd.type.kind == TypeKind::Struct && fd.type.st && !fd.type.st->builtin &&
                !fd.type.st->imported && fd.type.st != &s)
                order_struct(*fd.type.st, order);
        order.push_back(&s);
    }

    // One static instance per global, with a version counter per property. A
    // component that reads one compares the version once a frame, in sync(), and
    // dirties exactly the bindings that read that property -- so a global costs
    // one comparison per property actually read, and nothing else.
    //
    // A derived property is recomputed when it is read -- its value or its
    // version -- after the version of one of its inputs moved. Its version is
    // bumped only when the value really changed, so a component reading it is
    // dirtied exactly as for a plain one. Nothing depends on the order the
    // statics are initialised in.
    // Whether a child is added to its parent at all: one in the overlay is
    // drawn by a dil::Popup instead, wherever on the screen that puts it.
    static bool placed_by_parent(const Element& ch)
    {
        return !ch.overlay;
    }

    // A child of a container holding a repeated block that its rebuild does
    // not re-add: an overlay (it only remembers where it was written) and an
    // instance's slot child (`header:`), both installed once in the constructor.
    static bool installed_once(const Element& holder, const Element& ch)
    {
        return !placed_by_parent(ch) || (holder.instance_of && !ch.slot_name.empty());
    }

    // A value reached by a step (`[0]`, `.items`) from one nothing holds --
    // `f()[0]`: dil::at() hands back a reference into the call's result,
    // which dies at the end of the statement that binds it (dilc review
    // 2026-10-19 E1-4). Such a receiver is held by value; anything else by
    // reference, as a prvalue's lifetime is extended by the binding.
    static bool temp_rooted(const Expr& e)
    {
        const Expr* cur   = &e;
        bool        steps = false;
        while ((cur->kind == ExprKind::Member && cur->ref == Ref::Field) || cur->kind == ExprKind::Index)
        {
            cur   = cur->a[0].get();
            steps = true;
        }
        return steps && (cur->kind == ExprKind::Call || cur->kind == ExprKind::Ternary ||
                         cur->kind == ExprKind::ListLit || cur->kind == ExprKind::StructLit ||
                         cur->kind == ExprKind::Binary);
    }

    static std::string bind_of(const Expr* e)
    {
        return e && temp_rooted(*e) ? "const auto " : "const auto& ";
    }

    // How a child is put into its parent: an instance's go to its default
    // property's container or into a slot.
    static std::string child_add(const Element& parent, const Element& ch)
    {
        if (!parent.instance_of)
            return ".add(&";
        if (!ch.slot_name.empty())
        {
            std::string n = ch.slot_name;
            for (char& c : n)
                if (c == '.')
                    c = '_';
            return ".dil_slot_" + n + "_(&";
        }
        return ".dil_add_content_(&";
    }

    // `global X controller`: XController, the interface its body-less
    // functions go to -- one pure virtual each, named and typed as the .dil
    // declares it, const for one a binding may call.
    // As fn_<name> takes them (fn_params): a by-reference one (a MouseEvent,
    // Param::by_ref) as T&, so a controller can write it as a native body can.
    static std::string controller_params(const FuncDecl& fn)
    {
        std::string s;
        for (size_t i = 0; i < fn.params.size(); ++i)
        {
            const Param& pm = fn.params[i];
            s += std::string(i ? ", " : "") + (pm.by_ref ? cxx_type(pm.type) + "&" : cxx_param(pm.type)) + " " +
                 pm.name;
        }
        return s;
    }

    static bool controller_const(const FuncDecl& fn) { return fn.has_reads || fn.key_reads; }

    void controller_interface(std::ostringstream& o, const GlobalDecl& g) const
    {
        o << "\n// What `global " << g.name << " controller` hands its body-less functions to\n"
             "// (" << opt_.source_name << "): the app's class derives from it and registers an\n"
             "// instance, " << g.name << "::set_controller(&c). Const: a binding may call it.\n"
             "class " << g.name << "Controller\n{\npublic:\n"
             "    virtual ~" << g.name << "Controller() = default;\n";
        for (const FuncDecl& fn : g.funcs)
        {
            if (!fn.dispatched)
                continue;
            o << "    virtual " << cxx_type(fn.ret) << " " << fn.name << "(" << controller_params(fn) << ")"
              << (controller_const(fn) ? " const" : "") << " = 0;\n";
        }
        o << "};\n";
    }

    void global_decls(std::ostringstream& o) const
    {
        for (const GlobalDecl* gp : own_globals_)
        {
            const GlobalDecl& g = *gp;
            if (g.controller)
                controller_interface(o, g);
            o << "\n// global " << g.name << ", from " << opt_.source_name << ".\n"
                 "class " << g.name << "\n{\npublic:\n";
            if (g.controller)
                o << "    // Where its body-less functions go (" << g.name << "Controller, above);\n"
                     "    // null: none registered, and a call does nothing.\n"
                     "    static void set_controller(" << g.name << "Controller* c) { controller_ = c; }\n"
                     "    static " << g.name << "Controller* controller() { return controller_; }\n";
            for (const PropDecl& p : g.props)
            {
                const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                              : cxx_type(p.type);
                if (p.derived)
                {
                    o << "    // computed from other global properties: no setter.\n"
                         "    static " << ret << " " << p.name << "();\n"
                         "    static uint32_t " << p.name << "_version();\n";
                    continue;
                }
                o << "    static " << ret << " " << p.name << "() { return " << p.name << "_; }\n"
                     "    static void set_" << p.name << "(" << cxx_param(p.type) << " v);\n"
                     "    // Bumped on every real change; a component compares it once a frame.\n"
                     "    static uint32_t " << p.name << "_version() { return " << p.name << "_ver_; }\n";
            }
            // `global X reflect`: every property by name and type, with a get and
            // (unless derived) a set through the setters above, in every build
            // (dil_reflect.h GlobalInfo; struct fields by name, field_of()).
            if (g.reflect)
                o << "    // Its properties by name: get/set as dil::Values (dil_reflect.h).\n"
                     "    static const dil::GlobalInfo& reflection();\n";
            // What the app's C++ holds: its `read` properties and `native`
            // signals. refresh() takes the properties again, and what changed
            // moves what reads it; attach(), once at start, connects the
            // signals and refreshes.
            if (native_reads(g))
                o << "    // Reads every `read` property from the app's C++ again.\n"
                     "    static void refresh();\n";
            if (native_reads(g) || native_signals(g))
                o << "    // Once, at start: connects the `native` signals, and refresh().\n"
                     "    static void attach();\n";
            for (const FuncDecl& fn : g.funcs)
            {
                o << "    static " << cxx_type(fn.ret) << " fn_" << fn.name << "("
                  << fn_params(fn, false) << ");\n";
                // F4: the per-key revision `notify`'s signal bumps (below),
                // and the getter a caller's Slot polls once a frame.
                if (fn.key_reads && fn.key_param >= 0)
                {
                    const std::string kt = cxx_type(fn.params[(size_t)fn.key_param].type);
                    o << "    static uint64_t dil_key_rev_" << fn.name << "(const " << kt
                      << "& k)\n    {\n"
                         "        auto& dil_m_ = dil_krev_" << fn.name << "_();\n"
                         "        auto dil_it_ = dil_m_.find(k);\n"
                         "        return dil_it_ == dil_m_.end() ? 0 : dil_it_->second;\n    }\n";
                    // ...and one for a call whose key only its own copy or
                    // scope can say (a delegate's modelData, a local): it
                    // moves on every firing, whatever the key.
                    o << "    static uint64_t dil_key_rev_any_" << fn.name << "() { return dil_kctr_"
                      << fn.name << "_(); }\n";
                }
            }
            // Its signals: calling one emits it to every listener, in the order
            // they connected; a Connections { target: <global> } is one.
            for (const CallbackDecl& k : g.signals)
            {
                std::string types;
                for (size_t i = 0; i < k.params.size(); ++i)
                    types += (i ? ", " : "") + cxx_type(k.params[i].type);
                o << "\n    // signal " << k.name << "\n"
                     "    static void " << k.name << "(" << signal_params(k) << ");\n"
                     "    // C++ listening, as signals (dil_signal.h): heard with the .dil's.\n"
                     "    static dil::SignalRef<" << types << "> " << k.name << "_signal() { return dil::SignalRef<"
                  << types << ">(" << k.name << "_sig_); }\n"
                     "    static dil::GlobalSignal& dil_" << k.name << "_sig_() { return "
                  << k.name << "_sig_; }\n";
            }
            o << "\nprivate:\n";
            if (g.controller)
                o << "    static " << g.name << "Controller* controller_;\n";
            for (const CallbackDecl& k : g.signals)
                o << "    static dil::GlobalSignal " << k.name << "_sig_;\n";
            for (const PropDecl& p : g.props)
                if (!p.native_set.empty())
                    o << "    static void dil_put_" << p.name << "_(" << cxx_param(p.type) << " v);\n";
            // F4: one per-key revision map per reads(key ...) function,
            // function-local statics so no static-init-order question arises
            // (the same reason a property's own storage is a plain member,
            // not one -- these are the exception, since std::unordered_map
            // is not literal-initialisable at file scope).
            for (const FuncDecl& fn : g.funcs)
            {
                if (!fn.key_reads || fn.key_param < 0)
                    continue;
                const std::string kt = cxx_type(fn.params[(size_t)fn.key_param].type);
                o << "    static std::unordered_map<" << kt << ", uint64_t>& dil_krev_"
                  << fn.name << "_()\n    {\n"
                     "        static std::unordered_map<" << kt << ", uint64_t> dil_m_;\n"
                     "        return dil_m_;\n    }\n"
                     "    static uint64_t& dil_kctr_" << fn.name << "_()\n    {\n"
                     "        static uint64_t dil_c_ = 0;\n        return dil_c_;\n    }\n";
            }
            for (size_t i = 0; i < g.props.size(); ++i)
            {
                const PropDecl& p = g.props[i];
                o << "    static " << cxx_type(p.type) << " " << p.name << "_;\n"
                     "    static uint32_t " << p.name << "_ver_;\n";
                if (p.derived)
                    o << "    static uint32_t " << p.name << "_seen_["
                      << g.inputs[i].size() + g.platform_inputs[i].size() << "];\n"
                         "    static bool     " << p.name << "_ready_;\n"
                         "    static uint32_t " << p.name << "_epoch_;   // dil::globals_epoch() when last looked at\n"
                         "    static void     refresh_" << p.name << "_();\n";
            }
            o << "};\n";
        }
    }

    // A global's properties the app's C++ holds (`read`), and its signals
    // that are the app's own (`native`).
    static bool native_reads(const GlobalDecl& g)
    {
        for (const PropDecl& p : g.props)
            if (!p.native_get.empty())
                return true;
        return false;
    }
    static bool native_signals(const GlobalDecl& g)
    {
        for (const CallbackDecl& k : g.signals)
            if (!k.native_sig.empty())
                return true;
        return false;
    }
    // What the app's C++ is read through (a getter's call, or the
    // expression written): a number or a bool is cast to the property's
    // type, so a size_t, an int64_t or an enum behind an `int` says so here
    // and not as a conversion warning in generated code.
    std::string native_read(const PropDecl& p) const
    {
        const std::string& call = p.native_get;
        if (p.type.kind == TypeKind::Int || p.type.kind == TypeKind::Real || p.type.kind == TypeKind::Bool)
            return "static_cast<" + cxx_type(p.type) + ">(" + call + ")";
        return call;
    }

    void global_defs(std::ostringstream& o) const
    {
        for (const GlobalDecl* gp : own_globals_)
        {
            const GlobalDecl& g = *gp;
            o << "\n";
            for (const PropDecl& p : g.props)
            {
                o << cxx_type(p.type) << " " << g.name << "::" << p.name << "_";
                if (p.derived)
                    o << default_init(p.type);
                else if (p.init)
                {
                    // A struct or list literal (or an interpolation) is built in a
                    // lambda that captures by reference, which a lambda at
                    // namespace scope may not -- wherever it sits in the value.
                    // Inside a capture-less lambda every one of them is local.
                    const std::string init = ex(*p.init, Ek{});
                    if (init.find("[&]") != std::string::npos)
                        o << " = []() -> " << cxx_type(p.type) << " { return " << init << "; }()";
                    else
                        o << " = " << init;
                }
                else
                    o << default_init(p.type);
                o << ";\n"
                     "uint32_t " << g.name << "::" << p.name << "_ver_ = 0;\n";
            }
            for (size_t i = 0; i < g.props.size(); ++i)
            {
                const PropDecl& p = g.props[i];
                if (p.derived)
                {
                    const auto&       ins  = g.inputs[i];
                    const auto&       pins = g.platform_inputs[i];   // platform facts
                    const size_t      all  = ins.size() + pins.size();
                    const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&"
                                                                  : cxx_type(p.type);
                    o << "uint32_t " << g.name << "::" << p.name << "_seen_[" << all << "] = {};\n"
                         "bool     " << g.name << "::" << p.name << "_ready_ = false;\n"
                         "uint32_t " << g.name << "::" << p.name << "_epoch_ = 0;\n"
                         "\nvoid " << g.name << "::refresh_" << p.name << "_()\n{\n"
                         "    // Nothing a global can say moved since it was worked out: as it was,\n"
                         "    // without asking each input down the chain.\n"
                         "    const uint32_t dil_ep_ = dil::globals_epoch();\n"
                         "    if (" << p.name << "_ready_ && " << p.name << "_epoch_ == dil_ep_)\n        return;\n"
                         "    " << p.name << "_epoch_ = dil_ep_;\n";
                    // Locals are dil_*: this is a static function of a class
                    // whose properties are its statics, `n_` for a property n.
                    for (size_t k = 0; k < ins.size(); ++k)
                        o << "    const uint32_t dil_v" << k << "_ = " << ins[k].first->name << "::"
                          << ins[k].first->props[(size_t)ins[k].second].name << "_version();\n";
                    for (size_t k = 0; k < pins.size(); ++k)
                        o << "    const uint32_t dil_v" << ins.size() + k << "_ = "
                          << platform_version_cxx(pins[k]) << ";   // "
                          << platform_label(pins[k]) << "\n";
                    o << "    if (" << p.name << "_ready_";
                    for (size_t k = 0; k < all; ++k)
                        o << " && " << p.name << "_seen_[" << k << "] == dil_v" << k << "_";
                    o << ")\n        return;\n";
                    for (size_t k = 0; k < all; ++k)
                        o << "    " << p.name << "_seen_[" << k << "] = dil_v" << k << "_;\n";
                    o << "    " << cxx_type(p.type) << " dil_n_ = " << ex(*p.init, Ek{}) << ";\n"
                         "    const bool dil_was_ = " << p.name << "_ready_;\n"
                         "    " << p.name << "_ready_ = true;\n"
                         "    if (dil_was_ && " << p.name << "_ == dil_n_)\n        return;\n"
                         "    " << p.name << "_ = dil_n_;\n"
                         "    if (dil_was_)\n        ++" << p.name << "_ver_;\n}\n"
                         "\n" << ret << " " << g.name << "::" << p.name << "()\n{\n"
                         "    refresh_" << p.name << "_();\n"
                         "    return " << p.name << "_;\n}\n"
                         "\nuint32_t " << g.name << "::" << p.name << "_version()\n{\n"
                         "    refresh_" << p.name << "_();\n"
                         "    return " << p.name << "_ver_;\n}\n";
                    continue;
                }
                // One the app's C++ holds and a .dil may assign (`read ...
                // write`): the setter gives the value to the app's, and keeps
                // what the app then answers -- it may have clamped it.
                const bool        given = !p.native_set.empty();
                const std::string put   = given ? "dil_put_" + p.name + "_" : "set_" + p.name;
                if (given)
                    o << "\nvoid " << g.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                         "    " << p.native_set << "(v);\n"
                         "    " << put << "(" << native_read(p) << ");\n}\n";
                o << "\nvoid " << g.name << "::" << put << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    if (" << p.name << "_ == v)\n        return;\n"
                     "    " << p.name << "_ = v;\n"
                     "    ++" << p.name << "_ver_;\n"
                     "    dil::bump_globals_epoch();   // what reads it looks again\n"
                     "    dil::want_next_frame();\n}\n";
            }
            if (native_reads(g))
            {
                o << "\nvoid " << g.name << "::refresh()\n{\n";
                for (const PropDecl& p : g.props)
                    if (!p.native_get.empty())
                        o << "    " << (p.native_set.empty() ? "set_" + p.name : "dil_put_" + p.name + "_") << "("
                          << native_read(p) << ");\n";
                o << "}\n";
            }
            if (native_reads(g) || native_signals(g))
            {
                o << "\nvoid " << g.name << "::attach()\n{\n"
                     "    static bool dil_done_ = false;\n"
                     "    if (dil_done_)\n        return;\n"
                     "    dil_done_ = true;\n";
                for (const CallbackDecl& k : g.signals)
                {
                    if (k.native_sig.empty())
                        continue;
                    std::string ps, as;
                    for (size_t i = 0; i < k.params.size(); ++i)
                    {
                        ps += (i ? ", " : "") + cxx_param(k.params[i].type) + " dil_a" + std::to_string(i) + "_";
                        as += (i ? ", " : "") + ("dil_a" + std::to_string(i) + "_");
                    }
                    o << "    " << k.native_sig << ".connect([](" << ps << ") { " << g.name << "::" << k.name
                      << "(" << as << "); });\n";
                }
                if (native_reads(g))
                    o << "    refresh();\n";
                o << "}\n";
            }
            if (g.controller)
                o << "\n" << g.name << "Controller* " << g.name << "::controller_ = nullptr;\n";
            for (const FuncDecl& fn : g.funcs)
            {
                o << "\n" << cxx_type(fn.ret) << " " << g.name << "::fn_" << fn.name << "("
                  << fn_params(fn, true) << ")\n{\n";
                if (fn.dispatched)
                {
                    // To the registered controller; with none, nothing done (and
                    // the type's default answered), said once.
                    std::string args;
                    for (size_t i = 0; i < fn.params.size(); ++i)
                        args += (i ? ", " : "") + fn.params[i].name;
                    const bool is_void = fn.ret == Type::Void;
                    o << "    if (controller_)\n"
                      << (is_void ? "    {\n        controller_->" + fn.name + "(" + args + ");\n        return;\n    }\n"
                                  : "        return controller_->" + fn.name + "(" + args + ");\n")
                      << "    static bool dil_said_ = false;\n"
                         "    if (!dil_said_)\n    {\n"
                         "        dil_said_ = true;\n"
                         "        dil::log_warning(\"dil\", \"" << g.name << "." << fn.name
                      << "(): no controller registered (" << g.name << "::set_controller)\");\n    }\n";
                    if (!is_void)
                        o << "    return " << default_expr(fn.ret) << ";\n";
                }
                else
                    native_body(o, fn.native, fn.native_line);   // sema guarantees is_native
                o << "}\n";
            }
            for (const CallbackDecl& k : g.signals)
            {
                // Each listener is `void (void* ctx, <the parameters>)`: a
                // component's handler trampoline. A listener that goes while
                // the signal is being delivered -- one handler destroying
                // another's component -- is skipped, not called.
                std::string types, args, fields, copied, again;
                for (size_t i = 0; i < k.params.size(); ++i)
                {
                    const std::string n = "dil_a" + std::to_string(i) + "_";
                    types  += ", " + cxx_param(k.params[i].type);
                    args   += ", " + n;
                    fields += " " + cxx_type(k.params[i].type) + " " + n + ";";
                    copied += std::string(i ? ", " : "") + n;
                    again  += std::string(i ? ", " : "") + "dil_p_->" + n;
                }
                o << "\ndil::GlobalSignal " << g.name << "::" << k.name << "_sig_;\n"
                     "\nvoid " << g.name << "::" << k.name << "(" << signal_params(k) << ")\n{\n"
                     "    // A handler runs inside a frame; emitted between frames -- from\n"
                     "    // C++ -- it is delivered at the start of the next one.\n"
                     "    if (!dil::in_frame())\n    {\n"
                     "        struct Args_ {" << fields << " };\n"
                     "        dil::defer_to_frame([](void* dil_v_) {\n"
                     "            std::unique_ptr<Args_> dil_p_(static_cast<Args_*>(dil_v_));\n"
                     "            (void)dil_p_;\n"
                     "            " << g.name << "::" << k.name << "(" << again << ");\n"
                     "        }, new Args_{" << copied << "});\n"
                     "        return;\n    }\n";
                // F4: every reads(key ...) function this signal notifies gets
                // its key's revision bumped before any listener hears about
                // it, so a Connections handler that itself calls the keyed
                // function back already sees the new revision.
                for (const FuncDecl& fn : g.funcs)
                    if (fn.key_reads && fn.notify_signal == &k)
                        o << "    dil_krev_" << fn.name << "_()[dil_a0_] = ++dil_kctr_" << fn.name
                          << "_();\n";
                {
                    std::vector<std::string> names;
                    for (size_t i = 0; i < k.params.size(); ++i)
                        names.push_back("dil_a" + std::to_string(i) + "_");
                    o << raw_emit("    ", k.name + "_sig_", k.params, names);
                }
                o << "    dil::want_next_frame();\n}\n";
            }
        }
    }

    // The preview edits globals the way it edits properties, so they need the
    // same kind of table. One per file, found by the registry.
    void global_reflection_decl(std::ostringstream& o) const
    {
        if (own_globals_.empty())
            return;
        o << "\n#ifdef DIL_PREVIEW\n"
             "// Every global this file declares, for the preview's panel.\n"
             "const dil::GlobalInfo* " << globals_fn() << "(int& count);\n"
             "#endif\n";
    }

    std::string globals_fn() const
    {
        // From the .dil's stem, which is unique within a UI: the whole of it
        // (`a.b` of a.b.dil), as the registry has it, and every character a
        // C++ name cannot hold made a '_' (dilc review 2026-11-04h: cut at the
        // first dot, with a '-' left in, the two disagreed and my-theme.dil's
        // was no identifier).
        std::string stem = opt_.header_name;
        bool        cut  = false;
        for (const char* suffix : { ".dil.h", ".nav.h" })
        {
            const size_t n = std::strlen(suffix);
            if (!cut && stem.size() > n && stem.compare(stem.size() - n, n, suffix) == 0)
            {
                stem.resize(stem.size() - n);
                cut = true;
            }
        }
        if (!cut)
        {
            const size_t dot = stem.find('.');
            if (dot != std::string::npos)
                stem = stem.substr(0, dot);
        }
        return globals_table_name(stem);
    }

    // A global written `global Cfg reflect { ... }` (GlobalDecl::reflect).
    bool any_reflect() const
    {
        for (const GlobalDecl* g : own_globals_)
            if (g->reflect)
                return true;
        return false;
    }

    // One global's get/set thunks and its property table, k<Name>, inside
    // dil_globals_r.
    void global_reflection_table(std::ostringstream& o, const GlobalDecl& g) const
    {
        for (const PropDecl& p : g.props)
        {
            o << "\ndil::Value get_" << g.name << "_" << p.name << "()\n{\n"
                 "    return dil_types_r::to_value(" << g.name << "::" << p.name << "());\n}\n";
            if (p.derived)
                continue;
            o << "void set_" << g.name << "_" << p.name << "(const dil::Value& v_)\n{\n"
                 "    " << cxx_type(p.type) << " x_ = " << g.name << "::" << p.name << "();\n"
                 "    dil_types_r::from_value(v_, x_);\n"
                 "    " << g.name << "::set_" << p.name << "(x_);\n}\n";
        }

        // A zero-length C array is not legal C++ (MSVC rejects it outright; a
        // global with functions but no properties -- Tr, for instance -- has
        // nothing to put here).
        if (g.props.empty())
            return;
        o << "\nconst dil::GlobalPropInfo k" << g.name << "[] = {\n";
        for (const PropDecl& p : g.props)
        {
            const std::string desc = desc_fn(p.type) == "nullptr"
                                   ? std::string("nullptr") : "&dil_types_r::desc_" + mangle(p.type);
            o << "    { " << cxx_string(p.name) << ", " << value_type(p.type) << ", " << desc
              << ", &get_" << g.name << "_" << p.name << ", "
              << (p.derived ? std::string("nullptr") : "&set_" + g.name + "_" + p.name) << " },\n";
        }
        o << "};\n";
    }

    void global_reflection_def(std::ostringstream& o) const
    {
        if (own_globals_.empty())
            return;

        // The reflected globals' tables are built in every build, and reached
        // through their reflection() (global_decls); the preview's table below
        // lists them too.
        if (any_reflect())
        {
            o << "\n// ---- `reflect` globals' property tables, in every build ----------------------\n"
                 "namespace {\nnamespace dil_globals_r {\n";
            for (const GlobalDecl* gp : own_globals_)
                if (gp->reflect)
                    global_reflection_table(o, *gp);
            o << "\n} // namespace dil_globals_r\n} // namespace\n";
            for (const GlobalDecl* gp : own_globals_)
            {
                if (!gp->reflect)
                    continue;
                const GlobalDecl& g = *gp;
                o << "\nconst dil::GlobalInfo& " << g.name << "::reflection()\n{\n"
                     "    static const dil::GlobalInfo info_ = { " << cxx_string(g.name) << ", "
                  << (g.props.empty() ? std::string("nullptr") : "dil_globals_r::k" + g.name) << ", "
                  << g.props.size() << " };\n"
                     "    return info_;\n}\n";
            }
        }

        o << "\n#ifdef DIL_PREVIEW\nnamespace {\nnamespace dil_globals_r {\n";

        for (const GlobalDecl* gp : own_globals_)
        {
            const GlobalDecl& g = *gp;
            if (g.reflect)
                continue;   // built above, in every build
            global_reflection_table(o, g);
        }

        o << "\nconst dil::GlobalInfo kGlobals[] = {\n";
        for (const GlobalDecl* g : own_globals_)
            o << "    { " << cxx_string(g->name) << ", "
              << (g->props.empty() ? std::string("nullptr") : "k" + g->name) << ", "
              << g->props.size() << " },\n";
        o << "};\n\n} // namespace dil_globals_r\n} // namespace\n"
             "\nconst dil::GlobalInfo* " << globals_fn() << "(int& count)\n{\n"
             "    count = " << own_globals_.size() << ";\n"
             "    return dil_globals_r::kGlobals;\n}\n#endif\n";
    }

    // The class a Request element sends through: the one its .req compiled
    // into, in the namespace that .req was compiled with.
    static std::string request_class(const Element& e)
    {
        return e.req && e.req->block ? e.req->ns + "::" + e.req->block->name : std::string();
    }

    // One part of a Request's Result, as the .dil writes it after `result.`.
    // A mapped member goes through DIL_REQ_GET, which reads a getter when the
    // class has one and the field otherwise -- the same rule the mapping used
    // to write it; everything else is a plain member of the generated Result.
    static std::string request_result_read(const Element& el, const std::string& name,
                                           const std::string& self)
    {
        const std::string r = self + el.var + "r_";
        if (!el.req || !el.req->block)
            return r;
        for (const ReqResultRead& x : req_result_reads(*el.req->block))
            if (x.name == name)
            {
                // The mapped class holds an int64_t where DIL has an int, so
                // the narrowing is written out here rather than left to warn
                // in code nobody wrote. A double is a real as it is.
                const char* cast = x.type == ReqType::Int    ? "(int)"
                                   : x.type == ReqType::Real ? "(double)"
                                   : x.type == ReqType::Bool ? "(bool)"
                                                             : "";
                const std::string read = x.member
                                             ? "DIL_REQ_GET(" + r + ".value, " + x.cxx + ")"
                                             : r + "." + x.cxx;
                return "(" + std::string(cast) + "(" + read + "))";
            }
        return r;
    }

    // Beside the node, the two members only a Request needs: the request
    // itself, which its field bindings write into, and the last answer, which
    // its handlers read. Typed, so nothing here knows what either holds.
    static std::string request_members(const Element& e, const char* indent)
    {
        if (!e.req || !e.req->block)
            return std::string();
        const std::string cls = request_class(e);
        return std::string(indent) + cls + " " + e.var + "q_;   // what it sends\n" +
               std::string(indent) + cls + "::Result " + e.var + "r_;   // ...and what came back\n";
    }

    // The class a Query element runs: the one its .qry compiled into.
    static std::string query_class(const Element& e)
    {
        return e.qry ? "::" + e.qry->cxx() : std::string();
    }

    // A DIL value as a Query's typed setter takes it: a
    // list<int>/list<real> widened to the .qry's int64_t/double, an enum read
    // from its value's name (an unknown name leaves the first value).
    static std::string qry_set_value(const Element& el, const QryProp& p, const std::string& v)
    {
        switch (p.type.kind)
        {
        case QType::IntList:
            return "[&]() { const auto& dil_l0_ = " + v +
                   "; return std::vector<int64_t>(dil_l0_.begin(), dil_l0_.end()); }()";
        case QType::RealList:
            return "[&]() { const auto& dil_l0_ = " + v +
                   "; return std::vector<double>(dil_l0_.begin(), dil_l0_.end()); }()";
        case QType::Enum:
        {
            const std::string ns = el.qry ? "::" + el.qry->ns : std::string("::qry");
            return "[&]() { " + ns + "::" + p.type.en + " dil_e_{}; " + ns + "::from_name(" + v +
                   ", dil_e_); return dil_e_; }()";
        }
        default:
            return v;
        }
    }

    // Whether a Query's block runs on the app's own connection, handed over
    // with qry::<db>::use(): what its run() starts the worker with.
    static bool query_handed(const Element& el)
    {
        return el.qry && el.qry->q && el.qry->q->db &&
               !(el.qry->q->db->connection.set && el.qry->q->db->connection.v == "per_thread");
    }

    // One part of a Query's Result, as the .dil writes it after `result.`.
    static std::string query_result_read(const Element& el, const std::string& name,
                                         const std::string& self)
    {
        const std::string r = self + el.var + "r_";
        if (!el.qry)
            return r;
        for (const QryResultRead& x : qry_result_reads(*el.qry->q))
            if (x.name == name)
                return qry_result_cxx(x, r);
        return r;
    }

    // Beside the node, the two members only a Query needs: the query itself,
    // which its property bindings write into, and the last answer, which its
    // handlers read -- kept only when there is something in it to read (a list
    // is read through its model, and is not copied).
    static std::string query_members(const Element& e, const char* indent)
    {
        if (!e.qry)
            return std::string();
        const std::string cls = query_class(e);
        std::string       out = std::string(indent) + cls + " " + e.var + "q_;   // what it runs\n";
        if (!qry_result_reads(*e.qry->q).empty())
            out += std::string(indent) + cls + "::Result " + e.var + "r_;   // ...and what came back\n";
        return out;
    }

    // An element's C++ type: a runtime class, or a component's own class when
    // the element is an instance of one.
    static std::string element_type(const Element& e)
    {
        if (e.instance_of)
            return e.instance_of->name;
        if (!e.runtime_override.empty())
            return e.runtime_override;
        return std::string(runtime_class(e.kind));
    }

    // The C++ name of one of a component's root_given bits.
    static std::string given_id(const std::string& prop)
    {
        std::string id = prop;
        for (char& ch : id)
            if (!isalnum((unsigned char)ch))
                ch = '_';
        return id;
    }

    // What an instance's constructor does when it writes `prop` on the root of
    // the component `e` is an instance of: takes the property over from the
    // component's own binding. Empty when the component binds no such thing.
    static std::string given_note(const Element& e, const std::string& prop)
    {
        if (!e.instance_of)
            return std::string();
        for (const std::string& n : e.instance_of->root_given)
            if (n == prop)
                return "    " + e.var + ".dil_given_[" + e.instance_of->name + "::kGivenW_" + given_id(prop) +
                       "] |= " + e.instance_of->name + "::kGiven_" + given_id(prop) + ";\n";
        return std::string();
    }

    // The `if` that keeps the component's own root binding off a property its
    // instance wrote.
    static std::string given_guard(const Info& info, const Element& e, const PropSpec& spec)
    {
        if (&e != info.comp->root.get())
            return std::string();
        for (const std::string& n : info.comp->root_given)
            if (n == spec.name)
                return "if (!(dil_given_[kGivenW_" + given_id(n) + "] & kGiven_" + given_id(n) + ")) ";
        return std::string();
    }

    // dil::wrote_px()'s owners for a length written on `e`: the element and
    // what it is written inside within the same block, nearest first. The
    // runtime takes the first that is an Item.
    template <class Scope>
    static std::string wrote_owners(const Element& e, const Scope& k)
    {
        std::string out;
        int n = 0;
        for (const Element* at = &e; at && n < 5; at = at->parent, ++n)
        {
            if (at->owning_repeat != e.owning_repeat || at->var.empty())
                break;
            out += ", " + element_item(*at, k.of(at));
        }
        return out;
    }

    // The dil::Item an element contributes to its parent's child list. An
    // instance contributes its root, which is the only part of it a parent sees.
    static std::string element_item(const Element& e, const std::string& self)
    {
        return e.instance_of ? self + e.var + ".root()" : self + e.var;
    }

    // What `child` is placed in: its parent's item, or -- written inside an
    // instance that has a default container -- that container, the
    // contentItem (is_content_child).
    static std::string parent_item(const Element& child, const std::string& self)
    {
        const Element& p = *child.parent;
        if (is_content_child(child))
            return self + p.var + ".dil_content_item_()";
        return element_item(p, self);
    }

    // One signal of one instance handled more than once in a scope -- an inline
    // handler beside a Connections, or two Connections -- where the single-slot
    // setter would keep only the last hookup (dilc review pass 2, 2026-10-18).
    // All of them run through one dispatcher instead, in document order.
    struct MultiHook
    {
        const Element*              on;     // the instance whose signal it is
        const CallbackDecl*         sig;
        std::vector<const Handler*> hs;    // document order
    };

    static std::vector<MultiHook> multi_hooks(const Info& info, const Element* scope)
    {
        std::vector<MultiHook> out;
        for (const Element* e : elements_in(info, scope))
        {
            if (e->owning_repeat != scope || e->kind == "DelegateModelGroup")
                continue;
            for (const Handler& h : e->handlers)
            {
                if (h.kind != HandlerKind::Signal || !h.signal_of || !h.rt_field.empty() ||
                    h.own_signal || h.signal_global)
                    continue;
                const Element* on = e->conn_target ? e->conn_target : e;
                if (!on->instance_of || on->owning_repeat != scope)
                    continue;
                // By name: the inline handler and a Connections resolved the
                // signal at different moments, against decls that need not be
                // the same object.
                bool seen = false;
                for (MultiHook& m : out)
                    if (m.on == on && m.sig->name == h.signal_of->name)
                    {
                        m.hs.push_back(&h);
                        seen = true;
                    }
                if (!seen)
                    out.push_back({ on, h.signal_of, { &h } });
            }
        }
        // A signal heard from copies of a block inside this scope too goes
        // through its fan instead, which calls these first.
        const std::vector<Fan>& fanned = fans(info, scope);
        for (size_t i = out.size(); i-- > 0;)
        {
            bool in_fan = false;
            for (const Fan& f : fanned)
                in_fan = in_fan || (f.on == out[i].on && f.sig->name == out[i].sig->name);
            if (out[i].hs.size() < 2 || in_fan)
                out.erase(out.begin() + (long)i);
        }
        return out;
    }

    // One signal of one instance heard from the copies of a block the instance
    // is not in -- a `Connections { target: bell }` inside a Repeater's
    // delegate, with `bell` outside it (dilc review 2026-10-19 E2-1). There are
    // as many listeners as copies, and the instance's setter holds one: the
    // scope that owns the instance installs its fan there, a small listener
    // list (dil::GlobalSignal) each copy links itself into as it is made and
    // out of as it goes or a view parks it. The owner's own handlers of that
    // signal run first, in document order, then the copies'.
    struct Fan
    {
        const Element*              on;     // the instance whose signal it is
        const CallbackDecl*         sig;
        std::vector<const Handler*> same;   // the owner scope's own handlers, document order
    };

    static bool fan_candidate(const Element& e, const Handler& h)
    {
        if (h.kind != HandlerKind::Signal || !h.signal_of || !h.rt_field.empty() || h.own_signal ||
            h.signal_global || e.kind == "DelegateModelGroup")
            return false;
        const Element* on = e.conn_target ? e.conn_target : &e;
        return on->instance_of != nullptr;
    }

    // A handler in a copy, of a signal of an instance outside that copy.
    static bool fan_listener(const Element& e, const Handler& h)
    {
        if (!fan_candidate(e, h))
            return false;
        const Element* on = e.conn_target ? e.conn_target : &e;
        return on->owning_repeat != e.owning_repeat && encloses(on->owning_repeat, e.owning_repeat);
    }

    // Worked out once per scope and kept for the run (emit() starts a new
    // epoch): every handler asks for its scope's fans, and working them out
    // walks every handler -- with a few thousand handlers on instances that
    // was most of a compile (review 2026-11-13d).
    static const std::vector<Fan>& fans(const Info& info, const Element* scope)
    {
        static thread_local std::map<std::pair<const Info*, const Element*>, std::vector<Fan>> kept;
        static thread_local unsigned                                                         kept_epoch = 0;
        if (kept_epoch != fan_epoch())
        {
            kept.clear();
            kept_epoch = fan_epoch();
        }
        const auto key   = std::make_pair(&info, scope);
        const auto found = kept.find(key);
        if (found != kept.end())
            return found->second;

        // Every handler that could be in a fan, by the scope of the instance
        // it hears: found once for the component, in its order.
        struct Heard
        {
            const Element* e;
            const Handler* h;
        };
        static thread_local std::unordered_map<const Info*, std::unordered_map<const Element*, std::vector<Heard>>> fan_heard;
        static thread_local unsigned heard_epoch = 0;
        if (heard_epoch != fan_epoch())
        {
            fan_heard.clear();
            heard_epoch = fan_epoch();
        }
        auto by_scope = fan_heard.find(&info);
        if (by_scope == fan_heard.end())
        {
            by_scope = fan_heard.emplace(&info, std::unordered_map<const Element*, std::vector<Heard>>()).first;
            for (const Element* e : info.elements)
                for (const Handler& h : e->handlers)
                    if (fan_candidate(*e, h))
                        by_scope->second[(e->conn_target ? e->conn_target : e)->owning_repeat].push_back({ e, &h });
        }
        static const std::vector<Heard> nothing;
        const auto                      mine = by_scope->second.find(scope);

        std::vector<Fan> out;
        std::vector<bool> deep;
        std::map<std::pair<const Element*, std::string>, size_t> index;   // (instance, signal) -> its place in out
        for (const Heard& hd : mine == by_scope->second.end() ? nothing : mine->second)
            {
                const Element* const e = hd.e;
                const Handler&       h = *hd.h;
                const Element* on = e->conn_target ? e->conn_target : e;
                if (on->owning_repeat != scope || !encloses(scope, e->owning_repeat))
                    continue;
                const auto   slot = index.emplace(std::make_pair(on, h.signal_of->name), out.size());
                const size_t at   = slot.first->second;
                if (slot.second)
                {
                    out.push_back({ on, h.signal_of, {} });
                    deep.push_back(false);
                }
                if (e->owning_repeat == scope)
                    out[at].same.push_back(&h);
                else
                    deep[at] = true;
            }
        std::vector<Fan> heard;
        for (size_t i = 0; i < out.size(); ++i)
            if (deep[i])
                heard.push_back(std::move(out[i]));
        return kept.emplace(key, std::move(heard)).first->second;
    }

    // Stepped by emit(): what fans() keeps is for one run's Infos.
    static unsigned& fan_epoch()
    {
        static thread_local unsigned epoch = 1;
        return epoch;
    }

    // What a component has, by the scope it is in (the block whose copies hold
    // it; null for the component's own): its elements, its blocks, its slots
    // and its animations, each in the order the component lists them. Written
    // out for a block, most questions are about that block's own -- and each
    // went through everything the component has, so a component of a thousand
    // blocks took a thousand times a thousand steps a dozen times over
    // (review 2026-11-13e). Made once per component and run, as fans() is.
    struct Scoped
    {
        std::unordered_map<const Element*, std::vector<const Element*>>  elems;     // by owning_repeat
        std::unordered_map<const Element*, std::vector<const Element*>>  repeats;   // info.repeats, by owning_repeat
        std::unordered_map<const Element*, std::vector<const Element*>>  blocks;    // blocks_in()
        std::unordered_map<const Element*, std::vector<const Element*>>  holders;   // holders_in()
        std::unordered_map<const Element*, std::vector<const Slot*>>     slots;     // by slot_block()
        std::unordered_map<const Element*, std::vector<const Slot*>>     owned;     // by their element's owning_repeat
        std::unordered_map<const Element*, std::vector<int>>             order;     // info.order, the slots a copy works out
        std::unordered_map<const Element*, std::vector<const AnimInfo*>> anims;     // by their element's owning_repeat
        std::unordered_map<const Element*, int>                          has_anim;  // rep_has_anim(), once worked out
    };

    static Scoped& scoped(const Info& info)
    {
        static thread_local std::unordered_map<const Info*, Scoped> kept;
        static thread_local unsigned                                kept_epoch = 0;
        if (kept_epoch != fan_epoch())
        {
            kept.clear();
            kept_epoch = fan_epoch();
        }
        const auto found = kept.find(&info);
        if (found != kept.end())
            return found->second;
        Scoped& sc = kept[&info];
        for (const Element* e : info.elements)
        {
            sc.elems[e->owning_repeat].push_back(e);
            if (has_repeat(*e))
                sc.holders[e->owning_repeat].push_back(e);
        }
        for (const Element* r : info.repeats)
        {
            sc.repeats[r->owning_repeat].push_back(r);
            if (!r->children.empty())
                sc.blocks[r->owning_repeat].push_back(r);
        }
        for (const Slot& sl : info.slots)
        {
            sc.slots[slot_block(sl)].push_back(&sl);
            if (sl.elem)
                sc.owned[sl.elem->owning_repeat].push_back(&sl);
        }
        for (int idx : info.order)
        {
            const Slot& sl = info.slots[(size_t)idx];
            if (sl.elem && !sl.is_index && !sl.is_row)
                sc.order[sl.elem->owning_repeat].push_back(idx);
        }
        for (const AnimInfo& a : info.anims)
            if (a.elem)
                sc.anims[a.elem->owning_repeat].push_back(&a);
        return sc;
    }

    template <class T>
    static const std::vector<T>& in_scope(const std::unordered_map<const Element*, std::vector<T>>& by,
                                          const Element* scope)
    {
        static const std::vector<T> none;
        const auto                  it = by.find(scope);
        return it == by.end() ? none : it->second;
    }

    // The elements written in `scope` itself (not in a block inside it).
    static const std::vector<const Element*>& elements_in(const Info& info, const Element* scope)
    {
        return in_scope(scoped(info).elems, scope);
    }

    // The blocks -- of info.repeats, with children or not -- whose owner is `scope`.
    static const std::vector<const Element*>& repeats_in(const Info& info, const Element* scope)
    {
        return in_scope(scoped(info).repeats, scope);
    }

    // Slots walked as `const Slot&`, from a list of pointers to them.
    struct SlotRange
    {
        const std::vector<const Slot*>* v;
        struct It
        {
            const Slot* const* at;
            const Slot& operator*() const { return **at; }
            It&         operator++()
            {
                ++at;
                return *this;
            }
            bool operator!=(const It& o) const { return at != o.at; }
        };
        It begin() const { return It{ v->data() }; }
        It end() const { return It{ v->data() + v->size() }; }
    };

    // The slots of the elements written in `scope` itself (s.elem->owning_repeat == scope).
    static SlotRange slots_owned(const Info& info, const Element* scope)
    {
        return SlotRange{ &in_scope(scoped(info).owned, scope) };
    }

    // info.order's slots that a copy of `rep` works out (slot_in_copy()), in that order.
    static const std::vector<int>& order_in_copy(const Info& info, const Element* rep)
    {
        return in_scope(scoped(info).order, rep);
    }

    // The slots a copy of `scope` works out (slot_block()); null: the component's own.
    static const std::vector<const Slot*>& slots_in(const Info& info, const Element* scope)
    {
        return in_scope(scoped(info).slots, scope);
    }

    // Which of its owner's fans a listener links into.
    static int fan_index(const Info& info, const Element& e, const Handler& h)
    {
        const Element*          on = e.conn_target ? e.conn_target : &e;
        const std::vector<Fan>& fs = fans(info, on->owning_repeat);
        for (size_t i = 0; i < fs.size(); ++i)
            if (fs[i].on == on && fs[i].sig->name == h.signal_of->name)
                return (int)i;
        return -1;
    }

    // The scope's own handler of a fanned signal: its fan calls it.
    static bool in_own_fan(const Info& info, const Element* scope, const Element& e, const Handler& h)
    {
        if (!fan_candidate(e, h) || e.owning_repeat != scope)
            return false;
        const Element* on = e.conn_target ? e.conn_target : &e;
        if (on->owning_repeat != scope)
            return false;
        for (const Fan& f : fans(info, scope))
            if (f.on == on && f.sig->name == h.signal_of->name)
                return true;
        return false;
    }

    static void fan_decls(std::ostringstream& o, const Info& info, const Element* scope,
                          const std::string& ind)
    {
        const std::vector<Fan>& fs = fans(info, scope);
        for (size_t k = 0; k < fs.size(); ++k)
            o << ind << "dil::GlobalSignal dil_fan" << k << "_;   // "
              << (fs[k].on->id.empty() ? fs[k].on->var : fs[k].on->id) << "." << fs[k].sig->name
              << ", heard from copies too\n";
    }

    static void fan_fn_decls(std::ostringstream& o, const Info& info, const Element* scope,
                             const std::string& ind)
    {
        const std::vector<Fan>& fs = fans(info, scope);
        for (size_t k = 0; k < fs.size(); ++k)
        {
            o << ind << "static void dil_fan" << k << "_emit_(void* self_";
            for (size_t i = 0; i < fs[k].sig->params.size(); ++i)
                o << ", " << cxx_param(fs[k].sig->params[i].type) << " a" << i << "_";
            o << ");\n";
        }
    }

    static void fan_fn_defs(std::ostringstream& o, const Info& info, const Element* scope,
                            const std::string& cls)
    {
        const std::vector<Fan>& fs = fans(info, scope);
        for (size_t k = 0; k < fs.size(); ++k)
        {
            const Fan&  f = fs[k];
            std::string types, args;
            for (size_t i = 0; i < f.sig->params.size(); ++i)
            {
                types += ", " + cxx_param(f.sig->params[i].type);
                args += ", a" + std::to_string(i) + "_";
            }
            o << "\nvoid " << cls << "::dil_fan" << k << "_emit_(void* self_" ;
            for (size_t i = 0; i < f.sig->params.size(); ++i)
                o << ", " << cxx_param(f.sig->params[i].type) << " a" << i << "_";
            o << ")\n{\n"
                 "    // '" << f.sig->name << "' on '" << (f.on->id.empty() ? f.on->var : f.on->id)
              << "': here first, then every copy that listens.\n";
            for (const Handler* h : f.same)
                o << "    h" << h->index << "_(self_" << args << ");\n";
            std::vector<std::string> names;
            for (size_t i = 0; i < f.sig->params.size(); ++i)
                names.push_back("a" + std::to_string(i) + "_");
            o << "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
              << raw_emit("    ", "self.dil_fan" + std::to_string(k) + "_", f.sig->params, names) << "}\n";
            (void)types;
        }
    }

    // The instances in `scope` whose properties this component reads -- a
    // binding or an on<Prop>Changed polls them -- told so as they are made,
    // so one a fast animation moves asks for the full frame those run in
    // (dil::heard(); dilc review 2026-10-21).
    static void heard_calls(std::ostringstream& o, const Info& info, const Element* scope)
    {
        std::vector<std::pair<const Element*, std::string>> said;
        for (const Slot& s : slots_owned(info, scope))
        {
            if (!s.is_poll || !s.poll_prop || !s.elem || !s.elem->instance_of ||
                s.elem->owning_repeat != scope)
                continue;
            const std::pair<const Element*, std::string> k{ s.elem, s.poll_prop->name };
            if (std::find(said.begin(), said.end(), k) != said.end())
                continue;
            said.push_back(k);
            o << "    dil::heard(" << s.elem->var << ", " << cxx_string(s.poll_prop->name) << ");\n";
        }
    }

    // The owner installs each fan as the instance's one listener.
    static void fan_installs(std::ostringstream& o, const Info& info, const Element* scope,
                             const std::string& cls)
    {
        const std::vector<Fan>& fs = fans(info, scope);
        for (size_t k = 0; k < fs.size(); ++k)
            o << "    " << fs[k].on->var << ".dil_set_on_" << fs[k].sig->name << "_(&" << cls << "::dil_fan"
              << k << "_emit_, this);\n";
    }

    // A copy's link to a signal outside it: a global's, or an outer
    // instance's fan. `in_it` reaches the owner from the copy.
    static bool copy_link(const Element& e, const Handler& h)
    {
        return (h.kind == HandlerKind::Signal && h.signal_global) || fan_listener(e, h) ||
               own_listener(e, h);
    }

    // The component's own signal heard in a copy -- `Connections { target:
    // root }` in a delegate (dilc review 2026-10-19 I7): through the
    // component's fan of that signal, which its emit_ walks.
    static bool own_listener(const Element& e, const Handler& h)
    {
        return h.kind == HandlerKind::Signal && h.own_signal && h.signal_of && e.owning_repeat;
    }

    static std::vector<const CallbackDecl*> own_fans(const Info& info)
    {
        std::vector<const CallbackDecl*> out;
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
            {
                if (!own_listener(*e, h))
                    continue;
                bool seen = false;
                for (const CallbackDecl* k : out)
                    seen = seen || k->name == h.signal_of->name;
                if (!seen)
                    out.push_back(h.signal_of);
            }
        return out;
    }

    static void copy_link_attach(std::ostringstream& o, const Info& info, const std::string& cls,
                                 const Element& e, const Handler& h, const Ek& in_it,
                                 const char* ind)
    {
        if (h.signal_global)
        {
            o << ind << "gsl" << h.index << "_.attach(" << h.signal_global->name << "::"
              << "dil_" << h.signal_of->name << "_sig_(), this, reinterpret_cast<dil::GlobalSignal::Raw>(&"
              << cls << "::h" << h.index << "_));\n";
            return;
        }
        if (own_listener(e, h))
        {
            o << ind << "gsl" << h.index << "_.attach(o_->dil_ownfan_" << h.signal_of->name
              << "_, this, reinterpret_cast<dil::GlobalSignal::Raw>(&" << cls << "::h" << h.index
              << "_));\n";
            return;
        }
        const Element* on = e.conn_target ? e.conn_target : &e;
        o << ind << "gsl" << h.index << "_.attach(" << in_it.copy_of(on->owning_repeat) << "dil_fan"
          << fan_index(info, e, h) << "_, this, reinterpret_cast<dil::GlobalSignal::Raw>(&" << cls
          << "::h" << h.index << "_));\n";
    }

    static void multi_hook_decls(std::ostringstream& o, const std::vector<MultiHook>& multi,
                                 const std::string& ind)
    {
        for (size_t mi = 0; mi < multi.size(); ++mi)
        {
            o << ind << "static void dil_multi" << mi << "_(void* self_";
            for (size_t i = 0; i < multi[mi].sig->params.size(); ++i)
                o << ", " << cxx_param(multi[mi].sig->params[i].type) << " a" << i << "_";
            o << ");\n";
        }
    }

    static void multi_hook_defs(std::ostringstream& o, const std::string& cls,
                                const std::vector<MultiHook>& multi)
    {
        for (size_t mi = 0; mi < multi.size(); ++mi)
        {
            const MultiHook& m = multi[mi];
            o << "\nvoid " << cls << "::dil_multi" << mi << "_(void* self_";
            for (size_t i = 0; i < m.sig->params.size(); ++i)
                o << ", " << cxx_param(m.sig->params[i].type) << " a" << i << "_";
            o << ")\n{\n"
                 "    // '" << m.sig->name << "' on '" << (m.on->id.empty() ? m.on->var : m.on->id)
              << "' is handled " << m.hs.size() << " times: each in turn, in document order.\n";
            for (const Handler* h : m.hs)
            {
                o << "    h" << h->index << "_(self_";
                for (size_t i = 0; i < m.sig->params.size(); ++i)
                    o << ", a" << i << "_";
                o << ");\n";
            }
            o << "}\n";
        }
    }

    // What the constructor does to make a handler run: a tap goes through the
    // item, a signal through the instance's listener, and the rest are called by
    // the component itself at the right moment.
    static void hook_handler(std::ostringstream& o, const std::string& cls, const Element& e,
                             const Handler& h, const char* self,
                             const std::vector<MultiHook>* multi = nullptr)
    {
        switch (h.kind)
        {
        case HandlerKind::FuncOverride:
            // The instance's replaceable function, given this body.
            o << "    " << e.var << ".dil_over_" << h.func_of->name << "_ = &" << cls << "::h"
              << h.index << "_;\n    " << e.var << ".dil_over_" << h.func_of->name << "_ctx_ = "
              << self << ";\n";
            return;

        case HandlerKind::Clicked:
        {
            // What a parent can tap is the item, which for an instance is the
            // root it contributes and for a Connections is the target's.
            // A TapHandler on the item that takes the press, so nothing beneath
            // hears it.
            const Element&    on   = e.conn_target ? *e.conn_target : e;
            const std::string item = element_item(on, "");
            const std::string tap  = "tap" + std::to_string(h.index) + "_";
            o << "    " << tap << ".on_tapped    = &" << cls << "::h" << h.index << "_;\n"
              << "    " << tap << ".tap_ctx      = " << self << ";\n"
              << "    " << tap << ".accept_press = true;\n"
              << "    " << tap << ".attach(" << item << ");\n";
            return;
        }

        case HandlerKind::StackEvent:
            o << "    sph" << h.index << "_.attach(&" << element_item(e, "") << ", " << h.rt_field
              << ", &" << cls << "::h" << h.index << "_, " << self << ");\n";
            return;

        case HandlerKind::Signal:
        {
            // A DelegateModelGroup's onChanged goes through its DelegateModel's
            // one function, wired with the model.
            if (e.kind == "DelegateModelGroup")
                return;
            // A built-in element -- a handler, a MouseArea -- keeps its listener
            // in two plain fields rather than behind a setter.
            if (!h.rt_field.empty())
            {
                // Drag.onDragFinished: a field of the element's DragAttached,
                // which the component holds beside it (drag_), set whether or
                // not the item's pointer to it is yet.
                if (h.rt_field.compare(0, 6, "drag->") == 0)
                {
                    o << "    " << e.var << "drag_." << h.rt_field.substr(6) << " = &" << cls << "::h"
                      << h.index << "_;\n"
                      << "    " << e.var << "drag_." << h.rt_ctx.substr(6) << " = " << self << ";\n";
                    return;
                }
                o << "    " << e.var << "." << h.rt_field << " = &" << cls << "::h"
                  << h.index << "_;\n"
                  << "    " << e.var << "." << h.rt_ctx << " = " << self << ";\n";
                return;
            }

            // The component's own signal, handled by the component itself: its
            // own listener, beside the one an instance installs.
            if (h.own_signal)
            {
                o << "    own_" << h.signal_of->name << "_ = &" << cls << "::h" << h.index
                  << "_;\n    own_" << h.signal_of->name << "_ctx_ = " << self << ";\n";
                return;
            }

            // A global's signal, heard through a Connections on the global: a
            // link the component owns, which unhooks itself when it goes.
            if (h.signal_global)
            {
                o << "    gsl" << h.index << "_.attach(" << h.signal_global->name << "::"
                  << "dil_" << h.signal_of->name << "_sig_(), " << self
                  << ", reinterpret_cast<dil::GlobalSignal::Raw>(&" << cls << "::h" << h.index
                  << "_));\n";
                return;
            }

            // Written on the instance, or gathered in a Connections that points
            // at it; either way it is the instance's listener that is set.
            const Element& on = e.conn_target ? *e.conn_target : e;
            // Handled more than once in this scope: all of them through one
            // dispatcher, installed when the first comes by (dilc review
            // pass 2, 2026-10-18); the setter holds one listener.
            if (multi)
                for (size_t mi = 0; mi < multi->size(); ++mi)
                {
                    const MultiHook& m = (*multi)[mi];
                    if (m.on != &on || m.sig->name != h.signal_of->name)
                        continue;
                    if (m.hs[0] == &h)
                        o << "    " << on.var << ".dil_set_on_" << h.signal_of->name << "_(&" << cls
                          << "::dil_multi" << mi << "_, " << self << ");\n";
                    return;
                }
            o << "    " << on.var << ".dil_set_on_" << h.signal_of->name << "_(&" << cls << "::h"
              << h.index << "_, " << self << ");\n";
            return;
        }

        case HandlerKind::Triggered:
            o << "    " << e.var << ".on_trigger  = &" << cls << "::h" << h.index << "_;\n"
              << "    " << e.var << ".trigger_ctx = " << self << ";\n";
            return;

        case HandlerKind::Keys:
        {
            const std::string keys = e.var + "keys_";
            const std::string fn   = "&" + cls + "::h" + std::to_string(h.index) + "_";
            if (h.rt_field.empty())
                o << "    " << keys << ".add(" << h.key << ", " << fn << ", " << self << ");\n";
            else
                o << "    " << keys << "." << h.rt_field << " = " << fn << ";\n"
                  << "    " << keys << "."
                  << (h.rt_field == "on_pressed"    ? "pressed_ctx"
                      : h.rt_field == "on_released" ? "released_ctx" : "override_ctx")
                  << " = " << self << ";\n";
            return;
        }

        default:
            return;   // run by the component: see dil_run_changed_ and build()
        }
    }

    // Whatever a handler did not use: a signal's parameters are in scope
    // whether it names them or not.
    static std::string unused_params(const Handler& h)
    {
        // A Keys handler takes the event itself: the key by name, and
        // `accepted` straight back into it.
        if (h.kind == HandlerKind::Keys)
            return "    [[maybe_unused]] const int p_key = ev_.key;\n"
                   "    [[maybe_unused]] const int p_modifiers = ev_.modifiers;\n"
                   "    [[maybe_unused]] const std::string& p_text = ev_.text;\n"
                   "    [[maybe_unused]] const bool p_isAutoRepeat = ev_.auto_repeat;\n"
                   "    [[maybe_unused]] const int p_count = ev_.count;\n"
                   "    [[maybe_unused]] bool& p_accepted = ev_.accepted;\n";
        if (h.kind != HandlerKind::Signal || !h.signal_of)
            return std::string();
        std::string s;
        for (const Param& p : h.signal_of->params)
            if (!p.name.empty())
                s += "    (void)p_" + p.name + ";\n";
        return s;
    }

    // The trampoline's parameters. A tap carries nothing; a signal carries what
    // it was declared with.
    // Which dil::settings accessor pair a `persist property`
    // uses. Sema has already rejected every other type.
    static const char* settings_get(const Type& t)
    {
        switch (t.kind)
        {
        case TypeKind::Bool:   return "get_bool";
        case TypeKind::Int:    return "get_int";
        case TypeKind::Real:   return "get_real";
        case TypeKind::Color:  return "get_color";
        default:               return "get_string";
        }
    }

    // What `persist` keeps as text: a list, a struct or an
    // enum, through the file's JSON codecs; the rest have accessors of their own.
    static bool persist_as_text(const Type& t)
    {
        return t.kind == TypeKind::List || t.kind == TypeKind::Struct || t.kind == TypeKind::Enum;
    }

    // The codec's name for a type: dil_pj_<this>.
    static std::string persist_mangle(const Type& t)
    {
        switch (t.kind)
        {
        case TypeKind::Int:    return "i";
        case TypeKind::Real:   return "r";
        case TypeKind::Bool:   return "b";
        case TypeKind::Color:  return "c";
        case TypeKind::Enum:   return "e_" + t.name;
        case TypeKind::Struct: return "t_" + t.name;
        case TypeKind::List:   return "l_" + (t.elem ? persist_mangle(*t.elem) : std::string("x"));
        default:               return "s";
        }
    }

    // Loads `lv` from `key` (a const char* expression), leaving it as it is when
    // the store has nothing there.
    static std::string persist_load(const Type& t, const std::string& key, const std::string& lv)
    {
        if (persist_as_text(t))
            return "{ const std::string dil_t_ = dil::settings::get_string(" + key +
                   ", std::string()); dil::json::Value dil_j_; if (!dil_t_.empty() && dil::json::parse(dil_t_, "
                   "dil_j_)) dil_pj_" + persist_mangle(t) + "(dil_j_, " + lv + "); }";
        const bool col = t.kind == TypeKind::Color;
        return lv + " = " + (col ? "dil::Color(" : "") + "dil::settings::" + settings_get(t) + "(" + key + ", " +
               lv + (col ? ".u32()" : "") + ")" + (col ? ")" : "") + ";";
    }

    static std::string persist_store(const Type& t, const std::string& key, const std::string& v)
    {
        if (persist_as_text(t))
            return "dil::settings::set_string(" + key + ", dil_pj_" + persist_mangle(t) + "(" + v + ").dump());";
        return "dil::settings::" + std::string(settings_set(t)) + "(" + key + ", " + v +
               (t.kind == TypeKind::Color ? ".u32()" : "") + ");";
    }

    // Every type a persisted list, struct or enum of this file reaches, once.
    void persist_types(const Type& t, std::vector<Type>& out, int depth = 0) const
    {
        // Sema refuses a persisted struct that reaches itself; the cap is a
        // tripwire so a hole there cannot take dilc down (dilc review 2026-10-18).
        if (depth > 64)
            return;
        for (const Type& have : out)
            if (have == t && persist_mangle(have) == persist_mangle(t))
                return;
        if (t.kind == TypeKind::List && t.elem)
            persist_types(*t.elem, out, depth + 1);
        if (t.kind == TypeKind::Struct && t.st)
            for (const FieldDecl& f : t.st->fields)
                persist_types(f.type, out, depth + 1);
        out.push_back(t);
    }

    bool any_text_persist() const
    {
        for (const Info* info : own_infos_)
        {
            for (const PropDecl& p : info->comp->props)
                if (p.persist && persist_as_text(p.type))
                    return true;
            for (const Element* e : info->elements)
                for (const PropDecl& bp : e->block_props)
                    if (bp.persist && persist_as_text(bp.type))
                        return true;
        }
        return false;
    }

    // The file's codecs: a value to JSON and back, for what it persists as text.
    // An enum goes by its name, so renumbering one keeps what was saved.
    void persist_defs(std::ostringstream& o) const
    {
        std::vector<Type> ts;
        for (const Info* info : own_infos_)
        {
            for (const PropDecl& p : info->comp->props)
                if (p.persist && persist_as_text(p.type))
                    persist_types(p.type, ts);
            for (const Element* e : info->elements)
                for (const PropDecl& bp : e->block_props)
                    if (bp.persist && persist_as_text(bp.type))
                        persist_types(bp.type, ts);
        }
        if (ts.empty())
            return;
        o << "\n// What `persist` keeps as text, to JSON and back.\nnamespace {\n";
        for (const Type& t : ts)
        {
            const std::string m = persist_mangle(t), c = cxx_type(t);
            o << "[[maybe_unused]] dil::json::Value dil_pj_" << m << "(const " << c << "& v);\n"
                 "[[maybe_unused]] void dil_pj_" << m << "(const dil::json::Value& j, " << c << "& v);\n";
        }
        for (const Type& t : ts)
        {
            const std::string m = persist_mangle(t), c = cxx_type(t);
            o << "dil::json::Value dil_pj_" << m << "(const " << c << "& v)\n{\n";
            switch (t.kind)
            {
            case TypeKind::Int:   o << "    return dil::json::Value((long long)v);\n"; break;
            case TypeKind::Real:  o << "    return dil::json::Value((double)v);\n"; break;
            case TypeKind::Bool:  o << "    return dil::json::Value(v);\n"; break;
            case TypeKind::Color: o << "    return dil::json::Value((unsigned)v.u32());\n"; break;
            case TypeKind::Enum:  o << "    return dil::json::Value(std::string(dil_enum_name(v)));\n"; break;
            case TypeKind::Struct:
                o << "    dil::json::Value o = dil::json::object();\n";
                if (t.st)
                    for (const FieldDecl& f : t.st->fields)
                        o << "    o[" << cxx_string(f.name) << "] = dil_pj_" << persist_mangle(f.type) << "(v."
                          << f.cxx << ");\n";
                o << "    return o;\n";
                break;
            case TypeKind::List:
                o << "    dil::json::Value a = dil::json::array();\n"
                     "    for (const auto& e : v)\n        a.push_back(dil_pj_"
                  << persist_mangle(*t.elem) << "(e));\n    return a;\n";
                break;
            default: o << "    return dil::json::Value(v);\n"; break;
            }
            o << "}\nvoid dil_pj_" << m << "(const dil::json::Value& j, " << c << "& v)\n{\n";
            switch (t.kind)
            {
            case TypeKind::Int:   o << "    v = (int)j.to_int(v);\n"; break;
            case TypeKind::Real:  o << "    v = j.to_double(v);\n"; break;
            case TypeKind::Bool:  o << "    v = j.to_bool(v);\n"; break;
            case TypeKind::Color: o << "    v = dil::Color((uint32_t)j.to_int(v.u32()));\n"; break;
            case TypeKind::Enum:
                o << "    const std::string n = j.to_string();\n";
                if (t.en)
                    for (const auto& it : t.en->items)
                        o << "    if (n == " << cxx_string(it.name) << ") v = " << t.name << "::" << it.name
                          << ";\n";
                break;
            case TypeKind::Struct:
                if (t.st)
                    for (const FieldDecl& f : t.st->fields)
                        o << "    if (j.has(" << cxx_string(f.name) << ")) dil_pj_" << persist_mangle(f.type) << "(j["
                          << cxx_string(f.name) << "], v." << f.cxx << ");\n";
                break;
            case TypeKind::List:
                o << "    v.clear();\n    for (const dil::json::Value& e : j)\n    {\n"
                     "        " << cxx_type(*t.elem) << " x{};\n        dil_pj_" << persist_mangle(*t.elem)
                  << "(e, x);\n        v.push_back(x);\n    }\n";
                break;
            default: o << "    v = j.to_string(v);\n"; break;
            }
            o << "}\n";
        }
        o << "} // namespace\n";
    }

    // What tells one block's persists from another's in the store: the
    // delegate root's id, its view's, or the generated class name.
    static std::string block_ident(const Element& blk)
    {
        const Element* root = blk.children.empty() ? nullptr : blk.children[0].get();
        if (root && !root->id.empty() && !root->made_id)
            return root->id;
        if (blk.in_view && blk.parent && !blk.parent->id.empty() && !blk.parent->made_id)
            return blk.parent->id;
        return rep_cls(blk);
    }

    // A copy's key in the store. With persist(key:), what it says:
    // "<Component>.<property>[<key>]". By default the block's identity and
    // the whole chain of repeat indices, outermost first, a table's cell by
    // row and column -- "Case.lv1.open[2][7]" -- so two blocks persisting
    // one name, or two outer rows around a nested block, stay out of each
    // other's saved values (dilc review pass 2, 2026-10-18).
    std::string persist_copy_key(const Info& info, const PropDecl& bp, const Ek& k) const
    {
        if (bp.persist_by)
        {
            std::string v = ex(*bp.persist_by, k);
            if (bp.persist_by->type.kind == TypeKind::Enum)
                v = "dil_enum_name(" + v + ")";
            // The made (row key/id) default also carries the block's identity;
            // a key the user wrote is taken as written.
            const std::string who = bp.persist_by_made && k.repeat
                                        ? info.comp->name + "." + block_ident(*k.repeat) + "." + bp.name
                                        : info.comp->name + "." + bp.name;
            return "[&]() { std::string dil_k0_ = " + cxx_string(who + "[") +
                   "; dil::append(dil_k0_, " + v + "); dil_k0_ += \"]\"; return dil_k0_; }()";
        }
        std::vector<const Element*> chain;
        for (const Element* r = k.repeat; r; r = r->owning_repeat)
            chain.push_back(r);
        std::string out = "[&]() { std::string dil_k0_ = " +
                          cxx_string(info.comp->name + "." + block_ident(*k.repeat) + "." + bp.name) + ";";
        for (size_t i = chain.size(); i-- > 0; )
        {
            const Element*    r  = chain[i];
            const std::string at = k.scope(r);
            if (table_block(*r))
                out += " dil_k0_ += \"[\"; dil::append(dil_k0_, " + at + "row_);"
                       " dil_k0_ += \"][\"; dil::append(dil_k0_, " + at + "col_); dil_k0_ += \"]\";";
            else
                out += " dil_k0_ += \"[\"; dil::append(dil_k0_, " + at + "i_); dil_k0_ += \"]\";";
        }
        out += " return dil_k0_; }()";
        return out;
    }

    static const char* settings_set(const Type& t)
    {
        switch (t.kind)
        {
        case TypeKind::Bool:   return "set_bool";
        case TypeKind::Int:    return "set_int";
        case TypeKind::Real:   return "set_real";
        case TypeKind::Color:  return "set_color";
        default:               return "set_string";
        }
    }

    // What a handler answers: a function override (`textFromValue:
    // function(...) { ... }`) its function's type, onBackPressed whether it
    // took the Back key (which decides whether the app leaves); every other
    // handler is void. Every place a handler is declared or defined -- the
    // component's own, a Repeater delegate's, an `if` block's -- asks this:
    // the delegate and block ones wrote `void`, so an override there did not
    // compile (its `return x` in a void function, its pointer not fitting
    // dil_over_<fn>_).
    static std::string handler_ret(const Handler& h)
    {
        if (h.kind == HandlerKind::FuncOverride && h.func_of)
            return cxx_type(h.func_of->ret);
        return h.kind == HandlerKind::BackPressed || h.kind == HandlerKind::AppClosing ? "bool" : "void";
    }

    static std::string handler_params(const Handler& h)
    {
        if (h.kind == HandlerKind::Keys)
            return "void* self_, dil::KeyEvent& ev_";
        if (h.kind != HandlerKind::Signal && h.kind != HandlerKind::FuncOverride)
            return "void* self_";
        std::string s = "void* self_";
        for (size_t i = 0; i < h.signal_of->params.size(); ++i)
        {
            const Param& p = h.signal_of->params[i];
            // A built-in element's signal is called through the runtime's own
            // function type, whose numbers are floats (a .dil's real is a
            // double, dilc review 2026-10-28).
            const std::string t = !h.rt_field.empty() && p.type.kind == TypeKind::Real
                                ? std::string("float") : cxx_param(p.type);
            s += ", ";
            if (p.name.empty())
                s += "[[maybe_unused]] " + t + " unused" + std::to_string(i) + "_";
            else
                // A replacement often leaves one unread (a locale it ignores).
                s += std::string(h.kind == HandlerKind::FuncOverride ? "[[maybe_unused]] " : "") +
                     t + " p_" + p.name;
        }
        return s;
    }

    // Whether a property is declared `<=>` something that says nothing of its
    // own, so the property takes that side's value first.
    static bool any_twoway_first(const Component& c)
    {
        for (const PropDecl& p : c.props)
            if (p.twoway && p.twoway_first)
                return true;
        return false;
    }

    // The `on<Property>Changed` block watching a property, or null.
    static const Handler* changed_handler(const Info& info, const PropDecl* p)
    {
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
                if (h.kind == HandlerKind::Changed && h.prop == p)
                    return &h;
        return nullptr;
    }

    static bool any_changed_handler(const Info& info)
    {
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
                if (h.kind == HandlerKind::Changed && !e->owning_repeat)
                    return true;   // a copy's own are its to run (block_watches())
        return false;
    }

    // Whether a component's on<Prop>Changed is run only for a value other
    // than the one it was last run for (dil_told_<prop>_): a property that is
    // a binding and nothing else, of a type that is cheap to keep a copy of.
    // A binding can be worked out twice in a frame and end where it began --
    // it read an instance's property the frame was yet to bring up to date --
    // and that is no change. A property handlers assign keeps being told of
    // every frame it was written in: `busy = true; busy = false` in one
    // handler is a way of saying "again".
    // One that is not readonly too (givable: an instance may be given a value
    // for it): `property int v: a + b` written on an element, or in a
    // component, is as much a binding as a readonly one, and was told its old
    // value again whenever what it reads moved one after the other.
    static bool told_by_value(const PropDecl& p)
    {
        if (!p.derived || p.is_alias || p.is_state || p.twoway || p.linked ||
            !p.bind_native.empty() || p.persist || p.rev_slot >= 0 || p.as_model)
            return false;
        switch (p.type.kind)
        {
        case TypeKind::Int: case TypeKind::Real: case TypeKind::Bool:
        case TypeKind::String: case TypeKind::Enum:
            return true;
        default:
            return false;
        }
    }

    // The properties of `info`'s component that are, each once.
    static std::vector<const PropDecl*> told_props(const Info& info)
    {
        std::vector<const PropDecl*> out;
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
            {
                if (h.kind != HandlerKind::Changed || e->owning_repeat || !h.prop || !told_by_value(*h.prop))
                    continue;
                if (std::find(out.begin(), out.end(), h.prop) == out.end())
                    out.push_back(h.prop);
            }
        return out;
    }

    // A copy's on<Prop>Changed on a property its element declares (dilc
    // review 2026-10-19 I7): polled in its dil_run_changed_, against the value
    // it last saw -- the first look is no change.
    static std::vector<std::pair<const Handler*, const PropDecl*>> block_watches(const Info& info,
                                                                                 const Element* rep)
    {
        std::vector<std::pair<const Handler*, const PropDecl*>> out;
        if (!rep || rep->children.empty())
            return out;
        // On any element of the copy: the property is the block's element's,
        // declared or hidden (a built-in's watched property, a popup's
        // `visible:` -- sema's builtin_watches/popup_visible_bindings).
        for (const Element* e : elements_in(info, rep))
            for (const Handler& h : e->handlers)
                if (h.kind == HandlerKind::Changed && h.prop)
                    for (const PropDecl& bp : rep->children[0]->block_props)
                        if (&bp == h.prop)
                            out.push_back({ &h, &bp });
        return out;
    }

    // A copy's on<Prop>Changed on a Connections pointing at a global (dilc
    // review 2026-10-22): the copy keeps the global property's version as it
    // last saw it -- taken when it is made and when it is attached again after
    // being parked, so neither is a change -- and its dil_run_changed_ runs
    // the handler when the version has moved. Sema keeps these off the
    // component's own poll of the global, which cannot reach a copy's handler.
    static std::vector<const Handler*> block_global_watches(const Info& info, const Element* rep)
    {
        std::vector<const Handler*> out;
        if (!rep)
            return out;
        for (const Element* e : elements_in(info, rep))
            for (const Handler& h : e->handlers)
                if (h.kind == HandlerKind::GlobalChanged && h.watched_global && h.watched_global_prop >= 0)
                    out.push_back(&h);
        return out;
    }

    // A component whose recompute may answer at once when nothing in it, or in
    // what it holds, was marked (dil::Wake): one with no blocks of its own --
    // their copies are made and given rows during the layout, between levels,
    // and a model's news is read in the recompute itself -- and nothing that
    // can be created into it by its own code.
    // Whether there is anything to recompute (dil::Wake), inline so a holder
    // asks before calling: always, for a component that cannot rest.
    // A copy at rest (dil::Wake): one with no block inside it, no model it
    // follows and nothing created into it -- what it computes from is its row,
    // its holder's bits handed on, and what it holds, all of which mark it.
    bool copy_can_rest_(const Info& info, const Element* rep) const
    {
        return blocks_in(info, rep).empty() && !follows_in(info, rep) && !scope_creates(info, rep);
    }

    // An `if / else if` chain of three or more (Element::if_chain) picks its
    // branch in one member function, dil_rep<first>_pick_(c, branch): the
    // conditions tested left to right, each at most once per recompute (the
    // cache is reset at the start of each), and only as far as the branch
    // asked about. That is safe in the slots' order: branch i reads branch
    // i-1's count (sema), so when branch i is worked out the inputs of every
    // condition up to its own are final, and none past it is tested.
    // The chains a scope works out: the component's (null) or a block's copy.
    static std::vector<const Element*> chains_in(const Info& info, const Element* scope)
    {
        std::vector<const Element*> out;
        for (const Element* rep : repeats_in(info, scope))
            if (rep->if_chain && rep->branch == 0)
                out.push_back(rep);
        return out;
    }

    static const Element* chain_first(const Element& rep)
    {
        if (!rep.parent)
            return &rep;
        const auto& kids = rep.parent->children;
        for (size_t i = 0; i < kids.size(); ++i)
            if (kids[i].get() == &rep)
                return i >= (size_t)rep.branch ? kids[i - (size_t)rep.branch].get() : &rep;
        return &rep;
    }

    static std::string pick_name(const Element& first)
    {
        return "dil_rep" + std::to_string(first.repeat_index) + "_pick";
    }

    void chain_decls(std::ostringstream& o, const Info& info, const Element* scope, const char* ind) const
    {
        for (const Element* f : chains_in(info, scope))
        {
            const std::string p = pick_name(*f);
            o << ind << "int  " << p << "n_ = 0;    // " << block_name(*f)
              << "'s chain: conditions tested this recompute\n"
              << ind << "int  " << p << "ed_ = -1;  // ...and the branch that holds, -1 while none does\n"
              << ind << "bool " << p << "_(const dil::Ctx& c, int branch);\n";
        }
    }

    void chain_resets(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* f : chains_in(info, scope))
            o << "    " << pick_name(*f) << "n_ = 0;   // each if chain picks again\n"
              << "    " << pick_name(*f) << "ed_ = -1;\n";
    }

    void chain_defs(std::ostringstream& o, const Info& info, const Element* scope, const std::string& cls,
                    const Ek& member) const
    {
        for (const Element* f : chains_in(info, scope))
        {
            const std::vector<const Element*> all = chain_of(*f);
            int conds = 0;
            for (const Element* b : all)
                if (b->repeat_cond)
                    ++conds;
            const std::string p = pick_name(*f);
            o << "\n// " << block_name(*f) << "'s chain of " << all.size()
              << " branches: whether `branch` is the one that holds.\n"
                 "bool " << cls << "::" << p << "_(const dil::Ctx& c, int branch)\n{\n"
                 "    (void)c;\n"
                 "    while (" << p << "ed_ < 0 && " << p << "n_ <= branch && " << p << "n_ < " << conds << ")\n"
                 "    {\n"
                 "        switch (" << p << "n_)\n        {\n";
            for (const Element* b : all)
                if (b->repeat_cond)
                    o << "        case " << b->branch << ": if " << cond(*b->repeat_cond, member) << " " << p
                      << "ed_ = " << b->branch << "; break;\n";
            o << "        default: break;\n"
                 "        }\n"
                 "        ++" << p << "n_;\n"
                 "    }\n"
                 "    return " << p << "ed_ == branch || (" << p << "ed_ < 0 && branch == " << conds << " && " << p
              << "n_ == " << conds << ");\n}\n";
        }
    }

    // Whether a copy of `rep` holds an instance that names something
    // (Component::names_below): at rest, it still looks at the names'
    // generation, or a screen reader starting never reaches that instance.
    static bool copy_names_below(const Info& info, const Element* rep)
    {
        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep && e->instance_of && e->instance_of->names_below)
                return true;
        return false;
    }

    std::string copy_awake_decl(const Info& info, const Element* rep) const
    {
        if (!copy_can_rest_(info, rep))
            return "        DIL_ALWAYS_INLINE bool dil_awake_() const { return true; }\n"
                   "        DIL_ALWAYS_INLINE bool dil_flush_if_(const dil::Ctx& c, int level) { return dil_flush_(c, level); }\n";
        if (copy_names_below(info, rep))
            return "        // Anything to recompute in this copy (dil::Wake), asked by its holder --\n"
                   "        // or a screen reader just started, and what it holds names things.\n"
                   "        unsigned seen_names_ = 0;   // dil::a11y::names_generation(), as last looked at\n"
                   "        DIL_ALWAYS_INLINE bool dil_awake_() const\n        {\n"
                   "            return dil_wake_.set || layout_dirty_ || seen_names_ != dil::a11y::names_generation();\n"
                   "        }\n"
                   "        DIL_ALWAYS_INLINE bool dil_flush_if_(const dil::Ctx& c, int level)\n        {\n"
                   "            if (dil_awake_())\n                return dil_flush_(c, level);\n"
                   "#if defined(DIL_HOOKS)\n"
                   "            ++dil::detail::g_flush_skips;\n"
                   "#endif\n"
                   "            return false;\n        }\n";
        return "        // Anything to recompute in this copy (dil::Wake), asked by its holder.\n"
               "        DIL_ALWAYS_INLINE bool dil_awake_() const { return dil_wake_.set || layout_dirty_; }\n"
               "        DIL_ALWAYS_INLINE bool dil_flush_if_(const dil::Ctx& c, int level)\n        {\n"
               "            if (dil_awake_())\n                return dil_flush_(c, level);\n"
               "#if defined(DIL_HOOKS)\n"
               "            ++dil::detail::g_flush_skips;\n"
               "#endif\n"
               "            return false;\n        }\n";
    }

    std::string awake_decl(const Info& info) const
    {
        std::string sync;
        if (info.comp->quiet_sync)
            sync = "    // Hidden -- its own root, or what holds it (`hidden`: a page not shown) --\n"
                   "    // it is not laid out, and its sync finds only what the globals' epoch and\n"
                   "    // the scale say moved (CompSig::quiet_sync): while they stand still there\n"
                   "    // is nothing for it, or for anything it holds, to find.\n"
                   "    DIL_ALWAYS_INLINE void dil_sync_if_(const dil::Ctx& c, bool hidden)\n    {\n"
                   "        if ((hidden || !" + info.comp->root->var + ".visible) && dil_sync_ep_ == dil::globals_epoch() &&\n"
                   "            c.scale == last_scale_ && dil_created_.empty())\n        {\n"
                   "#if defined(DIL_HOOKS)\n"
                   "            ++dil::detail::g_sync_skips;\n"
                   "#endif\n"
                   "            return;\n        }\n"
                   "        dil_hidden_in_ = hidden;\n"
                   "        dil_sync_(c);\n    }\n";
        else
            sync = "    DIL_ALWAYS_INLINE void dil_sync_if_(const dil::Ctx& c, bool hidden)\n    {\n"
                   "        dil_hidden_in_ = hidden;   // handed on to what it holds\n"
                   "        dil_sync_(c);\n    }\n";
        return sync + awake_decl_flush(info);
    }

    std::string awake_decl_flush(const Info& info) const
    {
        if (!can_rest_(info))
            return "    DIL_ALWAYS_INLINE bool dil_awake_() const { return true; }   // never at rest (dil::Wake)\n"
                   "    DIL_ALWAYS_INLINE bool dil_flush_if_(const dil::Ctx& c, int level) { return dil_flush_(c, level); }\n";
        std::string r = "    // Anything to recompute here or below (dil::Wake): inline, asked by the holder.\n"
                        "    DIL_ALWAYS_INLINE bool dil_awake_() const\n    {\n"
                        "        return dil_wake_.set || layout_dirty_ || seen_content_ != dil::content_revision()";
        // Names here or in what it holds (Component::names_below): a screen
        // reader starting is work even at rest.
        if (info.comp->names_below)
            r += " ||\n               seen_names_ != dil::a11y::names_generation()";
        r += ";\n    }\n"
             "    DIL_ALWAYS_INLINE bool dil_flush_if_(const dil::Ctx& c, int level)   // the recompute, unless at rest\n"
             "    {\n"
             "        if (dil_awake_())\n            return dil_flush_(c, level);\n"
             "#if defined(DIL_HOOKS)\n"
             "        ++dil::detail::g_flush_skips;\n"
             "#endif\n"
             "        return false;\n    }\n";
        return r;
    }

    bool can_rest_(const Info& info) const
    {
        // Anything that gives one of its blocks work marks it: a model's notice
        // (ModelQueue::wake), a copy given a row or marked by what it holds
        // (linked, dil::Wake::link), something created into it (Created::add).
        (void)info;
        return true;
    }

    static bool any_global_slot(const Info& info)
    {
        for (const Slot& s : info.slots)
            if (s.is_global)
                return true;
        return false;
    }

    static std::string global_watch_version(const Handler& h)
    {
        return std::string(h.watched_global->name) + "::" +
               h.watched_global->props[(size_t)h.watched_global_prop].name + "_version()";
    }

    // Every Component.onCompleted (or onDestruction) the component has, on any
    // element, called in the order they were written.
    static std::string lifecycle_calls(const Info& info, HandlerKind kind, const std::string& in)
    {
        std::string out;
        for (const Element* e : info.elements)
            if (!e->owning_repeat)
                for (const Handler& h : e->handlers)
                    if (h.kind == kind)
                        out += in + "h" + std::to_string(h.index) + "_(this);\n";
        return out;
    }

    // A Settings whose category is not a literal: its
    // properties load at completion, under a key made from the category then.
    static bool late_persist(const Component& c)
    {
        for (const PropDecl& p : c.props)
            if (p.persist && (!p.persist_cat.empty() || p.is_alias))
                return true;
        return false;
    }

    static std::string persist_key_expr(const Component& c, const PropDecl& p)
    {
        // The key is what the file wrote (a Settings category may hold a quote
        // or a backslash): escaped as every other literal is.
        if (p.persist_cat.empty())
            return cxx_string(p.persist_key.empty() ? c.name + "." + p.name : p.persist_key);
        const std::string cat = p.persist_cat + "_";
        return "(" + cat + ".empty() ? std::string(" + cxx_string(p.persist_key) + ") : " + cat +
               " + " + cxx_string("/" + p.persist_key) + ").c_str()";
    }

    static std::string late_persist_loads(const Component& c, const std::string& in)
    {
        if (!late_persist(c))
            return "";
        std::string out;
        for (const PropDecl& p : c.props)
        {
            if (!p.persist || (p.persist_cat.empty() && !p.is_alias))
                continue;
            if (p.is_alias)
            {
                // Through the alias: what it aliases takes the saved value,
                // read the way the watcher stores it -- a list, struct or
                // enum as JSON text (dilc review 2026-11-04h: the text was
                // handed to the setter as it was, which did not compile).
                const std::string get = "this->" + p.name + "()";   // `c` is the frame's here
                out += in + "{ " + cxx_type(p.type) + " dil_v_ = " + get + "; " +
                       persist_load(p.type, persist_key_expr(c, p), "dil_v_") + " set_" + p.name +
                       "(dil_v_); }\n" + in + "dil_saved_" + p.name + "_ = " + get + ";\n";
                continue;
            }
            const std::string mem = p.name + "_";
            out += in + persist_load(p.type, persist_key_expr(c, p), mem) + "\n" +
                   in + "dil_saved_" + mem + " = " + mem + ";\n";
        }
        return out + in + "dil_settings_loaded_ = true;\n";
    }

    static const Handler* lifecycle_handler(const Info& info, HandlerKind kind)
    {
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
                if (h.kind == kind)
                    return &h;
        return nullptr;
    }

    // What follows a polled value changing: each `on<Prop>Changed` hung on the
    // slot, in the order they were written, once the new value is the one they
    // read. One that is a start or an end -- onDragStarted -- runs on one way
    // of the flag only.
    // A `<=>` on an instance's property is the binding `w: o` and a watch on
    // `w` writing `o`. The watch is for what changes `w` inside the instance;
    // the value the binding gave it is not such a change, and writing it back
    // undid a newer value of `o` that had not come round yet: with three
    // linked in a row and both ends changed in one frame, two values went
    // round for good (dilc review 2026-11-12c). So the binding notes what it
    // gave (dil_pushed<h>_) and the watch passes over exactly that, once.
    // Only where the watch compares the value itself: not a list's revision.
    static bool link_pushed(const Slot& s)
    {
        return s.is_poll && !s.through_base && s.poll_prop && !s.poll_spec &&
               s.poll_prop->type.kind != TypeKind::List;
    }

    static const Handler* link_watch_handler(const Info& info, int hi)
    {
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
                if (h.index == hi)
                    return h.link_watch ? &h : nullptr;
        return nullptr;
    }

    // The watch of the link `a` is one side of, on `e`, and the slot polling for it.
    static const Handler* link_watch_of(const Info& info, const Element& e, const Assignment& a,
                                        const Slot** slot)
    {
        if (!a.twoway || !a.inst_prop)
            return nullptr;
        for (const Handler& h : e.handlers)
        {
            if (!h.link_watch || h.inst_prop != a.inst_prop)
                continue;
            for (const Slot& s : info.slots)
                if (s.elem == &e && link_pushed(s) && s.poll_prop == a.inst_prop)
                    for (int hi : s.changed_handlers)
                        if (hi == h.index)
                        {
                            *slot = &s;
                            return &h;
                        }
        }
        return nullptr;
    }

    void link_pushed_members(std::ostringstream& o, const Info& info, const Slot& s,
                             const char* indent) const
    {
        if (!link_pushed(s))
            return;
        for (int hi : s.changed_handlers)
            if (link_watch_handler(info, hi))
                o << indent << poll_ctype(s) << " dil_pushed" << hi << "_{};   // what the link's "
                     "binding last gave " << s.elem->var << "." << s.poll_prop->name << "\n"
                  << indent << "bool dil_pushed" << hi << "_on_ = false;\n";
    }

    static void changed_calls(std::ostringstream& o, const Info& info, const Slot& s,
                              const std::string& got = std::string())
    {
        for (int hi : s.changed_handlers)
        {
            int edge = 0;
            for (const Element* e : info.elements)
                for (const Handler& h : e->handlers)
                    if (h.index == hi)
                        edge = h.edge;
            if (!got.empty() && link_pushed(s) && link_watch_handler(info, hi))
                o << "        {\n"
                     "            const bool dil_mine_ = dil_pushed" << hi << "_on_ && " << got
                  << " == dil_pushed" << hi << "_;\n"
                     "            dil_pushed" << hi << "_on_ = false;\n"
                     "            if (!dil_mine_)\n"
                     "                h" << hi << "_(this);\n"
                     "        }\n";
            else if (edge == 0 || !s.is_poll)
                o << "        h" << hi << "_(this);\n";
            else
                o << "        if (" << (edge > 0 ? "" : "!") << poll_seen(s) << ")\n"
                     "            h" << hi << "_(this);\n";
        }
    }

    static const Assignment* assignment_of(const Element& e, const std::string& name)
    {
        for (const Assignment& a : e.props)
            if (a.name == name)
                return &a;
        return nullptr;
    }

    // The assignment that writes a particular field, whichever of its names was
    // used: `border.color` and `borderColor` are the same field.
    static const Assignment* assignment_for(const Element& e, const PropSpec* spec)
    {
        // Each spelling is its own table row, so the rows themselves are not
        // compared: what they write is (dilc review 2026-11-04h).
        for (const Assignment& a : e.props)
            if (a.spec == spec || (a.spec && spec && a.spec->sink == spec->sink &&
                                   std::string(a.spec->field) == spec->field))
                return &a;
        return nullptr;
    }

    static bool any_alias(const Info& info)
    {
        for (const PropDecl& p : info.comp->props)
            if (p.is_alias)
                return true;
        return false;
    }

    // What an alias reads, as an expression in a plain accessor: no frame, so
    // lengths are converted with the scale of the last frame drawn.
    // What an alias gives back. A heavy value is handed over by reference,
    // except where it is read through an accessor -- an editor's selectedText
    // -- which builds its answer and returns it: a reference would dangle.
    std::string alias_ret(const PropDecl& p) const
    {
        if (!type_is_heavy(p.type))
            return cxx_type(p.type);
        // Through an instance's property: what that one gives back, since an
        // alias of an alias of an accessor (a dialog's `text` through a
        // TextField's `text` through the editor's text()) builds its answer
        // too, and a reference to it would dangle just the same.
        if (p.alias_inst)
            return p.alias_inst->is_alias ? alias_ret(*p.alias_inst)
                                          : "const " + cxx_type(p.type) + "&";
        const std::string f    = p.alias_spec ? p.alias_spec->field : "";
        const bool        call = f.size() > 2 && f.compare(f.size() - 2, 2, "()") == 0;
        // An enum read as its word is made on the spot (dilc review 2026-10-21c #1).
        // ...and so is an effect's colour, kept as 32 bits (Sink::FxColor).
        const bool by_value = (!p.alias_geom && call) ||
                              (p.alias_spec && enum_family(p.alias_spec->sink)) ||
                              (p.alias_spec && p.alias_spec->sink == Sink::FxColor);
        return by_value ? cxx_type(p.type) : "const " + cxx_type(p.type) + "&";
    }

    // A side's padding or margin (leftPadding, anchors.topMargin,
    // Layout.rightMargin) that was never given holds dil::kUnsetMargin and
    // stands for the one all four sides have: read, it is that one -- the
    // answer -- where the marker itself, -1e30, came out (review 2026-11-14c).
    // Empty for any other property; in pixels.
    static std::string side_read(const std::string& item, const PropSpec& sp)
    {
        if (sp.sink != Sink::Field || sp.type != TypeKind::Real || !sp.field)
            return std::string();
        const std::string f = sp.field;
        for (const char* side : { "left_", "right_", "top_", "bottom_" })
            for (const char* what : { "padding", "margin" })
            {
                const std::string tail = std::string(side) + what;
                if (f.size() < tail.size() || f.compare(f.size() - tail.size(), tail.size(), tail) != 0)
                    continue;
                const size_t at = f.size() - tail.size();
                if (at != 0 && f[at - 1] != '>')
                    continue;
                const std::string v   = item + "." + f;
                const std::string all = item + "." + f.substr(0, at) + (what[0] == 'p' ? "padding" : "margins");
                return "(" + v + " > dil::kUnsetMargin ? " + v + " : " + all + ")";
            }
        return std::string();
    }

    // What a read of an element's property answers with when that is not its
    // field: the same translations sema's member read makes (Drag.active,
    // Layout.fillWidth/fillHeight, LayoutMirroring.enabled). An alias's getter
    // returned the field: `drag`, a pointer, was true for good, and the
    // other two are numbers that are -1 while nothing was written -- true
    // again (review 2026-11-14c).
    static const char* special_read(const PropSpec& sp)
    {
        if (sp.sink == Sink::DragActive)
            return "drag_attached_active()";
        const std::string n = sp.name ? sp.name : "";
        if (n == "Layout.fillWidth")
            return "layout_fill_w()";
        if (n == "Layout.fillHeight")
            return "layout_fill_h()";
        if (n == "LayoutMirroring.enabled")
            return "mirrored()";
        return nullptr;
    }

    std::string alias_read(const PropDecl& p) const
    {
        const Element& on = *p.alias_elem;

        // A grouped property is written with a dot and is one flat
        // property underneath, so the alias reads it by the name it has.
        if (p.alias_inst)
            return on.var + "." + p.alias_inst->name + "()";

        if (p.alias_geom == 'o')
            return "dil_to_dp_(" + on.var + ".offset())";

        if (p.alias_geom)
        {
            const std::string f = element_item(on, "") + ".frame";
            const Element*    parent = on.parent;
            switch (p.alias_geom)
            {
            case 'w': return "dil_to_dp_(" + f + ".w)";
            case 'h': return "dil_to_dp_(" + f + ".h)";
            case 'x': return "dil_to_dp_(" + f + ".x - " +
                             (parent ? element_item(*parent, "") + ".frame.x"
                                     : std::string("last_bounds_.x")) + ")";
            default:  return "dil_to_dp_(" + f + ".y - " +
                             (parent ? element_item(*parent, "") + ".frame.y"
                                     : std::string("last_bounds_.y")) + ")";
            }
        }

        // An Image's source is behind a getter; an enum reads as its word, as
        // the property read directly does (dilc review 2026-10-21c #1).
        if (p.alias_spec->sink == Sink::ImageSrc)
            return on.var + ".source()";
        if (const char* get = special_read(*p.alias_spec))
            return element_item(on, "") + "." + get;
        // How big a Flickable's content is, as a read of it says (Ref::Scroll):
        // the field holds what was written, -1 when nothing was.
        if (p.alias_spec->sink == Sink::Field && is_flick_kind(on.kind) && p.alias_spec->field)
        {
            const std::string f = p.alias_spec->field;
            if (f == "content_width" || f == "content_height")
                return "dil_to_dp_(" + on.var + ".content_size()." + (f == "content_width" ? "w" : "h") + ")";
        }
        {
            const std::string side = side_read(element_item(on, ""), *p.alias_spec);
            if (!side.empty())
                return "dil_to_dp_(" + side + ")";
        }
        const std::string f = element_item(on, "") + "." + p.alias_spec->field;
        if (const EnumFamily* fam = enum_family(p.alias_spec->sink))
            return "std::string(" + std::string(fam->fn) + "word_(" + enum_use(p.alias_spec->sink, f) + "))";
        // An effect's colour is 32 bits in the node: `property alias tint:
        // box.layer.color` returned them where a dil::Color was wanted (C2440).
        if (p.alias_spec->sink == Sink::FxColor)
            return "dil::Color(" + f + ")";
        return p.alias_spec->length ? "dil_to_dp_(" + f + ")" : f;
    }

    static std::string element_name_of(const Element& e)
    {
        return e.id.empty() ? e.kind : e.id;
    }

    // A block whose copies follow a model's notices rather than a count.
    static bool follows_model(const Element& rep)
    {
        return rep.model_kind == 'm' || rep.model_kind == 'l' || rep.model_kind == 'v';
    }

    static bool uses_models(const Info& info)
    {
        for (const PropDecl& p : info.comp->props)
            if (p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table || p.type.kind == TypeKind::Tree)
                return true;
        for (const Element* e : info.elements)
            if ((e->kind == "ListModel" && e->row_struct) || e->kind == "SortFilterModel" ||
                e->kind == "DelegateModel" || e->kind == "TreeRows")
                return true;
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }

    static bool any_follower(const Info& info)
    {
        for (const Element* rep : info.repeats)
            if (follows_model(*rep))
                return true;
        return false;
    }

    // Whether a copy of `scope` holds a container something is
    // created into, and so a list of its own. The component always has one.
    static bool any_creatable(const Info& info)
    {
        for (const Element* r : info.repeats)
            if (!r->creatable.empty())
                return true;
        return false;
    }

    static bool scope_creates(const Info& info, const Element* scope)
    {
        for (const Element* el : elements_in(info, scope))
            if (el->create_target && el->owning_repeat == scope)
                return true;
        return false;
    }

    // The revision each container a binding reads the created children of was
    // last seen at, as members of the scope holding it.
    static void created_seen(std::ostringstream& o, const Info& info, const Element* scope,
                             const char* in)
    {
        for (const Slot& s : slots_owned(info, scope))
            if (s.is_created && s.elem->owning_repeat == scope)
                o << in << "uint32_t        seen_created_" << s.elem->var
                  << " = 0;   // what was created into it, as a binding last saw it\n";
    }

    // Each of those containers whose created children changed dirties what
    // reads them.
    static void created_polls(std::ostringstream& o, const Info& info, const Element* scope,
                              const char* moved)
    {
        const std::string g = info.comp->name + "_g";
        for (const Slot& s : slots_owned(info, scope))
        {
            if (!s.is_created || s.elem->owning_repeat != scope)
                continue;
            const std::string seen = "seen_created_" + s.elem->var;
            const std::string rev  = "dil_created_.revision(&" + element_item(*s.elem, "") + ")";
            o << "    if (" << rev << " != " << seen << ")\n    {\n"
                 "        " << seen << " = " << rev << ";\n"
                 "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
        }
    }

    // Which block a slot is evaluated in: a block's index and rows are its
    // copies'; its count is whatever holds it.
    static const Element* slot_block(const Slot& s)
    {
        if (!s.elem)
            return nullptr;
        if (s.is_index || s.is_row)
            return s.elem;
        return s.elem->owning_repeat;
    }

    // What a slot a copy dirties by itself -- its row changing -- dirties in
    // one scope around it: the part of its mask that scope evaluates. Empty
    // when nothing there reads what it changes.
    static std::vector<uint64_t> outer_part(const Info& info, int slot, const Element* scope)
    {
        std::vector<uint64_t> m((size_t)info.words, 0ull);
        bool any = false;
        for (const Slot& s : info.slots)
        {
            const uint64_t bit = 1ull << (s.index & 63);
            if (!(info.masks[(size_t)slot][(size_t)(s.index >> 6)] & bit) || slot_block(s) != scope)
                continue;
            m[(size_t)(s.index >> 6)] |= bit;
            any = true;
        }
        if (!any)
            m.clear();
        return m;
    }

    // A slot a copy can dirty by itself: its row, its own property, or one of
    // its elements' properties a handler writes.
    static bool copy_writes(const Slot& s)
    {
        return slot_block(s) && (s.is_row || s.is_block_prop || s.source || s.breakable);
    }

    // What writing such a slot from `copy` -- "", "self." -- dirties in the
    // scopes around the copy, as statements.
    std::string exports_of(const Info& info, int slot, const std::string& copy) const
    {
        const Slot& s = info.slots[(size_t)slot];
        if (!copy_writes(s))
            return std::string();
        const std::string                 g      = info.comp->name + "_g";
        const std::vector<const Element*> around = scopes_around(*slot_block(s));
        std::string                       out;
        for (size_t k = 0; k < around.size(); ++k)
            if (!outer_part(info, slot, around[k]).empty())
                out += " " + copy + path_up(k, around[k]) + "dirty_.or_mask(" + g + "::kX" +
                       std::to_string(slot) + "_" + std::to_string(k) + ");";
        return out;
    }

    static std::string row_type_cxx(const Element& rep)
    {
        return cxx_type(rep.row_type);
    }

    // Whether a container has a block among its children -- not an
    // Instantiator's, whose copies are nobody's children.
    static bool has_repeat(const Element& e)
    {
        for (const ElementPtr& ch : e.children)
            if (ch->repeat && !ch->detached)
                return true;
        return false;
    }

    // A block's own handlers -- onItemAdded and onItemRemoved, or an
    // Instantiator's onObjectAdded and onObjectRemoved -- by which they are.
    // A handle to one copy of a block, `ptr`: the component instance it makes,
    // or the copy itself.
    static std::string copy_handle(const Element& blk, const std::string& ptr)
    {
        const Element* root = blk.children.empty() ? nullptr : blk.children[0].get();
        if (root && root->instance_of)
            return ptr + "->" + root->var + ".dil_handle_()";
        return ptr + "->dil_handle_()";
    }

    static const Handler* block_handler_of(const Element& rep, bool added)
    {
        for (const Handler& h : rep.handlers)
        {
            const bool a = h.name == "onItemAdded" || h.name == "onObjectAdded";
            const bool r = h.name == "onItemRemoved" || h.name == "onObjectRemoved";
            if ((added && a) || (!added && r))
                return &h;
        }
        return nullptr;
    }

    static bool block_events(const Element& rep)
    {
        return block_handler_of(rep, true) || block_handler_of(rep, false);
    }

    // Whether a scope, or a copy inside it, holds an Instantiator's copies,
    // which nothing but the scope ticks.
    static bool ticks_detached(const Info& info, const Element* scope)
    {
        for (const Element* rep : blocks_in(info, scope))
            if ((rep->detached && !rep->in_view && !rep->view_section && !rep->feed_inst) ||
                ticks_detached(info, rep))
                return true;
        return false;
    }

    // Blocks whose copies live in `scope`: the component's own when it is null,
    // and otherwise those written inside a copy of `scope`.
    static const std::vector<const Element*>& blocks_in(const Info& info, const Element* scope)
    {
        return in_scope(scoped(info).blocks, scope);
    }

    static std::string rep_cls(const Element& rep)
    {
        return "Rep" + std::to_string(rep.repeat_index);
    }

    static std::string rep_vec(const Element& rep)
    {
        return "rep" + std::to_string(rep.repeat_index) + "_";
    }

    // The class a scope's code belongs to.
    static std::string scope_cls(const Info& info, const Element* scope)
    {
        return scope ? info.comp->name + "::" + rep_cls(*scope) : info.comp->name;
    }

    static bool follows_in(const Info& info, const Element* scope)
    {
        for (const Element* rep : blocks_in(info, scope))
            if (follows_model(*rep))
                return true;
        return false;
    }

    // The containers in a scope with a block among their children.
    static const std::vector<const Element*>& holders_in(const Info& info, const Element* scope)
    {
        return in_scope(scoped(info).holders, scope);
    }

    // What a copy of `rep` is made with: the component, the copy it is inside,
    // and its index.
    static std::string make_args(const Element& rep, const std::string& at)
    {
        return rep.owning_repeat ? "o_, this, " + at : "this, " + at;
    }

    // The scopes around a block, innermost first, ending with the component
    // (null), and the path from one of its copies to each.
    static std::vector<const Element*> scopes_around(const Element& rep)
    {
        std::vector<const Element*> out;
        for (const Element* sc = rep.owning_repeat;; sc = sc->owning_repeat)
        {
            out.push_back(sc);
            if (!sc)
                break;
        }
        return out;
    }

    static std::string path_up(size_t depth, const Element* scope)
    {
        if (!scope)
            return "o_->";
        std::string p;
        for (size_t i = 0; i <= depth; ++i)
            p += "dil_up_->";
        return p;
    }

    // What a scope holds for the blocks inside it: their copies; for one that
    // follows a model, its queue and its rows; the functions that change how
    // many copies there are; and those that refill a container holding one.
    void block_members(std::ostringstream& o, const Info& info, const Element* scope,
                       const std::string& ind) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            const std::string n = std::to_string(rep->repeat_index);
            o << ind << "dil::Copies<" << rep_cls(*rep) << "> " << rep_vec(*rep) << ";   // "
              << block_name(*rep) << "\n";
            if (follows_model(*rep))
            {
                o << ind << "dil::ModelQueue rep" << n << "_q_{ &dil_wake_ };   // a notice marks this scope\n";
                if (rep->model_kind == 'v')
                    o << ind << "dil::VecModel<" << row_type_cxx(*rep) << "> rep" << n << "_own_;\n";
                // `T const&`, not `const T&`: a row that is a pointer (a
                // list<Window>'s dil::Item*) is itself the const one.
                if (rep->table_cells)
                    o << ind << row_type_cxx(*rep) << " const& dil_cell" << n << "_(int r, int c) const\n"
                      << ind << "{\n"
                      << ind << "    return dil::cell_at(static_cast<const dil::TableModel<" << row_type_cxx(*rep)
                      << ">*>(rep" << n << "_q_.model()), r, c);\n"
                      << ind << "}\n";
                else
                    o << ind << row_type_cxx(*rep) << " const& dil_row" << n << "_(int i) const\n"
                      << ind << "{\n"
                      << ind << "    return dil::row_at(static_cast<const dil::Model<" << row_type_cxx(*rep)
                      << ">*>(rep" << n << "_q_.model()), i);\n"
                      << ind << "}\n";
                o << ind << "void dil_rep" << n << "_apply_();\n";
            }
            else
            {
                o << ind << "void dil_rep" << n << "_resize_(int n, int from);\n";
                if (rep->in_view)
                    o << ind << "int dil_rep" << n << "_n_ = 0;   // how many rows the view has\n";
                if (rep->in_view && rep->model_kind == 'r')
                    o << ind << "int dil_rep" << n << "_from_ = 0;   // the number of its first row\n";
            }
            if (rep->view_section)
                o << ind << "static void* dil_sec" << n
                  << "_make_(void* s_, const std::string& text_, const dil::Ctx* c_);\n"
                  << ind << "static void dil_sec" << n << "_drop_(void* s_, void* r_);\n"
                  << ind << "static dil::Item* dil_sec" << n << "_item_(void* r_);\n"
                  << ind << "static void dil_sec" << n << "_text_(void* r_, const std::string& text_);\n";
            if (rep->in_view && rep->parent && !rep->parent->section_role.empty() && follows_model(*rep))
                o << ind << "static std::string dil_label" << n << "_(void* s_, int row_);\n";
            if (rep->in_view && rep->path_place_slot >= 0)
                o << ind << "static void dil_view" << n << "_placed_(void* r_, const dil::Ctx* c_);\n";
            if (rep->in_view && view_event(*rep, "onAdd"))
                o << ind << "static void dil_view" << n << "_added_(void* r_);\n";
            if (rep->in_view && view_event(*rep, "onRemove"))
                o << ind << "static void dil_view" << n << "_removing_(void* r_);\n";
            if (rep->in_view && view_reuses(*rep))
            {
                o << ind << "dil::Copies<" << rep_cls(*rep) << "> " << rep_vec(*rep)
                  << "parked_;   // reuseItems: copies set aside\n"
                  << ind << "static void dil_view" << n << "_pooled_(void* s_, void* r_);\n";
                if (!table_block(*rep))
                    o << ind << "static void dil_view" << n
                      << "_reused_(void* s_, void* r_, int row_, const dil::Ctx* c_);\n";
            }
            if (table_block(*rep))
            {
                o << ind << "static int dil_table" << n << "_rows_(void* s_);\n"
                  << ind << "static int dil_table" << n << "_columns_(void* s_);\n"
                  << ind << "static void* dil_table" << n << "_make_(void* s_, int row_, int col_, const dil::Ctx* c_);\n"
                  << ind << "static void dil_table" << n << "_index_(void* r_, int row_, int col_);\n"
                  << ind << "static void dil_table" << n
                  << "_reused_(void* s_, void* r_, int row_, int col_, const dil::Ctx* c_);\n"
                  << ind << "static void dil_view" << n << "_drop_(void* s_, void* r_);\n"
                  << ind << "static dil::Item* dil_view" << n << "_item_(void* r_);\n"
                  << (follows_model(*rep) ? ind + "static void dil_view" + n +
                                                "_changed_(void* r_, uint64_t fields_);\n"
                                          : std::string());
                if (rep->edit_elem)
                    o << ind << "static int dil_table" << n << "_editor_(void* r_, bool take_);\n"
                      << ind << "static void dil_table" << n << "_commit_(void* r_);\n";
                if (rep->parent->col_provider)
                    o << ind << "static float dil_table" << n << "_colw_(void* s_, int i_, const dil::Ctx* c_);\n";
                if (rep->parent->row_provider)
                    o << ind << "static float dil_table" << n << "_rowh_(void* s_, int i_, const dil::Ctx* c_);\n";
            }
            else if (rep->in_view)
                o << ind << "static int dil_view" << n << "_count_(void* s_);\n"
                  << ind << "static void* dil_view" << n << "_make_(void* s_, int row_, const dil::Ctx* c_);\n"
                  << ind << "static void dil_view" << n << "_drop_(void* s_, void* r_);\n"
                  << ind << "static dil::Item* dil_view" << n << "_item_(void* r_);\n"
                  << ind << "static void dil_view" << n << "_index_(void* r_, int row_);\n"
                  << (follows_model(*rep) ? ind + "static void dil_view" + n +
                                                "_changed_(void* r_, uint64_t fields_);\n"
                                          : std::string());
        }
        if (follows_in(info, scope))
            o << ind << "void dil_models_();   // the changes the models announced, applied\n";
        for (const Element* e : holders_in(info, scope))
        {
            o << ind << "void dil_rebuild_" << e->var << "_();\n";
            if (kind_of_loader(*e))
                o << ind << "void dil_status_" << e->var << "_(bool made);\n";
        }
        for (const Element* rep : blocks_in(info, scope))
        {
            if (block_handler_of(*rep, true))
                o << ind << "std::vector<int> " << rep_vec(*rep) << "added_;   // indexes to announce\n";
            if (block_handler_of(*rep, false))
                o << ind << "std::vector<int> " << rep_vec(*rep) << "removed_;\n";
        }
        if (ticks_detached(info, scope))
            o << ind << "void dil_tick_detached_(const dil::Ctx& c);\n";
    }

    static bool kind_of_loader(const Element& e)
    {
        return !e.instance_of && e.kind == "Loader";
    }

    // The trampolines of the handlers the blocks in a scope have.
    void block_handler_decls(std::ostringstream& o, const Info& info, const Element* scope,
                             const std::string& ind) const
    {
        for (const Element* rep : blocks_in(info, scope))
            for (const Handler& h : rep->handlers)
                o << ind << "static " << handler_ret(h) << " h" << h.index << "_(" << handler_params(h) << ");\n";
    }

    void block_handler_defs(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        const std::string cls  = scope_cls(info, scope);
        const std::string self = scope ? rep_cls(*scope) : info.comp->name;
        for (const Element* rep : blocks_in(info, scope))
            for (const Handler& h : rep->handlers)
            {
                o << "\n" << handler_ret(h) << " " << cls << "::h" << h.index << "_(" << handler_params(h) << ")\n{\n"
                     "    " << self << "& self = *static_cast<" << self << "*>(self_);\n"
                     "    const dil::Ctx& c = *self.ctx_;   // run from a recompute, inside build()\n"
                     "    (void)c;\n"
                  << unused_params(h);
                if (h.is_native)
                {
                    if (!scope)
                        element_refs(o, info, "self.", "");
                    native_body(o, h.native, h.native_line);
                }
                else
                {
                    const Ek at = scope ? Ek{ "self.", false, "self.o_->", scope } : Ek{ "self.", false };
                    stop_returns_value_ = handler_ret(h) != "void";
                    block(o, h.body.stmts, h.body, at, info, 1);
                    dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                    stop_returns_value_ = false;
                }
                o << "}\n";
            }
    }

    // Runs what the blocks in a scope have to announce: copies removed, then
    // copies added, each with its index. Says whether anything ran.
    void block_events_run(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        // A ListView's onAdd and onRemove, and the removals its transitions play.
        for (const Element* rep : blocks_in(info, scope))
            if (rep->in_view && rep->parent &&
                (view_event(*rep, "onAdd") || view_event(*rep, "onRemove") ||
                 rep->parent->motion_slot >= 0))
                o << "    if (" << rep->parent->var << ".run_events())\n        dil_ran_ = true;\n";
        for (const Element* rep : blocks_in(info, scope))
        {
            for (bool added : { false, true })
            {
                const Handler* h = block_handler_of(*rep, added);
                if (!h)
                    continue;
                const std::string v = rep_vec(*rep) + (added ? "added_" : "removed_");
                std::string item;
                if (h->signal_of && h->signal_of->params.size() > 1)
                {
                    // What was added, if it is still there.
                    const std::string t = cxx_type(h->signal_of->params[1].type);
                    item = ", (size_t)dil_at_ < " + rep_vec(*rep) + ".size() ? " + t + "(" +
                           copy_handle(*rep, rep_vec(*rep) + "[(size_t)dil_at_]") + ") : " + t + "()";
                }
                o << "    if (!" << v << ".empty())\n    {\n"
                     "        const std::vector<int> dil_due_ = std::move(" << v << ");\n"
                     "        " << v << ".clear();\n"
                     "        for (int dil_at_ : dil_due_)\n"
                     "            h" << h->index << "_(this, dil_at_" << item << ");\n"
                     "        dil_ran_ = true;\n    }\n";
            }
        }
    }

    // One statement for every copy of every block in a scope.
    void each_copy(std::ostringstream& o, const Info& info, const Element* scope,
                   const std::string& stmt, bool animated_only = false) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            if (animated_only && !rep_has_anim(info, rep))
                continue;
            o << "    for (auto* dil_r_ : " << rep_vec(*rep) << ")\n        " << stmt << "\n";
        }
    }

    // Each block's copies flushed. A copy that needs layout needs its screen
    // laid out again -- unless a view holds it, which places it: then the view
    // places its content again, in this frame's tick.
    // The dirty bits handed to each block's copies, when they touch what the
    // copies evaluate. Copies a reusing view has parked get them too: they are
    // not flushed while parked, but they keep the bits for when they come
    // back. Without that, a copy parked across a change -- the view getting
    // wider -- came back with the old values (a row a few pixels wide).
    void each_copy_share(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        const std::string g = info.comp->name + "_g";
        for (const Element* rep : blocks_in(info, scope))
        {
            // Only the bits its copies evaluate: the rest (this scope's own
            // layout slots, say) would mark a copy's layout for nothing
            // (dilc review 2026-10-19 I1).
            const std::string k = g + "::kCopy" + std::to_string(rep->repeat_index);
            o << "    if (dirty_.intersects(" << k << "))\n"
                 "    {\n"
                 "        uint64_t dil_s0_[" << info.words << "];\n"
                 "        for (int dil_k0_ = 0; dil_k0_ < " << info.words << "; ++dil_k0_)\n"
                 "            dil_s0_[dil_k0_] = dirty_.w[dil_k0_] & " << k << "[dil_k0_];\n"
                 "        for (auto* dil_r_ : " << rep_vec(*rep) << ")\n"
                 "            dil_r_->dirty_.or_mask(dil_s0_);\n";
            if (rep->in_view && view_reuses(*rep))
                o << "        for (auto* dil_r_ : " << rep_vec(*rep) << "parked_)\n"
                     "            dil_r_->dirty_.or_mask(dil_s0_);\n";
            o << "    }\n";
        }
    }

    // Whether `el`'s implicit size is one the generated code looks at again
    // (Info::measure_watch).
    static bool measure_watched(const Info* info, const Element* el)
    {
        if (!info || !el)
            return false;
        for (const Info::MeasureWatch& w : info->measure_watch)
            if (w.elem == el)
                return true;
        return false;
    }

    static bool measures_in(const Info& info, const Element* scope)
    {
        for (const Info::MeasureWatch& w : info.measure_watch)
            if (w.elem->owning_repeat == scope)
                return true;
        return false;
    }

    // What each watched read of this class last saw. Mutable: a function a
    // binding calls reads a size from a const member.
    void measure_decls(std::ostringstream& o, const Info& info, const Element* scope, const std::string& in) const
    {
        if (!measures_in(info, scope))
            return;
        for (const Info::MeasureWatch& w : info.measure_watch)
        {
            if (w.elem->owning_repeat != scope)
                continue;
            o << in << "mutable dil::Size dil_meas_" << w.elem->var << "{ -1.0f, -1.0f };   // its implicit size, as last read\n";
            if (w.elem->instance_of)
                o << in << "mutable dil::Size dil_own_" << w.elem->var << "{ -1.0f, -1.0f };   // ...and its own (dil::own_size)\n";
        }
        o << in << "uint8_t dil_meas_depth_ = 0;\n";
    }

    // In dil_flush_, before the classes this one holds are flushed...
    void measure_checks_open(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        if (!measures_in(info, scope))
            return;
        o << "    const bool dil_own_need_ = dil_need_;\n"
             "    dil_need_ = false;\n";
    }

    // ...and after: when one of them was laid out anew, what a slot here
    // measured across them may have been their sizes of before this flush
    // -- each is flushed after this class, at every level. Measured again,
    // and the readers marked and run when it is not what they saw.
    void measure_checks(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        if (!measures_in(info, scope))
            return;
        const std::string g = info.comp->name + "_g";
        o << "    const bool dil_kids_ = dil_need_;\n"
             "    dil_need_ = dil_need_ || dil_own_need_;\n"
             "    // What was measured across the classes flushed just now, measured\n"
             "    // again: they have this update's sizes only now.\n"
             "    if (dil_kids_)\n    {\n"
             "        bool dil_re_ = false;\n";
        for (const Info::MeasureWatch& w : info.measure_watch)
        {
            if (w.elem->owning_repeat != scope)
                continue;
            const std::string it = element_item(*w.elem, "");
            std::string       marks;
            for (int r : w.readers)
                marks += "                dirty_.or_sparse(" + g + "::kMasks[" + g + "::" +
                         slot_id(info.slots[(size_t)r]) + "]);\n";
            o << "        {\n"
                 "            const dil::Size dil_s0_ = " << it << ".implicit_size(c);\n"
                 "            if (dil_meas_" << w.elem->var << ".w >= 0.0f && dil_s0_ != dil_meas_" << w.elem->var << ")\n"
                 "            {\n"
                 "                dil_meas_" << w.elem->var << " = dil_s0_;\n"
              << marks <<
                 "                dil_re_ = true;\n"
                 "            }\n";
            if (w.elem->instance_of)
                o << "            const dil::Size dil_o_{ dil_own_" << w.elem->var << ".w < 0.0f ? -1.0f : dil::own_size(" << it << ", c, false),\n"
                     "                                    dil_own_" << w.elem->var << ".h < 0.0f ? -1.0f : dil::own_size(" << it << ", c, true) };\n"
                     "            if (dil_o_ != dil_own_" << w.elem->var << ")\n"
                     "            {\n"
                     "                dil_own_" << w.elem->var << " = dil_o_;\n"
                  << marks <<
                     "                dil_re_ = true;\n"
                     "            }\n";
            o << "        }\n";
        }
        o << "        if (dil_re_ && dil_meas_depth_ < 8)\n        {\n"
             "            ++dil_meas_depth_;\n"
             "            if (dil_flush_(c, level))\n                dil_need_ = true;\n"
             "            --dil_meas_depth_;\n"
             "        }\n    }\n";
    }

    void each_copy_flush(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            o << "    for (auto* dil_r_ : " << rep_vec(*rep) << ")\n        if (dil_r_->dil_flush_if_(c, level))\n";
            if ((rep->in_view || rep->view_section) && rep->parent)
                o << "            " << rep->parent->var << ".copies_changed();\n";
            else
                o << "            dil_need_ = true;\n";
        }
    }

    // A repeated block's copies. Each is an object of its own holding that
    // block's elements and its own copy of the component's dirty bits -- the
    // same slot table, so the masks dilc computed are shared rather than
    // duplicated -- and the copies of the blocks written inside it. The classes
    // are nested in the component, which is what lets their bindings read its
    // private state through `o_`; a copy of a block inside another block also
    // reaches the copy it is in through `dil_up_`.
    void repeat_classes(std::ostringstream& o, const Info& info) const
    {
        if (info.repeats.empty())
            return;
        // Public, as their declarations at the top of the class are: a handle
        // to a copy of an inline Component names its class.
        o << "\npublic:\n";

        // Innermost first: a copy holds the copies inside it by value.
        std::vector<const Element*>                order;
        std::function<void(const Element*)> visit = [&](const Element* scope) {
            for (const Element* rep : blocks_in(info, scope))
            {
                visit(rep);
                order.push_back(rep);
            }
        };
        visit(nullptr);
        for (const Element* rep : order)
            rep_class(o, info, *rep);
    }

    void rep_class(std::ostringstream& o, const Info& info, const Element& blk) const
    {
        const Component&  c    = *info.comp;
        const Element*    rep  = &blk;
        const std::string cls  = rep_cls(blk);
        const Element*    root = blk.children[0].get();
        const std::string up   = blk.owning_repeat ? rep_cls(*blk.owning_repeat) : std::string();

        o << "\n    // one copy of " << block_name(blk) << "\n"
             "    class " << cls << " final : public dil::Instance\n    {\n    public:\n"
             "        " << cls << "(" << c.name << "* o, " << (up.empty() ? "" : up + "* up, ")
          << "int i);\n"
             "        void dil_attach_(const dil::Ctx* c) override;\n"
             "        void dil_sync_(const dil::Ctx& c) override;\n"
             "        void dil_run_changed_(const dil::Ctx& c) override;\n"
             "        bool dil_run_later_(const dil::Ctx& c) override;\n"
             "        bool dil_flush_(const dil::Ctx& c, int level) override;\n"
             "        void dil_flush_new_(const dil::Ctx& c);\n"
          << copy_awake_decl(info, rep) <<
             "        bool dil_poll_scroll_() override;\n"
             "        bool dil_geo_moved_() override;\n"
             "        bool dil_pending_() const override;\n"
             "        bool dil_watch_due_() const override;\n"
             "        static const void* dil_type_id_() { static const char k_ = 0; return &k_; }\n"
             "        const void* dil_type_() const override { return dil_type_id_(); }\n"
             "        dil::Item& dil_item_() override { return item(); }\n"
          << (view_reuses(blk) ? "        void dil_pooled_();\n        void dil_reused_(bool reload);\n" : "")
          << (blk.edit_elem ? "        void dil_commit_();                // TableView.onCommit\n"
                              "        int dil_editor_focus_(bool take);  // the edit delegate's focus\n"
                            : "")
          << ((view_event(blk, "onAdd") || view_event(blk, "onRemove"))
                  ? "        void dil_view_event_(int which);   // 0 onAdd, 1 onRemove\n" : "") <<
             "        const char* dil_type_name_() const override { return " << cxx_string(block_name(blk)) << "; }\n"
             "        void dil_share_dirty_(const uint64_t* dil_w_) override { dirty_.or_mask(dil_w_); }\n"
             "        void dil_set_index_(int i);\n"
             "        void dil_unlink_();   // parked: its links and its inner copies' detached\n"
             "        void dil_relink_();   // ...and attached again on reuse\n";
        if (blk.path_place_slot >= 0)
            o << "        void dil_path_placed_();   // PathView: where it is on the path moved\n";
        for (const SlotDecl& s : c.slots)
            if (s.repeat_block == &blk)
                o << "        void dil_fill_" << s.cxx << "_(dil::Item* it);   // slot " << s.name << "\n";
        if (table_block(blk))
            o << "        void dil_set_cell_(int row, int column);\n"
                 "        int row_ = 0, col_ = 0;   // the cell it shows\n";
        if (follows_model(blk))
            o << "        void dil_row_changed_(uint64_t fields);\n";
        o << "        dil::Item& item() { return " << element_item(*root, "") << "; }\n"
             "\n        " << c.name << "* o_ = nullptr;\n";
        if (!up.empty())
            o << "        " << up << "* dil_up_ = nullptr;   // the copy this one is inside\n";
        o << "        int i_ = 0;\n";
        measure_decls(o, info, &blk, "        ");

        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep && !e->pseudo)
            {
                o << "        " << element_type(*e) << " " << e->var << ";\n";
                o << request_members(*e, "        ");
                o << query_members(*e, "        ");
                if (e->has_anchors)
                    o << "        dil::Anchors " << e->var << "anchors_;\n" << anchor_choice_members(*e, "        ");
                if (e->has_layout)
                    o << "        dil::LayoutAttached " << e->var << "layout_;\n";
                if (e->has_layer)
                    o << "        dil::LayerAttached " << e->var << "layer_;\n";
                if (e->has_drag)
                    o << "        dil::DragAttached " << e->var << "drag_;\n";
                if (e->has_transform)
                    o << "        dil::TransformList " << e->var << "transform_;\n";
                if (e->has_keys)
                    o << "        dil::KeysAttached " << e->var << "keys_;\n";
                if (e->has_keynav)
                    o << "        dil::KeyNavigationAttached " << e->var << "keynav_;\n";
                if (e->has_accessible)
                    o << "        dil::AccessibleAttached " << e->var << "accessible_;\n";
                if (e->has_tip)
                    o << "        dil::TipAttached " << e->var << "tip_;\n";
                if (e->has_piece)
                    o << "        dil::ToolPieceAttached " << e->var << "piece_;\n";
                if (e->paint_cache)
                    o << "        dil::PaintCache " << e->var << "paint_;\n";
            }
        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep)
                for (const Handler& h : e->handlers)
                {
                    if (h.kind == HandlerKind::Clicked)
                        o << "        dil::TapHandler tap" << h.index << "_;   // onClicked\n";
                    if (h.kind == HandlerKind::Signal && h.signal_global)
                        o << "        dil::GlobalSignalLink gsl" << h.index << "_;   // "
                          << h.signal_global->name << "." << h.signal_of->name << "\n";
                    else if (fan_listener(*e, h))
                    {
                        const Element* on = e->conn_target ? e->conn_target : e;
                        o << "        dil::GlobalSignalLink gsl" << h.index << "_;   // "
                          << (on->id.empty() ? on->var : on->id) << "." << h.signal_of->name
                          << ", through its fan\n";
                    }
                    else if (own_listener(*e, h))
                        o << "        dil::GlobalSignalLink gsl" << h.index << "_;   // the component's "
                          << h.signal_of->name << ", through its fan\n";
                }

        // An inline ListModel written inside this block: one per copy, the
        // copy's own member (dilc review pass 2, 2026-10-18).
        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep && e->kind == "ListModel" && e->row_struct)
                o << "        dil::" << (e->list_mutated ? "VecModel<" : "ArrayModel<")
                  << e->row_struct->cxx << "> " << e->var << ";   // ListModel " << e->id
                  << (e->list_mutated ? ", changed by handlers" : ", as written") << "\n";

        // The properties the element it makes declares.
        for (const PropDecl& bp : root->block_props)
        {
            o << "        " << cxx_type(bp.type) << " " << bp.name << "_" << default_init(bp.type) << ";\n";
            const std::string ret = type_is_heavy(bp.type) ? "const " + cxx_type(bp.type) + "&"
                                                           : cxx_type(bp.type);
            o << "        " << ret << " " << bp.name << "() const { return " << bp.name << "_; }\n";
            if (!bp.derived)
                o << "        void set_" << bp.name << "(" << cxx_param(bp.type) << " v);\n"
                     "        void dil_bp_" << bp.name << "_changed_();   // after a write into it\n";
        }

        {
            const auto ws = block_watches(info, rep);
            for (size_t i = 0; i < ws.size(); ++i)
            {
                bool again = false;
                for (size_t j = 0; j < i; ++j)
                    again = again || ws[j].second == ws[i].second;
                if (!again)
                    o << "        " << cxx_type(ws[i].second->type) << " dil_seen_" << ws[i].second->name
                      << "_" << default_init(ws[i].second->type) << ";   // on" << ws[i].second->name
                      << "Changed: as last seen\n"
                         "        bool dil_seen_" << ws[i].second->name << "_ok_ = false;\n";
            }
            for (const Handler* h : block_global_watches(info, rep))
                o << "        uint32_t dil_seen_g" << h->index << "_ = 0;   // " << h->watched_global->name
                  << "." << h->watched_global->props[(size_t)h->watched_global_prop].name
                  << "'s version as last seen (a Connections)\n";
        }

        if (!blocks_in(info, rep).empty())
            o << "\n        // the blocks written inside this one\n";
        fan_decls(o, info, rep, "        ");   // before the copies, which unlink from it as they go
        block_members(o, info, rep, "        ");

        if (rep_has_anim(info, rep))
            o << "        bool dil_step_anims_(const dil::Ctx& c) override;\n";
        for (const AnimInfo& a : info.anims)
            if (a.elem && a.elem->owning_repeat == rep)
                o << "        " << anim_type(a) << " " << a.var << ";\n";

        o << "\n        dil::DirtyBits<" << info.words << "> dirty_{ &dil_wake_ };   // writes mark dil_wake_\n"
             "        dil::LayoutFlag layout_dirty_{ &dil_wake_, true };\n"
             "        const dil::Ctx* ctx_          = nullptr;\n";
        chain_decls(o, info, rep, "        ");
        {
            const size_t nw = geo_watches(info, rep).size();
            for (size_t i = 0; i < nw; ++i)
                o << "        dil::Rect       geo_seen_" << i << "_{};   // see geo_watch_checks()\n";
        }
        if (scope_creates(info, rep))
            o << "        dil::Created    dil_created_;   // what was created into this copy's containers\n"
                 "        uint32_t        seen_created_ = 0;\n"
                 "        const dil::Created* dil_created_list_() const override { return &dil_created_; }\n";
        created_seen(o, info, rep, "        ");
        // See dil_poll_scroll_(): its first look marks every polled reading
        // dirty, whatever the seen_ members below start at.
        o << "        bool            dil_polled_ = false;\n";

        for (const Slot& s : slots_owned(info, rep))
        {
            if (!s.elem || s.elem->owning_repeat != rep)
                continue;
            if (s.is_scroll)
                o << "        float           seen_" << s.elem->var
                  << " = 0.0f;   // last polled scroll offset\n";
            if (s.is_enabled)
                o << "        bool            seen_enabled_" << s.elem->var
                  << " = true;   // last polled effective enabled\n";
            if (s.is_shown)
                o << "        bool            seen_shown_" << s.elem->var
                  << " = true;   // last polled effective visible\n";
            if (s.is_poll)
            {
                o << "        " << poll_ctype(s) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << poll_name(s)
                  << ", as last polled\n";
                link_pushed_members(o, info, s, "        ");
            }
        }
        for (const Slot& s : slots_owned(info, rep))
            if (s.breakable && s.elem && s.elem->owning_repeat == rep)
            {
                o << "        dil::Bits<" << info.words
                  << "> broken_;   // bindings a handler has replaced\n";
                break;
            }

        bool any_handler = false;
        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep)
                for (const Handler& h : e->handlers)
                {
                    if (!any_handler)
                        o << "\n    private:\n";
                    any_handler = true;
                    // (A function override answers its function's type:
                    // `textFromValue:` in a delegate was emitted void.)
                    o << "        static " << handler_ret(h) << " h" << h.index << "_(" << handler_params(h) << ");\n";
                }
        multi_hook_decls(o, multi_hooks(info, rep), "        ");
        fan_fn_decls(o, info, rep, "        ");
        block_handler_decls(o, info, rep, "        ");

        o << "    };\n";
    }

    void component_decl(std::ostringstream& o, const Info& info) const
    {
        cur_info_ = &info;
        const Component& c = *info.comp;

        // A TestCase's generated class derives from dil::test::TestCaseBase
        // instead of dil::Component directly: same interface
        // (build/root/type_info/...), plus the harness's own action/clock
        // methods (dil_test_tap_sel_, ...) the Tc* builtins above compile a
        // call to, using `this->build()`/`this->root()` under the hood --
        // nothing else about a TestCase's own emission differs from any other
        // component's.
        o << "\nclass " << c.name << " final : public "
          << (c.base == "TestCase" ? "dil::test::TestCaseBase" : "dil::Component")
          << "\n{\npublic:\n";
        // The copies' classes, declared first: a copy points at the copy it is
        // inside, and a handle can name one.
        bool any_rep = false;
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
            {
                o << "    class " << rep_cls(*rep) << ";\n";
                any_rep = true;
            }
        if (any_rep)
            o << "\n";
        o << "    " << c.name << "();\n";
        // A screen with onBackPressed also needs one, to take itself out
        // of the back-key registry before its root goes away.
        if (lifecycle_handler(info, HandlerKind::Destruction) ||
            lifecycle_handler(info, HandlerKind::BackPressed) ||
            lifecycle_handler(info, HandlerKind::AppClosing))
            o << "    ~" << c.name << "() override;   // Component.onDestruction / onBackPressed\n";
        if (lifecycle_handler(info, HandlerKind::Destruction))
            o << "    void dil_on_destruction_() override;   // the host's quit, on the screen\n";

        if (!c.props.empty())
            o << "\n    // ---- properties ----------------------------------------------------\n";

        for (const PropDecl& p : c.props)
        {
            const std::string ret = type_is_heavy(p.type) ? "const " + cxx_type(p.type) + "&" : cxx_type(p.type);

            // The default property is a place, not a value.
            if (p.is_default)
                continue;

            // An alias has no storage: it reads and writes what it points at.
            if (p.is_alias)
            {
                o << "    // alias of " << p.alias_obj << "." << p.alias_prop << "\n"
                  << "    " << alias_ret(p) << " " << p.name << "() const;\n";
                if (p.readonly)
                    o << "    // read-only: " << (p.alias_geom ? "layout decides it"
                                                               : "its component decides it") << ".\n";
                else
                    o << "    void set_" << p.name << "(" << cxx_param(p.type) << " v);\n";
                continue;
            }

            const Slot& s = info.slots[(size_t)p.slot];

            o << "    " << ret << " " << p.name << "() const { return " << p.name << "_; }\n";
            // What a holder compares instead of the list itself: it moves
            // whenever the list may have changed.
            if (p.type.kind == TypeKind::List)
                o << "    uint32_t dil_rev_" << p.name << "() const { return dil_rev_" << p.name
                  << "_; }\n";
            if (s.derived && p.givable)
                o << "    // '" << p.name << "' has a binding; a value set here replaces it for good.\n"
                     "    void set_" << p.name << "(" << cxx_param(p.type) << " v);\n";
            else if (p.is_state && &p == info.state_prop)
                // `card.state = "lit"` from a holder, as written: the
                // state a handler last assigned (a `when` still wins).
                o << "    void set_" << p.name << "(" << cxx_param(p.type) << " v);\n";
            else if (s.derived)
                o << "    // '" << p.name << "' is computed from other values, so it has no setter.\n";
            else if (p.readonly)
                o << "    // '" << p.name << "' is readonly: this component decides it, so its\n"
                     "    // setter is private and only its own handlers reach it.\n";
            else
                o << "    void set_" << p.name << "(" << cxx_param(p.type) << " v);\n";
        }

        if (!c.callbacks.empty())
            o << "\n    // ---- callbacks -----------------------------------------------------\n";

        for (const CallbackDecl& k : c.callbacks)
        {
            o << "    using " << k.name << "Fn = void (*)(void*";
            for (const Param& pm : k.params)
                o << ", " << cxx_param(pm.type);
            o << ");\n"
              // dilc's own wiring of a handler written on an instance: one
              // direct slot, not an API. C++ listens through <name>_signal().
              << "    void dil_set_on_" << k.name << "_(" << k.name << "Fn fn, void* ctx)"
              << " { on_" << k.name << "_ = fn; on_" << k.name << "_ctx_ = ctx; }\n";
            // What C++ connects to: any number of listeners
            // (dil_signal.h), heard after the .dil handlers.
            {
                std::string types;
                for (size_t i = 0; i < k.params.size(); ++i)
                    types += (i ? ", " : "") + cxx_type(k.params[i].type);
                o << "    dil::SignalRef<" << types << "> " << k.name << "_signal() const { return dil::SignalRef<"
                  << types << ">(const_cast<" << c.name << "&>(*this), " << signal_index(c, k.name) << "); }\n";
            }
        }

        // A TestCase's SignalSpys: attached by the suite's
        // glue when it starts; mutable, as a test function is const to dilc
        // whenever it writes no DIL property.
        if (!c.spies.empty())
        {
            o << "\n    // ---- SignalSpys -------------------------------------------------------\n";
            for (const Component::SpyDecl& sp : c.spies)
                o << "    mutable dil::test::SignalSpy dil_spy_" << sp.id << "_;\n";
        }

        // Instances by id, so app code can reach one without knowing how the
        // tree is put together.
        bool any_instance = false;
        for (const Element* e : info.elements)
            if (e->instance_of && !e->id.empty() && !e->made_id && !e->owning_repeat)
            {
                if (!any_instance)
                    o << "\n    // ---- components inside this one ------------------------------------\n";
                any_instance = true;
                o << "    " << e->instance_of->name << "& " << e->id << "() { return "
                  << e->var << "; }\n"
                  << "    const " << e->instance_of->name << "& " << e->id << "() const { return "
                  << e->var << "; }\n";
            }

        // Containers by id, for C++ to create into, as in
        // screen.create<ui::Card>(screen.board()).
        bool any_box = false;
        for (const Element* el : info.elements)
        {
            if (el->id.empty() || el->made_id || el->owning_repeat || el->instance_of || el->pseudo || el->repeat ||
                el->kind == "Loader" || is_delegate_view_kind(el->kind) || !holds_children(el->kind) ||
                !el->parent)
                continue;
            bool taken = el->id == "root" || el->id == "build" || el->id == "create" ||
                         el->id == "destroy" || el->id == "type_name" || el->id == "type_info";
            for (const PropDecl& p : c.props)
                taken = taken || p.name == el->id;
            for (const FuncDecl& fn : c.funcs)
                taken = taken || fn.name == el->id;
            if (taken)
                continue;
            if (!any_box)
                o << "\n    // ---- containers, for C++ to create into ------------------------------\n";
            any_box = true;
            o << "    dil::Item& " << el->id << "() { return " << el->var << "; }\n"
              << "    const dil::Item& " << el->id << "() const { return " << el->var << "; }\n";
        }
        // Other elements a TestCase reads by id (Ref::Inner): read-only.
        bool any_read = false;
        for (const Element* el : info.elements)
        {
            if (!el->test_read || el->id.empty() || el->instance_of ||
                (holds_children(el->kind) && el->kind != "Loader" && !is_delegate_view_kind(el->kind)))
                continue;
            if (!any_read)
                o << "\n    // ---- elements a TestCase reads -------------------------------------\n";
            any_read = true;
            o << "    const dil::Item& " << el->id << "() const { return " << el->var << "; }\n";
        }

        // A function that writes is not const, and only handlers call it.
        // Public: a handle calls it too.
        if (!c.funcs.empty())
            o << "\n    // ---- functions -----------------------------------------------------\n";
        for (const FuncDecl& fn : c.funcs)
            o << "    " << cxx_type(fn.ret) << " fn_" << fn.name << "(" << fn_params(fn, false)
              << ")" << (fn.writes ? "" : " const") << ";\n";
        // What an instance gave a `property function`.
        for (const FuncDecl& fn : c.funcs)
            if (fn.replaceable)
            {
                o << "    " << cxx_type(fn.ret) << " (*dil_over_" << fn.name << "_)(void*";
                for (const Param& pm : fn.params)
                    o << ", " << cxx_param(pm.type);
                o << ") = nullptr;\n    void* dil_over_" << fn.name << "_ctx_ = nullptr;\n";
            }

        if (c.default_container)
            o << "\n    // Where children written inside an instance of this component go:\n"
                 "    // its `default property`, " << c.default_container->id << ".\n"
                 "    void dil_add_content_(dil::Item* it) { " << c.default_container->var
              << ".add(it); }\n"
                 "    // An instance whose children include a repeated block refills\n"
                 "    // them whenever its count changes: the container, and back to\n"
                 "    // just what the component itself put there (counted the first\n"
                 "    // time, before any of the instance's own children arrive).\n"
                 "    auto& dil_content_item_() { return " << c.default_container->var << "; }\n"
                 "    // (Kept by address, where they are: an order hook -- an\n"
                 "    // EditableToolBar's -- may have moved them from the front.)\n"
                 "    void dil_clear_content_()\n"
                 "    {\n"
                 "        auto& k_ = " << c.default_container->var << ".children;\n"
                 "        if (!dil_own_counted_)\n"
                 "        {\n"
                 "            dil_own_content_.assign(k_.begin(), k_.end());\n"
                 "            dil_own_counted_ = true;\n"
                 "        }\n"
                 "        size_t n_ = 0;\n"
                 "        for (size_t i_ = 0; i_ < k_.size(); ++i_)\n"
                 "            for (dil::Item* o_ : dil_own_content_)\n"
                 "                if (o_ == k_[i_])\n"
                 "                {\n"
                 "                    k_[n_++] = k_[i_];\n"
                 "                    break;\n"
                 "                }\n"
                 "        k_.resize(n_);\n"
                 "        dil::relayout(&" << c.default_container->var << ");\n"
                 "    }\n"
                 "    std::vector<dil::Item*> dil_own_content_;\n"
                 "    bool dil_own_counted_ = false;\n";

        // The root's own properties this component binds while running, which
        // an instance that writes one takes over: its constructor sets the bit.
        if (!c.root_given.empty())
        {
            o << "\n    // Root properties bound below that an instance may write itself; the\n"
                 "    // component then leaves them be.\n"
                 "    uint32_t dil_given_[" << (c.root_given.size() + 31) / 32 << "] = {};\n";
            for (size_t i = 0; i < c.root_given.size(); ++i)
                o << "    static constexpr uint32_t kGiven_" << given_id(c.root_given[i]) << " = "
                  << (1u << (i % 32)) << "u, kGivenW_" << given_id(c.root_given[i]) << " = " << i / 32
                  << "u;\n";
        }

        // An instance's own element for a slot takes the place of what the
        // holder has.
        for (const SlotDecl& s : c.slots)
        {
            if (!s.holder_elem)
                continue;
            if (s.repeat_block)
            {
                // One element per copy, handed over by whoever writes the
                // slot as each is made (null as it goes); a copy made later
                // takes what is already waiting for its index.
                o << "    // slot " << s.name << ", one element per copy of the block over "
                  << s.count_prop << ", held by " << s.holder << "\n"
                     "    std::vector<dil::Item*> dil_slot_" << s.cxx << "_items_;\n"
                     "    void dil_slot_" << s.cxx << "_(int i, dil::Item* it);\n";
                if (!s.click_fn.empty())
                    o << "    void dil_slot_" << s.cxx << "_clicked_(int i);   // its element's clicked\n";
                continue;
            }
            o << "    // slot " << s.name << ", held by " << s.holder << "\n"
                 "    void dil_slot_" << s.cxx << "_(dil::Item* it) { " << s.holder_elem->var
              << ".children.clear(); " << s.holder_elem->var << ".add(it); }\n";
        }

        o << "\n    // ---- per frame -----------------------------------------------------\n"
             "    // Dispatches a tap, syncs C++-bound properties, recomputes whatever went\n"
             "    // dirty -- with up to " << info.passes << " layout pass" << (info.passes == 1 ? "" : "es")
          << " -- advances scrolling, and paints.\n"
             "    void build(dil::Ctx& c);   // a root's; not virtual (dil.h)\n"
          << (c.base == "TestCase" ? "    void dil_tc_build_(dil::Ctx& c) override { build(c); }\n" : "") <<
             "\n    // What a component holding this one calls each frame instead of\n"
             "    // build(): the parent owns the layout, the painting and the taps, and\n"
             "    // drives only the part that recomputes.\n"
             "    void dil_attach_(const dil::Ctx* c) override;\n"
          << (c.has_park ? "    // Parked by its holder (a reusing view's copy): its links to globals'\n"
                           "    // signals, and those of what it holds, undone and done again.\n"
                           "    void dil_park_();\n    void dil_unpark_();\n" : "") <<
             fast_heard_decls(info) <<
             "    void dil_sync_(const dil::Ctx& c) override;\n"
             "    bool dil_flush_(const dil::Ctx& c, int level) override;\n"
             "    bool dil_poll_scroll_() override;\n"
             "    bool dil_geo_moved_() override;       // geometry read, moved by a later layout\n"
             "    uint32_t seen_layout_req_ = 0;        // dil::layout_requests() as last laid out\n"
             "    bool     dil_frame_seen_ = false;     // a frame has recomputed and been drawn\n"
             "    bool dil_pending_() const override;   // written to since the last recompute\n"
             "    bool dil_watch_due_() const override; // an on<Property>Changed waits for the next frame\n"
          << awake_decl(info) <<
             "    bool dil_run_later_(const dil::Ctx& c) override;\n"
             "    void dil_run_changed_(const dil::Ctx& c) override;\n"
             "    int  dil_passes_() const override { return " << info.passes << "; }\n"
             "\n    // Which generated class this is, for a handle: the app has no RTTI.\n"
             "    static const void* dil_type_id_() { static const char k_ = 0; return &k_; }\n"
             "    const void* dil_type_() const override { return dil_type_id_(); }\n"
             "\n    dil::Item& root() override { return " << c.root->var << "; }\n"
             // For a const function reading an inner instance's geometry or
             // visibility (a dialog's `function listY(t) -> real` reading
             // `pressList.y`), which reaches it as `n_x_.root()`.
             "    const dil::Item& root() const { return " << c.root->var << "; }\n"
             "    const char* type_name() const override { return " << cxx_string(c.name) << "; }\n";
        // A root in the overlay (a Window, a Popup): created into a container
        // it is not one of its children, only written there.
        if (c.root->overlay)
            o << "    bool dil_in_overlay_() const override { return true; }\n"
                 "    void dil_set_overlay_parent_(const dil::Item* written_in) override { dil_overlay_parent_ = written_in; }\n";
        if (c.has_anim)
            o << "\n    // Advances every animation this component, and anything inside it,\n"
                 "    // is running. First thing in a frame, so what moved is recomputed in it.\n"
                 "    bool dil_step_anims_(const dil::Ctx& c) override;\n";

        o << "\n#if defined(DIL_HOOKS)\n"
             "    // Properties, callbacks and elements by name; see\n"
             "    // dil/runtime/dil_reflect.h. Public because the tables below take\n"
             "    // their address, and private is not something they can reach.\n"
             "    const dil::TypeInfo* type_info() const override;\n"
             "    static dil::Item* dil_element_at_(dil::Component* c_, int i_);\n"
             "    static dil::Component* dil_instance_at_(dil::Component* c_, int i_);\n"
             "    static const dil::DebugState* dil_debug_of_(const dil::Component* c_);\n";
        if (!info.repeats.empty())
            o << "    static void dil_block_counts_(const dil::Component* c_, dil::BlockCount* out_);\n";
        o << "#endif\n";

        o << "\nprivate:\n";
        for (const PropDecl& p : c.props)
            if (p.readonly && !p.is_alias && !info.slots[(size_t)p.slot].derived)
                o << "    void set_" << p.name << "(" << cxx_param(p.type) << " v);\n";

        // Lengths live in pixels; an accessor outside a frame converts with the
        // scale the last frame was drawn at.
        if (any_alias(info))
            o << "    float dil_to_dp_(float dil_px_) const"
                 " { return last_scale_ > 0.0f ? dil_px_ / last_scale_ : dil_px_; }\n"
                 "    float dil_to_px_(double dil_dp_) const"
                 " { return (float)(dil_dp_ * (last_scale_ > 0.0f ? last_scale_ : 1.0f)); }\n";
        o << "    void dil_bind_sync_();\n"
             "    void update(const dil::Ctx& c);\n"
             "    void layout(const dil::Ctx& c);\n"
             "    void dil_lay_out_(const dil::Ctx& c);   // one pass, from the root\n"
             "    dil::LayoutEnv dil_layout_env_;           // what layout_begin() compares\n"
             "    void flush(const dil::Ctx& c, int level);\n";
        if (has_scroll(info))
            o << "    bool dil_poll_own_();\n";

        for (const CallbackDecl& k : c.callbacks)
        {
            o << "    void emit_" << k.name << "(";
            for (size_t i = 0; i < k.params.size(); ++i)
            {
                if (i) o << ", ";
                o << cxx_param(k.params[i].type) << " a" << i;
            }
            o << ");\n";
        }

        for (const Element* e : info.elements)
            if (!e->owning_repeat)
                for (const Handler& h : e->handlers)
                    o << "    static " << handler_ret(h) << " h" << h.index << "_("
                      << handler_params(h) << ");\n";
        multi_hook_decls(o, multi_hooks(info, nullptr), "    ");
        fan_fn_decls(o, info, nullptr, "    ");

        // A signal connected through a handle, into one of the functions.
        for (size_t i = 0; i < info.connections.size(); ++i)
            o << "    static void dil_conn" << i << "_(void* self_, dil::HandleRef from_, const void* const* args_);\n";

        // What a positioner's transitions read of ViewTransition, per item.
        for (const Element* e : info.elements)
            if (e->motion_slot >= 0 && has_view_setup(info, *e))
                o << "    static void dil_vts" << e->index
                  << "_(void* self_, const dil::ViewTransitionInfo& vt_);\n";

        // What each animation element writes and reads, as floats.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;
            if (e->kind == "PropertyAction")
                o << "    static void dil_act" << e->index << "_(void* self_);\n";
            else if (e->kind == "ScriptAction" && e->in_transition && script_name(*e))
                o << "    static void dil_sa" << e->index << "_(void* self_);\n";
            else
                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.behavior || r.view >= 0)
                        continue;
                    o << "    static void dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_);\n"
                         "    static void dil_ar" << anim_id(*e, i) << "(void* self_, float* v_);\n";
                    if (fast_anim(info, *e))
                        o << "    static void dil_fw" << anim_id(*e, i) << "(void* self_, const float* v_);\n";
                    if (r.ov >= 0)
                        o << "    static bool dil_at" << anim_id(*e, i) << "(void* self_, float* v_);\n";
                }
        }

        // What each set of states does with its transitions.
        for (size_t mi = 0; mi < info.machines.size(); ++mi)
        {
            const StateMachine& m = info.machines[mi];
            if (!m.trans.empty())
                o << "    dil::Transition* dil_trans" << mi << "_(int dil_i_) const;\n"
                     "    int dil_pick" << mi << "_(" << m.enum_name << " dil_from_, " << m.enum_name
                  << " dil_to_, bool& dil_rev_) const;\n";
            if (machine_defers(info, (int)mi))
                o << "    void dil_undefer" << mi << "_();\n";
        }



        if (!c.props.empty())
            o << "\n    // property storage\n";
        for (const PropDecl& p : c.props)
        {
            if (p.is_alias)
                continue;
            o << "    " << cxx_type(p.type) << " " << p.name << "_" << default_init(p.type) << ";\n";
            if (p.givable && info.slots[(size_t)p.slot].derived)
                o << "    bool " << p.name << "_given_ = false;   // its binding was replaced\n";
            if (p.hidden)
                // maybe_unused: a watch of a constant (`text: "y"` with
                // onTextChanged) is never recomputed, so nothing reads it.
                o << "    [[maybe_unused]] bool " << p.name
                  << "_seen_ = false;   // a watch: its first value is no change\n";
            if (p.type.kind == TypeKind::List)
                o << "    uint32_t dil_rev_" << p.name << "_ = 0;   // moves whenever it may have changed\n";
        }
        // A Binding on the component's own property: whether it holds it, and
        // the value it gives back when it lets go.
        for (const Element* e : info.elements)
            if (e->bind_prop && e->bind_slot >= 0)
                o << "    bool dil_bind" << e->bind_slot << "_on_ = false;   // Binding on " << e->bind_prop->name
                  << "\n    " << cxx_type(e->bind_prop->type) << " dil_bind" << e->bind_slot << "_was_"
                  << default_init(e->bind_prop->type) << ";\n";
        if (any_twoway_first(c))
            o << "    bool dil_linked_ = false;   // two-way properties have taken their first value\n";

        // A list a repeated block follows, seen as a model; what each
        // model<T> held when this component last looked; and each ListModel.
        for (const PropDecl& p : c.props)
            if (p.as_model && p.type.elem)
                o << "    dil::ListRef<" << cxx_type(*p.type.elem) << "> dil_list_" << p.name
                  << "_{ &" << p.name << "_ };\n";
        for (const PropDecl& p : c.props)
            if (p.rev_slot >= 0)
                o << "    const dil::" << (p.type.kind == TypeKind::Tree ? "TreeModelBase" : "ModelBase")
                  << "* seen_model_" << p.name << "_ = nullptr;\n"
                     "    uint32_t              seen_rev_" << p.name << "_   = 0;\n";
        for (const Element* e : info.elements)
            if (e->kind == "ListModel" && e->row_struct && !e->owning_repeat)
                o << "    dil::" << (e->list_mutated ? "VecModel<" : "ArrayModel<") << e->row_struct->cxx
                  << "> " << e->var << ";   // ListModel " << e->id
                  << (e->list_mutated ? ", changed by handlers" : ", as written") << "\n";
        // After the ListModels, so it goes before what it follows.
        for (const Element* e : info.elements)
            if (e->kind == "SortFilterModel" && e->sf_row.kind != TypeKind::Unknown)
            {
                o << "    dil::SortFilter<" << cxx_type(e->sf_row) << "> " << e->var
                  << ";   // SortFilterModel " << e->id << "\n"
                     "    uint32_t seen_rev_" << e->var << " = 0;\n";
                if (e->sf_filter)
                    o << "    static bool dil_keep" << e->index << "_(void* self_, const "
                      << cxx_type(e->sf_row) << "& row_);\n";
            }
            else if (e->kind == "DelegateModel" && e->sf_row.kind != TypeKind::Unknown)
            {
                o << "    dil::GroupModel<" << cxx_type(e->sf_row) << "> " << e->var
                  << ";   // DelegateModel " << e->id << "\n"
                     "    uint32_t seen_rev_" << e->var << " = 0;\n"
                     "    uint32_t seen_groups_" << e->var << " = 0;\n";
                if (e->dm_tree)
                    o << "    dil::TreeChildren<" << cxx_type(e->sf_row) << "> " << e->var
                      << "tree_;   // the node of its tree it shows\n";
            }
            else if (e->kind == "TreeRows" && e->sf_row.kind != TypeKind::Unknown)
            {
                if (e->sf_list)
                    o << "    dil::ListTree<" << cxx_type(e->sf_row) << "> " << e->var << "src_;   // "
                      << e->sf_list->name << ", as a tree\n";
                o << "    dil::TreeRows<" << cxx_type(e->sf_row) << "> " << e->var
                  << ";   // the rows a TreeView shows\n"
                     "    uint32_t seen_rev_" << e->var << " = 0;\n";
            }

        anim_members(o, info);

        repeat_classes(o, info);
        if (!info.repeats.empty())
            o << "\nprivate:\n";
        fan_decls(o, info, nullptr, "    ");   // before the copies, which unlink from it as they go
        for (const CallbackDecl* k : own_fans(info))
            o << "    dil::GlobalSignal dil_ownfan_" << k->name << "_;   // " << k->name
              << ", heard in copies (Connections on the root)\n";
        block_members(o, info, nullptr, "    ");
        block_handler_decls(o, info, nullptr, "    ");

        o << "\n    // element tree\n";
        for (const Element* e : info.elements)
            if (!e->owning_repeat && !e->pseudo)
            {
                o << "    " << element_type(*e) << " " << e->var << ";\n";
                o << request_members(*e, "    ");
                o << query_members(*e, "    ");
                if (e->has_anchors)
                    o << "    dil::Anchors " << e->var << "anchors_;\n" << anchor_choice_members(*e, "    ");
                if (e->has_layout)
                    o << "    dil::LayoutAttached " << e->var << "layout_;\n";
                if (e->has_layer)
                    o << "    dil::LayerAttached " << e->var << "layer_;\n";
                if (e->has_drag)
                    o << "    dil::DragAttached " << e->var << "drag_;\n";
                if (e->has_transform)
                    o << "    dil::TransformList " << e->var << "transform_;\n";
                if (e->has_keys)
                    o << "    dil::KeysAttached " << e->var << "keys_;\n";
                if (e->has_keynav)
                    o << "    dil::KeyNavigationAttached " << e->var << "keynav_;\n";
                if (e->has_accessible)
                    o << "    dil::AccessibleAttached " << e->var << "accessible_;\n";
                if (e->has_tip)
                    o << "    dil::TipAttached " << e->var << "tip_;\n";
                if (e->has_piece)
                    o << "    dil::ToolPieceAttached " << e->var << "piece_;\n";
                if (e->paint_cache)
                    o << "    dil::PaintCache " << e->var << "paint_;   // a static subtree\n";
            }

        // After the elements, so each goes before the item it is attached to.
        for (const Element* e : info.elements)
            if (!e->owning_repeat)
                for (const Handler& h : e->handlers)
                {
                    if (h.kind == HandlerKind::Clicked)
                        o << "    dil::TapHandler tap" << h.index << "_;   // onClicked\n";
                    if (h.kind == HandlerKind::StackEvent)
                        o << "    dil::StackPageHook sph" << h.index << "_;   // " << h.name << "\n";
                    if (h.kind == HandlerKind::Signal && h.signal_global)
                        o << "    dil::GlobalSignalLink gsl" << h.index << "_;   // "
                          << h.signal_global->name << "." << h.signal_of->name << "\n";
                }

        o << "\n    dil::DirtyBits<" << info.words << "> dirty_{ &dil_wake_ };   // writes mark dil_wake_\n"
             "    dil::LayoutFlag layout_dirty_{ &dil_wake_, true };\n"
             "    bool            dil_held_     = false;   // driven by the component that holds it\n"
             "    unsigned        seen_content_ = 0;\n"
             "    uint32_t        seen_created_ = 0;   // dil_created_'s revision, as the layout last saw it\n";
        chain_decls(o, info, nullptr, "    ");
        if (info.comp->names_below)
            o << "    unsigned        seen_names_   = 0;   // dil::a11y::names_generation(), as last worked out\n";
        if (!info.repeats.empty())
            o << "    bool            dil_grew_     = false;   // a block made copies: what reads sizes looks again\n";
        measure_decls(o, info, nullptr, "    ");
        created_seen(o, info, nullptr, "    ");
        o <<
             "    float           last_scale_   = 0.0f;\n"
             "    bool            dil_hidden_in_ = false;   // its holder is hidden (dil_sync_if_)\n"
          << (info.comp->quiet_sync ? "    uint32_t        dil_sync_ep_  = ~0u;   // dil::globals_epoch() at the last full sync\n" : "") <<
             "    dil::Rect       last_bounds_{};\n";
        {
            const size_t nw = geo_watches(info).size();
            for (size_t i = 0; i < nw; ++i)
                o << "    dil::Rect       geo_seen_" << i << "_{};   // see geo_watch_checks()\n";
        }
        o <<
             "    const dil::Ctx* ctx_          = nullptr;   // set during build(), for handlers\n";
        if (any_anim_elem(info))
            o << "    bool            dil_settled_  = false;     // computed once: animations may begin\n";

        if (has_breakable(info))
            o << "    dil::Bits<" << info.words << "> broken_;   // bindings a handler has replaced\n";

        for (const Slot& s : info.slots)
            // A view inside a repeat scope polls through its copy's own field
            // (the Rep class above); a component-level twin was dead weight
            // under -Wunused-private-field (dilc review 2026-10-18).
            if (s.is_scroll && !s.elem->owning_repeat)
                o << "    float           seen_" << s.elem->var << " = 0.0f;   // last polled scroll offset\n";

        for (const Slot& s : info.slots)
            if (s.is_enabled && !s.elem->owning_repeat)
                o << "    bool            seen_enabled_" << s.elem->var
                  << " = true;   // last polled effective enabled\n";

        for (const Slot& s : info.slots)
            if (s.is_shown && !s.elem->owning_repeat)
                o << "    bool            seen_shown_" << s.elem->var
                  << " = true;   // last polled effective visible\n";

        for (const Slot& s : info.slots)
            if (s.is_poll && !s.elem->owning_repeat)
            {
                o << "    " << poll_ctype(s) << " " << poll_seen(s)
                  << "{};   // " << s.elem->var << "." << poll_name(s)
                  << ", as last polled\n";
                link_pushed_members(o, info, s, "    ");
            }
        // poll_scroll()'s first look marks every polled reading dirty: the
        // seen_ members start at a default, not at what the first recompute
        // read, and a value that moved back to the default inside the first
        // frame -- a ListView's currentIndex, -1 as a binding first read it and
        // 0 once the view counted its rows -- was never read again (review
        // 2026-11-02g). Only beside a poll_scroll(), its one reader.
        if (has_scroll(info))
            o << "    bool            dil_polled_ = false;\n";

        for (const Slot& s : info.slots)
            if (s.is_global)
                o << "    uint32_t        " << global_seen(s)
                  << " = 0;   // " << slot_label(s) << " as this component last saw it\n";
        if (any_global_slot(info))
            o << "    uint32_t        seen_globals_ep_ = ~0u;   // dil::globals_epoch() at the last look\n";

        // F4: one revision last seen per keyed call. It is a
        // single, ever-increasing number shared by every key of that
        // function (see global_defs()' dil_kctr_<fn>_()), so a plain
        // not-equal is exact: the key changing gets a different number just
        // as a real bump for the same key would, and either way the call is
        // recomputed. No separate first-time flag: an untouched key's
        // revision is 0, matching this member's own initial value.
        for (const Slot& s : info.slots)
            if (s.is_keyed)
                o << "    uint64_t        " << keyed_seen(s)
                  << " = 0;   // " << slot_label(s) << ", revision as last polled\n";

        for (const Slot& s : info.slots)
            if (s.is_language)
                o << "    uint32_t        seen_language_ = 0;   // dil::i18n::version(), "
                     "as last synced\n";

        // One counter per platform fact this component reads --
        // the display, the app's lifecycle state, the clipboard.
        for (const Slot& s : info.slots)
            if (s.is_platform)
                o << "    uint32_t        seen_platform" << s.platform_prop
                  << "_ = 0;   // " << platform_label(s.platform_prop)
                  << ", as last synced\n";

        // The app's lifecycle, for onActivated/onSuspended: how
        // many of each transition dil::app had counted when this last looked.
        if (lifecycle_handler(info, HandlerKind::Activated))
            o << "    uint32_t        seen_app_on_ = 0;    // dil::app::activations(), as last seen\n";
        if (lifecycle_handler(info, HandlerKind::Suspended))
            o << "    uint32_t        seen_app_off_ = 0;   // dil::app::suspensions(), as last seen\n";

        // What each `persist property` held when it was last
        // written to the settings store, so the watcher in sync() writes only
        // when it really moved.
        for (const PropDecl& p : c.props)
            if (p.persist)
            {
                o << "    " << cxx_type(p.type) << " dil_saved_" << p.name
                  << "_{};   // `persist`: as last written to the settings store\n";
                if (p.type.kind == TypeKind::List && !p.is_alias && p.slot >= 0)
                    o << "    uint32_t dil_saved_rev_" << p.name << "_ = 0;   // dil_rev_" << p.name
                      << "_ when it was last compared\n";
            }

        if (!info.later.empty())
            o << "    uint64_t        later_ = 0;   // functions Dil.callLater() has queued (64 at most)\n";

        if (any_changed_handler(info))
            o << "    dil::Bits<" << info.words << "> changed_;   // properties that really "
                 "changed this frame\n";
        for (const PropDecl* tp : told_props(info))
            o << "    " << cxx_type(tp->type) << " dil_told_" << tp->name
              << "_{};   // what its on<Property>Changed was last run for\n";
        if (lifecycle_handler(info, HandlerKind::Completed) || late_persist(c))
            o << "    bool            completed_ = false;   // Component.onCompleted has run\n";
        if (late_persist(c))
            o << "    bool            dil_settings_loaded_ = false;   // a Settings' late category was read\n";

        o << "\n#if defined(DIL_HOOKS)\n"
             "    // What the frame being drawn has done so far: which slots were\n"
             "    // evaluated and how many layout passes it took.\n"
             "    dil::DebugState dil_debug_{};\n"
             "#endif\n";

        for (const CallbackDecl& k : c.callbacks)
        {
            o << "    " << k.name << "Fn on_" << k.name << "_ = nullptr;\n"
              << "    void* on_" << k.name << "_ctx_ = nullptr;\n";
            // The component's own handler of it, which the one an instance
            // installs must not replace.
            if (k.own_handled)
                o << "    " << k.name << "Fn own_" << k.name << "_ = nullptr;\n"
                  << "    void* own_" << k.name << "_ctx_ = nullptr;\n";
        }

        o << "};\n";
    }

    //-------------------------------------------------------------------------
    // TestCase registration
    //-------------------------------------------------------------------------

    // A `rows` field's literal value as C++: sema already required every
    // field to be a Number/StringLit/BoolLit, or a Unary "-" of a Number
    // (check_testcase()), so this never needs the general expression emitter.
    static std::string row_literal(const Expr& v, const Type& want)
    {
        if (v.kind == ExprKind::Unary && v.op == "-" && !v.a.empty() && v.a[0])
            return "-" + row_literal(*v.a[0], want);
        switch (v.kind)
        {
        case ExprKind::StringLit: return cxx_string(v.text);
        case ExprKind::BoolLit:   return v.bval ? "true" : "false";
        case ExprKind::Number:    return want.kind == TypeKind::Real ? cxx_real(v.num) : cxx_int(v.num);
        default:                 return "{}";
        }
    }

    // A TestCase component's own test_*/init/cleanup/initTestCase/
    // cleanupTestCase functions and `rows` blocks, registered with dil::test's
    // core runner (dil/test/dil_test.h) exactly as DIL_TEST/DIL_TEST_ROWS/
    // DIL_TEST_SUITE_HOOKS register a C++ suite. Unlike DIL_TEST_F's fixture,
    // which is fresh per test, one instance is built for the whole suite --
    // initTestCase()/cleanupTestCase() bracket it
    // TestCase persists across its own test_ functions -- kept alive in a
    // file-scope static the suite's own init_suite/cleanup_suite hooks own.
    // The suite's start: each SignalSpy attached to what it listens to.
    static std::string spy_attach(const Component& c, const std::string& pfx)
    {
        std::string s;
        for (const Component::SpyDecl& sp : c.spies)
        {
            if (!sp.resolved)
                continue;
            std::string path;
            for (size_t k = 0; k < sp.target.size(); ++k)
                path += (k ? "/" : "") + sp.target[k];
            s += "    " + pfx + "instance_->dil_test_spy_attach_(" + pfx + "instance_->dil_spy_" + sp.id +
                 "_, " + cxx_string_literal(path) + ", " + cxx_string_literal(sp.signal) + ");\n";
        }
        return s;
    }

    void testcase_registration(std::ostringstream& o, const Info& info) const
    {
        const Component&  c   = *info.comp;
        const std::string pfx = "dtest_" + c.name + "_";

        auto find = [&](const char* name) -> const FuncDecl* {
            for (const FuncDecl& fn : c.funcs)
                if (fn.name == name)
                    return &fn;
            return nullptr;
        };

        // A DIL function is generated as fn_<name>(), taking a
        // `const dil::Ctx&` first when dilc's own uses_ctx says it writes or
        // reads geometry -- true of a plain `function init() { n = 10 }` as
        // much as of a handler, since both become a member dilc treats the
        // same way. Every call below goes through dil_test_call_ctx_(), which
        // runs one real frame first, exactly what Screen<T>::call() does for
        // a UI test's own fn_ methods (dil_test_screen.h) -- so `ctx_` (set
        // from build()) is fresh whether or not the body in question actually
        // reads it, and a test that also writes a property sees it recomputed
        // as an app would.
        auto call = [&](const FuncDecl& fn, const std::string& args) {
            std::string s = pfx + "instance_->fn_" + fn.name + "(";
            if (fn.uses_ctx)
                s += args.empty() ? std::string("ctx_") : "ctx_, " + args;
            else
                s += args;
            return s + ")";
        };
        // init/cleanup/initTestCase/cleanupTestCase are all optional: when
        // the .dil declares none of them, there is no fn_<name>() to call at
        // all (dilc's generated class simply has no such member), so this
        // writes nothing rather than a no-op wrapper.
        auto hook = [&](const char* name) {
            const FuncDecl* fn = find(name);
            if (!fn)
                return std::string("{}");
            return "{ " + pfx + "instance_->dil_test_call_ctx_([](const dil::Ctx& ctx_) { (void)ctx_; " +
                   call(*fn, "") + "; }); }";
        };

        o << "\nnamespace {\n\n"
          << c.name << "* " << pfx << "instance_ = nullptr;\n\n"
          << "void " << pfx << "init_suite_()\n{\n"
          << "    " << pfx << "instance_ = new " << c.name << "();\n"
          << "    " << pfx << "instance_->dil_test_begin_();\n"
          << spy_attach(c, pfx)
          << "    " << hook("initTestCase") << "\n"
             "}\n"
          << "void " << pfx << "cleanup_suite_()\n{\n"
          << "    " << hook("cleanupTestCase") << "\n"
          << "    " << pfx << "instance_->dil_test_end_();\n"
          << "    delete " << pfx << "instance_;\n"
          << "    " << pfx << "instance_ = nullptr;\n"
             "}\n"
          << "void " << pfx << "init_()    " << hook("init") << "\n"
          << "void " << pfx << "cleanup_() " << hook("cleanup") << "\n";

        // benchmark_* : the call repeated and timed.
        for (const FuncDecl& fn : c.funcs)
            if (fn.name.rfind("benchmark_", 0) == 0)
                o << "void " << pfx << "run_" << fn.name << "_()\n{\n"
                     "    for (::dil::test::detail::BenchLoop b_(::dil::test::detail::Loc{ "
                  << cxx_string_literal(opt_.source_name) << ", " << fn.loc.line
                  << " }); b_.next();)\n        " << pfx
                  << "instance_->dil_test_call_ctx_([](const dil::Ctx& ctx_) { (void)ctx_; "
                  << call(fn, "") << "; });\n}\n";

        for (const FuncDecl& fn : c.funcs)
        {
            if (fn.name.rfind("test_", 0) != 0)
                continue;
            const RowsDecl* rows = nullptr;
            for (const RowsDecl& r : c.rows)
                if (r.func == fn.name)
                    rows = &r;

            if (!rows)
            {
                o << "void " << pfx << "run_" << fn.name << "_()\n{\n    " << pfx
                  << "instance_->dil_test_call_ctx_([](const dil::Ctx& ctx_) { (void)ctx_; "
                  << call(fn, "") << "; });\n}\n";
                continue;
            }

            const std::string row_t = pfx + fn.name + "_Row_";
            // `tag` is the runtime's (rows_test reads it); the parameters are
            // p_<name>, as fn_params writes them, so one called tag is not it.
            o << "struct " << row_t << " {\n    const char* tag;\n";
            for (const Param& p : fn.params)
                o << "    " << cxx_type(p.type) << " p_" << p.name << ";\n";
            o << "};\n"
              << "const std::vector<" << row_t << "> " << pfx << fn.name << "_rows_ = {\n";
            for (const RowEntry& row : rows->rows)
            {
                o << "    { " << cxx_string(row.tag);
                for (const Param& p : fn.params)
                {
                    const RowField* f = nullptr;
                    for (const RowField& rf : row.fields)
                        if (rf.name == p.name)
                            f = &rf;
                    o << ", " << (f && f->value ? row_literal(*f->value, p.type) : std::string("{}"));
                }
                o << " },\n";
            }
            std::string args;
            for (size_t i = 0; i < fn.params.size(); ++i)
                args += (i ? ", " : "") + std::string("row_.p_") + fn.params[i].name;
            o << "};\n"
              << "void " << pfx << "run_" << fn.name << "_(const " << row_t << "& row_)\n{\n    " << pfx
              << "instance_->dil_test_call_ctx_([&row_](const dil::Ctx& ctx_) { (void)ctx_; "
              << call(fn, args) << "; });\n}\n";
        }

        o << "\n} // namespace\n\n";

        o << "static ::dil::test::detail::HooksRegistrar dtest_hooks_" << c.name << "_(\n    "
          << cxx_string(c.name) << ", &" << pfx << "init_suite_, &" << pfx << "cleanup_suite_, &"
          << pfx << "init_, &" << pfx << "cleanup_);\n";

        for (const FuncDecl& fn : c.funcs)
            if (fn.name.rfind("benchmark_", 0) == 0)
                o << "static ::dil::test::detail::Registrar dtest_reg_" << c.name << "_" << fn.name
                  << "_(\n    ::dil::test::detail::plain_test(" << cxx_string(c.name) << ", "
                  << cxx_string(fn.name) << ", " << cxx_string(opt_.source_name) << ", "
                  << fn.loc.line << ", &" << pfx << "run_" << fn.name << "_));\n";

        for (const FuncDecl& fn : c.funcs)
        {
            if (fn.name.rfind("test_", 0) != 0)
                continue;
            const RowsDecl* rows = nullptr;
            for (const RowsDecl& r : c.rows)
                if (r.func == fn.name)
                    rows = &r;
            if (!rows)
            {
                o << "static ::dil::test::detail::Registrar dtest_reg_" << c.name << "_" << fn.name
                  << "_(\n    ::dil::test::detail::plain_test(" << cxx_string(c.name) << ", "
                  << cxx_string(fn.name) << ", " << cxx_string(opt_.source_name) << ", "
                  << fn.loc.line << ", &" << pfx << "run_" << fn.name << "_));\n";
            }
            else
            {
                const std::string row_t = pfx + fn.name + "_Row_";
                o << "static ::dil::test::detail::Registrar dtest_reg_" << c.name << "_" << fn.name
                  << "_(\n    ::dil::test::detail::rows_test<" << row_t << ">(" << cxx_string(c.name)
                  << ", " << cxx_string(fn.name) << ", " << cxx_string(opt_.source_name) << ", "
                  << fn.loc.line << ", " << pfx << fn.name << "_rows_, &" << pfx << "run_" << fn.name
                  << "_));\n";
            }
        }
    }

    //-------------------------------------------------------------------------
    // Source
    //-------------------------------------------------------------------------

    // Whether this file holds a Request whose answer is mapped into a class:
    // reading `result.<member>` off one goes through DIL_REQ_GET, and nothing
    // else here needs the mapping macros.
    bool reads_request_result() const
    {
        for (const Info* info : own_infos_)
            for (const Element* el : info->elements)
                if (el->req && el->req->block &&
                    el->req->block->result == ReqResult::JsonObject)
                    return true;
        return false;
    }

    std::string source() const
    {
        std::ostringstream o;
        banner(o);
        o << "#include \"" << opt_.header_name << "\"\n"
             "\n// Math, the string functions and the colour functions. Its own\n"
             "// translation unit, so a screen that calls none of them links none of it.\n"
             "#include \"dil/runtime/dil_builtins.h\"\n"
             "\n// dTr()/dTranslate(). Its own translation unit too, same reason.\n"
             "#include \"dil/runtime/dil_i18n.h\"\n"
             "\n// Screen.*, Application.state, the clipboard, and\n"
             "// `persist property`. Two more translation units, nothing links\n"
             "// either in unless a screen really reads or writes them.\n"
             "#include \"dil/runtime/dil_screen.h\"\n"
             "#include \"dil/runtime/dil_settings.h\"\n"
             "// Windows as values, and reads through an element (dil_window.cpp).\n"
             "#include \"dil/runtime/dil_window.h\"\n"
             "\n#if defined(DIL_HOOKS)\n"
             "#include \"dil/runtime/dil_reflect.h\"\n"
             "#endif\n";
        // A `global X controller` says in the log when a call finds none registered.
        for (const GlobalDecl* g : own_globals_)
            if (g->controller)
            {
                o << "#include \"dil/runtime/dil_log.h\"\n";
                break;
            }

        // The vector icons this file carries, and what registers them.
        if (!svg_icons().empty())
            o << "\n// SVG icons dilc compiled: static data and the object that registers it.\n"
                 "#include \"dil/runtime/dil_vicon.h\"\n";

        // A component the app opted into data-built trees registers
        // itself with dil::dyn from this file (dyn_entry()).
        bool any_dyn = false;
        for (const Info* info : own_infos_)
            any_dyn = any_dyn || std::find(opt_.dyn_components.begin(), opt_.dyn_components.end(),
                                           info->comp->name) != opt_.dyn_components.end();
        if (any_dyn)
            o << "\n// Registered with dil::dyn (dil_app DYNAMIC).\n#include \"dil/dyn/dil_dyn.h\"\n";

        // DIL_REQ_GET, which a `result.<member>` read goes through: a getter
        // when the mapped class has one, the field otherwise. Header-only, and
        // named only by a screen that reads a mapped answer.
        if (reads_request_result())
            o << "\n// `result.<member>`, in a Request's handler.\n"
                 "#include \"dil/net/dil_net_req_json.h\"\n";

        for (const NativeBlock& nb : f_.natives)
        {
            o << "\n// ---- native { } from " << opt_.source_name << " ----\n";
            native_body(o, nb.text, nb.line);
            o << "// ---- end native ----\n";
        }

        // FONT_SIZES em: before any text is measured, as the material2
        // style's theme does. The other styles' type sizes follow through
        // Theme.textSize(), so only the app's own sizes change.
        if (opt_.em_font_sizes)
            o << "\n// FONT_SIZES em: a font size is the em.\n"
                 "#include \"dil/render/dil_font.h\"\n"
                 "namespace {\n"
                 "const bool dil_em_font_sizes_ = (dil::font::set_em_sizes(true), true);\n"
                 "}\n";

        o << "\nnamespace " << opt_.ns << " {\n";

        regex_defs(o);
        persist_defs(o);
        global_defs(o);
        image_blobs(o);
        conversions(o);
        std::ostringstream refl;
        global_reflection_def(refl);

        // The components first, into their own text: what they read and write
        // tells enum_defs() which mappers to write ahead of them.
        std::ostringstream body;
        for (const Info* info : own_infos_)
        {
            component_def(body, *info);
            if (info->comp->base == "TestCase")
                testcase_registration(body, *info);
        }
        enum_defs(o);
        o << refl.str() << body.str();

        o << "\n} // namespace " << opt_.ns << "\n";
        return o.str();
    }

    //-------------------------------------------------------------------------
    // Regular expressions
    //-------------------------------------------------------------------------
    //
    // Every pattern this file writes out, as sema compiled it: the matcher's
    // functions (dil_regex_cxx.cpp), and the regexp value an expression reads,
    // made once on first use. Nothing here parses a pattern on the device.
    void regex_defs(std::ostringstream& o) const
    {
        if (f_.regexes.empty())
            return;
        o << "\n// Regular expressions dilc compiled: each one's matcher, and its value.\n"
             "namespace {\n";
        for (size_t i = 0; i < f_.regexes.size(); ++i)
        {
            const File::RegexLit& r    = f_.regexes[i];
            const std::string     name = "dil_re" + std::to_string(i) + "_";
            o << "\n// /" << comment_safe(r.source) << "/" << r.flags << "\n" << r.cxx;
            std::string names = "nullptr";
            if (!r.names.empty())
            {
                o << "static const char* const " << name << "names_[] = {";
                for (size_t g = 0; g < r.names.size(); ++g)
                    o << (g ? ", " : " ") << cxx_string(r.names[g]);
                o << " };\n";
                names = name + "names_";
            }
            o << "[[maybe_unused]] static const dil::Regex& " << name << "value_()\n{\n"
              << "    static const dil::Regex r_ = dil::regex_compiled(" << cxx_string(r.source)
              << ", " << cxx_string(r.flags) << ", &" << name << ", " << r.groups << ", "
              << r.bits << ", " << names << ");\n"
                 "    return r_;\n}\n";
        }
        o << "\n} // namespace\n";
    }

    // A DelegateModel's groups by bit, as dil::DelegateItem lists them.
    static std::string dm_names(const Element& dm)
    {
        std::string n[32];
        n[0]  = "items";
        n[31] = "persistedItems";
        for (const Element* g : dm.dm_groups)
            if (g->dm_bit > 0 && g->dm_bit < 31)
                n[g->dm_bit] = g->dm_name;
        std::string r;
        for (int b = 0; b < 32; ++b)
            r += std::string(b ? ", " : " ") + (n[b].empty() ? std::string("nullptr") : cxx_string(n[b]));
        return r + " ";
    }

    // A group's create(i): the row joins persistedItems and its view makes its
    // delegate now, which it then keeps; a handle to that copy, or none.
    std::string dm_create(const Expr& e, const Ek& k, const Ek& plain) const
    {
        const Element& dm  = *e.ref_elem;
        const Element* blk = nullptr;
        if (cur_info_)
            for (const Element* r : cur_info_->repeats)
                if (r->dm_model == &dm)
                    blk = r;
        const std::string t = cxx_type(e.type);
        if (!blk || !blk->parent || e.a.empty())
            return t + "()";
        const std::string v    = k.of(&dm) + dm.var;
        const std::string view = k.of(blk->parent) + blk->parent->var;
        return "[&]() -> " + t + " { const int dil_r_ = " + v + ".index_at_in(" + std::to_string(e.group_bit) +
               ", (int)(" + ex(*e.a[0], plain) + "), " + v + ".filter_group()); if (dil_r_ < 0) return " + t +
               "(); " + v + ".change_groups(" + v + ".filter_group(), dil_r_, 1, 1u << 31, dil::GroupsHow::Add); "
               "auto* dil_p_ = static_cast<" + info_name(*blk) + "::Rep" + std::to_string(blk->repeat_index) +
               "*>(" + view + ".keep_copy(dil_r_, c)); return dil_p_ ? " + t + "(" + copy_handle(*blk, "dil_p_") +
               ") : " + t + "(); }()";
    }

    // A literal pattern where an expression reads it: the compiled value, or --
    // with g or y, whose lastIndex it moves -- a copy with a lastIndex of its
    // own, since JavaScript makes a new regexp each time a literal is evaluated.
    std::string regex_value(int regex) const
    {
        const std::string v = "dil_re" + std::to_string(regex) + "_value_()";
        if ((size_t)regex < f_.regexes.size() &&
            (f_.regexes[(size_t)regex].bits & (dil::re::Global | dil::re::Sticky)))
            return "dil::regex_fresh(" + v + ")";
        return v;
    }

    // Text for a // comment: no line break, and no backslash at the end of one.
    static std::string comment_safe(const std::string& s)
    {
        std::string out;
        for (char c : s)
            out += (c == '\n' || c == '\r') ? ' ' : c;
        if (!out.empty() && out.back() == '\\')
            out += ' ';
        return out;
    }

    //-------------------------------------------------------------------------
    // Pictures
    //-------------------------------------------------------------------------
    //
    // An Image whose source was a literal: dilc read the file and decided
    // whether the binary carries its pixels or the PNG itself. Either way the
    // bytes land here, in this file's anonymous namespace, so they are const
    // data with no name anyone outside can reach and nothing runs at load to
    // build them.

    // One blob per picture file and form, so two Images showing the same
    // picture share one copy of it and two different files never share one:
    // numbered in the order they are first met, since a name made from the
    // path would let "a-b.png" and "a_b.png" collide.
    std::string image_blob_name(const Element& e) const
    {
        const std::string key = e.image_path + (e.image_rgba ? "|px" : "|png");
        auto              it  = image_ids_.find(key);
        if (it == image_ids_.end())
            it = image_ids_.emplace(key, (int)image_ids_.size()).first;
        return "kImage_" + std::to_string(it->second) + (e.image_rgba ? "_px" : "_png");
    }
    mutable std::map<std::string, int> image_ids_;

    // The mapping from an enum's name to its value, for every family this
    // file works one out for. Written once per file, and only for the families
    // actually used: a screen that writes all its enums out carries none of it.
    void enum_defs(std::ostringstream& o) const
    {
        std::vector<Sink> used;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
                for (const Assignment& a : e->props)
                    if (a.enum_expr && a.spec &&
                        std::find(used.begin(), used.end(), a.spec->sink) == used.end())
                        used.push_back(a.spec->sink);
        // ...and those a read or a handler's write maps (enum_use()).
        for (Sink s : enum_used_)
            if (std::find(used.begin(), used.end(), s) == used.end())
                used.push_back(s);

        for (Sink s : used)
        {
            const EnumFamily* fam = enum_family(s);
            if (!fam || fam->count < 1)
                continue;
            o << "\n// An enum worked out while running: the name as the value it stands for.\n"
                 "// A name this does not know is the property's default, as an enum written\n"
                 "// out that dilc did not know would have been an error.\n"
              << "[[maybe_unused]] static " << fam->type << " " << fam->fn << "(const std::string& n_)\n{\n";
            enum_number_arm(o, s, *fam);
            o << "    const size_t dot_ = n_.rfind('.');   // the name, with or without its scope\n"
                 "    const std::string w_ = dot_ == std::string::npos ? n_ : n_.substr(dot_ + 1);\n";
            for (int i = 1; i < fam->count; ++i)
                o << "    if (w_ == \"" << fam->names[i] << "\")\n        return "
                  << enum_word_cxx(s, fam->names[i]) << ";\n";
            o << "    return " << enum_word_cxx(s, fam->names[0]) << ";\n}\n";
            // The other way, for a read: the first word that stands for the
            // value (dilc review 2026-10-21b #2).
            o << "// ...and the value as its name, as a read gives it.\n"
              << "[[maybe_unused]] static const char* " << fam->fn << "word_(" << fam->type << " v_)\n{\n";
            for (int i = 0; i < fam->count; ++i)
                o << "    if (v_ == " << enum_word_cxx(s, fam->names[i]) << ")\n        return \""
                  << fam->names[i] << "\";\n";
            o << "    return \"" << fam->names[0] << "\";\n}\n";
        }
    }

    // The `.svg` sources of this file, once each, in the order they appear.
    // Their position is what names their data.
    std::vector<const Element*> svg_icons() const
    {
        std::vector<const Element*> all;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
            {
                if (!e->image_svg)
                    continue;
                bool seen = false;
                for (const Element* other : all)
                    seen = seen || other->image_path == e->image_path;
                if (!seen)
                    all.push_back(e);
            }
        return all;
    }

    std::string svg_ident_of(const Element& e) const
    {
        const std::vector<const Element*> all = svg_icons();
        for (size_t i = 0; i < all.size(); ++i)
            if (all[i]->image_path == e.image_path)
                return "i" + std::to_string(i) + "_" + svg_ident(e.image_path);
        return "";
    }

    void image_blobs(std::ostringstream& o) const
    {
        {
            std::vector<SvgEntry> entries;
            for (const Element* e : svg_icons())
                entries.push_back({ e->image_path, *e->image_svg });
            emit_svg_registry(o, entries);
        }

        std::vector<const Element*> all;
        for (const Info* info : own_infos_)
            for (const Element* e : info->elements)
            {
                if (e->image_data.empty())
                    continue;
                bool seen = false;
                for (const Element* other : all)
                    seen = seen || image_blob_name(*other) == image_blob_name(*e);
                if (!seen)
                    all.push_back(e);
            }

        if (all.empty())
            return;

        o << "\nnamespace {\n";
        for (const Element* it : all)
        {
            const Element& e = *it;

            o << "\n// " << e.image_path << " -- " << e.image_w << "x" << e.image_h << ", "
              << (e.image_rgba ? "its pixels" : "the PNG, decoded the first time it is drawn")
              << " (" << e.image_data.size() << " bytes)\n"
                 "const uint8_t " << image_blob_name(e) << "[] = {";

            char buf[8];
            for (size_t i = 0; i < e.image_data.size(); ++i)
            {
                o << (i % 16 == 0 ? "\n    " : " ");
                snprintf(buf, sizeof(buf), "0x%02X,", (unsigned)e.image_data[i]);
                o << buf;
            }
            o << "\n};\n";
        }
        o << "\n} // namespace\n";
    }

    //-------------------------------------------------------------------------
    // Enums, structs and lists as dil::Values
    //-------------------------------------------------------------------------
    //
    // For the preview's panel and its hot reload, which never see these C++
    // types. Only the types that reflection reaches are converted, and every
    // function is inline, so none goes unused. Coming back, a struct's fields and
    // an enum's values are matched by name, which is what lets a reload carry them
    // across an edit that adds or reorders them.

    static void collect(const Type& t, std::vector<Type>& out)
    {
        if (t.kind != TypeKind::Enum && t.kind != TypeKind::Struct && t.kind != TypeKind::List)
            return;
        if (!reflected(t))
            return;
        for (const Type& seen : out)
            if (seen == t)
                return;
        out.push_back(t);
        if (t.kind == TypeKind::Struct && t.st)
            for (const FieldDecl& fd : t.st->fields)
                collect(fd.type, out);
        if (t.kind == TypeKind::List && t.elem)
            collect(*t.elem, out);
    }

    void conversions(std::ostringstream& o) const
    {
        std::vector<Type> types;
        for (const Info* info : own_infos_)
        {
            for (const PropDecl& p : info->comp->props)
                collect(p.type, types);
            for (const CallbackDecl& k : info->comp->callbacks)
                for (const Param& pm : k.params)
                    collect(pm.type, types);
            for (const Component::SpyDecl& sp : info->comp->spies)
                for (const Type& t : sp.params)
                    collect(t, types);
        }
        for (const GlobalDecl* g : own_globals_)
            for (const PropDecl& p : g->props)
                collect(p.type, types);

        // A TestCase body reads spy arguments through dil_types_r outside any
        // #if of its own, so a file holding one gets the namespace whatever
        // the build defines (dilc review 2026-10-18).
        bool any_testcase = false;
        for (const Info* info : own_infos_)
            any_testcase = any_testcase || info->comp->base == "TestCase";
        o << (any_testcase
                  ? "\n#if 1   // a TestCase's spy arguments read these in every build\n"
                  : any_reflect() ? "\n#if 1   // a `reflect` global's table reads these in every build\n"
                                  : "\n#if defined(DIL_HOOKS)\n")
          << "// ---- enums, structs and lists as dil::Values, for the preview and dil::test --\n"
             "namespace {\nnamespace dil_types_r {\n\n"
             "using dil::to_value;\nusing dil::from_value;\n";

        if (!types.empty())
            o << "\n";
        for (const Type& t : types)
        {
            const std::string ref = type_is_heavy(t) ? "const " + cxx_type(t) + "&" : cxx_type(t);
            o << "[[maybe_unused]] inline const dil::TypeDesc* desc_" << mangle(t) << "();\n"
                 "[[maybe_unused]] inline dil::Value to_value(" << ref << " v);\n"
                 "[[maybe_unused]] inline void from_value(const dil::Value& x, " << cxx_type(t) << "& v);\n";
        }

        for (const Type& t : types)
        {
            const std::string m    = mangle(t);
            const std::string cxx  = cxx_type(t);
            const std::string ref  = type_is_heavy(t) ? "const " + cxx + "&" : cxx;
            const std::string name = cxx_string(type_name(t));

            if (t.kind == TypeKind::Enum && t.en)
            {
                o << "\n[[maybe_unused]] inline const dil::TypeDesc* desc_" << m << "()\n{\n"
                     "    static const dil::EnumItemDesc items[] = {";
                for (size_t i = 0; i < t.en->items.size(); ++i)
                    o << (i ? ", " : " ") << "{ " << cxx_string(t.en->items[i].name) << ", "
                      << t.en->items[i].value << " }";
                o << " };\n"
                     "    static const dil::TypeDesc d = { dil::ValueType::Enum, " << name << ", items, "
                  << t.en->items.size() << ", nullptr, 0, dil::ValueType::Int, nullptr };\n"
                     "    return &d;\n}\n"
                     "[[maybe_unused]] inline dil::Value to_value(" << ref << " v)\n{\n"
                     "    dil::Value x(static_cast<int>(v));\n"
                     "    x.type = dil::ValueType::Enum;\n"
                     "    x.desc = desc_" << m << "();\n"
                     "    return x;\n}\n"
                     "// By name, so a value survives its enum being reordered.\n"
                     "[[maybe_unused]] inline void from_value(const dil::Value& x, " << cxx << "& v)\n{\n"
                     "    const char* n = dil::enum_name_of(x);\n"
                     "    if (!n)\n        return;\n";
                for (const EnumItem& it : t.en->items)
                    o << "    if (strcmp(n, " << cxx_string(it.name) << ") == 0)\n"
                         "        v = " << t.name << "::" << it.name << ";\n";
                o << "}\n";
            }
            else if (t.kind == TypeKind::Struct && t.st)
            {
                const StructDecl& sd = *t.st;
                o << "\n[[maybe_unused]] inline const dil::TypeDesc* desc_" << m << "()\n{\n";
                if (!sd.fields.empty())
                {
                    o << "    static const dil::FieldDesc fields[] = {\n";
                    for (const FieldDecl& fd : sd.fields)
                        o << "        { " << cxx_string(fd.name) << ", " << value_type(fd.type) << ", "
                          << desc_fn(fd.type) << " },\n";
                    o << "    };\n";
                }
                o << "    static const dil::TypeDesc d = { dil::ValueType::Struct, " << name
                  << ", nullptr, 0, " << (sd.fields.empty() ? "nullptr" : "fields") << ", "
                  << sd.fields.size() << ", dil::ValueType::Int, nullptr };\n"
                     "    return &d;\n}\n"
                     "[[maybe_unused]] inline dil::Value to_value(" << ref << " v)\n{\n"
                     "    dil::Value x;\n"
                     "    x.type = dil::ValueType::Struct;\n"
                     "    x.desc = desc_" << m << "();\n";
                for (const FieldDecl& fd : sd.fields)
                    o << "    x.items.push_back(to_value(v." << fd.cxx << "));\n";
                if (sd.fields.empty())
                    o << "    (void)v;\n";
                o << "    return x;\n}\n"
                     "// Field by field, by name, so a value survives fields being added or reordered.\n"
                     "[[maybe_unused]] inline void from_value(const dil::Value& x, " << cxx << "& v)\n{\n";
                for (const FieldDecl& fd : sd.fields)
                    o << "    if (const dil::Value* f = dil::field_of(x, " << cxx_string(fd.name) << "))\n"
                         "        from_value(*f, v." << fd.cxx << ");\n";
                if (sd.fields.empty())
                    o << "    (void)x;\n    (void)v;\n";
                o << "}\n";
            }
            else if (t.kind == TypeKind::List && t.elem)
            {
                const Type& elem = *t.elem;
                o << "\n[[maybe_unused]] inline const dil::TypeDesc* desc_" << m << "()\n{\n"
                     "    static const dil::TypeDesc d = { dil::ValueType::List, " << name
                  << ", nullptr, 0, nullptr, 0, " << value_type(elem) << ", " << desc_fn(elem) << " };\n"
                     "    return &d;\n}\n"
                     "[[maybe_unused]] inline dil::Value to_value(" << ref << " v)\n{\n"
                     "    dil::Value x;\n"
                     "    x.type = dil::ValueType::List;\n"
                     "    x.desc = desc_" << m << "();\n"
                     "    for (const auto& e : v)\n"
                     "        x.items.push_back(to_value(e));\n"
                     "    return x;\n}\n"
                     "[[maybe_unused]] inline void from_value(const dil::Value& x, " << cxx << "& v)\n{\n"
                     "    if (x.type != dil::ValueType::List)\n        return;\n"
                     "    " << cxx << " out;\n"
                     "    out.reserve(x.items.size());\n"
                     "    for (const dil::Value& item : x.items)\n    {\n"
                     "        " << cxx_type(elem) << " t = " << default_expr(elem) << ";\n"
                     "        from_value(item, t);\n"
                     "        out.push_back(t);\n    }\n"
                     "    v.swap(out);\n}\n";
            }
        }

        o << "\n} // namespace dil_types_r\n} // namespace\n#endif\n";
    }

    void component_def(std::ostringstream& o, const Info& info) const
    {
        cur_info_ = &info;   // what a block binding's statements are emitted against
        const Component&  c    = *info.comp;
        const std::string g    = c.name + "_g";
        const std::string root = c.root->var;
        const bool        scroll = has_scroll(info);

        // ---- slot tables ----------------------------------------------------
        o << "\nnamespace {\nnamespace " << g << " {\n\n"
             "// One bit per reactive slot. Writing a slot dirties the whole\n"
             "// transitive set below it, which dilc computed at build time, so\n"
             "// invalidation at run time is a single OR.\n"
             "enum : int {\n";
        for (const Slot& s : info.slots)
            o << "    " << slot_id(s) << " = " << s.index << ",\n";
        o << "};\n\n"
             "// Layout passes per update. A slot at level N is evaluated after N\n"
             "// passes; one that reads resolved geometry sits a level above the\n"
             "// geometry bindings that can change what it reads.\n"
             "const int kPasses = " << info.passes << ";\n\n";

        // Sparse -- { n, word, bits, word, bits, ... }, the words with a bit
        // set -- for Bits::or_sparse(): written whole, every mask was as wide
        // as all the slots, and a component of a few thousand properties came
        // to tens of megabytes of zeros (dilc review 2026-10-28). One that
        // is more than half full is written whole after a ~0 instead.
        for (const Slot& s : info.slots)
        {
            const std::vector<uint64_t>& m = info.masks[(size_t)s.index];
            std::vector<uint64_t>        sparse{ 0 };
            for (size_t w = 0; w < m.size(); ++w)
                if (m[w])
                {
                    sparse.push_back(w);
                    sparse.push_back(m[w]);
                    ++sparse[0];
                }
            // Runs of equal words -- { kMaskRuns, n, first, count, bits, ... }
            // -- for a mask that is mostly whole words: a chain of bindings,
            // each slot's mask everything after it (dilc review 2026-11-01).
            std::vector<uint64_t> runs{ ~0ull - 1, 0 };   // dil::Bits::kMaskRuns
            for (size_t w = 0; w < m.size();)
            {
                if (!m[w])
                {
                    ++w;
                    continue;
                }
                size_t e = w + 1;
                while (e < m.size() && m[e] == m[w])
                    ++e;
                runs.push_back(w);
                runs.push_back(e - w);
                runs.push_back(m[w]);
                ++runs[1];
                w = e;
            }
            if (runs.size() < sparse.size() && runs.size() < m.size() + 1)
                sparse = std::move(runs);
            else if (sparse.size() > m.size() + 1)
            {
                sparse.assign(1, ~0ull);
                sparse.insert(sparse.end(), m.begin(), m.end());
            }
            o << "const uint64_t kM" << s.index << "[" << sparse.size() << "] = ";
            words(o, sparse);
            o << ";  // " << slot_desc(s) << "\n";
        }

        o << "\nconst uint64_t* const kMasks[" << info.slots.size() << "] = { ";
        for (size_t i = 0; i < info.slots.size(); ++i)
        {
            if (i) o << ", ";
            o << "kM" << i;
        }
        o << " };\n\n"
             "const uint64_t kLayoutMask[" << info.words << "] = ";
        words(o, info.layout_mask);
        o << ";\n\n"
             "// The bindings that read where something ended up. A picture arriving from\n"
             "// a worker moves things without any slot having changed, so they are marked\n"
             "// dirty together when one does.\n"
             "const uint64_t kGeomReadMask[" << info.words << "] = ";
        words(o, info.geom_read_mask);
        o << ";\n\n";
        if (info.any_a11y_name)
        {
            o << "// The bindings that write Accessible.name or .description: left unwritten\n"
                 "// while no screen reader runs, marked dirty together when one starts.\n"
                 "const uint64_t kA11yNameMask[" << info.words << "] = ";
            words(o, info.a11y_name_mask);
            o << ";\n\n";
        }

        // Per block, the slots its copies and the copies inside
        // them evaluate -- what the component's dirty bits are handed on for.
        // Each slot marked in its block and every block around that one --
        // not each block asked of every slot.
        std::unordered_map<const Element*, std::vector<uint64_t>> copy_masks;
        for (const Slot& s : info.slots)
            for (const Element* b = slot_block(s); b; b = b->owning_repeat)
            {
                std::vector<uint64_t>& m = copy_masks[b];
                if (m.empty())
                    m.assign((size_t)info.words, 0ull);
                m[(size_t)(s.index >> 6)] |= 1ull << (s.index & 63);
            }
        for (const Element* rep : info.repeats)
        {
            std::vector<uint64_t>& m = copy_masks[rep];
            if (m.empty())
                m.assign((size_t)info.words, 0ull);
            o << "const uint64_t kCopy" << rep->repeat_index << "[" << info.words << "] = ";
            words(o, m);
            o << ";  // what copies of " << block_name(*rep) << " evaluate\n";
        }
        if (!info.repeats.empty())
            o << "\n";

        for (int lv = 0; lv <= info.passes; ++lv)
        {
            o << "const uint64_t kLevel" << lv << "[" << info.words << "] = ";
            words(o, info.level_masks[(size_t)lv]);
            o << ";\n";
        }
        o << "const uint64_t* const kLevels[" << info.passes + 1 << "] = { ";
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            if (lv) o << ", ";
            o << "kLevel" << lv;
        }
        o << " };\n";

        // What a copy dirties by itself -- its row changing, a handler
        // writing its property -- dirties in each scope around it.
        for (const Slot& s : info.slots)
        {
            if (!copy_writes(s))
                continue;
            const std::vector<const Element*> around = scopes_around(*slot_block(s));
            for (size_t k = 0; k < around.size(); ++k)
            {
                const std::vector<uint64_t> x = outer_part(info, s.index, around[k]);
                if (x.empty())
                    continue;
                // [[maybe_unused]]: a slot of an element in a copy that no
                // handler writes has the table and no reader (an app's
                // swatchButton.isSelected; dilc review 2026-10-19 fix rep).
                o << "[[maybe_unused]] const uint64_t kX" << s.index << "_" << k << "[" << info.words << "] = ";
                words(o, x);
                o << ";  // what reads " << slot_label(s) << " in "
                  << (around[k] ? block_name(*around[k]) : std::string("the component")) << "\n";
            }
        }

        // What reads each property an animation moves, and none of what writes
        // it: a binding under an animation is left in place.
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.inst || r.behavior || r.ov >= 0 || r.view >= 0)
                    continue;   // its setter, or the component's step, does this
                o << "const uint64_t kAW" << anim_id(*e, i) << "[" << info.words << "] = ";
                words(o, anim_readers(info, r));
                o << ";  // what reads " << anim_ref_label(r) << "\n";
            }
        }
        // What reads a property a transition's PropertyAction lets go.
        for (size_t i = 0; i < info.overrides.size(); ++i)
        {
            const StateOverride& ov = info.overrides[i];
            if (!ov.deferred)
                continue;
            std::vector<uint64_t> m = info.masks[(size_t)ov.slot];
            m[(size_t)(ov.slot >> 6)] &= ~(1ull << (ov.slot & 63));
            o << "const uint64_t kDF" << i << "[" << info.words << "] = ";
            words(o, m);
            o << ";  // what reads " << slot_label(info.slots[(size_t)ov.slot]) << "\n";
        }
        o << "\n} // namespace " << g << "\n} // namespace\n";

        // ---- constructor ----------------------------------------------------
        sort_filter_defs(o, info);
        o << "\n" << c.name << "::" << c.name << "()\n{\n";

        // A container holding a repeated block fills its child list at run time
        // instead, whenever the count changes.
        for (const Element* e : info.elements)
        {
            if (e->owning_repeat || e->pseudo)
                continue;
            // Children written inside an instance go to whatever container its
            // `default property` names; everything else is an ordinary child.
            // A holder's slot and overlay children are installed here too, the
            // rest by its rebuild (dilc review 2026-10-19 E2-2/E2-3).
            const bool holder = has_repeat(*e);
            for (const ElementPtr& ch : e->children)
            {
                if (ch->pseudo || ch->is_handler || !ch->attached_as.empty() || ch->repeat)
                    continue;
                if (holder && !installed_once(*e, *ch))
                    continue;
                if (placed_by_parent(*ch))
                {
                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\n";
                    continue;
                }
                // One in the overlay is not added, but it remembers where
                // it was written: a menu written in a button opens under that
                // button.
                if (ch->instance_of)
                    o << "    " << ch->var << ".dil_overlay_parent_ = &"
                      << element_item(ch->overlay_written_in ? *ch->overlay_written_in : *e, "") << ";\n";
            }
        }

        // A handler is not a child: it is attached to the item it watches, which
        // for an instance is the root that instance contributes.
        for (const Element* e : info.elements)
            if (e->is_handler && !e->owning_repeat && e->parent)
                o << "    " << e->var << ".attach(" << element_item(*e->parent, "") << ");\n";

        // A ListView's header, footer and highlight.
        for (const Element* e : info.elements)
            if ((e->attached_as == "header" || e->attached_as == "footer" ||
                 e->attached_as == "highlight") && !e->owning_repeat && e->parent)
                o << "    " << e->parent->var << "." << e->attached_as << " = &"
                  << element_item(*e, "") << ";\n"
                     "    " << element_item(*e, "") << ".layout_owner = &" << element_item(*e->parent, "")
                  << ";\n";

        // A ScrollBar written as an element, and a ScrollBar's parts.
        for (const Element* e : info.elements)
            if (e->bar_flick && !e->owning_repeat)
                o << "    " << e->var << ".attach_standalone(" << e->bar_flick->var << ", "
                  << (e->bar_vertical ? "true" : "false") << ");\n";
        for (const Element* e : info.elements)
            if (e->attached_as == "barpart" && e->parent && !e->owning_repeat)
                o << "    " << e->parent->var << "."
                  << (e->bar_part == "background" ? "background_item" : "content_item")
                  << " = &" << element_item(*e, "") << ";\n"
                     "    " << element_item(*e, "") << ".layout_owner = &" << e->parent->var << ";\n";

        // A scroll bar goes on the Flickable or the ScrollView it belongs to. A
        // validator is wired by anchor_wiring() instead.
        for (const Element* e : info.elements)
            if (!e->attached_as.empty() && !attached_by_hand(e->attached_as) &&
                !e->owning_repeat && e->parent)
                o << "    " << e->var << ".attach_to(" << e->parent->var << ", "
                  << (e->attached_as.find(".vertical") != std::string::npos ? "true" : "false")
                  << ");\n";

        const std::vector<MultiHook> multi = multi_hooks(info, nullptr);
        for (const Element* e : info.elements)
        {
            if (e->owning_repeat)
                continue;   // a delegate's elements belong to its instance class
            if (e->pseudo && e->kind == "Binding")
                continue;   // its own slot does the writing
            if (e->pseudo && (is_anim_elem(*e) || e->attached_as == "behavior"))
                continue;   // a Behavior that became an `animate`
            element_defaults(o, *e);
            app_font_default(o, *e);
            anchor_wiring(o, *e, nullptr);
            for (const Assignment& a : e->props)
                ctor_assignment(o, info, *e, a);
            for (const Handler& h : e->handlers)
                if (!in_own_fan(info, nullptr, *e, h))
                    hook_handler(o, c.name, *e, h, "this", &multi);
            if (is_anim_elem(*e) || e->attached_as == "behavior")
                animation_wiring(o, info, *e);
        }
        fan_installs(o, info, nullptr, c.name);
        heard_calls(o, info, nullptr);

        // The type names each item answers to (dil_reflect.h's tag_kind).
        o << "#if defined(DIL_HOOKS)\n";
        for (const Element* e : info.elements)
            if (!e->owning_repeat && !e->pseudo && !e->is_handler && !attached_by_hand(e->attached_as))
                o << "    dil::tag_kind(&" << element_item(*e, "") << ", " << cxx_string(e->kind) << ");\n";
        // What it is built on, farthest first, so the nearest ends up first
        // after its own name (tag_kind puts each in front).
        for (const std::string& a : c.ancestors)
            o << "    dil::tag_kind(&root(), " << cxx_string(a) << ");\n";
        o << "    dil::tag_kind(&root(), " << cxx_string(c.name) << ");\n"
             "    dil::tag_component(&root(), this);\n"
             "#endif\n";

        for (const PropDecl& p : c.props)
        {
            if (p.is_alias) continue;   // nothing to initialise: it has no storage
            const Slot& s = info.slots[(size_t)p.slot];
            if (!p.init || s.derived)
                continue;
            o << "    " << p.name << "_ = " << ex(*p.init, Ek{}) << ";\n";
        }

        // `persist property` -- what was saved last time replaces
        // the default written above, and the shadow copy the per-frame watcher
        // compares against starts level with it, so nothing is written back
        // until the screen really moves it. A key that is not in the store
        // yields the default, which is what a first run gets.
        for (const PropDecl& p : c.props)
        {
            if (!p.persist || p.is_alias || !p.persist_cat.empty())
                continue;
        {
            const std::string mem = p.name + "_";
            const std::string key = cxx_string(p.persist_key.empty() ? c.name + "." + p.name : p.persist_key);
            o << "    " << persist_load(p.type, key, mem) << "\n"
                 "    dil_saved_" << mem << " = " << mem << ";\n";
        }
        }

        // Blocks over a list follow it from the start; a ListModel starts
        // with the rows its ListElements wrote.
        list_model_rows(o, info, nullptr);
        for (const Element* e : info.elements)
            if (e->kind == "TreeRows" && e->sf_list && e->tree_children_field >= 0 && e->sf_row.st)
                o << "    " << e->var << "src_.children = [](const " << cxx_type(e->sf_row) << "& dil_r_) -> const std::vector<"
                  << cxx_type(e->sf_row) << ">& { return dil_r_."
                  << e->sf_row.st->fields[(size_t)e->tree_children_field].cxx << "; };\n";

        // A TreeView's rows tell it what opened and closed, and it asks them to
        // open and close from the keys; expandKey says which field names a node.
        for (const Element* e : info.elements)
        {
            if (e->kind != "TreeRows" || e->sf_row.kind == TypeKind::Unknown)
                continue;
            const Element* tv = nullptr;   // the TreeView these are the rows of
            for (const Element* x : info.elements)
                if (x->tree_rows == e)
                    tv = x;
            if (!tv)
                continue;
            const std::string v = tv->var;
            // A TreeView in a repeated block is a member of the copy, which the
            // constructor here cannot name (C2065, found porting, 2026-12-08):
            // each copy installs the hooks (tree_hooks_install). No `events`
            // there: the copies share these rows, and a ctx pointing at one
            // copy's view would outlive it.
            if (!tv->owning_repeat)
            {
                o << "    " << e->var << ".events.ctx       = &" << v << ";\n"
                  << "    " << e->var << ".events.expanded  = [](void* dil_v_, int dil_row_, int dil_depth_) {\n"
                     "        dil::TableView* t_ = static_cast<dil::TableView*>(dil_v_);\n"
                     "        if (t_->on_expanded)\n            t_->on_expanded(t_->expanded_ctx, dil_row_, dil_depth_);\n    };\n"
                  << "    " << e->var << ".events.collapsed = [](void* dil_v_, int dil_row_, bool dil_rec_) {\n"
                     "        dil::TableView* t_ = static_cast<dil::TableView*>(dil_v_);\n"
                     "        if (t_->on_collapsed)\n            t_->on_collapsed(t_->collapsed_ctx, dil_row_, dil_rec_);\n    };\n";
                tree_hooks_install(o, e->var, v);
            }
            const Assignment* key = assignment_of(*tv, "expandKey");
            if (key && !key->literal.empty() && e->sf_row.st)
            {
                const FieldDecl* fd = nullptr;
                for (const FieldDecl& f : e->sf_row.st->fields)
                    if (f.name == key->literal)
                        fd = &f;
                if (fd)
                {
                    std::string val = "dil_n_." + fd->cxx;
                    if (fd->type.kind == TypeKind::Enum)
                        val = "dil_enum_name(" + val + ")";
                    o << "    " << e->var << ".key_of = [this](const dil::TreePath& dil_p_) -> std::string {\n"
                         "        dil::TreeModel<" << cxx_type(e->sf_row) << ">* dil_m_ = " << e->var << ".model();\n"
                         "        if (!dil_m_ || dil_p_.empty())\n            return std::string();\n"
                         "        const " << cxx_type(e->sf_row) << "& dil_n_ = dil_m_->node(dil_p_);\n"
                         "        std::string dil_s0_;\n"
                         "        dil::append(dil_s0_, " << val << ");\n"
                         "        return dil_s0_;\n    };\n";
                }
            }
        }
        for (const Element* e : info.elements)
            if (e->kind == "DelegateModel" && e->sf_row.kind != TypeKind::Unknown && e->dm_defaults)
                o << "    " << e->var << ".set_defaults(" << e->dm_defaults << "u);   // the groups a new row joins\n";
        // Groups' onChanged: which groups are watched, and one
        // function sending each group's changes to its handler.
        for (const Element* e : info.elements)
        {
            if (e->kind != "DelegateModel" || e->sf_row.kind == TypeKind::Unknown || e->owning_repeat)
                continue;
            std::vector<std::pair<int, int>> heard;   // bit, handler index
            for (const Element* grp : e->dm_groups)
                for (const Handler& h : grp->handlers)
                    if (h.name == "onChanged" && h.kind == HandlerKind::Signal)
                        heard.push_back({ grp->dm_bit, h.index });
            if (heard.empty())
                continue;
            unsigned mask = 0;
            for (const auto& p : heard)
                mask |= 1u << p.first;
            o << "    " << e->var << ".watched = " << mask << "u;\n"
                 "    " << e->var << ".changed_ctx = this;\n"
                 "    " << e->var << ".on_changed = [](void* dil_s0_, int dil_g_, const std::vector<dil::GroupChange>& dil_r_, "
                 "const std::vector<dil::GroupChange>& dil_i_) {\n"
                 "        switch (dil_g_)\n        {\n";
            for (const auto& p : heard)
                o << "        case " << p.first << ": " << info.comp->name << "::h" << p.second
                  << "_(dil_s0_, dil_r_, dil_i_); break;\n";
            o << "        default: break;\n        }\n    };\n";
        }
        for (const Element* e : info.elements)
        {
            if (e->kind != "SortFilterModel" || e->sf_row.kind == TypeKind::Unknown)
                continue;
            if (e->sf_row.st)
                o << "    " << e->var << ".set_compare(&dil_cmp_" << cmp_name(*e) << ");\n";
            if (e->sf_filter)
                o << "    " << e->var << ".set_filter(&" << c.name << "::dil_keep" << e->index << "_, this);\n";
        }
        block_ctor(o, info, nullptr);

        anim_seeds(o, info, nullptr);
        rest_captures(o, info);

        // Every binding is computed in the first frame anyway, so the globals
        // start level with whatever they hold now.
        for (const Slot& s : info.slots)
            if (s.is_global)
                o << "    " << global_seen(s) << " = " << s.global->name << "::"
                  << s.global->props[(size_t)s.global_prop].name << "_version();\n";
        for (const Slot& s : info.slots)
            if (s.is_keyed)
                o << "    " << keyed_seen(s) << " = " << keyed_rev(s) << ";\n";
        for (const Slot& s : info.slots)
            if (s.is_language)
                o << "    seen_language_ = dil::i18n::version();\n";
        for (const Slot& s : info.slots)
            if (s.is_platform)
                o << "    seen_platform" << s.platform_prop << "_ = "
                  << platform_version_cxx(s.platform_prop) << ";\n";
        // The screen's own last word on Back, registered once, here,
        // rather than from build(): a component held by another is driven
        // through its holder and never has a build() of its own, and a page's
        // onBackPressed must still be asked before the screen's. The registry
        // asks only what is shown, innermost first -- see take_screen_back().
        if (const Handler* back = lifecycle_handler(info, HandlerKind::BackPressed))
            o << "    dil::overlay::set_screen_back(&" << c.name << "::h" << back->index
              << "_, this, &" << c.root->var << ");\n";
        // The app window's onClosing: the host asks it when the user closes
        // the window (dil_window.h). With no onBackPressed written beside
        // it, it is the screen's word on Back as well.
        if (const Handler* closing = lifecycle_handler(info, HandlerKind::AppClosing))
        {
            o << "    dil::app_close_query_set(&" << c.name << "::h" << closing->index << "_, this);\n";
            if (!lifecycle_handler(info, HandlerKind::BackPressed))
                o << "    dil::overlay::set_screen_back(&" << c.name << "::h" << closing->index
                  << "_, this, &" << c.root->var << ");\n";
        }
        // A screen built while the app is already in the background must
        // not read that as having just been suspended.
        if (lifecycle_handler(info, HandlerKind::Activated))
            o << "    seen_app_on_ = dil::app::activations();\n";
        if (lifecycle_handler(info, HandlerKind::Suspended))
            o << "    seen_app_off_ = dil::app::suspensions();\n";

        // What its instances mark reaches this one (dil::Wake).
        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat)
                o << "    " << e->var << ".dil_wake_.link(&dil_wake_);\n";
        o << "\n    dirty_.set_all();   // nothing has been computed yet\n}\n";

        {
            const Handler* gone = lifecycle_handler(info, HandlerKind::Destruction);
            const Handler* closing = lifecycle_handler(info, HandlerKind::AppClosing);
            const Handler* back    = lifecycle_handler(info, HandlerKind::BackPressed);
            if (!back)
                back = closing;   // registered as the screen's Back too
            if (gone || back)
            {
                o << "\n" << c.name << "::~" << c.name << "()\n{\n";
                if (gone)
                    o << "    // No frame here, so these read, emit and call native C++;\n"
                         "    // dilc rejects anything that would assign. Not again when the\n"
                         "    // host's quit already ran them (dil_quit_()).\n"
                         "    if (!dil_gone_ran_)\n    {\n"
                         "        dil_gone_ran_ = true;\n"
                      << lifecycle_calls(info, HandlerKind::Destruction, "        ") << "    }\n";
                if (back)
                    o << "    // Nothing may reach onBackPressed once this is gone.\n"
                         "    dil::overlay::forget_screen_back(this);\n";
                if (closing)
                    o << "    dil::app_close_query_forget(this);\n";
                o << "}\n";
            }
            if (gone)
                o << "\nvoid " << c.name << "::dil_on_destruction_()\n{\n"
                  << lifecycle_calls(info, HandlerKind::Destruction, "    ") << "}\n";
        }

        // ---- aliases --------------------------------------------------------
        for (const PropDecl& p : c.props)
        {
            if (!p.is_alias || p.is_default)
                continue;

            o << "\n" << alias_ret(p) << " " << c.name << "::" << p.name << "() const\n{\n"
                 "    return " << alias_read(p) << ";\n}\n";

            if (p.readonly)
                continue;

            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type)
              << " v)\n{\n";

            if (p.alias_inst)
            {
                o << "    " << p.alias_elem->var << ".set_" << p.alias_inst->name << "(v);\n";
            }
            else if (p.alias_geom == 'o')
            {
                o << "    " << p.alias_elem->var << ".set_offset(dil_to_px_(v));\n";
            }
            else
            {
                const std::string    f   = element_item(*p.alias_elem, "") + "." + p.alias_spec->field;
                const StateOverride* aov = override_of(info, p.alias_elem, p.alias_spec);
                const AnimInfo*      aan = anim_of(info, p.alias_elem, p.alias_spec);
                // What is stored: an enum's word through its mapper (dilc
                // review 2026-10-21c #1), a length in pixels.
                const EnumFamily*    afam = enum_family(p.alias_spec->sink);
                const std::string    val  = afam ? std::string(afam->fn) + "(" + enum_use(p.alias_spec->sink, "v") + ")"
                                          : p.alias_spec->length ? "dil_to_px_(v)"
                                          : p.alias_spec->sink == Sink::FxColor ? "(v).u32()"
                                          // a .dil's real, a double, into a float field
                                          : p.alias_spec->type == TypeKind::Real ? "(float)(v)" : "v";
                bool plain_alias = false;   // a plain field, written by dil::set_changed below
                if (aov)
                {
                    // Lands in what the property goes back to; the states' slot
                    // decides what shows.
                    o << "    dil_rest" << (aov - info.overrides.data()) << "_ = " << val << ";\n"
                         "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                      << slot_id(info.slots[(size_t)aov->slot]) << "]);\n";
                }
                else if (aan)
                {
                    o << "    " << aan->var << ".to(v, " << first_value_jumps(info, spec_of(*aan, anim_index(info, aan), "")) << ");\n"
                         "    " << f << " = "
                      << (p.alias_spec->length ? "dil_to_px_(" + aan->var + ".value())" : aan->var + ".value()")
                      << ";\n";
                }
                else if (p.alias_spec->sink == Sink::ImageSrc)
                {
                    // Reads the file; nothing when the path is the one it has.
                    o << "    " << p.alias_elem->var << ".set_source(v);\n";
                }
                else if (p.alias_spec->sink == Sink::Accessor || p.alias_spec->sink == Sink::Focus ||
                         p.alias_spec->sink == Sink::DragActive)
                {
                    // A property kept behind a getter and a setter -- an
                    // editor's `text` -- is written through the setter, not by
                    // assigning what the getter gives back.
                    const std::string get = p.alias_spec->field;
                    if (p.alias_spec->sink == Sink::Accessor)
                        o << "    " << element_item(*p.alias_elem, "") << ".set_"
                          << get.substr(0, get.size() - 2) << "(v);\n";
                    else if (p.alias_spec->sink == Sink::Focus)
                        o << "    " << element_item(*p.alias_elem, "") << ".set_focus(v);\n";
                    else
                        o << "    dil::drag_set_active(" << element_item(*p.alias_elem, "") << ", *"
                          << element_item(*p.alias_elem, "") << ".drag, v);\n";
                }
                else if (!aov)
                {
                    // Marked below only when it moved (dil::set_changed).
                    o << "    const bool dil_moved_ = dil::set_changed(" << f << ", " << val << ");\n";
                    plain_alias = true;
                }
                else
                {
                    o << "    " << f << " = " << val << ";\n";
                }
                // Written here rather than by a recompute: the layout is told
                // here too. (The states' slot tells it when they write it.)
                const std::string moved = plain_alias ? "    if (dil_moved_)\n    " : "";
                if (!aov && p.alias_spec->geometry)
                    o << moved << "    dil::relayout(&" << element_item(*p.alias_elem, "") << ");\n";
                else if (!aov)
                    o << moved << "    " << paint_mark(p.alias_elem, "") << "   // drawn (P1)\n";

                // Writing it replaces whatever binding it had, the same as an
                // assignment in a handler. Found by the field it writes, since
                // `border.color` and `borderColor` are one field under two names.
                if (const Assignment* a = assignment_for(*p.alias_elem, p.alias_spec))
                    if (a->slot >= 0)
                    {
                        const Slot& sl = info.slots[(size_t)a->slot];
                        if (sl.breakable)
                            o << "    broken_.set(" << g << "::" << slot_id(sl) << ");\n";
                        o << "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                          << slot_id(sl) << "]);\n";
                    }
            }
            o << "}\n";
        }

        // ---- setters --------------------------------------------------------
        for (const PropDecl& p : c.props)
        {
            if (p.is_alias)
                continue;
            const Slot& s = info.slots[(size_t)p.slot];
            if (s.derived && p.givable && p.linked)
            {
                // One side of a `<=>` with another property of the component:
                // what it is given goes to the other side, and its binding
                // brings the value back -- given to itself, the binding would
                // be replaced and the two would part.
                o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    set_" << p.linked->name << "("
                  << (p.linked->type == p.type ? std::string("v") : "(" + cxx_type(p.linked->type) + ")(v)")
                  << ");\n}\n";
                continue;
            }
            if (s.derived && p.givable)
            {
                o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    " << p.name << "_given_ = true;\n"
                     "    if (" << p.name << "_ == v)\n        return;\n"
                     "    " << p.name << "_ = v;\n"
                     "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
                if (changed_handler(info, &p))
                    o << "    changed_.set(" << g << "::" << slot_id(s) << ");\n";
                o << "}\n";
                continue;
            }
            if (p.is_state && &p == info.state_prop)
            {
                // From a holder, `card.state = "lit"`: what a handler inside
                // would assign (Target::State).
                for (const StateMachine& m : info.machines)
                    if (m.prop == &p)
                        o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type)
                          << " v)\n{\n"
                             "    " << m.prefix << "_set_ = v;\n"
                             "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                          << slot_id(info.slots[(size_t)m.set_slot]) << "]);\n}\n";
                continue;
            }
            if (s.derived)
                continue;
            if (const StateOverride* ov = override_of_prop(info, &p))
            {
                // Changed by the states: what it goes back to when none of them
                // is active, which the states' slot shows.
                const int i = (int)(ov - info.overrides.data());
                o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    if (dil_rest" << i << "_ == v)\n        return;\n"
                     "    dil_rest" << i << "_ = v;\n"
                     "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)ov->slot]) << "]);\n}\n";
                continue;
            }
            if (const AnimInfo* an = anim_of_prop(info, &p))
            {
                // Heads for the new value; the frames after this move it there.
                o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                     "    " << an->var << ".to(v, " << first_value_jumps(info, spec_of(*an, anim_index(info, an), "")) << ");\n"
                     "    const " << cxx_type(p.type) << " dil_n_ = " << an->var << ".value();\n"
                     "    if (" << p.name << "_ == dil_n_)\n        return;\n"
                     "    " << p.name << "_ = dil_n_;\n"
                     "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
                if (changed_handler(info, &p))
                    o << "    changed_.set(" << g << "::" << slot_id(s) << ");\n";
                o << "}\n";
                continue;
            }
            o << "\nvoid " << c.name << "::set_" << p.name << "(" << cxx_param(p.type) << " v)\n{\n"
                 "    if (" << p.name << "_ == v)\n        return;\n"
                 "    " << p.name << "_ = v;\n"
                 "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            if (p.as_model)
                o << "    dil_list_" << p.name << "_.reset();   // a whole new list\n";
            if (changed_handler(info, &p))
                o << "    changed_.set(" << g << "::" << slot_id(s) << ");\n";
            o << "}\n";
        }

        // ---- callbacks ------------------------------------------------------
        for (const CallbackDecl& k : c.callbacks)
        {
            o << "\nvoid " << c.name << "::emit_" << k.name << "(";
            for (size_t i = 0; i < k.params.size(); ++i)
            {
                if (i) o << ", ";
                o << cxx_param(k.params[i].type) << " a" << i;
            }
            o << ")\n{\n";
            if (k.own_handled)
            {
                o << "    if (own_" << k.name << "_)\n        own_" << k.name << "_(own_" << k.name
                  << "_ctx_";
                for (size_t i = 0; i < k.params.size(); ++i)
                    o << ", a" << i;
                o << ");\n";
            }
            o << "    if (on_" << k.name << "_)\n        on_" << k.name << "_(on_"
              << k.name << "_ctx_";
            for (size_t i = 0; i < k.params.size(); ++i)
                o << ", a" << i;
            o << ");\n";
            // Its copies' Connections on the root (dilc review 2026-10-19 I7).
            {
                bool fanned = false;   // by name: the decls need not be one object
                for (const CallbackDecl* f : own_fans(info))
                    fanned = fanned || f->name == k.name;
                if (fanned)
                {
                    std::vector<std::string> names;
                    for (size_t i = 0; i < k.params.size(); ++i)
                        names.push_back("a" + std::to_string(i));
                    o << raw_emit("    ", "dil_ownfan_" + k.name + "_", k.params, names);
                }
            }
            const int si = signal_index(c, k.name);
            o << "    if (dil_connected_)\n    {\n        const void* dil_argv_[] = { nullptr";
            for (size_t i = 0; i < k.params.size(); ++i)
                o << ", &a" << i;
            o << " };\n        dil::emit_connected(*this, " << si << ", dil_argv_);\n    }\n";
            o << "}\n";
        }

        // ---- functions ------------------------------------------------------
        for (const FuncDecl& fn : c.funcs)
        {
            o << "\n" << cxx_type(fn.ret) << " " << c.name << "::fn_" << fn.name << "("
              << fn_params(fn, true) << ")" << (fn.writes ? "" : " const") << "\n{\n";
            if (fn.uses_ctx)
                o << "    (void)c;\n";
            if (fn.replaceable)
            {
                o << "    if (dil_over_" << fn.name << "_)\n        "
                  << (fn.ret == Type::Void ? "" : "return ") << "dil_over_" << fn.name << "_(dil_over_"
                  << fn.name << "_ctx_";
                for (const Param& pm : fn.params)
                    o << ", " << (fn.is_native ? "" : "p_") << pm.name;
                o << ");\n";
                if (fn.ret == Type::Void)
                    o << "    if (dil_over_" << fn.name << "_)\n        return;\n";
            }
            if (fn.is_native)
            {
                // const when it declares reads(...): a binding may call it, and
                // the C++ compiler is what stops it writing.
                const char* k = fn.writes ? "" : "const ";
                o << "    [[maybe_unused]] " << k << c.name << "& self = *this;\n";
                element_refs(o, info, "", k);
                native_body(o, fn.native, fn.native_line);
            }
            else
            {
                // A TestCase check that fails stops the function; one that
                // answers something answers its type's default.
                stop_returns_value_ = fn.ret != Type::Void;
                const_fn_           = !fn.writes;
                block(o, fn.body.stmts, fn.body, Ek{}, info, 1);
                dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                stop_returns_value_ = false;
                const_fn_           = false;
            }
            o << "}\n";
        }

        // ---- handlers -------------------------------------------------------
        for (const Element* e : info.elements)
            for (const Handler& h : e->handlers)
            {
                if (e->owning_repeat)
                    continue;   // emitted on its instance class instead
                o << "\n" << handler_ret(h) << " " << c.name << "::h" << h.index
                  << "_(" << handler_params(h) << ")\n{\n"
                     "    " << c.name << "& self = *static_cast<" << c.name << "*>(self_);\n";
                if (h.kind == HandlerKind::Destruction)
                    o << "    // This one runs from the destructor, where there is no frame.\n"
                         "    const dil::Ctx no_frame_{};\n"
                         "    const dil::Ctx& c = self.ctx_ ? *self.ctx_ : no_frame_;\n"
                         "    (void)c;\n";
                else
                    o << "    const dil::Ctx& c = *self.ctx_;   // in build(), or the last frame's between frames\n"
                         "    (void)c;\n"
                      << unused_params(h);

                if (h.is_native)
                {
                    element_refs(o, info, "self.", "");
                    native_body(o, h.native, h.native_line);
                }
                else
                {
                    stop_returns_value_ = handler_ret(h) != "void";
                    cur_handler_        = &h;
                    block(o, h.body.stmts, h.body, Ek{ "self.", false }, info, 1);
                    dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                    stop_returns_value_ = false;
                    cur_handler_        = nullptr;
                }
                if ((h.kind == HandlerKind::BackPressed || h.kind == HandlerKind::AppClosing) &&
                    (h.is_native || h.body.stmts.empty() ||
                     h.body.stmts.back()->kind != StmtKind::Return))
                    o << "    return false;   // fell off the end: the key was not taken\n";
                o << "}\n";
            }
        multi_hook_defs(o, c.name, multi_hooks(info, nullptr));
        fan_fn_defs(o, info, nullptr, c.name);

        // ---- connections ----------------------------------------------------
        for (size_t i = 0; i < info.connections.size(); ++i)
        {
            const Connection&   cn = info.connections[i];
            const CallbackDecl& k  = cn.global ? cn.global->signals[(size_t)cn.signal]
                                               : cn.from->callbacks[(size_t)cn.signal];
            o << "\nvoid " << c.name << "::dil_conn" << i
              << "_(void* self_, dil::HandleRef from_, const void* const* args_)\n{\n"
                 "    " << c.name << "& self = *static_cast<" << c.name << "*>(self_);\n"
                 "    (void)self;\n    (void)from_;\n";
            if (k.params.empty())
                o << "    (void)args_;\n";
            auto arg = [&](size_t p) {
                return "*static_cast<const " + cxx_type(k.params[p].type) + "*>(args_[" + std::to_string(p) + "])";
            };
            // Signal to signal: emitted with the first arguments it takes.
            if (!cn.fn)
            {
                const CallbackDecl& to = cn.fwd_global ? cn.fwd_global->signals[(size_t)cn.fwd_global_sig]
                                                       : c.callbacks[(size_t)cn.fwd_own];
                std::string args;
                for (size_t p = 0; p < to.params.size(); ++p)
                    args += (p ? ", " : "") + arg(p);
                if (cn.fwd_global)
                    o << "    " << cn.fwd_global->name << "::" << to.name << "(" << args << ");\n}\n";
                else
                    o << "    self.emit_" << to.name << "(" << args << ");\n}\n";
                continue;
            }
            std::string args;
            if (cn.fn->uses_ctx)
            {
                o << "    const dil::Ctx no_frame_{};\n"
                     "    const dil::Ctx& c = self.ctx_ ? *self.ctx_ : no_frame_;\n";
                args = "c";
            }
            if (cn.with_sender)
            {
                const Type& first = cn.fn->params[0].type;
                args += std::string(args.empty() ? "" : ", ") +
                        (first.comp ? "dil::Handle<" + first.name + ">(from_)" : std::string("from_"));
            }
            for (size_t p = 0; p < k.params.size(); ++p)
                args += std::string(args.empty() ? "" : ", ") + arg(p);
            o << "    self.fn_" << cn.fn->name << "(" << args << ");\n}\n";
        }

        // ---- sync -----------------------------------------------------------
        //
        // A `bind` reads app state every frame. In a preview build there is no
        // app: the panel owns those properties, so the reads are compiled out
        // rather than overwriting whatever was typed.
        o << "\nvoid " << c.name << "::dil_bind_sync_()\n{\n";
        bool any_bind = false;
        for (const PropDecl& p : c.props)
            if (!p.bind_native.empty() && p.type.kind != TypeKind::Model && p.type.kind != TypeKind::Table &&
                p.type.kind != TypeKind::Tree)
                any_bind = true;

        // A model<T> is not something the preview's panel can edit, so its
        // `bind` is read in both builds -- the preview's harness supplies it.
        for (const PropDecl& p : c.props)
        {
            if (p.bind_native.empty() ||
                (p.type.kind != TypeKind::Model && p.type.kind != TypeKind::Table && p.type.kind != TypeKind::Tree))
                continue;
            o << "    { " << cxx_type(p.type) << " const dil_v_ = (" << p.bind_native << ");\n"
                 "      if (" << p.name << "_ != dil_v_) set_" << p.name << "(dil_v_); }\n";
        }
        poll_models(o, info);
        created_polls(o, info, nullptr, nullptr);

        if (any_bind)
            o << "#ifndef DIL_PREVIEW\n";

        for (const PropDecl& p : c.props)
        {
            if (p.bind_native.empty() || p.type.kind == TypeKind::Model || p.type.kind == TypeKind::Table ||
                p.type.kind == TypeKind::Tree)
                continue;
            o << "    { const " << cxx_type(p.type) << " dil_v_ = (" << cxx_type(p.type)
              << ")(" << p.bind_native << ");\n"
                 "      if (" << p.name << "_ != dil_v_) set_" << p.name << "(dil_v_); }\n";
        }

        if (any_bind)
            o << "#else\n"
                 "    // DIL_PREVIEW: the host edits bound properties directly.\n"
                 "#endif\n";
        else if (!has_global(info) && !has_keyed(info) && !uses_models(info))
            o << "    // no `bind` properties\n";

        // Globals are read the same way in both builds: the preview's panel sets
        // them through the same setters an app would. Looked at only when
        // something a global can say moved (dil::globals_epoch()): unmoved,
        // each version below is the one already seen.
        if (any_global_slot(info))
            o << "    if (dil::globals_epoch() != seen_globals_ep_)\n    {\n"
                 "    seen_globals_ep_ = dil::globals_epoch();\n";
        for (const Slot& s : info.slots)
        {
            if (!s.is_global)
                continue;
            const std::string ver = std::string(s.global->name) + "::" +
                                    s.global->props[(size_t)s.global_prop].name + "_version()";
            o << "    { const uint32_t dil_v_ = " << ver << ";\n"
                 "      if (" << global_seen(s) << " != dil_v_)\n      {\n"
                 "          " << global_seen(s) << " = dil_v_;\n"
                 "          dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            for (int hi : s.changed_handlers)
                o << "          h" << hi << "_(this);\n";
            o << "      } }\n";
        }
        if (any_global_slot(info))
            o << "    }\n";
        // F4: a keyed native global function call, polled
        // every frame like the plain global properties just above -- its
        // key is a runtime expression, so unlike a plain global property
        // there is no single version this component could be told to
        // watch; the key is re-evaluated and looked up every time instead.
        for (const Slot& s : info.slots)
        {
            if (!s.is_keyed)
                continue;
            o << "    { const uint64_t dil_v_ = " << keyed_rev(s) << ";\n"
                 "      if (" << keyed_seen(s) << " != dil_v_)\n      {\n"
                 "          " << keyed_seen(s) << " = dil_v_;\n"
                 "          dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                 "      } }\n";
        }
        for (const Slot& s : info.slots)
        {
            if (!s.is_language)
                continue;
            o << "    { const uint32_t dil_v_ = dil::i18n::version();\n"
                 "      if (seen_language_ != dil_v_)\n      {\n"
                 "          seen_language_ = dil_v_;\n"
                 "          dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                 "      } }\n";
        }

        // The platform facts this component reads, each against
        // its own version counter, so a rotation does not dirty a binding that
        // only reads the clipboard.
        for (const Slot& s : info.slots)
        {
            if (!s.is_platform)
                continue;
            const std::string seen = "seen_platform" + std::to_string(s.platform_prop) + "_";
            o << "    { const uint32_t dil_v_ = " << platform_version_cxx(s.platform_prop) << ";\n"
                 "      if (" << seen << " != dil_v_)\n      {\n"
                 "          " << seen << " = dil_v_;\n"
                 "          dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                 "      } }\n";
        }

        // onActivated and onSuspended. The host moves the state
        // (dil::app::set_state()) from wherever its platform tells it; this is
        // where a screen hears about it. onActivated: the app became active,
        // from anything else. onSuspended: it stopped being visible at all --
        // suspended or hidden, from active or inactive -- which on Android is
        // the point after which the process may be killed without another
        // word; merely losing focus (a notification shade, a dialog over it)
        // is `inactive` and does not count. Run here, before this frame's
        // recompute, so whatever they write is shown in the same frame.
        {
            const Handler* on  = lifecycle_handler(info, HandlerKind::Activated);
            const Handler* off = lifecycle_handler(info, HandlerKind::Suspended);
            // Counted transitions rather than a sampled state: a host draws
            // nothing while it is in the background, so a suspension and the
            // activation that ended it can both happen between two frames. A
            // suspension is run before an activation, the order they happened.
            if (off)
                o << "    if (seen_app_off_ != dil::app::suspensions())\n    {\n"
                     "        seen_app_off_ = dil::app::suspensions();\n"
                     "        h" << off->index << "_(this);\n    }\n";
            if (on)
                o << "    if (seen_app_on_ != dil::app::activations())\n    {\n"
                     "        seen_app_on_ = dil::app::activations();\n"
                     "        h" << on->index << "_(this);\n    }\n";
        }

        // `persist property`. Watched rather than hooked into
        // every write path -- a setter, a handler, a state override and an
        // animation all move a property, and one compare a frame catches the
        // lot without any of them having to know about the store.
        for (const PropDecl& p : c.props)
        {
            if (!p.persist)
                continue;
            const std::string mem = p.is_alias ? p.name + "()" : p.name + "_";
            const std::string sav = p.name + "_";
            // A list is compared only when it may have moved -- its slot is
            // dirty, or its revision went on since the last look -- not
            // element by element every frame (dilc review 2026-10-19 I4).
            if (p.type.kind == TypeKind::List && !p.is_alias && p.slot >= 0)
            {
                const std::string id = g + "::" + slot_id(info.slots[(size_t)p.slot]);
                o << "    if (dil_saved_rev_" << p.name << "_ != dil_rev_" << p.name << "_ || dirty_.test("
                  << id << "))\n    {\n"
                     "        dil_saved_rev_" << p.name << "_ = dil_rev_" << p.name << "_;\n";
                o << "        if (" << (p.persist_cat.empty() ? "" : "dil_settings_loaded_ && ")
                  << "dil_saved_" << sav << " != " << mem << ")\n        {\n"
                     "            dil_saved_" << sav << " = " << mem << ";\n"
                     "            " << persist_store(p.type, persist_key_expr(c, p), mem) << "\n        }\n"
                     "    }\n";
                continue;
            }
            o << "    if (" << (p.persist_cat.empty() && !p.is_alias ? "" : "dil_settings_loaded_ && ")
              << "dil_saved_" << sav << " != " << mem << ")\n    {\n"
                 "        dil_saved_" << sav << " = " << mem << ";\n"
                 "        " << persist_store(p.type, persist_key_expr(c, p), mem) << "\n    }\n";
        }
        o << "}\n";

        // ---- work Dil.callLater() queued ------------------------------------
        //
        // At the end of the frame that asked for it, so what it changes is seen
        // in that frame. A function that queues more work goes round again, up
        // to a bound, and whatever is left waits for the next frame.
        if (!info.later.empty())
        {
            o << "\nbool " << c.name << "::dil_run_later_(const dil::Ctx& c)\n{\n"
                 "    (void)c;\n"
                 "    bool dil_ran_ = false;   // whether any queued function ran, here or below\n"
                 "    for (int dil_round_ = 0; dil_round_ < 8 && later_ != 0; ++dil_round_)\n    {\n"
                 "        const uint64_t dil_due_ = later_;\n"
                 "        later_ = 0;\n"
                 "        dil_ran_ = true;\n";
            for (size_t i = 0; i < info.later.size(); ++i)
            {
                const FuncDecl& fn = *info.later[i];
                o << "        if (dil_due_ & (1ull << " << i << "))\n"
                     "            fn_" << fn.name << "(" << (fn.uses_ctx ? "c" : "") << ");\n";
            }
            o << "        update(c);\n    }\n";
        }
        else
        {
            o << "\nbool " << c.name << "::dil_run_later_(const dil::Ctx& c)\n{\n"
                 "    (void)c;   // nothing here calls Dil.callLater\n"
                 "    bool dil_ran_ = false;   // whether any queued function ran below\n";
        }
        o << "    bool dil_held_ran_ = false;\n";
        for (const Element* e : info.elements)
            if (e->instance_of && e->instance_of->has_later && !e->owning_repeat)
                o << "    if (" << e->var << ".dil_run_later_(c))\n        dil_held_ran_ = true;\n";
        each_copy(o, info, nullptr, "if (dil_r_->dil_run_later_(c))\n            dil_held_ran_ = true;");
        // And what destroy() marked goes, before what was created runs its own.
        o << "    if (dil_created_.run_later(c))\n        dil_held_ran_ = true;\n";
        // What a held component's later work changed is read by this one's
        // bindings in the same frame, as its own later work's is. Only when
        // some ran: a recompute every frame for a queue that is nearly always
        // empty (a page holding a ComboBox) cost an app's grid a whole extra
        // recompute and layout -- the rows placed once more -- in every
        // scrolling frame (2026-10-31).
        o << "    if (dil_held_ran_)\n    {\n"
             "#if defined(DIL_HOOKS)\n"
             "        ++dil::counters().later_recomputes;\n"
             "#endif\n"
             "        update(c);\n"
             "        dil_ran_ = true;\n    }\n"
             "    return dil_ran_;\n";
        o << "}\n";

        // ---- work an on<Property>Changed block asks for --------------------
        //
        // A property's watcher runs in the frame its value changed, after the
        // recompute that changed it. What a watcher writes is recomputed in the
        // same frame, and may set something else off, up to a bound; whatever is
        // left waits for the next frame.
        o << "\nvoid " << c.name << "::dil_run_changed_(const dil::Ctx& c)\n{\n"
             "    (void)c;\n";
        {
            std::ostringstream ev;
            block_events_run(ev, info, nullptr);
            if (!ev.str().empty())
                o << "    bool dil_ran_ = false;   // what the blocks made or removed, announced\n"
                  << ev.str() << "    if (dil_ran_)\n        update(c);\n";
        }
        state_scripts(o, info);
        if (any_changed_handler(info))
        {
            // The bindings first, as far as they go: a watcher is run for
            // what its property comes to, not for what it was on the way. A
            // binding reading its own component's state and a property of an
            // instance that follows the same state is worked out before the
            // instance is, with what the instance had; what the instance
            // then comes to is found by the poll after this (build()), and
            // the binding worked out again -- after the watcher had been run
            // for the value in between, to be run for the right one a frame
            // later (review 2026-11-11, the data-flow fuzzer). So the poll
            // and the recompute it asks for are done here first.
            const std::vector<const PropDecl*> told = told_props(info);
            o << "    for (int dil_round_ = 0; dil_round_ < 8 && changed_.any(); ++dil_round_)\n    {\n"
                 "        for (int dil_s0_ = 0; dil_s0_ < 4 && (dil_poll_scroll_() || dil_pending_()); ++dil_s0_)\n"
                 "            update(c);\n"
                 "        const dil::Bits<" << info.words << "> dil_due_ = changed_;\n"
                 "        changed_.clear();\n";
            for (const PropDecl* tp : told)
            {
                const Slot& s = info.slots[(size_t)tp->slot];
                o << "        const bool dil_new_" << tp->name << "_ = dil_due_.test(" << g << "::" << slot_id(s)
                  << ") && !(dil_told_" << tp->name << "_ == " << tp->name << "_);\n"
                     "        if (dil_new_" << tp->name << "_)\n"
                     "            dil_told_" << tp->name << "_ = " << tp->name << "_;\n";
            }
            for (const Element* e : info.elements)
                for (const Handler& h : e->handlers)
                {
                    if (h.kind != HandlerKind::Changed || e->owning_repeat)
                        continue;
                    const Slot& s = info.slots[(size_t)h.prop->slot];
                    if (std::find(told.begin(), told.end(), h.prop) != told.end())
                        o << "        if (dil_new_" << h.prop->name << "_)\n"
                             "            h" << h.index << "_(this);\n";
                    else
                        o << "        if (dil_due_.test(" << g << "::" << slot_id(s) << "))\n"
                             "            h" << h.index << "_(this);\n";
                }
            o << "        update(c);\n    }\n";
        }
        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat)
                o << "    " << e->var << ".dil_run_changed_(c);\n";
        each_copy(o, info, nullptr, "dil_r_->dil_run_changed_(c);");
        o << "    dil_created_.run_changed(c);\n";
        o << "}\n";

        repeat_defs(o, info);
        block_handler_defs(o, info, nullptr);
        animation_defs(o, info);

        // ---- flush ----------------------------------------------------------
        chain_defs(o, info, nullptr, c.name, Ek{});
        o << "\nvoid " << c.name << "::flush(const dil::Ctx& c, int level)\n{\n";
        // `property T p <=> <id>.w`: p starts as w is, before the first
        // recompute gives w the value of p.
        if (any_twoway_first(c))
        {
            o << "    if (!dil_linked_)   // two-way properties start as what they are linked to\n"
                 "    {\n"
                 "        dil_linked_ = true;\n";
            for (const PropDecl& p : c.props)
                if (p.twoway && p.twoway_first)
                    o << "        " << p.name << "_ = " << ex(*p.twoway, Ek{}) << ";\n"
                      << "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                      << slot_id(info.slots[(size_t)p.slot]) << "]);\n";
            o << "    }\n";
        }
        o << "    const uint64_t* const due = " << g << "::kLevels[level];\n"
             "    if (!dirty_.intersects(due))\n        return;\n";
        // A slot of an earlier pass may be dirty again by now: a holder's own
        // later pass wrote a property after this component's earlier pass had
        // run (a TextField's gapWidth, which reads the field's width, into its
        // TextFieldBox). Recomputed first, or this pass's bindings read its old
        // value and clear their own bits -- and the earlier slot, recomputed
        // next frame, dirties nothing, so they stayed wrong (the outlined
        // field's gap, 2026-12-20).
        if (info.passes > 0)
            o << "    for (int dil_lv_ = 0; dil_lv_ < level; ++dil_lv_)\n"
                 "        if (dirty_.intersects(" << g << "::kLevels[dil_lv_]))\n"
                 "            flush(c, dil_lv_);\n";
        o << "#if defined(DIL_HOOKS)\n"
             "    ++dil_debug_.flushes;\n"
             "    for (int dil_w_ = 0; dil_w_ < " << info.words << " && dil_w_ < 8; ++dil_w_)\n"
             "        dil_debug_.dirty[dil_w_] |= dirty_.w[dil_w_] & due[dil_w_];\n"
             "#endif\n"
             "    if (dirty_.intersects_both(due, " << g << "::kLayoutMask))\n"
             "        layout_dirty_ = true;\n"
             "    (void)c;\n\n";
        chain_resets(o, info, nullptr);
        // A list's revision: what a holder watching it compares, rather than
        // every element of it each frame. Its slot goes dirty whenever the
        // list is written, and is cleared on the pass that is due.
        for (const PropDecl& p : c.props)
            if (p.type.kind == TypeKind::List && !p.is_alias && p.slot >= 0)
            {
                const std::string id = slot_id(info.slots[(size_t)p.slot]);
                o << "    if (dirty_.test(" << g << "::" << id << ") && ((due[" << g << "::" << id
                  << " / 64] >> (" << g << "::" << id << " % 64)) & 1u))\n"
                     "        ++dil_rev_" << p.name << "_;\n";
            }
        o << "    switch (level)\n    {\n";
        const std::map<int, std::string> seen_marks = geo_seen_marks(info, g, nullptr, "        ");
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            o << "    case " << lv << ":\n";
            for (int idx : info.order)
            {
                const Slot& s = info.slots[(size_t)idx];
                if (s.level != lv || (s.elem && s.elem->owning_repeat))
                    continue;   // a delegate's bindings run on each of its instances
                std::string stmt = slot_stmt(s, info);
                std::string rl   = relayout_stmt(s, Ek{}, info) + paint_stmt(s, Ek{}, info);
                names_only_when_wanted(s, stmt, rl);
                if (stmt.empty() && rl.empty())
                    continue;
                {
                    const auto sm = seen_marks.find(idx);
                    if (sm != seen_marks.end())
                        o << sm->second;
                }
                const std::string broken = s.breakable ? "!broken_.test(" + g + "::" + slot_id(s) + ")"
                                                       : std::string();
                const int dline = opt_.debug_lines ? slot_line(s) : 0;
                dl::at(o, dline > 0, dline);
                if (rl.empty())
                {
                    o << "        if (dirty_.test(" << g << "::" << slot_id(s) << ")"
                      << (broken.empty() ? std::string() : " && " + broken) << ")\n"
                         "            " << stmt << "\n";
                    dl::cpp(o, dline > 0);
                    continue;
                }
                o << "        if (dirty_.test(" << g << "::" << slot_id(s) << "))\n        {\n";
                if (!stmt.empty() && broken.empty())
                    o << "            " << write_then_mark(stmt, rl, "            ");
                else
                {
                    if (!stmt.empty())
                        o << "            " << "if (" + broken + ")\n                " << stmt << "\n";
                    o << "            " << rl << "\n";
                }
                o << "        }\n";
                dl::cpp(o, dline > 0);
            }
            o << "        break;\n";
        }
        o << "    default:\n        break;\n    }\n\n"
             "    dirty_.clear_mask(due);\n}\n";

        // ---- driving the components inside this one -------------------------
        //
        // A component held by another does not lay itself out, paint itself or
        // see taps of its own: its root is an item in the parent's tree, so the
        // parent's passes do all three. What it still owns is its own reactive
        // state, so the parent drives that, level by level, and takes back
        // whether the layout has to run again.
        std::vector<const Element*> instances;
        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat)   // a copy drives the ones it holds
                instances.push_back(e);

        o << "\nvoid " << c.name << "::dil_attach_(const dil::Ctx* c)\n{\n"
             "    ctx_ = c;\n"
             "    dil_created_.attach(c);\n";
        each_copy(o, info, nullptr, "dil_r_->dil_attach_(c);");
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_attach_(c);\n";
        o << "}\n";

        // Parked by a holder (dilc review 2026-10-19, fix rep): what links it
        // to a global's signal undone, in it, its copies and its instances --
        // and done again when it is taken back. Only where there is any.
        if (c.has_park)
            for (const char* which : { "park", "unpark" })
            {
                const bool un = std::string(which) == "park";
                o << "\nvoid " << c.name << "::dil_" << which << "_()\n{\n";
                for (const Element* e : info.elements)
                    if (!e->owning_repeat)
                        for (const Handler& h : e->handlers)
                            if (h.kind == HandlerKind::Signal && h.signal_global)
                            {
                                if (un)
                                    o << "    gsl" << h.index << "_.detach();\n";
                                else
                                    hook_handler(o, c.name, *e, h, "this");
                            }
                each_copy(o, info, nullptr, un ? "dil_r_->dil_unlink_();" : "dil_r_->dil_relink_();");
                for (const Element* e : instances)
                    if (e->instance_of->has_park)
                        o << "    " << e->var << ".dil_" << which << "_();\n";
                o << "}\n";
            }

        o << "\nvoid " << c.name << "::dil_sync_(const dil::Ctx& c)\n{\n"
          << (info.comp->quiet_sync ? "    dil_sync_ep_ = dil::globals_epoch();   // what dil_sync_if_() compares\n" : "") <<
             "    dil_held_ = true;\n"
             "    if (c.scale != last_scale_)\n    {\n"
             "        last_scale_ = c.scale;\n"
             "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::S_scale_]);\n"
             "    }\n"
             "    // Nested, the box this component was given is its root's frame,\n"
             "    // as the parent's last layout left it. Only a new size is news:\n"
             "    // what a binding reads of a position is relative to its parent,\n"
             "    // and the root's own is measured from this box, so moving the\n"
             "    // whole component -- a page sliding in -- changes none of them.\n"
             "    // (A move was every geometry binding again, each frame.)\n"
             "    if (" << root << ".frame.w != last_bounds_.w || " << root << ".frame.h != last_bounds_.h)\n"
             "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::S_bounds_]);\n"
             "    last_bounds_ = " << root << ".frame;\n";
        geo_watch_checks(o, info, g);
        o << "    dil_bind_sync_();\n"
             "    // What was created into this component's containers: driven like what\n"
             "    // the .dil wrote, and laid out again when the set of them changes.\n"
             "    dil_created_.sync(c);\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "    }\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_if_(c, dil_hidden_in_ || !" << info.comp->root->var << ".visible);\n";
        each_copy(o, info, nullptr, "dil_r_->dil_sync_(c);");
        o << "}\n";

        o << "\nbool " << c.name << "::dil_flush_(const dil::Ctx& c, int level)\n{\n";
        const bool can_rest = can_rest_(info);
        if (can_rest)
            o << "    // Nothing marked here or in what it holds since a look found nothing to\n"
                 "    // do, and nothing every component reads has moved: nothing to do now --\n"
                 "    // a page not shown, a control at rest (dil::Wake).\n"
                 "    if (!dil_awake_())\n    {\n"
                 "#if defined(DIL_HOOKS)\n"
                 "        ++dil::detail::g_flush_skips;\n"
                 "#endif\n"
                 "        return false;\n    }\n";
        if (info.any_a11y_name)
            o << "    // A screen reader just started: what Accessible.name and .description\n"
                 "    // say, left unwritten until now, is worked out again -- here and, as the\n"
                 "    // bits are handed on below, in every copy.\n"
                 "    if (level == 0 && dil::a11y::names_generation() != seen_names_)\n    {\n"
                 "        seen_names_ = dil::a11y::names_generation();\n"
                 "        dirty_.or_mask(" << c.name << "_g::kA11yNameMask);\n    }\n";
        else if (info.comp->names_below)
            o << "    // A screen reader just started: nothing here is a name, but what this\n"
                 "    // holds names things, and is reached below (Component::names_below).\n"
                 "    if (level == 0)\n"
                 "        seen_names_ = dil::a11y::names_generation();\n";
        if (follows_in(info, nullptr))
            o << "    // What the models said since the last recompute, before anything reads\n"
                 "    // the copies. No handler is running here.\n"
                 "    if (level == 0)\n"
                 "        dil_models_();\n";
        if (!blocks_in(info, nullptr).empty() || any_creatable(info))
        {
            o << "    // Every copy shares this component's slot table, so what went\n"
                 "    // dirty out here goes dirty in each of them too -- in the copies of\n"
                 "    // each block that evaluates any of it.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy_share(o, info, nullptr);
            if (any_creatable(info))
                o << "    dil_created_.share(dirty_.w);   // copies of an inline Component, created\n";
            o << "    }\n";
        }
        o << "    // A component holding this one may need more layout passes than this\n"
             "    // one does, and then it drives levels this component has no bindings\n"
             "    // at. Its own level table stops at kPasses.\n"
             "    if (level <= " << g << "::kPasses)\n"
             "        flush(c, level);\n"
             "    bool dil_need_ = layout_dirty_;\n"
             "    layout_dirty_ = false;   // reported to whoever owns the layout\n"
             "    // A picture decoded on a worker has landed, or failed to: it wants a\n"
             "    // different size now than the one the layout was told, and whatever reads\n"
             "    // where things ended up has to look again.\n"
             "    if (dil::content_revision() != seen_content_)\n    {\n"
             "        seen_content_ = dil::content_revision();\n"
             "        dirty_.or_mask(" << g << "::kGeomReadMask);\n"
             "        dil_need_ = true;\n"
             "    }\n";
        measure_checks_open(o, info, nullptr);
        each_copy_flush(o, info, nullptr);
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_flush_if_(c, level))\n        dil_need_ = true;\n";
        o << "    if (dil_created_.flush(c, level))\n        dil_need_ = true;\n";
        measure_checks(o, info, nullptr);
        // A block made copies in this flush: they measured as nothing when
        // what reads a size here ran, and have their sizes now that they have
        // flushed, so those readers run again before the layout (dilc review
        // 2026-10-21b, #1: a `for` that grew left `implicitHeight: col.height`
        // where it was, the stale value being the old one).
        if (!info.repeats.empty())
            o << "    if (dil_grew_)\n    {\n"
                 "        dil_grew_ = false;\n"
                 "        dirty_.or_mask(" << g << "::kGeomReadMask);\n"
                 "        if (dil_flush_(c, level))\n            dil_need_ = true;\n"
                 "    }\n";

        // A component held by another is driven through these rather than
        // through build(), so Component.onCompleted runs here too -- once, at
        // the end of the first pass, when what it reads has been computed.
        if (lifecycle_handler(info, HandlerKind::Completed) || late_persist(c))
            o << "    if (!completed_ && level == 0 && ctx_)\n    {\n"
                 "        completed_ = true;\n"
              << late_persist_loads(c, "        ")
              << lifecycle_calls(info, HandlerKind::Completed, "        ") <<
                 "        dil_need_ = true;   // whatever it wrote is recomputed this frame\n"
                 "    }\n";
        if (any_anim_elem(info))
            o << "    dil_settled_ = true;   // what an animation reads has been computed\n";
        if (can_rest)
        {
            // At rest once nothing is left: no bit at any level, no layout
            // asked for, nothing created into it, every instance at rest,
            // and onCompleted run.
            // The levels' bits only, as dil_pending_(): set_all() in the
            // constructor sets the words' unused bits too, which no level clears.
            o << "    {\n        bool dil_rest_ = !layout_dirty_ && dil_created_.empty()";
            for (const Element* e : instances)
                o << " && !" << e->var << ".dil_wake_.set";
            if (lifecycle_handler(info, HandlerKind::Completed) || late_persist(c))
                o << " && completed_";
            if (!info.repeats.empty())
                o << " && !dil_grew_";
            for (const Element* rep : blocks_in(info, nullptr))
            {
                if (follows_model(*rep))
                    o << " && !rep" << rep->repeat_index << "_q_.pending()";
                if (block_handler_of(*rep, true))
                    o << " && " << rep_vec(*rep) << "added_.empty()";
                if (block_handler_of(*rep, false))
                    o << " && " << rep_vec(*rep) << "removed_.empty()";
            }
            o << ";\n";
            // Every copy at rest: one given a row, or marked by what it holds,
            // marks this component through its link (dil::Wake::link).
            for (const Element* rep : blocks_in(info, nullptr))
                o << "        for (auto* dil_r_ : " << rep_vec(*rep) << ")\n"
                     "            if (dil_r_->dil_wake_.set)\n                dil_rest_ = false;\n";
            o << "        for (int dil_l0_ = 0; dil_rest_ && dil_l0_ <= " << g << "::kPasses; ++dil_l0_)\n"
                 "            if (dirty_.intersects(" << g << "::kLevels[dil_l0_]))\n"
                 "                dil_rest_ = false;\n"
                 "        if (dil_rest_)\n            dil_wake_.set = false;\n    }\n";
        }
        o << "    return dil_need_;\n}\n";

        // What is held here is polled first, so a binding reading a
        // property an instance changes itself -- a Button's `down` -- sees it
        // in the frame it changed rather than the one after.
        // Held, it recomputes before its holder lays it out: what the layout
        // then moved -- its own box, a size a binding reads -- is asked about
        // after it, and the frame recomputes once more rather than leaving it
        // to the next frame (which, on a phone that draws only when asked,
        // might not come).
        o << "\nbool " << c.name << "::dil_geo_moved_()\n{\n"
             "    // Hidden, it is not laid out: nothing in it, or in what it holds, has\n"
             "    // moved (its sync still compares, should that change).\n"
             "    if (!" << root << ".visible)\n        return false;\n";
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_geo_moved_())\n        return true;\n";
        each_copy(o, info, nullptr, "if (dil_r_->dil_geo_moved_())\n            return true;");
        o << "    if (dil_held_ && (" << root << ".frame.w != last_bounds_.w || " << root
          << ".frame.h != last_bounds_.h))\n        return true;\n";
        for (const std::string& cond : geo_watch_conds(info))
            o << "    if (" << cond << ")\n        return true;\n";
        o << "    return false;\n}\n";

        o << "\nbool " << c.name << "::dil_poll_scroll_()\n{\n    bool dil_moved_ = false;\n";
        each_copy(o, info, nullptr, "if (dil_r_->dil_poll_scroll_())\n            dil_moved_ = true;");
        for (const Element* e : instances)
            if (e->instance_of->has_scroll)
                o << "    if (" << e->var << ".dil_poll_scroll_())\n        dil_moved_ = true;\n";
        if (scroll)
            o << "    if (dil_poll_own_())\n        dil_moved_ = true;\n";
        o << "    if (dil_created_.poll())\n        dil_moved_ = true;\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "        dil_moved_ = true;\n    }\n";
        created_polls(o, info, nullptr, "dil_moved_");
        o << "    return dil_moved_;\n}\n";

        o << "\nbool " << c.name << "::dil_pending_() const\n{\n";
        if (can_rest_(info))
            o << "    if (!dil_awake_())\n        return false;   // at rest: nothing here or below\n";
        o << "    if (layout_dirty_)\n        return true;\n"
             "    for (int dil_l0_ = 0; dil_l0_ <= " << g << "::kPasses; ++dil_l0_)\n"
             "        if (dirty_.intersects(" << g << "::kLevels[dil_l0_]))\n            return true;\n";
        for (const Element* rep : blocks_in(info, nullptr))
        {
            if (follows_model(*rep))
                o << "    if (rep" << rep->repeat_index << "_q_.pending())\n        return true;\n";
            if (block_handler_of(*rep, true))
                o << "    if (!" << rep_vec(*rep) << "added_.empty())\n        return true;\n";
            if (block_handler_of(*rep, false))
                o << "    if (!" << rep_vec(*rep) << "removed_.empty())\n        return true;\n";
        }
        each_copy(o, info, nullptr, "if (dil_r_->dil_awake_() && dil_r_->dil_pending_())\n            return true;");
        for (const Element* e : instances)
            o << "    if (" << e->var << ".dil_awake_() && " << e->var << ".dil_pending_())\n        return true;\n";
        o << "    if (dil_created_.pending())\n        return true;\n"
             "    return false;\n}\n";

        // A watcher's property written after dil_run_changed_() had looked
        // this frame: by a timer (the tick comes after), by a recompute later
        // in the frame -- the holder's binding giving an instance a value its
        // own handler made --, by a handler of something run after it. Nothing
        // was pending by then, so no frame was asked for, and on a host that
        // draws only the frames it is asked for the handler waited for the
        // next touch (review 2026-11-15: three components handing a value on
        // by on<P>Changed stopped at the second after a key). The same for
        // what a frame's eight rounds left: a handler counting to a hundred
        // goes on in the next frame, and two that set each other off for
        // ever keep the screen drawing, as STATE_AND_DATA_FLOW.md says.
        o << "\nbool " << c.name << "::dil_watch_due_() const\n{\n";
        if (any_changed_handler(info))
            o << "    if (changed_.any())\n        return true;\n";
        each_copy(o, info, nullptr, "if (dil_r_->dil_watch_due_())\n            return true;");
        for (const Element* e : instances)
            if (e->instance_of->has_watch)   // a Label, a background: nothing in it can wait
                o << "    if (" << e->var << ".dil_watch_due_())\n        return true;\n";
        o << "    return dil_created_.watch_due();\n}\n";

        if (c.has_anim)
            step_def(o, info, c.name, nullptr, instances);
        spec_defs(o, info);
        machine_defs(o, info);

        // ---- update / layout ------------------------------------------------
        o << "\nvoid " << c.name << "::update(const dil::Ctx& c)\n{\n"
             "    bool dil_need_ = dil_flush_(c, 0);\n"
             "    // What was created here may need more passes than the .dil does.\n"
             "    const int dil_passes_ = dil::max_of(" << g << "::kPasses, dil_created_.passes());\n"
             "    // A layout the runtime was asked for while that ran -- a StackLayout\n"
             "    // whose `currentIndex:` binding named another page -- is this frame's.\n"
             "    if (dil_passes_ >= 1 && dil::layout_requests() != seen_layout_req_)\n    {\n"
             "        seen_layout_req_ = dil::layout_requests();\n"
             "        dil_need_        = true;\n    }\n"
             "    for (int pass = 1; pass <= dil_passes_; ++pass)\n    {\n"
             "        if (dil_need_)\n        {\n"
             "            // A component held by another is laid out by the one that\n"
             "            // holds it: its root is not the screen, and arranging it into\n"
             "            // the screen's bounds would put it wherever the screen is.\n"
             "            if (dil_held_)\n"
             "                layout_dirty_ = true;\n"
             "            else\n"
             "                layout(c);\n"
             "            dil_need_ = false;\n"
             "        }\n"
             "        if (dil_flush_(c, pass))\n"
             "            dil_need_ = true;\n"
             "    }\n"
             "    if (dil_held_ && dil_need_)\n"
             "        layout_dirty_ = true;   // the holder lays out what still wants it\n"
             "}\n";

        // Measures and arranges only what changed since the last pass
        // ("Incremental layout" in dil_item.cpp); with the check on, lays out
        // the whole tree after that and records whatever the two disagree on.
        o << "\nvoid " << c.name << "::layout(const dil::Ctx& c)\n{\n"
             "#if defined(DIL_HOOKS)\n"
             "    ++dil_debug_.layout_passes;\n"
             "#endif\n"
             "    dil::layout_begin(c, dil_layout_env_);\n"
             "    dil_lay_out_(c);\n"
             "    if (dil::layout_check())\n    {\n"
             "        dil::layout_check_begin();\n"
             "        dil_lay_out_(c);\n"
             "        dil::layout_check_end();\n"
             "    }\n}\n";

        o << "\nvoid " << c.name << "::dil_lay_out_(const dil::Ctx& c)\n{\n"
             "    dil::Constraints con;\n"
             "    con.max_w = c.bounds.w;\n"
             "    con.max_h = c.bounds.h;\n"
             "    " << root << ".measure(c, con);\n"
             "    " << root << ".resolve_mirror(false, false);   // nothing above the root hands anything down\n"
             "    " << root << ".apply_language_mirror_default(dil::i18n::is_rtl(dil::i18n::current_language()));\n"
             "    " << root << ".arrange_to(c, c.bounds);\n"
             "    // What is drawn over the screen -- a menu, a dialog -- is placed by its\n"
             "    // layer, not by the tree, and what reads where it ended up reads it now.\n"
             "    dil::overlay::layout(c);\n}\n";

        // ---- poll_scroll ----------------------------------------------------
        if (scroll)
        {
            o << "\nbool " << c.name << "::dil_poll_own_()\n{\n    bool moved = false;\n"
                 "    const bool dil_first_ = !dil_polled_;   // see dil_polled_\n"
                 "    dil_polled_ = true;\n"
                 "    (void)dil_first_;\n";
            poll_models(o, info, "moved");
            for (const Slot& s : info.slots)
            {
                if (s.is_poll && !s.elem->owning_repeat)
                {
                    const std::string seen = poll_seen(s);
                    const std::string got  = s.through_base ? through_poll_read(s) : poll_read(s);
                    o << "    if (" << got << " != " << seen << " || dil_first_)\n    {\n"
                         "        const bool differs_ = " << got << " != " << seen << ";\n"
                         "        " << seen << " = " << got << ";\n"
                         "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s)
                      << "]);\n"
                         "        moved = true;\n"
                         "        if (differs_)\n        {\n";
                    // `on<Prop>Changed` written on the instance, run once
                    // the new value is the one it reads -- for a change, not
                    // for the first look's re-read.
                    changed_calls(o, info, s, got);
                    o << "        }\n    }\n";
                    continue;
                }
                if (s.is_shown && !s.elem->owning_repeat)
                {
                    const std::string seen = "seen_shown_" + s.elem->var;
                    const std::string now  = element_item(*s.elem, "") + ".effective_visible()";
                    o << "    if (" << now << " != " << seen << " || dil_first_)\n    {\n"
                         "        " << seen << " = " << now << ";\n"
                         "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                         "        moved = true;\n"
                         "    }\n";
                    continue;
                }
                if (s.is_enabled && !s.elem->owning_repeat)
                {
                    const std::string seen = "seen_enabled_" + s.elem->var;
                    const std::string now  = element_item(*s.elem, "") + ".effective_enabled()";
                    o << "    if (" << now << " != " << seen << " || dil_first_)\n    {\n"
                         "        " << seen << " = " << now << ";\n"
                         "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                         "        moved = true;\n"
                         "    }\n";
                    continue;
                }
                // A Flickable inside a delegate or a Component (its ScrollBar
                // reads its position) belongs to that copy, whose own
                // dil_poll_scroll_() polls it; the root holds no such member.
                if (!s.is_scroll || s.elem->owning_repeat)
                    continue;
                const std::string v = s.elem->var;
                o << "    if (" << v << scroll_probe(*s.elem) << " != seen_" << v << " || dil_first_)\n    {\n";
                // Only a handler reads it: unread, it was -Wunused-variable in
                // every app with a scroll and no onXChanged on it.
                if (!s.changed_handlers.empty())
                    o << "        const bool differs_ = " << v << scroll_probe(*s.elem) << " != seen_" << v << ";\n";
                o << "        seen_" << v << " = " << v << scroll_probe(*s.elem) << ";\n"
                     "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                     "        moved = true;\n";
                if (!s.changed_handlers.empty())
                {
                    o << "        if (differs_)\n        {\n";
                    for (int hi : s.changed_handlers)
                        o << "            h" << hi << "_(this);\n";
                    o << "        }\n";
                }
                o << "    }\n";
            }
            o << "    return moved;\n}\n";
        }

        // ---- build ----------------------------------------------------------
        o << "\nvoid " << c.name << "::build(dil::Ctx& c)\n{\n"
             "    dil_attach_(&c);\n"
             "    // Global signals emitted between frames, now that every component\n"
             "    // here can run a handler.\n"
             "    dil::run_deferred_to_frame();\n"
             "#if defined(DIL_HOOKS)\n"
             "    // A frame's counters belong to the frame; the runtime's are\n"
             "    // global, so they are zeroed here rather than by the host.\n"
             "    dil_debug_ = dil::DebugState{};\n"
             "    dil::counters() = dil::Counters{};\n"
             "#endif\n\n"
             "    if (c.scale != last_scale_)\n    {\n"
             "        last_scale_ = c.scale;\n"
             "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::S_scale_]);\n"
             "    }\n"
             "    if (c.bounds.x != last_bounds_.x || c.bounds.y != last_bounds_.y ||\n"
             "        c.bounds.w != last_bounds_.w || c.bounds.h != last_bounds_.h)\n    {\n"
             "        last_bounds_ = c.bounds;\n"
             "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::S_bounds_]);\n"
             "    }\n";
        geo_watch_checks(o, info, g);
        // The frame logs' split of a build (dil::phase_mark; tools/scene-graph-measure).
        o << "    dil::phase_mark(dil::kPhaseDeferred);\n";
        o << "\n";
        if (c.has_anim)
            o << "    // Animations first: whatever they moved is recomputed below, in this frame.\n"
                 "    dil_step_anims_(c);\n"
                 "    dil::phase_mark(dil::kPhaseAnims);\n\n";
        o << "    // Input is routed before the recompute, against last frame's\n"
             "    // rectangles, so whatever a handler changes is visible in this frame\n"
             "    // rather than the next one.\n"
             "    dil::route_input(c, " << root << ");\n"
             "    // A position the runtime wrote itself -- a MouseArea dragging its\n"
             "    // target -- is laid out this frame.\n"
             "    if (dil::layout_requests() != seen_layout_req_)\n    {\n"
             "        seen_layout_req_ = dil::layout_requests();\n"
             "        layout_dirty_    = true;\n    }\n"
             "    // A font changed since the last layout (set_app_font(), a FontLoader\n"
             "    // landing): nothing marks an item for it, so lay out, and\n"
             "    // layout_begin() measures everything again.\n"
             "    if (dil_layout_env_.seen && dil_layout_env_.font_gen != dil::font::generation())\n"
             "        layout_dirty_ = true;\n"
             "    dil::phase_mark(dil::kPhaseInput);\n"
             "    // A scroll position a handler wrote (a zoom's contentX) is read in\n"
             "    // this recompute, with whatever else the handler wrote: read only\n"
             "    // after the tick, a graph bound to it was painted a frame with the\n"
             "    // new zoom and the old pan -- and kept that way when no frame followed.\n"
             "    // Not before the first recompute: a watch polled then (a `<=>`) would\n"
             "    // see a value its binding has not given it yet, and pass that on.\n"
             "    if (dil_frame_seen_)\n"
             "        dil_poll_scroll_();\n\n"
             "    dil_bind_sync_();\n"
             "    // What was created into this component's containers: driven like what\n"
             "    // the .dil wrote, and laid out again when the set of them changes.\n"
             "    dil_created_.sync(c);\n"
             "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
             "        seen_created_ = dil_created_.revision_all();\n"
             "        layout_dirty_ = true;\n"
             "    }\n";
        for (const Element* e : instances)
            o << "    " << e->var << ".dil_sync_if_(c, dil_hidden_in_ || !" << info.comp->root->var << ".visible);\n";
        each_copy(o, info, nullptr, "dil_r_->dil_sync_(c);");
        o << "    const bool dil_worked_ = dil_pending_();   // this frame recomputes something\n"
             "    update(c);\n";

        if (lifecycle_handler(info, HandlerKind::Completed) || late_persist(c))
            o << "\n    // Once the first recompute has run, so what it reads is settled.\n"
                 "    if (!completed_)\n    {\n"
                 "        completed_ = true;\n"
              << late_persist_loads(c, "        ")
              << lifecycle_calls(info, HandlerKind::Completed, "        ") <<
                 "        update(c);\n    }\n";

        // Before any watcher is run, anywhere in the tree: what a binding reads
        // of an instance (polled) is brought up to what the instance came to
        // in this recompute, and what that moves worked out. A component is
        // recomputed before the instances it holds, so a binding reading an
        // instance's property -- and whatever is given it: a sibling
        // instance's input, a copy's property -- has what the instance had
        // before. dil_run_changed_() only settles that for a component with
        // a watcher of its own due, so a handler inside an instance, and a
        // copy's first look (which is no change), took the value in between
        // and were run again for the right one (review 2026-11-12, the
        // equivalent-forms fuzzer). Only in a frame that recomputed anything.
        o << "    if (dil_worked_)\n"
             "        for (int dil_s0_ = 0; dil_s0_ < 4 && (dil_poll_scroll_() || dil_pending_()); ++dil_s0_)\n"
             "            update(c);\n"
             "    dil::phase_mark(dil::kPhaseSync);\n"
             "    dil_run_changed_(c);   // whatever watched a property that changed\n"
             "    dil::phase_mark(dil::kPhaseChanged);\n"
             "\n    // Scroll inertia, and anything else that moves on its own.\n"
             "    " << root << ".tick(c);\n"
          << (ticks_detached(info, nullptr) ? "    dil_tick_detached_(c);   // an Instantiator's copies\n" : "") <<
             "    dil::tick_unreached_timers(c);   // a Timer in a hidden item or a closed popup\n"
             "    bool dil_again_ = dil_poll_scroll_();   // bindings that read a scroll position\n"
             "    if (dil_pending_())\n"
             "        dil_again_ = true;   // and what a timer's handler wrote, this frame\n"
             "    if (dil_again_)\n"
             "        update(c);\n"
             "    dil::phase_mark(dil::kPhaseTick);\n"
             "    // The app's other windows laid out now, at their own scale and size\n"
             "    // (a desktop host's hook; nothing elsewhere): what their geometry\n"
             "    // moves is settled below, in this frame, not in theirs.\n"
             "    dil::lay_out_windows(c);\n";
        o << "    // What this frame's layout moved under a held component's bindings\n"
             "    // -- a canvas a zoom made wider, read as a Flickable's contentWidth --\n"
             "    // is recomputed now, not a frame late (or never, with no frame after).\n"
             "    // Again while that moves something further down (a list's new rows\n"
             "    // given their width, then what is placed from it): one pass left the\n"
             "    // next level to the next frame, which painted half settled first --\n"
             "    // a clear button drawn at x 0 for a frame, a label above its button\n"
             "    // (Files, 2026-11-17). A few passes at most: what never settles still\n"
             "    // asks for the next frame below.\n"
             "    for (int dil_g_ = 0; dil_g_ < 4 && dil_geo_moved_(); ++dil_g_)\n    {\n";
        for (const Element* e : instances)
            o << "        " << e->var << ".dil_sync_if_(c, dil_hidden_in_ || !" << info.comp->root->var << ".visible);\n";
        {
            // each_copy writes at the function's depth; this is a block deeper.
            std::ostringstream copies;
            each_copy(copies, info, nullptr, "dil_r_->dil_sync_(c);");
            std::istringstream lines(copies.str());
            for (std::string line; std::getline(lines, line);)
                o << "    " << line << "\n";
        }
        o << "        update(c);\n"
             "        // What the instances worked out just now from where things ended\n"
             "        // up -- a size read from their own box -- is what this component's\n"
             "        // bindings read of them, polled: looked at again, and recomputed in\n"
             "        // this frame rather than the next (2026-11-01: the frame late it was).\n"
             "        if (dil_poll_scroll_())\n"
             "            update(c);\n"
             "        // Only when something was marked since they last were.\n"
             "        dil::lay_out_windows_again(c);\n"
             "    }\n"
             "    if (dil_geo_moved_())\n"
             "        dil::want_next_frame();\n"
             "    dil::phase_mark(dil::kPhaseGeo);\n";
        o << "    dil_run_later_(c);   // whatever Dil.callLater() queued this frame\n"
             "\n    // Written after this frame's recompute -- by a timer, by a handler\n"
             "    // watching a change, by Dil.callLater() -- and so shown in the next.\n"
             "    if (dil_pending_() || dil_watch_due_())\n"
             "        dil::want_next_frame();\n"
             "    dil::phase_mark(dil::kPhaseLater);\n"
             "\n    " << root << ".render(c);\n"
             "    dil::phase_mark(dil::kPhaseRender);\n"
             "    dil_frame_seen_ = true;   // what a frame computes has been, once\n"
             "    // Handlers that run between frames (a press in a popup's own OS\n"
             "    // window) read this frame's scale and bounds, not a dead stack Ctx.\n"
             "    dil_between_ = c;\n"
             "    dil_between_.events      = nullptr;\n"
             "    dil_between_.event_count = 0;\n"
             "    dil_attach_(&dil_between_);\n}\n";

        reflection(o, info);
        dyn_entry(o, info);
    }

    // This component as a kind a data-built tree may name, when the
    // app opted it in (`--dyn <Name>`): a factory from its pool, a setter for
    // each property a document can write (int, real, bool, string, color; not
    // readonly, not bound), and a connector for each callback without
    // parameters. Registered with dil::dyn before main().
    void dyn_entry(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        if (std::find(opt_.dyn_components.begin(), opt_.dyn_components.end(), c.name) == opt_.dyn_components.end())
            return;
        auto vtype = [](const Type& t) -> const char* {
            switch (t.kind)
            {
            case TypeKind::Real:   return "Real";
            case TypeKind::Int:    return "Int";
            case TypeKind::Bool:   return "Bool";
            case TypeKind::String: return "String";
            case TypeKind::Color:  return "Color";
            default:               return nullptr;
            }
        };
        const std::string d = "dyn_" + c.name;
        o << "\n// ---- " << c.name << " for data-built trees (dil_app DYNAMIC) ----\n"
             "namespace {\nnamespace " << d << " {\n";
        std::vector<const PropDecl*> props;
        for (const PropDecl& p : c.props)
        {
            if (p.hidden || p.readonly || p.is_default || !vtype(p.type))
                continue;
            if (!p.is_alias && info.slots[(size_t)p.slot].derived)
                continue;
            props.push_back(&p);
            const char* get = p.type.kind == TypeKind::Real   ? "(double)v_.num"
                            : p.type.kind == TypeKind::Int    ? "(int)v_.num"
                            : p.type.kind == TypeKind::Bool   ? "v_.b"
                            : p.type.kind == TypeKind::String ? "v_.str"
                                                              : "v_.color";
            o << "void set_" << p.name << "(dil::dyn::Target& t_, const dil::dyn::Value& v_, float)\n{\n"
                 "    static_cast<" << c.name << "*>(t_.inst)->set_" << p.name << "(" << get << ");\n}\n";
        }
        std::vector<const CallbackDecl*> sigs;
        for (const CallbackDecl& k : c.callbacks)
        {
            if (!k.params.empty())
                continue;
            sigs.push_back(&k);
            o << "void on_" << k.name << "(dil::Instance* i_, void (*fn_)(void*), void* ctx_)\n{\n"
                 "    static_cast<" << c.name << "*>(i_)->dil_set_on_" << k.name << "_(fn_, ctx_);\n}\n";
        }
        o << "dil::Instance* make(void (*&drop_)(dil::Instance*))\n{\n"
             "    drop_ = &dil::drop_created<" << c.name << ">;\n"
             "    return dil::pool_of<" << c.name << ">().make();\n}\n";
        if (!props.empty())
        {
            o << "const dil::dyn::PropDef kProps[] = {\n";
            for (const PropDecl* p : props)
                o << "    { " << cxx_string(p->name) << ", dil::dyn::VType::" << vtype(p->type)
                  << ", false, false, &set_" << p->name << " },\n";
            o << "};\n";
        }
        if (!sigs.empty())
        {
            o << "const dil::dyn::SignalDef kSignals[] = {\n";
            for (const CallbackDecl* k : sigs)
                o << "    { " << cxx_string(k->name) << ", &on_" << k->name << " },\n";
            o << "};\n";
        }
        o << "const dil::dyn::KindDef kKind[] = {\n"
             "    { " << cxx_string(c.name) << ", false, true, nullptr, &make, "
          << (props.empty() ? std::string("nullptr, 0") : "kProps, " + std::to_string(props.size())) << ", "
          << (sigs.empty() ? std::string("nullptr, 0") : "kSignals, " + std::to_string(sigs.size())) << " },\n"
             "};\n"
             "// Taken out again when the module goes: a preview's hot reload unloads it.\n"
             "const dil::dyn::Registration kRegistered(kKind, 1);\n"
             "} // namespace " << d << "\n} // namespace\n";
    }

    // Each model<T> property, compared with what it held last time. A
    // different model, or one that announced anything, dirties what reads its
    // rows outside a delegate.
    void poll_models(std::ostringstream& o, const Info& info, const char* moved = nullptr) const
    {
        const std::string g = info.comp->name + "_g";
        for (const Element* e : info.elements)
        {
            if ((e->kind != "SortFilterModel" && e->kind != "DelegateModel" && e->kind != "TreeRows") ||
                e->sf_row.kind == TypeKind::Unknown || e->list_rev_slot < 0)
                continue;
            o << "    if (" << e->var << ".revision() != seen_rev_" << e->var << ")\n    {\n"
                 "        seen_rev_" << e->var << " = " << e->var << ".revision();\n"
                 "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)e->list_rev_slot]) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
            if (e->kind == "DelegateModel" && e->sf_slot[2] >= 0)
            {
                o << "    if (" << e->var << ".groups_revision() != seen_groups_" << e->var << ")\n    {\n"
                     "        seen_groups_" << e->var << " = " << e->var << ".groups_revision();\n"
                     "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)e->sf_slot[2]]) << "]);\n";
                if (moved)
                    o << "        " << moved << " = true;\n";
                o << "    }\n";
            }
        }
        for (const PropDecl& p : info.comp->props)
        {
            if (p.rev_slot < 0)
                continue;
            o << "    {\n"
                 "        const dil::" << (p.type.kind == TypeKind::Tree ? "TreeModelBase" : "ModelBase")
              << "* dil_m_ = " << p.name << "_;\n"
                 "        const uint32_t dil_r_ = dil_m_ ? dil_m_->revision() : 0u;\n"
                 "        if (dil_m_ != seen_model_" << p.name << "_ || dil_r_ != seen_rev_" << p.name << "_)\n"
                 "        {\n"
                 "            seen_model_" << p.name << "_ = dil_m_;\n"
                 "            seen_rev_" << p.name << "_   = dil_r_;\n"
                 "            dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)p.rev_slot]) << "]);\n";
            if (moved)
                o << "            " << moved << " = true;\n";
            o << "        }\n"
                 "    }\n";
        }
    }

    // A state entered this frame: its StateChangeScripts, and those of what it
    // extends first -- all but the ones the transition that runs runs itself.
    void state_scripts(std::ostringstream& o, const Info& info) const
    {
        for (size_t mi = 0; mi < info.machines.size(); ++mi)
        {
            const StateMachine& m = info.machines[mi];
            if (!m.scripts)
                continue;
            o << "    if (" << m.prefix << "_enter_)\n    {\n"
                 "        " << m.prefix << "_enter_ = false;\n"
                 "        switch (" << m.prop->name << "_)\n        {\n";
            for (const StateDecl& st : m.owner->states)
            {
                std::vector<const StateScriptDecl*> runs;
                std::vector<const StateDecl*>       line;
                for (const StateDecl* x = &st; x; x = x->base)
                    line.insert(line.begin(), x);
                for (const StateDecl* x : line)
                    for (const StateScriptDecl& sc : x->scripts)
                        runs.push_back(&sc);
                if (runs.empty())
                    continue;
                o << "        case " << m.enum_name << "::" << st.name << ":\n";
                for (const StateScriptDecl* sc : runs)
                {
                    std::string skip;
                    for (size_t li = 0; li < m.trans.size(); ++li)
                    {
                        const TransInfo& t = info.trans[(size_t)m.trans[li]];
                        if (!sc->name.empty() &&
                            std::find(t.scripts.begin(), t.scripts.end(), sc->name) != t.scripts.end())
                            skip += (skip.empty() ? "" : " && ") + m.prefix + "_trans_ != " + std::to_string(li);
                    }
                    o << "            " << (skip.empty() ? "" : "if (" + skip + ")\n                ")
                      << "h" << sc->handler->index << "_(this);"
                      << (sc->name.empty() ? "" : "   // " + sc->name) << "\n";
                }
                o << "            break;\n";
            }
            o << "        default:\n            break;\n        }\n        update(c);\n    }\n";
        }
    }

    // A block following a model. Its copies are made, removed and moved as
    // the model's notices say, at the start of a recompute, where no handler is
    // running; a copy whose row changed hears which fields. Anything that does
    // not add up -- the notices and the model disagreeing -- starts again.
    // What a SortFilterModel's row struct compares by, per
    // component: its sortable fields, numbered as the struct declares them.
    static std::string cmp_name(const Element& sf)
    {
        return sf.sf_row.kind == TypeKind::Struct ? mangle(sf.sf_row) : std::string("row");
    }

    // A DelegateModel's groups by name, for a filterOnGroup worked out while
    // running.
    static std::string group_lookup(const Info& info, const Element& dm)
    {
        return "dil_group_" + info.comp->name + "_" + dm.var;
    }

    void sort_filter_defs(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        std::vector<std::string> done;
        for (const Element* dm : info.elements)
        {
            if (dm->kind != "DelegateModel" || dm->dm_filter != -2)
                continue;
            o << "\n// " << dm->id << "'s groups by name; one it does not have is items.\n"
                 "static int " << group_lookup(info, *dm) << "(const std::string& n_)\n{\n";
            for (const Element* g : dm->dm_groups)
                o << "    if (n_ == " << cxx_string(g->dm_name) << ")\n        return " << g->dm_bit << ";\n";
            o << "    return 0;\n}\n";
        }
        for (const Element* sf : info.elements)
        {
            if (sf->kind != "SortFilterModel" || sf->sf_row.kind == TypeKind::Unknown)
                continue;
            const std::string row = cxx_type(sf->sf_row);
            const std::string nm  = cmp_name(*sf);
            if (std::find(done.begin(), done.end(), nm) == done.end() && sf->sf_row.st)
            {
                done.push_back(nm);
                o << "\n// " << sf->sf_row.name << "'s fields, as a SortFilterModel compares them.\n"
                     "static int dil_cmp_" << nm << "(const " << row << "& a_, const " << row
                  << "& b_, int key_, int (*s_)(const std::string&, const std::string&))\n{\n"
                     "    (void)s_;\n    switch (key_)\n    {\n";
                const auto& fs = sf->sf_row.st->fields;
                for (size_t i = 0; i < fs.size(); ++i)
                {
                    const TypeKind k = fs[i].type.kind;
                    if (k == TypeKind::String)
                        // sortLocaleAware hands the language's collation in.
                        o << "    case " << i << ": return s_ ? s_(a_." << fs[i].cxx << ", b_." << fs[i].cxx
                          << ") : dil::cmp3(a_." << fs[i].cxx << ", b_." << fs[i].cxx << ");\n";
                    else if (k == TypeKind::Int || k == TypeKind::Real || k == TypeKind::Bool ||
                             k == TypeKind::Enum)
                        o << "    case " << i << ": return dil::cmp3(a_." << fs[i].cxx << ", b_." << fs[i].cxx
                          << ");\n";
                }
                o << "    default: return 0;\n    }\n}\n"
                     "\n[[maybe_unused]] static int dil_key_" << nm << "(const std::string& n_)\n{\n";
                for (size_t i = 0; i < fs.size(); ++i)
                    o << "    if (n_ == " << cxx_string(fs[i].name) << ")\n        return " << i << ";\n";
                o << "    return -1;\n}\n";
            }
            if (sf->sf_filter)
            {
                o << "\nbool " << c.name << "::dil_keep" << sf->index << "_(void* self_, const " << row
                  << "& row_)\n{\n"
                     "    " << c.name << "& self = *static_cast<" << c.name << "*>(self_);\n";
                if (sf->sf_filter->uses_ctx)
                    o << "    const dil::Ctx no_frame_{};\n"
                         "    const dil::Ctx& c = self.ctx_ ? *self.ctx_ : no_frame_;\n"
                         "    return self.fn_" << sf->sf_filter->name << "(c, row_);\n}\n";
                else
                    o << "    return self.fn_" << sf->sf_filter->name << "(row_);\n}\n";
            }
        }
    }

    // What a view gets for its block's copies.
    // In the preview, what the heap grew by while a view made a
    // copy -- its construction and its first compute, not the vector holding it
    // -- noted on the block's pool for the inspector.
    static std::string heap_before(const std::string& vec)
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap_new0_ = " + vec + ".pool().allocated();\n"
               "    const size_t heap0_     = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_between()
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap1_ = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_resume()
    {
        return "#ifdef DIL_PREVIEW\n"
               "    const size_t heap2_ = dil::heap_in_use();\n"
               "#endif\n";
    }
    static std::string heap_after(const std::string& vec)
    {
        return "#ifdef DIL_PREVIEW\n"
               "    " + vec + ".pool().note_heap((long long)heap1_ - (long long)heap0_ + "
               "(long long)dil::heap_in_use() - (long long)heap2_, " + vec + ".pool().allocated() != heap_new0_);\n"
               "#endif\n";
    }

    // What a TreeView asks of the rows it shows, `rows` as the code writing it
    // names them.
    static void tree_hooks_install(std::ostringstream& o, const std::string& rows, const std::string& view)
    {
        o << "    {\n"
             "        dil::TableView::TreeHooks dil_h_;\n"
             "        dil_h_.ctx          = static_cast<dil::TreeRowsBase*>(&" << rows << ");\n"
             "        dil_h_.depth        = [](void* c, int r) { return static_cast<dil::TreeRowsBase*>(c)->depth(r); };\n"
             "        dil_h_.has_children = [](void* c, int r) { return static_cast<dil::TreeRowsBase*>(c)->has_children(r); };\n"
             "        dil_h_.expanded     = [](void* c, int r) { return static_cast<dil::TreeRowsBase*>(c)->is_expanded(r); };\n"
             "        dil_h_.open         = [](void* c, int r) { static_cast<dil::TreeRowsBase*>(c)->expand_row(r, 1); };\n"
             "        dil_h_.close        = [](void* c, int r) { static_cast<dil::TreeRowsBase*>(c)->collapse_row(r, false); };\n"
             "        dil_h_.set_root     = [](void* c, const std::vector<int>& p) { static_cast<dil::TreeRowsBase*>(c)->set_root(p); };\n"
             "        " << view << ".install_tree(dil_h_);\n"
             "    }\n";
    }

    // Whether a view block's copies are a table's cells.
    static bool table_block(const Element& rep)
    {
        return rep.in_view && rep.parent && is_table_kind(rep.parent->kind);
    }

    // What a table gets for its block's copies: counts in two directions, cells
    // made, told and reused by row and column, and its providers.
    void table_hooks(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        const Component&  c     = *info.comp;
        const std::string n     = std::to_string(rep.repeat_index);
        const std::string scope = scope_cls(info, rep.owning_repeat);
        const std::string cls   = c.name + "::Rep" + n;
        const std::string vec   = rep_vec(rep);
        const Element&    view  = *rep.parent;
        const bool        across = view.kind == "HorizontalHeaderView";
        const std::string count = rep.table_cells
            ? "(s->" + vec + "q_.model() ? s->" + vec + "q_.model()->count() : 0)"
            : follows_model(rep)
            ? "dil::count_of(static_cast<const dil::Model<" + row_type_cxx(rep) + ">*>(s->" + vec + "q_.model()))"
            : "s->dil_rep" + n + "_n_";
        const std::string cols = rep.table_cells
            ? "dil::column_count_of(static_cast<const dil::TableModel<" + row_type_cxx(rep) + ">*>(s->" + vec +
                  "q_.model()))"
            : (view.kind == "TableView" || view.kind == "TreeView")
            ? std::to_string(view.table_fields.empty() ? 1 : view.table_fields.size())
            : std::string("1");
        o << "\nint " << scope << "::dil_table" << n << "_rows_(void* s_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    (void)s;\n"
             "    return " << (across ? std::string("1") : count) << ";\n}\n";
        o << "\nint " << scope << "::dil_table" << n << "_columns_(void* s_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    (void)s;\n"
             "    return " << (across ? count : cols) << ";\n}\n";
        o << "\nvoid* " << scope << "::dil_table" << n << "_make_(void* s_, int row_, int col_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
          << heap_before("s->" + vec) <<
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, " : "s, ") << (across ? "col_" : "row_") << ");\n"
          << heap_between() <<
             "    s->" << vec << ".items().push_back(r_);\n"
          << heap_resume() <<
             "    r_->dil_set_cell_(row_, col_);\n"
             "    if (c_)\n    {\n"
             "        // Computed once now, so the table can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_new_(*c_);\n"
             "    }\n"
          << heap_after("s->" + vec) <<
             "    return r_;\n}\n";
        o << "\nvoid " << scope << "::dil_view" << n << "_drop_(void* s_, void* r_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
             "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
             "        if (v_[i_] == r_)\n        {\n"
             "            v_.erase(v_.begin() + (long)i_);\n"
             "            break;\n        }\n"
             "    s->" << vec << ".pool().drop(static_cast<" << cls << "*>(r_));\n}\n";
        o << "\ndil::Item* " << scope << "::dil_view" << n << "_item_(void* r_)\n{\n"
             "    return &static_cast<" << cls << "*>(r_)->item();\n}\n";
        o << "\nvoid " << scope << "::dil_table" << n << "_index_(void* r_, int row_, int col_)\n{\n"
             "    static_cast<" << cls << "*>(r_)->dil_set_cell_(row_, col_);\n}\n";
        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
        o << "\nvoid " << scope << "::dil_view" << n << "_pooled_(void* s_, void* r_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
             "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
             "        if (v_[i_] == r_)\n        {\n"
             "            v_.erase(v_.begin() + (long)i_);\n"
             "            break;\n        }\n"
             "    s->" << vec << "parked_.items().push_back(static_cast<" << cls << "*>(r_));\n"
             "    static_cast<" << cls << "*>(r_)->dil_pooled_();\n}\n";
        o << "\nvoid " << scope << "::dil_table" << n
          << "_reused_(void* s_, void* r_, int row_, int col_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    " << cls << "* r = static_cast<" << cls << "*>(r_);\n"
             "    std::vector<" << cls << "*>& p_ = s->" << vec << "parked_.items();\n"
             "    for (size_t i_ = 0; i_ < p_.size(); ++i_)\n"
             "        if (p_[i_] == r)\n        {\n"
             "            p_.erase(p_.begin() + (long)i_);\n"
             "            break;\n        }\n"
             "    s->" << vec << ".items().push_back(r);\n"
             "    // A copy that moves reloads in dil_set_cell_; one handed a new row\n"
             "    // in the same cell reloads in dil_reused_ (not both: 2026-10-19 I2).\n"
             "    const bool same_ = r->row_ == row_ && r->col_ == col_;\n"
             "    r->dil_set_cell_(row_, col_);\n"
          << (follows_model(rep) ? "    r->dil_row_changed_(dil::kAllFields);\n" : "") <<
             "    r->dil_reused_(same_);\n"
             "    if (c_)\n    {\n"
             "        r->dil_attach_(c_);\n"
             "        r->dil_sync_(*c_);\n"
             "        r->dil_flush_new_(*c_);\n"
             "    }\n}\n";
        if (rep.edit_elem)
            o << "\nint " << scope << "::dil_table" << n << "_editor_(void* r_, bool take_)\n{\n"
                 "    return static_cast<" << cls << "*>(r_)->dil_editor_focus_(take_);\n}\n"
                 "\nvoid " << scope << "::dil_table" << n << "_commit_(void* r_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_commit_();\n}\n";
        for (bool col : { true, false })
        {
            const FuncDecl* fn = col ? view.col_provider : view.row_provider;
            if (!fn)
                continue;
            const std::string self = rep.owning_repeat ? "s->o_->" : "s->";
            o << "\nfloat " << scope << "::dil_table" << n << (col ? "_colw_" : "_rowh_")
              << "(void* s_, int i_, const dil::Ctx* c_)\n{\n"
                 "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
                 "    const dil::Ctx& c = *c_;\n"
                 "    const float v_ = (float)" << self << "fn_" << fn->name << "(" << (fn->uses_ctx ? "c, " : "")
              << "i_);\n"
                 "    return v_ < 0.0f ? -1.0f : v_ * c.scale;   // dp, as the function says them\n}\n";
        }
    }

    void view_hooks(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        if (table_block(rep))
        {
            table_hooks(o, info, rep);
            return;
        }
        const Component&  c     = *info.comp;
        const std::string n     = std::to_string(rep.repeat_index);
        const std::string scope = scope_cls(info, rep.owning_repeat);
        const std::string cls   = c.name + "::Rep" + n;
        const std::string vec   = rep_vec(rep);
        o << "\nint " << scope << "::dil_view" << n << "_count_(void* s_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n";
        if (follows_model(rep))
            o << "    return dil::count_of(static_cast<const dil::Model<" << row_type_cxx(rep)
              << ">*>(s->" << vec << "q_.model()));\n}\n";
        else
            o << "    return s->dil_rep" << n << "_n_;\n}\n";
        o << "\nvoid* " << scope << "::dil_view" << n << "_make_(void* s_, int row_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
          << heap_before("s->" + vec) <<
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, row_" : "s, row_")
          << (rep.model_kind == 'r' ? " + s->dil_rep" + n + "_from_" : std::string()) << ");\n"
          << heap_between() <<
             "    s->" << vec << ".items().push_back(r_);\n"
          << heap_resume() <<
             "    if (c_)\n    {\n"
             "        // Computed once now, so the view can measure it.\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_new_(*c_);\n"
             "    }\n"
          << heap_after("s->" + vec) <<
             "    return r_;\n}\n";
        o << "\nvoid " << scope << "::dil_view" << n << "_drop_(void* s_, void* r_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
             "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
             "        if (v_[i_] == r_)\n        {\n"
             "            v_.erase(v_.begin() + (long)i_);\n"
             "            break;\n        }\n"
             "    s->" << vec << ".pool().drop(static_cast<" << cls << "*>(r_));\n}\n";
        o << "\ndil::Item* " << scope << "::dil_view" << n << "_item_(void* r_)\n{\n"
             "    return &static_cast<" << cls << "*>(r_)->item();\n}\n";
        o << "\nvoid " << scope << "::dil_view" << n << "_index_(void* r_, int row_)\n{\n"
             "    static_cast<" << cls << "*>(r_)->dil_set_index_(row_"
          << (rep.model_kind == 'r' ? " + static_cast<" + cls + "*>(r_)->" + (rep.owning_repeat ? "dil_up_" : "o_") +
                                          "->dil_rep" + n + "_from_"
                                    : std::string())
          << ");\n}\n";
        if (follows_model(rep))
            o << "\nvoid " << scope << "::dil_view" << n << "_changed_(void* r_, uint64_t fields_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_row_changed_(fields_);\n}\n";
        if (rep.path_place_slot >= 0)
            o << "\nvoid " << scope << "::dil_view" << n << "_placed_(void* r_, const dil::Ctx* c_)\n{\n"
                 "    // Moved along the path: what it reads of PathView.* again, now, before\n"
                 "    // the view measures it.\n"
                 "    " << cls << "* r = static_cast<" << cls << "*>(r_);\n"
                 "    r->dil_path_placed_();\n"
                 "    if (c_)\n    {\n"
                 "        r->dil_sync_(*c_);\n"
                 "        r->dil_flush_new_(*c_);\n"
                 "    }\n}\n";
        if (view_event(rep, "onAdd"))
            o << "\nvoid " << scope << "::dil_view" << n << "_added_(void* r_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_view_event_(0);\n}\n";
        if (view_event(rep, "onRemove"))
            o << "\nvoid " << scope << "::dil_view" << n << "_removing_(void* r_)\n{\n"
                 "    static_cast<" << cls << "*>(r_)->dil_view_event_(1);\n}\n";
        if (view_reuses(rep))
        {
            o << "\nvoid " << scope << "::dil_view" << n << "_pooled_(void* s_, void* r_)\n{\n"
                 "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
                 "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
                 "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
                 "        if (v_[i_] == r_)\n        {\n"
                 "            v_.erase(v_.begin() + (long)i_);\n"
                 "            break;\n        }\n"
                 "    s->" << vec << "parked_.items().push_back(static_cast<" << cls << "*>(r_));\n"
                 "    static_cast<" << cls << "*>(r_)->dil_pooled_();\n}\n";
            o << "\nvoid " << scope << "::dil_view" << n
              << "_reused_(void* s_, void* r_, int row_, const dil::Ctx* c_)\n{\n"
                 "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
                 "    " << cls << "* r = static_cast<" << cls << "*>(r_);\n"
                 "    std::vector<" << cls << "*>& p_ = s->" << vec << "parked_.items();\n"
                 "    for (size_t i_ = 0; i_ < p_.size(); ++i_)\n"
                 "        if (p_[i_] == r)\n        {\n"
                 "            p_.erase(p_.begin() + (long)i_);\n"
                 "            break;\n        }\n"
                 "    s->" << vec << ".items().push_back(r);\n"
                 "    // A copy that moves reloads in dil_set_index_; one handed a new row\n"
                 "    // under the same index reloads in dil_reused_ (not both: 2026-10-19 I2).\n"
                 "    const int  at_   = row_" << (rep.model_kind == 'r' ? " + s->dil_rep" + n + "_from_" : std::string()) << ";\n"
                 "    const bool same_ = r->i_ == at_;\n"
                 "    r->dil_set_index_(at_);\n"
              << (follows_model(rep) ? "    r->dil_row_changed_(dil::kAllFields);\n" : "") <<
                 "    r->dil_reused_(same_);\n"
                 "    if (c_)\n    {\n"
                 "        r->dil_attach_(c_);\n"
                 "        r->dil_sync_(*c_);\n"
                 "        r->dil_flush_new_(*c_);\n"
                 "    }\n}\n";
        }
    }

    // A view's section delegate, and the label each row has.
    void section_hooks(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        const Component&  c     = *info.comp;
        const std::string n     = std::to_string(rep.repeat_index);
        const std::string scope = scope_cls(info, rep.owning_repeat);
        const std::string cls   = c.name + "::Rep" + n;
        const std::string vec   = rep_vec(rep);
        o << "\nvoid* " << scope << "::dil_sec" << n
          << "_make_(void* s_, const std::string& text_, const dil::Ctx* c_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    " << cls << "* r_ = s->" << vec << ".pool().make("
          << (rep.owning_repeat ? "s->o_, s, -1" : "s, -1") << ");\n"
             "    s->" << vec << ".items().push_back(r_);\n"
             "    r_->set_section(text_);\n"
             "    if (c_)\n    {\n"
             "        r_->dil_attach_(c_);\n"
             "        r_->dil_sync_(*c_);\n"
             "        r_->dil_flush_new_(*c_);\n"
             "    }\n"
             "    return r_;\n}\n";
        o << "\nvoid " << scope << "::dil_sec" << n << "_drop_(void* s_, void* r_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    std::vector<" << cls << "*>& v_ = s->" << vec << ".items();\n"
             "    for (size_t i_ = 0; i_ < v_.size(); ++i_)\n"
             "        if (v_[i_] == r_)\n        {\n"
             "            v_.erase(v_.begin() + (long)i_);\n"
             "            break;\n        }\n"
             "    s->" << vec << ".pool().drop(static_cast<" << cls << "*>(r_));\n}\n";
        o << "\ndil::Item* " << scope << "::dil_sec" << n << "_item_(void* r_)\n{\n"
             "    return &static_cast<" << cls << "*>(r_)->item();\n}\n";
        o << "\nvoid " << scope << "::dil_sec" << n << "_text_(void* r_, const std::string& text_)\n{\n"
             "    static_cast<" << cls << "*>(r_)->set_section(text_);\n}\n";
    }

    // The label of a row's section, for a view with section.property.
    void section_label_def(std::ostringstream& o, const Info& info, const Element& view) const
    {
        const Element* blk = nullptr;
        for (const ElementPtr& ch : view.children)
            if (ch->in_view)
                blk = ch.get();
        if (!blk || view.section_role.empty() || !follows_model(*blk))
            return;
        const Type&      rt = blk->row_type;
        const FieldDecl* f  = nullptr;
        if (rt.kind == TypeKind::Struct && rt.st)
            for (const FieldDecl& fd : rt.st->fields)
                if (fd.name == view.section_role)
                    f = &fd;
        if (!f)
            return;
        const std::string scope = scope_cls(info, view.owning_repeat);
        const std::string n     = std::to_string(blk->repeat_index);
        std::string value = "s->dil_row" + n + "_(row_)." + f->cxx;
        if (f->type.kind == TypeKind::Enum)
            value = "std::string(dil_enum_name(" + value + "))";
        else if (f->type.kind == TypeKind::Int)
            value = "std::to_string(" + value + ")";
        o << "\nstd::string " << scope << "::dil_label" << n << "_(void* s_, int row_)\n{\n"
             "    " << scope << "* s = static_cast<" << scope << "*>(s_);\n"
             "    const std::string t_ = " << value << ";\n"
          << (view.section_first ? "    return dil::str_slice(t_, 0, 1);\n" : "    return t_;\n") << "}\n";
    }

    // Whether a view's block reuses its copies: the view writes reuseItems.
    static bool view_reuses(const Element& rep)
    {
        if (!rep.in_view || !rep.parent)
            return false;
        if (is_table_kind(rep.parent->kind))
            return true;   // default, and a binding can turn it off
        for (const Assignment& a : rep.parent->props)
            if (a.name == "reuseItems")
                // `reuseItems: false` written out reuses nothing (2026-10-19 I3).
                return !(a.value && a.value->kind == ExprKind::BoolLit && !a.value->bval);
        return false;
    }

    // A view block's copy's ListView.onPooled or onReused, or null.
    // What takes a copy's number back to its view's row: over a range the number
    // counts from the range's start.
    std::string view_from(const Element& blk, const Ek& k) const
    {
        return blk.model_kind == 'r'
            ? " - " + k.scope(blk.owning_repeat) + "dil_rep" + std::to_string(blk.repeat_index) + "_from_"
            : std::string();
    }

    static const Handler* view_event(const Element& rep, const char* which)
    {
        if (rep.children.empty())
            return nullptr;
        for (const Handler& h : rep.children[0]->handlers)
            if (h.kind == HandlerKind::ViewEvent && h.rt_field == which)
                return &h;
        return nullptr;
    }

    void apply_def(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        const Component&  c   = *info.comp;
        const std::string g   = c.name + "_g";
        const std::string n   = std::to_string(rep.repeat_index);
        const std::string cls = c.name + "::Rep" + n;
        const std::string vec = rep_vec(rep);
        const std::string row = row_type_cxx(rep);

        // What one copy does when its row changed: its own bindings that read
        // those fields, and whatever reads them from outside it -- a column's
        // height a label shows -- in the scopes around it.
        const std::vector<const Element*> around = scopes_around(rep);
        o << "\nvoid " << cls << "::dil_row_changed_(uint64_t fields)\n{\n"
             "    (void)fields;\n";
        for (const auto& rs : rep.row_slots)
        {
            const Slot& s  = info.slots[(size_t)rs.second];
            std::string at = "    ";
            if (rs.first >= 0 && rep.row_type.st)
            {
                o << "    if (fields & "
                  << field_flag(*rep.row_type.st, rep.row_type.st->fields[(size_t)rs.first].cxx)
                  << ")\n    {\n";
                at = "        ";
            }
            o << at << "dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
            const std::string x = exports_of(info, rs.second, "");
            if (!x.empty())
                o << at << x.substr(1) << "\n";
            if (rs.first >= 0 && rep.row_type.st)
                o << "    }\n";
        }
        o << "}\n";

        if (rep.in_view && rep.parent)
        {
            section_label_def(o, info, *rep.parent);
            // The view decides which rows have copies; it hears what changed.
            o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << n << "_apply_()\n{\n"
                 "    const std::vector<dil::ModelOp> dil_ops_ = " << vec << "q_.ops();\n"
                 "    " << vec << "q_.clear();\n"
              << (rep.table_cells
                      ? "    const int dil_rows_ = " + vec + "q_.model() ? " + vec + "q_.model()->count() : 0;\n"
                      : "    const int dil_rows_ = dil::count_of(static_cast<const dil::Model<" + row + ">*>(" + vec +
                            "q_.model()));\n")
              << (rep.table_cells
                      ? "    " + rep.parent->var + ".model_ops(dil_ops_.data(), dil_ops_.size(), dil_rows_);\n"
                        "    " + rep.parent->var + ".set_columns(dil::column_count_of(static_cast<const dil::TableModel<" +
                            row + ">*>(" + vec + "q_.model())));\n"
                  : rep.parent->kind == "HorizontalHeaderView"
                      ? "    (void)dil_ops_;\n    " + rep.parent->var + ".set_columns(dil_rows_);\n"
                      : "    " + rep.parent->var + ".model_ops(dil_ops_.data(), dil_ops_.size(), dil_rows_);\n") <<
                 "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)rep.repeat_count_slot]) << "]);\n"
                 "}\n";
            view_hooks(o, info, rep);
            return;
        }
        o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << n << "_apply_()\n{\n"
             "    const std::vector<dil::ModelOp> dil_ops_ = " << vec << "q_.ops();\n"
             "    " << vec << "q_.clear();\n"
             "    const int dil_rows_ = dil::count_of(static_cast<const dil::Model<" << row << ">*>("
          << vec << "q_.model()));\n"
             "    auto dil_make_ = [this](int dil_at_) {\n"
             "        Rep" << n << "* dil_r_ = " << vec << ".pool().make(" << make_args(rep, "dil_at_") << ");\n"
             "        dil_r_->dil_attach_(ctx_);\n"
             "        return dil_r_;\n"
             "    };\n"
             "    auto dil_drop_ = [this](Rep" << n << "* dil_r_) { " << vec << ".pool().drop(dil_r_); };\n"
             "    bool dil_made_ = false;   // copies came, went or moved\n"
             "    bool dil_fits_ = true;\n";
        const bool add = block_handler_of(rep, true) != nullptr;
        const bool rem = block_handler_of(rep, false) != nullptr;
        if (add || rem)
            o << "    const int dil_before_ = (int)" << vec << ".size();\n"
                 "    std::vector<int> dil_came_, dil_went_;\n";
        o << "    for (const dil::ModelOp& dil_op_ : dil_ops_)\n"
             "    {\n"
             "        if (dil_op_.kind == dil::ModelOp::Change)\n"
             "        {\n"
             "            for (int dil_k0_ = dil_op_.first; dil_k0_ <= dil_op_.last && dil_k0_ < (int)" << vec << ".size(); ++dil_k0_)\n"
             "                if (dil_k0_ >= 0)\n"
             "                    " << vec << "[(size_t)dil_k0_]->dil_row_changed_(dil_op_.fields);\n"
             "            continue;\n"
             "        }\n"
             "        dil_made_ = true;\n"
             "        if (dil_op_.kind == dil::ModelOp::Reset || !dil::apply_op(" << vec
          << ".items(), dil_op_, dil_make_, dil_drop_))\n"
             "        {\n"
             "            dil_fits_ = false;\n"
             "            break;\n"
             "        }\n";
        if (add || rem)
            o << "        for (int dil_k0_ = dil_op_.first; dil_k0_ <= dil_op_.last; ++dil_k0_)\n"
                 "            if (dil_op_.kind == dil::ModelOp::Insert)\n"
                 "                dil_came_.push_back(dil_k0_);\n"
                 "            else if (dil_op_.kind == dil::ModelOp::Remove)\n"
                 "                dil_went_.push_back(dil_k0_);\n";
        o << "    }\n"
             "    if (!dil_fits_ || (int)" << vec << ".size() != dil_rows_)\n"
             "    {\n";
        if (add || rem)
            o << "        dil_came_.clear();\n"
                 "        dil_went_.clear();\n"
                 "        for (int dil_k0_ = dil_before_; dil_k0_-- > 0;)\n"
                 "            dil_went_.push_back(dil_k0_);\n"
                 "        for (int dil_k0_ = 0; dil_k0_ < dil_rows_; ++dil_k0_)\n"
                 "            dil_came_.push_back(dil_k0_);\n";
        o << "        " << vec << ".clear();\n"
             "        for (int dil_k0_ = 0; dil_k0_ < dil_rows_; ++dil_k0_)\n"
             "            " << vec << ".push_back(" << make_args(rep, "dil_k0_") << ")->dil_attach_(ctx_);\n"
             "        dil_made_ = true;\n"
             "    }\n"
             "    if (!dil_made_)\n"
             "        return;\n";
        if (rem)
            o << "    " << vec << "removed_.insert(" << vec << "removed_.end(), dil_went_.begin(), dil_went_.end());\n";
        if (add)
            o << "    " << vec << "added_.insert(" << vec << "added_.end(), dil_came_.begin(), dil_came_.end());\n";
        o << "    for (int dil_k0_ = 0; dil_k0_ < (int)" << vec << ".size(); ++dil_k0_)\n"
             "        " << vec << "[(size_t)dil_k0_]->dil_set_index_(dil_k0_);\n";
        if (rep.parent && !rep.detached)
            o << "    dil_rebuild_" << rep.parent->var << "_();\n";
        o << "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)rep.repeat_count_slot]) << "]);\n"
             "}\n";
    }

    // How many copies a counted block has: made or removed at the end.
    void resize_def(std::ostringstream& o, const Info& info, const Element& rep) const
    {
        if (rep.view_section && rep.parent)
        {
            // A section delegate's copies are the view's to make and drop.
            o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << rep.repeat_index
              << "_resize_(int n, int from)\n{\n    (void)n;\n    (void)from;\n}\n";
            section_hooks(o, info, rep);
            return;
        }
        if (rep.in_view && rep.parent)
        {
            // A view's: it counts the rows, and makes the copies it shows. A
            // horizontal header's rows are its columns.
            const char* set = rep.parent->kind == "HorizontalHeaderView" ? ".set_columns(n)"
                            : is_table_kind(rep.parent->kind)             ? ".set_rows(n)"
                                                                           : ".set_count(n)";
            o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << rep.repeat_index
              << "_resize_(int n, int from)\n{\n";
            // A view's copies over a range are numbered from its start, as a
            // block's anywhere else are. It was dropped here, so `for i in 2..5`
            // in a view read 0, 1, 2 (found porting, 2026-12-08).
            if (rep.model_kind == 'r')
            {
                const std::string at = "dil_rep" + std::to_string(rep.repeat_index) + "_from_";
                o << "    if (from != " << at << ")\n    {\n"
                     "        const int dil_by_ = from - " << at << ";\n"
                     "        " << at << " = from;\n"
                     "        for (auto* dil_r_ : " << rep_vec(rep) << ")\n"
                     "            dil_r_->dil_set_index_(dil_r_->i_ + dil_by_);\n"
                     "    }\n";
            }
            else
                o << "    (void)from;\n";
            o << "    dil_rep" << rep.repeat_index << "_n_ = n;\n"
                 "    " << rep.parent->var << set << ";\n}\n";
            view_hooks(o, info, rep);
            return;
        }
        const std::string vec = rep_vec(rep);
        const bool        add = block_handler_of(rep, true) != nullptr;
        const bool        rem = block_handler_of(rep, false) != nullptr;
        // A block feeding an instance's repeated slot hands each copy over as
        // it is made and takes it back before it goes; a block holding a
        // repeated slot of this component's own fills each new copy from what
        // is already waiting for it.
        const SlotDecl*   feed = rep.feed_inst && rep.feed_slot ? rep.feed_slot : nullptr;
        const std::string feed_to = feed ? rep.feed_inst->var + ".dil_slot_" + feed->cxx + "_" : std::string();
        std::vector<const SlotDecl*> held;
        if (!rep.owning_repeat)
            for (const SlotDecl& s : info.comp->slots)
                if (s.repeat_block == &rep && s.holder_elem)
                    held.push_back(&s);

        o << "\nvoid " << scope_cls(info, rep.owning_repeat) << "::dil_rep" << rep.repeat_index
          << "_resize_(int n, int from)\n{\n"
             "    const bool dil_resized_ = (int)" << vec << ".size() != n;\n"
             "    const bool dil_made_    = (int)" << vec << ".size() < n;\n"
             // New copies have their sizes only once they have flushed, after
             // what reads a size in this flush has run: dil_flush_() runs the
             // level again for those (dilc review 2026-10-21b, #1).
             "    if (dil_made_)\n"
             "        " << (rep.owning_repeat ? "o_->" : "") << "dil_grew_ = true;\n"
             "    while ((int)" << vec << ".size() > n)\n"
             "    {\n";
        if (rem)
            o << "        " << vec << "removed_.push_back(from + (int)" << vec << ".size() - 1);\n";
        // (A slot's elements and its holders are paired by their place in
        // the range, not by the index: a range that starts part way down a
        // long list -- a window of it -- moves on with both left as they are.)
        if (feed)
            o << "        " << feed_to << "((int)" << vec << ".size() - 1, nullptr);\n";
        o << "        " << vec << ".pop_back();\n"
             "    }\n"
             "    while ((int)" << vec << ".size() < n)\n"
             "    {\n"
             "        const int dil_at_ = from + (int)" << vec << ".size();\n"
             "        " << vec << ".push_back(" << make_args(rep, "dil_at_") << ")->dil_attach_(ctx_);\n";
        if (add)
            o << "        " << vec << "added_.push_back(dil_at_);\n";
        if (feed || !held.empty())
            o << "        auto* dil_new_ = " << vec << "[" << vec << ".size() - 1];\n";
        for (const SlotDecl* s : held)
        {
            const std::string items = "dil_slot_" + s->cxx + "_items_";
            o << "        if ((size_t)(dil_at_ - from) < " << items << ".size() && " << items
              << "[(size_t)(dil_at_ - from)])\n"
                 "            dil_new_->dil_fill_" << s->cxx << "_(" << items << "[(size_t)(dil_at_ - from)]);\n";
        }
        if (feed)
        {
            o << "        " << feed_to << "(dil_at_ - from, &dil_new_->item());\n";
            const Element*   root = rep.children.empty() ? nullptr : rep.children[0].get();
            const Component* of   = root ? root->instance_of : nullptr;
            bool             has_clicked = false;
            if (of && !feed->click_fn.empty())
                for (const CallbackDecl& cb : of->callbacks)
                    has_clicked = has_clicked || (cb.name == "clicked" && cb.params.empty());
            if (has_clicked)
            {
                // Its clicked runs the instance's function with its index, as
                // a ComboBox picks the row tapped.
                const std::string via = rep.owning_repeat ? "dil_r_->dil_up_->" : "dil_r_->o_->";
                o << "        dil_new_->" << root->var << ".dil_set_on_clicked_(+[](void* dil_p_) {\n"
                     "            auto* dil_r_ = static_cast<" << rep_cls(rep) << "*>(dil_p_);\n"
                     "            " << via << rep.feed_inst->var << ".dil_slot_" << feed->cxx
                  << "_clicked_(dil_r_->i_);\n"
                     "        }, dil_new_);\n";
            }
        }
        o << "    }\n"
             "    for (int dil_k0_ = 0; dil_k0_ < n; ++dil_k0_)\n"
             "        " << vec << "[(size_t)dil_k0_]->dil_set_index_(from + dil_k0_);\n";
        if (rep.parent && !rep.detached)
        {
            o << "    if (dil_resized_)\n    {\n"
                 "        dil_rebuild_" << rep.parent->var << "_();\n";
            if (kind_of_loader(*rep.parent))
                o << "        dil_status_" << rep.parent->var << "_(dil_made_);\n";
            o << "    }\n";
        }
        else
            o << "    (void)dil_resized_;\n";
        o << "}\n";
    }

    // What a scope does for the blocks it holds: change their copies, apply
    // what their models said, and refill the containers holding them.
    void scope_defs(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        const std::string cls = scope_cls(info, scope);

        // A repeated slot's elements arrive one per copy, from whoever writes
        // the slot; the copy that exists takes it now, one made later when it
        // is made (resize_def). The layout goes again either way.
        if (!scope)
        {
            const std::string g = info.comp->name + "_g";
            for (const SlotDecl& s : info.comp->slots)
            {
                if (!s.repeat_block || !s.holder_elem)
                    continue;
                const std::string items = "dil_slot_" + s.cxx + "_items_";
                const std::string vec   = rep_vec(*s.repeat_block);
                o << "\nvoid " << cls << "::dil_slot_" << s.cxx << "_(int i, dil::Item* it)\n{\n"
                     "    if (i < 0)\n        return;\n"
                     "    if ((size_t)i >= " << items << ".size())\n"
                     "        " << items << ".resize((size_t)i + 1, nullptr);\n"
                     "    " << items << "[(size_t)i] = it;\n"
                     "    if ((size_t)i < " << vec << ".size())\n"
                     "        " << vec << "[(size_t)i]->dil_fill_" << s.cxx << "_(it);\n"
                     "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)s.repeat_block->repeat_count_slot]) << "]);\n}\n";
                if (s.click_fn.empty())
                    continue;
                const FuncDecl* fn = nullptr;
                for (const FuncDecl& f : info.comp->funcs)
                    if (f.name == s.click_fn)
                        fn = &f;
                o << "\nvoid " << cls << "::dil_slot_" << s.cxx << "_clicked_(int i)\n{\n";
                if (fn && fn->uses_ctx)
                    o << "    if (ctx_)\n        fn_" << s.click_fn << "(*ctx_, i);\n}\n";
                else
                    o << "    fn_" << s.click_fn << "(i);\n}\n";
            }
        }
        for (const Element* rep : blocks_in(info, scope))
        {
            if (follows_model(*rep))
                apply_def(o, info, *rep);
            else
                resize_def(o, info, *rep);
        }

        if (follows_in(info, scope))
        {
            o << "\nvoid " << cls << "::dil_models_()\n{\n";
            for (const Element* rep : blocks_in(info, scope))
                if (follows_model(*rep))
                    o << "    if (rep" << rep->repeat_index << "_q_.pending())\n"
                         "        dil_rep" << rep->repeat_index << "_apply_();\n";
            o << "}\n";
        }

        for (const Element* e : holders_in(info, scope))
        {
            if (kind_of_loader(*e))
            {
                // What a Loader reports: whether it holds anything, and whether
                // that was just made.
                o << "\nvoid " << cls << "::dil_status_" << e->var << "_(bool made)\n{\n"
                     "    const size_t dil_shown_ = 0";
                for (const ElementPtr& ch : e->children)
                    if (ch->repeat && !ch->children.empty())
                        o << " + " << rep_vec(*ch) << ".size()";
                o << ";\n"
                     "    " << e->var << ".set_loaded(dil_shown_ > 0, made);\n}\n";
            }
        }

        if (ticks_detached(info, scope))
        {
            o << "\nvoid " << cls << "::dil_tick_detached_(const dil::Ctx& c)\n{\n";
            for (const Element* rep : blocks_in(info, scope))
            {
                if (rep->detached && !rep->in_view && !rep->view_section && !rep->feed_inst)
                    o << "    for (auto* dil_r_ : " << rep_vec(*rep) << ")\n"
                         "        dil_r_->item().tick(c);   // nobody's children, so nothing else ticks them\n";
                if (ticks_detached(info, rep))
                    o << "    for (auto* dil_r_ : " << rep_vec(*rep) << ")\n"
                         "        dil_r_->dil_tick_detached_(c);\n";
            }
            o << "}\n";
        }

        for (const Element* e : holders_in(info, scope))
        {
            // An instance of a component (a Menu holding a `for` of items)
            // takes its children in the container its `default property`
            // names, as its constructor-time children do (child_add()).
            const bool through = e->instance_of && e->instance_of->default_container;
            const std::string holder = through ? e->var + ".dil_content_item_()" : e->var;
            o << "\nvoid " << cls << "::dil_rebuild_" << e->var << "_()\n{\n";
            if (through)
                o << "    " << e->var << ".dil_clear_content_();\n";
            else
                o << "    " << e->var << ".children.clear();\n"
                     "    dil::relayout(&" << e->var << ");\n";
            for (const ElementPtr& ch : e->children)
            {
                if (ch->pseudo || ch->is_handler || !ch->attached_as.empty())
                    continue;   // attached once, in the constructor
                if (!ch->repeat && installed_once(*e, *ch))
                    continue;   // a slot or an overlay child: the constructor's too
                if (!ch->repeat)
                {
                    o << "    " << holder << ".add(&" << element_item(*ch, "") << ");\n";
                    continue;
                }
                if (ch->children.empty() || ch->detached)
                    continue;
                // A delegate in the overlay (a Window per row): its copies
                // are placed and painted by no one here, as one written is.
                if (ch->overlay || (ch->children.size() == 1 && ch->children[0]->overlay))
                    continue;
                o << "    for (auto* dil_r_ : " << rep_vec(*ch) << ")\n"
                     "        " << holder << ".add(&dil_r_->item());\n";
            }
            if (!scope || scope_creates(info, scope))
                o << "    dil_created_.refill(" << holder << ");   // what was created into it\n";
            o << "}\n";
        }
    }

    // What a scope's constructor does for the blocks it holds: a block over a
    // list follows it from the start, and a container holding a block is
    // filled once before any copy exists, so what else it holds is there.
    void block_ctor(std::ostringstream& o, const Info& info, const Element* scope) const
    {
        for (const Element* rep : blocks_in(info, scope))
        {
            const std::string n = std::to_string(rep->repeat_index);
            if (rep->repeat_active)
                continue;   // its count follows the list while it is active
            if (rep->model_kind == 'l' && rep->list_prop)
                o << "    rep" << n << "_q_.follow(&" << (scope ? "o_->" : "") << "dil_list_"
                  << rep->list_prop->name << "_);\n";
            if (rep->model_kind == 'v')
                o << "    rep" << n << "_q_.follow(&rep" << n << "_own_);\n";
        }
        for (const Element* rep : blocks_in(info, scope))
        {
            if (!table_block(*rep))
                continue;
            const std::string n = std::to_string(rep->repeat_index);
            const std::string v = rep->parent->var + ".delegate.";
            o << "    " << v << "scope        = this;\n"
                 "    " << v << "row_count    = &dil_table" << n << "_rows_;\n"
                 "    " << v << "column_count = &dil_table" << n << "_columns_;\n"
                 "    " << v << "make         = &dil_table" << n << "_make_;\n"
                 "    " << v << "drop         = &dil_view" << n << "_drop_;\n"
                 "    " << v << "item         = &dil_view" << n << "_item_;\n"
                 "    " << v << "index        = &dil_table" << n << "_index_;\n"
                 "    " << v << "pooled       = &dil_view" << n << "_pooled_;\n"
                 "    " << v << "reused       = &dil_table" << n << "_reused_;\n";
            if (follows_model(*rep))
                o << "    " << v << "changed      = &dil_view" << n << "_changed_;\n";
            if (rep->edit_elem)
                o << "    " << v << "editor_focus = &dil_table" << n << "_editor_;\n"
                     "    " << v << "editor_commit = &dil_table" << n << "_commit_;\n";
            if (rep->parent->col_provider)
                o << "    " << v << "column_width = &dil_table" << n << "_colw_;\n";
            if (rep->parent->row_provider)
                o << "    " << v << "row_height   = &dil_table" << n << "_rowh_;\n";
            // persistedItems, for create() over a table's DelegateModel (2026-12-08).
            if (rep->dm_model && !rep->dm_model->owning_repeat)
            {
                // from a copy's view, the component's DelegateModel (D57)
                const std::string at = (scope ? "o_->" : "") + rep->dm_model->var;
                o << "    " << v << "persisted = [](void* dil_s0_, int dil_row_) {\n"
                     "        auto* s = static_cast<" << scope_cls(info, scope) << "*>(dil_s0_);\n"
                     "        return ((s->" << at << ".groups_at(s->" << at << ".filter_group(), dil_row_) >> 31) & 1u) != 0;\n    };\n";
            }
        }
        // A copy's own TreeView, over the component's rows.
        if (scope)
            for (const Element* e : elements_in(info, scope))
                if (e->tree_rows && e->owning_repeat == scope)
                    tree_hooks_install(o, "o_->" + e->tree_rows->var, e->var);
        for (const Element* e : elements_in(info, scope))
            if (e->sync_target && e->owning_repeat == scope)
                o << "    " << e->var << ".sync_view = &" << e->sync_target->var << ";\n";

        // A view over an ObjectModel hands out its items, which the
        // component holds and never drops.
        for (const Element* e : elements_in(info, scope))
        {
            if (!e->object_model || e->owning_repeat != scope)
                continue;
            const std::string v   = e->var + ".delegate.";
            const std::string cls = scope_cls(info, scope);
            const size_t      n   = e->object_model->object_items.size();
            o << "    " << v << "scope = this;\n"
                 "    " << v << "count = [](void*) { return " << n << "; };\n"
                 "    " << v << "make  = [](void* dil_s0_, int dil_row_, const dil::Ctx*) -> void* {\n"
                 "        " << cls << "* s = static_cast<" << cls << "*>(dil_s0_);\n"
                 "        (void)s;\n"
                 "        switch (dil_row_)\n        {\n";
            for (size_t i = 0; i < n; ++i)
                o << "        case " << i << ": return static_cast<dil::Item*>(&"
                  << element_item(*e->object_model->object_items[i], "s->") << ");\n";
            o << "        default: return nullptr;\n        }\n    };\n"
                 "    " << v << "drop  = [](void*, void*) {};   // kept, \n"
                 "    " << v << "item  = [](void* dil_r_) { return static_cast<dil::Item*>(dil_r_); };\n";
        }
        for (const Element* rep : blocks_in(info, scope))
        {
            if (!rep->in_view || !rep->parent || table_block(*rep))
                continue;
            const std::string n = std::to_string(rep->repeat_index);
            const std::string v = rep->parent->var + ".delegate.";
            // persistedItems: a row there keeps its copy.
            if (rep->dm_model && !rep->dm_model->owning_repeat)
            {
                // from a copy's view, the component's DelegateModel (D57)
                const std::string at = (scope ? "o_->" : "") + rep->dm_model->var;
                o << "    " << v << "persisted = [](void* dil_s0_, int dil_row_) {\n"
                     "        auto* s = static_cast<" << scope_cls(info, scope) << "*>(dil_s0_);\n"
                     "        return ((s->" << at << ".groups_at(s->" << at << ".filter_group(), dil_row_) >> 31) & 1u) != 0;\n"
                     "    };\n";
            }
            o << "    " << v << "scope = this;\n"
                 "    " << v << "count = &dil_view" << n << "_count_;\n"
                 "    " << v << "make  = &dil_view" << n << "_make_;\n"
                 "    " << v << "drop  = &dil_view" << n << "_drop_;\n"
                 "    " << v << "item  = &dil_view" << n << "_item_;\n"
                 "    " << v << "index = &dil_view" << n << "_index_;\n";
            if (follows_model(*rep))
                o << "    " << v << "changed = &dil_view" << n << "_changed_;\n";
            if (view_reuses(*rep))
                o << "    " << v << "pooled = &dil_view" << n << "_pooled_;\n"
                     "    " << v << "reused = &dil_view" << n << "_reused_;\n";
            if (!rep->parent->section_role.empty() && follows_model(*rep))
                o << "    " << v << "section = &dil_label" << n << "_;\n";
            if (rep->path_place_slot >= 0)
                o << "    " << v << "placed = &dil_view" << n << "_placed_;\n";
            if (view_event(*rep, "onAdd"))
                o << "    " << v << "added = &dil_view" << n << "_added_;\n";
            if (view_event(*rep, "onRemove"))
                o << "    " << v << "removing = &dil_view" << n << "_removing_;\n";
            if (rep->parent->section_labels != 1)
                o << "    " << rep->parent->var << ".section_labels = " << rep->parent->section_labels << ";\n";
        }
        for (const Element* rep : blocks_in(info, scope))
        {
            if (!rep->view_section || !rep->parent)
                continue;
            const std::string n = std::to_string(rep->repeat_index);
            const std::string v = rep->parent->var + ".delegate.";
            o << "    " << v << "make_section = &dil_sec" << n << "_make_;\n"
                 "    " << v << "drop_section = &dil_sec" << n << "_drop_;\n"
                 "    " << v << "section_item = &dil_sec" << n << "_item_;\n"
                 "    " << v << "section_text = &dil_sec" << n << "_text_;\n";
        }
        for (const Element* e : holders_in(info, scope))
            o << "    dil_rebuild_" << e->var << "_();\n";
    }

    // The class of each repeated block, and what the component does with the
    // blocks it holds itself.
    void repeat_defs(std::ostringstream& o, const Info& info) const
    {
        for (const Element* rep : info.repeats)
            if (!rep->children.empty())
                rep_defs(o, info, *rep);
        scope_defs(o, info, nullptr);
    }

    void rep_defs(std::ostringstream& o, const Info& info, const Element& blk) const
    {
        const Component&  c   = *info.comp;
        const std::string g   = c.name + "_g";
        const Element*    rep = &blk;
        const std::string cls = c.name + "::" + rep_cls(blk);
        const std::string up  = blk.owning_repeat ? rep_cls(*blk.owning_repeat) : std::string();
        const Ek          in_it{ "", false, "o_->", rep };

        std::vector<const Element*> own;
        std::vector<const Element*> nested;
        for (const Element* e : elements_in(info, rep))
            if (e->owning_repeat == rep)
            {
                own.push_back(e);
                if (e->instance_of)
                    nested.push_back(e);
            }

        // ---- the constructor ----
        o << "\n" << cls << "::" << rep_cls(blk) << "(" << c.name << "* o, "
          << (up.empty() ? "" : up + "* up, ") << "int i)\n"
             "    : o_(o), " << (up.empty() ? "" : "dil_up_(up), ") << "i_(i)\n{\n";
        for (const Element* e : own)
        {
            if (e->pseudo)
                continue;
            // A container holding a block is filled by its rebuild, all but
            // its slot and overlay children (2026-10-19 E2-2/E2-3).
            const bool holder = has_repeat(*e);
            for (const ElementPtr& ch : e->children)
            {
                if (ch->pseudo || ch->is_handler || !ch->attached_as.empty() || ch->repeat)
                    continue;
                if (holder && !installed_once(*e, *ch))
                    continue;
                if (placed_by_parent(*ch))
                    o << "    " << e->var << child_add(*e, *ch) << element_item(*ch, "") << ");\n";
                else if (ch->instance_of)
                    o << "    " << ch->var << ".dil_overlay_parent_ = &"
                      << element_item(*e, "") << ";\n";   // where it was written
            }
        }
        for (const Element* e : own)
            if (e->is_handler && e->parent)
                o << "    " << e->var << ".attach("
                  << element_item(*e->parent, in_it.of(e->parent)) << ");\n";
        for (const Element* e : own)
            if ((e->attached_as == "header" || e->attached_as == "footer" ||
                 e->attached_as == "highlight") && e->parent)
                o << "    " << in_it.of(e->parent) << e->parent->var << "." << e->attached_as << " = &"
                  << element_item(*e, "") << ";\n"
                     "    " << element_item(*e, "") << ".layout_owner = &"
                  << element_item(*e->parent, in_it.of(e->parent)) << ";\n";
        for (const Element* e : own)
            if (!e->attached_as.empty() && !attached_by_hand(e->attached_as) && e->parent)
                o << "    " << e->var << ".attach_to(" << in_it.of(e->parent) << e->parent->var
                  << ", " << (e->attached_as.find(".vertical") != std::string::npos ? "true" : "false")
                  << ");\n";
        const std::vector<MultiHook> multi = multi_hooks(info, rep);
        // A copy's handlers: its own elements' and its Connections' (a
        // Connections is pseudo, and was skipped with the rest until the
        // 2026-10-19 review, E2-1). One of a signal outside the copy links
        // into that signal's list; one the copy's own fan calls is not hooked.
        auto copy_hooks = [&](const Element& e) {
            for (const Handler& h : e.handlers)
            {
                if (copy_link(e, h))
                    copy_link_attach(o, info, cls, e, h, in_it, "    ");
                else if (!in_own_fan(info, rep, e, h))
                    hook_handler(o, cls, e, h, "this", &multi);
            }
        };
        for (const Element* e : own)
        {
            if (e->pseudo)
            {
                if (e->kind == "Connections")
                    copy_hooks(*e);
                continue;
            }
            element_defaults(o, *e);
            app_font_default(o, *e);
            anchor_wiring(o, *e, rep);
            for (const Assignment& a : e->props)
                ctor_assignment(o, info, *e, a);
            copy_hooks(*e);
        }
        fan_installs(o, info, rep, cls);
        heard_calls(o, info, rep);
        o << "#if defined(DIL_HOOKS)\n";
        for (const Element* e : own)
            if (!e->pseudo && !e->is_handler && !attached_by_hand(e->attached_as))
                o << "    dil::tag_kind(&" << element_item(*e, "") << ", " << cxx_string(e->kind) << ");\n";
        o << "#endif\n";
        list_model_rows(o, info, rep);
        const Element* root = blk.children[0].get();
        for (const PropDecl& bp : root->block_props)
            if (bp.init && !bp.derived)
                o << "    " << bp.name << "_ = " << ex(*bp.init, in_it) << ";\n";
        // persist: each copy under its own key -- loaded when
        // the copy is made, and again whenever it starts standing for another
        // row (reuse, an index shift): a recycled copy kept the previous row's
        // saved value and then stored it under the new key (dilc review
        // 2026-10-18).
        auto persist_reloads = [&, root](const char* ind, bool dirty) {
            for (const PropDecl& bp : root->block_props)
                if (bp.persist && !bp.derived)
                {
                    // On a reload, the declared value first: the keyed get's
                    // fallback would otherwise be the previous row's live
                    // value (dilc review pass 2, 2026-10-18). The constructor
                    // has just assigned it on the first load.
                    if (dirty)
                    {
                        const std::string di = default_init(bp.type);
                        o << ind << bp.name << "_ = "
                          << (bp.init ? ex(*bp.init, in_it)
                              : di.rfind(" = ", 0) == 0 ? di.substr(3) : std::string("{}")) << ";\n";
                    }
                    o << ind << "{ const std::string dil_key_ = " << persist_copy_key(info, bp, in_it)
                      << "; " << persist_load(bp.type, "dil_key_.c_str()", bp.name + "_") << " }\n";
                    if (dirty)
                    {
                        o << ind << "dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                          << slot_id(info.slots[(size_t)bp.slot]) << "]);\n";
                        const std::string x = exports_of(info, bp.slot, "");
                        if (!x.empty())
                            o << ind << x << "\n";
                    }
                }
        };
        persist_reloads("    ", false);
        block_ctor(o, info, rep);
        anim_seeds(o, info, rep);
        // Made now: the globals as they are now are no change to it.
        for (const Handler* h : block_global_watches(info, rep))
            o << "    dil_seen_g" << h->index << "_ = " << global_watch_version(*h) << ";\n";
        for (const Element* e : elements_in(info, rep))
            if (e->instance_of && e->owning_repeat == rep)
                o << "    " << e->var << ".dil_wake_.link(&dil_wake_);\n";
        // What it marks reaches its holder, which may rest only when it does.
        o << "    dil_wake_.link(" << (rep->owning_repeat ? "&up->dil_wake_" : "&o->dil_wake_") << ");\n";
        o << "\n    dirty_.set_all();   // a new copy has computed nothing yet\n}\n";

        for (const PropDecl& bp : root->block_props)
        {
            if (bp.derived)
                continue;
            o << "\nvoid " << cls << "::set_" << bp.name << "(" << cxx_param(bp.type) << " v)\n{\n"
                 "    if (" << bp.name << "_ == v)\n        return;\n"
                 "    " << bp.name << "_ = v;\n"
                 "    dil_bp_" << bp.name << "_changed_();\n}\n";
            // What a write anywhere into it does after: a whole value from the
            // setter, or a part of it -- `tags.append(x)`, `p.n = 5` (dilc
            // review 2026-10-19 S2-12).
            o << "\nvoid " << cls << "::dil_bp_" << bp.name << "_changed_()\n{\n";
            if (bp.persist)
                o << "    { const std::string dil_key_ = " << persist_copy_key(info, bp, in_it) << "; "
                  << persist_store(bp.type, "dil_key_.c_str()", bp.name + "_") << " }\n";
            o << ""
                 "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)bp.slot]) << "]);\n";
            const std::string x = exports_of(info, bp.slot, "");
            if (!x.empty())
                o << "   " << x << "\n";
            o << "}\n";
        }

        // ---- handlers ----
        for (const Element* e : own)
            for (const Handler& h : e->handlers)
            {
                o << "\n" << handler_ret(h) << " " << cls << "::h" << h.index << "_(" << handler_params(h) << ")\n{\n";
                const Ek in_handler{ "self.", false, "self.o_->", rep };
                if (h.is_native)
                {
                    // C++ in a copy sees what C++ anywhere in the component
                    // sees -- `self` is the component, every element by its
                    // id -- with the elements of this copy and of the copies it
                    // is inside, and their indexes and rows.
                    o << "    " << rep_cls(blk) << "& copy_ = *static_cast<" << rep_cls(blk)
                      << "*>(self_);\n"
                         "    [[maybe_unused]] " << c.name << "& self = *copy_.o_;\n"
                         "    // A copy a view has parked is detached, and a pointer it still\n"
                         "    // holds can finish on it: the component's frame is then the frame.\n"
                         "    const dil::Ctx& c = *(copy_.ctx_ ? copy_.ctx_ : copy_.o_->ctx_);\n"
                         "    (void)c;\n"
                      << unused_params(h);
                    const Ek at{ "copy_.", false, "copy_.o_->", rep };
                    for (const Element* x : info.elements)
                        if (!x->id.empty() && !x->pseudo && encloses(x->owning_repeat, rep))
                            o << "    [[maybe_unused]] " << element_type(*x) << "& " << x->id << " = "
                              << (x->owning_repeat ? at.of(x) : std::string("self.")) << x->var << ";\n";
                    // Innermost first; a name an inner block gives hides an outer
                    // block's, as a Repeater's `index` hides the one around it.
                    std::vector<std::string> named;
                    auto fresh = [&](const std::string& n) {
                        if (n.empty() || std::find(named.begin(), named.end(), n) != named.end())
                            return false;
                        named.push_back(n);
                        return true;
                    };
                    for (const Element* r = rep; r; r = r->owning_repeat)
                    {
                        const std::string idx = at.copy_of(r) + "i_";
                        // A table<T>'s copy reads its cell, as the reads above do: the
                        // scope has no dil_row for it (review 2026-11-08).
                        const std::string row = (r->owning_repeat ? at.copy_of(r->owning_repeat)
                                                                  : std::string("self.")) +
                                                (r->table_cells
                                                     ? "dil_cell" + std::to_string(r->repeat_index) + "_(" + idx +
                                                           ", " + at.copy_of(r) + "col_)"
                                                     : "dil_row" + std::to_string(r->repeat_index) + "_(" + idx + ")");
                        std::vector<std::string> ints;
                        std::vector<std::string> rows;
                        if (!r->repeat_var_made)
                            ints.push_back(r->repeat_var);
                        if (r->repeat_element)
                            ints.push_back("index");
                        if (follows_model(*r))
                        {
                            rows.push_back(r->repeat_row);
                            if (r->repeat_element)
                            {
                                rows.push_back("modelData");
                                rows.push_back("model");
                            }
                        }
                        else
                        {
                            ints.push_back(r->repeat_row);
                            if (r->repeat_element)
                                ints.push_back("modelData");
                        }
                        for (const std::string& n : ints)
                            if (fresh(n))
                                o << "    [[maybe_unused]] const int " << n << " = " << idx << ";\n";
                        for (const std::string& n : rows)
                            if (fresh(n))
                                o << "    [[maybe_unused]] const " << row_type_cxx(*r) << "& " << n << " = "
                                  << row << ";\n";
                    }
                    native_body(o, h.native, h.native_line);
                }
                else
                {
                    o << "    " << rep_cls(blk) << "& self = *static_cast<" << rep_cls(blk)
                      << "*>(self_);\n"
                         "    // A copy a view has parked is detached, and a pointer it still\n"
                         "    // holds can finish on it: the component's frame is then the frame.\n"
                         "    const dil::Ctx& c = *(self.ctx_ ? self.ctx_ : self.o_->ctx_);\n"
                         "    (void)c;\n"
                      << unused_params(h);
                    stop_returns_value_ = handler_ret(h) != "void";
                    block(o, h.body.stmts, h.body, in_handler, info, 1);
                    dl::cpp(o, opt_.debug_lines);   // the rest is dilc's own
                    stop_returns_value_ = false;
                }
                o << "}\n";
            }
        multi_hook_defs(o, cls, multi);
        fan_fn_defs(o, info, rep, cls);

        // ---- a view's pooling ----
        if (view_reuses(blk))
            for (const char* which : { "pooled", "reused" })
            {
                const bool     pooled = std::string(which) == "pooled";
                const Handler* h = view_event(blk, pooled ? "onPooled" : "onReused");
                o << "\nvoid " << cls << "::dil_" << which << "_(" << (pooled ? "" : "bool reload")
                  << ")\n{\n";
                // The reuse path may hand the copy a new row under the SAME
                // index (a table's cell), which dil_set_index_ cannot see.
                if (!pooled)
                {
                    o << "    if (reload)\n    {\n";
                    persist_reloads("        ", true);
                    o << "    }\n    (void)reload;\n";
                }
                if (h)
                    o << "    h" << h->index << "_(this);\n";
                // Parked, a copy hears nothing -- nor do the copies inside it
                // (dilc review 2026-10-19 E2-1) -- and the frame it was last
                // attached to is gone: whatever still reaches it uses the
                // component's (E2-4).
                o << (pooled ? "    dil_unlink_();\n    ctx_ = nullptr;\n" : "    dil_relink_();\n");
                o << "}\n";
            }

        // ---- its links to signals outside it, and its inner copies' ----
        for (const char* which : { "unlink", "relink" })
        {
            const bool un = std::string(which) == "unlink";
            o << "\nvoid " << cls << "::dil_" << which << "_()\n{\n";
            for (const Element* e : own)
                for (const Handler& lh : e->handlers)
                    if (copy_link(*e, lh))
                    {
                        if (un)
                            o << "    gsl" << lh.index << "_.detach();\n";
                        else
                            copy_link_attach(o, info, cls, *e, lh, in_it, "    ");
                    }
            // Parked, it heard no change of a global it watches: attached
            // again, it starts from the globals as they are now.
            if (!un)
                for (const Handler* h : block_global_watches(info, rep))
                    o << "    dil_seen_g" << h->index << "_ = " << global_watch_version(*h) << ";\n";
            each_copy(o, info, rep, std::string("dil_r_->dil_") + which + "_();");
            // The instances it holds: pointed at a frame that outlives the
            // park -- the one they were attached to dies with its frame (as
            // E2-4's copy did) -- and, where they link to a global's signal,
            // parked themselves.
            if (un && !nested.empty())
                o << "    static const dil::Ctx dil_parked_{};   // no frame: parked\n";
            for (const Element* e : nested)
            {
                if (un)
                    o << "    " << e->var << ".dil_attach_(&dil_parked_);\n";
                if (e->instance_of->has_park)
                    o << "    " << e->var << ".dil_" << (un ? "park" : "unpark") << "_();\n";
            }
            if (un)
                o << "    ctx_ = nullptr;   // its handlers fall back to the component's\n";
            o << "}\n";
        }

        // ---- a table's edit delegate ----
        if (blk.edit_elem)
        {
            const Handler* commit = nullptr;
            for (const Handler& h : blk.edit_elem->handlers)
                if (h.kind == HandlerKind::ViewEvent && h.rt_field == "onCommit")
                    commit = &h;
            o << "\nvoid " << cls << "::dil_commit_()\n{\n";
            if (commit)
                o << "    h" << commit->index << "_(this);\n";
            o << "}\n"
                 "\nint " << cls << "::dil_editor_focus_(bool take)\n{\n"
                 "    dil::Item& it = " << element_item(*blk.edit_elem, "") << ";\n"
                 "    if (take)\n        it.force_active_focus();\n"
                 "    return it.active_focus() ? 1 : 0;\n}\n";
        }

        if (view_event(blk, "onAdd") || view_event(blk, "onRemove"))
        {
            o << "\nvoid " << cls << "::dil_view_event_(int which)\n{\n";
            if (const Handler* h = view_event(blk, "onAdd"))
                o << "    if (which == 0)\n        h" << h->index << "_(this);\n";
            if (const Handler* h = view_event(blk, "onRemove"))
                o << "    if (which == 1)\n        h" << h->index << "_(this);\n";
            o << "    (void)which;\n}\n";
        }

        // ---- a repeated slot's element, handed in by the instance's writer ----
        for (const SlotDecl& s : info.comp->slots)
        {
            if (s.repeat_block != &blk || !s.holder_elem)
                continue;
            const std::string h = s.holder_elem->var;
            o << "\nvoid " << cls << "::dil_fill_" << s.cxx << "_(dil::Item* it)\n{\n"
                 "    " << h << ".children.clear();\n"
                 "    dil::relayout(&" << h << ");\n"
                 "    if (it)\n"
                 "    {\n"
                 "        " << h << ".add(it);\n"
                 "        return;\n"
                 "    }\n";
            for (const ElementPtr& ch : s.holder_elem->children)
                if (ch && !ch->pseudo && !ch->is_handler && ch->attached_as.empty() && !ch->repeat)
                    o << "    " << h << ".add(&" << element_item(*ch, "") << ");   // the default\n";
            o << "}\n";
        }

        // ---- the index ----
        o << "\nvoid " << cls << "::dil_set_index_(int i)\n{\n"
             "    if (i_ == i)\n        return;\n"
             "    i_ = i;\n"
             "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)blk.repeat_index_slot]) << "]);\n";
        // A table's copies reload in dil_set_cell_, once the column is
        // current too: a copy moved to a new column alone never comes this
        // way (dilc review pass 2, 2026-10-18).
        if (!table_block(blk))
            persist_reloads("    ", true);
        o << "}\n";
        if (blk.path_place_slot >= 0)
            o << "\nvoid " << cls << "::dil_path_placed_()\n{\n"
                 "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
              << slot_id(info.slots[(size_t)blk.path_place_slot]) << "]);\n}\n";
        if (table_block(blk))
        {
            // A horizontal header's copies are indexed by column; every other
            // table's by row.
            o << "\nvoid " << cls << "::dil_set_cell_(int row, int column)\n{\n"
                 "    dil_set_index_(" << (blk.parent->kind == "HorizontalHeaderView" ? "column" : "row")
              << (blk.model_kind == 'r' ? std::string(blk.owning_repeat ? " + dil_up_" : " + o_") + "->dil_rep" +
                                              std::to_string(blk.repeat_index) + "_from_"
                                        : std::string())
              << ");\n"
                 "    if (row_ == row && col_ == column)\n        return;\n"
                 "    row_ = row;\n"
                 "    col_ = column;\n";
            if (blk.cell_slot >= 0)
                o << "    dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)blk.cell_slot]) << "]);\n";
            persist_reloads("    ", true);
            o << "}\n";
        }

        const bool creates = scope_creates(info, rep);
        o << "\nvoid " << cls << "::dil_attach_(const dil::Ctx* c)\n{\n    ctx_ = c;\n";
        if (creates)
            o << "    dil_created_.attach(c);\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_attach_(c);\n";
        each_copy(o, info, rep, "dil_r_->dil_attach_(c);");
        o << "}\n";

        // What the component does each frame for the instances and copies it
        // holds, done by the copy for the ones inside it.
        o << "\nvoid " << cls << "::dil_sync_(const dil::Ctx& c)\n{\n    (void)c;\n";
        if (creates)
            o << "    dil_created_.sync(c);\n"
                 "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
                 "        seen_created_ = dil_created_.revision_all();\n"
                 "        layout_dirty_ = true;\n    }\n";
        created_polls(o, info, rep, nullptr);
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_sync_if_(c, o_->dil_hidden_in_ || !o_->" << info.comp->root->var << ".visible || !item().visible);\n";
        each_copy(o, info, rep, "dil_r_->dil_sync_(c);");
        o << "}\n";
        o << "\nvoid " << cls << "::dil_run_changed_(const dil::Ctx& c)\n{\n    (void)c;\n";
        {
            std::ostringstream ev;
            block_events_run(ev, info, rep);
            if (!ev.str().empty())
                o << "    bool dil_ran_ = false;\n" << ev.str() << "    (void)dil_ran_;\n";
        }
        {
            const auto ws = block_watches(info, rep);
            for (size_t i = 0; i < ws.size(); ++i)
            {
                bool again = false;
                for (size_t j = 0; j < i; ++j)
                    again = again || ws[j].second == ws[i].second;
                if (again)
                    continue;
                const std::string n = ws[i].second->name;
                // A popup's `visible:` (sema's popup_visible_bindings): one
                // that starts out true opens it at the first look.
                const bool popup = n.rfind("dilPopupVisible", 0) == 0;
                o << "    if (!dil_seen_" << n << "_ok_ || dil_seen_" << n << "_ != " << n << "_)\n    {\n"
                     "        const bool dil_first_ = !dil_seen_" << n << "_ok_;\n"
                     "        dil_seen_" << n << "_    = " << n << "_;\n"
                     "        dil_seen_" << n << "_ok_ = true;\n"
                     "        if (!dil_first_" << (popup ? " || " + n + "_" : std::string()) << ")\n        {\n";
                for (size_t j = i; j < ws.size(); ++j)
                    if (ws[j].second == ws[i].second)
                        o << "            h" << ws[j].first->index << "_(this);\n";
                o << "        }\n    }\n";
            }
        }
        for (const Handler* h : block_global_watches(info, rep))
            o << "    { const uint32_t dil_v_ = " << global_watch_version(*h) << ";\n"
                 "      if (dil_seen_g" << h->index << "_ != dil_v_)\n      {\n"
                 "          dil_seen_g" << h->index << "_ = dil_v_;\n"
                 "          h" << h->index << "_(this);\n      } }\n";
        for (const Element* e : nested)
            o << "    " << e->var << ".dil_run_changed_(c);\n";
        each_copy(o, info, rep, "dil_r_->dil_run_changed_(c);");
        if (creates)
            o << "    dil_created_.run_changed(c);\n";
        o << "}\n";
        o << "\nbool " << cls << "::dil_run_later_(const dil::Ctx& c)\n{\n    (void)c;\n"
             "    bool dil_ran_ = false;   // whether any queued function ran below\n";
        for (const Element* e : nested)
            if (e->instance_of->has_later)
                o << "    if (" << e->var << ".dil_run_later_(c))\n        dil_ran_ = true;\n";
        each_copy(o, info, rep, "if (dil_r_->dil_run_later_(c))\n            dil_ran_ = true;");
        if (creates)
            o << "    if (dil_created_.run_later(c))\n        dil_ran_ = true;\n";
        o << "    return dil_ran_;\n}\n";

        // Whether what this copy holds read geometry its holder's layout then
        // moved -- a Button's `implicitWidth: labelHolder.implicitWidth`,
        // settled in the last pass. The component asks every copy, as it asks
        // the instances it holds itself, so a Button in a `for` gets the second
        // layout a Button outside one gets.
        o << "\nbool " << cls << "::dil_geo_moved_()\n{\n";
        for (const Element* e : nested)
            o << "    if (" << e->var << ".dil_geo_moved_())\n        return true;\n";
        each_copy(o, info, rep, "if (dil_r_->dil_geo_moved_())\n            return true;");
        o << "    return false;\n}\n";

        // What this copy holds first, for the reason the component's own
        // dil_poll_scroll_() gives.
        o << "\nbool " << cls << "::dil_poll_scroll_()\n{\n    bool dil_moved_ = false;\n"
             "    const bool dil_first_ = !dil_polled_;   // see dil_polled_\n"
             "    dil_polled_ = true;\n"
             "    (void)dil_first_;\n";
        for (const Element* e : nested)
            if (e->instance_of->has_scroll)
                o << "    if (" << e->var << ".dil_poll_scroll_())\n        dil_moved_ = true;\n";
        each_copy(o, info, rep, "if (dil_r_->dil_poll_scroll_())\n            dil_moved_ = true;");
        for (const Slot& s : slots_owned(info, rep))
        {
            if (s.is_poll && s.elem && s.elem->owning_repeat == rep)
            {
                const std::string seen = poll_seen(s);
                const std::string got  = poll_read(s);
                o << "    if (" << got << " != " << seen << " || dil_first_)\n    {\n"
                     "        const bool differs_ = " << got << " != " << seen << ";\n"
                     "        " << seen << " = " << got << ";\n"
                     "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s)
                  << "]);\n"
                     "        dil_moved_ = true;\n"
                     "        if (differs_)\n        {\n";
                changed_calls(o, info, s, got);
                o << "        }\n    }\n";
                continue;
            }
            if (s.is_shown && s.elem && s.elem->owning_repeat == rep)
            {
                const std::string seen = "seen_shown_" + s.elem->var;
                const std::string now  = element_item(*s.elem, "") + ".effective_visible()";
                o << "    if (" << now << " != " << seen << " || dil_first_)\n    {\n"
                     "        " << seen << " = " << now << ";\n"
                     "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                     "        dil_moved_ = true;\n"
                     "    }\n";
                continue;
            }
            if (s.is_enabled && s.elem && s.elem->owning_repeat == rep)
            {
                const std::string seen = "seen_enabled_" + s.elem->var;
                const std::string now  = element_item(*s.elem, "") + ".effective_enabled()";
                o << "    if (" << now << " != " << seen << " || dil_first_)\n    {\n"
                     "        " << seen << " = " << now << ";\n"
                     "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                     "        dil_moved_ = true;\n    }\n";
                continue;
            }
            if (!s.is_scroll || !s.elem || s.elem->owning_repeat != rep)
                continue;
            const std::string v = s.elem->var;
            o << "    if (" << v << scroll_probe(*s.elem) << " != seen_" << v << " || dil_first_)\n    {\n";
            if (!s.changed_handlers.empty())   // as above: only a handler reads it
                o << "        const bool differs_ = " << v << scroll_probe(*s.elem) << " != seen_" << v << ";\n";
            o << "        seen_" << v << " = " << v << scroll_probe(*s.elem) << ";\n"
                 "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n"
                 "        dil_moved_ = true;\n";
            if (!s.changed_handlers.empty())
            {
                o << "        if (differs_)\n        {\n";
                for (int hi : s.changed_handlers)
                    o << "            h" << hi << "_(this);\n";
                o << "        }\n";
            }
            o << "    }\n";
        }
        if (creates)
            o << "    if (dil_created_.poll())\n        dil_moved_ = true;\n"
                 "    if (dil_created_.revision_all() != seen_created_)\n    {\n"
                 "        seen_created_ = dil_created_.revision_all();\n"
                 "        layout_dirty_ = true;\n"
                 "        dil_moved_ = true;\n    }\n";
        created_polls(o, info, rep, "dil_moved_");
        geo_watch_checks(o, info, g, rep, "dil_moved_");
        o << "    return dil_moved_;\n}\n";

        o << "\nbool " << cls << "::dil_pending_() const\n{\n"
             "    if (layout_dirty_)\n        return true;\n"
             "    for (int dil_l0_ = 0; dil_l0_ <= " << g << "::kPasses; ++dil_l0_)\n"
             "        if (dirty_.intersects(" << g << "::kLevels[dil_l0_]))\n            return true;\n";
        for (const Element* e : nested)
            o << "    if (" << e->var << ".dil_awake_() && " << e->var << ".dil_pending_())\n        return true;\n";
        for (const Element* r : blocks_in(info, rep))
        {
            if (follows_model(*r))
                o << "    if (rep" << r->repeat_index << "_q_.pending())\n        return true;\n";
            if (block_handler_of(*r, true))
                o << "    if (!" << rep_vec(*r) << "added_.empty())\n        return true;\n";
            if (block_handler_of(*r, false))
                o << "    if (!" << rep_vec(*r) << "removed_.empty())\n        return true;\n";
        }
        each_copy(o, info, rep, "if (dil_r_->dil_awake_() && dil_r_->dil_pending_())\n            return true;");
        if (creates)
            o << "    if (dil_created_.pending())\n        return true;\n";
        o << "    return false;\n}\n";

        // As the component's: what this copy's dil_run_changed_() would run
        // a handler for, were it called now.
        o << "\nbool " << cls << "::dil_watch_due_() const\n{\n";
        {
            const auto ws = block_watches(info, rep);
            for (size_t i = 0; i < ws.size(); ++i)
            {
                bool again = false;
                for (size_t j = 0; j < i; ++j)
                    again = again || ws[j].second == ws[i].second;
                if (again)
                    continue;
                const std::string n = ws[i].second->name;
                const bool popup = n.rfind("dilPopupVisible", 0) == 0;
                o << "    if (dil_seen_" << n << "_ok_ ? !(dil_seen_" << n << "_ == " << n << "_) : "
                  << (popup ? n + "_" : std::string("false")) << ")\n        return true;\n";
            }
        }
        for (const Handler* h : block_global_watches(info, rep))
            o << "    if (dil_seen_g" << h->index << "_ != " << global_watch_version(*h) << ")\n        return true;\n";
        for (const Element* e : nested)
            if (e->instance_of->has_watch)
                o << "    if (" << e->var << ".dil_watch_due_())\n        return true;\n";
        each_copy(o, info, rep, "if (dil_r_->dil_watch_due_())\n            return true;");
        if (creates)
            o << "    if (dil_created_.watch_due())\n        return true;\n";
        o << "    return false;\n}\n";

        if (rep_has_anim(info, rep))
            step_def(o, info, cls, rep, nested);

        // ---- a copy just made or given a new row, before its view measures it ----
        // Every level, not only the first: a binding that reads laid-out
        // geometry is computed after the layout (level 1 and on), and a view
        // measured the new copy without it -- a HorizontalHeaderView cell's
        // `implicitWidth: win.columnWidth(column)` (it reads table.width) came
        // out as its text's width, and the header's titles lay on top of each
        // other while the table had no rows to take widths from (an app review
        // 23). What those levels had to do stays to do: the frame's own pass
        // after the layout still runs them, with the geometry laid out then
        // (a copy's own frame is still empty here).
        o << "\nvoid " << cls << "::dil_flush_new_(const dil::Ctx& c)\n{\n"
             "    dil_flush_(c, 0);\n"
             "    const auto dil_was_   = dirty_;\n"
             "    bool       dil_later_ = false;\n"
             "    for (int dil_l0_ = 1; dil_l0_ <= " << g << "::kPasses; ++dil_l0_)\n"
             "        if (dirty_.intersects(" << g << "::kLevels[dil_l0_]))\n"
             "        {\n"
             "            dil_flush_(c, dil_l0_);\n"
             "            dil_later_ = true;\n"
             "        }\n"
             "    if (dil_later_)\n"
             "        dirty_.or_mask(dil_was_.w);\n"
             "}\n";

        // ---- this copy's share of the recompute ----
        o << "\nbool " << cls << "::dil_flush_(const dil::Ctx& c, int level)\n{\n"
             "    (void)c;\n";
        if (copy_can_rest_(info, rep) && copy_names_below(info, rep))
            o << "    if (level == 0)\n"
                 "        seen_names_ = dil::a11y::names_generation();   // what it holds is reached below\n";
        chain_resets(o, info, rep);
        if (follows_in(info, rep))
            o << "    if (level == 0)\n        dil_models_();\n";
        if (!blocks_in(info, rep).empty() || (creates && any_creatable(info)))
        {
            o << "    // The copies inside share the slot table too.\n"
                 "    if (dirty_.any())\n    {\n";
            each_copy_share(o, info, rep);
            if (creates && any_creatable(info))
                o << "    dil_created_.share(dirty_.w);\n";
            o << "    }\n";
        }
        // The passes before this one first, those still dirty: see flush()'s
        // note in the component (a slot of an earlier pass written again since
        // it ran would leave this pass's bindings reading its old value).
        o << "    const uint64_t* const due = level <= " << g << "::kPasses\n"
             "                              ? " << g << "::kLevels[level] : nullptr;\n"
             "    if (due && dirty_.intersects(due))\n    {\n"
             "    for (int dil_lv_ = 0; dil_lv_ <= level; ++dil_lv_)\n    {\n"
             "        const uint64_t* const dil_due_ = " << g << "::kLevels[dil_lv_];\n"
             "        if (dil_lv_ < level && !dirty_.intersects(dil_due_))\n"
             "            continue;\n"
             "        if (dirty_.intersects_both(dil_due_, " << g << "::kLayoutMask))\n"
             "            layout_dirty_ = true;\n";
        std::ostringstream cases;
        const std::map<int, std::string> seen_marks = geo_seen_marks(info, g, rep, "            ");
        for (int lv = 0; lv <= info.passes; ++lv)
        {
            bool any = false;
            for (int idx : order_in_copy(info, rep))
            {
                const Slot& s = info.slots[(size_t)idx];
                if (s.level != lv || !slot_in_copy(s, rep))
                    continue;
                std::string stmt = slot_stmt_in(s, in_it, info);
                std::string rl   = relayout_stmt(s, in_it, info) + paint_stmt(s, in_it, info);
                names_only_when_wanted(s, stmt, rl);
                if (stmt.empty() && rl.empty())
                    continue;
                if (!any)
                    cases << "        case " << lv << ":\n";
                any = true;
                {
                    const auto sm = seen_marks.find(idx);
                    if (sm != seen_marks.end())
                        cases << sm->second;
                }
                const std::string broken = s.breakable ? "!broken_.test(" + g + "::" + slot_id(s) + ")"
                                                       : std::string();
                const int dline = opt_.debug_lines ? slot_line(s) : 0;
                dl::at(cases, dline > 0, dline);
                if (rl.empty())
                {
                    cases << "            if (dirty_.test(" << g << "::" << slot_id(s) << ")"
                          << (broken.empty() ? std::string() : " && " + broken)
                          << ")\n                " << stmt << "\n";
                    dl::cpp(cases, dline > 0);
                    continue;
                }
                cases << "            if (dirty_.test(" << g << "::" << slot_id(s) << "))\n            {\n";
                if (!stmt.empty() && broken.empty())
                    cases << "                " << write_then_mark(stmt, rl, "                ");
                else
                {
                    if (!stmt.empty())
                        cases << "                " << "if (" + broken + ")\n                    " << stmt << "\n";
                    cases << "                " << rl << "\n";
                }
                cases << "            }\n";
                dl::cpp(cases, dline > 0);
            }
            if (any)
                cases << "            break;\n";
        }
        // A copy with nothing of its own to recompute still clears its bits.
        if (!cases.str().empty())
            o << "        switch (dil_lv_)\n        {\n" << cases.str()
              << "        default:\n            break;\n        }\n";
        o << "        dirty_.clear_mask(dil_due_);\n    }\n    }\n"
             "    bool dil_need_ = layout_dirty_;\n"
             "    layout_dirty_ = false;\n";
        measure_checks_open(o, info, rep);
        for (const Element* e : nested)
            o << "    if (" << e->var << ".dil_flush_if_(c, level))\n        dil_need_ = true;\n";
        each_copy_flush(o, info, rep);
        if (creates)
            o << "    if (dil_created_.flush(c, level))\n        dil_need_ = true;\n";
        measure_checks(o, info, rep);
        if (copy_can_rest_(info, rep))
        {
            o << "    {\n        bool dil_rest_ = !layout_dirty_";
            for (const Element* e : nested)
                o << " && !" << e->var << ".dil_wake_.set";
            o << ";\n"
                 "        for (int dil_l0_ = 0; dil_rest_ && dil_l0_ <= " << g << "::kPasses; ++dil_l0_)\n"
                 "            if (dirty_.intersects(" << g << "::kLevels[dil_l0_]))\n"
                 "                dil_rest_ = false;\n"
                 "        if (dil_rest_)\n            dil_wake_.set = false;\n    }\n";
        }
        o << "    return dil_need_;\n}\n";

        chain_defs(o, info, rep, cls, in_it);
        scope_defs(o, info, rep);
        block_handler_defs(o, info, rep);
    }

    // Whether a copy of `rep` recomputes slot `s`: its elements' bindings, and
    // the counts of the blocks inside it.
    static bool slot_in_copy(const Slot& s, const Element* rep)
    {
        return s.elem && slot_block(s) == rep && !s.is_index && !s.is_row;
    }

    // Whether `outer` is `inner` or a block around it; null, the component,
    // is around everything.
    static bool encloses(const Element* outer, const Element* inner)
    {
        if (!outer)
            return true;
        for (const Element* r = inner; r; r = r->owning_repeat)
            if (r == outer)
                return true;
        return false;
    }

    //-------------------------------------------------------------------------
    // Reflection
    //-------------------------------------------------------------------------
    //
    // Property accessors go through the generated getters and setters rather
    // than at the members, so a write from the panel dirties exactly the slots
    // dilc worked out it should. A derived property has no setter and is
    // reported readonly.
    //
    // A callback is installed through a trampoline that packs its arguments
    // into dil::Values. The listener lives in a static, one per callback: the
    // preview shows one instance, and a second listen() replaces the first.

    void reflection(std::ostringstream& o, const Info& info) const
    {
        const Component&  c = *info.comp;
        const std::string r = c.name + "_r";

        // Everything whose types reflection can carry, which is every property
        // and callback a .dil can declare.
        size_t props_n = 0;
        for (const PropDecl& p : c.props)
            props_n += reflected(p.type) && !p.hidden ? 1 : 0;
        size_t callbacks_n = 0;
        for (const CallbackDecl& k : c.callbacks)
            callbacks_n += reflected_params(k.params) ? 1 : 0;

        o << "\n#if defined(DIL_HOOKS)\nnamespace {\nnamespace " << r << " {\n";

        for (const PropDecl& p : c.props)
        {
            if (!reflected(p.type) || p.hidden)
                continue;
            o << "\ndil::Value get_" << p.name << "(const dil::Component* c_)\n{\n"
                 "    return dil_types_r::to_value(static_cast<const " << c.name << "*>(c_)->"
              << p.name << "());\n}\n";

            // A readonly property's setter is private: this component decides
            // it, so the panel shows it and cannot type into it. An alias has no
            // slot of its own, so only its own readonly flag says.
            if (p.readonly || (!p.is_alias && info.slots[(size_t)p.slot].derived))
                continue;

            // From the current value, so whatever the incoming Value lacks, such
            // as a field added since it was taken, keeps what it has now.
            o << "void set_" << p.name << "(dil::Component* c_, const dil::Value& v_)\n{\n"
                 "    " << c.name << "* self_ = static_cast<" << c.name << "*>(c_);\n"
                 "    " << cxx_type(p.type) << " x_ = self_->" << p.name << "();\n"
                 "    dil_types_r::from_value(v_, x_);\n"
                 "    self_->set_" << p.name << "(x_);\n}\n";
        }

        if (props_n)
        {
            o << "\nconst dil::PropInfo kProps[] = {\n";
            for (const PropDecl& p : c.props)
            {
                if (!reflected(p.type) || p.hidden)
                    continue;
                const bool derived = !p.is_alias && info.slots[(size_t)p.slot].derived;
                const std::string desc = desc_fn(p.type) == "nullptr"
                                       ? std::string("nullptr") : "&dil_types_r::desc_" + mangle(p.type);
                const bool fixed = derived || p.readonly;
                o << "    { " << cxx_string(p.name) << ", " << value_type(p.type) << ", "
                  << (fixed ? "true" : "false") << ", &get_" << p.name << ", "
                  << (fixed ? std::string("nullptr") : "&set_" + p.name) << ", " << desc << " },"
                  << (derived ? "   // derived: it has a binding of its own"
                              : (p.readonly ? "   // readonly: only its own component sets it"
                                            : (p.is_alias ? "   // alias" : "")))
                  << "\n";
            }
            o << "};\n";
        }

        // What reflection hears a callback through (TypeInfo's CallbackInfo:
        // dil::test's SignalSpy, the preview): a link on the instance's ring,
        // beside every other listener, that hands the arguments over as
        // dil::Values.
        for (const CallbackDecl& k : c.callbacks)
        {
            if (!reflected_params(k.params))
                continue;
            o << "\nstruct " << k.name << "_sink { dil::CallbackSink fn; void* ctx; };\n"
                 "\nvoid sink_" << k.name << "(dil::sig::Link& l_, const void* const* v_)\n{\n"
                 "    if (v_ == dil::sig::kDrop)\n        return;\n"
                 "    const " << k.name << "_sink& s_ = dil::sig::callable<" << k.name << "_sink>(l_);\n";
            if (k.params.empty())
                o << "    s_.fn(s_.ctx, " << cxx_string(k.name) << ", nullptr, 0);\n";
            else
            {
                o << "    dil::Value args[" << k.params.size() << "];\n";
                for (size_t i = 0; i < k.params.size(); ++i)
                    o << "    args[" << i << "] = dil_types_r::to_value(*static_cast<const "
                      << cxx_type(k.params[i].type) << "*>(v_[" << i + 1 << "]));\n";
                o << "    s_.fn(s_.ctx, " << cxx_string(k.name) << ", args, " << k.params.size() << ");\n";
            }
            o << "}\n"
                 "\ndil::Connection attach_" << k.name << "(dil::Component* c_, dil::CallbackSink fn, void* ctx)\n{\n"
                 "    return dil::sig::add_link(dil::signal_head(*c_, " << signal_index(c, k.name) << "), &sink_"
              << k.name << ", " << k.name << "_sink{ fn, ctx }, nullptr);\n}\n"
                 "\ndil::Connection g_listen_" << k.name << ";\n"
                 "\nvoid listen_" << k.name << "(dil::Component* c_, dil::CallbackSink fn, void* ctx)\n{\n"
                 "    g_listen_" << k.name << ".disconnect();\n"
                 "    g_listen_" << k.name << " = attach_" << k.name << "(c_, fn, ctx);\n}\n";
        }

        if (callbacks_n)
        {
            o << "\nconst dil::CallbackInfo kCallbacks[] = {\n";
            for (const CallbackDecl& k : c.callbacks)
                if (reflected_params(k.params))
                    o << "    { " << cxx_string(k.name) << ", " << k.params.size()
                      << ", &listen_" << k.name << ", &attach_" << k.name << " },\n";
            o << "};\n";
        }

        // The reactive graph: every slot, what it is called, how many layout
        // passes have to run before it can be evaluated, and which element it
        // writes.
        o << "\nconst dil::SlotInfo kSlots[] = {\n";
        for (const Slot& sl : info.slots)
        {
            const char* field = slot_field(sl);
            o << "    { " << cxx_string(sl.state_ov >= 0 ? states_label(info, sl) : slot_label(sl))
              << ", " << sl.level << ", "
              << (sl.elem ? std::to_string(sl.elem->index) : std::string("-1")) << ", "
              << (sl.derived ? "true" : "false") << ", "
              << (sl.geometry ? "true" : "false") << ", "
              << (field ? cxx_string(field) : std::string("nullptr")) << " },\n";
        }
        o << "};\n";

        // The element tree, parents before children, as dilc flattened it.
        o << "\nconst dil::ElementInfo kElements[] = {\n";
        for (const Element* e : info.elements)
            o << "    { " << cxx_string(e->id) << ", " << cxx_string(e->kind) << ", "
              << (e->parent ? std::to_string(e->parent->index) : std::string("-1"))
              << " },\n";
        o << "};\n";

        // The blocks, parents before what is written in them.
        if (!info.repeats.empty())
        {
            o << "\nconst dil::BlockInfo kBlocks[] = {\n";
            for (const Element* rep : info.repeats)
                o << "    { " << cxx_string(block_name(*rep)) << ", "
                  << (rep->owning_repeat ? rep->owning_repeat->repeat_index : -1) << ", "
                  << (rep->parent ? rep->parent->index : -1) << " },\n";
            o << "};\n";
        }

        o << "\nconst dil::TypeInfo kType = {\n"
             "    " << cxx_string(c.name) << ",\n"
             "    " << (props_n ? "kProps" : "nullptr") << ", "
          << props_n << ",\n"
             "    " << (callbacks_n ? "kCallbacks" : "nullptr") << ", "
          << callbacks_n << ",\n"
             "    kElements, " << info.elements.size() << ",\n"
             "    &" << c.name << "::dil_element_at_,\n"
             "    kSlots, " << info.slots.size() << ",\n"
             "    &" << c.name << "::dil_debug_of_,\n";
        if (info.repeats.empty())
            o << "    nullptr, 0, nullptr,\n";
        else
            o << "    kBlocks, " << info.repeats.size() << ", &" << c.name << "::dil_block_counts_,\n";
        o << "    &" << c.name << "::dil_instance_at_,\n"
             "    " << cxx_string(c.base) << "\n};\n";
        o << ""
             "\n} // namespace " << r << "\n} // namespace\n"
             "\nconst dil::TypeInfo* " << c.name << "::type_info() const\n{\n"
             "    return &" << r << "::kType;\n}\n";

        o << "\ndil::Item* " << c.name << "::dil_element_at_(dil::Component* c_, int i_)\n{\n"
             "    " << c.name << "& self = *static_cast<" << c.name << "*>(c_);\n"
             "    (void)self;\n"
          << (info.elements.empty() ? "    (void)i_;\n    return nullptr;\n}\n" : "    switch (i_)\n    {\n");
        for (const Element* e : info.elements)
        {
            // A copy of a repeated block owns its elements, and there are as
            // many of each as the count says, so there is no one item to hand
            // back. The inspector lists them and skips what it cannot reach.
            if (e->pseudo || e->is_handler || attached_by_hand(e->attached_as))
            {
                o << "    case " << e->index << ": return nullptr;   // " << e->kind
                  << ", which is not an item\n";
                continue;
            }
            if (e->owning_repeat)
                o << "    case " << e->index << ": return nullptr;   // inside `for "
                  << e->owning_repeat->repeat_var << "`\n";
            else
                o << "    case " << e->index << ": return &" << element_item(*e, "self.") << ";\n";
        }
        if (!info.elements.empty())
            o << "    default: return nullptr;\n    }\n}\n";

        // The component behind an element that is an instance of one.
        o << "\ndil::Component* " << c.name << "::dil_instance_at_(dil::Component* c_, int i_)\n{\n"
             "    " << c.name << "& self = *static_cast<" << c.name << "*>(c_);\n"
             "    (void)self;\n";
        std::ostringstream instances;
        for (const Element* e : info.elements)
            if (e->instance_of && !e->owning_repeat && !e->pseudo)
                instances << "    case " << e->index << ": return &self." << e->var << ";\n";
        if (instances.str().empty())
            o << "    (void)i_;\n    return nullptr;\n}\n";
        else
            o << "    switch (i_)\n    {\n" << instances.str() << "    default: return nullptr;\n    }\n}\n";

        o << "\nconst dil::DebugState* " << c.name
          << "::dil_debug_of_(const dil::Component* c_)\n{\n"
             "    return &static_cast<const " << c.name << "*>(c_)->dil_debug_;\n}\n";

        if (!info.repeats.empty())
        {
            o << "\nvoid " << c.name << "::dil_block_counts_(const dil::Component* c_, dil::BlockCount* out_)\n{\n"
                 "    const " << c.name << "& self = *static_cast<const " << c.name << "*>(c_);\n"
                 "    for (int b_ = 0; b_ < " << info.repeats.size() << "; ++b_)\n"
                 "        out_[b_] = dil::BlockCount{};\n"
                 "    auto add_ = [out_](int b_, int bytes_, size_t live_, const auto& pool_) {\n"
                 "        out_[b_].live      += (int)live_;\n"
                 "        out_[b_].spare     += (int)pool_.spare();\n"
                 "        out_[b_].made      += (int)pool_.made();\n"
                 "        out_[b_].dropped   += (int)pool_.dropped();\n"
                 "        out_[b_].allocated += (int)pool_.allocated();\n"
                 "        out_[b_].bytes      = bytes_;\n"
                 "        if (pool_.heap_per_copy() >= 0)\n"
                 "            out_[b_].heap = (int)pool_.heap_per_copy();\n"
                 "    };\n";
            block_counts(o, info, nullptr, "self.", 1);
            o << "}\n";
        }
        o << "#endif   // DIL_PREVIEW || DIL_TEST_HOOKS\n";
    }

    // Each block's copies, reached through every copy of the blocks around it.
    void block_counts(std::ostringstream& o, const Info& info, const Element* scope,
                      const std::string& at, int depth) const
    {
        const std::string in((size_t)depth * 4, ' ');
        for (const Element* rep : blocks_in(info, scope))
        {
            o << in << "add_(" << rep->repeat_index << ", (int)sizeof(" << info.comp->name << "::"
              << rep_cls(*rep) << "), " << at << rep_vec(*rep) << ".size(), " << at << rep_vec(*rep)
              << ".pool());\n";
            if (rep->in_view && view_reuses(*rep))
                o << in << "out_[" << rep->repeat_index << "].parked += (int)" << at << rep_vec(*rep)
                  << "parked_.size();\n";
            if (blocks_in(info, rep).empty())
                continue;
            const std::string v = "r" + std::to_string(depth) + "_";
            o << in << "for (const auto* " << v << " : " << at << rep_vec(*rep) << ")\n" << in << "{\n";
            block_counts(o, info, rep, v + "->", depth + 1);
            o << in << "}\n";
        }
    }

    //-------------------------------------------------------------------------

    // What an element starts as, where that is not its runtime class's own
    // default. Written before its assignments, which override it. An Item with
    // nothing inside is 0 x 0, where one that holds something fills its
    // width as every container does.
    static const char* anchor_line(char code)
    {
        switch (code)
        {
        case 'l': return "Left";
        case 'r': return "Right";
        case 'h': return "HCenter";
        case 't': return "Top";
        case 'b': return "Bottom";
        case 'v': return "VCenter";
        default:  return "Baseline";
        }
    }

    // Whether to work out `a`'s bindings after `b`'s: an element's before
    // those of what it holds, and of two side by side the one written last
    // first. The last one to name a target is the way back it keeps
    // (Element::implied_nav).
    static bool implied_nav_later(const Element& a, const Element& b)
    {
        auto path = [](const Element& e) {
            std::vector<const Element*> p;
            for (const Element* at = &e; at; at = at->parent)
                p.push_back(at);
            return std::vector<const Element*>(p.rbegin(), p.rend());
        };
        const std::vector<const Element*> pa = path(a), pb = path(b);
        size_t i = 0;
        while (i < pa.size() && i < pb.size() && pa[i] == pb[i])
            ++i;
        if (i == pa.size() || i == pb.size())
            return pa.size() > pb.size();   // the one inside the other is later
        if (i == 0)
            return false;
        // Side by side under pa[i - 1]: the earlier in the file is later.
        for (const ElementPtr& ch : pa[i - 1]->children)
        {
            if (ch.get() == pa[i])
                return true;
            if (ch.get() == pb[i])
                return false;
        }
        return false;
    }

    // Whether KeyNavigation hears a key before Keys does, where both come
    // after the item (Keys.priority: Keys.AfterItem; otherwise Keys is before
    // the item and KeyNavigation after it). An item chains an item's key filters
    // newest first and makes an element's attached objects last-written
    // first, so the one the element writes FIRST hears a key first
    // 6.12 does it (review 2026-11-11d; this had it the other way round).
    static bool keynav_before_keys(const Element& e)
    {
        const int far = 1 << 30;
        Loc       keys{ far, far }, nav{ far, far };
        auto earlier = [](const Loc& a, const Loc& b) {
            return a.line < b.line || (a.line == b.line && a.col < b.col);
        };
        for (const Assignment& a : e.props)
        {
            if (!a.value)
                continue;
            if (a.name.compare(0, 5, "Keys.") == 0 && earlier(a.loc, keys))
                keys = a.loc;
            if (a.name.compare(0, 14, "KeyNavigation.") == 0 && earlier(a.loc, nav))
                nav = a.loc;
        }
        for (const Handler& h : e.handlers)
            if (h.kind == HandlerKind::Keys && earlier(h.loc, keys))
                keys = h.loc;
        return keys.line != far && nav.line != far && earlier(nav, keys);
    }

    //-------------------------------------------------------------------------
    // Static subtrees
    //-------------------------------------------------------------------------
    //
    // An element is static when nothing can change what it draws once it is
    // built, except where layout puts it: every property it has is a literal,
    // or a length that follows only the display scale, and nothing -- a
    // handler, a state, an animation, a Binding, an alias, native code naming
    // it -- writes it afterwards. The kinds are the ones whose painting is a
    // function of their fields alone; a picture decodes on its own time, an
    // editor has a caret, a view scrolls and an instance is another
    // component's business. The top of every subtree that is static all the
    // way down, and big enough to be worth it, gets a dil::PaintCache.

    static bool paint_static_kind(const Element& e)
    {
        static const char* const kKinds[] = {
            "Item", "Rectangle", "Text", "Row", "Column", "Flow", "Grid",
            "ColumnLayout", "RowLayout", "VerticalLayout", "HorizontalLayout", "GridLayout",
        };
        for (const char* k : kKinds)
            if (e.kind == k)
                return e.attached_as.empty();
        if (e.kind == "Gradient")
            return e.attached_as == "gradient";
        if (e.kind == "GradientStop")
            return true;
        return false;
    }

    // What only says where an element goes and how big it is -- or whether it
    // is drawn, how transparent, turned or scaled -- all of which the runtime
    // keys a recording on, so a binding to one of them moves the subtree
    // without making it any less static.
    static bool placement_prop(const std::string& n)
    {
        static const char* const kPlace[] = {
            "x", "y", "z", "width", "height", "implicitWidth", "implicitHeight",
            "visible", "opacity", "rotation", "scale",
        };
        for (const char* p : kPlace)
            if (n == p)
                return true;
        return n.compare(0, 8, "anchors.") == 0 || n.compare(0, 7, "Layout.") == 0 ||
               n.compare(0, 15, "LayoutMirroring") == 0;
    }

    // Whether `id` appears in `text` as a whole identifier.
    static bool names_id(const std::string& text, const std::string& id)
    {
        auto ident = [](char ch) {
            return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                   (ch >= '0' && ch <= '9') || ch == '_';
        };
        for (size_t at = text.find(id); at != std::string::npos; at = text.find(id, at + 1))
        {
            const bool before = at > 0 && ident(text[at - 1]);
            const bool after  = at + id.size() < text.size() && ident(text[at + id.size()]);
            if (!before && !after)
                return true;
        }
        return false;
    }

    static void mark_paint_caches(const Info& info)
    {
        if (!info.comp || !info.comp->root)
            return;

        std::set<const Element*> moved;   // written, animated or reached after construction
        std::set<const Element*> moving;  // placed by a binding that changes

        for (const Slot& s : info.slots)
        {
            if (!s.elem)
                continue;
            bool scale_only = s.assign && !s.source && !s.breakable &&
                              s.geo_reads.empty() && s.geo_deps.empty() && !s.is_scroll &&
                              !s.is_enabled && !s.is_poll && !s.is_bind && !s.is_count &&
                              !s.is_index && !s.is_motion && !s.is_row && !s.is_block_prop &&
                              !s.is_model_rev && !s.is_created && s.sf_what == 0 &&
                              s.state_ov < 0 && s.anchor_ov < 0 && s.parent_ov < 0 &&
                              !s.is_language && !s.is_platform && !s.is_global && !s.is_keyed;
            for (int d : s.deps)
                if (d < 0 || (size_t)d >= info.slots.size() || !info.slots[(size_t)d].is_scale)
                    scale_only = false;
            const bool placing = s.assign && placement_prop(s.assign->name) && !s.is_scroll &&
                                 !s.is_enabled && !s.is_poll && !s.is_bind && !s.is_motion &&
                                 s.state_ov < 0 && s.anchor_ov < 0 && s.parent_ov < 0;
            if (placing)
            {
                if (!scale_only)
                    moving.insert(s.elem);
                continue;
            }
            if (!scale_only)
                moved.insert(s.elem);
        }
        for (const StateOverride& o : info.overrides)   moved.insert(o.elem);
        for (const AnchorOverride& o : info.anchor_ovs) moved.insert(o.elem);
        for (const ParentOverride& o : info.parent_ovs)
        {
            moved.insert(o.elem);
            for (const auto& p : o.parents)
                moved.insert(p.second);
        }
        for (const TransInfo& t : info.trans) moved.insert(t.elem);
        for (const AnimInfo& a : info.anims)  moved.insert(a.elem);
        for (const PropDecl& p : info.comp->props)
            if (p.alias_elem)
                moved.insert(p.alias_elem);

        std::vector<const std::string*> natives;
        for (const FuncDecl& fn : info.comp->funcs)
            each_native(fn, [&](const std::string& n) { natives.push_back(&n); });
        for (const Element* e : info.elements)
        {
            for (const Handler& h : e->handlers)
                each_native(h, [&](const std::string& n) { natives.push_back(&n); });
            for (const Element::AnimRef& r : e->anim_props)
                moved.insert(r.elem);
            for (const Element* t : e->anim_items)    moved.insert(t);
            for (const Element* t : e->trans_targets) moved.insert(t);
            moved.insert(e->via);
            moved.insert(e->bind_elem);
        }
        for (const Element* e : info.elements)
            if (!e->id.empty())
                for (const std::string* n : natives)
                {
                    bool named = names_id(*n, e->id);
                    for (const std::string& a : e->id_aliases)
                        named = named || names_id(*n, a);
                    if (named)
                    {
                        moved.insert(e);
                        break;
                    }
                }

        auto self_static = [&](const Element& e) {
            return !moved.count(&e) && !e.pseudo && !e.instance_of && !e.repeat &&
                   paint_static_kind(e) && !e.has_layer && !e.has_shader && !e.is_handler &&
                   !e.has_drag && !e.has_transform && !e.has_keys && !e.has_keynav &&
                   !e.overlay && e.on_prop.empty() && e.handlers.empty() && e.animates.empty() &&
                   !e.has_states && e.states.empty() && e.anchor_alts.empty() &&
                   e.alt_parents.empty() && e.alt_children.empty() && e.state_slots.empty() &&
                   e.inst_state_slots.empty() && e.runtime_override.empty() &&
                   !e.create_target && e.object_index < 0 && !e.in_view && !e.detached &&
                   e.machine < 0 && e.view_role == 0 && e.motion_slot < 0 &&
                   e.image_path.empty();
        };

        // Static all the way down, and how much is under it.
        std::map<const Element*, bool> whole;
        std::map<const Element*, int>  items;
        std::map<const Element*, bool> text;
        std::function<bool(const Element&)> walk = [&](const Element& e) {
            bool ok  = self_static(e);
            int  n   = (e.kind == "Gradient" || e.kind == "GradientStop") ? 0 : 1;
            bool txt = e.kind == "Text";
            for (const ElementPtr& ch : e.children)
            {
                // A child that moves on its own is recorded on its own.
                ok = walk(*ch) && !moving.count(ch.get()) && ok;
                n += items[ch.get()];
                txt = txt || text[ch.get()];
            }
            whole[&e] = ok;
            items[&e] = n;
            text[&e]  = txt;
            return ok;
        };
        walk(*info.comp->root);

        // The topmost static element on each path, when there is text under it
        // or enough to paint that copying beats tessellating.
        for (Element* e : info.elements)
            if (whole[e] && (!e->parent || !whole[e->parent]) && (text[e] || items[e] >= 3))
                e->paint_cache = true;
    }

    // Points an anchored element at its dil::Anchors and fills in the lines
    // dilc resolved. Inside a copy of a repeated block, an element outside the
    // copy -- its parent -- is reached through the component that owns it.
    static void anchor_wiring(std::ostringstream& o, const Element& e, const Element* rep)
    {
        // Layout.*, which the layouts read through Item::layout. Before the
        // element's assignments, which write into it.
        if (e.has_layout)
            o << "    " << element_item(e, "") << ".layout = &" << e.var << "layout_;\n";
        if (e.has_layer)
            o << "    " << element_item(e, "") << ".layer = &" << e.var << "layer_;\n";
        if (e.has_drag)
            o << "    " << element_item(e, "") << ".drag = &" << e.var << "drag_;\n";
        if (e.has_accessible)
            o << "    " << element_item(e, "") << ".accessible = &" << e.var << "accessible_;\n";
        if (e.has_tip)
            o << "    " << element_item(e, "") << ".tip = &" << e.var << "tip_;\n";
        // EditableToolBar.*: found by the item in a side table, not a field.
        if (e.has_piece)
            o << "    " << e.var << "piece_.attach(" << element_item(e, "") << ");\n";
        if (e.paint_cache)
            o << "    " << element_item(e, "") << ".paint_cache = &" << e.var << "paint_;\n";

        // A validator goes on the TextInput it is written in -- or, written
        // on a TextField, to the editor inside it (dil::validator_to).
        if (e.attached_as == "validator" && e.parent)
        {
            if (e.parent->instance_of)
                o << "    dil::validator_to(" << element_item(*e.parent, "") << ", &" << e.var << ");\n";
            else
                o << "    " << e.parent->var << ".validator = &" << e.var << ";\n";
        }

        // Markup written as a literal, parsed by dilc: the plain string and
        // the runs over it, so nothing at run time has to read a tag.
        if (e.rich_literal)
        {
            o << "    {\n        static const dil::RichSpan kRuns[] = {\n";
            for (const dil::rich::Run& r : e.rich_runs)
                o << "            { " << r.from << "u, " << r.to << "u, "
                  << (int)r.bold << ", " << (int)r.italic << ", " << cxx_float(r.px) << ", "
                  << "0x" << std::hex << r.color << std::dec << "u, "
                  << (r.has_color ? "true" : "false") << ", " << cxx_float(r.scale) << ", "
                  << (int)r.link << ", " << (int)r.underline << ", " << (int)r.strike << " },\n";
            if (e.rich_runs.empty())
                o << "            { 0u, 0u, -1, -1, 0.0f, 0u, false, 0.0f, -1, -1, -1 },\n";
            o << "        };\n        " << element_item(e, "") << ".set_rich("
              << cxx_string(e.rich_plain) << ", kRuns, "
              << (int)e.rich_runs.size() << ");\n";
            // The addresses its links go to, for linkAt().
            for (const std::string& l : e.rich_links)
                o << "        " << element_item(e, "") << ".add_link(" << cxx_string(l) << ");\n";
            o << "    }\n";
        }

        // A gradient goes on the element it fills, and its stops on it, in the
        // order they were written.
        if (e.attached_as == "gradient" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".gradient = &" << e.var << ";\n";
        if (e.kind == "GradientStop" && e.parent)
            o << "    " << e.parent->var << ".stops.push_back(&" << e.var << ");\n";

        // A path goes on the Shape that paints it, and each of its elements on
        // the path, both in the order they were written. A step's kind is the
        // only thing that tells one from another at run time.
        // A ShaderEffect's mesh.
        if (e.attached_as == "mesh" && e.parent)
            o << "    " << e.parent->var << ".mesh = &" << e.var << ";\n";

        // A ShaderEffect belongs to the element it is written in, and turns
        // that element's layer on by being there.
        if (e.attached_as == "shaderEffect" && e.parent)
            o << "    " << e.parent->var << "layer_.shader = &" << e.var << ";\n"
              << "    " << e.var << ".apply = &dil::shader_effect_apply;\n";

        // A MultiEffect: its numbers on the layer of the item it
        // is written on -- or, standalone, on its own, which is always on --
        // drawn by dil_effects.cpp, with the variants what it writes needs.
        const bool layer_multi = e.attached_as == "layer.effect" && e.kind == "LayerMultiEffect" && e.parent;
        const bool item_multi  = !e.instance_of && e.kind == "MultiEffect";
        if (layer_multi || item_multi)
        {
            const std::string l = (layer_multi ? e.parent->var : e.var) + "layer_";
            o << "    " << l << ".multi = &" << e.var << ";\n"
              << "    " << l << ".fx_ops = dil::layer_fx_ops();\n";
            // A Rectangle's MultiEffect that only casts a shadow: drawn per
            // pixel, without the layer, whenever it can be (dil_rect_shadow.cpp).
            if (layer_multi)
            {
                const Element& p    = *e.parent;
                bool           cast = false;
                for (const Assignment& a : e.props)
                    cast = cast || a.name == "shadowEnabled";
                if (cast && (p.instance_of ? p.instance_of->base : p.kind) == "Rectangle")
                    o << "    " << l << ".box_shadow = dil::layer_box_shadow_ops();\n";
            }
            if (item_multi)
                o << "    " << l << ".enabled = true;\n";
            bool colour = false, mask = false;
            for (const Assignment& a : e.props)
            {
                colour = colour || a.name == "brightness" || a.name == "contrast" || a.name == "saturation" ||
                         a.name == "colorization";
                mask = mask || a.name == "maskEnabled" || a.name == "maskSource";
            }
            if (colour)
                o << "    dil::use_color_matrix();\n";
            if (mask)
                o << "    dil::use_opacity_mask();\n";
        }

        // A ShapePath's fillGradient: on the path, with the
        // function that draws it, which is what links the gradient shader.
        if (e.attached_as == "fillGradient" && e.parent)
            o << "    " << e.var << ".kind = dil::GradientKind::"
              << (e.kind == "ShapeRadialGradient" ? "Radial" : e.kind == "ShapeConicalGradient" ? "Conical" : "Linear")
              << ";\n"
              << "    " << e.parent->var << ".fill_gradient = &" << e.var << ";\n"
              << "    " << e.parent->var << ".gradient_fill = &dil::shape_gradient_fill;\n";

        // The Shape is what a change inside the path repaints: a ShapePath
        // is no child, so repaint() climbs to the Shape through layout_owner
        // (else the Shape's kept recording replays the old outline).
        if (e.attached_as == "shapePath" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".paths.push_back(&" << e.var
              << ");\n"
              << "    " << e.var << ".layout_owner = &" << element_item(*e.parent, "") << ";\n";
        if (e.attached_as == "pathStep" && e.parent)
        {
            o << "    " << e.var << ".kind = " << path_step_kind(e.kind) << ";\n";
            const std::string ext = path_step_ext(e.kind);
            if (!ext.empty())
                o << "    " << e.var << ".ext = " << ext << ";\n";
            if (e.parent->kind == "Path")
                o << "    " << e.parent->var << ".add_step(&" << e.var << ");\n";
            else
                o << "    " << e.parent->var << ".steps.push_back(&" << e.var << ");\n";
        }

        // A PathView's path, and the attributes and percents written
        // between its elements, in the order written.
        if (e.attached_as == "path" && e.parent)
            o << "    " << element_item(*e.parent, "") << ".path = &" << e.var << ";\n"
              << "    " << e.var << ".attribute_count = " << e.parent->path_attrs.size() << ";\n";
        if (e.attached_as == "pathMark" && e.parent)
        {
            if (e.kind == "PathAttribute")
            {
                const std::vector<std::string>* names =
                    e.parent->parent ? &e.parent->parent->path_attrs : nullptr;
                o << "    " << e.var << ".attribute = " << e.path_attr << ";";
                if (names && e.path_attr >= 0 && (size_t)e.path_attr < names->size())
                    o << "   // " << (*names)[(size_t)e.path_attr];
                o << "\n";
            }
            o << "    " << e.parent->var << ".add_mark(&" << e.var << ");\n";
        }

        // A transform step goes on the list beside the element it turns, in the
        // order it was written -- which is the order the matrices multiply in.
        if (e.attached_as == "transform" && e.parent)
        {
            o << "    " << e.var << ".kind = dil::TransformStep::Kind::"
              << (e.kind == "Rotation" ? "Rotation" : e.kind == "Scale" ? "Scale"
                  : e.kind == "Matrix4x4" ? "Matrix4x4" : "Translate")
              << ";\n"
              << "    " << e.parent->var << "transform_.steps.push_back(&" << e.var << ");\n";
            // Turned out of the plane: links the perspective.
            bool turns = e.kind == "Matrix4x4";
            for (const Assignment& a : e.props)
                turns = turns || a.name == "axis" || a.name == "axis.x" || a.name == "axis.y";
            if (turns)
                o << "    dil::use_perspective();\n";
        }
        if (e.has_transform)
            o << "    " << element_item(e, "") << ".transform = &" << e.var << "transform_;\n";

        // FocusScope is an Item that is its own focus scope; Keys and
        // KeyNavigation go beside the item, and KeyNavigation's targets are
        // the elements sema resolved.
        // clipRadius links the rounded-rectangle mask's shader.
        if (!e.instance_of)
            for (const Assignment& a : e.props)
                if (a.name == "clipRadius" || a.name == "topLeftClipRadius" ||
                    a.name == "topRightClipRadius" || a.name == "bottomRightClipRadius" ||
                    a.name == "bottomLeftClipRadius")
                {
                    o << "    dil::use_round_clip();\n";
                    break;
                }

        // An Image that writes `mipmap` gets the function that makes them:
        // only then is mipmapping linked.
        if (!e.instance_of && e.kind == "Image")
            for (const Assignment& a : e.props)
                if (a.name == "mipmap")
                {
                    o << "    " << element_item(e, "") << ".mipmapper = &dil::image_mipmap;\n";
                    break;
                }

        // the gradient items: one class, three kinds.
        if (!e.instance_of && (e.kind == "RadialGradient" || e.kind == "ConicalGradient"))
            o << "    " << element_item(e, "") << ".kind = dil::GradientKind::"
              << (e.kind == "RadialGradient" ? "Radial" : "Conical") << ";\n";

        if (e.spelled == "FocusScope")
            o << "    " << element_item(e, "") << ".focus_scope = true;\n";
        if (e.has_keys)
        {
            o << "    " << element_item(e, "") << ".keys = &" << e.var << "keys_;\n";
            for (const Assignment& a : e.props)
                if (a.spec && a.spec->sink == Sink::Sequence &&
                    std::string(a.spec->field) == "keys_forward_to")
                    for (const Element* t : a.ref_targets)
                    {
                        const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(t) : std::string();
                        o << "    " << e.var << "keys_.forward_to.push_back(&" << element_item(*t, owner)
                          << ");\n";
                    }
        }
        if (e.has_keynav)
        {
            o << "    " << element_item(e, "") << ".keynav = &" << e.var << "keynav_;\n";
            if (keynav_before_keys(e))
                o << "    " << e.var << "keynav_.before_keys = true;\n";
            for (const Assignment& a : e.props)
                if (a.spec && a.spec->sink == Sink::ItemRef && a.ref_target)
                {
                    const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(a.ref_target)
                                                  : std::string();
                    o << "    " << e.var << "keynav_." << a.spec->field << " = &"
                      << element_item(*a.ref_target, owner) << ";\n";
                }
            // The ways back nothing here overrides (Element::implied_nav).
            std::set<std::string> given;
            for (const Assignment& a : e.props)
                if (a.spec && a.spec->sink == Sink::ItemRef && a.value)
                    given.insert(a.spec->field);
            for (const auto& back : e.implied_nav)
                if (given.insert(back.first).second)
                {
                    // Several elements naming this one the same way: keep
                    // the one whose binding it works out last (seen in 6.12).
                    const Element* from = back.second;
                    for (const auto& other : e.implied_nav)
                        if (other.first == back.first && implied_nav_later(*other.second, *from))
                            from = other.second;
                    const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(from) : std::string();
                    o << "    " << e.var << "keynav_." << back.first << " = &"
                      << element_item(*from, owner) << ";\n";
                }
        }
        // A MouseArea's drag.target.
        for (const Assignment& a : e.props)
            if (a.spec && a.spec->sink == Sink::DragTarget && a.ref_target)
            {
                const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(a.ref_target)
                                              : std::string();
                o << "    " << e.var << ".drag_target = &" << element_item(*a.ref_target, owner) << ";\n";
            }
        // A DragHandler's or a PinchHandler's target: the item
        // it is in unless it said otherwise.
        if (e.move_target && !e.instance_of && (e.kind == "DragHandler" || e.kind == "PinchHandler"))
        {
            const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(e.move_target) : std::string();
            o << "    " << e.var << ".target = &" << element_item(*e.move_target, owner) << ";\n";
        }
        if (!e.has_anchors)
            return;
        const std::string a = e.var + "anchors_";
        // An instance whose root anchors itself: this
        // use site's anchors start from the component's, and win edge by edge.
        if (e.instance_of)
            o << "    if (" << element_item(e, "") << ".anchors)\n        " << a << " = *"
              << element_item(e, "") << ".anchors;\n";
        o << "    " << element_item(e, "") << ".anchors = &" << a << ";\n";

        static const char* const kEdges[] = { "left", "right", "hcenter", "top", "bottom",
                                              "vcenter", "baseline" };
        for (int i = 0; i < 7; ++i)
        {
            const Element::AnchorEdge& ae = e.anchor[i];
            if (!ae.target)
                continue;
            const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(ae.target)
                                          : std::string();
            const std::string to = ae.target->root_parent_marker ? std::string("*dil::anchor_parent()")
                                 : ae.target == e.parent && is_content_child(e)
                                       ? parent_item(e, owner)
                                       : element_item(*ae.target, owner);
            o << "    " << a << "." << kEdges[i] << " = { &" << to
              << ", dil::AnchorLine::" << anchor_line(ae.line) << " };\n";
        }

        // An edge whose line is chosen while running: the lines
        // it may follow, and its AnchorPick pointed at them and at the edge. The
        // binding or the handler that chooses writes the pick.
        for (int i = 0; i < 7; ++i)
        {
            if (!e.anchor_dyn[i])
                continue;
            const std::vector<Element::AnchorEdge>& ch = e.anchor_choices[i];
            const std::string arr = e.var + "anchor_choices" + std::to_string(i) + "_";
            for (size_t k = 0; k < ch.size(); ++k)
            {
                const Element::AnchorEdge& ae = ch[k];
                const std::string owner = rep ? Ek{ "", false, "o_->", rep }.of(ae.target)
                                              : std::string();
                const std::string to = ae.target->root_parent_marker ? std::string("*dil::anchor_parent()")
                                     : ae.target == e.parent && is_content_child(e)
                                           ? parent_item(e, owner)
                                           : element_item(*ae.target, owner);
                o << "    " << arr << "[" << k << "] = { &" << to << ", dil::AnchorLine::"
                  << anchor_line(ae.line) << " };\n";
            }
            o << "    " << a << ".pick[" << i << "].edge = &" << a << "." << kEdges[i] << ";\n"
              << "    " << a << ".pick[" << i << "].choices = " << (ch.empty() ? std::string("nullptr") : arr)
              << ";\n"
              << "    " << a << ".pick[" << i << "].count = " << ch.size() << ";\n";
        }
    }

    // The members holding the lines an edge chosen while running may follow.
    static std::string anchor_choice_members(const Element& e, const char* in)
    {
        std::string r;
        for (int i = 0; i < 7; ++i)
            if (e.anchor_dyn[i] && !e.anchor_choices[i].empty())
                r += std::string(in) + "dil::AnchorRef " + e.var + "anchor_choices" + std::to_string(i) + "_[" +
                     std::to_string(e.anchor_choices[i].size()) + "];\n";
        return r;
    }

    // Text written in the app's own file follows the app font
    // (font::set_app_font) when it names no family or size of its own, as a
    // A Text follows the application font; a control's keeps the style's.
    void app_font_default(std::ostringstream& o, const Element& e) const
    {
        // A Host hands what its tree names to this component, which drives it.
        if (!e.instance_of && e.kind == "Host")
        {
            o << "    " << element_item(e, "") << ".owner = this;\n";
            // A `source` that may be an https address links dil::dyn::fetch()
            // and dil::net; a literal asset path, or none, links neither.
            for (const Assignment& a : e.props)
                if (a.name == "source" && a.value &&
                    !(a.value->kind == ExprKind::StringLit && a.value->text.rfind("http", 0) != 0))
                {
                    o << "    " << element_item(e, "") << ".allow_network();\n";
                    break;
                }
        }
        if (!opt_.app_file || e.pseudo)
            return;
        if (e.kind != "Text" && e.kind != "TextInput" && e.kind != "TextEdit" &&
            e.kind != "FontMetrics" && e.kind != "TextMetrics")
            return;
        o << "    " << element_item(e, "") << ".app_font = true;\n";
    }

    static void element_defaults(std::ostringstream& o, const Element& e)
    {
        if (e.instance_of || e.pseudo || !e.children.empty())
            return;
        if (e.kind != "Item" && e.kind != "MouseArea" && e.kind != "MultiPointTouchArea" &&
            e.kind != "DropArea")
            return;
        o << "    " << e.var << ".w_mode = dil::SizeMode::Content;\n"
             "    " << e.var << ".h_mode = dil::SizeMode::Content;\n";
    }

    // A ShaderEffect's fragment also carries its Direct3D 11 bytecode on a
    // Windows build (--hlsl-fxc), registered under the GLSL it stands for; the
    // backend finds it by that text. Nothing at all is written otherwise.
    void ctor_assignment(std::ostringstream& o, const Info& info, const Element& e,
                         const Assignment& a) const
    {
        ctor_assignment_base(o, info, e, a);
        if (!a.spirv_words.empty() && e.kind.compare(0, 12, "ShaderEffect") == 0)
        {
            o << "#ifdef DIL_HAVE_VULKAN\n    {\n        static const unsigned kSpirv[] = {";
            for (size_t i = 0; i < a.spirv_words.size(); ++i)
                o << (i ? "," : "") << a.spirv_words[i] << "u";
            o << "};\n        dil::register_effect_spirv(" << e.var << "." << a.spec->field
              << ".c_str(), kSpirv, (unsigned)sizeof kSpirv);\n    }\n#endif\n";
        }
        if (!a.msl_source.empty() && e.kind.compare(0, 12, "ShaderEffect") == 0)
        {
            o << "#ifdef DIL_HAVE_METAL\n    {\n        static const char kMsl[] = " << cxx_string_literal(a.msl_source)
              << ";\n        dil::register_effect_msl(" << e.var << "." << a.spec->field << ".c_str(), kMsl);\n    }\n#endif\n";
        }
        if (!a.hlsl_bytecode.empty() && e.kind.compare(0, 12, "ShaderEffect") == 0)
        {
            o << "#ifdef DIL_HAVE_D3D11\n    {\n        static const unsigned char kHlsl[] = {";
            for (size_t i = 0; i < a.hlsl_bytecode.size(); ++i)
                o << (i ? "," : "") << (int)(unsigned char)a.hlsl_bytecode[i];
            o << "};\n        dil::register_effect_bytecode(" << e.var << "." << a.spec->field
              << ".c_str(), kHlsl, (unsigned)sizeof kHlsl);\n    }\n#endif\n";
        }
    }

    void ctor_assignment_base(std::ostringstream& o, const Info& info, const Element& e,
                              const Assignment& a) const
    {
        // No value: sema added it for a property only a handler writes, so the
        // runtime's default stands until one does. An instance's property is set
        // through its setter, in flush(), so there is nothing to do here either.
        if (!a.spec || !a.value)
            return;

        // Set for each item a positioner's transition is played for.
        if (a.per_item)
            return;

        // The component this is an instance of stops binding it for itself.
        if (a.spec->sink == Sink::Size || a.spec->sink == Sink::Field)
            o << given_note(e, a.spec->name);

        // Wired by anchor_wiring(), from what sema resolved.
        if (a.spec->sink == Sink::Anchor || a.spec->sink == Sink::ItemRef || a.spec->sink == Sink::DragTarget)
            return;

        // An animation's target and property became its generated functions;
        // a PropertyAction's value is evaluated inside its own.
        if (a.spec->sink == Sink::AnimTarget || a.spec->sink == Sink::AnimProperty ||
            a.spec->sink == Sink::ActionValue || a.spec->sink == Sink::StateNames ||
            a.spec->sink == Sink::ScriptName)
            return;

        if (a.spec->sink == Sink::EasingEnum)
        {
            o << "    " << e.var << ".easing.type = dil::Easing::" << a.literal << ";\n";
            return;
        }
        if (a.spec->sink == Sink::ReversingEnum)
        {
            o << "    " << e.var << ".reversing = dil::SmoothedAnimation::Reversing::" << a.literal
              << ";\n";
            return;
        }
        if (a.spec->sink == Sink::RotDirEnum)
        {
            o << "    " << e.var << ".direction = dil::RotationAnimation::Direction::" << a.literal
              << ";\n";
            return;
        }
        if (a.spec->sink == Sink::BezierCurve)
        {
            std::string list;
            int         n = 0;
            for (size_t at = 0; at <= a.literal.size();)
            {
                size_t comma = a.literal.find(',', at);
                if (comma == std::string::npos)
                    comma = a.literal.size();
                list += (n ? ", " : "") + cxx_float(atof(a.literal.substr(at, comma - at).c_str()));
                ++n;
                at = comma + 1;
            }
            o << "    {\n        static const float kCurve[] = { " << list << " };\n"
                 "        " << e.var << ".easing.points = kCurve;\n"
                 "        " << e.var << ".easing.count  = " << n << ";\n    }\n";
            return;
        }

        if (a.spec->sink == Sink::Size)
        {
            // The mode is always constant. So is the fraction, usually; when it
            // is not, flush() writes it along with the offset.
            const std::string f = element_item(e, "") + "." + a.spec->field;
            o << "    " << f << "_mode = " << size_enum(a.size_mode) << ";\n";
            if (a.size_mode == SizeMode::Affine && a.size_frac_const && a.size_frac != 0.0f)
                o << "    " << f << "_frac = " << cxx_float(a.size_frac) << ";\n";
            return;
        }

        if (a.spec->sink == Sink::AxisEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.value->text == "horizontal" ? "dil::Axis::Horizontal" : "dil::Axis::Vertical")
              << ";\n";
            return;
        }

        // Recomputed in flush(), unless the slot is only there for handlers.
        if (a.slot >= 0 && !info.slots[(size_t)a.slot].source)
            return;

        // A Request's declared field, written out: set once on the request
        // object beside the element, which holds it until send() goes. One
        // whose value is a binding is written by flush() instead, which the
        // check above has already returned for -- and has to be, because
        // inside a repeated block the constructor cannot read the copy's row.
        if (a.req_field && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.req_field->setter << "("
              << ex(*a.value, Ek{}) << ");\n";
            return;
        }

        // A Query's, the same way: the typed setter on the query object.
        if (a.qry_prop && a.value)
        {
            o << "    " << e.var << "q_.set_" << a.qry_prop->name << "("
              << qry_set_value(e, *a.qry_prop, ex(*a.value, Ek{})) << ");\n";
            return;
        }

        // An enum whose name is worked out rather than written out. The
        // mapping decides what it stands for, here as in flush().
        if (a.enum_expr)
            if (const EnumFamily* fam = enum_family(a.spec->sink))
            {
                o << "    " << element_item(e, "") << "." << a.spec->field << " = " << fam->fn
                  << "(" << ex(*a.value, Ek{}) << ");\n";
                return;
            }

        // `decode:` told dilc how to carry the picture; there is nothing to
        // write at run time.
        if (a.spec->sink == Sink::ImageDecode || a.spec->sink == Sink::Accepted)
            return;

        if (a.spec->sink == Sink::ImageSrc)
        {
            // A literal source became bytes in this file. Anything else that is
            // still constant -- a source folded from constants -- is handed over
            // as a path and read through the platform's assets.
            if (e.image_svg)
            {
                o << "    " << e.var << ".set_vector(&kVec_" << svg_ident_of(e) << ", "
                  << cxx_string(e.image_path) << ");\n";
                return;
            }
            if (!e.image_data.empty())
            {
                const std::string blob = image_blob_name(e);
                o << "    " << e.var << (e.image_rgba ? ".embed_rgba(" : ".embed_png(")
                  << cxx_string(e.image_path) << ", " << blob << ", ";
                if (e.image_rgba)
                    o << e.image_w << ", " << e.image_h << ");\n";
                else
                    o << "sizeof(" << blob << "));\n";
                return;
            }
            o << "    " << e.var << ".set_source(" << ex(*a.value, Ek{}) << ");\n";
            return;
        }

        // Layout.alignment is two words: the one across the layout, which goes
        // where `alignment` goes, and a GridLayout's vertical one.
        if (a.spec->sink == Sink::AlignEnum && a.name == "Layout.alignment")
        {
            // A third word, "across||along", is the flag along a Vertical/
            // HorizontalLayout's line (S3-11): where the child sits in its cell.
            const size_t      bar    = a.literal.find('|');
            const std::string across = a.literal.substr(0, bar);
            std::string       down   = bar == std::string::npos ? std::string() : a.literal.substr(bar + 1);
            std::string       along;
            if (!down.empty() && down[0] == '|')
            {
                along = down.substr(1);
                down.clear();
            }
            if (!across.empty())
                o << "    " << element_item(e, "") << ".align = " << align_enum(across) << ";\n";
            if (!down.empty())
                o << "    " << element_item(e, "") << ".layout->v_align = " << align_enum(down) << ";\n";
            if (!along.empty())
                o << "    " << element_item(e, "") << ".layout->along = " << align_enum(along) << ";\n";
            return;
        }

        if (a.spec->sink == Sink::AlignEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << align_enum(a.literal.empty() ? a.value->text : a.literal) << ";\n";
            return;
        }

        if (a.spec->sink == Sink::OriginEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << origin_enum(a.literal.empty() ? a.value->text : a.literal) << ";\n";
            return;
        }

        // A Gradient's orientation is an angle, which is what the runtime holds.
        if (a.spec->sink == Sink::GradEnum)
        {
            o << "    " << e.var << "." << a.spec->field << " = " << a.literal
              << ".0f;\n";
            return;
        }

        if (a.spec->sink == Sink::FormatEnum)
            return;   // sema already decided what this element is

        if (a.spec->sink == Sink::FillEnum || a.spec->sink == Sink::TileEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::FillEnum ? fill_enum(v) : tile_enum(v))
              << ";\n";
            return;
        }

        if (a.spec->sink == Sink::FxEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::EffectKind::" << v << ";\n";
            // A kind the backend does not run: drawn as nested
            // layers by dil_effects.cpp, through the variant it registers.
            if (v != "None" && v != "Blur" && v != "Shadow")
                o << "    " << element_item(e, "") << ".layer->fx_ops = dil::layer_fx_ops();\n"
                  << "    dil::use_"
                  << (v == "OpacityMask" ? "opacity_mask" : v == "InnerShadow" ? "inner_shadow" : "color_matrix")
                  << "();\n";
            // A Rectangle's shadow is drawn per pixel, without the layer,
            // whenever nothing else needs it (dil_rect_shadow.cpp).
            if (v == "Shadow" && (e.instance_of ? e.instance_of->base : e.kind) == "Rectangle")
                o << "    " << element_item(e, "") << ".layer->box_shadow = dil::layer_box_shadow_ops();\n";
            return;
        }
        // An item's id for a mask or a MultiEffect's source. A
        // mask is drawn into a layer of its own, which is what is read.
        if (a.spec->sink == Sink::MaskSource)
        {
            if (!a.ref_target)
                return;
            const Element& t = *a.ref_target;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = &" << element_item(t, "") << ";\n";
            if (std::string(a.spec->field) != "source")
                o << "    " << element_item(t, "") << ".layer->texture_source = true;\n";
            return;
        }

        // A colour, as the 32 bits an EffectParams holds rather than a
        // dil::Color: the draw list knows nothing about DIL's colour type.
        if (a.spec->sink == Sink::FxColor)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = ("
              << ex(*a.value, Ek{}) << ").u32();\n";
            return;
        }

        // A ShapePath's three: not items, so they are written on the object
        // itself rather than through element_item().
        // strokeStyle: a dashed stroke is the only thing that links the dasher.
        if (a.spec->sink == Sink::DashEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            if (v == "Dash")
                o << "    " << e.var << ".dashed = true;\n"
                  << "    " << e.var << ".dasher = &dil::shape_path_dash;\n";
            else
                o << "    " << e.var << ".dashed = false;\n";
            return;
        }
        // layer.blendMode. A mode that reads the backdrop also
        // links its shader.
        if (a.spec->sink == Sink::BlendEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << ".layer->blend = dil::BlendMode::" << v << ";\n";
            if (v != "Normal" && v != "Add" && v != "Multiply" && v != "Screen")
                o << "    dil::use_blend_shader();\n";
            return;
        }
        // A ShaderEffect's sampler: the Image's picture, or the
        // item, which is drawn into a layer of its own for it.
        if (a.spec->sink == Sink::EffectSource)
        {
            if (!a.ref_target)
                return;
            const Element& t = *a.ref_target;
            if (!t.instance_of && t.kind == "Image")
                o << "    " << e.var << "." << a.spec->field << ".image = &" << element_item(t, "") << ";\n"
                  << "    " << e.var << ".image_texture = &dil::effect_image_texture;\n";
            else
            {
                o << "    " << e.var << "." << a.spec->field << ".item = &" << element_item(t, "") << ";\n"
                  << "    " << element_item(t, "") << ".layer->texture_source = true;\n";
                if (a.hide_source)
                    o << "    " << element_item(t, "") << ".layer->hide_source = true;\n";
            }
            return;
        }
        // A ShaderEffect's vec2..vec4 uniform, constant.
        if (a.spec->sink == Sink::EffectValue)
        {
            o << "    dil::effect_put(&" << e.var << "." << a.spec->field << ", " << ex(*a.value, Ek{}) << ");\n";
            return;
        }
        // A ShapeGradient's spread.
        if (a.spec->sink == Sink::SpreadEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << e.var << ".spread = dil::GradientSpread::"
              << (v == "Reflect" ? "Reflect" : v == "Repeat" ? "Repeat" : "Pad") << ";\n";
            return;
        }
        // containsMode: Shape.FillContains is the only thing that links the
        // fill hit test.
        if (a.spec->sink == Sink::ContainsEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << ".contains_fn = "
              << (v == "Fill" ? "&dil::shape_fill_contains" : "nullptr") << ";\n";
            return;
        }

        if (a.spec->sink == Sink::CapEnum || a.spec->sink == Sink::JoinEnum ||
            a.spec->sink == Sink::RuleEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << e.var << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::CapEnum    ? cap_enum(v)
                  : a.spec->sink == Sink::JoinEnum ? join_enum(v)
                                                   : rule_enum(v))
              << ";\n";
            return;
        }

        if (a.spec->sink == Sink::TWrapEnum || a.spec->sink == Sink::ElideEnum ||
            a.spec->sink == Sink::LineModeEnum || a.spec->sink == Sink::SizeModeEnum)
        {
            const std::string v = a.literal.empty() ? a.value->text : a.literal;
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.spec->sink == Sink::TWrapEnum   ? text_wrap_enum(v)
                  : a.spec->sink == Sink::ElideEnum ? elide_enum(v)
                                                    : v)
              << ";\n";
            return;
        }

        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip || a.spec->sink == Sink::Piece)
        {
            if (a.spec->sink == Sink::Tip)
                o << "    " << tip_write(a.spec, e, "", *a.value, Ek{}, "dil::Ctx{}") << "\n";
            else
                o << "    " << write_value(a.spec, e, *a.value, nullptr, "", Ek{}) << "\n";
            return;
        }

        // A Shortcut's combinations, as sema read them: "key:modifiers" words.
        if (a.spec->sink == Sink::Sequence)
        {
            const std::string field = a.spec->field;
            // Keys.priority, Keys.forwardTo (wired with the Keys, in
            // anchor_wiring) and Shortcut.context are read the same way.
            if (field == "keys_priority")
            {
                o << "    " << e.var << "keys_.after_item = " << (a.literal == "AfterItem" ? "true" : "false")
                  << ";\n";
                return;
            }
            if (field == "keys_forward_to" || field == "expand_key")   // wired with the Keys, and the tree's rows
                return;
            if (field == "context")
            {
                o << "    " << e.var << ".application = "
                  << (a.literal == "ApplicationShortcut" ? "true" : "false") << ";\n";
                return;
            }
            // A sequence is "key:modifiers" words joined by ',' for its presses,
            // and the sequences by ';'.
            for (size_t at = 0; at < a.literal.size();)
            {
                size_t semi = a.literal.find(';', at);
                if (semi == std::string::npos)
                    semi = a.literal.size();
                const std::string seq = a.literal.substr(at, semi - at);
                std::string       then;
                std::string       head;
                for (size_t p = 0; p < seq.size();)
                {
                    size_t comma = seq.find(',', p);
                    if (comma == std::string::npos)
                        comma = seq.size();
                    const std::string word  = seq.substr(p, comma - p);
                    const size_t      colon = word.find(':');
                    const std::string step  = word.substr(0, colon) + ", " + word.substr(colon + 1);
                    if (head.empty())
                        head = step;
                    else
                        then += (then.empty() ? "" : ", ") + std::string("{ ") + step + " }";
                    p = comma + 1;
                }
                o << "    " << e.var << ".combos.push_back({ " << head << ", { " << then << " } });\n";
                at = semi + 1;
            }
            return;
        }

        if (a.spec->sink == Sink::BoundsEnum || a.spec->sink == Sink::FlickDirEnum)
        {
            std::string w = a.literal;
            if (!w.empty())
                w[0] = (char)toupper((unsigned char)w[0]);
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::Flickable::"
              << (a.spec->sink == Sink::BoundsEnum ? "Bounds::" : "Direction::") << w << ";\n";
            return;
        }

        if (a.spec->sink == Sink::BarPolicyEnum)
        {
            std::string p = a.literal;
            if (!p.empty())
                p[0] = (char)toupper((unsigned char)p[0]);
            o << "    " << element_item(e, "") << "." << a.spec->field
              << " = dil::ScrollBar::Policy::" << p << ";\n";
            return;
        }

        if (a.spec->sink == Sink::PolicyEnum)
        {
            std::string p = a.literal;
            if (!p.empty())
                p[0] = (char)toupper((unsigned char)p[0]);
            o << "    " << element_item(e, "") << "." << a.spec->field
              << " = dil::TapHandler::Policy::" << p << ";\n";
            return;
        }

        if (a.spec->sink == Sink::WrapEnum)
        {
            o << "    " << element_item(e, "") << ".wrap_mode = dil::TextInput::WrapMode::"
              << a.literal << ";\n";
            return;
        }
        if (a.spec->sink == Sink::EchoEnum)
        {
            o << "    " << element_item(e, "") << ".echo_mode = dil::TextInput::EchoMode::"
              << a.literal << ";\n";
            return;
        }
        if (a.spec->sink == Sink::RoleEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::AccessibleRole::"
              << a.literal << ";\n";
            return;
        }
        if (a.spec->sink == Sink::CaseEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::Capitalization::"
              << a.literal << ";\n";
            return;
        }
        if (a.spec->sink == Sink::TStyleEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = dil::TextStyle::"
              << a.literal << ";\n";
            return;
        }
        // DilRendering is its distance-field text: the one renderType that
        // draws differently here, and what links the distance-field glyphs.
        if (a.spec->sink == Sink::RenderEnum)
        {
            if (std::string(a.spec->field) == "distance_field")
            {
                const bool sdf = a.literal == "DilRendering";
                o << "    " << element_item(e, "") << "." << a.spec->field << " = " << (sdf ? "true" : "false")
                  << ";\n";
                if (sdf)
                    o << "    dil::use_sdf_text();\n";
                return;
            }
            // A Shape's CurveRenderer, a Canvas's FramebufferObject: the fill
            // that links stencil and cover.
            if (a.literal == "CurveRenderer" || a.literal == "FramebufferObject")
                o << "    " << element_item(e, "") << "." << a.spec->field << " = &dil::fill_path_stencil;\n";
            return;
        }
        if (a.spec->sink == Sink::NotationEnum)
        {
            o << "    " << e.var << ".notation = dil::DoubleValidator::Notation::" << a.literal
              << ";\n";
            return;
        }
        if (a.spec->sink == Sink::ImhFlags)
        {
            o << "    " << element_item(e, "") << ".input_method_hints = " << a.literal << ";\n";
            return;
        }

        // A pattern dilc compiled: its instructions and ranges, as constants.
        if (a.spec->sink == Sink::Regex)
        {
            const size_t      colon  = a.literal.find(':');
            const size_t      bar    = a.literal.find('|');
            const std::string count  = a.literal.substr(0, colon);
            const std::string insts  = a.literal.substr(colon + 1, bar - colon - 1);
            const std::string ranges = a.literal.substr(bar + 1);
            o << "    {\n"
                 "        static const dil::RegexProgram::Inst insts[] = { " << insts << " };\n";
            if (!ranges.empty())
                o << "        static const char32_t ranges[] = { " << ranges << " };\n";
            o << "        " << e.var << ".program.insts  = insts;\n"
              << "        " << e.var << ".program.count  = " << count << ";\n"
              << "        " << e.var << ".program.ranges = " << (ranges.empty() ? "nullptr" : "ranges")
              << ";\n    }\n";
            return;
        }

        if (a.spec->sink == Sink::VertEnum)
        {
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (a.literal == "vertical" ? "true" : "false") << ";\n";
            return;
        }

        // acceptedButtons: button flags, as the mask the routing tests.
        if (a.spec->sink == Sink::ButtonsEnum)
        {
            std::string mask;
            for (size_t at = 0; at <= a.literal.size();)
            {
                const size_t      bar  = a.literal.find('|', at);
                const std::string word = a.literal.substr(at, bar - at);
                const char* const one  = word == "left"   ? "dil::kLeftButton"
                                       : word == "right"  ? "dil::kRightButton"
                                       : word == "middle" ? "dil::kMiddleButton"
                                                          : "0xFF";
                mask += mask.empty() ? one : std::string(" | ") + one;
                if (bar == std::string::npos)
                    break;
                at = bar + 1;
            }
            o << "    " << element_item(e, "") << "." << a.spec->field << " = (uint8_t)("
              << (mask.empty() ? std::string("dil::kLeftButton") : mask) << ");\n";
            return;
        }

        // layoutDirection and flow: one bool each at run time.
        if (a.spec->sink == Sink::DirEnum || a.spec->sink == Sink::FlowEnum)
        {
            const bool on = a.literal == "rightToLeft" || a.literal == "topToBottom";
            o << "    " << element_item(e, "") << "." << a.spec->field << " = "
              << (on ? "true" : "false") << ";\n";
            return;
        }

        o << "    " << element_item(e, "") << "." << a.spec->field << " = "
          << for_field(a.spec, *a.value, ex(*a.value, Ek{})) << ";\n";
    }

    // The recompute step for one slot, or "" when there is nothing to do: a
    // source whose value arrives from outside, or a plain property that only
    // changes through its setter.
    std::string slot_stmt(const Slot& s, const Info& info) const
    {
        return slot_stmt_in(s, Ek{}, info);
    }

    // The bindings of an animation a handler starts -- its own and those of the
    // animations inside it -- run again just before start() or restart(). A
    // binding is otherwise recomputed by the next build, after the animation's
    // first step has already read `to`, `from` and `duration`: `root.goal = 50;
    // anim.restart()` with `to: root.goal` ran to the old goal, where it now
    // binding is new by then (controls review pass 22).
    std::string anim_refresh(const Element& anim, const Ek& member) const
    {
        if (!cur_info_)
            return std::string();
        std::string out;
        for (const Slot& s : cur_info_->slots)
        {
            if (!s.assign || !s.elem || s.is_prop || s.is_bind || s.source || s.deps.empty())
                continue;
            if (s.elem->owning_repeat != anim.owning_repeat)
                continue;   // another copy's: not reachable from here
            bool inside = false;
            for (const Element* p = s.elem; p && !inside; p = p->parent)
                inside = p == &anim;
            if (!inside)
                continue;
            const std::string stmt = slot_stmt_in(s, member, *cur_info_);
            if (stmt.empty())
                continue;
            // One a handler has replaced (`anim.to = 7`) keeps what it was given.
            if (s.breakable && cur_info_->comp)
                out += "if (!" + member.of(s.elem) + "broken_.test(" + cur_info_->comp->name + "_g::" + slot_id(s) +
                       ")) { " + stmt + " } ";
            else
                out += stmt + " ";
        }
        return out;
    }

    // What recomputing layout slot `s` tells the layout: the item whose size
    // it may have changed, which the next pass then measures again with
    // everything holding it ("Incremental layout" in dil_item.cpp). Run
    // whenever the slot is due and dirty -- a handler that wrote the property
    // and broke its binding wrote the same field.
    //
    // Nothing for a slot that writes no item: a component's own property
    // reaches the layout through the bindings that read it, an instance's
    // through its own recompute, a repeated block's count through its
    // container, and the scale and bounds through layout_begin(). A layout
    // slot of a shape this does not know marks everything, which is what a
    // pass cost before.
    // P1: the paint mark for an element written: the element and up to three
    // of what holds it, the first of them that is an Item at run time taking
    // the mark (dil::repaint_first) -- a GradientStop or a PathLine marks the
    // item it belongs to. `self` prefixes each, or `member` finds where each
    // lives (a copy of a repeated block, or the component).
    static std::string paint_mark_in(const Element* target, const std::string* self, const Ek* member)
    {
        if (!target)
            return "dil::repaint_all();";
        std::string args;
        int         n = 0;
        for (const Element* e = target; e && n < 4; e = e->parent)
        {
            // With one prefix for all of them, only what lives in the same
            // object as the target (one copy of a repeated block) is reachable.
            if (self && e->owning_repeat != target->owning_repeat)
                break;
            if (e->pseudo || e->repeat)
                continue;
            if (n)
                args += ", ";
            args += "&" + element_item(*e, self ? *self : member->of(e));
            ++n;
        }
        return n ? "dil::repaint_first(" + args + ");" : std::string("dil::repaint_all();");
    }
    static std::string paint_mark(const Element* target, const std::string& self)
    {
        return paint_mark_in(target, &self, nullptr);
    }

    // What recomputing slot `s` tells the paint caches (P1): the element it
    // wrote. Nothing for what writes no element (a component's own property
    // reaches the drawing through the bindings that read it), nor for a
    // geometry slot, whose relayout() stamps already.
    std::string paint_stmt(const Slot& s, const Ek& member, const Info& info) const
    {
        if (!s.elem || s.geometry)
            return std::string();
        if (s.is_scale || s.is_bounds || s.is_scroll || s.is_enabled || s.is_shown || s.is_poll ||
            s.is_count || s.is_index || s.is_row || s.is_block_prop || s.is_model_rev || s.is_created ||
            s.is_motion || s.is_state_set || s.sf_what || s.is_language || s.is_platform || s.is_global ||
            s.is_keyed || s.is_prop)
            return std::string();

        const Element* target = s.elem;
        if (s.is_bind)
        {
            if (!s.elem->bind_elem || !s.elem->bind_spec)
                return std::string();   // an instance's property: its own recompute
            target = s.elem->bind_elem;
        }
        else if (s.state_ov >= 0)
        {
            const StateOverride& ov = info.overrides[(size_t)s.state_ov];
            if (!ov.elem || !ov.spec)
                return std::string();
            target = ov.elem;
        }
        else if (s.anchor_ov >= 0)
            target = info.anchor_ovs[(size_t)s.anchor_ov].elem;
        else if (s.parent_ov >= 0)
            target = info.parent_ovs[(size_t)s.parent_ov].elem;
        else if (s.assign)
        {
            const Assignment& a = *s.assign;
            if (a.inst_prop || a.req_field || a.qry_prop)
                return std::string();
            if (!a.spec)
                return "dil::repaint_all();";
        }
        else if (!s.source && !s.breakable)
            return "dil::repaint_all();";
        return paint_mark_in(target, nullptr, &member);
    }

    // A slot's statement that is one plain write into a field --
    // `n4_.anchors->margins = (float)(...);` -- with the relayout and repaint it
    // is followed by, as one statement that writes, and marks, only when the
    // value changed (dil::set_changed). Anything else: as it was, the write
    // and then the marks.
    // An Accessible.name or .description binding: written, and its marks made,
    // only while a screen reader runs (dil::a11y::names_wanted()); the
    // component marks them all dirty again when one starts (kA11yNameMask).
    static void names_only_when_wanted(const Slot& s, std::string& stmt, std::string& rl)
    {
        if (!is_a11y_name_slot(s) || stmt.empty())
            return;
        const std::string inner = rl.empty() ? stmt + "\n" : write_then_mark(stmt, rl, "    ");
        stmt = "if (dil::a11y::names_wanted())\n{\n    " + inner + "}";
        rl.clear();
    }

    // The lvalue a write may be split at: names joined by . and ->, a name
    // followed by an empty () (a copy's root()) at most.
    static bool plain_lvalue(const std::string& lhs)
    {
        bool name = false;
        for (size_t i = 0; i < lhs.size(); ++i)
        {
            const char ch = lhs[i];
            if (isalnum((unsigned char)ch) || ch == '_')
                name = true;
            else if (ch == '.' && name)
                name = false;
            else if (ch == '-' && name && i + 1 < lhs.size() && lhs[i + 1] == '>')
            {
                name = false;
                ++i;
            }
            else if (ch == '(' && name && i + 1 < lhs.size() && lhs[i + 1] == ')')
                ++i;
            else
                return false;
        }
        return name && !lhs.empty() && !isdigit((unsigned char)lhs[0]);
    }

    static std::string write_then_mark(const std::string& stmt, const std::string& rl,
                                       const std::string& indent)
    {
        if (stmt.find('\n') == std::string::npos)
        {
            // An implicit size, which compares already (implicit_w / _h above):
            // marked where it says the value moved.
            const std::string bump = "dil::bump_content_revision(); } }";
            if (stmt.size() > bump.size() && stmt.compare(stmt.size() - bump.size(), bump.size(), bump) == 0 &&
                stmt.find("const float dil_v_ = ") != std::string::npos)
                return stmt.substr(0, stmt.size() - bump.size()) + "dil::bump_content_revision(); " + rl + " } }\n";

            // A write through a setter -- `n5_.set_source(v);` -- whose getter is
            // the name without set_ (an Accessor sink, dil_sema.cpp): always
            // made, marked only when the value moved (dil::same_value).
            // The first .set_ with a plain object before it: `a.root().set_x(v)`
            // has a () ahead of it.
            size_t set = stmt.find(".set_");
            while (set != std::string::npos && !(set > 0 && plain_lvalue(stmt.substr(0, set))))
                set = stmt.find(".set_", set + 1);
            if (set != std::string::npos && set > 0 && stmt.size() > 2 && stmt.compare(stmt.size() - 2, 2, ");") == 0)
            {
                const size_t open = stmt.find('(', set);
                const std::string obj  = stmt.substr(0, set);
                const std::string name = stmt.substr(set + 5, open - set - 5);
                const std::string arg  = stmt.substr(open + 1, stmt.size() - open - 3);
                bool ok = plain_lvalue(obj) && plain_lvalue(name) && name.find_first_of(".>()") == std::string::npos &&
                          !arg.empty() && arg.find(';') == std::string::npos && arg[0] != '{';
                // focus is the one sink whose getter is not its name
                // (Sink::Focus, read through has_focus()).
                const std::string getter = name == "focus" ? std::string("has_focus") : name;
                if (ok)
                    return "{\n" + indent + "    auto&& dil_v_ = " + arg + ";\n" + indent +
                           "    const bool dil_same_ = dil::same_value(" + obj + "." + getter + "(), dil_v_);\n" +
                           indent + "    " + obj + ".set_" + name + "(dil_v_);\n" + indent +
                           "    if (!dil_same_)\n" + indent + "    {\n" + indent + "        " + rl + "\n" + indent +
                           "    }\n" + indent + "}\n";
            }
        }
        const size_t eq = stmt.find(" = ");
        bool plain = eq != std::string::npos && eq > 0 && stmt.size() > eq + 4 && stmt.back() == ';' &&
                     stmt.find('\n') == std::string::npos;
        if (plain)
        {
            // The lvalue: names joined by . and ->, a name followed by an
            // empty () (a copy's root()) at most.
            const std::string lhs = stmt.substr(0, eq);
            bool name = false;
            for (size_t i = 0; plain && i < lhs.size(); ++i)
            {
                const char ch = lhs[i];
                if (isalnum((unsigned char)ch) || ch == '_')
                    name = true;
                else if (ch == '.' && name)
                    name = false;
                else if (ch == '-' && name && i + 1 < lhs.size() && lhs[i + 1] == '>')
                {
                    name = false;
                    ++i;
                }
                else if (ch == '(' && name && i + 1 < lhs.size() && lhs[i + 1] == ')')
                    ++i;
                else
                    plain = false;
            }
            plain = plain && name && !isdigit((unsigned char)lhs[0]);
            // One statement: no other ; (one in a string literal included,
            // which is merely left as it was), and no braced value.
            const std::string rhs = stmt.substr(eq + 3, stmt.size() - eq - 4);
            plain = plain && rhs.find(';') == std::string::npos && !rhs.empty() && rhs[0] != '{';
            if (plain)
                return "if (dil::set_changed(" + lhs + ", " + rhs + "))\n" + indent + "{\n" + indent + "    " +
                       rl + "\n" + indent + "}\n";
        }
        return stmt + "\n" + indent + rl + "\n";
    }

    std::string relayout_stmt(const Slot& s, const Ek& member, const Info& info) const
    {
        if (!s.geometry || !s.elem)
            return std::string();
        if (s.is_scale || s.is_bounds || s.is_scroll || s.is_enabled || s.is_shown || s.is_poll ||
            s.is_count || s.is_index || s.is_row || s.is_block_prop || s.is_model_rev || s.is_created ||
            s.is_motion || s.is_state_set || s.sf_what || s.is_language || s.is_platform || s.is_global ||
            s.is_keyed || s.is_prop)
            return std::string();

        const Element* target = s.elem;
        if (s.is_bind)
        {
            if (!s.elem->bind_elem || !s.elem->bind_spec)
                return std::string();   // an instance's property: its own recompute
            target = s.elem->bind_elem;
        }
        else if (s.state_ov >= 0)
        {
            const StateOverride& ov = info.overrides[(size_t)s.state_ov];
            if (!ov.elem || !ov.spec)
                return std::string();   // an instance's or the component's property
            target = ov.elem;
        }
        else if (s.anchor_ov >= 0)
            target = info.anchor_ovs[(size_t)s.anchor_ov].elem;
        else if (s.parent_ov >= 0)
            target = info.parent_ovs[(size_t)s.parent_ov].elem;   // move_item() tells both parents
        else if (s.assign)
        {
            const Assignment& a = *s.assign;
            if (a.inst_prop || a.req_field || a.qry_prop)
                return std::string();
            if (!a.spec)
                return "dil::relayout_all();";
        }
        else if (!s.source && !s.breakable)
            return "dil::relayout_all();";

        if (!target)
            return "dil::relayout_all();";
        return "dil::relayout(&" + element_item(*target, member.of(target)) + ");";
    }

    // The recompute step for one slot, as written from `member`: the component
    // itself, or one copy of a repeated block.
    std::string slot_stmt_in(const Slot& s, const Ek& member, const Info& info) const
    {
        if (s.is_scale || s.is_bounds || s.is_scroll || s.source || s.is_global || s.is_keyed ||
            s.is_index ||
            s.is_state_set || s.is_enabled || s.is_shown || s.is_poll || s.is_motion || s.is_row ||
            s.is_model_rev || s.is_created || s.is_language || s.is_platform)
            return std::string();

        // A SortFilterModel's source, order and filter.
        if (s.sf_what)
        {
            const Element&    sf = *s.elem;
            const std::string v  = member.out() + sf.var;
            if (s.sf_what == 'p')
                return v + ".force_layout();";   // what a table's providers read changed
            if (sf.sf_row.kind == TypeKind::Unknown)
                return std::string();
            if (s.sf_what == 'm' && sf.kind == "TreeRows")
            {
                const Assignment* a = assignment_of(sf, "model");
                if (!a || !a->value)
                    return std::string();
                if (sf.sf_list)   // the list itself, read again whenever it changes
                    return "{ " + v + "src_.set(&" + ex(*a->value, member) + "); " + v + ".set_source(&" + v +
                           "src_); }";
                return v + ".set_source(" + ex(*a->value, member) + ");";
            }
            if (s.sf_what == 'm' && sf.kind == "DelegateModel" && sf.dm_tree)
            {
                const Assignment* a = assignment_of(sf, "model");
                return a && a->value ? "{ " + v + "tree_.set_tree(" + ex(*a->value, member) + "); " + v +
                                           ".set_source(&" + v + "tree_); }"
                                     : std::string();
            }
            if (s.sf_what == 'R')
            {
                const Assignment* a = assignment_of(sf, "rootIndex");
                return a && a->value && sf.dm_tree ? v + "tree_.set_root(" + ex(*a->value, member) + ");"
                                                   : std::string();
            }
            if (s.sf_what == 'm')
            {
                if (sf.sf_list)
                    return v + ".set_source(&" + member.out() + "dil_list_" + sf.sf_list->name + "_);";
                const Assignment* a = assignment_of(sf, "model");
                return a && a->value ? v + ".set_source(" + ex(*a->value, member) + ");" : std::string();
            }
            if (s.sf_what == 's')
            {
                const Assignment* by  = assignment_of(sf, "sortBy");
                const Assignment* asc = assignment_of(sf, "ascending");
                std::string key = std::to_string(sf.sf_key);
                if (sf.sf_key == -2 && by && by->value)
                    key = "dil_key_" + cmp_name(sf) + "(" + ex(*by->value, member) + ")";
                const std::string up = asc && asc->value ? ex(*asc->value, member) : std::string("true");
                // sortLocaleAware: strings by the language's collation, again when it changes.
                const Assignment* loc = assignment_of(sf, "sortLocaleAware");
                if (loc && loc->value)
                    return v + ".set_sort(" + key + ", " + up + ", (" + ex(*loc->value, member) +
                           ") ? &dil::str_collate : nullptr, dil::i18n::version());";
                return v + ".set_sort(" + key + ", " + up + ");";
            }
            if (s.sf_what == 'r')
                return std::string();
            if (s.sf_what == 'p')
                return v + ".force_layout();";
            if (s.sf_what == 'g')
            {
                const Assignment* a = assignment_of(sf, "filterOnGroup");
                if (!a || !a->value)
                    return std::string();
                if (sf.dm_filter >= 0)
                    return v + ".set_filter_group(" + std::to_string(sf.dm_filter) + ");";
                return v + ".set_filter_group(" + group_lookup(info, sf) + "(" + ex(*a->value, member) + "));";
            }
            return sf.sf_filter ? v + ".refilter();" : std::string();
        }

        // `Binding { on: band.color; value: …; when: … }`. While `when` holds it
        // writes `value`; otherwise it writes back what the element says itself,
        // so the restore is exact and happens in the same frame. It depends on
        // the slot it overrides, so it lands after it and re-applies whenever
        // that recomputes.
        if (s.is_bind && s.elem->bind_prop)
        {
            // On the component's own property or alias: its setter while
            // `when` holds, and the value it had when the Binding took it
            // given back when `when` stops (RestoreBindingOrValue; one
            // with a binding of its own sema made `when ? value : binding`).
            const Element&    b    = *s.elem;
            const PropDecl&   p    = *b.bind_prop;
            const Assignment* val  = assignment_of(b, "value");
            const Assignment* when = assignment_of(b, "when");
            const std::string n    = "dil_bind" + std::to_string(s.index);
            const std::string me   = member.out();
            // (this->: a property called `c` is not the frame's `c` here.)
            const std::string get  = (me.empty() ? std::string("this->") : me) + p.name + "()";
            return "{ if " + cond(*when->value, member) + " { if (!" + me + n + "_on_) { " + me + n +
                   "_on_ = true; " + me + n + "_was_ = " + get + "; } " + me + "set_" + p.name +
                   "(" + ex(*val->value, member) + "); } else if (" + me + n + "_on_) { " + me + n +
                   "_on_ = false; " + me + "set_" + p.name + "(" + me + n + "_was_); } }";
        }
        if (s.is_bind)
        {
            const Element&    b    = *s.elem;
            const Element&    on   = *b.bind_elem;
            const Assignment* val  = assignment_of(b, "value");
            const Assignment* when = assignment_of(b, "when");
            const Assignment* rest = assignment_for(on, b.bind_spec);   // either spelling
            const std::string f    = element_item(on, member.of(&on)) + "." + b.bind_spec->field;

            const AnimInfo* an = anim_of(info, &on, b.bind_spec);
            auto write = [&](const Expr& src) -> std::string {
                if (an)
                    return value_write(f, member.of(&on) + an->var,
                                       spec_of(*an, anim_index(info, an), member.out()),
                                       b.bind_spec->length ? "(" + ex(src, member.scaled()) + ")"
                                                           : ex(src, member),
                                       b.bind_spec->length);
                return b.bind_spec->length ? f + " = " + length_ex(src, member) + ";"
                                           : f + " = " + ex(src, member) + ";";
            };
            // Braced: flush() emits this under a bare `if`, and an unbraced
            // `else` inside one is both a warning and a trap.
            // cond(): parenthesised once (clang warns on `if ((a == b))`).
            return "{ if " + cond(*when->value, member) + " { " + write(*val->value) +
                   " } else { " + write(*rest->value) + " } }";
        }

        if (s.state_ov >= 0)
            return override_stmt(info, s, member);
        if (s.anchor_ov >= 0)
            return anchor_stmt(info, s, member);
        if (s.parent_ov >= 0)
            return parent_stmt(info, s, member);

        // How many copies of a repeated block there are. Resizing also rebuilds
        // the container's child list and renumbers what is left.
        if (s.is_count)
        {
            const Element& rep  = *s.elem;
            const std::string n = "rep" + std::to_string(rep.repeat_index);
            const std::string on = rep.repeat_active ? "(" + ex(*rep.repeat_active, member) + ")"
                                                     : std::string();
            if (!on.empty())
                switch (rep.model_kind)
                {
                case 'i':
                    return "dil_" + n + "_resize_(" + on + " ? dil::max_of(0, (int)(" +
                           ex(*rep.repeat_model, member) + ")) : 0, 0);";
                case 'm':
                    return "if (" + n + "_q_.follow(" + on + " ? " + ex(*rep.repeat_model, member) +
                           " : nullptr)) dil_" + n + "_apply_();";
                case 'l':
                    return "if (" + n + "_q_.follow(" + on + " ? &" + member.out() + "dil_list_" +
                           rep.list_prop->name + "_ : nullptr)) dil_" + n + "_apply_();";
                case 'v':
                    // (followed here: block_ctor leaves a switched block alone, and a
                    // queue that follows nothing has no rows)
                    return "{ auto dil_v_ = " + on + " ? " + ex(*rep.repeat_model, member) + " : decltype(" +
                           n + "_own_.rows()){}; if (dil_v_ != " + n + "_own_.rows()) { " + n + "_q_.follow(&" + n +
                           "_own_); " + n + "_own_.assign(std::move(dil_v_)); dil_" + n + "_apply_(); } }";
                default:
                    break;
                }
            switch (rep.model_kind)
            {
            case 'i':
                return "dil_" + n + "_resize_(dil::max_of(0, (int)(" + ex(*rep.repeat_model, member) +
                       ")), 0);";
            case 'm':
                // A different model starts the copies again, here and now --
                // nothing is running but the recompute, and a copy made here
                // is recomputed below -- and the same one does nothing, its
                // notices having said what changed.
                return "if (" + n + "_q_.follow(" + ex(*rep.repeat_model, member) + ")) dil_" + n +
                       "_apply_();";
            case 'v':
                return "{ auto dil_v_ = " + ex(*rep.repeat_model, member) + "; if (dil_v_ != " + n +
                       "_own_.rows()) { " + n + "_own_.assign(std::move(dil_v_)); dil_" + n + "_apply_(); } }";
            case 'l':
                return std::string();   // the property's writes say what changed
            case 'c':
                if (rep.if_chain)
                    return "dil_" + n + "_resize_(" + pick_name(*chain_first(rep)) + "_(c, " +
                           std::to_string(rep.branch) + ") ? 1 : 0, 0);";
                return "dil_" + n + "_resize_((" + ex(*rep.repeat_cond, member) + ") ? 1 : 0, 0);";
            default:
                return "dil_" + n + "_resize_(dil::max_of(0, (" + ex(*rep.repeat_to, member) +
                       ") - (" + ex(*rep.repeat_from, member) + ")), " +
                       ex(*rep.repeat_from, member) + ");";
            }
        }

        if (s.is_block_prop)
        {
            if (!s.derived || !s.prop->init)
                return std::string();
            return member.copy_of(s.elem->owning_repeat) + s.prop->name + "_ = " +
                   ex(*s.prop->init, member) + ";";
        }

        if (s.is_prop)
        {
            if (!s.derived || !s.prop->init)
                return std::string();

            // The states' slot writes it, and works this binding out itself.
            if (override_of_prop(info, s.prop))
                return std::string();

            if (s.prop->is_state)
                return state_stmt(info, s, member);

            // Animated: heads for the new value, and the storage holds where it
            // has got to, which is what everything reading it sees.
            if (const AnimInfo* an = anim_of_prop(info, s.prop))
            {
                const std::string sp = spec_of(*an, anim_index(info, an), "");
                const std::string to = an->var + ".to(" + ex(*s.prop->init, member) + ", " + sp + "); ";
                if (changed_handler(info, s.prop))
                    return "{ " + to + "const " + cxx_type(s.prop->type) + " dil_v_ = " + an->var +
                           ".value(); if (" + s.prop->name + "_ != dil_v_) { " + s.prop->name +
                           "_ = dil_v_; changed_.set(" + info.comp->name + "_g::" + slot_id(s) + "); } }";
                return "{ " + to + s.prop->name + "_ = " + an->var + ".value(); }";
            }

            // A list a repeated block follows starts its copies again when
            // it comes out different.
            if (s.prop->as_model)
                return "{ auto dil_v_ = " + ex(*s.prop->init, member) + "; if (" + s.prop->name +
                       "_ != dil_v_) { " + s.prop->name + "_ = std::move(dil_v_); dil_list_" +
                       s.prop->name + "_.reset();" +
                       (changed_handler(info, s.prop)
                            ? " changed_.set(" + info.comp->name + "_g::" + slot_id(s) + ");"
                            : std::string()) +
                       " } }";

            // A value given from outside replaced the binding.
            const std::string given = s.prop->givable
                                    ? "if (!" + s.prop->name + "_given_) "
                                    : std::string();

            // `onVisibleChanged`: an item shown from the first frame has become
            // visible, as an item does when it is placed where it shows
            // (a tab that loads when it is first shown).
            if (s.prop->hidden && changed_handler(info, s.prop) && s.prop->init &&
                s.prop->init->kind == ExprKind::Member && s.prop->init->text == "visible")
                return "{ const bool dil_v_ = " + ex(*s.prop->init, member) + "; if (!" + s.prop->name +
                       "_seen_) { " + s.prop->name + "_seen_ = true; " + s.prop->name +
                       "_ = false; } if (" + s.prop->name + "_ != dil_v_) { " + s.prop->name +
                       "_ = dil_v_; changed_.set(" + info.comp->name + "_g::" + slot_id(s) + "); } }";
            // What an `on<Prop>Changed` on a built-in element watches: the
            // value it first comes to is where the watch starts, not a change.
            if (s.prop->hidden && changed_handler(info, s.prop))
                return "{ const " + cxx_type(s.prop->type) + " dil_v_ = " + ex(*s.prop->init, member) +
                       "; if (!" + s.prop->name + "_seen_) { " + s.prop->name + "_seen_ = true; " +
                       s.prop->name + "_ = dil_v_; } else if (" + s.prop->name + "_ != dil_v_) { " +
                       s.prop->name + "_ = dil_v_; changed_.set(" + info.comp->name + "_g::" +
                       slot_id(s) + "); } }";

            // A property something watches has to know whether it really
            // changed, not just that it was recomputed.
            if (changed_handler(info, s.prop))
                return given + "{ const " + cxx_type(s.prop->type) + " dil_v_ = " + ex(*s.prop->init, member) +
                       "; if (" + s.prop->name + "_ != dil_v_) { " + s.prop->name +
                       "_ = dil_v_; changed_.set(" + info.comp->name + "_g::" + slot_id(s) + "); } }";

            return given + s.prop->name + "_ = " + ex(*s.prop->init, member) + ";";
        }

        const Assignment& a  = *s.assign;
        const Element&    e  = *s.elem;
        const std::string on = member.of(&e);

        // A Request's declared field: the typed setter the .req compiled into
        // the request class. Nothing goes on the wire until send() does.
        if (a.req_field)
            return on + e.var + "q_.set_" + a.req_field->setter + "(" + ex(*a.value, member) + ");";
        if (a.qry_prop)
            return on + e.var + "q_.set_" + a.qry_prop->name + "(" +
                   qry_set_value(e, *a.qry_prop, ex(*a.value, member)) + ");";

        // An instance's property: its generated setter, which dirties whatever
        // inside that component depends on it -- unless the states write it.
        if (a.inst_prop)
        {
            if (override_of_inst(info, &e, a.inst_prop))
                return std::string();
            // `model: 24` on a list-of-strings model: the number model.
            if (a.count_model)
                return on + e.var + ".set_" + a.inst_prop->name + "(dil::count_strings(" +
                       ex(*a.value, member) + "));";
            // A Behavior on it here, in the holder (dilc review 2026-10-19):
            // the value goes to the animation, which writes the instance.
            if (const AnimInfo* an = anim_of_inst(info, &e, a.inst_prop))
                return "{ " + on + an->var + ".to(" + ex(*a.value, member) + ", " +
                       spec_of(*an, anim_index(info, an), member.out()) + "); " + on + e.var + ".set_" +
                       a.inst_prop->name + "(" + on + an->var + ".value()); }";
            // One side of a `<=>`: what the binding gives is noted for the
            // link's watch (link_pushed()).
            {
                const Slot* ps = nullptr;
                if (const Handler* lw = link_watch_of(info, e, a, &ps))
                {
                    const std::string n = on + "dil_pushed" + std::to_string(lw->index) + "_";
                    return "{ const " + poll_ctype(*ps) + " dil_g_ = " + ex(*a.value, member) + "; " +
                           on + e.var + ".set_" + a.inst_prop->name + "(dil_g_); " + n + " = dil_g_; " +
                           n + "on_ = true; }";
                }
            }
            // Written `first.value`, one flat property underneath.
            return on + e.var + ".set_" + a.inst_prop->name + "(" + ex(*a.value, member) + ");";
        }

        // A property a state changes is written by the states' slot, which
        // recomputes this binding itself whenever no state is active.
        if (override_of(info, &e, a.spec))
            return std::string();

        if (const AnimInfo* an = anim_of(info, &e, a.spec))
        {
            // A Binding over it always writes, through the same animation; this
            // binding writing too would restart the animation every frame.
            if (binding_slot(info, &e, a.spec) >= 0)
                return std::string();
            const std::string sp = spec_of(*an, anim_index(info, an), member.out());
            const std::string f  = element_item(e, on) + "." + a.spec->field;
            if (a.spec->sink == Sink::Size)
            {
                const std::string frac = a.size_frac_const
                    ? cxx_float(a.size_frac)
                    : "(float)((" + with_pct(*a.value, true, member) + ") - (" + with_pct(*a.value, false, member) + "))";
                return size_write(f, element_item(e, on) + ".frame." + a.spec->field, on + an->var, sp, frac,
                                  "(float)(" + with_pct(*a.value, false, member) + ")");
            }
            if (a.spec->length)
                return value_write(f, on + an->var, sp, length_value(*a.value, member), true);
            return value_write(f, on + an->var, sp, for_field(a.spec, *a.value, ex(*a.value, member)), false);
        }

        // A source worked out while running: its setter reads the file and
        // decodes it, and does nothing at all when the path has not changed.
        if (a.spec->sink == Sink::ImageSrc)
            return on + e.var + ".set_source(" + ex(*a.value, member) + ");";

        // Drag.active: a call, so a drag starts and ends the moment the binding
        // says it does rather than at the next frame that happens to look.
        if (a.spec->sink == Sink::DragActive || a.spec->sink == Sink::Focus ||
            a.spec->sink == Sink::Accessor || a.spec->sink == Sink::Tip || a.spec->sink == Sink::Piece)
            return write_value(a.spec, e, *a.value, nullptr, "", member);

        const std::string f = element_item(e, on) + "." + a.spec->field;

        // An instance that wrote this property on the root has replaced the
        // binding; it is the root's alone, so no copy's `member` is involved.
        const std::string gd = given_guard(info, e, *a.spec);

        if (a.spec->sink == Sink::Size)
        {
            // frac * available + off. The offset is the expression with every
            // percentage read as 0. A fraction that is not a compile-time
            // constant is the difference between reading them as their value and
            // as 0 -- exact, because sema checked the expression is linear. Two
            // statements, so braced: flush() emits this under a bare `if`.
            const std::string off = f + "_off = (float)((" + with_pct(*a.value, false, member) + ") * c.scale);";
            if (a.size_frac_const)
                return gd + off;
            return gd + "{ " + off + " " + f + "_frac = (float)((" + with_pct(*a.value, true, member) +
                   ") - (" + with_pct(*a.value, false, member) + ")); }";
        }

        // A colour bound into an EffectParams, which holds the 32 bits rather
        // than a dil::Color.
        if (a.spec->sink == Sink::FxColor)
            return f + " = (" + ex(*a.value, member) + ").u32();";

        // A ShaderEffect's vec2..vec4 uniform, bound.
        if (a.spec->sink == Sink::EffectValue)
            return "dil::effect_put(&" + f + ", " + ex(*a.value, member) + ");";

        // What a component says it measures to is read by whoever holds
        // it -- a control asking its label how big it wants to be -- and that
        // read is a content read, which only looks again when something says
        // the content changed. Saying so here is what makes a label that
        // measured itself late reach the control around it.
        if (std::string(a.spec->field) == "implicit_w" || std::string(a.spec->field) == "implicit_h")
        {
            const std::string v = a.spec->length ? length_ex(*a.value, member) : for_field(a.spec, *a.value, ex(*a.value, member));
            return gd + "{ const float dil_v_ = " + v + "; if (" + f + " != dil_v_) { " + f +
                   " = dil_v_; dil::bump_content_revision(); } }";
        }

        // Kept where a SplitView's drag put it while the binding says what it
        // said before the drag (dil::bound_preferred).
        if (std::string(a.spec->field) == "layout->pref_w" || std::string(a.spec->field) == "layout->pref_h")
            return gd + f + " = dil::bound_preferred(*" + element_item(e, on) + ".layout, " + f + ", " +
                   length_ex(*a.value, member) + ", c.scale);";

        if (a.spec->length)
            return gd + f + " = " + length_ex(*a.value, member) + ";";

        // An enum whose name is worked out rather than written out.
        if (a.enum_expr)
            if (const EnumFamily* fam = enum_family(a.spec->sink))
                return gd + f + " = " + fam->fn + "(" + ex(*a.value, member) + ");";

        return gd + f + " = " + for_field(a.spec, *a.value, ex(*a.value, member)) + ";";
    }

    //-------------------------------------------------------------------------
    // Animation and states
    //-------------------------------------------------------------------------

    static const AnimInfo* anim_of(const Info& info, const Element* e, const PropSpec* spec)
    {
        if (!e || !spec)
            return nullptr;
        for (const AnimInfo& a : info.anims)
            if (a.elem == e && a.spec && same_field(*a.spec, *spec))
                return &a;
        return nullptr;
    }

    // An instance's declared property its holder animates, by a Behavior or an
    // `animate` written on the instance -- not one only a transition moves.
    static const AnimInfo* anim_of_inst(const Info& info, const Element* e, const PropDecl* p)
    {
        for (const AnimInfo& a : info.anims)
            if (a.inst && a.inst == p && a.elem == e && a.ov < 0 && (a.own || a.behavior))
                return &a;
        return nullptr;
    }

    static const AnimInfo* anim_of_prop(const Info& info, const PropDecl* p)
    {
        for (const AnimInfo& a : info.anims)
            if (a.prop && a.prop == p)
                return &a;
        return nullptr;
    }

    static int anim_index(const Info& info, const AnimInfo* a)
    {
        return (int)(a - info.anims.data());
    }

    static const StateOverride* override_of(const Info& info, const Element* e, const PropSpec* spec)
    {
        if (!e || !spec)
            return nullptr;
        for (const StateOverride& o : info.overrides)
            if (o.spec && o.elem == e && same_field(*o.spec, *spec))
                return &o;
        return nullptr;
    }

    static const StateOverride* override_of_prop(const Info& info, const PropDecl* p)
    {
        for (const StateOverride& o : info.overrides)
            if (o.prop && o.prop == p)
                return &o;
        return nullptr;
    }

    static const StateOverride* override_of_inst(const Info& info, const Element* e, const PropDecl* p)
    {
        for (const StateOverride& o : info.overrides)
            if (o.inst && o.inst == p && o.elem == e)
                return &o;
        return nullptr;
    }

    static int machine_of_prop(const Info& info, const PropDecl* p)
    {
        for (size_t i = 0; i < info.machines.size(); ++i)
            if (info.machines[i].prop == p)
                return (int)i;
        return -1;
    }

    // Where a Transition sits among its machine's.
    static int local_trans(const Info& info, int ti)
    {
        const StateMachine& m = info.machines[(size_t)info.trans[(size_t)ti].machine];
        for (size_t i = 0; i < m.trans.size(); ++i)
            if (m.trans[i] == ti)
                return (int)i;
        return -1;
    }

    static bool machine_defers(const Info& info, int mi)
    {
        for (const StateOverride& o : info.overrides)
            if (o.machine == mi && o.deferred)
                return true;
        return false;
    }

    // The slot of a `Binding` over this property, or -1.
    static int binding_slot(const Info& info, const Element* e, const PropSpec* spec)
    {
        for (const Slot& s : info.slots)
            if (s.is_bind && s.elem->bind_elem == e && std::string(s.elem->bind_spec->field) == spec->field)
                return s.index;
        return -1;
    }

    static const char* anim_type(const AnimInfo& a)
    {
        const bool tree = a.behavior != nullptr || !a.held_by.empty();
        if (a.inst)
            return a.inst->type.kind == TypeKind::Color ? "dil::AnimTreeColor" : "dil::AnimTreeReal";
        if (a.prop)
            return a.prop->type.kind == TypeKind::Color ? (tree ? "dil::AnimTreeColor" : "dil::AnimColor")
                                                        : (tree ? "dil::AnimTreeReal" : "dil::AnimReal");
        if (a.spec->sink == Sink::Size)
            return tree ? "dil::AnimTreeSize" : "dil::AnimSize";
        return a.spec->type == TypeKind::Color ? (tree ? "dil::AnimTreeColor" : "dil::AnimColor")
                                               : (tree ? "dil::AnimTreeReal" : "dil::AnimReal");
    }

    // How many floats a Behavior's follower is: what its tree's animations move.
    static int anim_channels(const AnimInfo& a)
    {
        const std::string t = anim_type(a);
        return t.find("Color") != std::string::npos ? 4 : t.find("Size") != std::string::npos ? 2 : 1;
    }

    // A Behavior with `enabled` decides at run time whether a change moves.
    static bool behavior_switch(const AnimInfo& a)
    {
        if (!a.behavior)
            return false;
        for (const Assignment& x : a.behavior->props)
            if (x.name == "enabled" && x.value)
                return true;
        return false;
    }

    // Whether how a change moves is decided when it happens: a state change's
    // transition, or a Behavior that can be switched off.
    static bool spec_is_dynamic(const AnimInfo& a)
    {
        return !a.ins.empty() || !a.outs.empty() || behavior_switch(a) || !a.held_by.empty();
    }

    static std::string anim_label(const AnimInfo& a)
    {
        if (a.prop)
            return a.prop->name;
        if (a.inst)
            return (a.elem->id.empty() ? a.elem->kind : a.elem->id) + "." + a.inst->name;
        return (a.elem->id.empty() ? a.elem->kind : a.elem->id) + "." + a.spec->name;
    }

    // No declaration is a jump: a property animated only by transitions moves
    // at once whenever it changes for any other reason. The curve is a plain
    // enumerator unless it has shaping numbers or points; points live in a
    // function-local static array, so the spec stays one expression.
    static std::string spec_cxx(const AnimateDecl* d)
    {
        if (!d)
            return "dil::AnimSpec{}";
        std::string curve = "dil::Easing::" + d->easing;
        const bool shaped = !d->points.empty() || d->amplitude != 1.0 || d->period != 0.3 ||
                            d->overshoot != 1.70158;
        if (shaped)
        {
            std::string pts = "nullptr";
            if (!d->points.empty())
            {
                pts = "[]() -> const float* { static const float k_[] = {";
                for (size_t i = 0; i < d->points.size(); ++i)
                    pts += (i ? ", " : " ") + cxx_float(d->points[i]);
                pts += " }; return k_; }()";
            }
            curve = "dil::EasingCurve(" + curve + ", " + cxx_float(d->amplitude) + ", " +
                    cxx_float(d->period) + ", " + cxx_float(d->overshoot) + ", " + pts + ", " +
                    std::to_string(d->points.size()) + ")";
        }
        std::string s = "dil::AnimSpec{ " + cxx_float(d->ms) + ", " + curve;
        if (d->delay != 0.0 || d->iterations != 1 || d->direction != 0)
            s += ", " + cxx_float(d->delay) + ", " + std::to_string(d->iterations) + ", " +
                 std::to_string(d->direction);
        return s + " }";
    }

    // What a change moves along when no state change is deciding: the declared
    // curve, or a Behavior's own tree.
    static std::string own_spec(const AnimInfo& a)
    {
        return a.behavior ? std::string("dil::AnimSpec::follow()") : spec_cxx(a.own);
    }

    // How a write to this property moves. With transitions naming it, or a
    // Behavior that can be off, that is decided when it happens; otherwise it
    // is a constant.
    static std::string spec_of(const AnimInfo& a, int index, const std::string& out)
    {
        if (!spec_is_dynamic(a))
            return own_spec(a);
        return out + "dil_spec" + std::to_string(index) + "_()";
    }

    // The slot a moving animation dirties: whichever writes the property.
    static int anim_slot(const Info& info, const AnimInfo& a)
    {
        if (a.ov >= 0)
            return info.overrides[(size_t)a.ov].slot;
        if (a.prop)
            return a.prop->slot;
        // An instance's property: its setter dirties what inside reads it;
        // what here reads it hangs off the binding that writes it.
        if (a.inst)
        {
            for (const Assignment& x : a.elem->props)
                if (x.inst_prop == a.inst && x.slot >= 0)
                    return x.slot;
            return -1;
        }
        const int b = binding_slot(info, a.elem, a.spec);
        if (b >= 0)
            return b;
        for (const Assignment& x : a.elem->props)
            if (x.spec && same_field(*x.spec, *a.spec))
                return x.slot;
        return -1;
    }

    static bool rep_has_anim(const Info& info, const Element* rep)
    {
        Scoped&    sc    = scoped(info);
        const auto known = sc.has_anim.find(rep);
        if (known != sc.has_anim.end())
            return known->second != 0;
        bool any = !in_scope(sc.anims, rep).empty();
        for (const Element* e : elements_in(info, rep))
            any = any || (e->instance_of && e->instance_of->has_anim);
        for (size_t i = 0; !any && i < repeats_in(info, rep).size(); ++i)
            any = rep_has_anim(info, repeats_in(info, rep)[i]);
        scoped(info).has_anim[rep] = any ? 1 : 0;
        return any;
    }

    // `f = v`, or through the animation `A` when there is one. `v` is in dp
    // when `length`, and scaled once on the way into the field.
    static std::string value_write(const std::string& f, const std::string& A, const std::string& sp,
                                   const std::string& v, bool length)
    {
        const std::string scale = length ? " * c.scale" : "";
        if (A.empty())
            return f + " = " + v + scale + ";";
        return "{ " + A + ".to(" + v + ", " + sp + "); " + f + " = " + A + ".value()" + scale + "; }";
    }

    // A width or a height: fraction and dp offset, moved together.
    static std::string size_write(const std::string& f, const std::string& frame, const std::string& A,
                                  const std::string& sp, const std::string& frac, const std::string& off)
    {
        if (A.empty())
            return "{ " + f + "_mode = dil::SizeMode::Affine; " + f + "_frac = " + frac + "; " + f +
                   "_off = " + off + " * c.scale; }";
        // Coming from `content` or `fill`, it starts from the size layout gave it.
        return "{ if (" + f + "_mode != dil::SizeMode::Affine) { " + A + ".set(0.0f, " + frame +
               " / c.scale); " + f + "_mode = dil::SizeMode::Affine; } " + A + ".to(" + frac + ", " +
               off + ", " + sp + "); " + f + "_frac = " + A + ".frac(); " + f + "_off = " + A +
               ".off() * c.scale; }";
    }

    // A write of the attached ToolTip. The runtime wants the frame's context for
    // it, which a binding has and the constructor -- where nothing is up yet --
    // does not.
    std::string tip_write(const PropSpec* spec, const Element& e, const std::string& on,
                          const Expr& v, const Ek& k, const std::string& ctx) const
    {
        return "dil::tip_" + std::string(spec->field) + "(" + ctx + ", " + element_item(e, on) +
               ", " + ex(v, k.plain()) + ");";
    }

    // One value written into an element's property: a state's, the element's
    // own binding's, or a handler's.
    std::string write_value(const PropSpec* spec, const Element& e, const Expr& v, const AnimInfo* an,
                            const std::string& sp, const Ek& k) const
    {
        const std::string on = k.of(&e);
        const std::string f  = element_item(e, on) + "." + spec->field;
        const std::string A  = an ? on + an->var : std::string();
        if (spec->sink == Sink::DragActive)
        {
            const std::string it = element_item(e, on);
            return "dil::drag_set_active(" + it + ", *" + it + ".drag, " +
                   ex(v, k.plain()) + ");";
        }
        if (spec->sink == Sink::Focus)
            return element_item(e, on) + ".set_focus(" + ex(v, k.plain()) + ");";
        if (spec->sink == Sink::Tip)
            return tip_write(spec, e, on, v, k, "c");
        if (spec->sink == Sink::Piece)
            return "dil::toolbar_piece_" + std::string(spec->field) + "(" + element_item(e, on) + ", " +
                   ex(v, k.plain()) + ");";
        if (spec->sink == Sink::Accessor)
        {
            const std::string get = spec->field;   // "text()"
            return element_item(e, on) + ".set_" + get.substr(0, get.size() - 2) + "(" +
                   ex(v, k.plain()) + ");";
        }
        if (spec->sink == Sink::Size)
        {
            if (v.ref == Ref::Keyword)
                return f + "_mode = " +
                       (v.text == "content" ? "dil::SizeMode::Content" : "dil::SizeMode::Fill") + "; ";
            // A .dil's real is a double; the item's geometry is float.
            const std::string frac = has_pct(v) ? "(float)((" + with_pct(v, true, k) + ") - (" +
                                                  with_pct(v, false, k) + "))"
                                                : std::string("0.0f");
            return size_write(f, element_item(e, on) + ".frame." + spec->field, A, sp, frac,
                              "(float)(" + with_pct(v, false, k) + ")");
        }
        if (spec->length)
            return value_write(f, A, sp, length_value(v, k), true);
        // An enum given its word (dilc review 2026-10-21b #2).
        if (v.type == Type::String)
        {
            const std::string en = enum_value(spec, v, k);
            if (!en.empty())
                return value_write(f, A, sp, en, false);
        }
        // A real into one of the runtime's fields, which are floats.
        return value_write(f, A, sp, for_field(spec, v, ex(v, k.plain())), false);
    }

    // ---- where a state's values go ---------------------------------------------

    static Type ov_type(const StateOverride& o)
    {
        if (o.prop)
            return o.prop->type;
        if (o.inst)
            return o.inst->type;
        if (o.spec->sink == Sink::Size)
            return Type::Real;
        return Type(o.spec->type);
    }

    static bool ov_size(const StateOverride& o) { return o.spec && o.spec->sink == Sink::Size; }

    // An enum a state changes is kept as the runtime's enum, as the field is;
    // its words go through the family's mapper (dilc review 2026-10-21c #6).
    static const EnumFamily* ov_family(const StateOverride& o)
    {
        return o.spec ? enum_family(o.spec->sink) : nullptr;
    }

    // The C++ type an override's value is kept in.
    static std::string ov_cxx(const StateOverride& o)
    {
        if (const EnumFamily* fam = ov_family(o))
            return fam->type;
        return cxx_type(ov_type(o));
    }

    // Declares storage for one of an override's values: what it goes back to,
    // one worked out on entry, or one a transition holds back.
    static std::string ov_storage(const StateOverride& o, const std::string& R)
    {
        if (ov_size(o))
            return "    dil::SizeMode " + R + "mode_ = dil::SizeMode::Fill;\n"
                   "    float         " + R + "frac_ = 0.0f;\n"
                   "    float         " + R + "off_  = 0.0f;\n";
        if (const EnumFamily* fam = ov_family(o))
            return "    " + std::string(fam->type) + " " + R + " = " + enum_word_cxx(o.spec->sink, fam->names[0]) +
                   ";\n";
        // Layout.fillWidth, Layout.fillHeight and LayoutMirroring.enabled are
        // three things in the item -- yes, no, and not written (-1), which is
        // what most elements are. Kept in a bool, "not written" came back as
        // yes: an element a state changed one of filled its layout, or was
        // mirrored, whenever that state was NOT on (review 2026-11-14c).
        if (o.spec && o.spec->field)
        {
            const std::string f = o.spec->field;
            if (f == "layout->fill_w" || f == "layout->fill_h" || f == "mirror")
                return "    int8_t " + R + " = -1;\n";
        }
        const Type t = ov_type(o);
        return "    " + cxx_type(t) + " " + R + default_init(t) + ";\n";
    }

    static std::string ov_copy(const StateOverride& o, const std::string& from, const std::string& to)
    {
        if (ov_size(o))
            return to + "mode_ = " + from + "mode_; " + to + "frac_ = " + from + "frac_; " +
                   to + "off_ = " + from + "off_; ";
        return to + " = " + from + "; ";
    }

    // Storage `R` set from a value, as a handler's write sets it: px for a
    // length.
    std::string ov_assign(const StateOverride& o, const std::string& R, const Expr& v, const Ek& k) const
    {
        const Ek plain = k.plain();
        if (ov_size(o))
        {
            if (v.ref == Ref::Keyword)
                return R + "mode_ = " +
                       (v.text == "content" ? "dil::SizeMode::Content" : "dil::SizeMode::Fill") + "; ";
            return R + "mode_ = dil::SizeMode::Affine; " + R + "frac_ = " +
                   (has_pct(v) ? "(" + with_pct(v, true, k) + ") - (" + with_pct(v, false, k) + ")"
                               : std::string("0.0f")) +
                   "; " + R + "off_ = (" + with_pct(v, false, k) + ") * c.scale; ";
        }
        if (o.spec && o.spec->length)
            return R + " = " + length_ex(v, plain) + "; ";
        if (ov_family(o) && v.type == Type::String)
            return R + " = " + enum_value(o.spec, v, k) + "; ";
        return R + " = " + ex(v, plain) + "; ";
    }

    // An element's property from storage `R`.
    std::string rest_write_named(const StateOverride& ov, const std::string& R, const AnimInfo* an,
                                 const std::string& sp, const Ek& k) const
    {
        const Element&    e  = *ov.elem;
        const std::string on = k.of(&e);
        const std::string f  = element_item(e, on) + "." + ov.spec->field;
        const std::string A  = an ? on + an->var : std::string();
        if (ov.spec->sink == Sink::Size)
            return "if (" + R + "mode_ != dil::SizeMode::Affine) { " + f + "_mode = " + R + "mode_; } else " +
                   size_write(f, element_item(e, on) + ".frame." + ov.spec->field, A, sp, R + "frac_",
                              "(" + R + "off_ / c.scale)");
        // What it goes back to is kept as a .dil's real, a double, and the
        // item's own field is a float: said, or every state changing a length
        // or a number its element never wrote was a C4244 in the app's build.
        const bool narrow = ov.spec->type == TypeKind::Real && !ov_family(ov);
        if (ov.spec->length)
            return value_write(f, A, sp, (narrow ? "(float)(" : "(") + R + " / c.scale)", true);
        return value_write(f, A, sp, narrow ? "(float)(" + R + ")" : R, false);
    }

    // What a property a state changes goes back to when its own binding is not
    // the answer: the value it was built with, or what a handler wrote since.
    std::string rest_write(const Info& info, const StateOverride& ov, const std::string& sp, const Ek& k) const
    {
        const int       i  = (int)(&ov - info.overrides.data());
        const AnimInfo* an = ov.anim >= 0 ? &info.anims[(size_t)ov.anim] : nullptr;
        return rest_write_named(ov, std::string(k.out()) + "dil_rest" + std::to_string(i) + "_", an, sp, k);
    }

    // A component's or an instance's property, from C++ for its value.
    std::string ov_put_code(const Info& info, const StateOverride& o, const std::string& val,
                            const AnimInfo* an, const std::string& sp, const Ek& k) const
    {
        const std::string out = k.out();
        const std::string A   = an ? out + an->var : std::string();
        if (o.inst)
        {
            const std::string on = k.of(o.elem) + o.elem->var + ".set_" + o.inst->name;
            if (!an)
                return on + "(" + val + ");";
            return "{ " + A + ".to(" + val + ", " + sp + "); " + on + "(" + A + ".value()); }";
        }
        const PropDecl&   p = *o.prop;
        const std::string T = cxx_type(p.type);
        std::string s = an ? "{ " + A + ".to(" + val + ", " + sp + "); const " + T + " dil_n_ = " + A + ".value(); "
                           : "{ const " + T + " dil_n_ = " + val + "; ";
        s += "if (" + out + p.name + "_ != dil_n_) { " + out + p.name + "_ = dil_n_;";
        if (changed_handler(info, &p))
            s += " " + out + "changed_.set(" + info.comp->name + "_g::" +
                 slot_id(info.slots[(size_t)p.slot]) + ");";
        return s + " } }";
    }

    std::string ov_put_expr(const Info& info, const StateOverride& o, const Expr& v, const AnimInfo* an,
                            const std::string& sp, const Ek& k) const
    {
        if (o.spec)
            return write_value(o.spec, *o.elem, v, an, sp, k);
        return ov_put_code(info, o, ex(v, k.plain()), an, sp, k);
    }

    std::string ov_put_stored(const Info& info, const StateOverride& o, const std::string& R,
                              const AnimInfo* an, const std::string& sp, const Ek& k) const
    {
        if (o.spec)
            return rest_write_named(o, R, an, sp, k);
        return ov_put_code(info, o, R, an, sp, k);
    }

    // What the property says itself: its own binding.
    static const Expr* ov_own(const StateOverride& o)
    {
        if (o.prop)
            return o.prop->init.get();
        const Assignment* own = nullptr;
        for (const Assignment& a : o.elem->props)
        {
            if (o.inst ? a.inst_prop == o.inst
                       : (a.spec && same_field(*a.spec, *o.spec)))
                own = &a;
        }
        return own ? own->value.get() : nullptr;
    }

    // Whether the override remembers that its own binding lost: a state's
    // value outlived it, or a handler wrote an instance's property.
    static bool kept_member(const StateOverride& o)
    {
        return o.rest_bound && (o.leave_keep || o.inst != nullptr);
    }

    // Where a ParentChange keeps an item: its place on the screen, in the new
    // parent's terms, px.
    std::string keep_code(const StateChange& ch, const Element& target, const Ek& k) const
    {
        const std::string it   = element_item(target, k.of(&target));
        const std::string np   = k.of(ch.keep_parent) + ch.keep_parent->var;
        const char* const axis = ch.keep == 'x' ? "x" : "y";
        return "(" + it + ".frame." + axis + " - " + np + ".child_origin()." + axis + ")";
    }

    static std::string snap_name(const std::string& out, int i, const StateDecl* st)
    {
        return out + "dil_snap" + std::to_string(i) + "_" + st->name + "_";
    }

    // The states' slot for one property: the active state's value, or what the
    // property says itself.
    std::string override_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const int            i   = s.state_ov;
        const StateOverride& ov  = info.overrides[(size_t)i];
        const StateMachine&  m   = info.machines[(size_t)ov.machine];
        const std::string    out = k.out();
        const std::string    M   = out + m.prefix;
        const std::string    V   = out + m.prop->name + "_";
        const std::string    en  = m.enum_name;
        const std::string    I   = std::to_string(i);
        const std::string    g   = info.comp->name + "_g";
        const AnimInfo*      an  = ov.anim >= 0 ? &info.anims[(size_t)ov.anim] : nullptr;
        const std::string    sp  = an ? spec_of(*an, ov.anim, out) : std::string();
        const std::string    R   = out + "dil_rest" + I + "_";

        std::string r = "{ ";

        // Once per state change: a value that outlives the state it was set in
        // becomes what the property goes back to, and a value worked out on
        // entry is worked out.
        if (ov.snapshot || ov.leave_keep)
        {
            r += "if (" + M + "_moved_ && " + out + "dil_seen" + I + "_ != " + M + "_serial_) { " +
                 out + "dil_seen" + I + "_ = " + M + "_serial_; ";
            if (ov.leave_keep)
            {
                r += "switch (" + M + "_from_) { ";
                for (const auto& pv : ov.values)
                {
                    if (pv.second->restore)
                        continue;
                    r += "case " + en + "::" + pv.first->name + ": ";
                    r += (pv.second->expl || pv.second->keep) ? ov_copy(ov, snap_name(out, i, pv.first), R)
                                                              : ov_assign(ov, R, *pv.second->value, k);
                    if (kept_member(ov))
                        r += out + "dil_kept" + I + "_ = true; ";
                    r += "break; ";
                }
                r += "default: break; } ";
            }
            if (ov.snapshot)
            {
                r += "switch (" + V + ") { ";
                for (const auto& pv : ov.values)
                {
                    if (!pv.second->expl && !pv.second->keep)
                        continue;
                    r += "case " + en + "::" + pv.first->name + ": ";
                    if (pv.second->keep)
                        r += snap_name(out, i, pv.first) + " = " + keep_code(*pv.second, *ov.elem, k) + "; ";
                    else
                        r += ov_assign(ov, snap_name(out, i, pv.first), *pv.second->value, k);
                    r += "break; ";
                }
                r += "default: break; } ";
            }
            r += "} ";
        }

        // Held back by a transition's PropertyAction: written aside, and the
        // property left as it was until the action lets it go.
        const std::string f = ov.spec ? element_item(*ov.elem, k.of(ov.elem)) + "." + ov.spec->field
                                      : std::string();
        if (ov.deferred)
        {
            if (ov_size(ov))
                r += "const dil::SizeMode dil_om_ = " + f + "_mode; const float dil_of_ = " + f +
                     "_frac; const float dil_oo_ = " + f + "_off; ";
            else
                r += "const " + ov_cxx(ov) + " dil_old_ = " + f + "; ";
        }

        r += "switch (" + V + ") { ";
        for (const auto& pv : ov.values)
        {
            r += "case " + en + "::" + pv.first->name + ": ";
            r += (pv.second->expl || pv.second->keep)
                     ? ov_put_stored(info, ov, snap_name(out, i, pv.first), an, sp, k)
                     : ov_put_expr(info, ov, *pv.second->value, an, sp, k);
            r += " break; ";
        }
        r += "default: ";
        const Expr* const own = ov_own(ov);
        if (ov.rest_bound && own)
        {
            const std::string bound = ov_put_expr(info, ov, *own, an, sp, k);
            std::string cond;
            if (ov.spec && ov.own_slot >= 0 && info.slots[(size_t)ov.own_slot].breakable)
                cond = out + "broken_.test(" + g + "::" + slot_id(info.slots[(size_t)ov.own_slot]) + ")";
            if (kept_member(ov))
                cond += (cond.empty() ? "" : " || ") + out + "dil_kept" + I + "_";
            r += cond.empty() ? bound
                              : "if (" + cond + ") { " + ov_put_stored(info, ov, R, an, sp, k) +
                                " } else { " + bound + " }";
        }
        else
        {
            r += ov_put_stored(info, ov, R, an, sp, k);
        }
        r += " break; } ";

        if (ov.deferred)
        {
            const std::string P = out + "dil_pend" + I + "_";
            r += "if (" + out + "dil_defer" + I + "_) { ";
            if (ov_size(ov))
                r += P + "mode_ = " + f + "_mode; " + P + "frac_ = " + f + "_frac; " + P + "off_ = " + f +
                     "_off; " + f + "_mode = dil_om_; " + f + "_frac = dil_of_; " + f + "_off = dil_oo_; ";
            else
                r += P + " = " + f + "; " + f + " = dil_old_; ";
            r += "} ";
        }
        return r + "}";
    }

    // `state`: recomputed like any derived property. A change remembers where
    // it came from, picks a transition and starts it, and has the new state's
    // scripts run.
    std::string state_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const int           mi = machine_of_prop(info, s.prop);
        const StateMachine& m  = info.machines[(size_t)mi];
        const std::string   g  = info.comp->name + "_g";
        const std::string   M  = std::string(k.out()) + m.prefix;
        const std::string   V  = std::string(k.out()) + s.prop->name + "_";
        const std::string   MI = std::to_string(mi);

        std::string r = "{ const " + cxx_type(s.prop->type) + " dil_v_ = " + ex(*s.prop->init, k) +
                        "; if (" + V + " != dil_v_) { ";
        if (m.track)
            r += M + "_from_ = " + V + "; " + M + "_moved_ = true; ++" + M + "_serial_; ";
        if (!m.trans.empty())
        {
            if (machine_defers(info, mi))
                r += "dil_undefer" + MI + "_(); ";
            r += "if (" + M + "_trans_ >= 0) dil_trans" + MI + "_(" + M + "_trans_)->stop(); " +
                 M + "_trans_ = -1; ";
            r += "if (dil_settled_) { bool dil_rev_ = false; " + M + "_trans_ = dil_pick" + MI + "_(" + V +
                 ", dil_v_, dil_rev_); if (" + M + "_trans_ >= 0) { ";
            if (machine_defers(info, mi))
            {
                r += "switch (" + M + "_trans_) { ";
                for (size_t li = 0; li < m.trans.size(); ++li)
                {
                    const TransInfo& t = info.trans[(size_t)m.trans[li]];
                    if (t.deferred.empty())
                        continue;
                    r += "case " + std::to_string(li) + ": ";
                    for (int oi : t.deferred)
                        r += "dil_defer" + std::to_string(oi) + "_ = true; ";
                    r += "break; ";
                }
                r += "default: break; } ";
            }
            r += "dil_trans" + MI + "_(" + M + "_trans_)->run(dil_rev_); } } ";
        }
        if (m.scripts)
            r += M + "_enter_ = true; ";
        r += V + " = dil_v_;";
        if (changed_handler(info, s.prop))
            r += " changed_.set(" + g + "::" + slot_id(s) + ");";
        r += " } }";
        return r;
    }

    // A handler writing a property a state changes: it lands in what the
    // property goes back to, and the states' slot decides what shows.
    void override_write(std::ostringstream& o, const std::string& in, const Info& info,
                        const StateOverride& ov, const Expr& v, const Ek& k) const
    {
        const int         i = (int)(&ov - info.overrides.data());
        const std::string R = std::string(k.out()) + "dil_rest" + std::to_string(i) + "_";
        const std::string g = info.comp->name + "_g";
        o << in << ov_assign(ov, R, v, k) << "\n";
        if (ov.spec && ov.own_slot >= 0 && info.slots[(size_t)ov.own_slot].breakable)
            o << in << k.out() << "broken_.set(" << g << "::"
              << slot_id(info.slots[(size_t)ov.own_slot]) << ");\n";
        if (kept_member(ov))
            o << in << k.out() << "dil_kept" << i << "_ = true;\n";
        o << in << k.out() << "dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
          << slot_id(info.slots[(size_t)ov.slot]) << "]);\n";
    }

    // AnchorChanges: the seven edges each state gives the element, and its own.
    std::string anchor_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const AnchorOverride& ao = info.anchor_ovs[(size_t)s.anchor_ov];
        const StateMachine&   m  = info.machines[(size_t)ao.machine];
        const Element&        e  = *ao.elem;
        const std::string     A  = k.of(&e) + e.var + "anchors_";
        auto edges = [&](const Element::AnchorEdge* set) {
            static const char* const kEdges[] = { "left", "right", "hcenter", "top", "bottom",
                                                  "vcenter", "baseline" };
            std::string r;
            for (int i = 0; i < 7; ++i)
            {
                const Element::AnchorEdge& ae = set[i];
                // An edge chosen while running is its binding's or its
                // handler's, unless this state names a line for it.
                if (e.anchor_dyn[i] && !ae.target)
                    continue;
                r += A + "." + kEdges[i] + " = " +
                     (ae.target ? "dil::AnchorRef{ &" + element_item(*ae.target, k.of(ae.target)) +
                                      ", dil::AnchorLine::" + anchor_line(ae.line) + " }"
                                : std::string("dil::AnchorRef{}")) +
                     "; ";
            }
            return r;
        };
        std::string r = "{ switch (" + std::string(k.out()) + m.prop->name + "_) { ";
        for (const auto& set : ao.sets)
            r += "case " + m.enum_name + "::" + set.first->name + ": " + edges(set.second.data()) + "break; ";
        r += "default: " + edges(e.anchor) + "break; } }";
        return r;
    }

    // ParentChange: the container each state puts the element in, and its own.
    std::string parent_stmt(const Info& info, const Slot& s, const Ek& k) const
    {
        const ParentOverride& po = info.parent_ovs[(size_t)s.parent_ov];
        const StateMachine&   m  = info.machines[(size_t)po.machine];
        const Element&        e  = *po.elem;
        const std::string     it = "&" + element_item(e, k.of(&e));
        std::string r = "{ dil::ItemContainer* dil_to_ = nullptr; int dil_at_ = -1; switch (" +
                        std::string(k.out()) + m.prop->name + "_) { ";
        for (const auto& pp : po.parents)
            r += "case " + m.enum_name + "::" + pp.first->name + ": dil_to_ = &" + k.of(pp.second) +
                 pp.second->var + "; break; ";
        r += "default: dil_to_ = &" + k.of(e.parent) + e.parent->var + "; dil_at_ = " +
             std::to_string(e.home_index) + "; break; } ";

        // An x or a y a transition moves: its follower is in the old parent's
        // terms until it is told the difference.
        std::vector<const StateOverride*> xy;
        for (const StateOverride& ov : info.overrides)
            if (ov.elem == &e && ov.spec && !ov.inst && ov.anim >= 0 &&
                (std::string(ov.spec->name) == "x" || std::string(ov.spec->name) == "y"))
                xy.push_back(&ov);
        if (!xy.empty())
            r += "dil::ItemContainer* dil_was_ = dil::transit_home(" + it + "); if (!dil_was_) dil_was_ = "
                 "static_cast<dil::ItemContainer*>((" + it + ")->parent); ";

        // Through a ParentAnimation's `via`, while the transition that has one runs.
        if (!po.routes.empty())
        {
            const std::string M = std::string(k.out()) + m.prefix;
            r += "dil::transit_drop(" + it + "); bool dil_routed_ = false; switch (" + M + "_trans_) { ";
            for (const auto& rt : po.routes)
                r += "case " + std::to_string(rt.first) + ": dil_routed_ = " + k.of(rt.second) +
                     rt.second->var + ".route(" + it + ", dil_to_, dil_at_); break; ";
            r += "default: break; } if (!dil_routed_) dil::move_item(" + it + ", dil_to_, dil_at_); ";
        }
        else
        {
            r += "dil::move_item(" + it + ", dil_to_, dil_at_); ";
        }

        if (!xy.empty())
        {
            r += "if (dil_was_ && dil_was_ != dil_to_) { const dil::Vec2 dil_d_ = dil_was_->child_origin() - dil_to_->child_origin(); ";
            for (const StateOverride* ov : xy)
            {
                const std::string A    = std::string(k.out()) + info.anims[(size_t)ov->anim].var;
                const std::string axis = ov->spec->name;
                r += A + ".shift(dil_d_." + axis + " / c.scale); " + element_item(e, k.of(&e)) + "." + axis +
                     " = " + A + ".current() * c.scale; ";
            }
            r += "} ";
        }
        return r + "}";
    }

    void anim_members(std::ostringstream& o, const Info& info) const
    {
        for (const Element* e : info.elements)
            if (e->motion_slot >= 0)
                o << "    dil::ViewTransitioner " << e->var << "vt_;   // "
                  << (e->id.empty() ? e->kind : e->id) << "'s add, move and populate\n";

        bool any = false;
        for (const AnimInfo& a : info.anims)
        {
            if (a.elem && a.elem->owning_repeat)
                continue;
            if (!any)
                o << "\n    // animations: each animated property, on its way to where it was last told\n";
            any = true;
            o << "    " << anim_type(a) << " " << a.var << ";\n";
        }
        for (size_t i = 0; i < info.anims.size(); ++i)
            if (spec_is_dynamic(info.anims[i]))
                o << "    dil::AnimSpec dil_spec" << i << "_() const;   // "
                  << anim_label(info.anims[i]) << ", when it depends on the moment\n";

        if (!info.overrides.empty())
            o << "\n    // what each property a state changes goes back to, and what it keeps\n";
        for (size_t i = 0; i < info.overrides.size(); ++i)
        {
            const StateOverride& ov = info.overrides[i];
            const std::string    I  = std::to_string(i);
            o << ov_storage(ov, "dil_rest" + I + "_");
            if (ov.snapshot)
                for (const auto& pv : ov.values)
                    if (pv.second->expl || pv.second->keep)
                        o << ov_storage(ov, snap_name("", (int)i, pv.first));
            if (ov.snapshot || ov.leave_keep)
                o << "    unsigned dil_seen" << I << "_ = 0;   // the state change it last looked at\n";
            if (kept_member(ov))
                o << "    bool dil_kept" << I << "_ = false;   // its own binding lost for good\n";
            if (ov.deferred)
                o << "    bool dil_defer" << I << "_ = false;   // a transition holds its value back\n"
                  << ov_storage(ov, "dil_pend" + I + "_");
        }

        for (const StateMachine& m : info.machines)
        {
            const std::string& E = m.enum_name;
            o << "\n    // " << (m.prop ? m.prop->name : std::string("state")) << "\n"
              << "    " << E << " " << m.prefix << "_set_ = " << E << "::base;   // what a handler last assigned\n";
            if (m.track)
                o << "    " << E << " " << m.prefix << "_from_ = " << E << "::base;\n"
                     "    bool " << m.prefix << "_moved_ = false;   // it changed this frame\n"
                     "    unsigned " << m.prefix << "_serial_ = 0;   // one for each change\n";
            if (!m.trans.empty())
                o << "    int " << m.prefix << "_trans_ = -1;   // the transition the last change started\n";
            if (m.scripts)
                o << "    bool " << m.prefix << "_enter_ = false;   // a state was entered: its scripts are due\n";
        }
    }

    // Where each animation starts. One whose property a binding, a Binding or
    // a state writes starts at that first value, which to() takes as a jump;
    // every other starts where its property is, so the first change after
    // construction animates.
    void anim_seeds(std::ostringstream& o, const Info& info, const Element* rep) const
    {
        for (const AnimInfo& a : info.anims)
        {
            // An instance's property its holder animates, and no binding
            // here gives it a first value: from where the instance has it.
            if (a.inst && a.ov < 0 && (a.own || a.behavior) && a.elem->owning_repeat == rep)
            {
                bool bound = false;
                for (const Assignment& x : a.elem->props)
                    bound = bound || (x.inst_prop == a.inst && x.value && x.slot >= 0);
                if (!bound)
                    o << "    " << a.var << ".set(" << a.elem->var << "." << a.inst->name << "());\n";
                continue;
            }
            if (a.ov >= 0 || a.inst)
                continue;
            if (a.prop)
            {
                if (rep || info.slots[(size_t)a.prop->slot].derived)
                    continue;
                o << "    " << a.var << ".set(" << a.prop->name << "_);\n";
                continue;
            }
            if (a.elem->owning_repeat != rep || binding_slot(info, a.elem, a.spec) >= 0)
                continue;
            bool bound = false;
            for (const Assignment& x : a.elem->props)
                if (x.spec && same_field(*x.spec, *a.spec) && x.value && x.slot >= 0 &&
                    !info.slots[(size_t)x.slot].source)
                    bound = true;
            if (bound)
                continue;
            const std::string f = element_item(*a.elem, "") + "." + a.spec->field;
            if (a.spec->sink == Sink::Size)
                o << "    " << a.var << ".set(" << f << "_frac, " << f << "_off);\n";
            else
                o << "    " << a.var << ".set(" << f << ");\n";
        }
    }

    void rest_captures(std::ostringstream& o, const Info& info) const
    {
        for (size_t i = 0; i < info.overrides.size(); ++i)
        {
            const StateOverride& ov = info.overrides[i];
            const std::string    R  = "dil_rest" + std::to_string(i) + "_";
            if (ov.prop)
            {
                if (!ov.rest_bound)
                    o << "    " << R << " = " << ov.prop->name << "_;\n";
                continue;
            }
            if (ov.inst)
            {
                if (!ov.rest_bound)
                    o << "    " << R << " = " << ov.elem->var << "." << ov.inst->name << "();\n";
                continue;
            }
            const std::string f = element_item(*ov.elem, "") + "." + ov.spec->field;
            if (ov.spec->sink == Sink::Size)
                o << "    " << R << "mode_ = " << f << "_mode;\n"
                     "    " << R << "frac_ = " << f << "_frac;\n"
                     "    " << R << "off_  = " << f << "_off;\n";
            else
                o << "    " << R << " = " << f << ";\n";
        }
        for (const StateMachine& m : info.machines)
            for (const std::string& n : m.initial)
                o << "    " << m.prefix << "_set_ = " << m.enum_name << "::" << n
                  << ";   // `state: \"" << n << "\"`\n";
    }

    // Advances what this component, or one copy of a repeated block, is
    // animating: writes where each got to and dirties what reads it.
    void step_def(std::ostringstream& o, const Info& info, const std::string& cls, const Element* rep,
                  const std::vector<const Element*>& nested) const
    {
        const std::string g = info.comp->name + "_g";
        o << "\nbool " << cls << "::dil_step_anims_(const dil::Ctx& c)\n{\n"
             "    (void)c;   // a ListView's transitions are all there may be, and it steps those\n"
             "    bool dil_moved_ = false;\n";
        if (!rep)
            for (const StateMachine& m : info.machines)
                if (m.track)
                    o << "    " << m.prefix << "_moved_ = false;   // a state change belongs to its frame\n";

        // The animation elements, each at the top of its group, once the
        // component has computed its bindings: before then `from` and `to` are
        // not what the .dil says. First, since a transition among them moves
        // the followers below.
        for (const Element* e : info.elements)
            if (anim_top(*e) && (rep ? e->owning_repeat == rep : !e->owning_repeat))
                o << "    if (" << e->var << ".tick(c.dt, dil_settled_))   // "
                  << (e->id.empty() ? e->kind : e->id) << "\n        dil_moved_ = true;\n";

        // An AnchorAnimation moving something lays the screen out again, by
        // dirtying the anchors it moves.
        if (!rep)
            for (const Element* e : info.elements)
            {
                if (e->kind != "AnchorAnimation" || e->pseudo || e->owning_repeat)
                    continue;
                o << "    if (" << e->var << ".take_layout())   // " << (e->id.empty() ? e->kind : e->id)
                  << "\n    {\n";
                for (const Element* it : e->anim_items)
                    for (const AnchorOverride& ao : info.anchor_ovs)
                        if (ao.elem == it && ao.slot >= 0)
                            o << "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                              << slot_id(info.slots[(size_t)ao.slot]) << "]);\n";
                o << "        dil_moved_ = true;\n    }\n";
            }

        // A positioner's children on their way into place. A ListView moves its
        // own on.
        if (!rep)
            for (const Element* e : info.elements)
                if (e->motion_slot >= 0 && !is_view_kind(e->kind))
                    o << "    if (" << e->var << "vt_.step(c.dt))   // "
                      << (e->id.empty() ? e->kind : e->id) << "'s transitions\n    {\n"
                         "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                      << slot_id(info.slots[(size_t)e->motion_slot]) << "]);\n"
                         "        dil::rearrange(&" << element_item(*e, "") << ");   // places them on the way\n"
                         "        dil_moved_ = true;\n    }\n";

        // A transition that has ended lets go of what it held.
        if (!rep)
            for (size_t mi = 0; mi < info.machines.size(); ++mi)
            {
                const StateMachine& m = info.machines[mi];
                if (m.trans.empty())
                    continue;
                o << "    if (" << m.prefix << "_trans_ >= 0 && !dil_trans" << mi << "_(" << m.prefix
                  << "_trans_)->running())\n    {\n";
                if (machine_defers(info, (int)mi))
                    o << "        dil_undefer" << mi << "_();\n";
                o << "        " << m.prefix << "_trans_ = -1;\n    }\n";
            }

        for (const AnimInfo& a : info.anims)
        {
            if (a.prop ? rep != nullptr : a.elem->owning_repeat != rep)
                continue;
            o << "    if (" << a.var << ".step(c.dt))   // " << anim_label(a) << "\n    {\n";
            if (a.prop)
            {
                o << "        " << a.prop->name << "_ = " << a.var << ".value();\n";
            }
            else if (a.inst)
            {
                o << "        " << a.elem->var << ".set_" << a.inst->name << "(" << a.var << ".value());\n";
            }
            else
            {
                const std::string f = element_item(*a.elem, "") + "." + a.spec->field;
                if (a.spec->sink == Sink::Size)
                    o << "        " << f << "_frac = " << a.var << ".frac();\n"
                         "        " << f << "_off  = " << a.var << ".off() * c.scale;\n";
                else if (a.spec->length)
                    o << "        " << f << " = " << a.var << ".value() * c.scale;\n";
                else
                    o << "        " << f << " = " << a.var << ".value();\n";
                if (a.spec->geometry)
                    o << "        dil::relayout(&" << element_item(*a.elem, "") << ");\n";
                else
                    o << "        " << paint_mark(a.elem, "") << "   // drawn (P1)\n";
            }
            const int slot = anim_slot(info, a);
            if (slot >= 0)
            {
                const Slot& s = info.slots[(size_t)slot];
                o << "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::" << slot_id(s) << "]);\n";
                if (a.prop && a.ov < 0 && changed_handler(info, a.prop))
                    o << "        changed_.set(" << g << "::" << slot_id(s) << ");\n";
                if (a.prop && a.ov >= 0 && changed_handler(info, a.prop))
                    o << "        changed_.set(" << g << "::" << slot_id(info.slots[(size_t)a.prop->slot])
                      << ");\n";
            }
            else if (a.spec && a.spec->geometry)
            {
                o << "        layout_dirty_ = true;\n";
            }
            o << "        dil_moved_ = true;\n    }\n";
        }

        each_copy(o, info, rep, "if (dil_r_->dil_step_anims_(c))\n            dil_moved_ = true;", true);
        for (const Element* e : nested)
        {
            if (!rep && e->owning_repeat)
                continue;
            if (e->instance_of && e->instance_of->has_anim)
                o << "    if (" << e->var << ".dil_step_anims_(c))\n        dil_moved_ = true;\n";
        }
        o << "    return dil_moved_;\n}\n";
    }

    void spec_defs(std::ostringstream& o, const Info& info) const
    {
        const Component& c = *info.comp;
        for (size_t i = 0; i < info.anims.size(); ++i)
        {
            const AnimInfo& a = info.anims[i];
            if (!spec_is_dynamic(a))
                continue;
            o << "\n// " << anim_label(a) << ": how a change moves it depends on the moment -- a\n"
                 "// transition holding it, its Behavior switched off, or a state's in and out.\n"
                 "dil::AnimSpec " << c.name << "::dil_spec" << i << "_() const\n{\n";

            if (!a.held_by.empty())
            {
                const int           mi = info.trans[(size_t)a.held_by[0]].machine;
                const StateMachine& m  = info.machines[(size_t)mi];
                o << "    if (" << m.prefix << "_moved_)\n    {\n"
                     "        switch (" << m.prefix << "_trans_)\n        {\n";
                for (int ti : a.held_by)
                    o << "        case " << local_trans(info, ti) << ":\n";
                o << "            return dil::AnimSpec::hold(dil_trans" << mi << "_(" << m.prefix
                  << "_trans_));\n"
                     "        default:\n            break;\n        }\n    }\n";
            }
            if (behavior_switch(a))
                o << "    if (!" << a.behavior->var << ".enabled)\n        return dil::AnimSpec{};\n";
            if (!a.ins.empty() || !a.outs.empty())
            {
                const StateMachine& m  = info.machines[(size_t)machine_of_prop(info, info.state_prop)];
                const std::string   en = m.enum_name;
                o << "    if (" << m.prefix << "_moved_)\n    {\n";
                if (!a.ins.empty())
                {
                    o << "        switch (" << m.prop->name << "_)\n        {\n";
                    for (const auto& pa : a.ins)
                        o << "        case " << en << "::" << pa.first->name << ": return "
                          << spec_cxx(pa.second) << ";\n";
                    o << "        default: break;\n        }\n";
                }
                if (!a.outs.empty())
                {
                    o << "        switch (" << m.prefix << "_from_)\n        {\n";
                    for (const auto& pa : a.outs)
                        o << "        case " << en << "::" << pa.first->name << ": return "
                          << spec_cxx(pa.second) << ";\n";
                    o << "        default: break;\n        }\n";
                }
                o << "    }\n";
            }
            o << "    return " << own_spec(a) << ";\n}\n";
        }
    }

    // Each machine's transitions: which one a change runs, and the ones a
    // PropertyAction holds values back for.
    void machine_defs(std::ostringstream& o, const Info& info) const
    {
        const Component&  c = *info.comp;
        const std::string g = c.name + "_g";
        for (size_t mi = 0; mi < info.machines.size(); ++mi)
        {
            const StateMachine& m = info.machines[mi];
            const std::string&  E = m.enum_name;
            if (!m.trans.empty())
            {
                o << "\ndil::Transition* " << c.name << "::dil_trans" << mi << "_(int dil_i_) const\n{\n"
                     "    switch (dil_i_)\n    {\n";
                for (size_t li = 0; li < m.trans.size(); ++li)
                    o << "    case " << li << ": return const_cast<dil::Transition*>(&"
                      << info.trans[(size_t)m.trans[li]].elem->var << ");\n";
                o << "    default: return nullptr;\n    }\n}\n";

                auto list = [](const std::vector<int>& v) {
                    std::string s = "{";
                    for (size_t k = 0; k < v.size(); ++k)
                        s += (k ? ", " : " ") + std::to_string(v[k]);
                    return s + (v.empty() ? "}" : " }");
                };

                o << "\n// Which transition a change from `dil_from_` to `dil_to_` runs, and whether\n"
                     "// backwards: the closest description of the change (dil::transition_fit), the\n"
                     "// first declared among equals.\n"
                     "int " << c.name << "::dil_pick" << mi << "_(" << E << " dil_from_, " << E
                  << " dil_to_, bool& dil_rev_) const\n{\n"
                     "    int dil_best_ = -1;\n    int dil_fit_  = -1;\n    dil_rev_ = false;\n";
                for (size_t li = 0; li < m.trans.size(); ++li)
                {
                    const TransInfo&  t   = info.trans[(size_t)m.trans[li]];
                    const std::string var = t.elem->var;
                    // A reversible transition also describes the opposite change,
                    // with its ends swapped; "*" to "*" reads the same both ways.
                    for (int dir = 0; dir < 2; ++dir)
                    {
                        if (dir == 1 && t.from_any && t.to_any)
                            break;
                        const std::vector<int>& av = dir ? t.to : t.from;
                        const std::vector<int>& bv = dir ? t.from : t.to;
                        const bool aany = dir ? t.to_any : t.from_any;
                        const bool bany = dir ? t.from_any : t.to_any;
                        o << "    {   // " << (t.elem->id.empty() ? std::string("transition ") +
                                                   std::to_string(li) : t.elem->id)
                          << (dir ? ", backwards\n" : "\n")
                          << "        const int dil_f_ = dil::transition_fit((int)dil_from_, " << list(av) << ", "
                          << (aany ? "true" : "false") << ",\n"
                             "                                             (int)dil_to_, " << list(bv) << ", "
                          << (bany ? "true" : "false") << ");\n"
                             "        if (dil_f_ > dil_fit_ && " << var << ".enabled"
                          << (dir ? " && " + var + ".reversible" : "") << ")\n        {\n"
                             "            dil_fit_  = dil_f_;\n"
                             "            dil_best_ = " << li << ";\n"
                             "            dil_rev_  = " << (dir ? "true" : "false") << ";\n        }\n    }\n";
                    }
                }
                o << "    return dil_best_;\n}\n";
            }

            if (!machine_defers(info, (int)mi))
                continue;
            o << "\n// What a transition held back, let go: its PropertyAction ran, or it\n"
                 "// ended without running it.\n"
                 "void " << c.name << "::dil_undefer" << mi << "_()\n{\n";
            for (size_t i = 0; i < info.overrides.size(); ++i)
            {
                const StateOverride& ov = info.overrides[i];
                if (ov.machine != (int)mi || !ov.deferred)
                    continue;
                o << "    if (dil_defer" << i << "_)\n    {\n" << defer_release(info, ov, "") << "    }\n";
            }
            o << "}\n";
        }
    }

    // The statements that let one held-back value go.
    std::string defer_release(const Info& info, const StateOverride& ov, const std::string& self) const
    {
        const int         i = (int)(&ov - info.overrides.data());
        const std::string I = std::to_string(i);
        const std::string g = info.comp->name + "_g";
        const std::string f = element_item(*ov.elem, self) + "." + ov.spec->field;
        const std::string P = self + "dil_pend" + I + "_";
        std::string r = "        " + self + "dil_defer" + I + "_ = false;\n";
        if (ov_size(ov))
            r += "        " + f + "_mode = " + P + "mode_;\n"
                 "        " + f + "_frac = " + P + "frac_;\n"
                 "        " + f + "_off  = " + P + "off_;\n";
        else
            r += "        " + f + " = " + P + ";\n";
        r += "        " + self + "dirty_.or_mask(" + g + "::kDF" + I + ");\n";
        if (ov.spec->geometry)
            r += "        " + self + "layout_dirty_ = true;\n"
                 "        dil::relayout(&" + element_item(*ov.elem, self) + ");\n";
        else
            r += "        " + paint_mark(ov.elem, self) + "   // drawn (P1)\n";
        return r;
    }

    //-------------------------------------------------------------------------
    // Animation elements
    //-------------------------------------------------------------------------

    static std::string anim_ref_label(const Element::AnimRef& r)
    {
        if (r.prop)
            return r.prop->name;
        if (r.ov >= 0)
            return r.name;
        return (r.elem->id.empty() ? r.elem->kind : r.elem->id) + "." + r.name;
    }

    // A ScriptAction's scriptName, or null.
    static const Expr* script_name(const Element& e)
    {
        for (const Assignment& a : e.props)
            if (a.name == "scriptName" && a.value && a.value->kind == ExprKind::StringLit)
                return a.value.get();
        return nullptr;
    }

    // The slots that write a property: its own binding, a state's slot, and a
    // Binding over it.
    static std::vector<int> anim_writers(const Info& info, const Element::AnimRef& r)
    {
        std::vector<int> w;
        if (r.prop)
        {
            w.push_back(r.prop->slot);
            return w;
        }
        if (!r.elem || !r.spec)
            return w;
        const std::string field = r.spec->field;
        for (const Assignment& a : r.elem->props)
            if (a.spec && a.slot >= 0 && field == a.spec->field)
                w.push_back(a.slot);
        for (const auto& st : r.elem->state_slots)
            if (field == st.first->field)
                w.push_back(st.second);
        for (const Slot& s : info.slots)
            if (s.is_bind && s.elem->bind_elem == r.elem && field == s.elem->bind_spec->field)
                w.push_back(s.index);
        return w;
    }

    static std::vector<uint64_t> anim_readers(const Info& info, const Element::AnimRef& r)
    {
        const std::vector<int> w = anim_writers(info, r);
        std::vector<uint64_t>  m((size_t)info.words, 0);
        for (int s : w)
            for (int k = 0; k < info.words; ++k)
                m[(size_t)k] |= info.masks[(size_t)s][(size_t)k];
        for (int s : w)
            m[(size_t)(s >> 6)] &= ~(1ull << (s & 63));
        return m;
    }

    // `val` -- in dp for a length, a dil::Color for a colour -- into what `r`
    // names, from a static function whose component is `self`.
    //
    // `fast`: a fast animation's writer in a fast frame (fast_anim()): what it
    // writes is an item's rotation, scale or opacity, and instead of marking
    // the item for repaint it tells dil::fast_touch() it moved.
    std::string anim_store(const Info& info, const Element& anim, size_t i,
                           const Element::AnimRef& r, const std::string& val, bool fast = false) const
    {
        const std::string g = info.comp->name + "_g";
        const std::string mask = "    self.dirty_.or_mask(" + g + "::kAW" + anim_id(anim, i) + ");\n";
        std::string s;

        if (r.inst)
            return "    self." + r.elem->var + ".set_" + r.inst->name + "(" + val + ");\n";

        if (r.prop)
        {
            const PropDecl& p = *r.prop;
            s += "    const " + cxx_type(p.type) + " n_ = " + val + ";\n";
            if (const AnimInfo* an = anim_of_prop(info, &p))
                s += "    self." + an->var + ".set(n_);\n";
            s += "    if (self." + p.name + "_ != n_)\n    {\n"
                 "        self." + p.name + "_ = n_;\n    " + mask;
            if (changed_handler(info, &p))
                s += "        self.changed_.set(" + g + "::" + slot_id(info.slots[(size_t)p.slot]) +
                     ");\n";
            s += "    }\n";
            // Read by a holder (dil::heard(), when it made this instance): what
            // reads it there runs only in a full frame, so one is asked for
            // (dilc review 2026-10-21, user's decision).
            if (fast)
                s += "    if (self.dil_heard_" + p.name + "_)\n        dil::want_next_frame();\n";
            // A fast frame runs the bindings drawn from it here: no flush runs.
            std::vector<const Slot*> readers;
            if (fast && fast_readers(info, p, readers))
                for (const Slot* rs : readers)
                {
                    const std::string stmt = slot_stmt_in(*rs, Ek{ "self." }, info);
                    if (!stmt.empty())
                        s += "    " + stmt + "\n";
                    s += "    dil::fast_touch(&" + element_item(fast_owner(*rs->elem), "self.") + ");\n";
                }
            return s;
        }

        const Element&    t    = *r.elem;
        const std::string item = element_item(t, "self.");
        const std::string f    = item + "." + r.spec->field;
        const AnimInfo*   an   = anim_of(info, &t, r.spec);
        if (r.spec->sink == Sink::Size)
        {
            s += "    const float d_ = " + val + ";\n"
                 "    " + f + "_mode = dil::SizeMode::Affine;\n"
                 "    " + f + "_frac = 0.0f;\n"
                 "    " + f + "_off  = d_ * c.scale;\n";
            if (an)
                s += "    self." + an->var + ".set(0.0f, d_);\n";
        }
        else if (r.spec->sink == Sink::Accessor)
        {
            const std::string get = r.spec->field;
            s += "    " + item + ".set_" + get.substr(0, get.size() - 2) + "(" + val + ");\n";
        }
        else
        {
            // The item's own field: a float, as the animation's value is.
            const std::string T = r.spec->type == TypeKind::Real ? std::string("float")
                                                                 : cxx_type(Type(r.spec->type));
            s += "    const " + T + " n_ = " + val + ";\n"
                 "    " + f + " = " + (r.spec->length ? "n_ * c.scale" : "n_") + ";\n";
            if (an)
                s += "    self." + an->var + ".set(n_);\n";
        }
        s += mask;
        if (fast)
            s += "    dil::fast_touch(&" + element_item(fast_owner(t), "self.") + ");\n";
        else if (r.spec->geometry)
            s += "    self.layout_dirty_ = true;\n"
                 "    dil::relayout(&" + item + ");\n";
        else
            s += "    " + paint_mark(&t, "self.") + "   // drawn (P1)\n";
        return s;
    }

    // An animation that does nothing but turn, scale or fade items, which
    // runs in fast frames ("Fast frames" in dil.h): a NumberAnimation or a
    // RotationAnimation -- an Animator is one -- that nothing holds (no group,
    // Behavior or Transition), every property it moves an item's rotation,
    // scale or opacity (the only Field specs of those names are an item's),
    // and none of them followed by a Behavior. `fields`, for
    // dil::Animation::set_fast: 1 rotation, 2 opacity, 4 scale (fast_field()).
    //
    // Or one hop away: the component's own number, every slot writing it
    // dirties being a binding of a plain item's rotation, scale or opacity
    // (`rotation: spin`) that no handler can break -- the fast writer then
    // runs those bindings itself (fast_readers()). The property has no
    // on<Prop>Changed and no Behavior. What reads it from outside the
    // component sees the new value at the next full frame.
    static uint8_t fast_field(const std::string& name)
    {
        return name == "opacity" ? 2 : name == "scale" ? 4 : 1;
    }

    // A `transform:` entry's own number -- a Translate's x or y, a Rotation's
    // angle, a Scale's xScale or yScale -- is drawn and never laid out, as an
    // item's rotation is: its bits as fast_field()'s (a Translate's and a
    // Rotation's 1, a Scale's 4), or 0 for anything else. `f` is the spec's
    // field or the name written.
    static uint8_t fast_step(const Element& e, const std::string& f)
    {
        if (!e.parent)
            return 0;
        if (e.kind == "Translate" && (f == "dx" || f == "dy" || f == "x" || f == "y"))
            return 1;
        if (e.kind == "Rotation" && f == "angle")
            return 1;
        if (e.kind == "Scale" && (f == "sx" || f == "sy" || f == "xScale" || f == "yScale"))
            return 4;
        return 0;
    }

    // What a fast frame moves for a write to `e`: the item, or for a
    // `transform:` entry the item it belongs to.
    static const Element& fast_owner(const Element& e)
    {
        return (e.kind == "Translate" || e.kind == "Rotation" || e.kind == "Scale") && e.parent ? *e.parent : e;
    }

    // The component's own properties a fast animation moves (one hop): what
    // a holder reading one tells it through dil::heard().
    std::vector<const PropDecl*> fast_props(const Info& info) const
    {
        std::vector<const PropDecl*> out;
        for (const Element* e : info.elements)
            if (fast_anim(info, *e))
                for (const Element::AnimRef& r : e->anim_props)
                    if (r.prop && std::find(out.begin(), out.end(), r.prop) == out.end())
                        out.push_back(r.prop);
        return out;
    }

    // A holder that reads one of them -- a binding, an on<Prop>Changed on the
    // instance -- runs that only in a full frame, which fast frames never ask
    // for: it says so as it makes the instance, and the fast writer then asks
    // for one (dilc review 2026-10-21, user's decision). Only a component with
    // such a property has this; dil::heard() is nothing for any other.
    // An alias of a property of an instance held here passes the notice on
    // to that instance, which may be the one whose fast animation moves it
    // -- through any number of aliases (dilc review 2026-10-21b #4, user's
    // decision: the middle forwards). dil::heard() is nothing for an
    // instance that has no such property.
    static std::vector<const PropDecl*> heard_aliases(const Info& info)
    {
        std::vector<const PropDecl*> out;
        if (!info.comp)
            return out;
        for (const PropDecl& p : info.comp->props)
            if (p.is_alias && p.alias_inst && p.alias_elem && p.alias_elem->instance_of &&
                !p.alias_elem->owning_repeat)
                out.push_back(&p);
        return out;
    }

    std::string fast_heard_decls(const Info& info) const
    {
        const std::vector<const PropDecl*> ps = fast_props(info);
        const std::vector<const PropDecl*> as = heard_aliases(info);
        if (ps.empty() && as.empty())
            return std::string();
        std::string s = "    // A holder reads these, which fast frames move (dil::heard()).\n"
                        "    void dil_heard_(const char* p_)\n    {\n"
                        "        const std::string n_(p_);\n";
        for (const PropDecl* p : ps)
            s += "        if (n_ == " + cxx_string(p->name) + ")\n            dil_heard_" + p->name +
                 "_ = true;\n";
        for (const PropDecl* p : as)
            s += "        if (n_ == " + cxx_string(p->name) + ")   // alias of " + p->alias_obj + "." +
                 p->alias_prop + "\n            dil::heard(" + p->alias_elem->var + ", " +
                 cxx_string(p->alias_inst->name) + ");\n";
        s += "    }\n";
        for (const PropDecl* p : ps)
            s += "    bool dil_heard_" + p->name + "_ = false;\n";
        return s;
    }

    bool fast_anim(const Info& info, const Element& e, uint8_t* fields = nullptr) const
    {
        if (e.kind != "NumberAnimation" && e.kind != "RotationAnimation")
            return false;
        if (!anim_top(e) || e.owning_repeat || e.in_transition || e.view_top || e.anim_props.empty())
            return false;
        uint8_t f = 0;
        for (const Element::AnimRef& r : e.anim_props)
        {
            if (r.view >= 0 || r.ov >= 0 || r.behavior || r.inst)
                return false;
            if (r.prop)
            {
                if ((r.type != 'r' && r.type != 'i') || anim_of_prop(info, r.prop) || changed_handler(info, r.prop))
                    return false;
                // Saved (`persist`) or linked (`<=>`): both are looked at in a
                // full frame only (dilc review 2026-10-21).
                if (r.prop->persist || r.prop->linked)
                    return false;
                std::vector<const Slot*> readers;
                if (!fast_readers(info, *r.prop, readers))
                    return false;
                for (const Slot* s : readers)
                {
                    const uint8_t step = fast_step(*s->elem, s->assign->name);
                    f |= step ? step : fast_field(s->assign->name);
                }
                continue;
            }
            if (!r.elem || !r.spec)
                return false;
            const std::string field = r.spec->field;
            const uint8_t     step  = fast_step(*r.elem, field);
            if (r.spec->sink != Sink::Field ||
                (!step && field != "rotation" && field != "scale" && field != "opacity"))
                return false;
            if (anim_of(info, r.elem, r.spec))
                return false;
            f |= step ? step : fast_field(field);
        }
        if (fields)
            *fields = f;
        return true;
    }

    // The slots writing `p` dirties, when every one is a binding of a plain
    // item's rotation, scale or opacity that no handler can break; false
    // otherwise, or when nothing is drawn from it.
    static bool fast_readers(const Info& info, const PropDecl& p, std::vector<const Slot*>& out)
    {
        if (p.slot < 0 || (size_t)p.slot >= info.masks.size())
            return false;
        const std::vector<uint64_t>& m = info.masks[(size_t)p.slot];
        for (size_t k = 0; k < info.slots.size(); ++k)
        {
            if ((int)k == p.slot || (k >> 6) >= m.size() || !((m[k >> 6] >> (k & 63)) & 1u))
                continue;
            const Slot& s = info.slots[k];
            if (!s.elem || !s.assign || s.elem->instance_of || s.elem->owning_repeat || s.elem->pseudo ||
                s.breakable || s.state_ov >= 0 || s.is_bind || s.geometry || s.is_prop || s.source)
                return false;
            const std::string& n = s.assign->name;
            if (!fast_step(*s.elem, n) && n != "rotation" && n != "scale" && n != "opacity")
                return false;
            if (std::find(s.deps.begin(), s.deps.end(), p.slot) == s.deps.end())
                return false;   // reached through another slot, which is not one of these
            out.push_back(&s);
        }
        return !out.empty();
    }

    // What `r` holds now, as floats: in dp for a length, premultiplied for a
    // colour.
    std::string anim_load(const Element::AnimRef& r) const
    {
        std::string v;
        if (r.prop)
            v = "self." + r.prop->name + "_";
        else if (r.inst)
            v = "self." + r.elem->var + "." + r.inst->name + "()";
        else if (r.spec->sink == Sink::Size)
            v = element_item(*r.elem, "self.") + ".frame." + r.spec->field + " / c.scale";
        // A Flickable's contentX/contentY are written through a move-to proxy
        // (content_x_to, dil_flick.h) that cannot be read: the position is.
        // (field is a const char*: compare the text, not the pointer.)
        else if (std::string(r.spec->field) == "content_x_to" || std::string(r.spec->field) == "content_y_to")
            v = element_item(*r.elem, "self.") + "." +
                (std::string(r.spec->field) == "content_x_to" ? "content_x()" : "content_y()") + " / c.scale";
        else if (r.spec->length)
            v = element_item(*r.elem, "self.") + "." + r.spec->field + " / c.scale";
        else
            v = element_item(*r.elem, "self.") + "." + r.spec->field;

        if (r.type == 'c')
            return "    dil::premul_split(" + v + ", v_);\n";
        // A uniform is a float; an int and a .dil's real (a double) are not.
        return "    v_[0] = (float)(" + v + ");\n";
    }

    void animation_defs(std::ostringstream& o, const Info& info) const
    {
        const std::string cls = info.comp->name;

        // A positioner's transitions: the values that read ViewTransition, set
        // for the item about to be played.
        for (const Element* pos : info.elements)
        {
            if (pos->motion_slot < 0 || !has_view_setup(info, *pos))
                continue;
            o << "\n// " << (pos->id.empty() ? pos->kind : pos->id)
              << "'s transitions: what reads ViewTransition, for one item.\n"
                 "void " << cls << "::dil_vts" << pos->index
              << "_(void* self_, const dil::ViewTransitionInfo& vt_)\n{\n"
                 "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                 "    (void)self;\n";
            for (const Element* e : info.elements)
            {
                if (view_owner(*e) != pos)
                    continue;
                for (const Assignment& a : e->props)
                    if (a.per_item && a.value && a.spec)
                        o << "    self." << e->var << "." << a.spec->field << " = "
                          << for_field(a.spec, *a.value, ex(*a.value, Ek{ "self.", false })) << ";\n";
            }
            o << "}\n";
        }
        for (const Element* e : info.elements)
        {
            if (!is_anim_elem(*e) || e->owning_repeat || e->pseudo)
                continue;
            const std::string name = e->id.empty() ? e->kind : e->id;

            if (e->kind == "ScriptAction" && e->in_transition && script_name(*e))
            {
                const std::string sn = script_name(*e)->text;
                const Element*    top = e;
                while (top->kind != "Transition")
                    top = top->parent;
                const StateMachine& m = info.machines[(size_t)top->parent->machine];
                o << "\n// " << name << ": runs the StateChangeScript named \"" << sn << "\" of the state\n"
                     "// being entered, where it sits in the transition.\n"
                     "void " << cls << "::dil_sa" << e->index << "_(void* self_)\n{\n"
                     "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                     "    switch (self." << m.prop->name << "_)\n    {\n";
                for (const StateDecl& st : m.owner->states)
                {
                    const StateScriptDecl* found = nullptr;
                    std::vector<const StateDecl*> line;
                    for (const StateDecl* x = &st; x; x = x->base)
                        line.insert(line.begin(), x);
                    for (const StateDecl* x : line)
                        for (const StateScriptDecl& sc : x->scripts)
                            if (!found && sc.name == sn)
                                found = &sc;
                    if (found)
                        o << "    case " << m.enum_name << "::" << st.name << ":\n"
                             "        h" << found->handler->index << "_(self_);\n        break;\n";
                }
                o << "    default:\n        break;\n    }\n}\n";
                continue;
            }

            if (e->kind == "PropertyAction")
            {
                const Assignment* value = assignment_of(*e, "value");
                o << "\n// " << name << ": sets what it names, when it runs.\n"
                     "void " << cls << "::dil_act" << e->index << "_(void* self_)\n{\n"
                     "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                     "    const dil::Ctx& c = *self.ctx_;\n    (void)c;\n";
                for (size_t i = 0; i < e->anim_props.size(); ++i)
                {
                    const Element::AnimRef& r = e->anim_props[i];
                    if (r.view >= 0)
                    {
                        if (value && value->value)
                            o << "    self." << view_owner(*e)->var << "vt_.set(" << r.view
                              << ", (float)(" << ex(*value->value, Ek{ "self.", false }) << "));\n";
                        continue;
                    }
                    if (r.ov >= 0)
                    {
                        const StateOverride& ov = info.overrides[(size_t)r.ov];
                        if (r.how == 'd')
                            o << "    if (self.dil_defer" << r.ov << "_)\n    {\n"
                              << defer_release(info, ov, "self.") << "    }\n";
                        else
                            o << "    dil::AnimTree::held_jump_cb(&self."
                              << info.anims[(size_t)ov.anim].var << ");\n";
                        continue;
                    }
                    if (!value || !value->value)
                        continue;
                    const bool length = r.spec && (r.spec->length || r.spec->sink == Sink::Size);
                    const std::string v = ex(*value->value, Ek{ "self.", length });
                    std::string body = anim_store(info, *e, i, r, v);
                    // Indented one more, in a block of its own per property.
                    std::string ind;
                    for (size_t at = 0; at < body.size();)
                    {
                        const size_t nl = body.find('\n', at);
                        ind += "    " + body.substr(at, nl - at + 1);
                        at = nl + 1;
                    }
                    o << "    {\n" << ind << "    }\n";
                }
                o << "}\n";
                continue;
            }

            if (e->kind != "NumberAnimation" && e->kind != "ColorAnimation" &&
                e->kind != "RotationAnimation" && e->kind != "SpringAnimation" &&
                e->kind != "SmoothedAnimation")
                continue;
            for (size_t i = 0; i < e->anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e->anim_props[i];
                if (r.view >= 0)
                    continue;   // it writes into the item's run, through the runtime's
                if (r.behavior)
                    continue;   // it writes into the Behavior's follower
                if (r.ov >= 0)
                {
                    // A property the states change: through its follower, which
                    // the transition holds.
                    const std::string A = "static_cast<" + cls + "*>(self_)->" +
                                          info.anims[(size_t)info.overrides[(size_t)r.ov].anim].var;
                    o << "\n// " << name << " moves " << anim_ref_label(r) << " in a transition.\n"
                         "void " << cls << "::dil_aw" << anim_id(*e, i)
                      << "(void* self_, const float* v_)\n{\n"
                         "    dil::AnimTree::held_write_cb(&" << A << ", v_);\n}\n"
                         "\nvoid " << cls << "::dil_ar" << anim_id(*e, i) << "(void* self_, float* v_)\n{\n"
                         "    dil::AnimTree::read_cb(&" << A << ", v_);\n}\n"
                         "\nbool " << cls << "::dil_at" << anim_id(*e, i) << "(void* self_, float* v_)\n{\n"
                         "    return dil::AnimTree::target_cb(&" << A << ", v_);\n}\n";
                    continue;
                }
                const std::string val = r.type == 'c' ? "dil::premul_join(v_)"
                                      : r.type == 'i' ? "dil::round_i(v_[0])"
                                                      : "v_[0]";
                o << "\n// " << name << " moves " << anim_ref_label(r) << ".\n"
                     "void " << cls << "::dil_aw" << anim_id(*e, i) << "(void* self_, const float* v_)\n{\n"
                     "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                     "    const dil::Ctx& c = *self.ctx_;\n    (void)c;\n"
                  << anim_store(info, *e, i, r, val) << "}\n"
                     "\nvoid " << cls << "::dil_ar" << anim_id(*e, i) << "(void* self_, float* v_)\n{\n"
                     "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                     "    const dil::Ctx& c = *self.ctx_;\n    (void)c;\n"
                  << anim_load(r) << "}\n";
                // In a fast frame ("Fast frames" in dil.h): the same write,
                // with no repaint mark, and the item told it moved.
                if (fast_anim(info, *e))
                    o << "\n// " << name << " moves " << anim_ref_label(r) << ", in a fast frame.\n"
                         "void " << cls << "::dil_fw" << anim_id(*e, i) << "(void* self_, const float* v_)\n{\n"
                         "    " << cls << "& self = *static_cast<" << cls << "*>(self_);\n"
                         "    const dil::Ctx& c = *self.ctx_;\n    (void)c;\n"
                      << anim_store(info, *e, i, r, val, true) << "}\n";
            }
        }
    }

    // In the constructor: an animation joins its group, learns what it moves,
    // and -- written `on` a property -- starts, as a value source does anywhere.
    void animation_wiring(std::ostringstream& o, const Info& info, const Element& e) const
    {
        const std::string cls = info.comp->name;

        // A Behavior: its property's follower is driven by the animation inside.
        if (e.attached_as == "behavior")
        {
            for (const AnimInfo& a : info.anims)
                if (a.behavior == &e && !e.children.empty())
                    o << "    " << a.var << ".bind(&" << e.children[0]->var << ");\n";
            return;
        }

        if (e.parent && is_anim_elem(*e.parent))
            o << "    " << e.parent->var << ".add(&" << e.var << ");\n";

        // A positioner's transition: the positioner plays it.
        if (e.view_role)
        {
            const Element&    pos  = *e.parent;
            const std::string vt   = pos.var + "vt_";
            const char r = e.view_role;
            const char* const kind = r == 'a' ? "Add" : r == 'm' ? "Move" : r == 'p' ? "Populate"
                                   : r == 'r' ? "Remove" : r == 'd' ? "Displaced"
                                   : r == 'A' ? "AddDisplaced" : r == 'R' ? "RemoveDisplaced"
                                              : "MoveDisplaced";
            if (pos.motion_slot >= 0)
            {
                o << "    " << vt << ".trans[dil::ViewTransitioner::" << kind << "] = &" << e.var << ";\n"
                     "    " << vt << ".moves[dil::ViewTransitioner::" << kind << "] = " << e.view_moves
                  << ";\n";
                // Once per positioner, with its first transition.
                bool first = true;
                for (const ElementPtr& ch : pos.children)
                {
                    if (ch.get() == &e)
                        break;
                    if (ch->view_role)
                        first = false;
                }
                if (first)
                {
                    o << "    " << pos.var << (is_view_kind(pos.kind) ? ".transitions = &" : ".hook = &")
                      << vt << ";\n";
                    if (has_view_setup(info, pos))
                        o << "    " << vt << ".setup     = &" << cls << "::dil_vts" << pos.index << "_;\n"
                             "    " << vt << ".setup_ctx = this;\n";
                }
            }
            return;
        }

        // An AnchorAnimation's and a ParentAnimation's items.
        if (e.kind == "AnchorAnimation" || e.kind == "ParentAnimation")
        {
            if (!e.anim_items.empty())
            {
                o << "    {\n        dil::Item* const dil_items_[] = {";
                for (size_t i = 0; i < e.anim_items.size(); ++i)
                    o << (i ? ", " : " ") << "&" << element_item(*e.anim_items[i], "");
                o << " };\n        " << e.var << ".set_items(dil_items_, " << e.anim_items.size() << ");\n    }\n";
            }
            if (e.via)
                o << "    " << e.var << ".via = &" << e.via->var << ";\n";
            return;
        }

        // Moving one of the item's five, in a positioner's transition.
        if (!e.anim_props.empty() && e.anim_props[0].view >= 0 && e.kind != "PropertyAction")
        {
            o << "    {\n        static const dil::AnimProp kProps[] = {\n";
            for (const Element::AnimRef& r : e.anim_props)
                o << "            dil::ViewTransitioner::props()[" << r.view << "],\n";
            o << "        };\n        " << e.var << ".set_props(kProps, " << e.anim_props.size() << ", &"
              << view_owner(e)->var << "vt_);\n    }\n";
            const Assignment* from = assignment_of(e, "from");
            const Assignment* to   = assignment_of(e, "to");
            if (from && from->value)
                o << "    " << e.var << ".has_from = true;\n";
            if (to && to->value)
                o << "    " << e.var << ".has_to = true;\n";
            return;
        }

        // Moving a Behavior's property: into its follower.
        if (!e.anim_props.empty() && e.anim_props[0].behavior)
        {
            const AnimInfo* follow = nullptr;
            for (const AnimInfo& a : info.anims)
                if (a.behavior == e.anim_props[0].behavior)
                    follow = &a;
            if (follow)
                o << "    {\n        static const dil::AnimProp kProps[] = {\n"
                     "            { &dil::AnimTree::write_cb, &dil::AnimTree::read_cb, "
                     "&dil::AnimTree::target_cb, " << anim_channels(*follow) << " },\n"
                     "        };\n        " << e.var << ".set_props(kProps, 1, &" << follow->var
                  << ");\n    }\n";
            const Assignment* from = assignment_of(e, "from");
            const Assignment* to   = assignment_of(e, "to");
            if (from && from->value)
                o << "    " << e.var << ".has_from = true;\n";
            if (to && to->value)
                o << "    " << e.var << ".has_to = true;\n";
            return;
        }

        if (e.kind == "PropertyAction")
        {
            o << "    " << e.var << ".fn     = &" << cls << "::dil_act" << e.index << "_;\n"
                 "    " << e.var << ".fn_ctx = this;\n";
        }
        else if (e.kind == "ScriptAction" && e.in_transition && script_name(e))
        {
            o << "    " << e.var << ".fn     = &" << cls << "::dil_sa" << e.index << "_;\n"
                 "    " << e.var << ".fn_ctx = this;\n";
        }
        else if ((e.kind == "NumberAnimation" || e.kind == "ColorAnimation" ||
                  e.kind == "RotationAnimation" || e.kind == "SpringAnimation" ||
                  e.kind == "SmoothedAnimation") && !e.anim_props.empty())
        {
            uint8_t    fields = 0;
            const bool fast   = fast_anim(info, e, &fields);
            o << "    {\n        static const dil::AnimProp kProps[] = {\n";
            for (size_t i = 0; i < e.anim_props.size(); ++i)
            {
                const Element::AnimRef& r = e.anim_props[i];
                o << "            { &" << cls << "::dil_aw" << anim_id(e, i) << ", &" << cls
                  << "::dil_ar" << anim_id(e, i);
                if (r.ov >= 0)
                    o << ", &" << cls << "::dil_at" << anim_id(e, i) << ", "
                      << anim_channels(info.anims[(size_t)info.overrides[(size_t)r.ov].anim]);
                else if (fast)
                    o << ", nullptr, 0, &" << cls << "::dil_fw" << anim_id(e, i);
                o << " },\n";
            }
            o << "        };\n        " << e.var << ".set_props(kProps, "
              << e.anim_props.size() << ", this);\n    }\n";
            // It only turns, scales or fades these: it runs in fast frames.
            if (fast)
            {
                std::vector<std::string> moves;   // each item once
                auto move = [&moves](const std::string& m) {
                    if (std::find(moves.begin(), moves.end(), m) == moves.end())
                        moves.push_back(m);
                };
                for (const Element::AnimRef& r : e.anim_props)
                {
                    std::vector<const Slot*> readers;
                    if (r.prop && fast_readers(info, *r.prop, readers))
                        for (const Slot* s : readers)
                            move("&" + element_item(fast_owner(*s->elem), ""));
                    else if (r.elem)
                        move("&" + element_item(fast_owner(*r.elem), ""));
                }
                o << "    {\n        dil::Item* const dil_moves_[] = {";
                for (size_t i = 0; i < moves.size(); ++i)
                    o << (i ? ", " : " ") << moves[i];
                o << " };\n        " << e.var << ".set_fast(dil_moves_, " << moves.size() << ", "
                  << (int)fields << ");\n    }\n";
            }
            const Assignment* from = assignment_of(e, "from");
            const Assignment* to   = assignment_of(e, "to");
            if (from && from->value)
                o << "    " << e.var << ".has_from = true;\n";
            if (to && to->value)
                o << "    " << e.var << ".has_to = true;\n";
        }

        const Assignment* running = assignment_of(e, "running");
        if (!e.on_prop.empty() && !(running && running->value))
            o << "    " << e.var << ".set_running(true);   // a value source runs from the start\n";
    }

    static std::string states_label(const Info& info, const Slot& s)
    {
        const StateOverride& ov = info.overrides[(size_t)s.state_ov];
        if (ov.prop)
            return ov.prop->name + " (states)";
        return (ov.elem->id.empty() ? ov.elem->kind : ov.elem->id) + "." +
               (ov.inst ? ov.inst->name : std::string(ov.spec->name)) + " (states)";
    }

    // A C++ identifier, so the dots of a grouped or attached name (`border.color`,
    // `Layout.rowSpan`) become underscores.
    static std::string ident_of(std::string s)
    {
        for (char& c : s)
            if (c == '.')
                c = '_';
        return s;
    }


    // The C++ type a polled reading is kept in between frames, to compare the
    // next one against.
    static const char* poll_type(TypeKind k)
    {
        switch (k)
        {
        case TypeKind::Bool:   return "bool";
        case TypeKind::Int:    return "int";
        case TypeKind::String: return "std::string";
        case TypeKind::Color:  return "dil::Color";
        case TypeKind::Native: return "const void*";   // identity is all a change is
        default:               return "float";
        }
    }

    // What reading one comes to, in the runtime's own units: `n3_.pressed()`.
    static std::string poll_read(const Slot& s, const std::string& self = "")
    {
        // A list is watched by its revision, not compared whole each frame.
        if (s.poll_prop && s.poll_prop->type.kind == TypeKind::List)
            return self + s.elem->var + ".dil_rev_" + s.poll_prop->name + "()";
        if (s.poll_prop)
            return self + s.elem->var + "." + s.poll_prop->name + "()";
        const std::string r = element_item(*s.elem, self) + "." + s.poll_spec->field;
        if (s.poll_spec->enum_type)
            return "(" + std::string(s.poll_spec->enum_type) + ")" + r;
        return r;
    }

    // A native object's property through a pointer to it: the getter on the
    // object, the type's zero when there is none.
    static std::string native_through(const std::string& b, const std::string& getter, const Type& t)
    {
        const std::string ct = cxx_type(t);
        return "(" + b + " ? (" + ct + ")" + b + "->" + getter + "() : " + ct + "{})";
    }

    static std::string poll_name(const Slot& s)
    {
        if (s.through_base && !s.through_getter.empty())
            return "through_" + s.through_getter;
        if (s.through_base)
            return std::string("through_") + (s.through_window ? "window_" : "") +
                   (s.through_what == 'V' ? std::string("visibility") : std::string(1, s.through_what));
        return s.poll_spec ? std::string(s.poll_spec->name) : s.poll_prop->name;
    }

    // A read through an element value, as a poll compares it: the window's
    // revision for a Window, the member itself for any other.
    std::string through_poll_read(const Slot& s) const
    {
        const std::string b = ex(*s.through_base, Ek{});
        if (!s.through_getter.empty())
            return native_through(b, s.through_getter, s.through_type);
        if (s.through_window)
            return "dil::window_revision(" + b + ")";
        return "dil::through_read(" + b + ", '" + std::string(1, s.through_what) + "')";
    }

    std::string poll_ctype(const Slot& s) const
    {
        if (s.through_base && !s.through_getter.empty())
            return cxx_type(s.through_type);
        if (s.through_base)
            return s.through_window ? "uint32_t" : "double";
        if (s.poll_spec && s.poll_spec->enum_type)
            return s.poll_spec->enum_type;   // a Request's failure: a ReqFailure
        if (s.poll_prop && s.poll_prop->type.kind == TypeKind::List)
            return "uint32_t";   // its revision
        // A native object's list property (Inbound.lastFiles): kept whole, compared whole.
        if (s.poll_spec && s.poll_spec->type == TypeKind::List)
            return cxx_type(spec_type(*s.poll_spec));
        return s.poll_spec ? std::string(poll_type(s.poll_spec->type)) : cxx_type(s.poll_prop->type);
    }

    static std::string poll_seen(const Slot& s)
    {
        return "seen_poll" + std::to_string(s.index) + "_";
    }

    struct GeoWatch
    {
        const Element*   elem = nullptr;
        std::vector<int> slots;
        bool             pos  = false;   // a binding reads its x or y
        bool             size = false;   // ...its width or height
        bool             of_parent = false;   // what holds it, not it (a root's parent)
    };

    // The component's own (scope null): what its elements' geometry moves,
    // whichever slot reads it. A copy's (scope its block): what the copy's own
    // elements' geometry moves under the copy's own bindings -- a delegate's
    // `width: parent.width` on a column inside a row anchored to the delegate,
    // which a resize of the list moves. Those had no watch at all and kept the
    // width of the layout before (an app's profile rows, 2026-10-05).
    // Kept per scope for the run (as fans() is): every block's class asks for
    // the component's own too, which walks every slot the component has.
    static const std::vector<GeoWatch>& geo_watches(const Info& info, const Element* scope = nullptr)
    {
        static thread_local std::map<std::pair<const Info*, const Element*>, std::vector<GeoWatch>> kept;
        static thread_local unsigned                                                              kept_epoch = 0;
        if (kept_epoch != fan_epoch())
        {
            kept.clear();
            kept_epoch = fan_epoch();
        }
        const auto key   = std::make_pair(&info, scope);
        const auto found = kept.find(key);
        if (found != kept.end())
            return found->second;
        return kept.emplace(key, geo_watches_of(info, scope)).first->second;
    }

    static std::vector<GeoWatch> geo_watches_of(const Info& info, const Element* scope)
    {
        std::vector<GeoWatch> out;
        // A copy's: only the slots of its own elements can be among them.
        std::vector<const Slot*>              all;
        if (!scope)
            for (const Slot& sl : info.slots)
                all.push_back(&sl);
        for (const Slot& sl : scope ? slots_owned(info, scope) : SlotRange{ &all })
            for (const GeoRead& r : sl.geo_reads)
            {
                if (!r.elem || r.elem->owning_repeat != scope || r.elem->pseudo || r.elem->repeat)
                    continue;
                if (scope && (!sl.elem || sl.elem->owning_repeat != scope))
                    continue;
                if (r.what != 'x' && r.what != 'y' && r.what != 'w' && r.what != 'h')
                    continue;
                GeoWatch* w = nullptr;
                for (GeoWatch& g : out)
                    if (g.elem == r.elem && g.of_parent == r.of_parent)
                        w = &g;
                if (!w)
                {
                    out.push_back(GeoWatch{ r.elem, {} });
                    w = &out.back();
                    w->of_parent = r.of_parent;
                }
                if (std::find(w->slots.begin(), w->slots.end(), sl.index) == w->slots.end())
                    w->slots.push_back(sl.index);
                if (r.what == 'x' || r.what == 'y')
                    w->pos = true;
                else
                    w->size = true;
            }
        return out;
    }

    // What a slot run by `scope`'s class notes as it runs, by slot: the frame
    // each geometry watch it belongs to has now. A watch compares against
    // what its readers last saw, not what the last look found: between two
    // looks a slot may run more than once, on layouts that came and went --
    // a handler's write lays the screen out again within the frame -- and
    // with the look's own frame kept, a frame back where the last look left
    // it found nothing to do while the slot held the value of the layout in
    // between (dilc review 2026-11-11: `property int at: row.x` after a
    // change that moved the row and a handler that moved it back).
    // A watch has one "last saw" for all its readers, so a slot notes the
    // frame only when every reader runs in this flush too. Otherwise a frame
    // it sees that the watch has not seen is noted as unknown (NaN, never
    // equal), and the next look marks every reader: the ones that did not run
    // would otherwise keep the frame of before for good. The calculator's
    // settings sheet (2026-12-13): its width ran alone once the overlay was
    // shown, noted the overlay's new height, and the sheet's `height:
    // Math.min(.., parent.height * 0.92)`, worked out while the overlay was
    // hidden and 0 high, stayed 0.
    static std::map<int, std::string> geo_seen_marks(const Info& info, const std::string& g, const Element* scope,
                                                     const std::string& in)
    {
        std::map<int, std::string> out;
        const auto add = [&](const Element* of, const std::string& self) {
            const std::vector<GeoWatch>& ws = geo_watches(info, of);
            for (size_t i = 0; i < ws.size(); ++i)
            {
                const std::string item = element_item(*ws[i].elem, self);
                const std::string f    = ws[i].of_parent
                                       ? "dil::parent_frame(" + item + ", " + self + "dil_overlay_parent_)" : item + ".frame";
                const std::string sn   = self + "geo_seen_" + std::to_string(i) + "_";
                // Every reader runs in this flush: each is in this scope (a
                // component's watch read from a copy has the other copies'
                // readers too) and marked now.
                std::string all;
                bool        all_here = self.empty();
                for (int sj : ws[i].slots)
                {
                    const Slot&          sl = info.slots[(size_t)sj];
                    const Element* const by = sl.elem ? sl.elem->owning_repeat : nullptr;
                    if (by != scope)
                        all_here = false;
                    else if (ws[i].slots.size() > 1)
                        all += std::string(all.empty() ? "" : " && ") + "dirty_.test(" + g + "::" + slot_id(sl) + ")";
                }
                std::string moved;
                if (ws[i].pos)
                    moved += f + ".x != " + sn + ".x || " + f + ".y != " + sn + ".y";
                if (ws[i].size)
                    moved += std::string(moved.empty() ? "" : " || ") + f + ".w != " + sn + ".w || " + f + ".h != " +
                             sn + ".h";
                for (int si : ws[i].slots)
                {
                    const Slot&          sl = info.slots[(size_t)si];
                    const Element* const by = sl.elem ? sl.elem->owning_repeat : nullptr;
                    if (by != scope)
                        continue;
                    std::string& s = out[si];
                    s += in + "if (dirty_.test(" + g + "::" + slot_id(sl) + "))\n";
                    if (all_here && all.empty())
                        s += in + "    " + sn + " = " + f + ";\n";   // its only reader
                    else if (all_here)
                        s += in + "{\n" + in + "    if (" + all + ")\n" + in + "        " + sn + " = " + f + ";\n" + in +
                             "    else if (" + moved + ")\n" + in + "        " + sn + " = dil::Rect{ NAN, NAN, NAN, NAN };\n" +
                             in + "}\n";
                    else
                        s += in + "    if (" + moved + ")\n" + in + "        " + sn + " = dil::Rect{ NAN, NAN, NAN, NAN };\n";
                }
            }
        };
        add(scope, "");
        if (scope)
            add(nullptr, "o_->");   // the component's watches, read from a copy
        return out;
    }

    // What a binding that reads laid-out geometry depends on beyond its slots:
    // that the element was laid out at all, and where. Compared once a frame,
    // before anything recomputes.
    // The conditions geo_watch_checks() tests, for dil_geo_moved_().
    static std::vector<std::string> geo_watch_conds(const Info& info, const Element* scope = nullptr)
    {
        std::vector<std::string> out;
        const std::vector<GeoWatch> ws = geo_watches(info, scope);
        for (size_t i = 0; i < ws.size(); ++i)
        {
            const std::string f  = ws[i].of_parent
                                 ? "dil::parent_frame(" + element_item(*ws[i].elem, "") + ", dil_overlay_parent_)"
                                 : element_item(*ws[i].elem, "") + ".frame";
            const std::string sn = "geo_seen_" + std::to_string(i) + "_";
            std::string cond;
            if (ws[i].pos)
                cond += f + ".x != " + sn + ".x || " + f + ".y != " + sn + ".y";
            if (ws[i].size)
                cond += std::string(cond.empty() ? "" : " || ") + f + ".w != " + sn + ".w || " +
                        f + ".h != " + sn + ".h";
            if (!cond.empty())
                out.push_back(cond);
        }
        return out;
    }

    // `moved`, when given, is set too: a copy's dil_poll_scroll_() runs after
    // the frame's layout, and saying so recomputes in the same frame.
    static void geo_watch_checks(std::ostringstream& o, const Info& info, const std::string& g,
                                 const Element* scope = nullptr, const char* moved = nullptr)
    {
        const std::vector<GeoWatch> ws = geo_watches(info, scope);
        if (ws.empty())
            return;
        o << "    // Geometry the bindings read, as the last layout left it: a page\n"
             "    // shown for the first time, a sibling that changed size.\n";
        for (size_t i = 0; i < ws.size(); ++i)
        {
            // Only what is read: a column scrolled in a Flickable moves, and
            // what reads its height has nothing to recompute for that.
            const std::string item = element_item(*ws[i].elem, "");
            const std::string f    = ws[i].of_parent ? "dil::parent_frame(" + item + ", dil_overlay_parent_)" : item + ".frame";
            const std::string sn   = "geo_seen_" + std::to_string(i) + "_";
            std::string cond;
            if (ws[i].pos)
                cond += f + ".x != " + sn + ".x || " + f + ".y != " + sn + ".y";
            if (ws[i].size)
                cond += std::string(cond.empty() ? "" : " || ") + f + ".w != " + sn + ".w || " +
                        f + ".h != " + sn + ".h";
            o << "    if (" << cond << ")\n    {\n"
                 "        geo_seen_" << i << "_ = " << f << ";\n";
            for (int si : ws[i].slots)
                o << "        dirty_.or_sparse(" << g << "::kMasks[" << g << "::"
                  << slot_id(info.slots[(size_t)si]) << "]);\n";
            if (moved)
                o << "        " << moved << " = true;\n";
            o << "    }\n";
        }
    }

    // A slot's enumerator. A property's is S_<name>; every slot dilc makes up
    // (the language, a repeat's count, a poll, ...) ends in '_', which no
    // property's name may (written_name()), so a property called `language`
    // or `scale` never meets the slot of the same spelling.
    static std::string slot_id(const Slot& s)
    {
        std::string id = slot_id_base(s);
        if (id.compare(0, 2, "S_") == 0 && id.back() != '_' &&
            !(s.is_prop && s.prop && id == "S_" + s.prop->name))
            id += '_';
        return id;
    }

    static std::string slot_id_base(const Slot& s)
    {
        if (s.is_scale)  return "S_scale";
        if (s.is_bounds) return "S_bounds";
        if (s.is_scroll) return "S_scroll_" + s.elem->var;
        if (s.is_enabled) return "S_enabled_" + s.elem->var;
        if (s.is_shown)   return "S_shown_" + s.elem->var;
        if (s.is_poll)    return "S_poll" + std::to_string(s.index) + "_" + s.elem->var +
                                 ident_of(poll_name(s));
        if (s.is_bind && s.elem->bind_prop)
                         return "S_bind" + std::to_string(s.index) + "_" + s.elem->bind_prop->name;
        if (s.is_bind)   return "S_bind" + std::to_string(s.index) + "_" +
                                s.elem->bind_elem->var + ident_of(s.elem->bind_spec->name);
        if (s.is_count)  return "S_rep" + std::to_string(s.elem->repeat_index) + "_count";
        if (s.is_index)  return "S_rep" + std::to_string(s.elem->repeat_index) + "_index";
        if (s.is_row)    return "S_rep" + std::to_string(s.elem->repeat_index) + "_row" +
                                row_field_suffix(s);
        // The two spellings meet for a property named like an element var
        // (`n3`, `n_src`): "S_rev_n3_" either way once the `_` suffix is on.
        // Nothing here keeps them apart -- sema's generated-member check does,
        // refusing those names and a trailing `_` (dilc review 2026-10-19 I6).
        if (s.is_model_rev)
            return s.prop ? "S_rev_" + s.prop->name : "S_rev_" + s.elem->var;
        if (s.is_created)
            return "S_created_" + s.elem->var;
        if (s.sf_what)
            return std::string("S_sf") + s.sf_what + "_" + s.elem->var;
        if (s.is_block_prop)
            return "S_bp" + std::to_string(s.index) + "_" + s.prop->name;
        if (s.is_global) return global_slot_id(s);
        if (s.is_keyed) return "S_keyed" + std::to_string(s.index) + "_" +
                               s.keyed_global->name + "_" + s.keyed_func->name;
        if (s.is_language) return "S_language";
        if (s.is_platform) return "S_platform" + std::to_string(s.platform_prop);
        if (s.is_state_set) return "S" + s.name.substr(3) + "_set";
        if (s.state_ov >= 0) return "S_states" + std::to_string(s.index) + "_" +
                                    (s.elem ? s.elem->var : s.name);
        if (s.anchor_ov >= 0) return "S_anchors" + std::to_string(s.index) + "_" + s.elem->var;
        if (s.parent_ov >= 0) return "S_parent" + std::to_string(s.index) + "_" + s.elem->var;
        if (s.is_motion) return "S_motion_" + s.elem->var;
        if (s.is_prop)   return "S_" + s.prop->name;
        return "B" + std::to_string(s.index) + "_" + s.elem->var + ident_of(s.assign->name);
    }

    // --debug-lines: the .dil line a slot's recompute is written on -- an
    // element binding's `name: value`, a property's `property T p: value` --
    // or 0 for what dilc made up (a poll, a state's override): scaffolding,
    // which keeps the generated file's numbering.
    static int slot_line(const Slot& s)
    {
        if (s.assign && s.assign->value)
            return s.assign->loc.line;
        if (s.is_prop && s.prop && s.derived && s.state_ov < 0)
            return s.prop->loc.line;
        return 0;
    }

    // `_name` for the slot of one field of a row, "" for the whole row.
    static std::string row_field_suffix(const Slot& s)
    {
        if (s.row_field == -2)
            return "_pathplace";   // where a PathView's copy is on its path
        if (s.row_field == -3)
            return "_cell";        // the cell a table's copy shows
        const Type& rt = s.elem->row_type;
        if (s.row_field < 0 || rt.kind != TypeKind::Struct || !rt.st ||
            s.row_field >= (int)rt.st->fields.size())
            return std::string();
        return "_" + rt.st->fields[(size_t)s.row_field].name;
    }

    static std::string row_field_name(const Slot& s)
    {
        const std::string f = row_field_suffix(s);
        return f.empty() ? std::string() : f.substr(1);
    }

    // What names a block in messages and labels: its row, its index, or its id.
    static std::string block_name(const Element& rep)
    {
        if (!rep.id.empty())
            return rep.id;
        if (rep.in_view)
            return (rep.parent ? rep.parent->kind : std::string("ListView")) + " " +
                   (rep.parent && !rep.parent->id.empty() ? rep.parent->id : std::string("delegate"));
        if (rep.repeat_element)
            return rep.kind == "Instantiator" ? "Instantiator" : "Repeater";
        if (rep.in_view)
            return (rep.parent ? rep.parent->kind : std::string("ListView")) + " " +
                   (rep.parent && !rep.parent->id.empty() ? rep.parent->id : std::string("delegate"));
        if (rep.view_section)
            return "ListView " + (rep.parent && !rep.parent->id.empty() ? rep.parent->id : std::string("")) +
                   " sections";
        if (rep.loader_choice)
            return "Loader " + (rep.children.empty() || rep.children[0]->from_component.empty()
                                    ? std::string("Component")
                                    : rep.children[0]->from_component);
        if (!rep.creatable.empty())
            return "Component " + rep.creatable;
        if (rep.kind == "if")
            return rep.branch > 0 ? "else" + std::to_string(rep.repeat_index) : "if" + std::to_string(rep.repeat_index);
        if (!rep.repeat_row.empty())
            return "for " + rep.repeat_row;
        return "for " + rep.repeat_var;
    }

    static std::string global_slot_id(const Slot& s)
    {
        return "S_global_" + s.global->name + "_" + s.global->props[(size_t)s.global_prop].name;
    }

    // The member holding the version of that global property this component last
    // saw, so sync() can tell whether it changed since the frame before.
    static std::string global_seen(const Slot& s)
    {
        return "seen_" + s.global->name + "_" + s.global->props[(size_t)s.global_prop].name + "_";
    }

    // The member holding the revision this component last saw for one keyed
    // call (F4). By slot index, not by key: the key is a
    // runtime value, possibly different every poll.
    static std::string keyed_seen(const Slot& s)
    {
        return "seen_keyed" + std::to_string(s.index) + "_";
    }

    // What one keyed call's revision is read with: by its key when the key
    // can be said at component scope, or the function's every-key counter
    // when it is only known inside a copy or a function (sema left it null).
    std::string keyed_rev(const Slot& s) const
    {
        if (!s.keyed_key_expr)
            return s.keyed_global->name + "::dil_key_rev_any_" + s.keyed_func->name + "()";
        return s.keyed_global->name + "::dil_key_rev_" + s.keyed_func->name + "(" +
               ex(*s.keyed_key_expr, Ek{}) + ")";
    }

    // What the inspector calls a slot: the .dil's own words for it, with the
    // element's id where it has one, since that is what the author wrote.
    static std::string slot_label(const Slot& s)
    {
        if (s.is_scale)  return "scale";
        if (s.is_bounds) return "bounds";
        if (s.is_global) return std::string(s.global->name) + "." +
                                s.global->props[(size_t)s.global_prop].name;
        if (s.is_keyed) return s.keyed_global->name + "." + s.keyed_func->name + "(key)";
        if (s.is_language) return "language";
        if (s.is_platform) return platform_label(s.platform_prop);

        const std::string elem = s.elem ? (s.elem->id.empty() ? s.elem->kind : s.elem->id)
                                        : std::string();

        if (s.is_scroll) return elem + ".offset";
        if (s.is_enabled) return elem + ".enabled";
        if (s.is_shown)   return elem + ".visible";
        if (s.is_poll)    return elem + "." + poll_name(s);
        if (s.is_bind && s.elem->bind_prop) return "Binding " + s.elem->bind_prop->name;
        if (s.is_bind)   return "Binding " + element_name_of(*s.elem->bind_elem) + "." +
                                s.elem->bind_spec->name;
        if (s.is_count)  return block_name(*s.elem) + " count";
        if (s.is_index)  return block_name(*s.elem) + " index";
        if (s.is_row)    return block_name(*s.elem) + " row" +
                                (s.row_field >= 0 ? "." + row_field_name(s) : std::string());
        if (s.is_model_rev) return (s.prop ? s.prop->name : elem) + " (rows)";
        if (s.is_created) return elem + " (created)";
        if (s.sf_what)    return elem + (s.sf_what == 'm' ? ".model" : s.sf_what == 'p' ? " (sizes)"
                                       : s.sf_what == 's' ? ".sortBy"
                                       : s.sf_what == 'g' ? ".filterOnGroup" : s.sf_what == 'r' ? " (groups)"
                                       : ".filter");
        if (s.is_block_prop) return elem + "." + s.prop->name;
        if (s.is_state_set) return (s.name == "dil_state" ? std::string("state")
                                                           : s.name.substr(4)) + " (assigned)";
        if (s.state_ov >= 0) return (s.elem ? elem : s.name) + " (states)";
        if (s.anchor_ov >= 0) return elem + ".anchors (states)";
        if (s.parent_ov >= 0) return elem + ".parent (states)";
        if (s.is_motion) return elem + " (moving children)";
        if (s.is_prop)   return s.prop->name;
        return elem + "." + s.assign->name;
    }

    // The element field this slot assigns, exactly as PropSpec/ItemPropInfo name
    // it ("color", not "rect1.color") -- null for every slot kind above that
    // is not a plain field assignment, since none of those name an
    // ItemPropInfo the inspector could offer to edit. Lets the panel ask
    // element_field_editable() whether a given field is free to type into,
    // without parsing slot_label()'s display string.
    static const char* slot_field(const Slot& s)
    {
        if (s.is_scale || s.is_bounds || s.is_global || s.is_keyed || s.is_scroll ||
            s.is_enabled || s.is_shown ||
            s.is_platform || s.is_language ||
            s.is_poll || s.is_bind || s.is_count || s.is_index || s.is_row ||
            s.is_model_rev || s.is_created || s.sf_what || s.is_block_prop ||
            s.is_state_set || s.state_ov >= 0 || s.anchor_ov >= 0 || s.parent_ov >= 0 ||
            s.is_motion || s.is_prop)
            return nullptr;
        return (s.elem && s.assign) ? s.assign->name.c_str() : nullptr;
    }

    static std::string slot_desc(const Slot& s)
    {
        std::string d;
        if (s.is_scale)       d = "display scale";
        else if (s.is_bounds) d = "window bounds";
        else if (s.is_global) d = "global " + std::string(s.global->name) + "." +
                                  s.global->props[(size_t)s.global_prop].name;
        else if (s.is_keyed) d = "keyed read " + std::string(s.keyed_global->name) + "." +
                                 s.keyed_func->name + "(...)";
        else if (s.is_scroll) d = "scroll position of " + s.elem->var;
        else if (s.is_enabled) d = "whether " + s.elem->var + " is enabled";
        else if (s.is_shown)   d = "whether " + s.elem->var + " is shown";
        else if (s.is_poll)    d = s.elem->var + "'s " + poll_name(s) +
                                   (s.poll_prop ? ", as the instance left it" : ", as the pointer left it");
        else if (s.is_bind && s.elem->bind_prop) d = "Binding on ." + s.elem->bind_prop->name;
        else if (s.is_bind)   d = "Binding on " + s.elem->bind_elem->var + " ." +
                                  s.elem->bind_spec->name;
        else if (s.is_count)  d = "how many copies of " + block_name(*s.elem) + " there are";
        else if (s.is_row)    d = "a copy's row" + (s.row_field >= 0 ? ", field " + row_field_name(s)
                                                                      : std::string()) +
                                  ", of " + block_name(*s.elem);
        else if (s.is_model_rev) d = "what " + (s.prop ? "model " + s.prop->name : s.elem->var) +
                                     " holds";
        else if (s.is_block_prop) d = "property " + s.prop->name + " of each " + s.elem->var;
        else if (s.is_created) d = "what was created into " + s.elem->var;
        else if (s.sf_what) d = std::string(s.sf_what == 'm' ? "the model of "
                                            : s.sf_what == 'p' ? "the sizes of "
                                            : s.sf_what == 's' ? "the order of "
                                            : s.sf_what == 'g' ? "the group shown by "
                                            : s.sf_what == 'r' ? "the groups of " : "the filter of ") + s.elem->var;
        else if (s.is_motion) d = "children of " + s.elem->var + " on their way into place";
        else if (s.is_index)  d = "the index of each copy of " + block_name(*s.elem);
        else if (s.is_prop)   d = "property " + s.prop->name;
        else if (s.is_state_set) d = "the assigned state";
        else if (s.state_ov >= 0) d = (s.elem ? s.elem->kind + " " + s.elem->var : "property " + s.name) +
                                      " (states)";
        else if (s.anchor_ov >= 0) d = "the anchors of " + s.elem->var + " (states)";
        else if (s.parent_ov >= 0) d = "the parent of " + s.elem->var + " (states)";
        else if (s.is_language) d = "the active language";
        else if (s.is_platform) d = platform_label(s.platform_prop) + ", from the host";
        else                  d = s.elem->kind + " " + s.elem->var + " ." + s.assign->name;
        if (s.level > 0)
            d += "  [after pass " + std::to_string(s.level) + "]";
        if (s.source)
            d += "  [written by a handler]";
        if (s.breakable)
            d += "  [a handler can replace it]";
        return d;
    }

    void banner(std::ostringstream& o) const
    {
        o << "// Generated by dilc " DIL_VERSION_STRING " from " << opt_.source_name
          << ". Do not edit.\n"
             "//\n"
             "// Every binding below was turned into straight-line C++ at build time;\n"
             "// there is no interpreter and no dependency tracking at run time.\n\n";
    }
};

} // namespace

std::string globals_table_name(const std::string& stem)
{
    // One name per stem: a letter or digit stays, '_' doubles and any other
    // byte is '_' and its two hex digits, so my-theme and my_theme no longer
    // both name dil_globals_my_theme (review 2026-11-08).
    static const char kHex[] = "0123456789ABCDEF";
    std::string id = "dil_globals_";
    for (char ch : stem)
    {
        const unsigned char u = (unsigned char)ch;
        if (u < 0x80 && std::isalnum(u))
            id += ch;
        else if (ch == '_')
            id += "__";
        else
        {
            id += '_';
            id += kHex[u >> 4];
            id += kHex[u & 15];
        }
    }
    return id;
}

Output emit(const File& f, const std::vector<Info>& infos, const EmitOptions& opt)
{
    Emitter::new_run();
    Output out = Emitter(f, infos, opt).run();
    Emitter::new_run();   // nothing kept past the Infos it was worked out from
    return out;
}

// The primitives a document names, and whether each holds children.
static const struct
{
    const char* kind;
    bool        container;
} kDynKinds[] = {
    { "Item", true },          { "Rectangle", true },        { "Text", false },
    { "Image", false },        { "Row", true },              { "Column", true },
    { "Flow", true },          { "Grid", true },             { "RowLayout", true },
    { "ColumnLayout", true },  { "HorizontalLayout", true }, { "VerticalLayout", true },
    { "GridLayout", true },    { "StackLayout", true },
};

// RowLayout and ColumnLayout are HorizontalLayout and VerticalLayout by other
// names, and their properties are written under those.
static std::string dyn_spec_kind(const std::string& k)
{
    return k == "RowLayout" ? std::string("HorizontalLayout") : k == "ColumnLayout" ? std::string("VerticalLayout") : k;
}

// The attached group a field is in ("layout" for Layout.fillWidth's
// layout->fill_w), or empty.
static std::string dyn_attached_slot(const PropSpec* sp)
{
    const std::string f     = sp->field ? sp->field : "";
    const size_t      arrow = f.find("->");
    return arrow == std::string::npos ? std::string() : f.substr(0, arrow);
}

// What a document writes into a property, as dil::dyn::VType names it; empty
// for one a document cannot write (anchors, handlers' wiring...). anchors.*,
// Drag.* and Keys.* do nothing a document could ask for -- it names no anchor,
// drag or key handler -- and are left out.
static std::string dyn_value_type(const PropSpec* sp)
{
    const std::string slot = dyn_attached_slot(sp);
    if (slot == "anchors" || slot == "drag" || slot == "keys")
        return std::string();
    if (sp->sink == Sink::Field)
        switch (sp->type)
        {
        case TypeKind::Real:   return "Real";
        case TypeKind::Int:    return "Int";
        case TypeKind::Bool:   return "Bool";
        case TypeKind::String: return "String";
        case TypeKind::Color:  return "Color";
        default:               return std::string();
        }
    if (sp->sink == Sink::Size)
        return "Size";
    if (sp->sink == Sink::ImageSrc)
        return "Image";
    const EnumFamily* fam = enum_family(sp->sink);
    return fam && fam->count > 0 ? std::string("Enum") : std::string();
}

std::string emit_dyn_schema(const std::vector<std::string>& components)
{
    auto value_schema = [](const PropSpec* sp, const std::string& vt) -> std::string {
        if (vt == "Real" || vt == "Int")
            return sp->length ? "{ \"$ref\": \"#/$defs/length\" }"
                              : std::string("{ \"oneOf\": [ { \"type\": \"") + (vt == "Int" ? "integer" : "number") +
                                    "\" }, { \"$ref\": \"#/$defs/binding\" } ] }";
        if (vt == "Bool")
            return "{ \"oneOf\": [ { \"type\": \"boolean\" }, { \"$ref\": \"#/$defs/binding\" } ] }";
        if (vt == "String")
            return "{ \"type\": [ \"string\", \"number\", \"boolean\" ] }";
        if (vt == "Color")
            return "{ \"$ref\": \"#/$defs/color\" }";
        if (vt == "Size")
            return "{ \"$ref\": \"#/$defs/size\" }";
        if (vt == "Image")
            return "{ \"type\": \"string\" }";
        const EnumFamily* fam = enum_family(sp->sink);
        std::string e = "{ \"oneOf\": [ { \"enum\": [";
        for (int i = 0; i < fam->count; ++i)
            e += std::string(i ? ", " : " ") + "\"" + fam->names[i] + "\"";
        return e + " ] }, { \"$ref\": \"#/$defs/binding\" } ] }";
    };

    std::ostringstream o;
    o << "{\n"
         "  \"$schema\": \"https://json-schema.org/draft/2020-12/schema\",\n"
         "  \"$comment\": \"Generated by dilc " DIL_VERSION_STRING " --schema. Do not edit.\",\n"
         "  \"title\": \"DIL data layout\",\n"
         "  \"description\": \"A tree dil::dyn::build() makes: a node per object, primitives and the components the app opted in (DYNAMIC).\",\n"
         "  \"$ref\": \"#/$defs/node\",\n"
         "  \"$defs\": {\n"
         "    \"binding\": { \"type\": \"string\", \"pattern\": \"^@[^@]|\\\\{@\", \"description\": \"@key, @.field in a repeat, or a template '{@count} items'\" },\n"
         "    \"length\": { \"oneOf\": [ { \"type\": \"number\", \"description\": \"dp\" }, { \"type\": \"string\", \"pattern\": \"^\\\\s*-?[0-9]+(\\\\.[0-9]+)?\\\\s*(px|dp)?\\\\s*$\" }, { \"$ref\": \"#/$defs/binding\" } ] },\n"
         "    \"size\": { \"oneOf\": [ { \"type\": \"number\", \"description\": \"dp\" }, { \"type\": \"string\", \"pattern\": \"^\\\\s*(fill|content|-?[0-9]+(\\\\.[0-9]+)?\\\\s*(px|dp)?|-?[0-9]+(\\\\.[0-9]+)?\\\\s*%(\\\\s*[-+]\\\\s*[0-9]+(\\\\.[0-9]+)?\\\\s*(px|dp)?)?)\\\\s*$\" }, { \"$ref\": \"#/$defs/binding\" } ] },\n"
         "    \"color\": { \"type\": \"string\", \"description\": \"#rrggbb, #aarrggbb, an SVG colour name, or a binding\" },\n"
         "    \"handler\": { \"type\": \"string\", \"description\": \"the name of an action the app registered (dil::dyn::set_action)\" },\n"
         "    \"repeat\": { \"type\": \"object\", \"required\": [ \"repeat\", \"template\" ], \"additionalProperties\": false,\n"
         "      \"properties\": { \"repeat\": { \"type\": \"string\", \"pattern\": \"^@.\" }, \"template\": { \"$ref\": \"#/$defs/node\" } } },\n"
         "    \"children\": { \"type\": \"array\", \"items\": { \"oneOf\": [ { \"$ref\": \"#/$defs/repeat\" }, { \"$ref\": \"#/$defs/node\" } ] } },\n";

    std::vector<std::string> names;
    std::vector<std::string> kinds;
    for (const auto& k : kDynKinds)
        kinds.push_back(k.kind);
    for (size_t ki = 0; ki < kinds.size(); ++ki)
    {
        const std::string& kname = kinds[ki];
        const std::string  kind  = dyn_spec_kind(kname);
        // Grouped names ("font.pixelSize") are also written as a group object.
        std::vector<std::pair<std::string, std::string>> flat;                        // name, schema
        std::map<std::string, std::vector<std::pair<std::string, std::string>>> groups; // group, (member, schema)
        for (const std::string& name : element_prop_names(kind))
        {
            const PropSpec* sp = element_spec(kind, name);
            if (!sp)
                continue;
            const std::string vt = dyn_value_type(sp);
            if (vt.empty())
                continue;
            const std::string s = value_schema(sp, vt);
            flat.push_back({ name, s });
            const size_t dot = name.find('.');
            if (dot != std::string::npos)
                groups[name.substr(0, dot)].push_back({ name.substr(dot + 1), s });
        }
        o << "    \"" << kname << "\": { \"type\": \"object\", \"additionalProperties\": false,\n"
             "      \"patternProperties\": { \"^on[A-Z]\": { \"$ref\": \"#/$defs/handler\" } },\n"
             "      \"properties\": {\n"
             "        \"type\": { \"const\": \"" << kname << "\" },\n"
             "        \"id\": { \"type\": \"string\" }";
        if (kDynKinds[ki].container)
            o << ",\n        \"children\": { \"$ref\": \"#/$defs/children\" }";
        // A name that is a value and a group both ("radius", "radius.topLeft")
        // takes either.
        std::map<std::string, std::string> whole;
        for (const auto& f : flat)
            if (groups.count(f.first))
                whole[f.first] = f.second;
            else
                o << ",\n        \"" << f.first << "\": " << f.second;
        for (const auto& g : groups)
        {
            std::string gs = "{ \"type\": \"object\", \"additionalProperties\": false, \"properties\": {";
            for (size_t i = 0; i < g.second.size(); ++i)
                gs += std::string(i ? ", " : " ") + "\"" + g.second[i].first + "\": " + g.second[i].second;
            gs += " } }";
            auto w = whole.find(g.first);
            o << ",\n        \"" << g.first << "\": " << (w == whole.end() ? gs : "{ \"anyOf\": [ " + w->second + ", " + gs + " ] }");
        }
        o << "\n      } },\n";
        names.push_back(kname);
    }
    // An opted-in component: its type, and whatever it declares -- the schema
    // names it, and the builder checks its properties when it loads.
    for (const std::string& c : components)
    {
        o << "    \"" << c << "\": { \"type\": \"object\", \"description\": \"a component the app opted in (DYNAMIC)\",\n"
             "      \"properties\": { \"type\": { \"const\": \"" << c << "\" }, \"id\": { \"type\": \"string\" } },\n"
             "      \"patternProperties\": { \"^on[A-Z]\": { \"$ref\": \"#/$defs/handler\" } } },\n";
        names.push_back(c);
    }
    o << "    \"node\": { \"type\": \"object\", \"required\": [ \"type\" ],\n"
         "      \"properties\": { \"type\": { \"enum\": [";
    for (size_t i = 0; i < names.size(); ++i)
        o << (i ? ", " : " ") << "\"" << names[i] << "\"";
    o << " ] } },\n      \"allOf\": [\n";
    for (size_t i = 0; i < names.size(); ++i)
        o << "        { \"if\": { \"properties\": { \"type\": { \"const\": \"" << names[i]
          << "\" } } }, \"then\": { \"$ref\": \"#/$defs/" << names[i] << "\" } }" << (i + 1 < names.size() ? ",\n" : "\n");
    o << "      ] }\n  }\n}\n";
    return o.str();
}

std::string emit_dyn_primitives()
{
    const auto& kKinds = kDynKinds;
    auto ident = [](const std::string& s) {
        std::string r;
        for (char ch : s)
            r += (std::isalnum((unsigned char)ch) ? ch : '_');
        return r;
    };

    std::ostringstream o;
    o << "// Generated by dilc --dyn-primitives. Do not edit.\n"
         "//\n// The runtime primitives a data-built tree may name, and a setter for\n"
         "// each property a document can write, from the property specifications\n"
         "// dilc checks a .dil against.\n\n"
         "#include \"dil/dyn/dil_dyn.h\"\n#include \"dil/runtime/dil.h\"\n\n#include <string>\n\n"
         "namespace {\n";

    // The enum families the tables use: name to value, as a component's mapper does.
    std::vector<Sink> fams;
    std::ostringstream body, tables;
    // What every element takes -- Item's and Text's alike, so a container's
    // own (clip) is not among them -- is a hidden kind of its own, "(common)",
    // written once and chained to by each kind (KindDef::base).
    auto common = [](const std::string& name) {
        const PropSpec* a = element_spec("Item", name);
        return a && a == element_spec("Text", name);
    };
    std::vector<std::pair<std::string, bool>> order = { { "(common)", false } };
    for (const auto& k : kKinds)
        order.push_back({ k.kind, k.container });
    std::vector<std::pair<std::string, bool>> emitted;   // kind, whether it has props of its own
    for (const auto& kk : order)
    {
        const bool        is_common = kk.first == "(common)";
        // RowLayout and ColumnLayout are HorizontalLayout and VerticalLayout by
        // other names, and their properties are written under those.
        const std::string kind      = is_common ? std::string("Item")
                                    : kk.first == "RowLayout" ? std::string("HorizontalLayout")
                                    : kk.first == "ColumnLayout" ? std::string("VerticalLayout") : kk.first;
        const std::string tag       = is_common ? std::string("common") : kk.first;
        const char*       cls       = runtime_class(kind);
        if (!cls)
            continue;
        std::vector<std::string> rows;
        for (const std::string& name : element_prop_names(kind))
        {
            const PropSpec* sp = element_spec(kind, name);
            if (!sp || common(name) != is_common)
                continue;
            const std::string fn = "set_" + tag + "_" + ident(name);
            const std::string it = is_common ? std::string("static_cast<dil::Item&>(*t_.item)")
                                             : "static_cast<" + std::string(cls) + "&>(*t_.item)";
            std::string vt, code;
            const EnumFamily* fam = enum_family(sp->sink);
            if (sp->sink == Sink::Field)
            {
                const std::string f = it + "." + sp->field;
                switch (sp->type)
                {
                case TypeKind::Real:
                    vt   = "Real";
                    code = f + " = (float)v_.num" + (sp->length ? " * scale_" : "") + ";";
                    break;
                case TypeKind::Int:
                    vt   = "Int";
                    code = f + " = (int)v_.num;";
                    break;
                case TypeKind::Bool:
                    vt   = "Bool";
                    code = f + " = v_.b;";
                    break;
                case TypeKind::String:
                    vt   = "String";
                    code = f + " = v_.str;";
                    break;
                case TypeKind::Color:
                    vt   = "Color";
                    code = f + " = v_.color;";
                    break;
                default:
                    break;
                }
            }
            else if (sp->sink == Sink::Size)
            {
                const std::string f = it + "." + sp->field;
                vt   = "Size";
                code = "if (v_.mode == 0) " + f + "_mode = dil::SizeMode::Fill;\n"
                       "    else if (v_.mode == 1) " + f + "_mode = dil::SizeMode::Content;\n"
                       "    else { " + f + "_mode = dil::SizeMode::Affine; " + f + "_frac = v_.frac; " + f +
                       "_off = v_.off * scale_; }";
            }
            else if (sp->sink == Sink::ImageSrc)
            {
                vt   = "Image";
                code = it + ".set_source(v_.str);";
            }
            else if (fam && fam->count > 0)
            {
                vt   = "Enum";
                code = it + "." + sp->field + " = " + fam->fn + "(v_.str);";
                if (std::find(fams.begin(), fams.end(), sp->sink) == fams.end())
                    fams.push_back(sp->sink);
            }
            if (vt.empty() || dyn_value_type(sp).empty())
                continue;   // not something a document writes: anchors, handlers' wiring...
            // An attached group's field: a compiled element keeps the storage as
            // a member, a primitive is given it by its tree on first write.
            const std::string slot = dyn_attached_slot(sp);
            if (!slot.empty())
                code = "dil::dyn::attached(t_, " + it + "." + slot + ");\n    " + code;
            body << "void " << fn << "(dil::dyn::Target& t_, const dil::dyn::Value& v_, float scale_)\n{\n"
                    "    (void)scale_;\n    " << code << "\n}\n";
            std::string row = "    { " + cxx_string(name) + ", dil::dyn::VType::" + vt + ", " +
                              (sp->length ? "true" : "false") + ", " + (sp->geometry ? "true" : "false") + ", &" + fn;
            if (vt == "Enum")
                row += ", kWords_" + std::to_string((int)sp->sink) + ", " + std::to_string(fam->count);
            rows.push_back(row + " },");
        }
        if (!rows.empty())
        {
            tables << "const dil::dyn::PropDef kProps_" << tag << "[] = {\n";
            for (const std::string& r : rows)
                tables << r << "\n";
            tables << "};\n";
        }
        // A document is the app's own content: its Text follows the app font
        // (font::set_app_font), as Text written in the app's .dil does.
        if (!is_common && kk.first == "Text")
            tables << "dil::Item* make_" << tag << "() { auto* t = new " << cls << "; t->app_font = true; return t; }\n";
        else if (!is_common)
            tables << "dil::Item* make_" << tag << "() { return new " << cls << "; }\n";
        emitted.push_back({ kk.first, !rows.empty() });
    }
    for (Sink s : fams)
    {
        const EnumFamily* fam = enum_family(s);
        o << "static " << fam->type << " " << fam->fn << "(const std::string& n_)\n{\n";
        enum_number_arm(o, s, *fam);
        o << "    const size_t dot_ = n_.rfind('.');\n"
             "    const std::string w_ = dot_ == std::string::npos ? n_ : n_.substr(dot_ + 1);\n";
        for (int i = 1; i < fam->count; ++i)
            o << "    if (w_ == \"" << fam->names[i] << "\")\n        return " << enum_word_cxx(s, fam->names[i])
              << ";\n";
        o << "    return " << enum_word_cxx(s, fam->names[0]) << ";\n}\n";
        o << "const char* const kWords_" << (int)s << "[] = {";
        for (int i = 0; i < fam->count; ++i)
            o << " \"" << fam->names[i] << "\",";
        o << " };\n";
    }
    o << body.str() << tables.str();
    o << "const dil::dyn::KindDef kKinds[] = {\n";
    for (const auto& e : emitted)
    {
        const bool        is_common = e.first == "(common)";
        const std::string tag       = is_common ? std::string("common") : e.first;
        bool              container = false;
        for (const auto& k : kKinds)
            container = container || (e.first == k.kind && k.container);
        const std::string props = e.second ? "kProps_" + tag + ", (int)(sizeof(kProps_" + tag + ") / sizeof(kProps_" +
                                                 tag + "[0]))"
                                           : std::string("nullptr, 0");
        o << "    { \"" << e.first << "\", " << (container ? "true" : "false") << ", false, "
          << (is_common ? std::string("nullptr") : "&make_" + tag) << ", nullptr, " << props << ", nullptr, 0, "
          << (is_common ? "nullptr" : "&kKinds[0]") << " },\n";
    }
    o << "};\nconst dil::dyn::Registration kRegistered(kKinds, (int)(sizeof(kKinds) / sizeof(kKinds[0])));\n"
         "} // namespace\n";
    return o.str();
}

std::string emit_registry(const std::vector<RegistryUnit>& units, const std::string& ns)
{
    std::ostringstream o;
    o << "// Generated by dilc " DIL_VERSION_STRING " --registry. Do not edit.\n//\n";
    for (const RegistryUnit& u : units)
    {
        o << "//   " << u.source << ":";
        for (const std::string& n : u.components)
            o << " " << n;
        o << "\n";
    }
    o << "//\n"
         "// Every component declared in those files, by name, so a host that cannot\n"
         "// name their C++ types can still create them and drive them through\n"
         "// dil::Component.\n\n"
         "#include \"dil/runtime/dil_registry.h\"\n"
         "\n#ifdef DIL_PREVIEW\n"
         "#include <vector>\n\n"
         "#include \"dil/runtime/dil_reflect.h\"\n"
         "#endif\n\n";

    for (const RegistryUnit& u : units)
        o << "#include \"" << u.header << "\"\n";

    o << "\nnamespace " << ns << " {\nnamespace {\n\n";

    for (const RegistryUnit& u : units)
        for (const std::string& n : u.components)
            o << "dil::Component* create_" << n << "() { return dil::rooted(new " << n << "()); }\n";

    // A UI of globals alone has no component: a zero-length array is not
    // C++ (MSVC refuses it), so the registry is then empty (dilc review
    // 2026-11-04h).
    size_t ncomp = 0;
    for (const RegistryUnit& u : units)
        ncomp += u.components.size();
    if (ncomp)
    {
        o << "\nconst dil::ComponentInfo kComponents[] = {\n";
        for (const RegistryUnit& u : units)
            for (const std::string& n : u.components)
                o << "    { " << cxx_string(n) << ", " << cxx_string(u.source)
                  << ", &create_" << n << " },\n";
        o << "};\n";
    }
    o << "\n} // namespace\n";

    // Globals belong to a file rather than to a component, so the registry is
    // where a host that loaded a UI by name can still find them.
    bool any_globals = false;
    for (const RegistryUnit& u : units)
        any_globals = any_globals || !u.globals_fn.empty();

    o << "\n#ifdef DIL_PREVIEW\n"
         "// Every global in this UI, gathered from the files that declare any.\n"
         "const dil::GlobalInfo* globals(int& count);\n\n"
         "const dil::GlobalInfo* globals(int& count)\n{\n";
    if (!any_globals)
    {
        o << "    count = 0;\n    return nullptr;\n}\n#endif\n";
    }
    else
    {
        o << "    static const std::vector<dil::GlobalInfo> all = []() {\n"
             "        std::vector<dil::GlobalInfo> v;\n"
             "        int n = 0;\n";
        for (const RegistryUnit& u : units)
        {
            if (u.globals_fn.empty())
                continue;
            o << "        if (const dil::GlobalInfo* g = " << u.globals_fn << "(n))\n"
                 "            v.insert(v.end(), g, g + n);\n";
        }
        o << "        return v;\n    }();\n"
             "    count = (int)all.size();\n"
             "    return all.empty() ? nullptr : all.data();\n}\n#endif\n";
    }

    o << "\nconst dil::Registry& registry();\n\n"
         "// Constant-initialised: no guard variable, and nothing runs at load.\n"
         "const dil::Registry& registry()\n{\n"
         "    static const dil::Registry r = {\n"
      << (ncomp ? "        kComponents, (int)(sizeof(kComponents) / sizeof(kComponents[0]))\n"
                : "        nullptr, 0\n") <<
         "    };\n"
         "    return r;\n"
         "}\n\n"
         "} // namespace " << ns << "\n";
    return o.str();
}

} // namespace dilc
