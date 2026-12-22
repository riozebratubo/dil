// What each kind of element holds, for the inspector.
//
// These are the runtime's own fields, identical for every screen ever compiled,
// so they are written once here rather than generated per .dil -- and the table
// is complete by construction: if a field is on dil::Rectangle, it is in the
// Rectangle table.
//
// Read-only on purpose. Most of these are written by a binding every time
// something it depends on changes, so a value typed into the inspector would be
// overwritten at the next recompute, which is a worse lie than not offering it.
// Edit the property that feeds it instead -- that is what the panel above is.
//
// Compiled only into the preview's runtime; a device build never sees this file.

#include "dil/runtime/dil_reflect.h"

#include <stdio.h>
#include <string.h>

#include <unordered_map>
#include <vector>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#elif defined(__APPLE__)
#include <malloc/malloc.h>
#else
#include <malloc.h>
#endif

namespace dil {
namespace {

// ---- lengths are stored in surface pixels; the inspector divides -------------

Value f(float v)      { return Value(v); }
Value i32(int v)      { return Value(v); }
Value boolean(bool v) { return Value(v); }

const char* align_name(Align a)
{
    switch (a)
    {
    case Align::Start:
    case Align::Implicit: return "start";
    case Align::Center: return "center";
    case Align::End:    return "end";
    case Align::Justify: return "justify";
    default:            return "stretch";
    }
}

Align align_from_name(const std::string& s)
{
    if (s == "start")  return Align::Start;
    if (s == "center") return Align::Center;
    if (s == "end")    return Align::End;
    if (s == "justify") return Align::Justify;
    return Align::Stretch;
}

const char* size_mode_name(SizeMode m)
{
    switch (m)
    {
    case SizeMode::Fill:    return "fill";
    case SizeMode::Content: return "content";
    default:                return "affine";
    }
}

//-----------------------------------------------------------------------------
// Common to every element
//-----------------------------------------------------------------------------

Value g_visible(const Item* it)   { return boolean(it->visible); }
Value g_stretch(const Item* it)   { return f(it->stretch); }
Value g_align(const Item* it)     { return Value(std::string(align_name(it->align))); }
Value g_wmode(const Item* it)     { return Value(std::string(size_mode_name(it->w_mode))); }
Value g_hmode(const Item* it)     { return Value(std::string(size_mode_name(it->h_mode))); }
Value g_minw(const Item* it)      { return f(it->min_w); }
Value g_minh(const Item* it)      { return f(it->min_h); }
Value g_maxw(const Item* it)      { return f(bounded(it->max_w) ? it->max_w : 0.0f); }
Value g_maxh(const Item* it)      { return f(bounded(it->max_h) ? it->max_h : 0.0f); }
Value g_colspan(const Item* it)   { return i32(it->column_span); }
Value g_rowspan(const Item* it)   { return i32(it->row_span); }
Value g_x(const Item* it)         { return f(it->x); }
Value g_y(const Item* it)         { return f(it->y); }
Value g_z(const Item* it)         { return f(it->z); }
Value g_implw(const Item* it)     { return f(it->implicit_w); }
Value g_implh(const Item* it)     { return f(it->implicit_h); }

// Which lines an item follows, e.g. "left top", or "" when it is placed by x and y.
Value g_anchored(const Item* it)
{
    std::string s;
    if (const Anchors* a = it->anchors)
    {
        const char* const names[] = { "left", "right", "horizontalCenter", "top", "bottom",
                                      "verticalCenter", "baseline" };
        const AnchorRef* const refs[] = { &a->left, &a->right, &a->hcenter, &a->top,
                                          &a->bottom, &a->vcenter, &a->baseline };
        for (int i = 0; i < 7; ++i)
            if (refs[i]->item)
            {
                if (!s.empty())
                    s += ' ';
                s += names[i];
            }
    }
    return Value(s);
}
Value g_margins(const Item* it) { return f(it->anchors ? it->anchors->margins : 0.0f); }

// Layout.*, when the item wrote any: -1 is "not written" for fill, and < 0 is
// "not given" for a preferred size.
Value g_fillw(const Item* it)  { return i32(it->layout ? it->layout->fill_w : -1); }
Value g_fillh(const Item* it)  { return i32(it->layout ? it->layout->fill_h : -1); }
Value g_prefw(const Item* it)  { return f(it->layout ? it->layout->pref_w : -1.0f); }
Value g_prefh(const Item* it)  { return f(it->layout ? it->layout->pref_h : -1.0f); }
Value g_lmargin(const Item* it) { return f(it->layout ? it->layout->margins : 0.0f); }
Value g_hstretch(const Item* it) { return i32(it->layout ? it->layout->stretch_h : -1); }
Value g_vstretch(const Item* it) { return i32(it->layout ? it->layout->stretch_v : -1); }
Value g_mirror(const Item* it)   { return i32(it->mirror); }
Value g_mirrored(const Item* it) { return boolean(it->mirrored()); }

Value g_enabled(const Item* it) { return boolean(it->enabled); }

// Interaction-only, not geometry (unlike `visible`, which the layout pass
// skips hidden items for): nothing else writes this once assigned, so an edit
// here sticks -- see ItemPropInfo::set and element_field_editable().
void s_enabled(Item* it, const Value& v) { it->enabled = v.as_bool(); }

const ItemPropInfo kCommon[] = {
    { "visible",     ValueType::Bool,   false, &g_visible },
    { "enabled",     ValueType::Bool,   false, &g_enabled, &s_enabled },
    { "stretch",     ValueType::Real,   false, &g_stretch },
    { "alignment",   ValueType::String, false, &g_align },
    { "widthMode",   ValueType::String, false, &g_wmode },
    { "heightMode",  ValueType::String, false, &g_hmode },
    { "minWidth",    ValueType::Real,   true,  &g_minw },
    { "minHeight",   ValueType::Real,   true,  &g_minh },
    { "maxWidth",    ValueType::Real,   true,  &g_maxw },
    { "maxHeight",   ValueType::Real,   true,  &g_maxh },
    { "columnSpan",  ValueType::Int,    false, &g_colspan },
    { "rowSpan",     ValueType::Int,    false, &g_rowspan },
    { "x",           ValueType::Real,   true,  &g_x },
    { "y",           ValueType::Real,   true,  &g_y },
    { "z",           ValueType::Real,   false, &g_z },
    // < 0 when nothing overrides what the content measures to.
    { "implicitWidth",  ValueType::Real, false, &g_implw },
    { "implicitHeight", ValueType::Real, false, &g_implh },
    { "anchored",       ValueType::String, false, &g_anchored },
    { "anchors.margins", ValueType::Real,  true,  &g_margins },
    { "Layout.fillWidth",       ValueType::Int,  false, &g_fillw },
    { "Layout.fillHeight",      ValueType::Int,  false, &g_fillh },
    { "Layout.preferredWidth",  ValueType::Real, false, &g_prefw },
    { "Layout.preferredHeight", ValueType::Real, false, &g_prefh },
    { "Layout.margins",         ValueType::Real, true,  &g_lmargin },
    { "Layout.horizontalStretchFactor", ValueType::Int, false, &g_hstretch },
    { "Layout.verticalStretchFactor",   ValueType::Int, false, &g_vstretch },
    { "LayoutMirroring.enabled", ValueType::Int, false, &g_mirror },
    { "mirrored",               ValueType::Bool, false, &g_mirrored },
};

//-----------------------------------------------------------------------------
// Panel: a Rectangle, and the background of every container
//-----------------------------------------------------------------------------

Value r_color(const Item* it)  { return Value(static_cast<const Panel*>(it)->color); }
Value r_border(const Item* it) { return Value(static_cast<const Panel*>(it)->border_color); }
Value r_radius(const Item* it) { return f(static_cast<const Panel*>(it)->radius); }
Value r_width(const Item* it)  { return f(static_cast<const Panel*>(it)->border); }
// radius and border are lengths (dp, scaled) -- not editable here, to keep the
// inspector's writes in the same units it reads (see ItemPropInfo::length).
void r_set_color(Item* it, const Value& v)  { static_cast<Panel*>(it)->color = v.as_color(); }
void r_set_border(Item* it, const Value& v) { static_cast<Panel*>(it)->border_color = v.as_color(); }

#define DIL_PANEL_PROPS \
    { "color",       ValueType::Color, false, &r_color, &r_set_color }, \
    { "radius",      ValueType::Real,  true,  &r_radius }, \
    { "border",      ValueType::Real,  true,  &r_width }, \
    { "borderColor", ValueType::Color, false, &r_border, &r_set_border }

Value i_clip(const Item* it) { return boolean(static_cast<const ItemContainer*>(it)->clip); }
void  i_set_clip(Item* it, const Value& v) { static_cast<ItemContainer*>(it)->clip = v.as_bool(); }

const ItemPropInfo kItem[] = {
    { "clip", ValueType::Bool, false, &i_clip, &i_set_clip },
};

const ItemPropInfo kRectangle[] = {
    { "clip", ValueType::Bool, false, &i_clip, &i_set_clip },
    DIL_PANEL_PROPS,
};

//-----------------------------------------------------------------------------
// Text
//-----------------------------------------------------------------------------

Value t_text(const Item* it)  { return Value(static_cast<const Text*>(it)->text); }
Value t_color(const Item* it) { return Value(static_cast<const Text*>(it)->color); }
Value t_px(const Item* it)    { return f(static_cast<const Text*>(it)->pixel_size); }
Value t_wrap(const Item* it)  { return boolean(static_cast<const Text*>(it)->wrap); }
Value t_halign(const Item* it)
{
    return Value(std::string(align_name(static_cast<const Text*>(it)->h_align)));
}
void t_set_text(Item* it, const Value& v)  { static_cast<Text*>(it)->text = v.as_string(); }
void t_set_color(Item* it, const Value& v) { static_cast<Text*>(it)->color = v.as_color(); }
void t_set_wrap(Item* it, const Value& v)  { static_cast<Text*>(it)->wrap = v.as_bool(); }
void t_set_halign(Item* it, const Value& v)
{
    static_cast<Text*>(it)->h_align = align_from_name(v.as_string());
}

const ItemPropInfo kText[] = {
    { "text",                ValueType::String, false, &t_text,   &t_set_text },
    { "color",               ValueType::Color,  false, &t_color,  &t_set_color },
    { "pixelSize",           ValueType::Real,   true,  &t_px },
    { "wrap",                ValueType::Bool,   false, &t_wrap,   &t_set_wrap },
    { "horizontalAlignment", ValueType::String, false, &t_halign, &t_set_halign },
};

//-----------------------------------------------------------------------------
// Layouts
//-----------------------------------------------------------------------------

Value b_spacing(const Item* it) { return f(static_cast<const BoxLayout*>(it)->spacing); }
Value b_padding(const Item* it) { return f(static_cast<const BoxLayout*>(it)->padding); }
Value b_clip(const Item* it)    { return boolean(static_cast<const BoxLayout*>(it)->clip); }
Value b_axis(const Item* it)
{
    return Value(std::string(static_cast<const BoxLayout*>(it)->axis == Axis::Horizontal
                                 ? "horizontal" : "vertical"));
}
void b_set_clip(Item* it, const Value& v) { static_cast<BoxLayout*>(it)->clip = v.as_bool(); }
void b_set_axis(Item* it, const Value& v)
{
    static_cast<BoxLayout*>(it)->axis = v.as_string() == "horizontal" ? Axis::Horizontal : Axis::Vertical;
}

const ItemPropInfo kBox[] = {
    { "orientation", ValueType::String, false, &b_axis, &b_set_axis },
    { "spacing",     ValueType::Real,   true,  &b_spacing },
    { "padding",     ValueType::Real,   true,  &b_padding },
    { "clip",        ValueType::Bool,   false, &b_clip, &b_set_clip },
    DIL_PANEL_PROPS,
};

Value g_cols(const Item* it)     { return i32(static_cast<const GridLayout*>(it)->columns); }
Value g_gspacing(const Item* it) { return f(static_cast<const GridLayout*>(it)->spacing); }
Value g_rspacing(const Item* it) { return f(static_cast<const GridLayout*>(it)->row_spacing); }
Value g_gpadding(const Item* it) { return f(static_cast<const GridLayout*>(it)->padding); }
Value g_gclip(const Item* it)    { return boolean(static_cast<const GridLayout*>(it)->clip); }
void  g_set_cols(Item* it, const Value& v) { static_cast<GridLayout*>(it)->columns = v.as_int(); }
void  g_set_gclip(Item* it, const Value& v) { static_cast<GridLayout*>(it)->clip = v.as_bool(); }

const ItemPropInfo kGrid[] = {
    { "columns",     ValueType::Int,  false, &g_cols, &g_set_cols },
    { "spacing",     ValueType::Real, true,  &g_gspacing },
    { "rowSpacing",  ValueType::Real, true,  &g_rspacing },
    { "padding",     ValueType::Real, true,  &g_gpadding },
    { "clip",        ValueType::Bool, false, &g_gclip, &g_set_gclip },
    DIL_PANEL_PROPS,
};

//-----------------------------------------------------------------------------
// ScrollView
//-----------------------------------------------------------------------------

Value s_axis(const Item* it)
{
    return Value(std::string(static_cast<const ScrollView*>(it)->axis == Axis::Horizontal
                                 ? "horizontal" : "vertical"));
}
Value s_padding(const Item* it)  { return f(static_cast<const ScrollView*>(it)->padding); }
Value s_friction(const Item* it) { return f(static_cast<const ScrollView*>(it)->friction); }
Value s_offset(const Item* it)   { return f(static_cast<const ScrollView*>(it)->offset()); }
Value s_cw(const Item* it)       { return f(static_cast<const ScrollView*>(it)->content_size().w); }
Value s_ch(const Item* it)       { return f(static_cast<const ScrollView*>(it)->content_size().h); }
void  s_set_axis(Item* it, const Value& v)
{
    static_cast<ScrollView*>(it)->axis = v.as_string() == "horizontal" ? Axis::Horizontal : Axis::Vertical;
}
void s_set_friction(Item* it, const Value& v) { static_cast<ScrollView*>(it)->friction = (float)v.as_real(); }

const ItemPropInfo kScroll[] = {
    { "orientation",   ValueType::String, false, &s_axis, &s_set_axis },
    { "padding",       ValueType::Real,   true,  &s_padding },
    { "friction",      ValueType::Real,   false, &s_friction, &s_set_friction },
    { "offset",        ValueType::Real,   true,  &s_offset },
    { "contentWidth",  ValueType::Real,   true,  &s_cw },
    { "contentHeight", ValueType::Real,   true,  &s_ch },
    DIL_PANEL_PROPS,
};

//-----------------------------------------------------------------------------
// Positioners
//-----------------------------------------------------------------------------

Value p_spacing(const Item* it) { return f(static_cast<const Positioner*>(it)->spacing); }
Value p_padding(const Item* it) { return f(static_cast<const Positioner*>(it)->padding); }
Value p_dir(const Item* it)
{
    return Value(std::string(static_cast<const Positioner*>(it)->right_to_left ? "rightToLeft"
                                                                               : "leftToRight"));
}
Value p_flow(const Item* it)
{
    return Value(std::string(static_cast<const Flow*>(it)->top_to_bottom ? "topToBottom"
                                                                         : "leftToRight"));
}
Value p_gflow(const Item* it)
{
    return Value(std::string(static_cast<const Grid*>(it)->top_to_bottom ? "topToBottom"
                                                                         : "leftToRight"));
}
Value p_cols(const Item* it) { return i32(static_cast<const Grid*>(it)->columns); }
Value p_rows(const Item* it) { return i32(static_cast<const Grid*>(it)->rows); }

#define DIL_POSITIONER_PROPS \
    { "spacing",         ValueType::Real,   true,  &p_spacing }, \
    { "padding",         ValueType::Real,   true,  &p_padding }, \
    { "layoutDirection", ValueType::String, false, &p_dir }

const ItemPropInfo kLine[] = { DIL_POSITIONER_PROPS, DIL_PANEL_PROPS };
const ItemPropInfo kFlow[] = {
    DIL_POSITIONER_PROPS,
    { "flow", ValueType::String, false, &p_flow },
    DIL_PANEL_PROPS,
};
const ItemPropInfo kGridPos[] = {
    DIL_POSITIONER_PROPS,
    { "columns", ValueType::Int,    false, &p_cols },
    { "rows",    ValueType::Int,    false, &p_rows },
    { "flow",    ValueType::String, false, &p_gflow },
    DIL_PANEL_PROPS,
};

Value k_index(const Item* it) { return i32(static_cast<const StackLayout*>(it)->current_index); }
Value k_clip(const Item* it)  { return boolean(static_cast<const StackLayout*>(it)->clip); }

const ItemPropInfo kStack[] = {
    { "currentIndex", ValueType::Int,  false, &k_index },
    { "clip",         ValueType::Bool, false, &k_clip },
    DIL_PANEL_PROPS,
};

//-----------------------------------------------------------------------------

struct KindTable
{
    const char*         kind;
    const ItemPropInfo* props;
    int                 count;
};

#define DIL_COUNT(a) (int)(sizeof(a) / sizeof((a)[0]))

const KindTable kKinds[] = {
    { "Item",             kItem,      DIL_COUNT(kItem) },
    { "Rectangle",        kRectangle, DIL_COUNT(kRectangle) },
    { "Text",             kText,      DIL_COUNT(kText) },
    { "VerticalLayout",   kBox,       DIL_COUNT(kBox) },
    { "HorizontalLayout", kBox,       DIL_COUNT(kBox) },
    { "GridLayout",       kGrid,      DIL_COUNT(kGrid) },
    { "ScrollView",       kScroll,    DIL_COUNT(kScroll) },
    { "Row",              kLine,      DIL_COUNT(kLine) },
    { "Column",           kLine,      DIL_COUNT(kLine) },
    { "Flow",             kFlow,      DIL_COUNT(kFlow) },
    { "Grid",             kGridPos,   DIL_COUNT(kGridPos) },
    { "StackLayout",      kStack,     DIL_COUNT(kStack) },
};

} // namespace

const ItemPropInfo* element_props(const char* kind, int& count)
{
    count = 0;
    if (!kind)
        return nullptr;

    for (size_t i = 0; i < sizeof(kKinds) / sizeof(kKinds[0]); ++i)
        if (strcmp(kKinds[i].kind, kind) == 0)
        {
            count = kKinds[i].count;
            return kKinds[i].props;
        }
    return nullptr;
}

const ItemPropInfo* common_props(int& count)
{
    count = DIL_COUNT(kCommon);
    return kCommon;
}

// The CRT the preview is built with allocates from the process
// heap, whose summary counts bytes as they were asked for; the Mac's malloc zones
// say what they hold; elsewhere mallinfo's bytes in use.
size_t heap_in_use()
{
#ifdef _WIN32
    HEAP_SUMMARY hs = {};
    hs.cb = sizeof(hs);
    return HeapSummary(GetProcessHeap(), 0, &hs) ? (size_t)hs.cbAllocated : 0;
#elif defined(__APPLE__)
    malloc_statistics_t st = {};
    malloc_zone_statistics(nullptr, &st);
    return (size_t)st.size_in_use;
#else
    return (size_t)mallinfo().uordblks;
#endif
}

// Counters for one frame: how much work a screen actually did.
Counters& counters()
{
    // Constant-initialisable, so no guard variable and nothing at load time.
    static Counters c;
    return c;
}

// ---- out-of-range list indexes ---------------------------------------------------

namespace {

std::vector<std::string>& index_log()
{
    static std::vector<std::string> log;
    return log;
}

} // namespace

void index_out_of_range(int line, int index, int size)
{
    char buf[96];
    snprintf(buf, sizeof(buf), "line %d: index %d, in a list of %d", line, index, size);
    std::vector<std::string>& log = index_log();
    if (log.size() >= 32)
        log.erase(log.begin());
    log.push_back(buf);
}

const std::vector<std::string>& index_errors()
{
    return index_log();
}

void clear_index_errors()
{
    index_log().clear();
}

// ---- values of enums, structs and lists ------------------------------------------

Value default_value(ValueType type, TypeDescFn desc)
{
    Value v;
    v.type = type;
    const TypeDesc* d = desc ? desc() : nullptr;
    v.desc = d;
    if (type == ValueType::Enum && d && d->item_count > 0)
        v.i = d->items[0].value;
    else if (type == ValueType::Struct && d)
        for (int k = 0; k < d->field_count; ++k)
            v.items.push_back(default_value(d->fields[k].type, d->fields[k].desc));
    return v;
}

// ---- type names of live items ---------------------------------------------------

namespace {
std::unordered_map<const Item*, std::vector<const char*>>& kinds_table()
{
    static std::unordered_map<const Item*, std::vector<const char*>> t;
    return t;
}
} // namespace

void tag_kind(Item* it, const char* kind)
{
    if (!it || !kind || !kind[0])
        return;
    std::vector<const char*>& v = kinds_table()[it];
    for (const char* k : v)
        if (strcmp(k, kind) == 0)
            return;
    // An outer tag (the instance's own type) comes after the root's (its base),
    // and is the more derived: it goes first.
    v.insert(v.begin(), kind);
}

const std::vector<const char*>* kinds_of(const Item* it)
{
    auto f = kinds_table().find(it);
    return f == kinds_table().end() ? nullptr : &f->second;
}

bool has_kind(const Item* it, const char* kind)
{
    if (const std::vector<const char*>* v = kinds_of(it))
        for (const char* k : *v)
            if (strcmp(k, kind) == 0)
                return true;
    return false;
}

namespace {
std::unordered_map<const Item*, Component*>& comps_table()
{
    static std::unordered_map<const Item*, Component*> t;
    return t;
}
} // namespace

void tag_component(Item* root, Component* comp)
{
    if (root)
        comps_table()[root] = comp;   // the outer constructor runs last: it wins
}

Component* component_of(const Item* it)
{
    auto f = comps_table().find(it);
    return f == comps_table().end() ? nullptr : f->second;
}

void kinds_forget(const Item* it)
{
    kinds_table().erase(it);
    comps_table().erase(it);
}

std::string value_text(const Value& v)
{
    char buf[64];
    switch (v.type)
    {
    case ValueType::Int:  snprintf(buf, sizeof(buf), "%d", v.i);         return buf;
    case ValueType::Real: snprintf(buf, sizeof(buf), "%g", v.r); return buf;
    case ValueType::Bool: return v.b ? "true" : "false";
    case ValueType::Color:
    {
        std::string out;
        append(out, v.c);   // as the app's own String(color) writes it
        return out;
    }
    case ValueType::String: return v.s;
    case ValueType::Enum:
        if (v.desc)
            for (int k = 0; k < v.desc->item_count; ++k)
                if (v.desc->items[k].value == v.i)
                    return v.desc->items[k].name;
        snprintf(buf, sizeof(buf), "%d", v.i);
        return buf;
    case ValueType::Struct:
    {
        std::string out = "{";
        for (size_t k = 0; k < v.items.size(); ++k)
        {
            out += k ? ", " : " ";
            if (v.desc && (int)k < v.desc->field_count)
                out += std::string(v.desc->fields[k].name) + ": ";
            out += value_text(v.items[k]);
        }
        return out + (v.items.empty() ? "}" : " }");
    }
    case ValueType::List:
    {
        std::string out = "[";
        for (size_t k = 0; k < v.items.size(); ++k)
            out += (k ? ", " : "") + value_text(v.items[k]);
        return out + "]";
    }
    }
    return "?";
}

} // namespace dil
